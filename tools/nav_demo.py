#!/usr/bin/env python3
"""nav_demo.py — show what the watch actually displays while navigating.

The watch is a round 468x468 AMOLED, and the navigation face is a different
thing entirely from the CASIO dial: a map layer with the route drawn on it, a
position marker, a top HUD with the next manoeuvre and a bottom HUD with the
remaining distance, the ETA and the state.

This runs the whole phone -> watch loop on the desktop — the host-side phone
(`tools/fake_phone.py`) against the watch simulator (`native/watch_sim`, which
compiles the same `core/` sources the firmware does and renders the same
pixels) — and writes the real 468x468 frames to disk, so the navigation UI
can be looked at rather than described.

It is also a test: the states, the progress and the off-route alert are all
asserted, and the run fails if any of them is missing.

    python tools/nav_demo.py                    # the nominal session
    python tools/nav_demo.py --off-route        # and the off-route session
    python tools/nav_demo.py --out-dir out/demo

Frames land in <out-dir>/nominal/frame_0000.png ... and, with --off-route,
<out-dir>/offroute/frame_0000.png ...
"""

from __future__ import annotations

import argparse
import re
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SIM = ROOT / "native" / "watch_sim"
if not SIM.exists() and SIM.with_suffix(".exe").exists():
    SIM = SIM.with_suffix(".exe")
PHONE = ROOT / "tools" / "fake_phone.py"

STATE_RE = re.compile(
    r"^STATE (?P<state>\w+) route=(?P<route>\d+) fix=(?P<fix>\d+) "
    r"progress=(?P<progress>-?\d+) remaining=(?P<remaining>-?\d+) "
    r"offroute=(?P<offroute>-?\d+) next=(?P<next>-?\d+) "
    r"nextdist=(?P<nextdist>-?\d+) eta=(?P<eta>-?\d+) basemap=(?P<basemap>\d+)$"
)


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def wait_for_port(port: int, log_path: Path, timeout: float = 20.0) -> None:
    """The phone announces its port once it is listening."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if log_path.exists():
            if f"PORT {port}" in log_path.read_text():
                return
        time.sleep(0.05)
    raise RuntimeError("the fake phone never announced its port")


def run_scenario(name: str, out_dir: Path, duration_ms: int,
                 off_route: bool, hazard: bool = False) -> tuple[list[dict], list[str]]:
    """Run one session and return its states and any failures."""
    out_dir.mkdir(parents=True, exist_ok=True)
    port = free_port()
    failures: list[str] = []

    phone_cmd = [sys.executable, str(PHONE), "--port", str(port),
                 "--provider", "synthetic"]
    if off_route:
        phone_cmd += ["--off-route-after-ms", "3000",
                      "--off-route-offset-m", "150"]

    sim_cmd = [str(SIM), "--host", "127.0.0.1", "--port", str(port),
               "--out-dir", str(out_dir), "--duration-ms", str(duration_ms),
               "--png-interval-ms", "500"]
    if hazard:
        sim_cmd += ["--hazard-after-ms", "6000"]

    phone_log = out_dir / "phone.log"
    with phone_log.open("w") as log:
        phone = subprocess.Popen(phone_cmd, stdout=log,
                                 stderr=subprocess.STDOUT, cwd=str(ROOT))
        try:
            wait_for_port(port, phone_log)
            sim = subprocess.run(
                sim_cmd,
                capture_output=True, text=True, cwd=str(ROOT),
                timeout=duration_ms / 1000 + 60,
            )
        finally:
            phone.terminate()
            try:
                phone.wait(timeout=10)
            except subprocess.TimeoutExpired:
                phone.kill()

    states = []
    for line in (sim.stdout or "").splitlines():
        match = STATE_RE.match(line.strip())
        if match:
            states.append(match.groupdict())

    names = [s["state"] for s in states]
    if not states:
        failures.append("the simulator printed no STATE lines")
    if "NAVIGATING" not in names:
        failures.append(f"the watch never reached NAVIGATING (saw {sorted(set(names))})")
    if "BASEMAP_LOADING" not in names:
        failures.append("the watch never reported BASEMAP_LOADING")
    if off_route and "DEGRADED" not in names:
        failures.append("the watch never reported DEGRADED while off route")
    if hazard and "HAZARD injected" not in (sim.stdout or ""):
        failures.append("the hazard frame was never injected")

    nav = [s for s in states if s["state"] == "NAVIGATING"]
    if nav:
        if nav[0]["basemap"] != "1":
            failures.append("the watch navigated without a basemap")
        if int(nav[-1]["remaining"]) >= int(nav[0]["remaining"]):
            failures.append("the remaining distance did not shrink")
        if int(nav[-1]["progress"]) <= int(nav[0]["progress"]):
            failures.append("the progress did not advance")
        if int(nav[-1]["next"]) < 0:
            failures.append("the watch never selected a next manoeuvre")
    if off_route and states:
        worst = max(int(s["offroute"]) for s in states)
        if worst < 100:
            failures.append(f"the off-route injection was not detected (worst={worst} m)")

    frames = sorted(out_dir.glob("frame_*.png"))
    if len(frames) < 3:
        failures.append(f"only {len(frames)} frames were written")

    print(f"--- {name} ---")
    print(f"  states: {' -> '.join(dict.fromkeys(names))}")
    if hazard:
        print("  hazard: one speed-camera frame injected 6 s into the run")
    if nav:
        print(f"  navigating: {len(nav)} ticks, "
              f"remaining {nav[0]['remaining']} m -> {nav[-1]['remaining']} m, "
              f"progress {nav[0]['progress']} -> {nav[-1]['progress']}, "
              f"next manoeuvre {nav[-1]['next']} in {nav[-1]['nextdist']} m")
    if off_route and states:
        worst = max(int(s["offroute"]) for s in states)
        print(f"  worst off-route deviation: {worst} m")
    print(f"  frames: {len(frames)} in {out_dir}")

    return states, failures


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out-dir", type=Path, default=ROOT / "out" / "demo")
    parser.add_argument("--duration-ms", type=int, default=20000)
    parser.add_argument("--off-route", action="store_true")
    parser.add_argument("--hazard", action="store_true",
                        help="inject one speed-camera HAZARD frame 6 s into the run")
    args = parser.parse_args()

    if not SIM.exists():
        print(f"nav_demo: {SIM} is missing; run `make -C native` first",
              file=sys.stderr)
        return 2

    all_failures: list[str] = []
    for name, off_route in (("nominal", False), ("off-route", True)):
        if off_route and not args.off_route:
            continue
        states, failures = run_scenario(name, args.out_dir / name,
                                        args.duration_ms, off_route,
                                        args.hazard)
        all_failures.extend(failures)
        for failure in failures:
            print(f"  FAIL {failure}")

    if all_failures:
        print()
        print(f"nav_demo: {len(all_failures)} failures")
        return 1
    print()
    print("nav_demo: the navigation face renders and behaves")
    return 0


if __name__ == "__main__":
    sys.exit(main())
