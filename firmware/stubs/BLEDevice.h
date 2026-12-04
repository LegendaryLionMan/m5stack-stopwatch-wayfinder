// Stub BLEDevice.h — ONLY for the offline syntax check of the firmware.
//
// It mirrors the ESP32 BLE Arduino 2.0.0 API surface the firmware uses.
#pragma once
#include <Arduino.h>
#include <string>
#include "BLE2902.h"
#include "esp_ble_gatts.h"
#include "BLEServer.h"
#include "BLEUtils.h"
#include "BLEAdvertising.h"

class BLEDevice {
public:
    static void init(std::string name) { (void)name; }
    static void setMTU(uint16_t) {}
    static uint16_t getMTU() { return 517; }
    static BLEServer * createServer() { return nullptr; }
    static BLEAdvertising * getAdvertising() { return nullptr; }
    static void startAdvertising() {}
    static void stopAdvertising() {}
    static void deinit(bool = true) {}
};
