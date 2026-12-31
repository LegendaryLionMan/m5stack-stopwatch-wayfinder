// Minimal host shim for M5Unified.h used by tools/lvgl_sim.cpp ONLY.
#pragma once
#include <cstdint>

struct MockDisplay {
    int32_t width() const { return 468; }
    int32_t height() const { return 468; }
    void setBrightness(uint8_t) {}
};
struct MockM5 {
    MockDisplay Display;
};
inline MockM5 M5;
