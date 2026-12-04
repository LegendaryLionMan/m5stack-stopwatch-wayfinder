# Wayfinder plan

- Preserve the existing [navigation design](../DESIGN.md) and [TPATH/1 protocol](../BLE_PROTOCOL.md). Use the deterministic desktop session to validate route, basemap and reconnect behavior.
- Use the [active hazard design and plan](../docs/superpowers/plans/2026-12-04-speed-camera-hazard.md) and keep its on-device status distinct from host tests.
- Run an attached Android phone and the intended C152 together. Record GATT, route, reconnect, app background operation, and cleanup of Wi-Fi and sleep behavior.
- Qualify power consumption and optional live providers before distribution. See the [handoff](../NEXT-CHAT.md) for known observations and setup commands.
