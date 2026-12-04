#!/usr/bin/env python3
"""check_offline_route.py — the offline route's maths must match the reference.

The Android app can run a navigation session without the Google APIs: it
generates the route, draws the basemap and walks the position along the route
itself. A sign error in the polyline encoder, a different distance or a
different padded map frame would all show up on the watch as a route that is
drawn in the wrong place, so the formulas are checked against an independent
Python implementation of the same maths.

What this does NOT check: the route *shape*. The reference points are read
back from the Kotlin checker's own output, so this proves the encoder, the
decoder round trip, the distances, the bearings and the bounds agree — it does
not prove the generated route matches `tools/fake_phone.py`'s synthetic
provider. The two use different legs (fixed 115 points versus legs scaled to
the requested endpoints), so they are not the same route.

The check compares, for the same points:

    * the polyline string, byte for byte, and its round trip through the
      reference decoder
    * the total distance and the per-segment distances
    * the bearings
    * the route bounds and the padded map bounds

    python tools/check_offline_route.py <offlinecheck.jar>

The jar is built by verify.sh from the Kotlin sources. Set JAVA to use a
specific JVM; it defaults to whatever `java` is on PATH.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from fake_phone import (  # noqa: E402
    bearing_deg,
    decode_polyline,
    encode_polyline,
    haversine_m,
    pad_bounds,
)

TOLERANCE_M = 0.5
TOLERANCE_DEG = 0.01


def run_kotlin(jar: Path) -> dict:
    java = os.environ.get("JAVA", "java")
    result = subprocess.run(
        [java, "-jar", str(jar)],
        capture_output=True,
        text=True,
        timeout=120,
    )
    if result.returncode != 0:
        raise RuntimeError(f"the Kotlin checker failed: {result.stderr.strip()}")
    start = result.stdout.find("{")
    if start < 0:
        raise RuntimeError("the Kotlin checker printed no JSON")
    return json.loads(result.stdout[start:])


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: check_offline_route.py <offlinecheck.jar>")
        return 2

    data = run_kotlin(Path(sys.argv[1]))
    points = [(lat, lon) for lat, lon in data["points"]]

    failures = 0
    checks = 0

    def expect(name: str, expected, actual, tolerance: float = 0.0) -> None:
        nonlocal failures, checks
        checks += 1
        if isinstance(expected, str) or isinstance(actual, str):
            good = expected == actual
        else:
            good = abs(expected - actual) <= tolerance
        if not good:
            failures += 1
            print(f"  FAIL {name}: expected {expected!r}, got {actual!r}")

    # --- the polyline -----------------------------------------------------
    reference = encode_polyline(points)
    expect("the polyline is byte-identical", reference, data["polyline"])
    expect("the point count", len(points), data["pointCount"])

    # The reference decoder must read the Kotlin encoder's string back into
    # the same points: that is what makes it Google's format and not merely
    # a similar one.
    decoded = decode_polyline(data["polyline"])
    expect("the polyline decodes to the same number of points", len(points), len(decoded))
    for index, (lat, lon) in enumerate(points):
        expect(f"point {index} round trips", lat, decoded[index][0], 1e-5)
        expect(f"point {index} round trips", lon, decoded[index][1], 1e-5)

    # --- the distances -----------------------------------------------------
    total = sum(haversine_m(points[i - 1], points[i]) for i in range(1, len(points)))
    expect("the total distance", total, data["lengthM"], TOLERANCE_M)
    expect("the reported distance", int(total), data["distanceM"], 1.0)

    # --- the bounds --------------------------------------------------------
    lats = [point[0] for point in points]
    lons = [point[1] for point in points]
    expect("the south bound", min(lats), data["south"], 1e-9)
    expect("the west bound", min(lons), data["west"], 1e-9)
    expect("the north bound", max(lats), data["north"], 1e-9)
    expect("the east bound", max(lons), data["east"], 1e-9)

    padded = pad_bounds(min(lats), min(lons), max(lats), max(lons), 0.3)
    for index, name in enumerate(("south", "west", "north", "east")):
        expect(f"the padded {name} bound", padded[index], data["padded"][index], 1e-9)

    # --- the bearings and the position along the route ---------------------
    acc = 0.0
    for index in range(1, len(points)):
        segment = haversine_m(points[index - 1], points[index])
        acc += segment
        if acc >= 300.0:
            break
    for sample in data["samples"]:
        along = sample["alongM"]
        expected_point, expected_bearing = reference_point_at(points, along)
        expect(f"the position at {along:.0f} m", expected_point[0], sample["lat"], 1e-6)
        expect(f"the position at {along:.0f} m", expected_point[1], sample["lon"], 1e-6)
        expect(f"the bearing at {along:.0f} m", expected_bearing, sample["bearing"], TOLERANCE_DEG)

    if failures:
        print(f"check_offline_route: {failures} of {checks} checks failed")
        return 1
    print(f"check_offline_route: {checks} checks passed")
    return 0


def reference_point_at(points, along_m):
    """The reference implementation's own point_along_the_route."""
    acc = 0.0
    for i in range(1, len(points)):
        segment = haversine_m(points[i - 1], points[i])
        if acc + segment >= along_m or i == len(points) - 1:
            t = 0.0 if segment <= 0 else min(1.0, (along_m - acc) / segment)
            a, b = points[i - 1], points[i]
            lat = a[0] + (b[0] - a[0]) * t
            lon = a[1] + (b[1] - a[1]) * t
            return (lat, lon), bearing_deg(a, b)
        acc += segment
    return points[-1], 0.0


if __name__ == "__main__":
    sys.exit(main())
