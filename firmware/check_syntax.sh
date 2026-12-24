#!/usr/bin/env bash
# check_syntax.sh — type-check the ESP32 firmware without an ESP32 toolchain.
#
# The real build uses PlatformIO and the ESP32 Arduino core. This script
# compiles the firmware sources against the minimal stub headers in
# firmware/stubs/ so that syntax, type and overload mistakes are caught
# before the code ever reaches a device.
#
# It is a compile check, not a link check, and it does not exercise the
# hardware. A real build still has to run on a machine with PlatformIO.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
STUBS="$ROOT/firmware/stubs"

g++ -std=gnu++17 -fsyntax-only -Wall -Wextra \
    -I "$STUBS" \
    -I "$ROOT/include" \
    -I "$ROOT/core" \
    -I "$ROOT/firmware/src" \
    -I "$ROOT/firmware/stubs/template" \
    "$ROOT/firmware/src/app/nav_config.cpp" \
    "$ROOT/firmware/src/hw/device_ble.cpp" \
    "$ROOT/firmware/src/hw/device_jpeg.cpp" \
    "$ROOT/firmware/src/ui/nav_feedback.cpp" \
    "$ROOT/firmware/src/ui/nav_face.cpp" \
    "$ROOT/firmware/src/app/nav_app.cpp"

# ChaN's TJpgDec is C, not C++, and it is vendored verbatim, so it is
# compiled as C here — exactly as the ESP32 build compiles it.
gcc -std=gnu11 -fsyntax-only -Wall -Wextra \
    -I "$ROOT/firmware/src" \
    "$ROOT/firmware/src/hw/tjpgd.c"

echo "firmware sources: syntax OK"
