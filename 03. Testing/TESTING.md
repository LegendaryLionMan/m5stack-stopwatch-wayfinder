# Wayfinder testing

| Requirement | Check |
|---|---|
| WAY-001, WAY-003 | `python tools/project.py verify --native-only` runs the offline suite, including the wire format, JPEG decoder, C/Kotlin vectors and session. |
| WAY-001 | Build the integrated C152 image using the [firmware instructions](../firmware/README.md). Use the phone-and-watch acceptance steps from the [handoff](../NEXT-CHAT.md). |
| WAY-002, WAY-004 | Build the APK per [Android documentation](../android/README.md). Run its synthetic and live cases on an attached Android device. |
| WAY-005 | Open the owner card offline, check narrow layout and print, then compare the connection and button instructions with the paired hardware. |

The [README's hardware evidence](../README.md#what-has-been-verified-on-real-hardware) describes a prior C152 session driven by the host BLE tool. Physical Android pairing, background behavior, and live hazard display remain pending.

## Migration evidence

| Date | Scope | Result |
|---|---|---|
| 2026-12-04 | Current Wayfinder branch, Windows Git Bash | `bash verify.sh` reported 12 passed, 0 failed and 1 skipped. The optional diagram layout script is unavailable. Protocol vectors, C/Kotlin agreement, JPEG decoding and the end-to-end host session passed. |
| 2026-12-04 | Current Android checkout, JDK 17 and Gradle wrapper | `android/gradlew.bat -p android --no-daemon --offline assembleDebug` succeeded. Physical Android acceptance remains pending. |
| 2026-12-04 | Chrome and local owner card | Offline layout at 375 px, print control and one A4 page passed. |
| 2026-12-04 | ESP32 C152, Casio base `23e6e39` plus current Wayfinder sources | The firmware build correctly rejected stale copied sources. After syncing, `bash firmware/sync_base_firmware.sh --build base-firmware/m5stack-stopwatch-casio` built successfully using 77,640 bytes of RAM and 2,231,609 bytes of flash. Paired-phone testing remains pending. |
| 2026-12-04 | `hazard/speed-cameras`, the camera glyph in the bottom HUD pill, Windows Git Bash | `python tools/project.py verify` ran the host suite (12 passed, 0 failed, 1 skipped) and, after `bash firmware/sync_base_firmware.sh base-firmware/m5stack-stopwatch-casio`, built the integrated image with 77,688 bytes of RAM and 2,232,509 bytes of flash. The build gate refuses a stale base copy, so the sync has to run first. The alert itself has only been rendered by the desktop simulator; nothing was flashed. |
