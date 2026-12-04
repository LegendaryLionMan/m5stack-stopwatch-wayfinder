#!/usr/bin/env bash
# sync_base_firmware.sh — install this project into a checkout of the base
# watch firmware.
#
#   ./firmware/sync_base_firmware.sh <path-to-m5stack-stopwatch-casio>
#
# It applies firmware/platformio.ini.patch and copies every file the
# navigation firmware needs:
#
#   core/                        -> <base>/core/
#   include/trip_path_protocol.h -> <base>/include/
#   firmware/src/app/nav_app.*   -> <base>/src/app/
#   firmware/src/hw/*            -> <base>/src/hw/
#   firmware/src/ui/nav_face.*   -> <base>/src/ui/
#
# It does not touch the base firmware's own sources; main_esp32.cpp is
# edited by hand, because the anchors matter. See firmware/README.md.
#
# SPDX-License-Identifier: MIT
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BASE="${1:-}"

if [ -z "$BASE" ] || [ ! -f "$BASE/platformio.ini" ]; then
    echo "usage: $0 <path-to-m5stack-stopwatch-casio>" >&2
    exit 2
fi
BASE="$(cd "$BASE" && pwd)"

# Git Bash on Windows understands POSIX paths best, so normalise when the
# helper is available.
if command -v cygpath >/dev/null 2>&1; then
    case "$BASE" in
        /[a-zA-Z]/*) ;;
        *) BASE="$(cygpath -u "$BASE")" ;;
    esac
fi

echo "base firmware: $BASE"

# The patch is applied to a clean platformio.ini so the script is idempotent.
if git -C "$BASE" rev-parse --git-dir >/dev/null 2>&1; then
    git -C "$BASE" checkout -- platformio.ini 2>/dev/null || true
    git -C "$BASE" apply "$ROOT/firmware/platformio.ini.patch"
    echo "applied firmware/platformio.ini.patch"
else
    echo "WARNING: $BASE is not a git checkout; apply firmware/platformio.ini.patch by hand" >&2
fi

mkdir -p "$BASE/core" "$BASE/src/app" "$BASE/src/hw" "$BASE/src/ui"

# The portable core, compiled by both the firmware and the desktop simulator.
cp "$ROOT"/core/*.h "$ROOT"/core/*.cpp "$BASE/core/"

# The normative wire format.
cp "$ROOT/include/trip_path_protocol.h" "$BASE/include/"

# The navigation sources. tjpgd.c/h/tjpgdcnf.h are ChaN's TJpgDec, vendored
# verbatim, so the build needs no JPEG library from the registry.
cp "$ROOT"/firmware/src/app/nav_app.* "$BASE/src/app/"
cp "$ROOT"/firmware/src/hw/device_ble.* "$BASE/src/hw/"
cp "$ROOT"/firmware/src/hw/device_jpeg.* "$BASE/src/hw/"
cp "$ROOT"/firmware/src/hw/tjpgd.* "$BASE/src/hw/"
cp "$ROOT"/firmware/src/ui/nav_face.* "$BASE/src/ui/"

echo "copied core/, include/trip_path_protocol.h and firmware/src/{app,hw,ui}"
echo "next: apply the main_esp32.cpp edits from firmware/README.md, then"
echo "      cd \"$BASE\" && pio run -e m5stack-stopwatch"
