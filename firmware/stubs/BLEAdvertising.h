#pragma once
#include "BLEUUID.h"
class BLEAdvertising {
public:
    void setScanResponse(bool) {}
    void setMinInterval(uint32_t) {}
    void setMaxInterval(uint32_t) {}
    void addServiceUUID(const char *) {}
};
