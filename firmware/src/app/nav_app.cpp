// nav_app.cpp — Wayfinder v2 navigation application (4 modes + NVS + USB hub).
//
// SPDX-License-Identifier: MIT
#include "app/nav_app.h"

#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lvgl.h>
#include <sys/time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "hw/device_jpeg.h"

namespace watch {
namespace {

bool s_session_active = false;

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

void decode_task(void * arg)
{
    NavApp * app = static_cast<NavApp *>(arg);
    for (;;) {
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
    feedback_.stop();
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

void NavApp::log_event(const char * msg)
{
    if (!msg) return;
    size_t idx = 0;
    if (log_count_ < kMaxLogs) {
        idx = (log_head_ + log_count_) % kMaxLogs;
        ++log_count_;
    } else {
        idx = log_head_;
        log_head_ = (log_head_ + 1) % kMaxLogs;
    }
    std::snprintf(logs_[idx], sizeof(logs_[idx]), "%s", msg);
}

void NavApp::apply_config_runtime()
{
    clamp_nav_config(config_);
#ifndef _WIN32
    setenv("TZ", config_.tz, 1);
    tzset();
#endif
    req_zoom_ = config_.default_zoom;
    face_.set_metric(config_.metric_units);
    face_.set_night_mode(config_.theme == 1);
    feedback_.apply_config(config_);
}

uint8_t NavApp::desired_brightness(const AppContext & ctx) const
{
    const int base = ctx.usb_powered ? config_.usb_brightness : config_.bat_brightness;
    return static_cast<uint8_t>(std::max(30, std::min(255, base + bright_offset_)));
}

void NavApp::on_start(const AppContext & ctx)
{
    if (started_) return;
    started_ = true;
    last_tick_ms_ = ctx.now_ms;

    if (!load_nav_config(config_)) {
        reset_nav_config(config_);
        log_event("Loaded default Wayfinder v2 config");
    } else {
        log_event("Loaded NVS config");
    }

    if (!face_.create(lv_screen_active())) {
        Serial.println("[nav] the face could not be created");
        return;
    }
    apply_config_runtime();
    face_.set_mode(static_cast<ui::NavScreenMode>(config_.default_mode));
    face_.set_navigating(false);
    face_.set_visible(true);

    static TaskHandle_t task = nullptr;
    if (task == nullptr) {
        xTaskCreatePinnedToCore(decode_task, "nav_jpeg", 4096, this, 2, &task, 0);
    }

    hw::BleConfig ble_cfg;
    ble_cfg.device_name = "M5StopWatch";
    ble_cfg.credit_window = TPATH_DEFAULT_CREDIT_WINDOW;
    ble_cfg.att_mtu = 517;
    if (!ble_.begin(ble_cfg,
                    [this](const tpath::Frame & f) { on_ble_frame(f); },
                    [this](hw::BleEvent e) { on_ble_event(e); })) {
        Serial.println("[nav] the BLE radio did not start");
        log_event("BLE start failed");
        return;
    }
    s_session_active = true;
    log_event("Wayfinder v2 BLE advertising");
    Serial.println("[nav] navigation session started");
}

void NavApp::on_exit()
{
    // Intentionally return to Wayfinder Standby rather than exposing Casio.
    return_to_standby();
}

void NavApp::return_to_standby()
{
    model_.clear_route();
    face_.clear();
    face_.set_navigating(false);
    face_.set_visible(true);
    last_pre_step_idx_ = -1;
    last_imm_step_idx_ = -1;
    last_arrival_fired_ = false;
    last_cam_on_ = false;
    feedback_.play_mode_click();
    log_event("Returned to Standby");
}

void NavApp::release_radio()
{
    if (!s_session_active) return;
    ble_.stop();
    s_session_active = false;
    Serial.println("[nav] the BLE radio was released");
}

void NavApp::on_sleep() {}
void NavApp::on_wake() {}

void NavApp::on_ble_event(hw::BleEvent event)
{
    switch (event) {
    case hw::BleEvent::Connected: pending_connected_ = true; break;
    case hw::BleEvent::Disconnected: pending_disconnected_ = true; break;
    default: break;
    }
}

void NavApp::on_ble_frame(const tpath::Frame & frame)
{
    std::lock_guard<std::mutex> guard(pending_lock_);
    pending_frames_.push_back(frame);
}

void NavApp::drain_pending()
{
    if (pending_connected_) {
        pending_connected_ = false;
        ble_connected_ = true;
        have_ack_ = false;
        ack_seq_ = 0;
        ack_bitmap_ = 0;
        model_.clear_route();
        face_.clear();
        feedback_.play_ble_linked();
        log_event("Phone connected");
    }
    if (pending_disconnected_) {
        pending_disconnected_ = false;
        ble_connected_ = false;
        std::lock_guard<std::mutex> guard(pending_lock_);
        pending_frames_.clear();
        model_.enter_sleep();
        face_.clear();
        log_event("Phone disconnected");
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
    if (have_ack_) {
        const uint16_t delta = static_cast<uint16_t>(frame.seq - ack_seq_);
        if (delta > 0 && delta < 32) {
            ack_bitmap_ |= (1u << (delta - 1));
        }
    }

    if (frame.type == TPATH_MSG_HELLO) {
        tpath::Hello h;
        if (tpath::parse_hello(frame, h)) {
            const char * tz_tag = std::strstr(h.name.c_str(), "|TZ");
            if (tz_tag != nullptr) {
                char * endp = nullptr;
                const long off_min = std::strtol(tz_tag + 3, &endp, 10);
                if (endp != tz_tag + 3 && off_min >= -720 && off_min <= 840) {
                    face_.set_tz_offset_min(static_cast<int>(off_min));
                    // POSIX TZ sign is inverted relative to UTC offset (UTC+1 -> UTC-1:00).
                    const long abs_m = std::labs(off_min);
                    const char posix_sign = (off_min > 0) ? '-' : '+';
                    if (off_min == 0) {
                        std::snprintf(config_.tz, sizeof(config_.tz), "UTC0");
                    } else {
                        std::snprintf(config_.tz, sizeof(config_.tz), "UTC%c%ld:%02ld",
                                      posix_sign, abs_m / 60, abs_m % 60);
                    }
#ifndef _WIN32
                    setenv("TZ", config_.tz, 1);
                    tzset();
#endif
                    log_event("TZ synced from phone");
                }
            }
        }
    }
    if (frame.type == TPATH_MSG_FIX) {
        tpath::Fix fx;
        if (tpath::parse_fix(frame, fx)) {
            if (fx.unix_time >= 1577836800u) {
                const time_t now_sys = std::time(nullptr);
                const long long diff = std::llabs(static_cast<long long>(fx.unix_time) -
                                                  static_cast<long long>(now_sys));
                if (now_sys < 1577836800 || diff > 60) {
                    const time_t epoch_t = static_cast<time_t>(fx.unix_time);
#ifndef _WIN32
                    struct timeval tv{};
                    tv.tv_sec = epoch_t;
                    settimeofday(&tv, nullptr);
                    setenv("TZ", config_.tz, 1);
                    tzset();
#endif
                    if (M5.Rtc.isEnabled()) {
                        struct tm utc{};
#ifdef _WIN32
                        if (gmtime_s(&utc, &epoch_t) == 0) M5.Rtc.setDateTime(&utc);
#else
                        if (gmtime_r(&epoch_t, &utc) != nullptr) M5.Rtc.setDateTime(&utc);
#endif
                    }
                }
            }
            if ((fx.flags & TPATH_FIX_HAS_BEARING) != 0) {
                double target_deg = static_cast<double>(fx.bearing_deg_x10) / 10.0;
                target_deg = std::fmod(target_deg, 360.0);
                if (target_deg < 0.0) target_deg += 360.0;
                double phone_moved = 999.0;
                if (last_phone_bearing_deg_ >= 0.0) {
                    phone_moved = std::fabs(target_deg - last_phone_bearing_deg_);
                    if (phone_moved > 180.0) phone_moved = 360.0 - phone_moved;
                }
                last_phone_bearing_deg_ = target_deg;
                // Only pull the watch compass when phone actually turned (>=3 deg)
                // or rider is moving (>=7.2 km/h), so a stationary phone on a desk
                // never snaps the watch gyro compass back.
                if (!have_phone_heading_) {
                    fused_heading_deg_ = target_deg;
                    have_phone_heading_ = true;
                } else if (phone_moved >= 3.0 || fx.speed_cms >= 200) {
                    double delta = target_deg - fused_heading_deg_;
                    while (delta > 180.0) delta -= 360.0;
                    while (delta < -180.0) delta += 360.0;
                    fused_heading_deg_ += (std::fabs(delta) > 45.0) ? delta : (delta * 0.4);
                    fused_heading_deg_ = std::fmod(fused_heading_deg_, 360.0);
                    if (fused_heading_deg_ < 0.0) fused_heading_deg_ += 360.0;
                }
            }
        }
    }
    if (frame.type == TPATH_MSG_ROUTE_META) {
        route_decode_start_ms_ = millis();
        last_pre_step_idx_ = -1;
        last_imm_step_idx_ = -1;
        last_arrival_fired_ = false;
    }
    if (frame.type == TPATH_MSG_BASEMAP_BEGIN) {
        handle_basemap_begin(frame);
    } else if (frame.type == TPATH_MSG_BASEMAP_CHUNK) {
        handle_basemap_chunk(frame);
    } else if (frame.type == TPATH_MSG_BASEMAP_END) {
        handle_basemap_end(frame);
    }

    model_.on_frame(frame);
    if (frame.type == TPATH_MSG_ROUTE_CLEAR) {
        face_.clear();
        last_pre_step_idx_ = -1;
        last_imm_step_idx_ = -1;
        last_arrival_fired_ = false;
        last_cam_on_ = false;
        log_event("Route cleared");
    }

    if (frame.type == TPATH_MSG_HAZARD) {
        tpath::Hazard hazard;
        if (tpath::parse_hazard(frame, hazard)) {
            Serial.printf("[nav] hazard kind=%u limit=%u km/h distance=%u m\n",
                          static_cast<unsigned>(hazard.kind),
                          static_cast<unsigned>(hazard.speed_limit_kmh),
                          static_cast<unsigned>(hazard.distance_m));
        }
    }

    if (model_.take_hello_event()) send_hello_ack();
    if (model_.take_route_ready_event()) {
        route_decode_ms_ = millis() - route_decode_start_ms_;
        send_route_ready();
        log_event("Route ready");
    }
    const uint16_t err = model_.take_error_event();
    if (err != 0) send_error(err, error_text(err));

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
                while (advance < 32 && (ack_bitmap_ & (1u << advance))) ++advance;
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
    if (!tpath::parse_basemap_begin(frame, b)) return;
    if (decode_requested_ || decode_busy_) {
        basemap_rejected_ = true;
        send_error(TPATH_ERR_STATE, "a basemap is still decoding");
        return;
    }
    basemap_rejected_ = false;
    if (jpeg_buffer_) {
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
        if (!jpeg_buffer_ && b.jpeg_len <= 96u * 1024u) {
            jpeg_buffer_ = static_cast<uint8_t *>(
                heap_caps_malloc(b.jpeg_len, MALLOC_CAP_8BIT));
        }
        if (!jpeg_buffer_) {
            jpeg_capacity_ = 0;
            send_error(TPATH_ERR_NO_MEMORY, "no memory for the basemap");
        }
    }
}

void NavApp::handle_basemap_chunk(const tpath::Frame & frame)
{
    uint16_t index = 0, count = 0;
    const uint8_t * data = nullptr;
    size_t len = 0;
    if (!tpath::parse_chunk(frame, index, count, data, len)) return;
    if (basemap_rejected_ || !jpeg_buffer_) return;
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
    if (offset + len > jpeg_capacity_) return;
    std::memcpy(jpeg_buffer_ + offset, data, len);

    const size_t byte = index / 8u;
    const uint8_t mask = static_cast<uint8_t>(1u << (index % 8u));
    if (jpeg_seen_[byte] & mask) return;
    jpeg_seen_[byte] = static_cast<uint8_t>(jpeg_seen_[byte] | mask);
    ++jpeg_chunks_seen_;
    jpeg_received_ += len;
}

void NavApp::handle_basemap_end(const tpath::Frame & frame)
{
    if (frame.payload.size() < TPATH_BASEMAP_END_SIZE) return;
    uint32_t id = 0;
    uint16_t crc = 0;
    std::memcpy(&id, frame.payload.data(), 4);
    std::memcpy(&crc, frame.payload.data() + 4, 2);
    (void)id;

    if (basemap_rejected_) {
        basemap_rejected_ = false;
        return;
    }
    if (!jpeg_buffer_ || jpeg_chunk_count_ == 0 ||
        jpeg_chunks_seen_ != jpeg_chunk_count_ ||
        jpeg_received_ != jpeg_expected_) {
        send_error(TPATH_ERR_TIMEOUT, "the basemap transfer was incomplete");
        return;
    }
    const uint16_t computed = tpath_crc16(jpeg_buffer_, jpeg_expected_);
    if (computed != crc) {
        send_error(TPATH_ERR_CRC, "the basemap CRC did not match");
        return;
    }
    const int w = map_w_ > 0 ? map_w_ : face_.panel_width();
    const int h = map_h_ > 0 ? map_h_ : face_.panel_height();
    if (w <= 0 || h <= 0) {
        send_error(TPATH_ERR_STATE, "the panel size is unknown");
        return;
    }
    if (decoded_) {
        heap_caps_free(decoded_);
        decoded_ = nullptr;
    }
    decoded_ = static_cast<uint16_t *>(
        heap_caps_malloc(hw::rgb565_bytes(w, h), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!decoded_) {
        send_error(TPATH_ERR_NO_MEMORY, "no memory for the decoded basemap");
        return;
    }
    decoded_w_ = w;
    decoded_h_ = h;
    decode_requested_ = true;
}

bool NavApp::take_decode_request()
{
    if (!decode_requested_) return false;
    decode_requested_ = false;
    decode_busy_ = true;
    return true;
}

void NavApp::run_decode_job()
{
    const uint32_t t0 = millis();
    bool ok = false;
    if (jpeg_buffer_ && decoded_ && jpeg_expected_ > 0) {
        ok = hw::decode_jpeg_rgb565(jpeg_buffer_, jpeg_expected_, decoded_, decoded_w_, decoded_h_);
    }
    decode_ms_ = millis() - t0;
    decode_ok_ = ok;
    decode_busy_ = false;
    decode_done_ = true;
}

void NavApp::service_decode()
{
    if (!decode_done_) return;
    decode_done_ = false;
    if (!decode_ok_ || !decoded_) {
        if (decoded_) { heap_caps_free(decoded_); decoded_ = nullptr; }
        decoded_w_ = decoded_h_ = 0;
        model_.on_basemap_decoded(false);
        send_error(TPATH_ERR_JPEG_DECODE, "the basemap could not be decoded");
        return;
    }
    basemap_decode_ms_ = decode_ms_;
    if (!face_.set_basemap(decoded_, decoded_w_, decoded_h_, map_bounds_)) {
        heap_caps_free(decoded_);
    }
    decoded_ = nullptr;
    face_.set_route(model_.route(), model_.route_bounds(), model_.route_is_geometry_only());
    model_.on_basemap_decoded(true);
    if (model_.take_basemap_ready_event()) send_basemap_ready();
    log_event("Basemap ready");
    Serial.println("[nav] the basemap is ready");
}

void NavApp::service_alerts(uint32_t now_ms)
{
    const nav::StepInfo * step = model_.next_step();
    if (step != nullptr && model_.has_route()) {
        const double d = model_.distance_to_next_step_m();
        if (step->maneuver == TPATH_MAN_ARRIVE && d >= 0.0 && d <= 30.0 && !last_arrival_fired_) {
            last_arrival_fired_ = true;
            feedback_.play_arrival();
            log_event("Alert: arrival");
        } else if (d >= 0.0 && d <= config_.imminent_m && last_imm_step_idx_ != step->index) {
            last_imm_step_idx_ = step->index;
            feedback_.play_turn_imminent(step->maneuver);
        } else if (d >= 0.0 && d <= config_.pre_turn_m && last_pre_step_idx_ != step->index) {
            last_pre_step_idx_ = step->index;
            feedback_.play_turn_pre(step->maneuver);
        }
    }

    const bool cam_on = model_.hazard().kind != TPATH_HAZARD_NONE;
    if (cam_on && !last_cam_on_ && config_.camera_alert) {
        feedback_.play_speed_camera();
        log_event("Alert: speed camera");
    }
    last_cam_on_ = cam_on;

    if (config_.offroute_alert && model_.off_route(60.0) &&
        (now_ms - last_offroute_ms_ >= 15000u)) {
        last_offroute_ms_ = now_ms;
        feedback_.play_off_route();
        log_event("Alert: off route");
    }
}

void NavApp::request_zoom_change(int delta, uint32_t now_ms)
{
    const int next_step = std::max(-2, std::min(2, face_.zoom_step() + delta));
    face_.set_zoom_step(next_step, now_ms);
    req_zoom_ = std::max(13, std::min(18, 15 + next_step));
    tpath::Frame frame = tpath::make_request(TPATH_REQ_RECENTER, static_cast<uint16_t>(req_zoom_));
    frame.seq = out_seq_++;
    ble_.send(frame);
    feedback_.play_mode_click();
}

void NavApp::send_hello_ack()
{
    tpath::HelloAck ack;
    ack.proto_version = TPATH_PROTO_VERSION;
    const bool accepted = model_.hello_accepted();
    ack.accepted = accepted ? 1 : 0;
    ack.reason = accepted ? TPATH_REJECT_OK : TPATH_REJECT_BAD_VERSION;
    ack.watch_caps = TPATH_WATCH_CAP_PSRAM_8MB | TPATH_WATCH_CAP_JPEG_DECODE |
                     TPATH_WATCH_CAP_RGB565 | TPATH_WATCH_CAP_ROUTE_GEOM |
                     TPATH_WATCH_CAP_STEP_ICONS;
    ack.att_mtu = ble_.att_mtu();
    ack.credit_window = TPATH_DEFAULT_CREDIT_WINDOW;
    ack.watch_app_version = 0x0202;
    ack.free_psram_kb = static_cast<uint16_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u);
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
}

void NavApp::send_state(uint32_t now_ms)
{
    tpath::StateMsg st;
    st.state = static_cast<uint8_t>(model_.state());
    st.reason = 0;
    st.battery_pct = 0;
    st.rssi_dbm = static_cast<int8_t>(ble_.rssi_dbm());
    st.free_psram_kb = static_cast<uint16_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024u);
    st.free_dram_kb = static_cast<uint16_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024u);
    st.uptime_s = now_ms / 1000u;
    tpath::Frame frame = tpath::make_state(st);
    frame.seq = out_seq_++;
    ble_.send(frame);
}

void NavApp::on_tick(const AppContext & ctx)
{
    if (!started_) return;
    const uint32_t dt_ms = ctx.now_ms - last_tick_ms_;
    last_tick_ms_ = ctx.now_ms;
    if (ctx.now_ms > 3000u && dt_ms > max_loop_dt_ms_ && dt_ms < 60000u) {
        max_loop_dt_ms_ = dt_ms;
    }
    face_.set_now_ms(ctx.now_ms);
    last_gyro_yaw_dps_ = std::isfinite(ctx.gyro_yaw_dps) ? ctx.gyro_yaw_dps : 0.0f;

    feedback_.tick(ctx.now_ms);
    service_decode();
    drain_pending();
    model_.tick(ctx.now_ms);

    // Lean-angle tracking & peak record (clamped so desk/upside-down noise cannot wrap to +-180).
    lean_cur_deg_ = std::max(-65.0f, std::min(65.0f, ctx.lean_deg - lean_zero_deg_));
    if (lean_cur_deg_ < 0.0f && -lean_cur_deg_ > lean_peak_left_) {
        lean_peak_left_ = -lean_cur_deg_;
    } else if (lean_cur_deg_ > 0.0f && lean_cur_deg_ > lean_peak_right_) {
        lean_peak_right_ = lean_cur_deg_;
    }

    // Live compass fusion: integrate watch BMI270 yaw gyro between phone updates.
    if (!stress_active_ && dt_ms > 0 && dt_ms < 500u && std::fabs(last_gyro_yaw_dps_) > 1.8f) {
        fused_heading_deg_ -= static_cast<double>(last_gyro_yaw_dps_) * (static_cast<double>(dt_ms) / 1000.0);
        if (!std::isfinite(fused_heading_deg_)) fused_heading_deg_ = 0.0;
        fused_heading_deg_ = std::fmod(fused_heading_deg_, 360.0);
        if (fused_heading_deg_ < 0.0) fused_heading_deg_ += 360.0;
    }

    // Max speed & trip stopwatch.
    const uint16_t cur_kmh = static_cast<uint16_t>(
        std::lround((static_cast<double>(model_.speed_cms()) / 100.0) * 3.6));
    if (cur_kmh > max_kmh_) max_kmh_ = cur_kmh;
    if (trip_running_ && dt_ms < 5000u) {
        trip_elapsed_ms_ += dt_ms;
        trip_distance_m_ += (static_cast<double>(model_.speed_cms()) / 100.0) * (dt_ms / 1000.0);
    }

    // Standby burn-in shift once per minute when on battery.
    const uint32_t cur_min = ctx.now_ms / 60000u;
    if (!ctx.usb_powered && cur_min != last_shift_min_) {
        last_shift_min_ = cur_min;
        static const int8_t kShifts[4][2] = {{0, 0}, {3, 0}, {0, 3}, {-3, 0}};
        face_.set_standby_shift(kShifts[cur_min & 3][0], kShifts[cur_min & 3][1]);
    } else if (ctx.usb_powered) {
        face_.set_standby_shift(0, 0);
    }

    // Auto theme switch (night between 20:00 and 06:59 when theme == 2).
    if (config_.theme == 2) {
        const std::time_t now_sys = std::time(nullptr);
        struct tm lt{};
#ifdef _WIN32
        const bool ok = (now_sys >= 1577836800 && localtime_s(&lt, &now_sys) == 0);
#else
        const bool ok = (now_sys >= 1577836800 && localtime_r(&now_sys, &lt) != nullptr);
#endif
        if (ok) {
            face_.set_night_mode(lt.tm_hour >= 20 || lt.tm_hour < 7);
        }
    }

    const nav::State state = model_.state();
    const bool has_content = model_.has_route() || model_.basemap().valid;
    const bool navigating =
        stress_active_ ||
        (has_content &&
         (state == nav::State::RouteReady || state == nav::State::BasemapLoading ||
          state == nav::State::Navigating || state == nav::State::Degraded));

    face_.set_view_mode(model_.view_mode());
    face_.set_navigating(navigating);
    face_.set_visible(true);
    face_.set_heading_deg(fused_heading_deg_);
    face_.set_route(model_.route(), model_.route_bounds(), model_.route_is_geometry_only());
    if (model_.has_fix()) {
        face_.set_position(model_.position(), fused_heading_deg_, true);
    }
    face_.update_hud(model_);

    ui::TelemetryData td;
    td.lean_deg = lean_cur_deg_;
    td.peak_left_deg = lean_peak_left_;
    td.peak_right_deg = lean_peak_right_;
    td.trip_s = trip_elapsed_ms_ / 1000u;
    td.trip_m = trip_distance_m_;
    td.trip_running = trip_running_;
    td.max_kmh = max_kmh_;
    td.battery_pct = ctx.battery_pct;
    td.battery_valid = ctx.battery_valid;
    td.usb_powered = ctx.usb_powered;
    td.sound_on = config_.sound_enabled;
    td.ble_connected = ble_connected_;
    td.now_ms = ctx.now_ms;
    face_.update_telemetry(td);

    if (navigating) {
        service_alerts(ctx.now_ms);
    }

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
    const bool nav = face_.navigating();
    const ui::NavScreenMode m = face_.mode();

    if (btn == ButtonId::RightB) {
        if (ev == ButtonEvent::LongPress) {
            if (nav) return_to_standby();
            return true;  // Never open Casio!
        }
        if (ev == ButtonEvent::ShortPress) {
            if (nav) {
                face_.cycle_mode(1);
                feedback_.play_mode_click();
            } else {
                face_.set_night_mode(!face_.night_mode());
                feedback_.play_mode_click();
            }
            return true;
        }
        return true;
    }

    // LeftA
    if (ev == ButtonEvent::LongPress) {
        if (nav && m == ui::NavScreenMode::Telemetry) {
            lean_zero_deg_ = ctx.lean_deg;
            lean_peak_left_ = 0.0f;
            lean_peak_right_ = 0.0f;
            trip_elapsed_ms_ = 0;
            trip_distance_m_ = 0.0;
            max_kmh_ = 0;
            feedback_.play_mode_click();
            log_event("Lean zeroed & trip reset");
        } else {
            tpath::Frame frame = tpath::make_request(TPATH_REQ_RECENTER, static_cast<uint16_t>(req_zoom_));
            frame.seq = out_seq_++;
            ble_.send(frame);
            feedback_.play_mode_click();
        }
        return true;
    }

    if (ev == ButtonEvent::ShortPress) {
        if (!nav) {
            bright_offset_ = (bright_offset_ >= 0) ? -40 : 0;
            M5.Display.setBrightness(desired_brightness(ctx));
            feedback_.play_mode_click();
        } else if (m == ui::NavScreenMode::Map) {
            // 0 -> +1 -> +2 -> -1 -> -2 -> 0
            const int next = (face_.zoom_step() == 0) ? 1
                             : (face_.zoom_step() == 1 ? 2
                                : (face_.zoom_step() == 2 ? -1
                                   : (face_.zoom_step() == -1 ? -2 : 0)));
            request_zoom_change(next - face_.zoom_step(), ctx.now_ms);
        } else if (m == ui::NavScreenMode::Telemetry) {
            trip_running_ = !trip_running_;
            feedback_.play_mode_click();
        } else {
            config_.sound_enabled = !config_.sound_enabled;
            feedback_.apply_config(config_);
            save_nav_config(config_);
            feedback_.play_mode_click();
        }
        return true;
    }
    return true;
}

bool NavApp::on_touch(int16_t x, int16_t y, const AppContext & ctx)
{
    return on_gesture(TouchGesture::Tap, x, y, ctx);
}

bool NavApp::on_gesture(TouchGesture gesture, int16_t x, int16_t y,
                        const AppContext & ctx)
{
    const bool nav = face_.navigating();
    const ui::NavScreenMode m = face_.mode();

    if (gesture == TouchGesture::SwipeLeft || gesture == TouchGesture::SwipeRight) {
        if (nav) {
            face_.cycle_mode(gesture == TouchGesture::SwipeLeft ? 1 : -1);
            feedback_.play_mode_click();
        } else {
            face_.set_night_mode(!face_.night_mode());
            feedback_.play_mode_click();
        }
        return true;
    }
    if (gesture == TouchGesture::PinchOut || gesture == TouchGesture::PinchIn) {
        if (nav && m == ui::NavScreenMode::Map) {
            request_zoom_change(gesture == TouchGesture::PinchOut ? 1 : -1, ctx.now_ms);
        }
        return true;
    }
    if (gesture == TouchGesture::SwipeUp || gesture == TouchGesture::SwipeDown) {
        const bool up = (gesture == TouchGesture::SwipeUp);
        if (nav && m == ui::NavScreenMode::Map) {
            request_zoom_change(up ? 1 : -1, ctx.now_ms);
        } else if (nav && m == ui::NavScreenMode::Telemetry) {
            lean_peak_left_ = 0.0f;
            lean_peak_right_ = 0.0f;
            trip_elapsed_ms_ = 0;
            trip_distance_m_ = 0.0;
            max_kmh_ = 0;
            feedback_.play_mode_click();
        } else {
            bright_offset_ = std::max(-80, std::min(60, bright_offset_ + (up ? 25 : -25)));
            M5.Display.setBrightness(desired_brightness(ctx));
        }
        return true;
    }

    // Tap
    if (nav && m == ui::NavScreenMode::Telemetry) {
        const ui::TelemetryAction act = face_.hit_test_telemetry(x, y);
        if (act == ui::TelemetryAction::ToggleTheme) {
            face_.set_night_mode(!face_.night_mode());
            config_.theme = face_.night_mode() ? 1 : 0;
            save_nav_config(config_);
            feedback_.play_mode_click();
            return true;
        }
        if (act == ui::TelemetryAction::ToggleSound) {
            config_.sound_enabled = !config_.sound_enabled;
            feedback_.apply_config(config_);
            save_nav_config(config_);
            feedback_.play_mode_click();
            return true;
        }
        if (act == ui::TelemetryAction::ZeroLean) {
            lean_zero_deg_ = ctx.lean_deg;
            lean_peak_left_ = 0.0f;
            lean_peak_right_ = 0.0f;
            feedback_.play_mode_click();
            log_event("Lean angle zeroed");
            return true;
        }
    }

    tpath::Frame frame = tpath::make_ui_event(TPATH_UI_TAP, x, y);
    frame.seq = out_seq_++;
    ble_.send(frame);
    return true;
}

bool NavApp::take_erase_coredump_request()
{
    if (!erase_coredump_req_) return false;
    erase_coredump_req_ = false;
    return true;
}

void NavApp::poll_serial(const AppContext & ctx)
{
    while (Serial.available() > 0) {
        const int ch = Serial.read();
        if (ch < 0) break;
        if (ch == '\n') {
            if (!serial_overflow_ && serial_len_ > 0) {
                if (serial_buf_[serial_len_ - 1] == '\r') --serial_len_;
                serial_buf_[serial_len_] = '\0';
                process_serial_line(serial_buf_, serial_len_, ctx);
            }
            serial_len_ = 0;
            serial_overflow_ = false;
            continue;
        }
        if (serial_overflow_) continue;
        if (serial_len_ + 1 >= kSerialCap) {
            serial_overflow_ = true;
            continue;
        }
        serial_buf_[serial_len_++] = static_cast<char>(ch);
    }
}

void NavApp::process_serial_line(const char * line, size_t len, const AppContext & ctx)
{
    if (!line || len < 2 || line[0] != '{') return;

    auto has_cmd = [&](const char * name) -> bool {
        char needle[40];
        std::snprintf(needle, sizeof(needle), "\"cmd\":\"%s\"", name);
        if (std::strstr(line, needle) != nullptr) return true;
        std::snprintf(needle, sizeof(needle), "\"cmd\": \"%s\"", name);
        return std::strstr(line, needle) != nullptr;
    };

    if (has_cmd("ping")) {
        Serial.println("@JSON:{\"ok\":true,\"cmd\":\"ping\",\"board\":\"M5StopWatch\",\"app\":\"wayfinder\",\"fw_version\":\"2.0.0\"}");
        return;
    }
    if (has_cmd("get_status")) {
        Serial.printf(
            "@JSON:{\"ok\":true,\"cmd\":\"get_status\",\"fw_version\":\"2.0.0\","
            "\"battery_pct\":%u,\"battery_valid\":%s,\"battery_mv\":%u,\"vbus_mv\":%u,"
            "\"usb_powered\":%s,\"dram_kb\":%u,\"psram_kb\":%u,"
            "\"ble_connected\":%s,\"mode\":%u,\"navigating\":%s,"
            "\"lean_deg\":%.1f,\"peak_left\":%.1f,\"peak_right\":%.1f,"
            "\"heading_deg\":%.1f,\"gyro_yaw_dps\":%.1f,"
            "\"compass_us\":%lu,\"max_compass_us\":%lu,\"compass_frames\":%lu,"
            "\"lean_us\":%lu,\"max_loop_ms\":%lu,"
            "\"max_kmh\":%u,\"coredump\":%s}\n",
            static_cast<unsigned>(ctx.battery_pct),
            ctx.battery_valid ? "true" : "false",
            static_cast<unsigned>(ctx.battery_mv),
            static_cast<unsigned>(ctx.vbus_mv),
            ctx.usb_powered ? "true" : "false",
            static_cast<unsigned>(ctx.free_dram_kb),
            static_cast<unsigned>(ctx.free_psram_kb),
            ble_connected_ ? "true" : "false",
            static_cast<unsigned>(face_.mode()),
            face_.navigating() ? "true" : "false",
            static_cast<double>(lean_cur_deg_),
            static_cast<double>(lean_peak_left_),
            static_cast<double>(lean_peak_right_),
            fused_heading_deg_,
            static_cast<double>(last_gyro_yaw_dps_),
            static_cast<unsigned long>(face_.last_compass_us()),
            static_cast<unsigned long>(face_.max_compass_us()),
            static_cast<unsigned long>(face_.compass_frames()),
            static_cast<unsigned long>(face_.last_lean_us()),
            static_cast<unsigned long>(max_loop_dt_ms_),
            static_cast<unsigned>(max_kmh_),
            ctx.coredump_present ? "true" : "false");
        return;
    }
    if (has_cmd("stress_compass")) {
        if (std::strstr(line, "\"exit_stress\":true") != nullptr) {
            stress_active_ = false;
            Serial.println("@JSON:{\"ok\":true,\"cmd\":\"stress_compass\",\"stress\":false}");
            return;
        }
        if (std::strstr(line, "\"reset_perf\":true") != nullptr) {
            face_.reset_perf_stats();
            max_loop_dt_ms_ = 0;
        }
        if (std::strstr(line, "\"enter\":true") != nullptr) {
            stress_active_ = true;
            face_.set_navigating(true);
            face_.set_mode(ui::NavScreenMode::Compass);
        }
        const char * hp = std::strstr(line, "\"hdg\"");
        if (hp != nullptr) {
            hp = std::strchr(hp, ':');
            if (hp != nullptr) {
                double h = std::strtod(hp + 1, nullptr);
                if (std::isfinite(h)) {
                    h = std::fmod(h, 360.0);
                    if (h < 0.0) h += 360.0;
                    fused_heading_deg_ = h;
                    face_.set_heading_deg(h);
                }
            }
        }
        face_.update_hud(model_);
        Serial.printf(
            "@JSON:{\"ok\":true,\"cmd\":\"stress_compass\",\"hdg\":%.1f,"
            "\"compass_us\":%lu,\"max_compass_us\":%lu,\"frames\":%lu,\"max_loop_ms\":%lu}\n",
            fused_heading_deg_,
            static_cast<unsigned long>(face_.last_compass_us()),
            static_cast<unsigned long>(face_.max_compass_us()),
            static_cast<unsigned long>(face_.compass_frames()),
            static_cast<unsigned long>(max_loop_dt_ms_));
        return;
    }
    if (has_cmd("get_nav_config")) {
        char buf[384];
        if (format_nav_config_json(config_, buf, sizeof(buf))) {
            Serial.printf("@JSON:{\"ok\":true,\"cmd\":\"get_nav_config\",\"config\":%s}\n", buf);
        } else {
            Serial.println("@JSON:{\"ok\":false,\"cmd\":\"get_nav_config\"}");
        }
        return;
    }
    if (has_cmd("set_nav_config")) {
        NavConfig next = config_;
        const bool ok = parse_nav_config_json(line, len, next) && save_nav_config(next);
        if (ok) {
            config_ = next;
            apply_config_runtime();
            M5.Display.setBrightness(desired_brightness(ctx));
            log_event("Config saved via USB");
        }
        Serial.printf("@JSON:{\"ok\":%s,\"cmd\":\"set_nav_config\"}\n", ok ? "true" : "false");
        return;
    }
    if (has_cmd("sync_time")) {
        const char * p = std::strstr(line, "\"epoch\"");
        if (p != nullptr) {
            p = std::strchr(p, ':');
            if (p != nullptr) {
                const long long ep = std::strtoll(p + 1, nullptr, 10);
                if (ep >= 1577836800LL) {
                    const time_t epoch_t = static_cast<time_t>(ep);
#ifndef _WIN32
                    struct timeval tv{};
                    tv.tv_sec = epoch_t;
                    settimeofday(&tv, nullptr);
                    setenv("TZ", config_.tz, 1);
                    tzset();
#endif
                    if (M5.Rtc.isEnabled()) {
                        struct tm utc{};
#ifdef _WIN32
                        if (gmtime_s(&utc, &epoch_t) == 0) M5.Rtc.setDateTime(&utc);
#else
                        if (gmtime_r(&epoch_t, &utc) != nullptr) M5.Rtc.setDateTime(&utc);
#endif
                    }
                    log_event("Clock synced via USB");
                    Serial.println("@JSON:{\"ok\":true,\"cmd\":\"sync_time\"}");
                    return;
                }
            }
        }
        Serial.println("@JSON:{\"ok\":false,\"cmd\":\"sync_time\"}");
        return;
    }
    if (has_cmd("get_logs")) {
        Serial.print("@JSON:{\"ok\":true,\"cmd\":\"get_logs\",\"logs\":[");
        for (size_t i = 0; i < log_count_; ++i) {
            const size_t idx = (log_head_ + i) % kMaxLogs;
            if (i > 0) Serial.print(",");
            Serial.printf("\"%s\"", logs_[idx]);
        }
        Serial.println("]}");
        return;
    }
    if (has_cmd("erase_coredump")) {
        erase_coredump_req_ = true;
        log_event("Coredump erase requested");
        Serial.println("@JSON:{\"ok\":true,\"cmd\":\"erase_coredump\"}");
        return;
    }
    if (has_cmd("nav_action")) {
        if (std::strstr(line, "\"test_left\"")) feedback_.play_turn_pre(TPATH_MAN_TURN_LEFT);
        else if (std::strstr(line, "\"test_right\"")) feedback_.play_turn_pre(TPATH_MAN_TURN_RIGHT);
        else if (std::strstr(line, "\"test_camera\"")) feedback_.play_speed_camera();
        else if (std::strstr(line, "\"test_arrival\"")) feedback_.play_arrival();
        else if (std::strstr(line, "\"cycle_mode\"")) face_.cycle_mode(1);
        else if (std::strstr(line, "\"toggle_night\"")) face_.set_night_mode(!face_.night_mode());
        else if (std::strstr(line, "\"zero_lean\"")) {
            lean_zero_deg_ = ctx.lean_deg;
            lean_peak_left_ = 0.0f;
            lean_peak_right_ = 0.0f;
        } else {
            Serial.println("@JSON:{\"ok\":false,\"cmd\":\"nav_action\",\"error\":\"unknown\"}");
            return;
        }
        Serial.println("@JSON:{\"ok\":true,\"cmd\":\"nav_action\"}");
        return;
    }
    Serial.println("@JSON:{\"ok\":false,\"error\":\"unknown_cmd\"}");
}

}  // namespace watch
