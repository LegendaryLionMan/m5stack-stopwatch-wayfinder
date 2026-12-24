#!/usr/bin/env bash
# verify.sh — run every check in this repository.
#
#   ./verify.sh            everything that can run here
#   ./verify.sh --quick    skip the end-to-end session (it takes ~30 s)
#
# Exit code 0 means everything passed.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"

QUICK=0
[ "${1:-}" = "--quick" ] && QUICK=1

# The Android checks used to depend on kotlinc and java being on PATH. This
# machine carries its own copy under .toolchain/, so a plain ./verify.sh
# silently skipped both checks and still exited 0 — a green run that verified
# nothing about the phone. Prefer the vendored tools when they are there.
if [ -z "${KOTLINC:-}" ]; then
    if [ -x ".toolchain/kotlinc/bin/kotlinc" ]; then
        KOTLINC=".toolchain/kotlinc/bin/kotlinc"
    elif [ -x ".toolchain/kotlinc/bin/kotlinc.bat" ]; then
        KOTLINC=".toolchain/kotlinc/bin/kotlinc.bat"
    else
        KOTLINC="kotlinc"
    fi
fi
# The kotlinc launcher is a shell script that runs `java`, so the JDK has to be
# on PATH — setting a variable is not enough. Prefer the vendored one.
if ! command -v java >/dev/null 2>&1; then
    for candidate in .toolchain/jdk/*/bin/java .toolchain/jdk/*/bin/java.exe; do
        if [ -x "$candidate" ]; then
            JAVA_DIR="$(cd "$(dirname "$candidate")" && pwd)"
            PATH="$JAVA_DIR:$PATH"
            export PATH
            JAVA="$JAVA_DIR/$(basename "$candidate")"
            break
        fi
    done
fi
JAVA="${JAVA:-java}"

# Prepend MSYS2 UCRT64 bin when gcc/make are not already on PATH (Windows).
if (! command -v gcc >/dev/null 2>&1 || ! command -v make >/dev/null 2>&1) && [ -d "/c/msys64/ucrt64/bin" ]; then
    PATH="/c/msys64/ucrt64/bin:$PATH"
    export PATH
fi

PASS=0
FAIL=0
SKIP=0

step() {
    echo
    echo "=== $1 ==="
}

ok() {
    echo "  PASS  $1"
    PASS=$((PASS + 1))
}

bad() {
    echo "  FAIL  $1"
    FAIL=$((FAIL + 1))
}

skip() {
    echo "  SKIP  $1"
    SKIP=$((SKIP + 1))
}

run() {
    local label="$1"
    shift
    if "$@" > /tmp/verify_out.txt 2>&1; then
        ok "$label"
    else
        bad "$label"
        sed 's/^/        /' /tmp/verify_out.txt | tail -25
    fi
}

# ---------------------------------------------------------------------------
step "The normative header compiles as C11 and as C++17"

if command -v gcc >/dev/null && command -v g++ >/dev/null; then
    if gcc -std=c11 -Wall -Wextra -Iinclude tools/hdrtest.c -o /tmp/hdrtest_c \
        >/dev/null 2>&1 && /tmp/hdrtest_c | grep -q OK; then
        ok "the header compiles and validates as C11"
    else
        bad "the header does not validate as C11"
    fi
    if g++ -std=c++17 -Wall -Wextra -Iinclude -x c++ tools/hdrtest.c \
        -o /tmp/hdrtest_cpp >/dev/null 2>&1 && /tmp/hdrtest_cpp | grep -q OK; then
        ok "the header compiles and validates as C++17"
    else
        bad "the header does not validate as C++17"
    fi
else
    skip "no C compiler"
fi

# ---------------------------------------------------------------------------
step "The test vectors match the header"

if command -v python3 >/dev/null; then
    run "the test vectors are up to date" python3 tools/gen_test_vectors.py --check
else
    skip "no python3"
fi

# ---------------------------------------------------------------------------
step "The portable core unit tests"

if command -v make >/dev/null && command -v g++ >/dev/null; then
    run "the core unit tests pass" make -C tests
else
    skip "no make or g++"
fi

# ---------------------------------------------------------------------------
step "The desktop simulator builds"

if command -v make >/dev/null && command -v g++ >/dev/null; then
    run "the simulator builds" make -C native
    run "the simulator runs" ./native/watch_sim --help
else
    skip "no make or g++"
fi

# ---------------------------------------------------------------------------
step "The firmware sources type-check"

if command -v g++ >/dev/null; then
    run "the firmware type-checks against the stub headers" ./firmware/check_syntax.sh
else
    skip "no g++"
fi

# ---------------------------------------------------------------------------
step "The firmware's own JPEG decoder runs on the desktop"

# The simulator decodes the basemap with libjpeg, so the watch's decoder
# (TJpgDec) is never exercised offline. That gap hid a decoder bug that
# made the watch refuse every basemap, so the real decoder is compiled and
# compared against libjpeg here.
if command -v gcc >/dev/null && command -v g++ >/dev/null &&
   printf '#include <jpeglib.h>\nint main(void){return 0;}\n' | gcc -x c - -o /tmp/jpegcheck.exe -ljpeg 2>/dev/null; then
    if make -C firmware/tests run > /tmp/verify_out.txt 2>&1; then
        ok "the firmware decoder matches the reference ($(grep -m1 'jpeg_decode_test: OK' /tmp/verify_out.txt))"
    else
        bad "the firmware decoder does not match the reference"
        sed 's/^/        /' /tmp/verify_out.txt | tail -25
    fi
else
    skip "no libjpeg (install libjpeg-devel to run this)"
fi

# ---------------------------------------------------------------------------
step "The Kotlin codec matches the C wire format"

if command -v "$KOTLINC" >/dev/null 2>&1 || [ -x "$KOTLINC" ]; then
    # The sources are found by pattern, not by a fixed path, so moving the
    # Kotlin package does not break this check.
    KOTLIN_SOURCES=$(find android/app/src/main/java -path "*tpath/Tpath*.kt" | sort)
    # A path under the repository, not /tmp: the Kotlin compiler and the JVM
    # are native Windows programs here, and they do not understand the POSIX
    # path the shell would resolve.
    OUT_DIR="$ROOT/.verify-out"
    mkdir -p "$OUT_DIR"
    # A stale jar from an earlier run would otherwise be executed after a
    # failed compile and report a PASS for code that no longer builds.
    rm -f "$OUT_DIR/vectorcheck.jar"
    "$KOTLINC" -nowarn $KOTLIN_SOURCES \
        android/tools/VectorCheck.kt -include-runtime -d "$OUT_DIR/vectorcheck.jar" \
        >"$OUT_DIR/verify_kotlin.txt" 2>&1
    if [ $? -ne 0 ] || [ ! -f "$OUT_DIR/vectorcheck.jar" ]; then
        bad "the Kotlin codec does not compile"
        sed 's/^/        /' "$OUT_DIR/verify_kotlin.txt" | tail -15
        echo
    elif "$JAVA" -jar "$OUT_DIR/vectorcheck.jar" testvectors/vectors.json > /tmp/verify_out.txt 2>&1; then
        ok "the Kotlin codec produces byte-identical frames ($(cat /tmp/verify_out.txt))"
    else
        bad "the Kotlin codec disagrees with the header"
        sed 's/^/        /' /tmp/verify_out.txt | tail -20
    fi
else
    skip "no kotlinc (install the Kotlin compiler to run this)"
fi

# ---------------------------------------------------------------------------
step "The offline route's maths matches the reference"

# The phone can run a session without the Google APIs: it generates the route,
# the basemap and the position itself. The polyline encoder, the bounds and
# the distance maths are checked against an independent Python implementation
# of the same formulas.
if { command -v "$KOTLINC" >/dev/null 2>&1 || [ -x "$KOTLINC" ]; } &&
   command -v python3 >/dev/null; then
    KOTLIN_ROUTE_SOURCES=$(find android/app/src/main/java \
        \( -path "*companion/model/RouteModel.kt" \
        -o -path "*companion/data/OfflineRoute.kt" \
        -o -path "*tpath/TpathProtocol.kt" \) | sort)
    mkdir -p "$OUT_DIR"
    rm -f "$OUT_DIR/offlinecheck.jar"
    "$KOTLINC" -nowarn $KOTLIN_ROUTE_SOURCES \
        android/tools/OfflineCheck.kt -include-runtime -d "$OUT_DIR/offlinecheck.jar" \
        >"$OUT_DIR/verify_offline.txt" 2>&1
    if [ $? -ne 0 ] || [ ! -f "$OUT_DIR/offlinecheck.jar" ]; then
        bad "the offline route does not compile"
        sed 's/^/        /' "$OUT_DIR/verify_offline.txt" | tail -15
        echo
    elif JAVA="$JAVA" python3 tools/check_offline_route.py "$OUT_DIR/offlinecheck.jar" \
        > /tmp/verify_out.txt 2>&1; then
        ok "the offline route maths matches the reference ($(cat /tmp/verify_out.txt))"
    else
        bad "the offline route disagrees with the reference"
        sed 's/^/        /' /tmp/verify_out.txt | tail -20
    fi
else
    skip "no kotlinc / java / python3 (install them to run this)"
fi

# ---------------------------------------------------------------------------
step "The phone-side hazard policy behaves"

# The tracker, the country policy and the Overpass query box are pure Kotlin,
# so the whole decision — is there a camera ahead, and does this country alert
# at all — runs on a desktop JVM. Overpass, the geocoder and logcat arrive
# through interfaces and are faked in the check.
if command -v "$KOTLINC" >/dev/null 2>&1 || [ -x "$KOTLINC" ]; then
    KOTLIN_HAZARD_SOURCES=$(find android/app/src/main/java \
        \( -path "*companion/data/SpeedCamera.kt" \
        -o -path "*companion/data/HazardLog.kt" \
        -o -path "*companion/data/CountryPolicy.kt" \
        -o -path "*companion/data/CountryResolver.kt" \
        -o -path "*companion/data/HazardTracker.kt" \
        -o -path "*companion/data/RouteProjection.kt" \
        -o -path "*tpath/TpathProtocol.kt" \
        -o -path "*tpath/TpathCodec.kt" \) | sort)
    OUT_DIR="${OUT_DIR:-$ROOT/.verify-out}"
    mkdir -p "$OUT_DIR"
    rm -f "$OUT_DIR/hazardcheck.jar"
    # The seam is the point: if one of these files grows an Android import the
    # check can no longer compile on a plain JVM, and the policy quietly stops
    # being testable.
    if grep -l '^import android' $KOTLIN_HAZARD_SOURCES >/dev/null 2>&1; then
        bad "the hazard sources must stay free of Android imports"
        grep -l '^import android' $KOTLIN_HAZARD_SOURCES | sed 's/^/        /'
    else
        "$KOTLINC" -nowarn $KOTLIN_HAZARD_SOURCES \
            android/tools/HazardPolicyCheck.kt -include-runtime -d "$OUT_DIR/hazardcheck.jar" \
            >"$OUT_DIR/verify_hazard.txt" 2>&1
        if [ $? -ne 0 ] || [ ! -f "$OUT_DIR/hazardcheck.jar" ]; then
            bad "the hazard policy does not compile"
            sed 's/^/        /' "$OUT_DIR/verify_hazard.txt" | tail -15
            echo
        elif "$JAVA" -jar "$OUT_DIR/hazardcheck.jar" > /tmp/verify_out.txt 2>&1; then
            ok "the hazard policy behaves ($(cat /tmp/verify_out.txt))"
        else
            bad "the hazard policy misbehaves"
            sed 's/^/        /' /tmp/verify_out.txt | tail -20
        fi
    fi
else
    skip "no kotlinc (install the Kotlin compiler to run this)"
fi

# ---------------------------------------------------------------------------
step "The Android bridge modules behave"

if command -v "$KOTLINC" >/dev/null 2>&1 || [ -x "$KOTLINC" ]; then
    KOTLIN_BRIDGE_SOURCES=$(find android/app/src/main/java \
        \( -path "*companion/data/NavNotificationParser.kt" \
        -o -path "*companion/data/ManeuverIconClassifier.kt" \
        -o -path "*companion/data/MirrorRouteBuilder.kt" \
        -o -path "*companion/data/ShareDestinationParser.kt" \
        -o -path "*companion/data/OsrmManeuverMapper.kt" \
        -o -path "*companion/data/WebMercatorMath.kt" \
        -o -path "*companion/data/OfflineRoute.kt" \
        -o -path "*companion/model/RouteModel.kt" \
        -o -path "*tpath/TpathProtocol.kt" \
        -o -path "*tpath/TpathCodec.kt" \) | sort)
    OUT_DIR="${OUT_DIR:-$ROOT/.verify-out}"
    mkdir -p "$OUT_DIR"
    rm -f "$OUT_DIR/bridgecheck.jar"
    if grep -lE '^import (android|org\.json)' $KOTLIN_BRIDGE_SOURCES >/dev/null 2>&1; then
        bad "the bridge sources must stay free of Android and org.json imports"
        grep -lE '^import (android|org\.json)' $KOTLIN_BRIDGE_SOURCES | sed 's/^/        /'
    else
        "$KOTLINC" -nowarn $KOTLIN_BRIDGE_SOURCES \
            android/tools/BridgeCheck.kt -include-runtime -d "$OUT_DIR/bridgecheck.jar" \
            >"$OUT_DIR/verify_bridge.txt" 2>&1
        if [ $? -ne 0 ] || [ ! -f "$OUT_DIR/bridgecheck.jar" ]; then
            bad "the bridge modules do not compile"
            sed 's/^/        /' "$OUT_DIR/verify_bridge.txt" | tail -15
            echo
        elif "$JAVA" -jar "$OUT_DIR/bridgecheck.jar" > /tmp/verify_out.txt 2>&1; then
            ok "the Android bridge modules behave ($(cat /tmp/verify_out.txt))"
        else
            bad "the Android bridge modules misbehave"
            sed 's/^/        /' /tmp/verify_out.txt | tail -20
        fi
    fi
else
    skip "no kotlinc (install the Kotlin compiler to run this)"
fi

# ---------------------------------------------------------------------------
step "The end-to-end session"

if [ "$QUICK" = "1" ]; then
    skip "the end-to-end session (--quick)"
elif command -v python3 >/dev/null &&
     { [ -x native/watch_sim ] || [ -x native/watch_sim.exe ]; }; then
    run "the phone and the watch complete a session" \
        python3 tools/e2e_test.py --off-route
else
    skip "the end-to-end session (no python3, or the simulator was not built)"
fi

# ---------------------------------------------------------------------------
step "The diagrams"

if command -v python3 >/dev/null; then
    run "the diagrams regenerate" python3 tools/make_diagrams.py
    # The diagram skill ships the checker; look for it in the plugin cache
    # and in the usual skill locations, but never scan the whole filesystem.
    DIAGRAM_CHECK=$(find "${HOME:-/root}/.claude" "${HOME:-/root}/.mavis" \
        /run/csi/mount-root/nas -maxdepth 12 -path "*diagram-design/scripts/self_check.py" \
        2>/dev/null | head -1)
    if [ -n "$DIAGRAM_CHECK" ]; then
        run "the diagrams pass the layout check" python3 "$DIAGRAM_CHECK" diagrams/architecture.html diagrams/screen-layout.html diagrams/startup-sequence.html diagrams/watch-state-machine.html
    else
        skip "the diagram layout check (the skill's self_check.py is not installed here)"
    fi
else
    skip "no python3"
fi

# ---------------------------------------------------------------------------
echo
echo "==================================================="
echo "  $PASS passed, $FAIL failed, $SKIP skipped"
echo "==================================================="
[ "$FAIL" -eq 0 ]
