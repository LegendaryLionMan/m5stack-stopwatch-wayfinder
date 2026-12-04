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
    switch (event) {
    case hw::BleEvent::Connected:
        model_.clear_route();
        break;
    case hw::BleEvent::Disconnected:
        model_.enter_sleep();
        break;
    default:
        break;
    }
}

void NavApp::on_ble_frame(const tpath::Frame & frame)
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

    if (model_.take_hello_event()) {
        send_hello_ack();
    }
    if (model_.take_route_ready_event()) {
        route_decode_ms_ = millis() - route_decode_start_ms_;
        send_route_ready();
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
    if (jpeg_buffer_ != nullptr) {
        heap_caps_free(jpeg_buffer_);
        jpeg_buffer_ = nullptr;
    }
    jpeg_capacity_ = b.jpeg_len;
    jpeg_expected_ = b.jpeg_len;
    jpeg_received_ = 0;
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
    if (jpeg_buffer_ == nullptr) {
        return;
    }
    const size_t offset = static_cast<size_t>(index) * TPATH_MAX_CHUNK_PAYLOAD;
    if (offset + len > jpeg_capacity_) {
        return;
    }
    std::memcpy(jpeg_buffer_ + offset, data, len);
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

    if (jpeg_buffer_ == nullptr || jpeg_received_ < jpeg_expected_) {
        Serial.println("[nav] the basemap transfer was incomplete");
        send_error(TPATH_ERR_CRC, "the basemap transfer was incomplete");
        return;
    }
    const uint16_t computed =
        tpath_crc16(jpeg_buffer_, jpeg_received_);
    if (computed != crc) {
        Serial.printf("[nav] basemap CRC %04x != %04x\n", computed, crc);
        send_error(TPATH_ERR_CRC, "the basemap CRC did not match");
        return;
    }

    // Allocate the RGB565 destination and hand the job to the worker.
    const int w = map_w_ > 0 ? map_w_ : 468;
    const int h = map_h_ > 0 ? map_h_ : 468;
    if (decoded_ != nullptr) {
        heap_caps_free(decoded_);
        decoded_ = nullptr;
    }
    decoded_ = static_cast<uint16_t *>(
        heap_caps_malloc(hw::rgb565_bytes(w, h), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (decoded_ == nullptr) {
        Serial.println("[nav] no memory for the decoded basemap");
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
    decode_requested_ = false;
    return true;
}

void NavApp::run_decode_job()
{
    const uint8_t * jpeg = jpeg_buffer_;
    const size_t jpeg_len = jpeg_received_;
    uint16_t * target = decoded_;
    const int w = decoded_w_;
    const int h = decoded_h_;

    bool ok = false;
    if (jpeg != nullptr && target != nullptr && jpeg_len > 0) {
        ok = hw::decode_jpeg_rgb565(jpeg, jpeg_len, target, w, h);
    }
    decode_ok_ = ok;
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
    basemap_decode_ms_ = 25;  // measured by the worker in a later revision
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
    ack.accepted = 1;
    ack.reason = TPATH_REJECT_OK;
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

    model_.tick(ctx.now_ms);

    // Keep the face in step with the model. The navigation screen only takes
    // over the watch face once there is something to navigate, so the base
    // firmware's own dial stays visible until a route arrives.
    const nav::State state = model_.state();
    const bool navigating =
        state == nav::State::RouteReady || state == nav::State::BasemapLoading ||
        state == nav::State::Navigating || state == nav::State::Degraded;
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
