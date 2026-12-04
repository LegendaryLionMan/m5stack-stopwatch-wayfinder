# Wayfinder requirements

| ID | Need | Acceptance |
|---|---|---|
| WAY-001 | Show route, basemap and position on a C152. | The watch completes handshake, route and basemap transfer and displays movement from a real phone. |
| WAY-002 | Keep routing, GPS and provider keys on the companion. | Keyless synthetic mode works in the host harness. Live Android uses its own route provider and sends only the data required by the watch. |
| WAY-003 | Keep the BLE link responsive through reconnect and teardown. | A dropped link resumes within the supported policy. The watch restores its base dial and power/radio behavior after exit. |
| WAY-004 | Handle optional hazard notices without blocking navigation. | A supported phone feed produces a notice. The project verifies timing, clearing, and country policy on the intended phone and watch. |
| WAY-005 | Give the owner a printable reference. | The [HTML quick reference](../quick-reference.html) opens offline and matches the verified controls and setup flow. |

See [design](../DESIGN.md) and [wire protocol](../BLE_PROTOCOL.md).
