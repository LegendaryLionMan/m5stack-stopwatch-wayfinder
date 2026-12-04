# Integrating the navigation firmware into the base watch

The firmware in `firmware/src/` is written against
[`LegendaryLionMan/m5stack-stopwatch-casio`](https://github.com/LegendaryLionMan/m5stack-stopwatch-casio)
(MIT). It reuses that project's display, power and UI infrastructure and adds
a BLE peripheral, a navigation face and a navigation app.

**This has now been built and run on real hardware.** The firmware compiles
against the ESP32-S3 toolchain, flashes onto an M5Stack StopWatch, boots,
advertises the TPATH service, and completes a full navigation session over
real BLE: handshake, a 115-point route, a 64 KB JPEG basemap and 1 Hz fixes.
See §7 for what was measured and §8 for what is still unproven.

---

## 1. The one-command way

```bash
git clone https://github.com/LegendaryLionMan/m5stack-stopwatch-casio.git
cd m5stack-stopwatch-casio
git apply /path/to/m5-stopwatch-wayfinder/firmware/platformio.ini.patch
git apply /path/to/m5-stopwatch-wayfinder/firmware/main_esp32.patch
/path/to/m5-stopwatch-wayfinder/firmware/sync_base_firmware.sh .
pio run -e m5stack-stopwatch
```

`sync_base_firmware.sh` applies the `platformio.ini` patch and copies every
file the navigation firmware needs. `main_esp32.patch` carries the six edits
to the base firmware's `main_esp32.cpp`; §3 describes them.

When the local base is already integrated, run `python tools/project.py verify`
from the Wayfinder root. Its ESP32 check rejects stale copied navigation
sources. To refresh the generated navigation files, run
`bash firmware/sync_base_firmware.sh base-firmware/m5stack-stopwatch-casio`
from the Wayfinder root after reviewing the base checkout.


## 2. What to copy

```
core/                         ->  <template>/core/          (new directory)
include/trip_path_protocol.h  ->  <template>/include/trip_path_protocol.h
firmware/src/app/nav_app.*    ->  <template>/src/app/nav_app.*
firmware/src/hw/device_ble.*  ->  <template>/src/hw/device_ble.*
firmware/src/hw/device_jpeg.* ->  <template>/src/hw/device_jpeg.*
firmware/src/hw/tjpgd.*       ->  <template>/src/hw/tjpgd.*
firmware/src/ui/nav_face.*    ->  <template>/src/ui/nav_face.*
```

`core/` holds the portable code that the firmware and the desktop simulator
both compile: the geometry, the TPATH codec, the navigation model and the
rasteriser. Keeping one copy is what guarantees the watch and the simulator
draw the same route.

### The JPEG decoder is vendored, not a registry dependency

`firmware/src/hw/tjpgd.c`, `tjpgd.h` and `tjpgdcnf.h` are **ChaN's TJpgDec
R0.03, copied verbatim** (the only change is the `<stdint.h>` detection in
the header, marked in the file). Two reasons:

* There is no `bodmer/TJpgDec` in the PlatformIO registry. The real package
  is `bodmer/TJpg_Decoder`, which bundles an Arduino wrapper around the same
  engine — and that wrapper drags in the SD and LittleFS libraries and a
  3.5 KB global workspace object for nothing.
* TJpgDec is the decoder the design names: it decompresses straight into
  RGB565, so a 936×936 map costs 1.75 MB of PSRAM instead of 3.5 MB.

Vendoring it also means the offline syntax check compiles the *real*
decoder, so the API can no longer drift the way a hand-written stub can.

## 3. platformio.ini

`firmware/platformio.ini.patch` applies cleanly to the current upstream file
and makes exactly these edits:

```ini
[env:m5stack-stopwatch]
build_flags =
    -std=gnu++17
    -D LV_CONF_INCLUDE_SIMPLE
    -I include
    -I include/esp32
    -I src
    -I core                       ; <-- added: the shared core
    -D BOARD_HAS_PSRAM
build_src_filter =
    +<*>
    -<main_native.cpp>
    +<../core/*.cpp>              ; <-- added: compile the shared core
    -<../core/tpath_transport.cpp>; <-- excluded: POSIX sockets, desktop only
```

`core/tpath_transport.cpp` is the TCP transport used by the desktop
simulator. It is plain sockets and has no place in the firmware build, hence
the exclusion. `core/tpath_socket_compat.h` is the shim that lets the same
transport build on Windows (Winsock).

## 4. Edits to `src/main_esp32.cpp`

`firmware/main_esp32.patch` applies these. The base firmware's
`main_esp32.cpp` does not use the `WatchApp` interface, so the navigation
app is wired in explicitly. The line numbers are from the current `master`;
the anchor text is what matters.

### 4.1 Includes

Next to the other includes (around line 19):

```cpp
#include "app/nav_app.h"
```

### 4.2 The application object

With the other globals (around line 60):

```cpp
watch::NavApp s_nav_app;
```

### 4.3 Start the session in `setup()`

Immediately after `watch::ui::create(lv_screen_active());` (around line 831):

```cpp
    // The navigation screen lives beside the watch face; the radio is only
    // switched on while a session runs, because Bluedroid costs ~82 KB of
    // DRAM.
    watch::AppContext nav_ctx{};
    nav_ctx.now_ms = millis();
    s_nav_app.on_start(nav_ctx);
```

The navigation face is hidden until a route arrives, so the base watch's own
dial stays on screen in the meantime.

### 4.4 Drive it from `loop()`

At the top of `loop()`, right after `watch::hw::poll_display();` (around
line 868):

```cpp
    watch::AppContext nav_ctx{};
    nav_ctx.now_ms = now;
    nav_ctx.usb_powered = s_state.battery_charging;
    nav_ctx.battery_mv = s_state.battery_mv;
    nav_ctx.vbus_mv = s_state.vbus_mv;
    s_nav_app.on_tick(nav_ctx);
```

### 4.5 Forward the buttons and the touch

At the top of `handle_buttons(uint32_t now)` (around line 460), after the
`any_edge` check and before the watch face consumes the event:

```cpp
    if (watch::NavApp::session_active()) {
        if (M5.Touch.getDetail().wasPressed()) {
            const auto & detail = M5.Touch.getDetail();
            s_nav_app.on_touch(static_cast<int16_t>(detail.x),
                               static_cast<int16_t>(detail.y),
                               watch::AppContext{});
            return;
        }
        watch::ButtonEvent ev = watch::ButtonEvent::ShortPress;
        if (M5.BtnB.wasHold()) {
            ev = watch::ButtonEvent::LongPress;
        } else if (M5.BtnB.wasReleased() && !M5.BtnB.wasReleasedAfterHold()) {
            ev = watch::ButtonEvent::ShortPress;
        }
        const auto id = (M5.BtnA.wasPressed()) ? watch::ButtonId::LeftA
                                               : watch::ButtonId::RightB;
        if (s_nav_app.on_button(id, ev, watch::AppContext{})) {
            return;
        }
    }
```

### 4.6 Keep Wi-Fi away from BLE

Two places, not one.

`update_network(uint32_t now)` starts the five-minute weather sync. Wi-Fi
and BLE do not fit in the ESP32-S3's DRAM at the same time, so the sync has
to be skipped while a navigation session is running. At the top of
`update_network()` (around line 285):

```cpp
    if (watch::NavApp::session_active()) {
        return;  // BLE and Wi-Fi cannot run together.
    }
```

**And `start_wifi_sync(uint32_t now)` needs the same guard.** The navigation
session starts in `setup()`, and `setup()` calls `start_wifi_sync()` a few
lines later — so without this second guard the watch would come up with both
radios on. At the top of `start_wifi_sync()`:

```cpp
    if (watch::NavApp::session_active()) {
        return;  // BLE and Wi-Fi cannot run together.
    }
```

### 4.7 Do not sleep during a session

`maybe_sleep_on_battery(uint32_t now)` (around line 742) already refuses to
sleep while the chrono or the timer runs. Add the navigation session to the
same guard:

```cpp
    if (watch::NavApp::session_active()) {
        return;
    }
```

## 5. Starting a session

The session starts by itself at boot, so the phone can find the watch. To
drive it from the watch itself (for example from the portal), call:

```cpp
    s_nav_app.on_start(watch::AppContext{});
```

and to end it:

```cpp
    s_nav_app.on_exit();   // releases the radio and gives the DRAM back
```

A long press on the right button ends the session from the watch.

## 6. Memory budget

| Buffer | Size | Where |
| --- | --- | --- |
| JPEG in flight | 25-60 KB | PSRAM |
| Decoded basemap, 468x468 | 438 KB | PSRAM |
| Decoded basemap, 936x936 | 1.75 MB | PSRAM |
| Route polyline | 2-8 KB | PSRAM |
| LVGL draw buffers, 2 x 48 lines | 90 KB | PSRAM |
| Bluedroid stack | ~82 KB | internal DRAM |
| Route point array (2 x int32 per point) | ~1 KB | DRAM |
| TJpgDec work area | 8 KB | internal DRAM |

The watch has 8 MB of PSRAM. A 936x936 basemap (1.75 MB) plus the JPEG in
flight fits comfortably; the decode happens on a Core-0 worker task so the UI
and the BLE task on Core 1 never wait for it.

**The map buffers must be in PSRAM.** `std::vector<uint16_t>` allocates from
internal DRAM, which has about 250 KB free — a 1.75 MB basemap would simply
fail to allocate. `NavFace` therefore uses `MapBuffer`, which allocates with
`heap_caps_malloc(MALLOC_CAP_SPIRAM)`, and the face *adopts* the decoder's
buffer instead of copying it.

The panel size is read at runtime with `M5.Display.width()` /
`M5.Display.height()`. The documentation says 466x466 and the base firmware
assumes 468x468, so nothing in the navigation code hard-codes either. **The
real device reports 468x468** ("StopWatch display: board=30, panel=468 x
468").

## 7. Rules inherited from the base firmware

These are not optional. They are the reason the base project runs at all.

* The `M5IOE1` expander pins `gpio4/5/8` must be driven **high before**
  `M5.begin()`. `watch::hw::begin_display()` already does this; do not call
  `M5.begin()` anywhere else.
* `board_build.arduino.memory_type = qio_opi` and
  `board_build.partitions = default_16MB.csv` must stay as they are.
* Never call `esp_light_sleep_start()` while VBUS is at or above 4000 mV.
  The base firmware's `enter_battery_light_sleep()` enforces this; do not
  bypass it.
* Never call `WiFi.scanNetworks()` while the SoftAP is running.
* `include/watch_config.h` is gitignored: it holds the Wi-Fi credentials and
  the API keys. Never commit it, and never log its contents. Copy
  `include/watch_config.h.example` to `include/watch_config.h` before the
  first build.
* Keep `auto_display = true` in the M5 config. The panel needs it to come
  out of the deep sleep the base firmware uses.
* Do not block Core 1. The JPEG decode runs on a Core-0 task; the BLE write
  callback only copies bytes.

## 8. What has been measured on hardware

Measured on a real M5Stack StopWatch (ESP32-S3R8, 8 MB PSRAM, 16 MB flash),
with the navigation firmware built and flashed:

| Measurement | Result |
| --- | --- |
| Panel size reported by the driver | 468 x 468 |
| Firmware size | 77 KB RAM (23.6 %), 2.2 MB flash (34 %) |
| BLE handshake | `HELLO_ACK` accepted=1, ATT MTU 517 |
| Route | 115 points decoded on the device in 118 ms |
| Basemap | 64,709 bytes in 130 chunks, CRC verified, decoded on the device |
| State machine | `HANDSHAKE` → `ROUTE_READY` → `BASEMAP_LOADING` → `NAVIGATING` |
| Free PSRAM during the session | 5,914 KB |
| Wi-Fi during a session | suspended (`wifi=sleep` in the diagnostic log) |

The end-to-end run used `tools/ble_smoke_test.py`, which speaks the real
protocol over a real BLE link from a PC:

```bash
pip install bleak Pillow
python tools/ble_smoke_test.py --duration 25
```

## 9. What is still unproven

* The Android app has never run on a phone: no phone was attached to the
  build machine. The APK builds and installs, but the phone half of the link
  is unproven.
* Battery life during a session is unmeasured.
* The watch's own dial, the SoftAP portal and the Wi-Fi weather sync have not
  been re-checked with the navigation session running.
