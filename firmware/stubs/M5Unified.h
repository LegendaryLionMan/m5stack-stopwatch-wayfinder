// Stub M5Unified.h — ONLY for the offline syntax check of the firmware.
#pragma once
#include <Arduino.h>
#include <ctime>

namespace stub_display {
struct DisplayStub {
    int width() const { return 468; }
    int height() const { return 468; }
    int brightness() const { return 160; }
    int getBrightness() const { return 160; }
    void setBrightness(int) {}
    void pushImage(int, int, int, int, const void *) {}
};
struct ButtonStub {
    void setDebounceThresh(uint8_t) {}
    void setHoldThresh(uint16_t) {}
    bool wasPressed() const { return false; }
    bool wasHold() const { return false; }
    bool wasReleased() const { return false; }
    bool wasReleasedAfterHold() const { return false; }
};
struct TouchDetail {
    bool isPressed() const { return false; }
    bool wasPressed() const { return false; }
    bool wasReleased() const { return false; }
    int x = 0;
    int y = 0;
};
struct TouchStub {
    uint8_t getCount() const { return 0; }
    TouchDetail getDetail(size_t = 0) const { return TouchDetail(); }
};
struct PowerStub {
    void setVibration(uint8_t) {}
    int32_t getBatteryLevel() const { return 85; }
    int16_t getBatteryVoltage() const { return 4020; }
    int16_t getVBUSVoltage() const { return 5000; }
    bool isCharging() const { return false; }
};
struct SpeakerStub {
    bool isEnabled() const { return true; }
    bool isRunning() const { return true; }
    bool begin() { return true; }
    void setVolume(uint8_t) {}
    void tone(float, uint32_t, int = 0, bool = true) {}
    void stop(int = -1) {}
};
struct RtcStub {
    bool isEnabled() const { return true; }
    bool setDateTime(const struct tm *) { return true; }
};
struct M5Stub {
    DisplayStub Display;
    ButtonStub BtnA;
    ButtonStub BtnB;
    TouchStub Touch;
    PowerStub Power;
    SpeakerStub Speaker;
    RtcStub Rtc;
    void update() {}
};
}  // namespace stub_display

extern stub_display::M5Stub M5;
