// Stub Arduino.h — ONLY for the offline syntax check of the firmware.
// Never used by a real build.
#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

class String {
public:
    String() = default;
    String(const char * s) : s_(s ? s : "") {}
    const char * c_str() const { return s_.c_str(); }
    size_t length() const { return s_.size(); }
private:
    std::string s_;
};

struct SerialStub {
    template <typename... A> void printf(const char *, A...) {}
    template <typename... A> void println(const char *, A...) {}
    void println() {}
    void print(const char *) {}
    int available() { return 0; }
    int read() { return -1; }
};

extern SerialStub Serial;

inline uint32_t millis() { return 0; }
inline uint32_t micros() { return 0; }
inline void delay(uint32_t) {}
inline void delay(uint16_t) {}
