// nav_app.h — the navigation application for the M5Stack StopWatch.
//
// Implements the template's WatchApp lifecycle. It owns the BLE link, the
// navigation model and the LVGL face, and it is the only place in the
// firmware that knows about all three.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

#include "app/watch_app.h"
#include "geo.h"
#include "hw/device_ble.h"
#include "nav_model.h"
#include "ui/nav_face.h"

namespace watch {

class NavApp : public WatchApp {
public:
    NavApp();
    ~NavApp() override;

    const char * id() const override { return "nav"; }
    const char * title() const override { return "Navigation"; }

    void on_start(const AppContext & ctx) override;
    void on_tick(const AppContext & ctx) override;
    bool on_button(ButtonId btn, ButtonEvent ev, const AppContext & ctx) override;
    bool on_touch(int16_t x, int16_t y, const AppContext & ctx) override;
    void on_sleep() override;
    void on_wake() override;
    void on_exit() override;

    /// True while the navigation session owns the BLE radio. The watch face
    /// must not start a Wi-Fi sync while this is true: Wi-Fi and BLE
    /// together do not fit in the ESP32-S3's DRAM.
    static bool session_active();

    /// The navigation model, for the integration glue and for tests.
    nav::Model & model() { return model_; }

    /// Runs one JPEG decode. Called from the decode worker task; it must
    /// never be called from the UI or the BLE task.
    void run_decode_job();
    /// True when the decode worker has a job waiting.
    bool decode_pending() const { return decode_requested_; }
    /// Take the job flag: returns true when there is work to do.
    bool take_decode_request();

private:
    /// Called by the BLE stack on its own task: hand the frame over, nothing
    /// else. See drain_pending() for why.
    void on_ble_frame(const tpath::Frame & frame);
    /// Called by the BLE stack on its own task: record the event only.
    void on_ble_event(hw::BleEvent event);
    /// The real frame handling, on the main task.
    void process_frame(const tpath::Frame & frame);
    /// Apply the queued link events and frames. Runs in on_tick().
    void drain_pending();
    void handle_basemap_begin(const tpath::Frame & frame);
    void handle_basemap_chunk(const tpath::Frame & frame);
    void handle_basemap_end(const tpath::Frame & frame);
    void service_decode();
    void send_state(uint32_t now_ms);
    void send_hello_ack();
    void send_route_ready();
    void send_basemap_ready();
    void send_error(uint16_t code, const char * text);
    void release_radio();

    nav::Model model_;
    ui::NavFace face_;
    hw::DeviceBle ble_;

    // The basemap arrives as a JPEG in chunks and is decoded on a worker
    // task, so the BLE callback never blocks.
    uint8_t * jpeg_buffer_ = nullptr;
    size_t jpeg_capacity_ = 0;
    size_t jpeg_received_ = 0;
    uint32_t jpeg_expected_ = 0;
    /// Chunk bookkeeping. Retransmission is normal, so a byte counter alone
    /// cannot tell a complete object from a holed one.
    uint16_t jpeg_chunk_count_ = 0;
    uint16_t jpeg_chunks_seen_ = 0;
    std::vector<uint8_t> jpeg_seen_;
    /// Set when a basemap was refused because one was still decoding; the
    /// chunks and the END that follow are dropped.
    bool basemap_rejected_ = false;
    uint32_t map_id_ = 0;
    uint16_t map_crc_ = 0;
    uint16_t map_w_ = 0;
    uint16_t map_h_ = 0;
    geo::Bounds map_bounds_{};

    // Set by the decode worker, picked up by on_tick.
    volatile bool decode_requested_ = false;
    volatile bool decode_busy_ = false;
    volatile bool decode_done_ = false;
    volatile bool decode_ok_ = false;
    /// How long the last decode actually took, measured by the worker.
    volatile uint32_t decode_ms_ = 0;
    uint16_t * decoded_ = nullptr;
    int decoded_w_ = 0;
    int decoded_h_ = 0;

    uint16_t out_seq_ = 1;
    uint16_t ack_seq_ = 0;
    uint32_t ack_bitmap_ = 0;
    bool have_ack_ = false;
    bool started_ = false;
    uint32_t last_state_ms_ = 0;
    uint32_t last_ping_ms_ = 0;
    uint32_t route_decode_start_ms_ = 0;
    uint32_t route_decode_ms_ = 0;
    uint32_t basemap_decode_ms_ = 0;

    /// Frames and link events handed over by the BLE task, processed in
    /// on_tick(). The BLE stack calls us from a task whose stack was measured
    /// at 72 bytes of headroom, so nothing else happens on that task.
    std::mutex pending_lock_;
    std::vector<tpath::Frame> pending_frames_;
    volatile bool pending_connected_ = false;
    volatile bool pending_disconnected_ = false;
};

}  // namespace watch
