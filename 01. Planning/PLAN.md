# Wayfinder plan

- Preserve the existing [navigation design](../DESIGN.md) and [TPATH/1 protocol](../BLE_PROTOCOL.md). Use the deterministic desktop session to validate route, basemap and reconnect behavior.
- Use the [active hazard design and plan](../docs/superpowers/plans/2026-12-04-speed-camera-hazard.md) and keep its on-device status distinct from host tests.
- Run an attached Android phone and the intended C152 together. Record GATT, route, reconnect, app background operation, and cleanup of Wi-Fi and sleep behavior.
- Qualify power consumption and optional live providers before distribution. See the [handoff](../NEXT-CHAT.md) for known observations and setup commands.

## Decisions

- **2026-12-04, WAY-004 country policy.** The hazard tracker gates alerts with a bundled per-country table that **alerts by default**, plus an opt-out list (`data/CountryPolicy.kt`; `SHIPPED` is empty, so no country is silenced today). An unknown country — no geocoder, an offline or failed lookup — follows the default, so a failed lookup can never silence an alert. The country comes from the platform `Geocoder` (no key, no permission) and is resolved on the worker, once per session and again after the fix leaves a half-degree box. Implemented and checked: `android/tools/HazardPolicyCheck.kt` runs the whole decision on a plain JVM and is wired into `verify.sh`. The phone-side run is still pending.
- **2026-12-04, BLE callback.** Frame handling stays off the Bluedroid callback task: it had 72 bytes of headroom and rebooted the watch ([WAY-BUG-002](../03.%20Testing/BUG_REPORT.md#way-bug-002)). `NavApp::on_ble_frame` only queues.
- **2026-12-04, ACK window.** The watch resets its cumulative ACK window when a central connects, because the window is per-link state. The watch's own outbound sequence keeps counting across links.
- **2026-12-24, Motorcycle mini-navigator UI & LVGL `A8` icons.** Redesigned the 468×468 round navigation view to a crisp light-mode map with royal-blue route + white corner chevrons (`raster::draw_route_with_chevrons`), lower-center white navigation puck with rotated blue dart, top-center clock pill, floating European circular red-ringed speed-limit badge + amber distance sub-pill, and dark translucent bottom turn card inside `r <= 233`. Switched watch icon masks from `ARGB8888` to `LV_COLOR_FORMAT_A8` with `image_recolor` because the Casio base `lv_conf.h` disables `LV_DRAW_SW_SUPPORT_ARGB8888` while keeping `LV_DRAW_SW_SUPPORT_A8 1`.
