// Stub Preferences.h — ONLY for the offline syntax check of the firmware.
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>

class Preferences {
public:
    bool begin(const char *, bool = false) { return true; }
    void end() {}
    bool clear() { return true; }
    uint8_t getUChar(const char *, uint8_t def = 0) { return def; }
    uint16_t getUShort(const char *, uint16_t def = 0) { return def; }
    bool getBool(const char *, bool def = false) { return def; }
    size_t getString(const char *, char * out, size_t max_len) {
        if (out != nullptr && max_len > 0) out[0] = '\0';
        return 0;
    }
    size_t putUChar(const char *, uint8_t) { return 1; }
    size_t putUShort(const char *, uint16_t) { return 2; }
    size_t putBool(const char *, bool) { return 1; }
    size_t putString(const char *, const char * val) {
        return val ? std::strlen(val) : 0;
    }
};
