# Wayfinder development

## Host checks & Android build

Use Git Bash or a POSIX shell with Python, C/C++ and JPEG/PNG dependencies for `verify.sh`. The Android workflow uses the Gradle wrapper and JDK/SDK versions described in the [handoff](../NEXT-CHAT.md).

```powershell
python tools/project.py doctor --offline
python tools/project.py check
python tools/check_documentation.py
python tools/security_audit.py
python tools/project.py verify --native-only
```

## Watch build & flash (Casio base integration)

Build the watch as described in [firmware integration](../firmware/README.md). Preserve BLE/Wi-Fi arbitration, queue-only BLE callbacks (`BTC_TASK` stack safety), and the C152 panel/PSRAM initialization (`M5IOE1` `G4/G5/G8` HIGH before `M5.begin()`, `qio_opi`, `default_16MB.csv`).

```powershell
bash firmware/sync_base_firmware.sh base-firmware/m5stack-stopwatch-casio
pio run -d base-firmware/m5stack-stopwatch-casio -e m5stack-stopwatch -t upload --upload-port COMx
python tools/serial_log.py --port COMx --duration 40
python tools/bench_hw.py --port COMx
```

## C152 USB bring-up & recovery

```mermaid
flowchart TD
  Plug["Connect watch via USB-C data cable"] --> Port{"Serial port visible<br/>(pio device list)?"}
  Port -- "No" --> Hold["Hold Power ~2 s until green LED lights up,<br/>release, then recheck port"]
  Hold --> Port2{"Port visible now?"}
  Port2 -- "No" --> FailCable["Check USB data cable / host driver and stop"]
  Port2 -- "Yes" --> Mon
  Port -- "Yes" --> Mon["Open serial_log.py (DTR/RTS false)<br/>at 115200 baud"]
  Mon --> Log{"See 468x468 + [nav] session started?"}
  Log -- "No (I2C/panel error)" --> Exp["Check M5IOE1 (0x4F) G4/G5/G8 sequencing<br/>before M5.begin()"]
  Log -- "Yes" --> Face{"BLE demo shows Wayfinder map?"}
  Face -- "Yes" --> Done["USB & display bring-up verified"]
  Face -- "No (black or Casio idle)" --> Stride["Verify BLE connection, aod=off,<br/>and LV_COLOR_FORMAT_A8 icons"]
```

**Written USB bring-up & recovery sequence:**
1. Connect with a USB-C data cable and run `pio device list`; if no port appears, hold Power `~2 s` until the green LED lights up, release, and recheck.
2. Open `python tools/serial_log.py --port COMx --duration 40` (keeps DTR/RTS disabled so the watch is not held in reset).
3. Confirm `panel=468 x 468` and `[nav] navigation session started`. If the screen stays on Casio idle, start a BLE session (`tools/ble_smoke_test.py --duration 60 --hazard` or the Android app).

## Maintainer references

- [C152 Hardware & Optimization Playbook](HARDWARE-PLAYBOOK.md) — LVGL 9.6 rules, PSRAM buffers, even `CO5300` invalidation, CPU scaling, Safe Mode.
- [Full-Stack Technical Reference](STACK-REFERENCE.md) — official C152 pinmaps, power tiers, and partition layout.
- [M5Stack Ecosystem Map](M5STACK-ECOSYSTEM.md) — upstream drivers and sibling StopWatch repositories.
- [Owner Quick Reference](../quick-reference.html) — update wearer language after changing a gesture or session state.
