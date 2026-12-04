# Continue the M5Stack Wayfinder work — handoff

You are continuing the trip-path navigation project for the M5Stack StopWatch
and the Android companion app. Your working directory is
`C:\dev\m5stack-stopwatch-wayfinder` — that is the project folder, and the
session you are in is rooted there.

**The phone half of the link is built, checked and ready to run. The session
itself still needs the phone plugged back in.**

## Latest: the hazard path now runs on the real watch (2026-12-04)

The integrated image was flashed and driven over real BLE from the host. The
watch answered the handshake, decoded the route and the basemap, reached
`NAVIGATING`, and logged the whole hazard lifecycle — `kind=1` at 120, 84, 48
and 12 m, then `kind=0` — plus the geometry of the pill it laid out
(`[nav] hazard pill laid out: glyph x=25 text x=65 text w=147 pill w=238`).

**Do not put work back on the BLE callback.** The Bluedroid task that calls the
GATT callbacks had **72 bytes** of stack left while frames were parsed, logged
and notified there, and one session in three died on a stack canary and
rebooted the watch ([WAY-BUG-002](03.%20Testing/BUG_REPORT.md#way-bug-002)).
`NavApp::on_ble_frame` now only queues the frame and `drain_pending()` does the
work in `on_tick()` on the main task; the same measurement reports 768 bytes
and three consecutive sessions passed. New host tools: `--hazard` on
`tools/ble_smoke_test.py` and `tools/serial_log.py` (a pyserial reader, because
`pio device monitor` needs a TTY).

Still open from this run: the phone session (`tools/phone_session.py`), and a
photograph of the panel — the host cannot capture the display, so the pill's
appearance is still only checked in the simulator.

## Latest: the country policy is implemented and checked (2026-12-04)

`HazardTracker` now gates alerts on a bundled per-country table that **alerts by
default** and opts a country out one line at a time (`data/CountryPolicy.kt`;
`SHIPPED` is empty, so nothing is silenced today). The country comes from the
platform `Geocoder` — no key, no account, no permission — resolved on the worker
once per session and again once the fix leaves a half-degree box, which is a
border rather than a junction. An unknown country follows the default, so a
missing geocoder or a failed lookup can never silence an alert. When a country
does not alert, the tracker stops fetching cameras and takes the pill down with
a single `HAZARD_NONE` frame.

The Android pieces (Overpass, the geocoder, logcat) now arrive through
interfaces, so the whole decision runs on a plain JVM:
`android/tools/HazardPolicyCheck.kt` (58 checks) is wired into `verify.sh`,
which also fails if one of those sources grows an `import android…` line.
Still never run on a phone: the Overpass fetch itself and the frame timing.

## This session: a full review, and the fixes that came out of it

The project had no version control. It has one now, and the review started
from a baseline commit so every change below can be read as a diff:

| Commit | What it holds |
|---|---|
| `5f12bf5` | Baseline: the project exactly as reviewed |
| `5debcf7` | Core + firmware: the shipping-blocking defects |
| `babc01c` | Android: the defects that would break a real BLE session |
| `cdccfc4` | The round-panel HUD redesign |

Four independent read-only reviews (Android, firmware, core/protocol/simulator,
tools/docs) produced 48 findings. The ones that were fixed:

**The watch was rebuilding the map on every loop iteration.** `on_tick` called
`face_.set_route(...)` unconditionally, which re-allocated the composite, copied
1.75 MB and invalidated the whole screen — hundreds of times a second. Route,
visibility, marker and every HUD label are now change-detected.

**The HUD was laid out for a square and the panel is round.** The bars sat at
`y=0` and `y=panel_h-height`, so on a 468 px display the manoeuvre glyph and the
distance were entirely outside the visible disc and the state name lost its
first 90 px. The desktop simulator drew a square with no mask, so its frames
looked fine and hid all of it. The HUD is now two centred pills sized from the
chord of the circle, the manoeuvre is a drawn arrow badge rather than the ASCII
characters `<` `>` `^`, and the simulator masks everything outside the disc.

**The frame reader could wedge the link.** It accepted any version and any
length, so a corrupt length made it wait for 64 KB and grow its buffer without
bound. It now rejects the header, reports `TPATH_ERR_BAD_VERSION` /
`TPATH_ERR_BAD_LENGTH`, and resynchronises over the whole junk run.

**Chunk accounting counted retransmissions twice**, so a duplicate plus a lost
chunk looked complete — and the basemap CRC was then computed over more bytes
than the allocation held. Both the model and the app now use the header's chunk
count and a seen-bitmap.

**A second basemap arriving during a decode freed buffers the worker was
reading.** The watch now refuses it and says so.

**The polyline decoder's result was discarded**, so a malformed route still
raised `ROUTE_READY` and drew a truncated line.

**The phone issued three GATT operations back to back** (CCCD write, STATUS
read, HELLO write). The stack refuses a second operation while one is open, and
a refused write was dropped from the outbox — so the watch could never handshake
and the session died silently. Each step now waits for the previous callback,
`flush()` claims the frame in the same critical section that peeked at the
queue, and a refused frame is retried instead of dropped.

**`SET_VIEW` reached the model and stopped there**, so the watch stayed
north-up however the phone asked. **The 16-byte STATUS payload was parsed as a
STATE frame**, so `has_route`/`has_basemap`/`route_id` were read as
reason/battery/rssi/uptime. **A null intent on a system restart never called
`startForeground()`** and Android killed the process.

## Still open — not fixed in this session

**Protocol and reliability**

- The phone implements none of the documented BLE reliability model: no ACK
  handling, no credit window, no retransmission timer, while
  `BLE_PROTOCOL.md:558` promises an RTO of 500 ms and 3 attempts. Either
  implement it or correct the document.
- The watch never publishes `STATUS` (`device_ble.cpp` sets it to `""` once),
  so the phone's reconnect-resume path is dead; and `nav_app.cpp` clears the
  route on connect even though the pixels stay on screen.
- The watch sends a `PING`, which is a phone→watch type, and never answers a
  `PING` with a `PONG`. The liveness probe violates the protocol in both
  directions. Wrong-direction frames are never rejected anywhere.
- The outbox is a single FIFO with no priority, so a ~150 KB basemap starves
  the 1 Hz FIX stream for seconds and the watch goes degraded mid-transfer.
- The phone never waits for `ROUTE_READY` before the basemap transfer, never
  sends `ROUTE_CLEAR`, and ignores `BASEMAP_REFRESH` / `ROUTE_EXPIRED`
  although it enables `OPT_AUTO_REFRESH`. `RECENTER` re-plans from the
  original origin instead of re-rendering around the current fix.

**Correctness gaps that are still latent**

- The C++ codec is never compared with the normative vectors — only the Kotlin
  one is, and `VectorCheck.kt` covers only the 12 phone→watch encoders, not
  the 11 watch→phone parsers. Reordering two same-width fields in the header
  would keep every `static_assert`, every vector and the Kotlin check green
  while silently changing what the watch speaks. Add `offsetof` asserts to the
  header and both vector checks.
- The model still keeps its own copy of the whole JPEG in internal DRAM, on
  top of the transport's PSRAM copy, and the CRC is computed twice.
- `make_ack` can build 517 bytes, over `TPATH_MAX_PAYLOAD` (504), and
  `append()`'s failure is ignored, so the ACK is dropped silently. Cap the nack
  list at 248.
- The simulator decodes a basemap without checking completeness or the CRC,
  so a corrupt map is swallowed there while the device rejects it.
- `geo::project()` accepts a point up to 5 % outside the bounds and returns an
  unclamped pixel, so it can draw past the image edge.
- `device_ble.cpp` ignores the Bluedroid deinit result and clears the session
  flag anyway — that flag is what the base firmware's Wi-Fi guard reads, so
  Wi-Fi can start while BLE is still up. Check the return value.

**Android app**

- The API key is baked into the APK through `buildConfigField`, and no Kotlin
  file ever reads `BuildConfig.GOOGLE_MAPS_API_KEY`, so a key supplied through
  `local.properties` is silently ignored. Delete the field.
- The manifest declares no legacy `BLUETOOTH` / `BLUETOOTH_ADMIN` permissions,
  which `minSdk=26` devices need; a denied permission on Android 8–10 throws
  out of the service.
- Pressing "Start navigation" twice creates a second client and orphans the
  first GATT connection and the old `LocationProvider`.
- The app's UI is still three text fields and a log: no map, no destination
  picker, no state card, and the API key is asked on every launch.

**Tooling and verification**

- `phone_session.py` can print four PASS lines with an empty watch log: the
  needles are only searched in the phone's log. Make it fail when the watch
  log has no `[nav]`/`[ble]` lines, and assert the route's decoded point count
  is greater than zero — the current needle also matches a failed parse.
- `verify.sh` regenerates `diagrams/*.html` instead of comparing them, so a
  stale committed diagram is silently replaced rather than detected. Add a
  `--check` mode.
- `tools/fake_phone.py`'s synthetic provider ignores the requested endpoints,
  so `ble_smoke_test.py` asks for Zurich and gets San Francisco.

**Not verified at all**

- The firmware has not been rebuilt or flashed since these changes. **Superseded:**
  the current image is built and flashed, and the two things the new image
  descriptors depend on were checked against the real library in
  `.pio/libdeps/m5stack-stopwatch/lvgl`: `LV_COLOR_FORMAT_ARGB8888`
  is `0x10` there, matching the stub, and `LV_DRAW_BUF_STRIDE_ALIGN` defaults
  to 1, so `stride = width * 4` is right.
- The nav face's pixels on the real panel (LVGL compositing, the Montserrat
  fonts, the disc clipping) have never been photographed.
- The phone→watch session still has not run.
- The hazard alert has never run on the watch: it has only been rendered by the
  desktop simulator. **Superseded:** the host-driven hazard path now runs on the
  flashed watch (see "Latest" above). The Overpass fetch, the route projection
  and the frame timing have still never run on the phone.
  **Superseded in part:** `RouteProjection`, `HazardTracker` and the country
  policy are now exercised on a plain JVM by `android/tools/HazardPolicyCheck.kt`
  in `verify.sh`. `OsmSpeedCameraClient` is still only compiled by the APK
  build.
- BLE throughput and battery life during a session are unmeasured.
- The simulator's frames still use its own simpler manoeuvre arrow and the
  5x7 bitmap font, so they show the watch's *geometry* but not its real
  typography or the drawn manoeuvre badge.

## Where things stand

Everything below was done and verified on real hardware in the previous
session. Do not redo it.

1. The project was moved from `C:\dev\m5-stopwatch-wayfinder` to
   `C:\dev\m5stack-stopwatch-wayfinder`. All content moved; the old folder is
   empty (0 entries). It still exists on disk only because the sandbox
   refuses to trash a directory that is a chat's working folder — the user
   removes it by hand. Do not recreate it and do not work in it.
2. **The basemap JPEG never decoded on the watch.** Root cause: ChaN's
   TJpgDec calls the input callback with a null buffer to mean "discard these
   bytes" — it steps over the JFIF APP0 header that way. The callback
   returned 0 there, so the decoder saw a truncated stream and refused the
   whole image. Fixed in `firmware/src/hw/device_jpeg.cpp`: the callback now
   advances `jpeg_pos` and returns the byte count even when `buff == nullptr`.
3. **The wire protocol had been lying.** `BASEMAP_READY` was raised on the
   CRC event, so the BLE smoke test printed "the watch decoded the basemap"
   while the device had in fact rejected the image. Now the model marks the
   basemap usable only after `on_basemap_decoded(true)` — after pixels exist
   — and the firmware sends `BASEMAP_READY` only then. A CRC mismatch, an
   incomplete transfer or a failed decode goes to the phone as `ERROR` with
   `TPATH_ERR_CRC` / `TPATH_ERR_JPEG_DECODE`. No wire-format change: those
   codes already existed in `include/trip_path_protocol.h`, so the 23 test
   vectors are unchanged.
4. **The offline harness now runs the firmware's real decoder**:
   `firmware/tests/jpeg_decode_test.cpp` + `firmware/tests/Makefile`, wired
   into `verify.sh`. It encodes with libjpeg, decodes with the firmware's
   `decode_jpeg_rgb565()` and compares pixel by pixel at 64x64, 468x468 and
   936x936. Compiled against the pre-fix decoder it fails all three sizes
   with "the firmware decoder refused a valid JPEG", so this bug cannot come
   back unnoticed.
5. The firmware was rebuilt and flashed (2,227,520 bytes, "Hash of data
   verified") and driven over real BLE by `tools/ble_smoke_test.py`:
   handshake accepted, ATT MTU 517, 115 route points decoded on the device
   in 120 ms, basemap decoded on the device in 25 ms ("[nav] the basemap is
   ready"), states `ROUTE_READY → BASEMAP_LOADING → NAVIGATING` at 1 Hz.
6. `./verify.sh`: **12 passed, 0 failed, 1 skipped** (the skip is the diagram
   layout checker, whose skill is not installed on this machine).

## What was done in the session after that — the phone half

The Android app had never run against a real central. It still has not (the
phone was disconnected before the run), but the code is now fixed, checked and
one command away from the run.

7. **Two showstopper defects in the Kotlin GATT client**
   (`android/app/src/main/java/com/wayfinder/companion/ble/TpathBleClient.kt`):
   * `sendHello()` fires on `STATE_CONNECTED`, but the characteristics only
     exist after service discovery, so the HELLO frame sat in the outbox and
     nothing ever flushed it. The session would have stalled at "The link is
     CONNECTED". Fixed: `flush()` at the end of `onServicesDiscovered`.
   * `flush()` could write while a write was in flight (the worker thread
     sends the route and the basemap, the main thread sends the 1 Hz fix), so
     the stack refused the second write and the head frame was written twice.
     Fixed with an explicit in-flight frame: the callback retires exactly the
     frame that was written, a refused frame is dropped instead of stalling
     the queue, and the sequence numbers are handed out under the queue's
     lock.
   * Also: the scan now restarts itself every 10 s instead of giving up, and
     the worker executor is revived after a stop (a second session in the
     same process used to plan no route at all).
8. **The app can run a session without a Google API key.** Without one it
   generates the route, draws the basemap as a JPEG on the phone and walks
   the position along the route: `OfflineRoute` (pure Kotlin geometry) and
   `OfflineProvider` (the bitmap). **The Google path is untouched** — typing a
   key into the app still uses the real Routes and Static Maps APIs, and the
   key still never leaves the phone.
9. **That geometry is machine-checked**: `tools/check_offline_route.py`
   re-encodes the Kotlin's own points with an independent Python
   implementation and compares the polyline byte for byte, its round trip
   through the reference decoder, the distances, the bearings, the route
   bounds and the padded map bounds: 351 checks.
   **What that does not prove:** it validates the *encoder and the maths*, not
   the route *shape*. The reference is built from the Kotlin's own output, and
   `tools/fake_phone.py`'s synthetic provider uses fixed legs (115 points)
   while `OfflineRoute.kt` scales its legs to the requested endpoints (~160
   points), so the two do not produce the same route. An earlier version of
   this file claimed they mirror each other exactly; they do not.
10. **`tools/phone_session.py`** drives the whole run: it grants the
    permissions, fills the app's form from a UI dump, presses "Start
    navigation", and captures the watch's serial log (COM3, **unfiltered**)
    and the phone's logcat at the same time, then prints a verdict. It waits
    for the watch to report that it is advertising before the phone starts
    looking for it.
11. The APK was rebuilt: `android/app/build/outputs/apk/debug/app-debug.apk`,
    929,700 bytes.
12. **The navigation face was rendered and shown.** `tools/nav_demo.py` runs
    the phone → watch loop on the desktop, writes the real 468×468 frames to
    `out/demo/` and asserts the states: the geometry-only phase (route from
    the polyline, `NO FIX`, `DEGRADED`), the navigating phase (basemap, route,
    marker, next manoeuvre, distance, remaining distance, ETA) and the
    off-route alert. The desktop BLE harness was also re-run against the real
    watch: `HELLO_ACK accepted=1 att_mtu=517`, `ROUTE_READY decoded_points=115
    decode_ms=120`, `BASEMAP_READY decode_ms=25 crc_ok=1`, states
    `BASEMAP_LOADING → NAVIGATING`, device log `[nav] route ready: 115 points
    in 120 ms` and `[nav] the basemap is ready`.
    **The CASIO dial is only the idle face** — the navigation face takes over
    while a central is connected, and the watch returns to the dial when it
    disconnects. That is why the watch looks like the old project when
    nothing is connected.

## What is left — one command, once the phone is attached

```powershell
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\android-sdk\platform-tools\adb.exe install -r C:\dev\m5stack-stopwatch-wayfinder\android\app\build\outputs\apk\debug\app-debug.apk
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\ble-venv\Scripts\python.exe C:\dev\m5stack-stopwatch-wayfinder\tools\phone_session.py --duration 30
```

- What to prove: `HELLO → HELLO_ACK`, route + polyline chunks, the basemap
  transfer, fixes at 1 Hz; and on the watch: the nav face takes over, the
  route renders, the basemap decodes ("[nav] the basemap is ready") and the
  watch reaches `NAVIGATING`.
- The desktop harness already proves the byte-level protocol in both
  directions, so a failure on the phone is most likely in the BLE transport
  layer — characteristic writes, MTU handling, the single-frame-in-flight
  queue — not in the protocol itself.
- Check the watch's own serial log at the same time (COM3, 115200). That log
  is the ground truth; the phone UI can hide a failure.
- The driver's verdict is crude (it looks for the app's own report strings),
  so read the serial log before trusting it.
- Also still unmeasured: BLE throughput and battery life during a session,
  and the watch's own dial / SoftAP portal / Wi-Fi weather sync with a
  navigation session running.

## Do not make the machine crawl again

The project folder holds the whole toolchain (`.toolchain`: Android SDK,
Gradle, JDK, Kotlin — roughly 200,000 files). A `grep`, a `glob` or a
`Get-ChildItem` over the **project root** walks all of it and takes minutes,
and Windows Defender scans everything it touches. That, plus only 715 MB free
of 16 GB (two leftover Gradle/Kotlin daemons holding ~1.7 GB), is what made
the desktop unusable in the middle of the last session.

- Scope every search to one narrow path; never to the project root.
- The daemons are stopped and the build runs with `--no-daemon`, so nothing
  squats afterwards. Free memory was back to ~1.6 GB.
- `Get-CimInstance Win32_SerialPort` hangs; use
  `[System.IO.Ports.SerialPort]::GetPortNames()`.

## Hard invariants — breaking one breaks the device

- The watch has **no GNSS**. It gets positions from the phone.
- The **Google API key never leaves the phone**. The watch receives pixels
  and geometry, never credentials.
- **Wi-Fi and BLE must never run concurrently** on the ESP32-S3 (DRAM). The
  navigation session owns the radio; the Wi-Fi duty cycle waits for it.
- Base-firmware rules: M5IOE1 pins gpio4/5/8 HIGH before `M5.begin()`;
  `qio_opi`; `default_16MB.csv`; never `esp_light_sleep_start()` while VBUS
  ≥ 4000 mV; never `WiFi.scanNetworks()` while the SoftAP runs.
- The panel size is read at runtime from `M5.Display.width()/height()` —
  never hard-code 466 or 468; design for r ≤ 233.
- `base-firmware/m5stack-stopwatch-casio/include/watch_config.h` (copied from
  `watch_config.h.example`, no credentials) stays gitignored;
  `auto_display` must stay true.
- `include/trip_path_protocol.h` is the normative wire format. The 24
  vectors in `testvectors/` are generated by `tools/gen_test_vectors.py` —
  never hand-edit them. Change the header first, regenerate the vectors,
  then update the Kotlin.

## Do not touch

- `C:\dev\m5stack-stopwatch-casio` — the **original upstream clone** of the
  base firmware. It is not part of this project. Never delete or modify it.
- `C:\dev\m5-stopwatch-wayfinder` — the empty old project folder. The user
  removes it by hand.
- `base-firmware/m5stack-stopwatch-casio` is the **in-project** checkout that
  the navigation code is synced into. Re-sync it before every flash:
  `./firmware/sync_base_firmware.sh <that path>`.

## Toolchain (vendored inside the project, nothing installed system-wide)

- JDK `.toolchain\jdk\jdk-17.0.21.1+2` · Gradle `.toolchain\gradle-8.7\bin\gradle.bat`
- Android SDK `.toolchain\android-sdk` (adb in `platform-tools`)
- Kotlin `.toolchain\kotlinc\bin\kotlinc.bat` (2.0.21)
- Python venv with bleak + Pillow `.toolchain\ble-venv\Scripts\python.exe`
- make/gcc/g++ `C:\msys64\ucrt64\bin` · Git Bash `C:\Program Files\Git\bin\bash.exe`
- PlatformIO 6.2.0 (`pio` on PATH)

`android/local.properties` must keep
`sdk.dir=C:/dev/m5stack-stopwatch-wayfinder/.toolchain/android-sdk` —
**forward slashes**; Java's `Properties.load` eats backslashes.

## Commands that work

```powershell
# desktop harness (everything)
$env:JAVA_HOME = "C:\dev\m5stack-stopwatch-wayfinder\.toolchain\jdk\jdk-17.0.21.1+2"
$env:PATH = "C:\dev\m5stack-stopwatch-wayfinder\.toolchain\kotlinc\bin;C:\msys64\ucrt64\bin;C:\Program Files\Git\usr\bin;C:\Program Files\Git\bin;$env:JAVA_HOME\bin;$env:PATH"
& 'C:\Program Files\Git\bin\bash.exe' -lc "cd /c/dev/m5stack-stopwatch-wayfinder && ./verify.sh"

# the phone on the watch
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\android-sdk\platform-tools\adb.exe devices
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\android-sdk\platform-tools\adb.exe install -r C:\dev\m5stack-stopwatch-wayfinder\android\app\build\outputs\apk\debug\app-debug.apk
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\ble-venv\Scripts\python.exe C:\dev\m5stack-stopwatch-wayfinder\tools\phone_session.py --duration 30

# rebuild the APK (no daemon left behind)
$env:ANDROID_SDK_ROOT = "C:\dev\m5stack-stopwatch-wayfinder\.toolchain\android-sdk"
$env:ANDROID_HOME = $env:ANDROID_SDK_ROOT
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\gradle-8.7\bin\gradle.bat -p C:\dev\m5stack-stopwatch-wayfinder\android --no-daemon assembleDebug

# build and flash the firmware (sync the base checkout first)
pio run -d C:\dev\m5stack-stopwatch-wayfinder\base-firmware\m5stack-stopwatch-casio -e m5stack-stopwatch
pio run -d C:\dev\m5stack-stopwatch-wayfinder\base-firmware\m5stack-stopwatch-casio -e m5stack-stopwatch --target upload --upload-port COM3

# drive the watch over real BLE (desktop half)
& C:\dev\m5stack-stopwatch-wayfinder\.toolchain\ble-venv\Scripts\python.exe C:\dev\m5stack-stopwatch-wayfinder\tools\ble_smoke_test.py --duration 25

# read the watch's serial log (capture UNFILTERED - a filter once hid the error)
$port = New-Object System.IO.Ports.SerialPort 'COM3', 115200, 'None', 8, 'One'
$port.ReadTimeout = 500; $port.Open(); Start-Sleep -Seconds 22; $out = $port.ReadExisting(); $port.Close()
```

Note: opening COM3 resets the watch (`rst:0x15 USB_UART_CHIP_RESET`); it
reboots into the nav firmware and starts advertising again by itself. The
serial log therefore always opens with the boot banner.

## Read these first

`README.md` (overview + verification table), `DESIGN.md`, `BLE_PROTOCOL.md`
(frame layouts and the `BASEMAP_READY` contract), `firmware/README.md`
(how the navigation code is integrated into the base firmware).

Work from evidence, not assumption: when the watch misbehaves, read the
watch's serial log before touching the code.
