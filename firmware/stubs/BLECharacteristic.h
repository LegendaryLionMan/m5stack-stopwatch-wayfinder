#pragma once
#include "BLEUUID.h"
#include <cstddef>
#include <cstdint>
#include <string>

class BLECharacteristic;
class BLEDescriptor { public: virtual ~BLEDescriptor() = default; };

class BLECharacteristicCallbacks {
public:
    virtual ~BLECharacteristicCallbacks() = default;
    virtual void onWrite(BLECharacteristic *) {}
};

class BLECharacteristic {
public:
    static constexpr uint32_t PROPERTY_READ = 1 << 0;
    static constexpr uint32_t PROPERTY_WRITE = 1 << 1;
    static constexpr uint32_t PROPERTY_NOTIFY = 1 << 2;
    static constexpr uint32_t PROPERTY_WRITE_NR = 1 << 3;

    void setValue(const char *) {}
    void setValue(std::string) {}
    void setValue(const uint8_t *, size_t) {}
    void setCallbacks(BLECharacteristicCallbacks *) {}
    void notify() {}
    void addDescriptor(BLEDescriptor *) {}
    // ESP32 BLE Arduino 2.0 returns a std::string, not an Arduino String.
    std::string getValue() { return std::string(); }
};
