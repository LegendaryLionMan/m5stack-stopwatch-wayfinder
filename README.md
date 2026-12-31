<p align="center">
  <img src="04.%20Documentation/header-banner.png" alt="Wayfinder Navigator banner" width="100%">
</p>

<h1 align="center">Wayfinder — Trip-Path Navigation for M5Stack StopWatch</h1>

<p align="center">
  Turns an <strong>M5Stack StopWatch C152 (ESP32-S3R8 · 468×468 round AMOLED)</strong> into a live motorcycle mini-navigator: light-mode map, royal-blue route with white corner chevrons, white heading puck, floating European speed-limit alerts, and Android companion over <strong>TPATH/1 BLE</strong>.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/release-v2.1.0-f0c53c?style=for-the-badge" alt="Release v2.1.0">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-38bdf8?style=for-the-badge" alt="MIT License"></a>
  <img src="https://img.shields.io/badge/hardware-M5Stack%20StopWatch%20(ESP32--S3)-0f1b2e?style=for-the-badge" alt="M5Stack StopWatch ESP32-S3">
  <img src="https://img.shields.io/badge/UI-LVGL%209.6%20%2B%20M5GFX-137f8e?style=for-the-badge" alt="LVGL 9.6 and M5GFX">
  <img src="https://img.shields.io/badge/BLE-TPATH%2F1-1d63ed?style=for-the-badge" alt="TPATH/1 BLE">
</p>

<p align="center">
  <a href="#visual-preview">Visual Preview</a> ·
  <a href="#try-it-in-two-minutes">Try It</a> ·
  <a href="#what-is-in-here">Project Map</a> ·
  <a href="#the-three-tiers">Three Tiers</a> ·
  <a href="#verification">Verification</a> ·
  <a href="quick-reference.html">Quick Reference</a>
</p>

---

## Visual Preview

| 1. Map View (`468×468`) | 2. Green Glance (`468×468`) | 3. Compass HSI (`468×468`) | 4. Ride Cockpit (`468×468`) |
| :---: | :---: | :---: | :---: |
| <img src="qa_screenshots/sim_01_map.png" width="185" alt="Wayfinder Map View showing crisp light-mode streets, bold royal-blue route with white corner chevrons, white navigation puck, top clock pill, and dark bottom turn card"> | <img src="qa_screenshots/sim_04_glance.png" width="185" alt="Wayfinder Green Glance Mode with pure black AMOLED background, teal turn banner, docked Then lookahead pill, ETA with local arrival clock, and giant 58px speedometer"> | <img src="qa_screenshots/sim_05_compass.png" width="185" alt="Wayfinder Compass HSI Mode with 72-tick rotating aviation dial, red North pointer, glowing target beacon, sky-blue dart, distance to turn, and heading readout"> | <img src="qa_screenshots/sim_06_ride.png" width="185" alt="Wayfinder Ride Cockpit with curved radial BMI270 lean-angle arc, amber peak dots, trip timer, three tactile pill toggles, and battery USB BLE status"> |
| **MAP**: Instant `0.7x–2.1x` zoom, blue route + chevrons, turn card. | **GLANCE**: Teal turn + **`Then`**, ETA, **giant speed** (1 m readable). | **COMPASS**: 72-tick rotating HSI rose + target beacon + heading. | **RIDE**: Curved lean-angle arc + trip + `DAY` / `SND` / `ZERO` toggles. |

<p align="center">
  <img src="qa_screenshots/sim_03_map_hazard.png" width="185" alt="Wayfinder Map View with active European red-ringed 50 speed-limit sign and amber 250 m distance pill">
  &nbsp;&nbsp;&nbsp;
  <img src="qa_screenshots/sim_07_standby.png" width="185" alt="Wayfinder dark Standby screen replacing the Casio clock, showing local time, BLE link pill, and battery USB status">
  <br>
  <strong>Speed-Camera Alert</strong> (left) · <strong>Dark Wayfinder Standby</strong> (right — no Casio clock)
</p>

<p align="center">
  <img src="qa_screenshots/04_quick_reference.png" width="520" alt="Wayfinder Owner Quick Reference Card showing dark hero, light/dark toggle, annotated SVG dial, controls, and 3-state gallery">
  <br>
  <strong>Owner Quick Reference</strong> (<a href="quick-reference.html"><code>quick-reference.html</code></a>) — offline single-page print layout with light/dark theme toggle &amp; annotated dial.
</p>

---

The watch cannot route, cannot geolocate and must never hold a Google API
key. The phone does all three and pushes the result over BLE with a small
custom protocol, **TPATH/1**.

**This repository contains the working code, not just the design.** A desktop
simulator and a host-side fake phone implement both halves of the protocol,
so the whole phone → watch data path runs — and is tested — without either
device.

---

## Project workflow

Run `python tools/project.py status` for the active stage, `python tools/project.py check` for the layout, and `python tools/project.py verify` for configured checks.

- [Requirements](00.%20Requirements/REQUIREMENTS.md) and [plan](01.%20Planning/PLAN.md)
- [Implementation map](02.%20Implementation/MODULES.md), [test evidence](03.%20Testing/TESTING.md), and [bug report](03.%20Testing/BUG_REPORT.md)
- [Printable owner card](quick-reference.html)
- [Development and upstream references](04.%20Documentation/DEVELOPMENT.md) and [release checklist](05.%20Go-Live/RELEASE.md)

## Try it in two minutes

```bash
cd m5-stopwatch-wayfinder

# 1. build the desktop watch simulator
make -C native

# 2. start the fake phone (it is the TCP server)
python3 tools/fake_phone.py --port 5555 --provider synthetic

# 3. in another terminal, run the watch
./native/watch_sim --host 127.0.0.1 --port 5555 --out-dir out --duration-ms 20000
```

The simulator prints the watch's state as it goes and writes real 468×468 PNG
frames to `out/`:

```
watch_sim: connected to 127.0.0.1:5555
watch_sim: HELLO_ACK sent
STATE ROUTE_READY route=0 fix=0 progress=0 remaining=0 offroute=0 next=-1 nextdist=-1 eta=0 basemap=0
STATE BASEMAP_LOADING route=1 fix=0 progress=0 remaining=2314 offroute=0 next=0 nextdist=391 eta=231 basemap=0
STATE DEGRADED route=1 fix=0 progress=0 remaining=2314 offroute=0 next=0 nextdist=391 eta=231 basemap=1
STATE NAVIGATING route=1 fix=1 progress=10 remaining=2304 offroute=0 next=0 nextdist=381 eta=230 basemap=1
...
watch_sim: finished, wrote 27 frames to out
```

`out/frame_0003.png` is what the watch shows: the basemap, the route, the
marker and the HUD.

![the simulated watch screen](docs/screenshot.png)

### Look at the navigation face

The CASIO dial is only the *idle* face: the navigation face takes over the
panel while a session is live, and the watch falls back to the dial when the
central disconnects. To see the navigation UI without a phone, run the demo —
it drives the whole phone → watch loop on the desktop and writes the real
468×468 frames to disk:

```bash
python3 tools/nav_demo.py --off-route        # frames land in out/demo/
```

That prints the state timeline and writes `out/demo/nominal/frame_*.png` and
`out/demo/offroute/frame_*.png`: the geometry-only phase (route drawn from
the polyline, `NO FIX`, `DEGRADED`), the navigating phase (basemap, route,
marker, next manoeuvre, distance, remaining distance and ETA) and the
off-route alert.

To watch it on the real hardware instead, drive the watch over BLE and look
at the panel while it runs:

```bash
python3 tools/ble_smoke_test.py --duration 120
```

The fake phone can use the real Google APIs instead of the synthetic ones:

```bash
python3 tools/fake_phone.py --port 5555 --provider google --api-key "$GOOGLE_MAPS_API_KEY"
```

---

## What is in here

| Path | What it is |
|---|---|
| **`DESIGN.md`** | The full design: architecture, comparison with the base firmware, rendering pipeline, memory and power budgets, security, risks, milestones |
| **`BLE_PROTOCOL.md`** | The TPATH/1 wire format: GATT layout, framing, message catalogue, object transfer, reliability model, state machine, Google's terms |
| **`include/trip_path_protocol.h`** | **Normative.** Every byte layout, with 21 compile-time size assertions |
| **`core/`** | Portable C++: geometry, the TPATH codec, the navigation model, the rasteriser. Compiled by *both* the firmware and the simulator |
| **`native/`** | The desktop watch simulator: renders the real screen to PNG |
| **`tools/fake_phone.py`** | The host-side phone: TPATH over TCP, with a synthetic or a real Google provider |
| **`tools/ble_smoke_test.py`** | The host-side phone over **real BLE**: drives an actual watch |
| **`tools/nav_demo.py`** | Renders the navigation face: runs the phone → watch loop on the desktop, writes the 468×468 frames and asserts the states |
| **`tools/phone_session.py`** | The **Android** app over real BLE: drives the app on an attached phone against an actual watch, with the watch's serial log open at the same time |
| **`tools/check_offline_route.py`** | Checks the encoder, distances, bearings and bounds of the route the app generates itself against an independent Python implementation |
| **`tests/`** | Unit tests for the core |
| **`firmware/`** | The ESP32 firmware sources and the integration guide |
| **`android/`** | The Android companion app |
| **`testvectors/`** | 24 machine-checked vectors, generated from the header |
| **`diagrams/`** | Four self-contained HTML diagrams |

---

## The three tiers

### 1. The desktop simulator — runs here, today

The simulator and the fake phone implement both halves of TPATH/1 over TCP.
The simulator compiles the **same** `core/` sources as the firmware and
renders the same pixels, so what you see is what the watch draws.

```bash
make -C native                 # build
make -C tests                  # unit tests
python3 tools/e2e_test.py --off-route   # the full loop, asserted
```

`tools/e2e_test.py` starts both halves and asserts the whole session: the
handshake, the decoded route, the CRC-checked basemap, the transition to
`NAVIGATING`, the advancing progress and the off-route detection.

### 2. The ESP32 firmware — built, flashed and run on a real watch

The firmware is written against
[`LegendaryLionMan/m5stack-stopwatch-casio`](https://github.com/LegendaryLionMan/m5stack-stopwatch-casio)
(MIT) and reuses its display, power and UI infrastructure.

```bash
git clone https://github.com/LegendaryLionMan/m5stack-stopwatch-casio.git
cd m5stack-stopwatch-casio
git apply /path/to/m5-stopwatch-wayfinder/firmware/platformio.ini.patch
git apply /path/to/m5-stopwatch-wayfinder/firmware/main_esp32.patch
/path/to/m5-stopwatch-wayfinder/firmware/sync_base_firmware.sh .
pio run -e m5stack-stopwatch
pio run -e m5stack-stopwatch --target upload --upload-port COM3
```

**[`firmware/README.md`](firmware/README.md) has the exact edits**, with the
anchor text and the line numbers for every change to `main_esp32.cpp`.

### 3. The Android app — builds; not yet run on a phone

```bash
cd android
./gradlew assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

The app has **no third-party runtime dependencies**: only `BluetoothGatt`,
`LocationManager`, `HttpURLConnection` and `org.json`. See
[`android/README.md`](android/README.md) for the API key setup and for the
`sdk.dir` format (forward slashes — Java's property parser eats backslashes).

It runs in two modes. With a Google API key it plans a real route and fetches a
real basemap from the Static Maps API; the key never leaves the phone. Without
one it generates the route, draws the basemap and walks the position itself —
the same geometry the desktop harness uses, which is checked byte for byte by
`tools/check_offline_route.py`. Either way the BLE transport, the framing and
the watch's behaviour are the same, so the offline mode exercises the link
without a network or a credential.

To drive it against a real watch, with the watch's serial log open at the
same time:

```bash
python tools/phone_session.py --duration 30
```

---

## The protocol in one paragraph

TPATH/1 is a framed, sequenced, reliable protocol over a single BLE link.
Eight-byte header (magic, version, type, flags, sequence, length), then a
payload. Phone → watch is `0x01–0x7F`, watch → phone is `0x80–0xFF`. The
route geometry arrives as ASCII polylines in 500-byte chunks; the basemap
arrives as a JPEG in 500-byte chunks with a CRC-16/CCITT-FALSE over the whole
image, so a corrupt map can never replace a good one. Only the watch
acknowledges: it answers with a cumulative sequence number and a 32-bit
reorder bitmap, so a lost frame costs one retransmission and not a
head-of-line stall. Every frame is under 512 bytes, deliberately below the
514-byte ATT payload at MTU 517.

**The Google API key never leaves the phone.** The watch receives pixels and
geometry, not credentials.

---

## Verification

```bash
./verify.sh            # everything
./verify.sh --quick    # skip the 30-second end-to-end session
```

| Check | What it proves |
|---|---|
| The header compiles as C11 and C++17 | The wire format is valid in both languages, and every size constant matches its struct |
| The test vectors match the header | The published vectors cannot drift from the normative header |
| The core unit tests | 158 assertions over the polyline decoder, the projection, route snapping, the framing, the CRC and the navigation state machine |
| The simulator builds and runs | The desktop harness is real |
| The firmware type-checks | The ESP32 sources compile against stub headers, so there are no syntax or type errors |
| The firmware's own JPEG decoder runs on the desktop | The watch's real TJpgDec path is compiled and compared against libjpeg pixel by pixel, so a decoder that only works in the simulator cannot slip through |
| The Kotlin codec matches the C header | The Android app and the watch produce **byte-identical** frames |
| The app's generated route matches the reference maths | The polyline encoder, the decoder round trip, the distances, the bearings and the bounds of the route the phone generates without a Google API key agree with an independent implementation. It does **not** prove the route shape matches `tools/fake_phone.py` — the two build different routes |
| The end-to-end session | The phone and the watch complete a real session, in two scenarios |

### What has been verified on real hardware

The firmware has been built with the real ESP32-S3 toolchain, flashed onto a
real M5Stack StopWatch, and driven over a real BLE link by
`tools/ble_smoke_test.py`:

| Measurement | Result |
|---|---|
| Panel size reported by the driver | 468 x 468 |
| Firmware size | 77 KB RAM (23.6 %), 2.2 MB flash (34 %) |
| BLE handshake | `HELLO_ACK` accepted=1, ATT MTU 517 |
| Route | 115 points decoded on the device in 120 ms |
| Basemap | 64,709 bytes in 130 chunks, CRC verified, decoded on the device in 25 ms (`[nav] the basemap is ready`) |
| State machine | `HANDSHAKE` → `ROUTE_READY` → `BASEMAP_LOADING` → `NAVIGATING` |
| Free PSRAM during the session | 5,914 KB |
| Wi-Fi during a session | suspended, as the radio rules require |

### What has *not* been verified here

Being straight about this, because it matters:

* **The Android app has never run on a phone.** No phone was attached to the
  build machine. The APK builds, and the phone half of the protocol is
  byte-identical to the C header, but the GATT client has not been exercised
  against a real central.
* The measured BLE throughput and the battery life during a session are
  still to be measured with a phone.
* The desktop simulator renders with libpng/libjpeg on a desktop CPU; the
  firmware renders with TJpgDec into PSRAM and LVGL on the device.
* The watch's own dial, the SoftAP portal and the Wi-Fi weather sync have
  not been re-checked with the navigation session running.

---

## Licence

MIT. The base firmware, the LVGL library, TJpgDec and M5Unified carry their
own licences. Using the Google Maps Platform comes with its own terms — see
[`BLE_PROTOCOL.md`](BLE_PROTOCOL.md), section "Terms and licensing".
