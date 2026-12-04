// device_ble.cpp — TPATH/1 BLE peripheral for the M5Stack StopWatch.
//
// Uses the Bluedroid stack that ships with the Arduino ESP32 core
// (BLEDevice / BLEServer / BLECharacteristic), so the build needs no extra
// library. NimBLE would save a little more DRAM, at the price of a second
// GATT API to maintain.
//
// The write callback does the minimum work: it appends to a frame reader and
// hands complete frames to the application. Nothing that can block (JPEG
// decoding, drawing) happens inside the callback, because the BLE stack
// calls it from the BLE task.
//
// SPDX-License-Identifier: MIT
#include "hw/device_ble.h"

#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <esp_bt.h>
#include <esp_gap_ble_api.h>

namespace watch {
namespace hw {
namespace {

constexpr uint32_t kAdvertisingIntervalMs = 40;

BLECharacteristic * s_ctrl = nullptr;
BLECharacteristic * s_data = nullptr;
BLECharacteristic * s_event = nullptr;
BLECharacteristic * s_status = nullptr;
DeviceBle * s_instance = nullptr;

uint8_t s_credit_window = 8;

/// Feed the bytes that arrive on a characteristic into the frame reader.
class WriteCallback : public BLECharacteristicCallbacks {
public:
    void onWrite(BLECharacteristic * characteristic) override
    {
        if (s_instance == nullptr) {
            return;
        }
        const std::string value = characteristic->getValue();
        if (value.empty()) {
            return;
        }
        s_instance->handle_bytes(reinterpret_cast<const uint8_t *>(value.c_str()),
                                 value.size());
    }
};

class ServerCallbacks : public BLEServerCallbacks {
public:
    void onConnect(BLEServer * server, esp_ble_gatts_cb_param_t * param) override
    {
        (void)server;
        (void)param;
        // The Arduino BLE stack only calls this once the link is up, and the
        // connect event carries no status field on this IDF version.
        if (s_instance != nullptr) {
            s_instance->notify_connected(BLEDevice::getMTU());
        }
    }

    void onDisconnect(BLEServer * server) override
    {
        (void)server;
        Serial.println("[ble] central disconnected");
        if (s_instance != nullptr) {
            s_instance->notify_disconnected();
            // Restart advertising so the phone can reconnect without a
            // reboot.
            if (s_instance->advertising()) {
                BLEDevice::startAdvertising();
            }
        }
    }
};

}  // namespace

bool DeviceBle::begin(const BleConfig & config, FrameHandler on_frame,
                      EventHandler on_event)
{
    on_frame_ = std::move(on_frame);
    on_event_ = std::move(on_event);
    device_name_ = config.device_name;
    credit_window_ = config.credit_window;
    s_credit_window = static_cast<uint8_t>(config.credit_window);
    s_instance = this;

    BLEDevice::init(device_name_.c_str());
    // Ask for the largest ATT payload the ESP32-S3 can carry: 517 bytes with
    // data length extension, which is also the MTU the phone requests.
    BLEDevice::setMTU(config.att_mtu);

    // 2M PHY roughly doubles the usable throughput on ESP32-S3. The call is
    // best effort: if the platform does not expose it, carry on with 1M.
#if defined(ESP_IDF_VERSION_MAJOR) && (ESP_IDF_VERSION_MAJOR >= 5)
    esp_ble_gap_set_preferred_phy(BLE_5_0, ESP_BLE_PHY_2M, ESP_BLE_PHY_2M);
#endif

    BLEServer * server = BLEDevice::createServer();
    server->setCallbacks(new ServerCallbacks());

    BLEService * service = server->createService(BLEUUID(TPATH_SERVICE_UUID));

    s_ctrl = service->createCharacteristic(
        BLEUUID(TPATH_CHAR_CTRL_UUID),
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE |
            BLECharacteristic::PROPERTY_WRITE_NR);
    s_ctrl->setValue("ready");
    s_ctrl->setCallbacks(new WriteCallback());

    s_data = service->createCharacteristic(
        BLEUUID(TPATH_CHAR_DATA_UUID),
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE |
            BLECharacteristic::PROPERTY_WRITE_NR);
    s_data->setValue("");
    s_data->setCallbacks(new WriteCallback());

    s_event = service->createCharacteristic(
        BLEUUID(TPATH_CHAR_EVENT_UUID),
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
    s_event->addDescriptor(new BLE2902());
    s_event->setValue("");

    s_status = service->createCharacteristic(
        BLEUUID(TPATH_CHAR_STATUS_UUID), BLECharacteristic::PROPERTY_READ);
    s_status->setValue("");

    service->start();

    BLEAdvertising * advertising = BLEDevice::getAdvertising();
    advertising->setScanResponse(true);
    advertising->setMinInterval(kAdvertisingIntervalMs);
    advertising->setMaxInterval(kAdvertisingIntervalMs);
    advertising->addServiceUUID(TPATH_SERVICE_UUID);
    BLEDevice::startAdvertising();
    advertising_ = true;

    Serial.printf("[ble] advertising as \"%s\" (service %s)\n",
                  device_name_.c_str(), TPATH_SERVICE_UUID);
    if (on_event_) {
        on_event_(BleEvent::AdvertisementStarted);
    }
    return true;
}

void DeviceBle::stop()
{
    if (!s_instance && !s_ctrl) {
        return;
    }
    // The Arduino BLE stack has no BLEDevice::stop(); stopping the
    // advertising and deinitialising Bluedroid is the documented way to give
    // the ~82 KB of internal DRAM back.
    BLEDevice::stopAdvertising();
    BLEDevice::deinit(false);
    s_ctrl = nullptr;
    s_data = nullptr;
    s_event = nullptr;
    s_status = nullptr;
    s_instance = nullptr;
    connected_ = false;
    advertising_ = false;
    reader_.reset();
    Serial.println("[ble] radio released");
}

bool DeviceBle::send(const tpath::Frame & frame)
{
    if (!connected_ || s_event == nullptr) {
        return false;
    }
    std::vector<uint8_t> wire;
    if (!tpath::append(frame, wire)) {
        return false;
    }
    // A notification must fit in one ATT payload; the protocol keeps every
    // frame under 512 bytes for exactly this reason.
    if (wire.size() > static_cast<size_t>(att_mtu_ - 3)) {
        Serial.printf("[ble] frame of %u bytes exceeds the MTU\n",
                      static_cast<unsigned>(wire.size()));
        return false;
    }
    s_event->setValue(wire.data(), wire.size());
    s_event->notify();
    return true;
}

void DeviceBle::handle_bytes(const uint8_t * data, size_t len)
{
    reader_.feed(data, len);
    tpath::Frame frame;
    while (reader_.next(frame)) {
        if (on_frame_) {
            on_frame_(frame);
        }
    }
}

void DeviceBle::notify_connected(uint16_t mtu)
{
    connected_ = true;
    att_mtu_ = mtu;
    // The MTU is only known after the central's exchange request.
    Serial.printf("[ble] central connected, ATT MTU %u\n",
                  static_cast<unsigned>(att_mtu_));
    if (on_event_) {
        on_event_(BleEvent::Connected);
    }
}

void DeviceBle::notify_disconnected()
{
    connected_ = false;
    att_mtu_ = 23;
    rssi_dbm_ = 0;
    if (on_event_) {
        on_event_(BleEvent::Disconnected);
    }
}

}  // namespace hw
}  // namespace watch
