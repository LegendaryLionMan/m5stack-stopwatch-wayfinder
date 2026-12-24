# Wayfinder user manual

Wayfinder turns an M5Stack StopWatch C152 into a round 468×468 turn-by-turn navigator driven by the Android companion app over BLE (`TPATH/1`).

## Start navigation

1. Power on the watch. It advertises the `TPATH` BLE service automatically after boot.
2. Open **Wayfinder** on Android and allow Bluetooth and location permissions.
3. Enter a route (or leave the API key blank for the synthetic demo route) and tap **Start navigation**.
4. Keep the phone nearby so it can stream route geometry, the basemap, and 1 Hz position fixes.

## Reading the watch display

- **Top clock pill** — compact current time at the top of the round disc.
- **Map & route** — light-mode map with a bold royal-blue route polyline and white directional turn chevrons.
- **Navigation puck** — circular white marker with a royal-blue directional arrow positioned in the lower-center area for forward lookahead.
- **Speed-limit badge** — European-style white circle with a red ring and speed limit (e.g., `50`) plus a compact distance pill when a speed camera/hazard is active ahead.
- **Bottom turn card** — dark translucent card showing the white maneuver arrow, distance to the next turn, street/maneuver instruction, and remaining distance/ETA.

## Watch controls

- **Left button (A), short press** — ask the phone to recenter the map on your current fix.
- **Right button (B), long press** — exit navigation, release BLE, and return to the base watch face.

## USB diagnostics and logs

Connect the watch over USB and run `python tools/serial_log.py --port COM3 --duration 40` to read unfiltered serial diagnostics without holding the board in reset.

See the [printable quick-reference card](../quick-reference.html) and [troubleshooting guide](../03.%20Testing/BUG_REPORT.md) for more detail.
