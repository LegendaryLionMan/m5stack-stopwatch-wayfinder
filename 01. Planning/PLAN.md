# Wayfinder plan

- Preserve the existing [navigation design](../DESIGN.md) and [TPATH/1 protocol](../BLE_PROTOCOL.md). Use the deterministic desktop session to validate route, basemap and reconnect behavior.
- Use the [active hazard design and plan](../docs/superpowers/plans/2026-12-04-speed-camera-hazard.md) and keep its on-device status distinct from host tests.
- Run an attached Android phone and the intended C152 together. Record GATT, route, reconnect, app background operation, and cleanup of Wi-Fi and sleep behavior.
- Qualify power consumption and optional live providers before distribution. See the [handoff](../NEXT-CHAT.md) for known observations and setup commands.

## Decisions

- **2026-12-04, WAY-004 country policy.** The hazard tracker will gate alerts with a bundled per-country table that **alerts by default**, plus an opt-out list. The chosen rule keeps today's behaviour (alerts are unconditional) while giving the policy a mechanism to switch countries off. Not implemented yet; the phone-side tracker still alerts unconditionally.
- **2026-12-04, BLE callback.** Frame handling stays off the Bluedroid callback task: it had 72 bytes of headroom and rebooted the watch ([WAY-BUG-002](../03.%20Testing/BUG_REPORT.md#way-bug-002)). `NavApp::on_ble_frame` only queues.
- **2026-12-04, ACK window.** The watch resets its cumulative ACK window when a central connects, because the window is per-link state. The watch's own outbound sequence keeps counting across links.
