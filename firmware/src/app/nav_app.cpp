// nav_app.cpp — the navigation application for the M5Stack StopWatch.
//
// SPDX-License-Identifier: MIT
#include "app/nav_app.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lvgl.h>

#include <cstring>

#include "hw/device_jpeg.h"

namespace watch {
namespace {

bool s_session_active = false;

/// A short human-readable line for an ERROR frame.
const char * error_text(uint16_t code)
{
    switch (code) {
    case TPATH_ERR_BAD_MAGIC: return "bad magic";
    case TPATH_ERR_BAD_VERSION: return "bad protocol version";
    case TPATH_ERR_BAD_LENGTH: return "bad length";
    case TPATH_ERR_UNKNOWN_TYPE: return "unknown message type";
    case TPATH_ERR_CRC: return "the CRC did not match";
    case TPATH_ERR_NO_MEMORY: return "out of memory";
    case TPATH_ERR_JPEG_DECODE: return "the basemap could not be decoded";
    case TPATH_ERR_POLYLINE: return "the polyline could not be decoded";
    case TPATH_ERR_SEQUENCE: return "a sequence number is out of range";
    case TPATH_ERR_TIMEOUT: return "the transfer was incomplete";
    case TPATH_ERR_STATE: return "the watch is not in a state to accept that";
    case TPATH_ERR_UNSUPPORTED: return "unsupported";
    default: return "the watch rejected a frame";
    }
}

/// The JPEG decode worker. Runs on Core 0 so the UI and the BLE task on
/// Core 1 never wait for a 1.75 MB decode.
void decode_task(void * arg)
{
    NavApp * app = static_cast<NavApp *>(arg);
    for (;;) {
        // Wait for work without spinning.
        while (!app->take_decode_request()) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        app->run_decode_job();
    }
}

}  // namespace

NavApp::NavApp() = default;

NavApp::~NavApp()
{
    release_radio();
    face_.destroy();
    if (jpeg_buffer_ != nullptr) {
        heap_caps_free(jpeg_buffer_);
        jpeg_buffer_ = nullptr;
    }
    if (decoded_ != nullptr) {
        heap_caps_free(decoded_);
        decoded_ = nullptr;
    }
}

bool NavApp::session_active()
{
    return s_session_active;
}

void NavApp::on_start(const AppContext & ctx)
{
    (void)ctx;
    if (started_) {
        return;
    }
    started_ = true;

    if (!face_.create(lv_screen_active())) {
        Serial.println("[nav] the face could not be created");
        return;
    }

    // Start the decode worker once.
    static TaskHandle_t task = nullptr;
    if (task == nullptr) {
        xTaskCreatePinnedToCore(decode_task, "nav_jpeg", 4096, this, 2, &task,
                                0);
    }

    hw::BleConfig config;
    config.device_name = "M5StopWatch";
    config.credit_window = TPATH_DEFAULT_CREDIT_WINDOW;
    config.att_mtu = 517;
    if (!ble_.begin(config,
                    [this](const tpath::Frame & f) { on_ble_frame(f); },
                    [this](hw::BleEvent e) { on_ble_event(e); })) {
        Serial.println("[nav] the BLE radio did not start");
        return;
    }
    s_session_active = true;
    Serial.println("[nav] navigation session started");
}

void NavApp::on_exit()
{
    release_radio();
    {
        std::lock_guard<std::mutex> guard(pending_lock_);
        pending_frames_.clear();
    }
    pending_connected_ = false;
    pending_disconnected_ = false;
    face_.set_visible(false);
    s_session_active = false;
    started_ = false;
}

void NavApp::release_radio()
{
    if (!s_session_active) {
        return;
    }
    ble_.stop();
    s_session_active = false;
    Serial.println("[nav] the BLE radio was released");
}

void NavApp::on_sleep()
{
    // The radio stays on: a navigation session must keep receiving fixes.
    // The template's light sleep is only entered on battery, and the
    // integration glue skips it while a session is running.
}

void NavApp::on_wake()
{
}

void NavApp::on_ble_event(hw::BleEvent event)
{
    // The BLE stack calls this from its own task, which has almost no stack
    // left (72 bytes were measured). Record the event; on_tick() acts on it.
    switch (event) {
    case hw::BleEvent::Connected:
        pending_connected_ = true;
        break;
    case hw::BleEvent::Disconnected:
        pending_disconnected_ = true;
        break;
    default:
        break;
    }
}

void NavApp::on_ble_frame(const tpath::Frame & frame)
{
    // Hand the frame over and return. Parsing, logging and notifying all used
    // to happen here, on the BLE stack's task: the measured headroom was 72
    // bytes and a session died on a stack canary. on_tick() does the work on
    // the main task instead, where there is room.
    {
        std::lock_guard<std::mutex> guard(pending_lock_);
        pending_frames_.push_back(frame);
    }
}

void NavApp::drain_pending()
{
    if (pending_connected_) {
        pending_connected_ = false;
        // The cumulative ACK window belongs to the link that created it. A new
        // central starts its own sequence space, so an ack_seq left over from
        // the previous link would tell the phone that frames it never sent
        // were received. The watch's own outbound sequence keeps counting: a
        // receiver that de-duplicates would otherwise drop the first frames of
        // a new session as repeats.
        have_ack_ = false;
        ack_seq_ = 0;
        ack_bitmap_ = 0;
        model_.clear_route();
    }
    if (pending_disconnected_) {
        pending_disconnected_ = false;
        // Anything that was still queued belongs to a link that is gone.
        std::lock_guard<std::mutex> guard(pending_lock_);
        pending_frames_.clear();
        model_.enter_sleep();
        return;
    }

    std::vector<tpath::Frame> frames;
    {
        std::lock_guard<std::mutex> guard(pending_lock_);
        frames.swap(pending_frames_);
    }
    for (const tpath::Frame & frame : frames) {
        process_frame(frame);
    }
}

void NavApp::process_frame(const tpath::Frame & frame)
{
    // Sequence bookkeeping for the cumulative ACK.
    if (have_ack_) {
        const uint16_t delta = static_cast<uint16_t>(frame.seq - ack_seq_);
        if (delta > 0 && delta < 32) {
            ack_bitmap_ |= (1u << (delta - 1));
        }
    }

    if (frame.type == TPATH_MSG_ROUTE_META) {
        route_decode_start_ms_ = millis();
    }
    if (frame.type == TPATH_MSG_BASEMAP_BEGIN) {
        handle_basemap_begin(frame);
    } else if (frame.type == TPATH_MSG_BASEMAP_CHUNK) {
        handle_basemap_chunk(frame);
    } else if (frame.type == TPATH_MSG_BASEMAP_END) {
        handle_basemap_end(frame);
    }

    model_.on_frame(frame);

    // A hazard is the one frame whose effect is invisible from the host: the
    // phone gets no acknowledgement and the watch sends nothing back. Log it
    // so a real-hardware run can prove the alert reached the panel.
    if (frame.type == TPATH_MSG_HAZARD) {
        tpath::Hazard hazard;
        if (tpath::parse_hazard(frame, hazard)) {
            Serial.printf("[nav] hazard kind=%u limit=%u km/h distance=%u m\n",
                          static_cast<unsigned>(hazard.kind),
                          static_cast<unsigned>(hazard.speed_limit_kmh),
                          static_cast<unsigned>(hazard.distance_m));
        } else {
            Serial.println("[nav] a hazard frame could not be parsed");
        }
    }

    if (model_.take_hello_event()) {
        send_hello_ack();
    }
    if (model_.take_route_ready_event()) {
        route_decode_ms_ = millis() - route_decode_start_ms_;
        send_route_ready();
    }
    // The model refuses frames it cannot use (a bad chunk index, a polyline
    // that will not decode, a truncated object). Say so instead of going quiet:
    // a silent watch leaves the phone waiting with no idea what went wrong.
    const uint16_t err = model_.take_error_event();
    if (err != 0) {
        send_error(err, error_text(err));
    }
    // BASEMAP_READY is raised by the model once the JPEG has been decoded
    // into pixels, not when the CRC passed: the phone must not be told the
    // map is ready while the screen is still empty.

    if (frame.acked()) {
        if (!have_ack_) {
            ack_seq_ = frame.seq;
            ack_bitmap_ = 0;
            have_ack_ = true;
        } else {
            const uint16_t delta = static_cast<uint16_t>(frame.seq - ack_seq_);
            if (delta >= 1 && delta < 33) {
                ack_bitmap_ |= (1u << (delta - 1));
                uint16_t advance = 0;
                while (advance < 32 && (ack_bitmap_ & (1u << advance))) {
                    ++advance;
                }
                if (advance > 0) {
                    ack_seq_ = static_cast<uint16_t>(ack_seq_ + advance);
                    ack_bitmap_ >>= advance;
                }
            }
        }
        tpath::Ack ack;
        ack.ack_seq = ack_seq_;
        ack.bitmap = ack_bitmap_;
        tpath::Frame out = tpath::make_ack(ack);
        out.seq = out_seq_++;
        ble_.send(out);
    }
}

void NavApp::handle_basemap_begin(const tpath::Frame & frame)
{
    tpath::BasemapBegin b;
    if (!tpath::parse_basemap_begin(frame, b)) {
        return;
    }
    // The decode worker reads jpeg_buffer_ and writes decoded_ on Core 0. If a
    // second basemap arrived while it was running, freeing either buffer here
    // would be a use-after-free. Refuse the new object instead: the map that
    // is already on screen stays valid and the phone is told why.
    if (decode_requested_ || decode_busy_) {
        basemap_rejected_ = true;
        Serial.println("[nav] a basemap arrived while one was still decoding");
        send_error(TPATH_ERR_STATE, "a basemap is still decoding");
        return;
    }
    basemap_rejected_ = false;
    if (jpeg_buffer_ != nullptr) {
        heap_caps_free(jpeg_buffer_);
        jpeg_buffer_ = nullptr;
    }
    jpeg_capacity_ = b.jpeg_len;
    jpeg_expected_ = b.jpeg_len;
    jpeg_received_ = 0;
    jpeg_chunk_count_ = 0;
    jpeg_chunks_seen_ = 0;
    jpeg_seen_.clear();
    map_id_ = b.map_id;
    map_crc_ = b.crc16;
    map_w_ = b.width;
    map_h_ = b.height;
    map_bounds_.south = geo::PointE7{b.south_e7, 0}.lat();
    map_bounds_.north = geo::PointE7{b.north_e7, 0}.lat();
    map_bounds_.west = geo::PointE7{0, b.west_e7}.lon();
    map_bounds_.east = geo::PointE7{0, b.east_e7}.lon();
    map_bounds_.valid = true;

    if (b.jpeg_len > 0) {
        jpeg_buffer_ = static_cast<uint8_t *>(
            heap_caps_malloc(b.jpeg_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (jpeg_buffer_ == nullptr) {
            // No PSRAM: fall back to internal RAM, and refuse anything
            // larger than 96 KB so the watch does not die.
            if (b.jpeg_len <= 96u * 1024u) {
                jpeg_buffer_ = static_cast<uint8_t *>(
                    heap_caps_malloc(b.jpeg_len, MALLOC_CAP_8BIT));
            }
        }
        if (jpeg_buffer_ == nullptr) {
            Serial.println("[nav] no memory for the basemap");
            jpeg_capacity_ = 0;
            send_error(TPATH_ERR_NO_MEMORY, "no memory for the basemap");
        }
    }
}

void NavApp::handle_basemap_chunk(const tpath::Frame & frame)
{
    uint16_t index = 0;
    uint16_t count = 0;
    const uint8_t * data = nullptr;
    size_t len = 0;
    if (!tpath::parse_chunk(frame, index, count, data, len)) {
        return;
    }
    if (basemap_rejected_ || jpeg_buffer_ == nullptr) {
        return;
    }
    if (count == 0 || index >= count) {
        send_error(TPATH_ERR_BAD_LENGTH, "a chunk index is out of range");
        return;
    }
    if (jpeg_chunk_count_ == 0) {
        jpeg_chunk_count_ = count;
        jpeg_seen_.assign((static_cast<size_t>(count) + 7u) / 8u, 0);
    } else if (count != jpeg_chunk_count_) {
        return;
    }
    const size_t offset = static_cast<size_t>(index) * TPATH_MAX_CHUNK_PAYLOAD;
    if (offset + len > jpeg_capacity_) {
        return;
    }
    std::memcpy(jpeg_buffer_ + offset, data, len);

    // Retransmission is normal, so a plain byte counter cannot tell a complete
    // object from one that lost a chunk and duplicated another.
    const size_t byte = index / 8u;
    const uint8_t mask = static_cast<uint8_t>(1u << (index % 8u));
    if ((jpeg_seen_[byte] & mask) != 0) {
        return;
    }
    jpeg_seen_[byte] = static_cast<uint8_t>(jpeg_seen_[byte] | mask);
    ++jpeg_chunks_seen_;
    jpeg_received_ += len;
}

void NavApp::handle_basemap_end(const tpath::Frame & frame)
{
    if (frame.payload.size() < TPATH_BASEMAP_END_SIZE) {
        return;
    }
    uint32_t id = 0;
    uint16_t crc = 0;
    std::memcpy(&id, frame.payload.data(), 4);
    std::memcpy(&crc, frame.payload.data() + 4, 2);
    (void)id;

    if (basemap_rejected_) {
        basemap_rejected_ = false;
        return;
    }
    if (jpeg_buffer_ == nullptr ||
        jpeg_chunk_count_ == 0 ||
        jpeg_chunks_seen_ != jpeg_chunk_count_ ||
        jpeg_received_ != jpeg_expected_) {
        Serial.println("[nav] the basemap transfer was incomplete");
        send_error(TPATH_ERR_TIMEOUT, "the basemap transfer was incomplete");
        return;
    }
    // Exactly the announced length: counting duplicates used to make this read
    // past the end of the allocation.
    const uint16_t computed = tpath_crc16(jpeg_buffer_, jpeg_expected_);
    if (computed != crc) {
        Serial.printf("[nav] basemap CRC %04x != %04x\n", computed, crc);
        send_error(TPATH_ERR_CRC, "the basemap CRC did not match");
        return;
    }

    // Allocate the RGB565 destination and hand the job to the worker. The
    // panel size is whatever the display reported at runtime: never assume
    // 466 or 468.
    const int w = map_w_ > 0 ? map_w_ : face_.panel_width();
    const int h = map_h_ > 0 ? map_h_ : face_.panel_height();
    if (w <= 0 || h <= 0) {
        Serial.println("[nav] the panel size is unknown");
        send_error(TPATH_ERR_STATE, "the panel size is unknown");
        return;
    }
    if (decoded_ != nullptr) {
        heap_caps_free(decoded_);
        decoded_ = nullptr;
    }
    decoded_ = static_cast<uint16_t *>(
        heap_caps_malloc(hw::rgb565_bytes(w, h), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (decoded_ == nullptr) {
        Serial.println("[nav] no memory for the decoded basemap");
        send_error(TPATH_ERR_NO_MEMORY, "no memory for the decoded basemap");
        return;
    }
    decoded_w_ = w;
    decoded_h_ = h;
    decode_requested_ = true;
}

bool NavApp::take_decode_request()
{
    if (!decode_requested_) {
        return false;
    }
    // Flip both flags together so the BLE task never sees a window where the
    // job was taken but not yet marked as running.
    decode_requested_ = false;
    decode_busy_ = true;
    return true;
}

void NavApp::run_decode_job()
{
    const uint8_t * jpeg = jpeg_buffer_;
    const size_t jpeg_len = jpeg_expected_;
    uint16_t * target = decoded_;
    const int w = decoded_w_;
    const int h = decoded_h_;

    const uint32_t started_ms = millis();
    bool ok = false;
    if (jpeg != nullptr && target != nullptr && jpeg_len > 0) {
        ok = hw::decode_jpeg_rgb565(jpeg, jpeg_len, target, w, h);
    }
    decode_ms_ = millis() - started_ms;
    decode_ok_ = ok;
    decode_busy_ = false;
    decode_done_ = true;
}

void NavApp::service_decode()
{
    if (!decode_done_) {
        return;
    }
    decode_done_ = false;
    if (!decode_ok_ || decoded_ == nullptr) {
        Serial.println("[nav] the basemap could not be decoded");
        // The buffer is useless now: give the PSRAM back instead of holding
        // 1.75 MB for a map that will never be drawn.
        if (decoded_ != nullptr) {
            heap_caps_free(decoded_);
            decoded_ = nullptr;
        }
        decoded_w_ = 0;
        decoded_h_ = 0;
        // BASEMAP_READY only reports that the bytes passed the CRC, so
        // without this the phone would believe it is navigating with a map
        // that was never decoded.
        model_.on_basemap_decoded(false);
        send_error(TPATH_ERR_JPEG_DECODE, "the basemap could not be decoded");
        return;
    }
    basemap_decode_ms_ = decode_ms_;
    // The face adopts the PSRAM buffer: it must not be copied a second time,
    // and the face must not outlive the buffer it draws from.
    if (!face_.set_basemap(decoded_, decoded_w_, decoded_h_, map_bounds_)) {
        heap_caps_free(decoded_);
    }
    decoded_ = nullptr;
    // The route may have arrived before the basemap: redraw it on top.
    face_.set_route(model_.route(), model_.route_bounds(),
                    model_.route_is_geometry_only());
    // Only now is the map really on the screen, so only now is it ready.
    model_.on_basemap_decoded(true);
    if (model_.take_basemap_ready_event()) {
        send_basemap_ready();
    }
    Serial.println("[nav] the basemap is ready");
}

void NavApp::send_hello_ack()
{
    tpath::HelloAck ack;
    ack.proto_version = TPATH_PROTO_VERSION;
    // A refused handshake still gets an answer: the phone is told accepted=0
    // and why, instead of waiting forever for a reply that never comes.
    const bool accepted = model_.hello_accepted();
    ack.accepted = accepted ? 1 : 0;
    ack.reason = accepted ? TPATH_REJECT_OK : TPATH_REJECT_BAD_VERSION;
    ack.watch_caps = TPATH_WATCH_CAP_PSRAM_8MB | TPATH_WATCH_CAP_JPEG_DECODE |
                     TPATH_WATCH_CAP_RGB565 | TPATH_WATCH_CAP_ROUTE_GEOM |
                     TPATH_WATCH_CAP_STEP_ICONS;
    ack.att_mtu = ble_.att_mtu();
    ack.credit_window = TPATH_DEFAULT_CREDIT_WINDOW;
    ack.watch_app_version = 0x0201;
    ack.free_psram_kb = static_cast<uint16_t>(
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u);
    tpath::Frame frame = tpath::make_hello_ack(ack);
    frame.seq = out_seq_++;
    ble_.send(frame);
}

void NavApp::send_route_ready()
{
    tpath::Frame frame = tpath::make_route_ready(
        model_.route_id(), static_cast<uint16_t>(model_.route().size()),
        static_cast<uint16_t>(route_decode_ms_));
    frame.seq = out_seq_++;
    ble_.send(frame);
    Serial.printf("[nav] route ready: %u points in %u ms\n",
                  static_cast<unsigned>(model_.route().size()),
                  static_cast<unsigned>(route_decode_ms_));
}

void NavApp::send_basemap_ready()
{
    tpath::Frame frame = tpath::make_basemap_ready(
        map_id_, static_cast<uint16_t>(basemap_decode_ms_), true);
    frame.seq = out_seq_++;
    ble_.send(frame);
}

void NavApp::send_error(uint16_t code, const char * text)
{
    tpath::Frame frame = tpath::make_error(
        code, 0, text != nullptr ? std::string(text) : std::string());
    frame.seq = out_seq_++;
    ble_.send(frame);
    Serial.printf("[nav] error %04x: %s\n", static_cast<unsigned>(code),
                  text != nullptr ? text : "");
}

void NavApp::send_state(uint32_t now_ms)
{
    tpath::StateMsg st;
    st.state = static_cast<uint8_t>(model_.state());
    st.reason = 0;
    st.battery_pct = 0;
    st.rssi_dbm = static_cast<int8_t>(ble_.rssi_dbm());
    st.free_psram_kb = static_cast<uint16_t>(
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u);
    st.free_dram_kb = static_cast<uint16_t>(
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024u);
    st.uptime_s = now_ms / 1000u;
    tpath::Frame frame = tpath::make_state(st);
    frame.seq = out_seq_++;
    ble_.send(frame);
}

void NavApp::on_tick(const AppContext & ctx)
{
    if (!started_) {
        return;
    }
    service_decode();
    // Everything the phone sent arrives here, on the main task.
    drain_pending();

    model_.tick(ctx.now_ms);

    // Keep the face in step with the model. The navigation screen only takes
    // over the watch face once there is something to navigate, so the base
    // firmware's own dial stays visible until a route arrives.
    const nav::State state = model_.state();
    const bool navigating =
        state == nav::State::RouteReady || state == nav::State::BasemapLoading ||
        state == nav::State::Navigating || state == nav::State::Degraded;
    // SET_VIEW reaches the model but used to stop there, so the watch stayed
    // north-up however the phone asked it to draw.
    face_.set_view_mode(model_.view_mode());
    face_.set_visible(navigating);
    face_.set_route(model_.route(), model_.route_bounds(),
                    model_.route_is_geometry_only());
    if (model_.has_fix()) {
        face_.set_position(model_.position(),
                           model_.bearing_deg_x10() / 10.0, true);
    }
    face_.update_hud(model_);

    if (ctx.now_ms - last_state_ms_ >= 1000u) {
        last_state_ms_ = ctx.now_ms;
        send_state(ctx.now_ms);
    }
    if (ctx.now_ms - last_ping_ms_ >= 5000u) {
        last_ping_ms_ = ctx.now_ms;
        tpath::Frame frame = tpath::make_ping(0xA5A5A5A5u);
        frame.seq = out_seq_++;
        ble_.send(frame);
    }
}

bool NavApp::on_button(ButtonId btn, ButtonEvent ev, const AppContext & ctx)
{
    (void)ctx;
    if (ev == ButtonEvent::ShortPress && btn == ButtonId::LeftA) {
        // Ask the phone for a fresh basemap centred on the driver.
        tpath::Frame frame = tpath::make_request(TPATH_REQ_RECENTER, 15);
        frame.seq = out_seq_++;
        ble_.send(frame);
        return true;
    }
    if (ev == ButtonEvent::LongPress && btn == ButtonId::RightB) {
        // Leave navigation and give the radio's memory back.
        on_exit();
        return true;
    }
    return false;
}

bool NavApp::on_touch(int16_t x, int16_t y, const AppContext & ctx)
{
    (void)ctx;
    tpath::Frame frame = tpath::make_ui_event(TPATH_UI_TAP, x, y);
    frame.seq = out_seq_++;
    ble_.send(frame);
    return true;
}

}  // namespace watch
