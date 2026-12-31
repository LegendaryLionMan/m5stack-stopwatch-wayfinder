#pragma once

#include <cstdint>

namespace watch {

enum class ButtonId : uint8_t {
  LeftA = 0,
  RightB = 1,
};

enum class ButtonEvent : uint8_t {
  ShortPress = 0,
  DoublePress = 1,
  LongPress = 2,
};

enum class TouchGesture : uint8_t {
  Tap = 0,
  SwipeLeft = 1,
  SwipeRight = 2,
  SwipeUp = 3,
  SwipeDown = 4,
  PinchIn = 5,
  PinchOut = 6,
};

struct AppContext {
  uint32_t now_ms = 0;
  bool usb_powered = false;
  uint16_t battery_mv = 0;
  uint16_t vbus_mv = 0;
  uint8_t battery_pct = 0;
  bool battery_valid = false;
  float lean_deg = 0.0f;
  float gyro_yaw_dps = 0.0f;
  bool imu_available = false;
  bool coredump_present = false;
  uint16_t free_dram_kb = 0;
  uint16_t free_psram_kb = 0;
};

/// Minimal reusable lifecycle interface for StopWatch watch apps & carousels.
class WatchApp {
 public:
  virtual ~WatchApp() = default;

  virtual const char* id() const = 0;
  virtual const char* title() const = 0;

  virtual void on_start(const AppContext& ctx) = 0;
  virtual void on_tick(const AppContext& ctx) = 0;
  virtual bool on_button(ButtonId btn, ButtonEvent ev, const AppContext& ctx) = 0;
  virtual bool on_touch(int16_t x, int16_t y, const AppContext& ctx) {
    (void)x;
    (void)y;
    (void)ctx;
    return false;
  }
  virtual bool on_gesture(TouchGesture gesture, int16_t x, int16_t y,
                          const AppContext& ctx) {
    (void)gesture;
    (void)x;
    (void)y;
    (void)ctx;
    return false;
  }
  virtual bool on_shake(const AppContext& ctx) {
    (void)ctx;
    return false;
  }
  virtual void on_sleep() {}
  virtual void on_wake() {}
  virtual void on_exit() {}
};

}  // namespace watch
