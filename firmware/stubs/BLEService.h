#pragma once
#include "BLECharacteristic.h"
#include "BLEUUID.h"

class BLEService {
public:
    BLECharacteristic * createCharacteristic(BLEUUID, uint32_t) { return nullptr; }
    void start() {}
};
