#!/usr/bin/env python3
"""serial_log.py — read the watch's USB serial log without an interactive TTY.

`pio device monitor` refuses to run when stdin is piped, so a background
capture has to talk to the port directly. Every line is printed with the
seconds since the capture started, so a log can be lined up with a BLE run.

    python tools/serial_log.py --port COM3 --duration 60

Needs pyserial (the PlatformIO interpreter already has it).
"""

from __future__ import annotations

import argparse
import sys
import time

import serial


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="for example COM3")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--duration", type=float, default=30.0,
                    help="how long to listen, in seconds")
    ap.add_argument("--quiet", action="store_true",
                    help="do not print the banner line")
    args = ap.parse_args()

    try:
        # Open with DTR and RTS already deasserted. pyserial asserts both by
        # default, and on the watch's USB-Serial-JTAG port those two lines are
        # the reset and boot signals: opening the port the usual way can hold
        # the running firmware in reset.
        link = serial.Serial()
        link.port = args.port
        link.baudrate = args.baud
        link.timeout = 0.2
        link.dtr = False
        link.rts = False
        link.open()
    except serial.SerialException as exc:
        print(f"serial_log: cannot open {args.port}: {exc}", file=sys.stderr)
        return 2

    if not args.quiet:
        print(f"[serial] listening on {args.port} at {args.baud} baud for "
              f"{args.duration:.0f} s", flush=True)

    started = time.monotonic()
    try:
        with link:
            while time.monotonic() - started < args.duration:
                raw = link.readline()
                if not raw:
                    continue
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                print(f"{time.monotonic() - started:7.2f}  {line}", flush=True)
    except KeyboardInterrupt:
        return 130
    except serial.SerialException as exc:
        print(f"serial_log: the port failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
