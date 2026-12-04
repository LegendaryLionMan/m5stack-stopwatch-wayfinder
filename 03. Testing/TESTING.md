# Wayfinder testing

| Requirement | Check |
|---|---|
| WAY-001, WAY-003 | `python tools/project.py verify --native-only` runs the offline suite, including the wire format, JPEG decoder, C/Kotlin vectors and session. |
| WAY-001 | Build the integrated C152 image using the [firmware instructions](../firmware/README.md). Use the phone-and-watch acceptance steps from the [handoff](../NEXT-CHAT.md). |
| WAY-002, WAY-004 | Build the APK per [Android documentation](../android/README.md). Run its synthetic and live cases on an attached Android device. |
| WAY-005 | Open the owner card offline, check narrow layout and print, then compare the connection and button instructions with the paired hardware. |

The [README's hardware evidence](../README.md#what-has-been-verified-on-real-hardware) describes a prior C152 session driven by the host BLE tool. The host-driven hazard path is now verified on the flashed watch as well; physical Android pairing and background behavior remain pending.

## Migration evidence

| Date | Scope | Result |
|---|---|---|
| 2026-12-04 | Current Wayfinder branch, Windows Git Bash | `bash verify.sh` reported 12 passed, 0 failed and 1 skipped. The optional diagram layout script is unavailable. Protocol vectors, C/Kotlin agreement, JPEG decoding and the end-to-end host session passed. |
| 2026-12-04 | Current Android checkout, JDK 17 and Gradle wrapper | `android/gradlew.bat -p android --no-daemon --offline assembleDebug` succeeded. Physical Android acceptance remains pending. |
| 2026-12-04 | Chrome and local owner card | Offline layout at 375 px, print control and one A4 page passed. |
| 2026-12-04 | ESP32 C152, Casio base `23e6e39` plus current Wayfinder sources | The firmware build correctly rejected stale copied sources. After syncing, `bash firmware/sync_base_firmware.sh --build base-firmware/m5stack-stopwatch-casio` built successfully using 77,640 bytes of RAM and 2,231,609 bytes of flash. Paired-phone testing remains pending. |
| 2026-12-04 | `hazard/speed-cameras`, the camera glyph in the bottom HUD pill, Windows Git Bash | `python tools/project.py verify` ran the host suite (12 passed, 0 failed, 1 skipped) and, after `bash firmware/sync_base_firmware.sh base-firmware/m5stack-stopwatch-casio`, built the integrated image with 77,688 bytes of RAM and 2,232,509 bytes of flash. The build gate refuses a stale base copy, so the sync has to run first. The alert itself has only been rendered by the desktop simulator; nothing was flashed. |
| 2026-12-04 | `hazard/speed-cameras`, flashed C152 on COM3, host BLE tool over a MediaTek Bluetooth adapter | The integrated image was flashed (`pio run -t upload`, hash verified) and driven with `python tools/ble_smoke_test.py --duration 20 --hazard`. The watch answered HELLO_ACK (att_mtu=517), decoded the route (115 points) and the basemap (64,709 bytes in 130 chunks, BASEMAP_READY crc_ok=1), reached NAVIGATING and sent 38 STATE frames. The serial log shows the whole hazard lifecycle: `[nav] hazard kind=1 limit=50 km/h distance=120 m`, 84 m, 48 m, 12 m, then `kind=0`. The panel cannot be captured from the host, so the watch reports the geometry it laid out instead: `[nav] hazard pill laid out: glyph x=25 text x=65 text w=147 pill w=238`. |
| 2026-12-04 | `hazard/speed-cameras`, flashed C152, Bluetooth-task stack panic | One of the first three sessions died on a stack canary in `BTC_TASK` and the watch rebooted ([WAY-BUG-002](BUG_REPORT.md#way-bug-002)). Measuring the task's high-water mark showed 72 bytes of headroom while frames were parsed, logged and notified on the BLE callback. Frames and link events are now handed to the main task; the same measurement reports 768 bytes, and three consecutive sessions with a full alert-and-clear cycle passed on the final image. |
| 2026-12-04 | `hazard/speed-cameras`, final sources, Windows Git Bash | `python tools/project.py verify` ran the host suite (12 passed, 0 failed, 1 skipped) and, after `bash firmware/sync_base_firmware.sh base-firmware/m5stack-stopwatch-casio`, built the integrated image with 77,712 bytes of RAM and 2,235,153 bytes of flash. That image is the one flashed for the rows above. |
| 2026-12-04 | `hazard/speed-cameras`, flashed C152, ACK window reset on connect | The watch now clears its cumulative ACK window when a central connects, because the window is per-link state. Two consecutive sessions on the flashed image both acknowledged `ack_seq=1 bitmap=0x00000000` on the HELLO, then `ack_seq=4` and `ack_seq=12`; before the change the second session started against the previous link's `ack_seq=12 bitmap=0x7FFFFFFF`. Host suite 12 passed, 0 failed, 1 skipped; image 77,712 bytes of RAM and 2,235,169 bytes of flash. |
