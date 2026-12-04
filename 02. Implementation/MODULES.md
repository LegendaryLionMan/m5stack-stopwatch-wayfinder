# Wayfinder modules

| Module | Location | Scope |
|---|---|---|
| Transport and route decoding | [core](../core), [include](../include), [test vectors](../testvectors) | Shared framing, projection, navigation state, and golden protocol data. |
| Desktop watch | [native](../native), [tools](../tools) | Offline session, visual replay, and synthetic provider. |
| Watch app | [firmware](../firmware/README.md) | Tracked integration sources for the local Casio firmware checkout under `base-firmware/`. |
| Android companion | [android](../android/README.md) | Permissions, routing, BLE client, known device checks, and optional provider keys. |

Keep the integrated checkout as a build input. Apply Wayfinder changes to tracked sources and sync the local base with the documented tool. The legacy Casio portal parser has its own framing and requires its own reproduction before carrying over the template parser change.
