# Wayfinder changelog

## [Unreleased]

## [v2.1.0] - 2026-12-31

### Added
- **Zero-Duplication 4-Mode Production UI (`nav_face.*`):** Redesigned every screen for 1 m motorcycle legibility: **Map View** (instant `468×468` PSRAM viewport zoom `0.7x–2.1x`), **Green Glance** (pure `#000000` AMOLED, teal banner, docked `Then` lookahead pill, exact local arrival time, giant 58px anti-aliased speedometer), **Compass HSI** (`404×404` rotating 72-tick aviation rose, red `N` pointer, glowing target beacon, seamless sky-blue dart), and **Ride Cockpit** (`340×184` curved radial `BMI270` lean-angle arc with amber peak dots, trip timer, 3 tactile pill toggles, battery/BLE status).
- **Real LVGL 9.6 Headless Simulator & Hardware Stress Suite:** Added `tools/lvgl_sim.cpp`, `tools/sim_all_screens.py`, `tools/sim_shims/`, and `tools/stress_compass_hw.ps1` (renders all 7 `468×468` round RGBA PNGs directly from `nav_face.cpp` against real LVGL 9.6 + `esp32/lv_conf.h`).
- **Auto Phone Timezone & Clock Sync:** Android `HELLO` now carries `|TZ<offsetMin>` and `FIX.unix_time` auto-syncs the watch clock when unset or off by `> 60 s`.

### Fixed
- **~100× Faster Compass & Lean Rendering (Fixed Compass Lockup):** Pre-baked static compass dial and lean arc backgrounds into PSRAM once at boot, replaced `double hypot()` with hardware `float` + squared-distance early-outs, and throttled redraws to `80 ms` (`19.5 ms` compass / `6.6 ms` lean on ESP32-S3, down from ~1.5–2.5 s).
- **Eliminated Main-Loop Contention:** Skipped hidden Casio UI redraws and duplicate `M5.Imu.update()` polling while Wayfinder is active, cached `M5.Display.setBrightness()`, locked CPU at `240 MHz` during navigation, and added per-phase loop profiling (`t=disp/imu/tick/ser/pwr/lvgl`).
- **Stationary-Phone Compass Snap-Back & Upright Gimbal Lock:** Watch `BMI270` gyro heading now holds position when the phone sits stationary (only blends when phone rotates `>= 3°` or speed `>= 7.2 km/h`). Android `LocationProvider` now remaps axes via `remapCoordinateSystem()` when mounted upright (`|cos tilt| < 0.55`).
- **Lean Desk Wrap, ETA, Missing Glyphs & Fast Maps:** Bounded `lean_deg` to avoid `±178°` wrap when face-down; preferred route `total_duration_s` proportionally in `core/nav_model.cpp`; replaced unsupported `·` (`U+00B7`) glyphs with ASCII separators; forwarded `EXTRA_TEXT_LINES` and Portuguese `em seguida` / `a seguir` `"Then"` cues; shrunk OSM basemaps to `468×468` (`Q=68`, `~1.5 s` BLE) and added `dropPendingBasemap()` for instant route switching.

## [v2.0.0] - 2026-12-24

### Added
- **4-Mode Motorcycle Navigator UI (`nav_face.*`):** Swipe Left/Right (or short-press **Btn B**) between **1. Map View** (zoomable + blue route + chevrons), **2. Green Glance Mode** (pure `#000000` AMOLED, Google-teal turn card, `Then` next-turn lookahead pill, remaining distance, arrival clock & `km/h`), **3. Compass / Beeline View** (rotating `N/E/S/W` ring, giant relative-bearing arrow & destination dot), and **4. Ride Cockpit** (live `BMI270` lean angle + peak L/R, speedometer, trip stopwatch, touch toggles for Day/Night, Sound Mute & Zero Lean, battery/USB footer).
- **Permanent Casio Lockout & Wayfinder Standby:** Watch boots straight into dark **Wayfinder Standby** with battery/USB pill and subtle OLED burn-in shift. Holding **Btn B** returns cleanly to Standby instead of opening the Casio dial.
- **Dual-Hardware Zoom:** Supports real **2-finger pinch** on C152-V11 (`CST9217`), plus **Swipe Up/Down & Btn A short press** on all C152 units; sends zoom requests (`13..18`) to Android for sharper OSM tiles.
- **Directional Sound & Haptic Engine (`nav_feedback.*`):** Non-blocking `ES8311` speaker chimes (ON by default) + `M5IOE1` directional haptic pulses for left/right/roundabout turns, speed cameras, off-route, arrival, and BLE link confirmation.
- **Persistent NVS Config & USB `@JSON` Protocol (`nav_config.*`):** Stores mode, theme, zoom, metric/imperial units, USB/battery brightness, sound/volume, haptics/strength, alert distances, camera/off-route toggles, and POSIX timezone across reboots.
- **Android Wayfinder Bridge (Options A + B):** Automatic **Notification Listener** mirroring (Google Maps, Waze, OsmAnd, Organic Maps, HERE, Sygic) including `"Then ..."` lookahead extraction + **1-Tap Share-to-Wayfinder** (`ACTION_SEND` / `geo:`) via keyless OSRM + OSM tiles (or Google APIs if a key is saved) + dynamic zoom handling.
- **Interactive 3-Tab `quick-reference.html` Owner Hub:** Offline Light/Dark quick reference card, live **USB Web Serial Watch Setup** (all NVS preferences, 34-city world timezone dropdown, clock sync, 1-click Test Bench, JSON backup/restore), and **Live Telemetry & Log Export** tab.

### Fixed
- Guarded `setenv`/`settimeofday`/`gmtime_s` with `#ifdef _WIN32` in `nav_app.cpp` so offline `check_syntax.sh` passes cleanly on Windows MinGW.
- Fixed SVG callout `3` label spacing in `quick-reference.html` (`Btn B / Mode / Standby`).
- Added `flush_run()` route clipping in `rebuild_map()` so long OSRM routes never disappear outside a local OSM basemap patch.

## [v1.0.0] - 2026-12-24

### Added
- Applied the latest M5Stack StopWatch boilerplate (`v1.7.14`, `95149789c09ea0bcec17ea61c716a4d60912128f`), including mirrored `.agents/skills/` and `.github/skills/`, host test suite, governance docs, and `project.py` tooling.
- Redesigned the 468×468 round navigation UI to a clean light-mode motorcycle mini-navigator layout: bold royal-blue route polyline with white directional corner chevrons, lower-center white navigation puck with blue heading arrow, top-center clock pill, floating European circular red-ringed speed-limit badge with amber distance pill, and high-contrast dark translucent bottom turn-by-turn card.
- Switched LVGL icon bitmaps on the watch from `ARGB8888` to `A8` with `image_recolor`, matching `LV_DRAW_SW_SUPPORT_ARGB8888 0` and `LV_DRAW_SW_SUPPORT_A8 1` in the Casio base firmware.

### Earlier milestones
- Add the StopWatch project stages, test and defect records, release checklist, and a printable owner card.
- Verify the navigation sources copied into the local Casio base before compiling. Sync preserves the base's PlatformIO edits and includes the JPEG decoder configuration.
- Clarify the Android build instructions for the checked-in Gradle wrapper.

The Android version and TPATH wire version stay as documented in the [release checklist](05.%20Go-Live/RELEASE.md).
