#!/usr/bin/env python3
"""phone_session.py — run the Android companion app against a real watch.

This drives the *phone* half over real Bluetooth: the Kotlin app on the
attached phone becomes the GATT central, the M5Stack StopWatch is the
peripheral. Everything the watch says is captured from its USB serial port
(COM3, 115200, unfiltered) at the same time as the phone's logcat, because the
watch's log is the ground truth — the phone's UI can hide a failure.

    python tools/phone_session.py --duration 30

Steps, in order:

    1. grant the app the BLE and location permissions
    2. start the app and fill its form (the fields are found by their view
       class and order, so no app change is needed to drive it)
    3. tap "Start navigation"
    4. capture the watch's serial log and the phone's logcat for --duration
    5. print both, and a verdict

The watch resets when the serial port is opened (USB_UART_CHIP_RESET), so it
comes back up and starts advertising on its own; that is expected and it is
why the log always opens with the boot banner.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
DEFAULT_ADB = PROJECT / ".toolchain" / "android-sdk" / "platform-tools" / "adb.exe"
DEFAULT_APK = PROJECT / "android" / "app" / "build" / "outputs" / "apk" / "debug" / "app-debug.apk"

PACKAGE = "com.wayfinder.companion"
ACTIVITY = f"{PACKAGE}/.MainActivity"

PERMISSIONS = (
    "android.permission.ACCESS_FINE_LOCATION",
    "android.permission.ACCESS_COARSE_LOCATION",
    "android.permission.BLUETOOTH_SCAN",
    "android.permission.BLUETOOTH_CONNECT",
    "android.permission.POST_NOTIFICATIONS",
)


# --------------------------------------------------------------------- adb


class Adb:
    def __init__(self, path: Path) -> None:
        self.path = str(path)

    def run(self, *args: str, timeout: int = 60) -> subprocess.CompletedProcess:
        return subprocess.run(
            [self.path, *args],
            capture_output=True,
            text=True,
            timeout=timeout,
        )

    def shell(self, command: str, timeout: int = 60) -> str:
        result = self.run("shell", command, timeout=timeout)
        return result.stdout

    def devices(self) -> list[str]:
        out = self.run("devices").stdout
        found = []
        for line in out.splitlines()[1:]:
            line = line.strip()
            if not line:
                continue
            parts = line.split()
            if len(parts) >= 2 and parts[1] == "device":
                found.append(parts[0])
        return found


# ----------------------------------------------------------------- serial


class SerialReader(threading.Thread):
    """Reads the watch's serial log on a background thread.

    pyserial is used when it is installed; otherwise the port is read by a
    small PowerShell child process, which is what the Windows host has.
    """

    daemon = True

    def __init__(self, port: str, baud: int = 115200) -> None:
        super().__init__()
        self.port = port
        self.baud = baud
        self.chunks: list[str] = []
        self._lock = threading.Lock()
        self._proc: subprocess.Popen | None = None
        self._stop = threading.Event()

    def run(self) -> None:  # noqa: D102
        try:
            import serial  # type: ignore

            self._run_pyserial(serial)
            return
        except Exception:
            pass
        self._run_powershell()

    def _run_pyserial(self, serial) -> None:
        handle = serial.Serial(self.port, self.baud, timeout=0.5)
        while not self._stop.is_set():
            try:
                data = handle.read(4096)
            except Exception:
                break
            if data:
                with self._lock:
                    self.chunks.append(data.decode("utf-8", errors="replace"))
        try:
            handle.close()
        except Exception:
            pass

    def _run_powershell(self) -> None:
        script = (
            "$p = New-Object System.IO.Ports.SerialPort '%s',%d,'None',8,'One'; "
            "$p.ReadTimeout = 500; $p.Open(); "
            "try { while ($true) { $s = $p.ReadExisting(); "
            "if ($s) { [Console]::Out.Write($s) }; Start-Sleep -Milliseconds 150 } } "
            "finally { $p.Close() }" % (self.port, self.baud)
        )
        self._proc = subprocess.Popen(
            ["powershell", "-NoProfile", "-Command", script],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )
        for line in self._proc.stdout:
            if self._stop.is_set():
                break
            with self._lock:
                self.chunks.append(line)
            sys.stdout.write(line)
            sys.stdout.flush()

    def text(self) -> str:
        with self._lock:
            return "".join(self.chunks)

    def stop(self) -> None:
        self._stop.set()
        if self._proc is not None:
            try:
                self._proc.terminate()
            except Exception:
                pass


# --------------------------------------------------------------------- ui


BOUNDS_RE = re.compile(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]")


def _center(bounds: str) -> tuple[int, int]:
    match = BOUNDS_RE.search(bounds)
    if not match:
        return (0, 0)
    left, top, right, bottom = (int(value) for value in match.groups())
    return ((left + right) // 2, (top + bottom) // 2)


def dump_ui(adb: Adb) -> ET.Element:
    """Read the current view hierarchy off the phone."""
    adb.shell("uiautomator dump /sdcard/tpath_ui.xml")
    raw = adb.shell("cat /sdcard/tpath_ui.xml")
    start = raw.find("<?xml")
    if start < 0:
        start = raw.find("<hierarchy")
    if start < 0:
        raise RuntimeError("the UI dump did not contain any XML")
    return ET.fromstring(raw[start:])


def find_fields(root: ET.Element) -> list[tuple[int, int]]:
    """The app's three text fields, top to bottom."""
    fields: list[tuple[int, int, int, int]] = []
    for node in root.iter("node"):
        if node.get("class") != "android.widget.EditText":
            continue
        match = BOUNDS_RE.search(node.get("bounds", ""))
        if not match:
            continue
        left, top, right, bottom = (int(value) for value in match.groups())
        fields.append((top, left, right, bottom))
    fields.sort()
    return [((left + right) // 2, (top + bottom) // 2) for top, left, right, bottom in fields]


def find_button(root: ET.Element, label: str) -> tuple[int, int] | None:
    for node in root.iter("node"):
        if node.get("text", "").strip().lower() == label.lower():
            return _center(node.get("bounds", ""))
    return None


# ------------------------------------------------------------------- main


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", type=Path, default=DEFAULT_ADB)
    parser.add_argument("--serial", default="COM3")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--duration", type=float, default=30.0)
    parser.add_argument("--origin", default="47.3769,8.5417")
    parser.add_argument("--destination", default="47.3800,8.5400")
    parser.add_argument("--install", action="store_true", help="install the debug APK first")
    parser.add_argument("--apk", type=Path, default=DEFAULT_APK)
    parser.add_argument("--no-serial", action="store_true")
    args = parser.parse_args()

    adb = Adb(args.adb)
    devices = adb.devices()
    if not devices:
        print("FAIL  no phone is attached (adb devices is empty)")
        return 2
    print(f"[phone] {devices[0]}")

    if args.install:
        result = adb.run("install", "-r", str(args.apk), timeout=300)
        print(f"[phone] install: {result.stdout.strip() or result.stderr.strip()}")
        if "Success" not in result.stdout:
            return 2

    for permission in PERMISSIONS:
        adb.run("shell", "pm", "grant", PACKAGE, permission)

    reader = None
    if not args.no_serial:
        reader = SerialReader(args.serial, args.baud)
        reader.start()
        # The watch resets when the port is opened. Wait until it is back up
        # and advertising, so the phone does not start looking for a watch
        # that is still booting.
        deadline = time.monotonic() + 40.0
        while time.monotonic() < deadline:
            if "[ble] advertising" in reader.text():
                print("[watch] the watch is advertising")
                break
            time.sleep(1.0)
        else:
            print("WARN  the watch has not said that it is advertising yet")

    adb.run("shell", "am", "force-stop", PACKAGE)
    adb.run("logcat", "-c")
    logcat = subprocess.Popen(
        [adb.path, "logcat", "-v", "time"],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
        encoding="utf-8",
        errors="replace",
        bufsize=1,
    )
    phone_lines: list[str] = []
    stop_logcat = threading.Event()

    def collect() -> None:
        assert logcat.stdout is not None
        for line in logcat.stdout:
            phone_lines.append(line)
            if stop_logcat.is_set():
                break

    collector = threading.Thread(target=collect, daemon=True)
    collector.start()

    print("[phone] starting the app")
    adb.shell(f"am start -n {ACTIVITY}")
    time.sleep(3.0)

    root = dump_ui(adb)
    fields = find_fields(root)
    print(f"[phone] found {len(fields)} text fields")
    if len(fields) < 3:
        print("FAIL  the app's form did not show up in the UI dump")
        return 2

    for index, value in ((1, args.origin), (2, args.destination)):
        # The keyboard shifts the layout, so the fields are found again
        # before every tap: the coordinates from the first dump are stale by
        # the time the keyboard is up.
        root = dump_ui(adb)
        fields = find_fields(root)
        if len(fields) < 3:
            print(f"FAIL  the app's form is not on screen (found {len(fields)} fields)")
            return 2
        x, y = fields[index]
        adb.shell(f"input tap {x} {y}")
        time.sleep(0.8)
        adb.shell(f"input text {value}")
        time.sleep(0.8)
        # Put the keyboard away again, so it cannot swallow the next tap.
        adb.shell("input keyevent 4")
        time.sleep(0.8)

    root = dump_ui(adb)
    start_button = find_button(root, "Start navigation")
    if start_button is None:
        print("FAIL  the 'Start navigation' button was not found")
        return 2
    print(f"[phone] pressing Start navigation at {start_button}")
    adb.shell(f"input tap {start_button[0]} {start_button[1]}")

    deadline = time.monotonic() + args.duration
    while time.monotonic() < deadline:
        time.sleep(0.5)

    stop_logcat.set()
    try:
        logcat.terminate()
    except Exception:
        pass
    if reader is not None:
        reader.stop()
        time.sleep(0.5)

    watch_log = reader.text() if reader is not None else ""
    phone_log = "".join(phone_lines)

    print()
    print("=" * 72)
    print("the watch's serial log (unfiltered)")
    print("=" * 72)
    print(watch_log)
    print()
    print("=" * 72)
    print("the phone's log (app tags)")
    print("=" * 72)
    interesting = [
        line
        for line in phone_log.splitlines()
        if re.search(r"TpathBleClient|NavService|LocationProvider|RoutesClient|StaticMaps", line)
    ]
    print("\n".join(interesting) if interesting else "(nothing)")
    print()
    print("=" * 72)
    print("verdict")
    print("=" * 72)

    checks = [
        ("handshake accepted", "The watch accepted the handshake", phone_log),
        ("route decoded", "The watch decoded the route", phone_log),
        ("basemap decoded", "The watch decoded the basemap", phone_log),
        ("watch navigating", "The watch is navigating", phone_log),
    ]
    ok = True
    for name, needle, haystack in checks:
        found = needle in haystack
        print(f"  {'PASS' if found else 'FAIL'}  {name}")
        if not found:
            ok = False
    for line in phone_log.splitlines():
        if "reported error" in line or "route request failed" in line:
            print(f"  INFO  {line.strip()}")
    for line in watch_log.splitlines():
        if "[nav]" in line or "[ble]" in line:
            print(f"  INFO  {line.strip()}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
