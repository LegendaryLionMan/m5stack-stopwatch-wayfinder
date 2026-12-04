#pragma once
#include "BLECharacteristic.h"
#include "BLEService.h"
#include "BLEUUID.h"
#include "esp_ble_gatts.h"

class BLEServer;

class BLEServerCallbacks {
public:
    virtual ~BLEServerCallbacks() = default;
    virtual void onConnect(BLEServer *, esp_ble_gatts_cb_param_t *) {}
    virtual void onDisconnect(BLEServer *) {}
};

class BLEServer {
public:
    BLEService * createService(BLEUUID uuid) { (void)uuid; return nullptr; }
    void setCallbacks(BLEServerCallbacks *) {}
    void start() {}
};
