// Minimal host shim for Arduino.h used by tools/lvgl_sim.cpp ONLY.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdarg>

struct MockSerial {
    void println(const char * s) { std::printf("%s\n", s ? s : ""); }
    void printf(const char * fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        std::vprintf(fmt, ap);
        va_end(ap);
    }
};
inline MockSerial Serial;
inline uint32_t millis() { return 10000; }
inline uint32_t micros() { return 0; }
