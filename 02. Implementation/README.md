# Wayfinder implementation

Index of implementation modules for Wayfinder:

- [Module map](MODULES.md) — overview of the shared core, desktop simulator, firmware integration, and Android companion.
- [Shared core](../core) and [wire protocol](../BLE_PROTOCOL.md) — `TPATH/1` framing, projection, navigation model, and RGB565 rasterizer.
- [ESP32 firmware integration](../firmware/README.md) — `nav_app`, `nav_face`, `device_ble`, `device_jpeg`, and TJpgDec decoder synced into the local Casio base.
- [Desktop simulator](../native) — renders the 468×468 round panel to PNG using the shared core.
- [Android companion](../android/README.md) — BLE GATT client, routing/basemap providers, and speed-camera hazard policy.
