#!/usr/bin/env bash
# Sync tracked navigation firmware into a Casio base, or build a synced base.
# SPDX-License-Identifier: MIT
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mode=sync
if [[ "${1:-}" == "--build" ]]; then
    mode=build
    shift
fi
if [[ $# -ne 1 || ! -f "$1/platformio.ini" ]]; then
    echo "Usage: $0 [--build] <path-to-m5stack-stopwatch-casio>" >&2
    exit 2
fi
BASE="$(cd "$1" && pwd)"
echo "Base firmware: $BASE"

if [[ -e "$BASE/.git" ]]; then
    patch="$ROOT/firmware/platformio.ini.patch"
    if ! git -C "$BASE" apply --reverse --check "$patch" 2>/dev/null; then
        if [[ "$mode" == build ]]; then
            echo "The base PlatformIO integration patch is missing or has changed." >&2
            exit 1
        fi
        git -C "$BASE" apply "$patch"
        echo "Applied firmware/platformio.ini.patch."
    fi
elif [[ "$mode" == sync ]]; then
    echo "Apply firmware/platformio.ini.patch manually in this base." >&2
fi

stale=0
sync_file() {
    local source="$1" target="$2"
    if [[ "$mode" == sync ]]; then
        mkdir -p "$(dirname "$target")"
        cp "$source" "$target"
    elif ! cmp -s "$source" "$target"; then
        echo "Stale or missing navigation source: ${target#"$BASE"/}" >&2
        stale=1
    fi
}

for source in "$ROOT"/core/*.h "$ROOT"/core/*.cpp; do
    sync_file "$source" "$BASE/core/${source##*/}"
done
sync_file "$ROOT/include/trip_path_protocol.h" "$BASE/include/trip_path_protocol.h"
for source in "$ROOT"/firmware/src/app/nav_app.* "$ROOT"/firmware/src/app/nav_config.* \
    "$ROOT"/firmware/src/hw/device_ble.* "$ROOT"/firmware/src/hw/device_jpeg.* \
    "$ROOT"/firmware/src/hw/tjpgd.* "$ROOT"/firmware/src/hw/tjpgdcnf.h \
    "$ROOT"/firmware/src/ui/nav_face.* "$ROOT"/firmware/src/ui/nav_feedback.*; do
    sync_file "$source" "$BASE/${source#"$ROOT"/firmware/}"
done

if [[ "$mode" == sync ]]; then
    echo "Navigation sources synced. Keep the main_esp32.cpp integration from firmware/README.md."
    exit 0
fi
if [[ "$stale" == 1 ]]; then
    echo "Review the base source and run $0 without --build before compiling." >&2
    exit 1
fi
if ! grep -Fq 's_nav_app.on_start' "$BASE/src/main_esp32.cpp"; then
    echo "The base main_esp32.cpp needs the navigation integration from firmware/README.md." >&2
    exit 1
fi
pio=pio
if ! command -v "$pio" >/dev/null 2>&1; then
    pio=platformio
fi
exec "$pio" run -d "$BASE" -e m5stack-stopwatch
