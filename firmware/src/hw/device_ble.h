// device_ble.h — TPATH/1 BLE peripheral for the M5Stack StopWatch.
//
// The watch is the GATT *server*; the Android phone is the central. Four
// characteristics:
//
//   CTRL   (write)  phone -> watch, small control messages
//   DATA   (write)  phone -> watch, route / steps / fixes / basemap
//   EVENT  (notify) watch -> phone
//   STATUS (read)   watch -> phone, a snapshot of the watch state
//
// The radio is only switched on while a navigation session is running: the
// Bluedroid stack costs about 82 KB of DRAM, which the watch cannot spare
// while it is just showing the time.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "tpath.h"

namespace watch {
namespace hw {

struct BleConfig {
    std::string device_name = "M5StopWatch";
    /// Maximum unacknowledged DATA frames the watch accepts in flight.
    uint16_t credit_window = TPATH_DEFAULT_CREDIT_WINDOW;
    /// The ATT MTU to ask for. 517 is the ESP32-S3 maximum with DLE.
    uint16_t att_mtu = 517;
};

/// One-shot notification that the link state changed.
enum class BleEvent : uint8_t {
    None = 0,
    Connected = 1,
    Disconnected = 2,
    AdvertisementStarted = 3,
};

class DeviceBle {
public:
    /// Called for every complete frame received from the phone.
    using FrameHandler = std::function<void(const tpath::Frame &)>;
    /// Called when the link state changes.
    using EventHandler = std::function<void(BleEvent)>;

    /// Start the radio and begin advertising. Returns false on failure.
    bool begin(const BleConfig & config, FrameHandler on_frame,
               EventHandler on_event);
    /// Release the radio and give the DRAM back.
    void stop();

    /// Send one frame to the phone. Returns false when not connected.
    bool send(const tpath::Frame & frame);

    bool connected() const { return connected_; }
    bool advertising() const { return advertising_; }
    int rssi_dbm() const { return rssi_dbm_; }
    /// The negotiated ATT MTU, 23 before the central asks for more.
    uint16_t att_mtu() const { return att_mtu_; }

    /// Internal: called by the GATT server callbacks.
    void notify_connected(uint16_t mtu);
    void notify_disconnected();
    /// Internal: feed bytes received on a characteristic.
    void handle_bytes(const uint8_t * data, size_t len);

private:

    FrameHandler on_frame_;
    EventHandler on_event_;
    tpath::FrameReader reader_;
    std::string device_name_;
    uint16_t credit_window_ = TPATH_DEFAULT_CREDIT_WINDOW;
    uint16_t att_mtu_ = 23;
    int rssi_dbm_ = 0;
    bool connected_ = false;
    bool advertising_ = false;
};

}  // namespace hw
}  // namespace watch
