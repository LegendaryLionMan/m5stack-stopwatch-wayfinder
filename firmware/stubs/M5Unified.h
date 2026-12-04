// Stub M5Unified.h — ONLY for the offline syntax check of the firmware.
#pragma once
#include <Arduino.h>

namespace stub_display {
struct DisplayStub {
    int width() const { return 468; }
    int height() const { return 468; }
    int brightness() const { return 160; }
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
    int x = 0;
    int y = 0;
};
struct TouchStub {
    TouchDetail getDetail() const { return TouchDetail(); }
};
struct M5Stub {
    DisplayStub Display;
    ButtonStub BtnA;
    ButtonStub BtnB;
    TouchStub Touch;
    void update() {}
};
}  // namespace stub_display

extern stub_display::M5Stub M5;
