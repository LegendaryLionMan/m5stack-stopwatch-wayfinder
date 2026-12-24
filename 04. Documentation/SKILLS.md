# Wayfinder skills

## Project-specific guides

- [stopwatch-project](../.agents/skills/stopwatch-project/SKILL.md) for lifecycle, diagnostics, and release evidence.
- [firmware integration](../firmware/README.md) for the Casio base, display, BLE, and power constraints.
- [protocol](../BLE_PROTOCOL.md) and [Android build notes](../android/README.md) for phone/watch compatibility checks.

## Synced StopWatch boilerplate skills

All skills are mirrored identically under `.agents/skills/` and `.github/skills/`:

- `stopwatch-project` — lifecycle stage checks, verification, and release workflow.
- `stopwatch-device-bringup` — C152 USB/JTAG flashing and display bring-up.
- `stopwatch-ui-layout` — 468×468 round AMOLED layout and LVGL 9.6 patterns.
- `stopwatch-power-telemetry` — power rails, sleep guards, and battery estimates.
- `stopwatch-sensors-audio` — IMU, audio, and haptic sensor guidelines.
- `stopwatch-storage-safemode` — NVS safety and radio/storage patterns.
- `stopwatch-quick-reference` — printable offline owner card maintenance.
- `maintain-project-docs` — documentation consistency and link checking.
- `security-and-deps` — secrets, `.gitignore`, and dependency hygiene.
- `boilerplate-upgrade` — checking and applying upstream boilerplate releases.
- `boilerplate-contribute` — promoting reusable C152 learnings upstream.
