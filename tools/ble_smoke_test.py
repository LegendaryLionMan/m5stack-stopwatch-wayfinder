#!/usr/bin/env python3
"""ble_smoke_test.py — drive the real watch over a real Bluetooth link.

This is the phone half of TPATH/1, spoken over BLE to a real M5Stack
StopWatch instead of over TCP to the desktop simulator. The byte layout is
taken from tools/fake_phone.py, so the frames it sends are exactly the ones
the desktop harness already proves, and the frames it parses are exactly
the ones include/trip_path_protocol.h describes.

It runs the whole session:

    HELLO -> HELLO_ACK -> SET_OPTIONS/SET_VIEW -> ROUTE_META -> POLYLINE_CHUNK
    -> STEP -> BASEMAP_BEGIN -> BASEMAP_CHUNK -> BASEMAP_END -> FIX at 1 Hz

and reports every frame the watch sends back.

    python tools/ble_smoke_test.py --duration 30

Needs bleak (pip install bleak) and, for the basemap, Pillow.
"""

from __future__ import annotations

import argparse
import asyncio
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from fake_phone import (  # noqa: E402
    FLAG_ACK_REQUIRED,
    FLAG_FRAGMENT,
    FIX_HAS_BEARING,
    FIX_IS_MOVING,
    FIX_VALID,
    HEADER,
    MAGIC,
    MAX_CHUNK,
    MAX_FRAME,
    MSG_ACK,
    MSG_BASEMAP_BEGIN,
    MSG_BASEMAP_CHUNK,
    MSG_BASEMAP_END,
    MSG_BASEMAP_READY,
    MSG_CREDIT,
    MSG_ERROR,
    MSG_FIX,
    MSG_HELLO,
    MSG_HELLO_ACK,
    MSG_PING,
    MSG_PONG,
    MSG_POLYLINE_CHUNK,
    MSG_REQUEST,
    MSG_ROUTE_CLEAR,
    MSG_ROUTE_META,
    MSG_ROUTE_READY,
    MSG_SET_OPTIONS,
    MSG_SET_VIEW,
    MSG_STATE,
    MSG_STEP,
    MSG_UI_EVENT,
    ROUTE_HAS_STEPS,
    ROUTE_NO_BASEMAP,
    STEP_HAS_TEXT,
    VERSION,
    Phone,
    SyntheticProvider,
    crc16_ccitt_false,
)

SERVICE_UUID = "9C7A0001-1E4D-4B8A-9F35-6C0E2A8D5B71"
CTRL_UUID = "9C7A0002-1E4D-4B8A-9F35-6C0E2A8D5B71"
DATA_UUID = "9C7A0003-1E4D-4B8A-9F35-6C0E2A8D5B71"
EVENT_UUID = "9C7A0004-1E4D-4B8A-9F35-6C0E2A8D5B71"
STATUS_UUID = "9C7A0005-1E4D-4B8A-9F35-6C0E2A8D5B71"

FRAME_NAMES = {
    MSG_HELLO: "HELLO",
    MSG_SET_VIEW: "SET_VIEW",
    MSG_ROUTE_CLEAR: "ROUTE_CLEAR",
    MSG_PING: "PING",
    MSG_SET_OPTIONS: "SET_OPTIONS",
    MSG_ROUTE_META: "ROUTE_META",
    MSG_POLYLINE_CHUNK: "POLYLINE_CHUNK",
    MSG_STEP: "STEP",
    MSG_FIX: "FIX",
    MSG_BASEMAP_BEGIN: "BASEMAP_BEGIN",
    MSG_BASEMAP_CHUNK: "BASEMAP_CHUNK",
    MSG_BASEMAP_END: "BASEMAP_END",
    MSG_HELLO_ACK: "HELLO_ACK",
    MSG_ROUTE_READY: "ROUTE_READY",
    MSG_BASEMAP_READY: "BASEMAP_READY",
    MSG_ACK: "ACK",
    MSG_CREDIT: "CREDIT",
    MSG_REQUEST: "REQUEST",
    MSG_UI_EVENT: "UI_EVENT",
    MSG_STATE: "STATE",
    MSG_ERROR: "ERROR",
    MSG_PONG: "PONG",
}

STATE_NAMES = {
    0: "BOOT", 1: "IDLE", 2: "CONNECTING", 3: "HANDSHAKE", 4: "ROUTE_READY",
    5: "BASEMAP_LOADING", 6: "NAVIGATING", 7: "DEGRADED", 8: "SLEEPING",
    9: "ERROR",
}


class FrameReader:
    """Reassembles TPATH frames from a byte stream."""

    def __init__(self) -> None:
        self.buf = bytearray()

    def feed(self, data: bytes) -> None:
        self.buf.extend(data)

    def next(self):
        while len(self.buf) >= HEADER:
            if self.buf[0] != MAGIC:
                del self.buf[0]
                continue
            mtype = self.buf[2]
            flags = self.buf[3]
            seq, length = struct.unpack_from("<HH", self.buf, 4)
            if length > MAX_FRAME - HEADER:
                del self.buf[0]
                continue
            total = HEADER + length
            if len(self.buf) < total:
                return None
            payload = bytes(self.buf[HEADER:total])
            del self.buf[:total]
            return (mtype, flags, seq, payload)
        return None


class BlePhone:
    """The phone half of TPATH/1 over a real BLE link."""

    def __init__(self, client, verbose: bool = True) -> None:
        self.client = client
        self.verbose = verbose
        self.reader = FrameReader()
        self.seq = 1
        self.seen: dict[str, int] = {}
        self.frames: list[str] = []
        self.hello_ack = None
        self.route_ready = False
        self.basemap_ready = False
        self.states: list[str] = []

    # -- logging ---------------------------------------------------------

    def log(self, msg: str) -> None:
        if self.verbose:
            print(f"[ble] {msg}", flush=True)

    def count(self, name: str) -> None:
        self.seen[name] = self.seen.get(name, 0) + 1

    # -- framing ---------------------------------------------------------

    def frame(self, mtype: int, payload: bytes = b"", flags: int = 0) -> bytes:
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFFFF
        head = struct.pack("<BBBBHH", MAGIC, VERSION, mtype, flags, seq, len(payload))
        return head + payload

    async def send(self, mtype: int, payload: bytes = b"", flags: int = 0,
                   on_ctrl: bool = False) -> None:
        wire = self.frame(mtype, payload, flags)
        target = CTRL_UUID if on_ctrl else DATA_UUID
        await self.client.write_gatt_char(target, wire, response=True)

    # -- inbound ---------------------------------------------------------

    def on_notify(self, _sender, data: bytearray) -> None:
        self.reader.feed(bytes(data))
        while True:
            frame = self.reader.next()
            if frame is None:
                break
            mtype, flags, seq, payload = frame
            self.on_frame(mtype, flags, seq, payload)

    def on_frame(self, mtype: int, flags: int, seq: int, payload: bytes) -> None:
        name = FRAME_NAMES.get(mtype, f"0x{mtype:02X}")
        self.count(name)
        self.frames.append(name)

        if mtype == MSG_HELLO_ACK:
            accepted = payload[1] if len(payload) > 1 else 0
            reason = payload[2] if len(payload) > 2 else 0
            mtu = struct.unpack_from("<H", payload, 7)[0] if len(payload) >= 9 else 0
            free_psram = struct.unpack_from("<H", payload, 13)[0] if len(payload) >= 15 else 0
            self.hello_ack = (accepted, reason, mtu)
            self.log(f"HELLO_ACK accepted={accepted} reason={reason} "
                     f"att_mtu={mtu} free_psram={free_psram}KB")
        elif mtype == MSG_ROUTE_READY:
            self.route_ready = True
            points = struct.unpack_from("<H", payload, 4)[0] if len(payload) >= 6 else 0
            decode_ms = struct.unpack_from("<H", payload, 6)[0] if len(payload) >= 8 else 0
            self.log(f"ROUTE_READY decoded_points={points} decode_ms={decode_ms}")
        elif mtype == MSG_BASEMAP_READY:
            self.basemap_ready = True
            decode_ms = struct.unpack_from("<H", payload, 4)[0] if len(payload) >= 6 else 0
            crc_ok = payload[6] if len(payload) > 6 else 0
            self.log(f"BASEMAP_READY decode_ms={decode_ms} crc_ok={crc_ok}")
        elif mtype == MSG_ACK:
            if len(payload) >= 7:
                ack_seq, bitmap, nack = struct.unpack_from("<HIB", payload, 0)
                self.log(f"ACK ack_seq={ack_seq} bitmap=0x{bitmap:08X} nack={nack}")
        elif mtype == MSG_STATE:
            if len(payload) >= 12:
                st = payload[0]
                rssi = struct.unpack_from("<b", payload, 3)[0]
                uptime = struct.unpack_from("<I", payload, 8)[0]
                label = STATE_NAMES.get(st, str(st))
                self.states.append(label)
                self.log(f"STATE {label} rssi={rssi}dBm uptime={uptime}s")
        elif mtype == MSG_REQUEST:
            code = payload[0] if payload else 0
            self.log(f"REQUEST code={code}")
        elif mtype == MSG_PING:
            token = struct.unpack_from("<I", payload, 0)[0] if len(payload) >= 4 else 0
            self.log("PING from the watch")
            asyncio.ensure_future(self.send(MSG_PONG, struct.pack("<I", token)))
        elif mtype == MSG_ERROR:
            code = struct.unpack_from("<H", payload, 0)[0] if len(payload) >= 2 else 0
            self.log(f"ERROR code=0x{code:04X}")

    # -- the session -----------------------------------------------------

    async def run(self, provider, duration: float) -> None:
        # 1. the handshake
        name = b"wayfinder-pc"
        payload = struct.pack("<BBHIHB", VERSION, 0x0F, 0x0100, 0x1F,
                               MAX_FRAME, len(name)) + name
        await self.send(MSG_HELLO, payload, FLAG_ACK_REQUIRED, on_ctrl=True)
        self.log("HELLO sent")
        await asyncio.sleep(0.4)

        # 2. how the watch should behave
        await self.send(MSG_SET_OPTIONS, struct.pack("<HHHH", 0x001F, 60, 30, 0),
                        on_ctrl=True)
        await self.send(MSG_SET_VIEW, struct.pack("<BBBB", 2, 15, 12, 0), on_ctrl=True)

        # 3. the route
        origin = (47.3769, 8.5417)      # Zurich HB
        destination = (47.3800, 8.5400)
        route = provider.route(origin, destination)
        flags = ROUTE_HAS_STEPS
        poly = route.polyline.encode()
        meta = struct.pack("<IHHIIHiiiiBB", route.route_id, len(poly),
                           len(route.points), int(route.distance_m),
                           int(route.duration_s), len(route.steps),
                           int(route.south * 1e7), int(route.west * 1e7),
                           int(route.north * 1e7), int(route.east * 1e7),
                           15, flags)
        await self.send(MSG_ROUTE_META, meta, FLAG_ACK_REQUIRED | FLAG_FRAGMENT)
        chunks = [poly[i:i + MAX_CHUNK] for i in range(0, len(poly), MAX_CHUNK)] or [b""]
        for i, chunk in enumerate(chunks):
            await self.send(MSG_POLYLINE_CHUNK,
                            struct.pack("<HH", i, len(chunks)) + chunk, FLAG_FRAGMENT)
        self.log(f"route sent: {len(route.points)} points, {len(chunks)} chunk(s)")

        # 4. the steps
        for s in route.steps:
            text = s.text.encode("utf-8")[:120]
            await self.send(MSG_STEP,
                            struct.pack("<HBBiiB", s.index, s.maneuver,
                                        STEP_HAS_TEXT if text else 0,
                                        int(s.lat * 1e7), int(s.lon * 1e7),
                                        len(text)) + text)
        self.log(f"{len(route.steps)} steps sent")

        # 5. the basemap
        basemap = provider.basemap(route)
        if basemap is not None:
            jpeg, width, height = basemap
            crc = crc16_ccitt_false(jpeg)
            south, west, north, east = getattr(provider, "map_bounds", None) or (
                route.south, route.west, route.north, route.east)
            begin = struct.pack("<IIHHHBBiiii", 0xBEEF, len(jpeg), width, height,
                                crc, 15, 1,
                                int(south * 1e7), int(west * 1e7),
                                int(north * 1e7), int(east * 1e7))
            await self.send(MSG_BASEMAP_BEGIN, begin,
                            FLAG_ACK_REQUIRED | FLAG_FRAGMENT)
            chunks = [jpeg[i:i + MAX_CHUNK] for i in range(0, len(jpeg), MAX_CHUNK)]
            for i, chunk in enumerate(chunks):
                await self.send(MSG_BASEMAP_CHUNK,
                                struct.pack("<HH", i, len(chunks)) + chunk,
                                FLAG_FRAGMENT)
            await self.send(MSG_BASEMAP_END, struct.pack("<IH", 0xBEEF, crc))
            self.log(f"basemap sent: {len(jpeg)} bytes in {len(chunks)} chunk(s)")
        else:
            self.log("no basemap available (install Pillow for one)")

        # 6. the fixes, at 1 Hz
        along = 0.0
        deadline = time.monotonic() + duration
        tick = 0
        while time.monotonic() < deadline:
            point, brg = route.point_at(along)
            await self.send(MSG_FIX,
                            struct.pack("<iiHHHIBB", int(point[0] * 1e7),
                                        int(point[1] * 1e7), 0, int(brg * 10) % 3600,
                                        800, int(time.time()), 9,
                                        FIX_VALID | FIX_HAS_BEARING | FIX_IS_MOVING))
            tick += 1
            if tick == 1 or tick % 5 == 0:
                self.log(f"fix {tick} sent at {point[0]:.6f},{point[1]:.6f}")
            along = (along + 12.0) % max(1.0, route.length_m())
            await asyncio.sleep(1.0)


async def find_watch(timeout: float):
    from bleak import BleakScanner

    print("[ble] scanning for the TPATH service ...", flush=True)
    devices = await BleakScanner.discover(timeout=timeout, service_uuids=[SERVICE_UUID])
    if not devices:
        print("[ble] no device advertised the service; scanning by name ...",
              flush=True)
        devices = await BleakScanner.discover(timeout=timeout)
        for d in devices:
            if d.name and "stopwatch" in d.name.lower():
                return d
        return None
    return devices[0]


async def amain(args) -> int:
    from bleak import BleakClient

    device = await find_watch(args.scan_timeout)
    if device is None:
        print("FAIL: the watch was not found. Is it powered on and advertising?")
        return 2
    print(f"[ble] found {device.name} ({device.address})", flush=True)

    provider = SyntheticProvider()
    async with BleakClient(device) as client:
        phone = BlePhone(client)
        await client.start_notify(EVENT_UUID, phone.on_notify)
        print("[ble] subscribed to the event characteristic", flush=True)

        try:
            await client.request_mtu(517)
            print(f"[ble] the negotiated ATT MTU is {client.mtu_size}", flush=True)
        except Exception as error:  # noqa: BLE001
            # Windows cannot renegotiate the MTU; the peripheral's own value
            # is what matters and the watch reports it in the HELLO_ACK.
            print(f"[ble] the MTU request was not accepted ({error}); "
                  f"the peripheral's MTU is {getattr(client, 'mtu_size', '?')}",
                  flush=True)

        try:
            await phone.run(provider, args.duration)
        except asyncio.CancelledError:
            raise
        except Exception as error:  # noqa: BLE001
            print(f"[ble] the session failed: {error}", flush=True)

        await asyncio.sleep(1.0)

        print()
        print("=== what the watch sent back ===")
        for name, count in sorted(phone.seen.items()):
            print(f"  {count:5d}  {name}")
        print()
        print("=== verdict ===")
        ok = True
        if phone.hello_ack is None:
            print("  FAIL  the watch never answered the HELLO")
            ok = False
        else:
            accepted, reason, mtu = phone.hello_ack
            if accepted != 1:
                print(f"  FAIL  the watch rejected the handshake (reason {reason})")
                ok = False
            else:
                print(f"  PASS  the handshake was accepted (att_mtu={mtu})")
        if phone.route_ready:
            print("  PASS  the watch decoded the route")
        else:
            print("  FAIL  the watch never reported a ready route")
            ok = False
        if phone.basemap_ready:
            print("  PASS  the watch decoded the basemap")
        elif provider.basemap(provider.route((47.3769, 8.5417), (47.3800, 8.5400))):
            print("  FAIL  the watch never reported a ready basemap")
            ok = False
        fixes = phone.seen.get("STATE", 0)
        print(f"  INFO  {fixes} state frames, "
              f"{len(phone.states)} states: "
              f"{', '.join(sorted(set(phone.states))) or 'none'}")
        if "NAVIGATING" not in phone.states:
            print("  WARN  the watch never reached the NAVIGATING state")
        return 0 if ok else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--duration", type=float, default=20.0,
                        help="how long to stream the fixes, in seconds")
    parser.add_argument("--scan-timeout", type=float, default=12.0)
    args = parser.parse_args()
    try:
        return asyncio.run(amain(args))
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
