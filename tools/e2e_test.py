#!/usr/bin/env python3
"""e2e_test.py — prove the phone -> watch loop works, with no hardware.

Starts the host-side fake phone (tools/fake_phone.py) as a TCP server, runs the
desktop watch simulator (native/watch_sim) as the client, and asserts that the
whole TPATH/1 session behaves:

  * the watch answers HELLO with HELLO_ACK
  * the route geometry is decoded (ROUTE_READY)
  * the basemap arrives, passes its CRC and is decoded (BASEMAP_READY)
  * the watch reaches NAVIGATING
  * progress advances and the remaining distance shrinks
  * real 468x468 PNG frames are written

With --off-route the phone also steers the fix off the route, and the test
additionally asserts that the watch notices and reports the deviation.

Usage:
    python3 tools/e2e_test.py [--keep] [--off-route]
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# On Windows the compiler adds the .exe suffix; a POSIX build does not.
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


class Failure(Exception):
    pass


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_for_port(port: int, log_path: Path, timeout: float = 20.0) -> None:
    """Wait for the phone to announce its port.

    The phone prints "PORT <n>" once it is listening. We watch the log rather
    than connecting, because a probe connection would be accepted as the
    watch and the session would die.
    """
    deadline = time.time() + timeout
    while time.time() < deadline:
        if log_path.exists():
            text = log_path.read_text()
            if f"PORT {port}" in text:
                return
        time.sleep(0.05)
    raise Failure(f"the fake phone never announced port {port}")


def png_size(path: Path) -> tuple[int, int]:
    """Read the PNG header without needing Pillow."""
    with path.open("rb") as fh:
        head = fh.read(24)
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        raise Failure(f"{path.name} is not a PNG")
    w = int.from_bytes(head[16:20], "big")
    h = int.from_bytes(head[20:24], "big")
    return w, h


def run_scenario(duration_ms: int, off_route: bool) -> list[str]:
    """Run one phone+watch session and return the list of failures."""
    failures: list[str] = []
    port = free_port()
    out_dir = Path(tempfile.mkdtemp(prefix="tpath-e2e-"))

    phone_cmd = [sys.executable, str(PHONE), "--port", str(port),
                 "--provider", "synthetic"]
    if off_route:
        phone_cmd += ["--off-route-after-ms", "3000",
                      "--off-route-offset-m", "150"]

    phone_log = out_dir / "phone.log"
    with phone_log.open("w") as ph:
        phone = subprocess.Popen(phone_cmd, stdout=ph,
                                 stderr=subprocess.STDOUT, cwd=str(ROOT))
        try:
            wait_for_port(port, phone_log)
            sim = subprocess.run(
                [str(SIM), "--host", "127.0.0.1", "--port", str(port),
                 "--out-dir", str(out_dir), "--duration-ms", str(duration_ms),
                 "--png-interval-ms", "500", "--quiet"],
                capture_output=True, text=True, cwd=str(ROOT), timeout=duration_ms / 1000 + 60)
        finally:
            phone.terminate()
            try:
                phone.wait(timeout=10)
            except subprocess.TimeoutExpired:
                phone.kill()

    sim_out = sim.stdout or ""
    phone_out = phone_log.read_text()

    # --- the phone's view -------------------------------------------------
    if "HELLO_ACK accepted=1" not in phone_out:
        failures.append("the watch never sent an accepted HELLO_ACK")
    if "watch decoded the route" not in phone_out:
        failures.append("the watch never reported ROUTE_READY")
    if "crc_ok=1" not in phone_out:
        failures.append("the watch never reported a CRC-clean BASEMAP_READY")
    if "watch state = NAVIGATING" not in phone_out:
        failures.append("the phone never saw the watch reach NAVIGATING")

    # --- the watch's view ------------------------------------------------
    states = []
    for line in sim_out.splitlines():
        m = STATE_RE.match(line.strip())
        if m:
            states.append(m.groupdict())
    if not states:
        failures.append("the simulator printed no STATE lines")
        return failures

    names = [s["state"] for s in states]
    if "NAVIGATING" not in names:
        failures.append(f"the watch never reached NAVIGATING (saw {sorted(set(names))})")
    if "BASEMAP_LOADING" not in names:
        failures.append("the watch never reported BASEMAP_LOADING")
    if "DEGRADED" not in names and off_route:
        failures.append("the watch never reported DEGRADED while off route")

    nav = [s for s in states if s["state"] == "NAVIGATING"]
    if nav:
        if nav[-1]["basemap"] != "1":
            failures.append("the watch was navigating without a basemap")
        if int(nav[0]["remaining"]) <= 0:
            failures.append("the remaining distance was already zero")
        if int(nav[-1]["progress"]) <= int(nav[0]["progress"]):
            failures.append("progress did not advance while navigating")
        if int(nav[-1]["remaining"]) >= int(nav[0]["remaining"]):
            failures.append("the remaining distance did not shrink")
        if int(nav[-1]["next"]) < 0:
            failures.append("the watch never selected a next manoeuvre")
    if off_route:
        worst = max(int(s["offroute"]) for s in states)
        if worst < 100:
            failures.append(f"the off-route injection was not detected (worst={worst} m)")

    # --- the rendered frames ---------------------------------------------
    frames = sorted(out_dir.glob("frame_*.png"))
    if len(frames) < 3:
        failures.append(f"only {len(frames)} frames were written")
    for frame in frames[:5] + frames[-2:]:
        w, h = png_size(frame)
        if (w, h) != (468, 468):
            failures.append(f"{frame.name} is {w}x{h}, expected 468x468")

    if failures:
        print("--- phone log ---")
        print(phone_out)
        print("--- simulator log (tail) ---")
        print("\n".join(sim_out.splitlines()[-20:]))

    print(f"frames written: {len(frames)}  states seen: {sorted(set(names))}")
    return failures


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--keep", action="store_true",
                    help="keep the temporary output directory")
    ap.add_argument("--off-route", action="store_true",
                    help="also run the off-route scenario")
    args = ap.parse_args()

    if not SIM.exists():
        print(f"e2e_test: {SIM} is missing; run `make -C native` first",
              file=sys.stderr)
        return 2

    scenarios = [("nominal", False)]
    if args.off_route:
        scenarios.append(("off-route", True))

    failed = False
    for name, off_route in scenarios:
        print(f"=== scenario: {name} ===", flush=True)
        t0 = time.time()
        failures = run_scenario(14000, off_route)
        dt = time.time() - t0
        if failures:
            failed = True
            print(f"FAIL ({dt:.1f}s):")
            for f in failures:
                print(f"  - {f}")
        else:
            print(f"PASS ({dt:.1f}s)")

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
