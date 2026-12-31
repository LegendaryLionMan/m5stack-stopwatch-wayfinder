// nav_app.h — Wayfinder v2 navigation application (4 modes + NVS + USB hub).
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

#include "app/nav_config.h"
#include "app/watch_app.h"
#include "geo.h"
#include "hw/device_ble.h"
#include "nav_model.h"
#include "ui/nav_face.h"
#include "ui/nav_feedback.h"

namespace watch {

class NavApp : public WatchApp {
public:
    NavApp();
    ~NavApp() override;

    const char * id() const override { return "nav"; }
    const char * title() const override { return "Wayfinder"; }

    void on_start(const AppContext & ctx) override;
    void on_tick(const AppContext & ctx) override;
    bool on_button(ButtonId btn, ButtonEvent ev, const AppContext & ctx) override;
    bool on_touch(int16_t x, int16_t y, const AppContext & ctx) override;
    bool on_gesture(TouchGesture gesture, int16_t x, int16_t y,
                    const AppContext & ctx) override;
    void on_sleep() override;
    void on_wake() override;
    void on_exit() override;

    static bool session_active();
    bool navigating() const { return face_.visible() && face_.navigating(); }
    uint8_t desired_brightness(const AppContext & ctx) const;

    /// Handle USB Serial `@JSON` commands from quick-reference.html.
    void poll_serial(const AppContext & ctx);
    bool take_erase_coredump_request();

    nav::Model & model() { return model_; }
    const NavConfig & config() const { return config_; }

    void run_decode_job();
    bool decode_pending() const { return decode_requested_; }
    bool take_decode_request();

private:
    void on_ble_frame(const tpath::Frame & frame);
    void on_ble_event(hw::BleEvent event);
    void process_frame(const tpath::Frame & frame);
    void drain_pending();
    void handle_basemap_begin(const tpath::Frame & frame);
    void handle_basemap_chunk(const tpath::Frame & frame);
    void handle_basemap_end(const tpath::Frame & frame);
    void service_decode();
    void service_alerts(uint32_t now_ms);
    void apply_config_runtime();
    void request_zoom_change(int delta, uint32_t now_ms);
    void return_to_standby();
    void log_event(const char * msg);
    void process_serial_line(const char * line, size_t len, const AppContext & ctx);

    void send_state(uint32_t now_ms);
    void send_hello_ack();
    void send_route_ready();
    void send_basemap_ready();
    void send_error(uint16_t code, const char * text);
    void release_radio();

    NavConfig config_;
    nav::Model model_;
    ui::NavFace face_;
    ui::NavFeedback feedback_;
    hw::DeviceBle ble_;

    // Basemap JPEG receive / decode worker state.
    uint8_t * jpeg_buffer_ = nullptr;
    size_t jpeg_capacity_ = 0;
    size_t jpeg_received_ = 0;
    uint32_t jpeg_expected_ = 0;
    uint16_t jpeg_chunk_count_ = 0;
    uint16_t jpeg_chunks_seen_ = 0;
    std::vector<uint8_t> jpeg_seen_;
    bool basemap_rejected_ = false;
    uint32_t map_id_ = 0;
    uint16_t map_crc_ = 0;
    uint16_t map_w_ = 0;
    uint16_t map_h_ = 0;
    geo::Bounds map_bounds_{};

    volatile bool decode_requested_ = false;
    volatile bool decode_busy_ = false;
    volatile bool decode_done_ = false;
    volatile bool decode_ok_ = false;
    volatile uint32_t decode_ms_ = 0;
    uint16_t * decoded_ = nullptr;
    int decoded_w_ = 0;
    int decoded_h_ = 0;

    uint16_t out_seq_ = 1;
    uint16_t ack_seq_ = 0;
    uint32_t ack_bitmap_ = 0;
    bool have_ack_ = false;
    bool started_ = false;
    bool ble_connected_ = false;
    uint32_t last_state_ms_ = 0;
    uint32_t last_ping_ms_ = 0;
    uint32_t last_tick_ms_ = 0;
    uint32_t last_shift_min_ = 0;
    uint32_t route_decode_start_ms_ = 0;
    uint32_t route_decode_ms_ = 0;
    uint32_t basemap_decode_ms_ = 0;

    // Rider telemetry & trip stopwatch.
    float lean_zero_deg_ = 0.0f;
    float lean_cur_deg_ = 0.0f;
    float lean_peak_left_ = 0.0f;
    float lean_peak_right_ = 0.0f;
    double fused_heading_deg_ = 0.0;
    double last_phone_bearing_deg_ = -999.0;
    bool have_phone_heading_ = false;
    bool stress_active_ = false;
    float last_gyro_yaw_dps_ = 0.0f;
    uint32_t max_loop_dt_ms_ = 0;
    bool trip_running_ = false;
    uint32_t trip_elapsed_ms_ = 0;
    double trip_distance_m_ = 0.0;
    uint16_t max_kmh_ = 0;
    int req_zoom_ = 15;
    int bright_offset_ = 0;

    // Alert deduplication.
    int last_pre_step_idx_ = -1;
    int last_imm_step_idx_ = -1;
    bool last_arrival_fired_ = false;
    bool last_cam_on_ = false;
    uint32_t last_offroute_ms_ = 0;

    // USB Serial @JSON line buffer.
    static constexpr size_t kSerialCap = 512;
    char serial_buf_[kSerialCap] = {};
    size_t serial_len_ = 0;
    bool serial_overflow_ = false;

    // Compact in-RAM log ring for Tab 3 diagnostics.
    static constexpr size_t kMaxLogs = 24;
    char logs_[kMaxLogs][64] = {};
    size_t log_head_ = 0;
    size_t log_count_ = 0;

    // Queue handed over from Bluedroid callback task (never parse on BLE task!).
    std::mutex pending_lock_;
    std::vector<tpath::Frame> pending_frames_;
    volatile bool pending_connected_ = false;
    volatile bool pending_disconnected_ = false;
    bool erase_coredump_req_ = false;
};

}  // namespace watch
