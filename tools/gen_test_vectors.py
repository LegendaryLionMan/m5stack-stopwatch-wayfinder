#!/usr/bin/env python3
"""Generate TPATH/1 test vectors directly from include/trip_path_protocol.h.

The script parses the normative header for size constants, message-type codes,
maneuver codes and state codes, then builds one representative frame per
message type. Every frame is validated against the parsed size constants, so
a change to the header that breaks the documented byte layout fails here
rather than in the firmware.

Outputs
  testvectors/vectors.json   machine-readable vectors
  testvectors/vectors.txt    human-readable hex dump
  testvectors/vectors.md     markdown table for BLE_PROTOCOL.md

Usage:  python3 tools/gen_test_vectors.py [--check]

  --check  verify the committed outputs are up to date (exit 1 if not)
"""

from __future__ import annotations

import argparse
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "include" / "trip_path_protocol.h"
OUTDIR = ROOT / "testvectors"

# --------------------------------------------------------------------------
# Header parsing
# --------------------------------------------------------------------------


def parse_header(text: str) -> dict:
    """Extract the constants we need from the normative header."""
    sizes = {
        m.group(1): int(m.group(2))
        for m in re.finditer(
            r"#define\s+(TPATH_[A-Z0-9_]+_SIZE)\s+(\d+)u", text
        )
    }
    fixed = {
        m.group(1): int(m.group(2))
        for m in re.finditer(
            r"#define\s+(TPATH_[A-Z0-9_]+_FIXED_SIZE)\s+(\d+)u", text
        )
    }
    sizes.update(fixed)

    def enum_block(prefix: str) -> dict:
        m = re.search(r"typedef enum \{(.*?)\}\s*" + prefix + r";", text, re.S)
        if not m:
            return {}
        return {
            em.group(1): int(em.group(2), 0)
            for em in re.finditer(
                r"(TPATH_[A-Z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", m.group(1)
            )
        }

    def enum_by_name(name: str) -> dict:
        m = re.search(r"typedef enum \{(.*?)\}\s*" + name + r";", text, re.S)
        if not m:
            return {}
        return {
            em.group(1): int(em.group(2), 0)
            for em in re.finditer(
                r"(TPATH_[A-Z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", m.group(1)
            )
        }

    msg_types = enum_by_name("tpath_msg_type_t")
    maneuvers = enum_by_name("tpath_maneuver_t")
    states = enum_by_name("tpath_state_t")
    requests = enum_by_name("tpath_request_code_t")
    ui_events = enum_by_name("tpath_ui_event_t")
    errors = enum_by_name("tpath_error_code_t")

    return {
        "sizes": sizes,
        "msg_types": msg_types,
        "maneuvers": maneuvers,
        "states": states,
        "requests": requests,
        "ui_events": ui_events,
        "errors": errors,
    }


# --------------------------------------------------------------------------
# Encoding helpers (little-endian, matching the header)
# --------------------------------------------------------------------------


def u8(v: int) -> bytes:
    return struct.pack("<B", v & 0xFF)


def u16(v: int) -> bytes:
    return struct.pack("<H", v & 0xFFFF)


def u32(v: int) -> bytes:
    return struct.pack("<I", v & 0xFFFFFFFF)


def i16(v: int) -> bytes:
    return struct.pack("<h", v)


def i32(v: int) -> bytes:
    return struct.pack("<i", v)


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def frame(mtype: int, payload: bytes, seq: int, flags: int = 0) -> bytes:
    header = u8(0xA5) + u8(1) + u8(mtype) + u8(flags) + u16(seq) + u16(len(payload))
    return header + payload


def hexdump(data: bytes, indent: str = "  ") -> str:
    lines = []
    for off in range(0, len(data), 16):
        chunk = data[off : off + 16]
        hexpart = " ".join(f"{b:02X}" for b in chunk)
        ascii_part = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        lines.append(f"{indent}{off:04X}  {hexpart:<47}  |{ascii_part}|")
    return "\n".join(lines)


# --------------------------------------------------------------------------
# Vector construction
# --------------------------------------------------------------------------

# A real encoded polyline from the Routes API documentation example.
POLYLINE = "ipkcFfichVnP@j@BLoFVwM{E?"

# A tiny synthetic "JPEG" body; stands in for a real Static Maps response.
SYNTH_JPEG = bytes(
    [0xFF, 0xD8, 0xFF, 0xE0] + [0x4D, 0x35, 0x53, 0x54] * 8 + [0xFF, 0xD9]
)


def build_vectors(h: dict) -> list:
    T = h["msg_types"]
    S = h["sizes"]
    v = []

    def add(name, direction, characteristic, payload, frame_bytes, notes, fields,
            framed=True, expect_payload=None):
        v.append(
            {
                "name": name,
                "direction": direction,
                "characteristic": characteristic,
                "framed": framed,
                "type_code": frame_bytes[2] if framed else None,
                "type_name": next(
                    (k for k, val in T.items() if framed and val == frame_bytes[2]),
                    "n/a (unframed)",
                ),
                "payload_len": len(payload),
                "expect_payload": expect_payload,
                "total_len": len(frame_bytes),
                "notes": notes,
                "fields": fields,
                "hex": frame_bytes.hex(),
            }
        )

    # --- phone -> watch, CTRL -------------------------------------------
    hello_p = (
        u8(1)
        + u8(0x0F)
        + u16(0x0102)
        + u32(0x1F)
        + u16(512)
        + u8(len("TrailPhone"))
        + b"TrailPhone"
    )
    add(
        "HELLO",
        "phone->watch",
        "CTRL",
        hello_p,
        frame(T["TPATH_MSG_HELLO"], hello_p, 0, 0x01),
        "First frame after connect. Watch replies HELLO_ACK.",
        {
            "proto_version": 1,
            "phone_caps": "0x0F (static_maps|routes_api|osrm_fallback|maps_sdk)",
            "phone_app_version": "0x0102",
            "watch_caps": "0x1F (psram|jpeg|rgb565|route_geom|step_icons)",
            "max_frame_bytes": 512,
            "name": "TrailPhone",
        },
        expect_payload=S["TPATH_HELLO_FIXED_SIZE"] + len("TrailPhone"),
    )

    view_p = u8(2) + u8(15) + u8(12) + u8(0)
    add(
        "SET_VIEW",
        "phone->watch",
        "CTRL",
        view_p,
        frame(T["TPATH_MSG_SET_VIEW"], view_p, 1),
        "mode 2 = follow (heading-up). zoom is informational.",
        {"mode": "FOLLOW", "zoom": 15, "padding_pct": 12},
    )

    opts_p = u16(0x001F) + u16(60) + u16(30) + u16(0)
    add(
        "SET_OPTIONS",
        "phone->watch",
        "CTRL",
        opts_p,
        frame(T["TPATH_MSG_SET_OPTIONS"], opts_p, 2),
        "flags 0x1F = metric|voice|auto_refresh|haptic|offroute_alert",
        {
            "flags": "0x001F",
            "offroute_m": 60,
            "refresh_s": 30,
        },
    )

    ping_p = u32(0xDEADBEEF)
    add(
        "PING",
        "phone->watch",
        "CTRL",
        ping_p,
        frame(T["TPATH_MSG_PING"], ping_p, 3),
        "Liveness probe; watch answers PONG with the same token.",
        {"token": "0xDEADBEEF"},
    )

    clear_p = b""
    add(
        "ROUTE_CLEAR",
        "phone->watch",
        "CTRL",
        clear_p,
        frame(T["TPATH_MSG_ROUTE_CLEAR"], clear_p, 4),
        "Drops route geometry and the cached basemap.",
        {},
    )

    # --- phone -> watch, DATA -------------------------------------------
    meta_p = (
        u32(0x2A2A2A2A)
        + u16(len(POLYLINE))
        + u16(12)
        + u32(772)
        + u32(165)
        + u16(4)
        + i32(385000000)
        + i32(-122200000)
        + i32(385200000)
        + i32(-122000000)
        + u8(15)
        + u8(0x03)
    )
    add(
        "ROUTE_META",
        "phone->watch",
        "DATA",
        meta_p,
        frame(T["TPATH_MSG_ROUTE_META"], meta_p, 10, 0x03),
        "Announces the route, then POLYLINE_CHUNK frames follow. "
        "bounds come from routes.viewport (google.geo.type.Viewport).",
        {
            "route_id": "0x2A2A2A2A",
            "polyline_len": len(POLYLINE),
            "point_count": 12,
            "total_distance_m": 772,
            "total_duration_s": 165,
            "step_count": 4,
            "bounds_e7": "[385000000,-122200000 .. 385200000,-122000000]",
            "zoom_hint": 15,
            "flags": "0x03 (has_steps|traffic_aware)",
        },
    )

    chunk_p = u16(0) + u16(1) + POLYLINE.encode()
    add(
        "POLYLINE_CHUNK",
        "phone->watch",
        "DATA",
        chunk_p,
        frame(T["TPATH_MSG_POLYLINE_CHUNK"], chunk_p, 11, 0x02),
        "ASCII encoded polyline (Google polyline algorithm, precision 1e5).",
        {"chunk_index": 0, "chunk_count": 1, "text": POLYLINE},
        expect_payload=S["TPATH_CHUNK_HDR_SIZE"] + len(POLYLINE),
    )

    step_p = (
        u16(3)
        + u8(0x04)
        + u8(0x01)
        + i32(385000000)
        + i32(-122200000)
        + u8(len("Turn left"))
        + "Turn left".encode()
    )
    add(
        "STEP",
        "phone->watch",
        "DATA",
        step_p,
        frame(T["TPATH_MSG_STEP"], step_p, 12),
        "maneuver 0x04 = TURN_LEFT. The phone maps Google's maneuver enum "
        "onto the TPATH table and sends the maneuver's location; the watch "
        "snaps it onto the route to get its along-route distance.",
        {
            "step_index": 3,
            "maneuver": "TURN_LEFT (0x04)",
            "flags": "0x01 (has_text)",
            "lat_e7": 385000000,
            "lon_e7": -122200000,
            "text": "Turn left",
        },
        expect_payload=S["TPATH_STEP_FIXED_SIZE"] + len("Turn left"),
    )

    hazard_p = (
        u8(0x01)
        + u8(50)
        + u16(250)
        + i32(385000000)
        + i32(-122200000)
    )
    add(
        "HAZARD",
        "phone->watch",
        "DATA",
        hazard_p,
        frame(T["TPATH_MSG_HAZARD"], hazard_p, 14),
        "kind 1 = speed camera, 250 m ahead on the route, limit 50 km/h. "
        "Sent only when it changes; kind 0 clears it.",
        {
            "kind": "0x01 (speed_camera)",
            "speed_limit_kmh": 50,
            "distance_m": 250,
            "lat_e7": 385000000,
            "lon_e7": -122200000,
        },
        expect_payload=S["TPATH_HAZARD_SIZE"],
    )

    fix_p = (
        i32(385000420)
        + i32(-122200150)
        + u16(1125)
        + u16(2730)
        + u16(850)
        + u32(1796112000)
        + u8(11)
        + u8(0x07)
    )
    add(
        "FIX",
        "phone->watch",
        "DATA",
        fix_p,
        frame(T["TPATH_MSG_FIX"], fix_p, 13),
        "flags 0x07 = valid|has_bearing|is_moving. Sent at 1 Hz.",
        {
            "lat_e7": 385000420,
            "lon_e7": -122200150,
            "speed_cms": 1125,
            "bearing_deg_x10": 2730,
            "accuracy_cm": 850,
            "unix_time": 1796112000,
            "satellites": 11,
            "flags": "0x07",
        },
    )

    jpeg_crc = crc16_ccitt_false(SYNTH_JPEG)
    bm_p = (
        u32(0x0000BEEF)
        + u32(len(SYNTH_JPEG))
        + u16(468)
        + u16(468)
        + u16(jpeg_crc)
        + u8(15)
        + u8(1)
        + i32(385000000)
        + i32(-122200000)
        + i32(385200000)
        + i32(-122000000)
    )
    add(
        "BASEMAP_BEGIN",
        "phone->watch",
        "DATA",
        bm_p,
        frame(T["TPATH_MSG_BASEMAP_BEGIN"], bm_p, 20, 0x03),
        "Static Maps response is JPEG; bounds let the watch project lat/lon "
        "to pixels itself. crc16 covers the whole JPEG body.",
        {
            "map_id": "0x0000BEEF",
            "jpeg_len": len(SYNTH_JPEG),
            "width": 468,
            "height": 468,
            "crc16": f"0x{jpeg_crc:04X}",
            "zoom": 15,
            "format": "JPEG",
        },
    )

    bmc_p = u16(0) + u16(1) + SYNTH_JPEG
    add(
        "BASEMAP_CHUNK",
        "phone->watch",
        "DATA",
        bmc_p,
        frame(T["TPATH_MSG_BASEMAP_CHUNK"], bmc_p, 21, 0x02),
        "JPEG body. Real Static Maps images are 25-45 KB, so a real "
        "transfer is 1 frame plus ~60 frames of 500-byte chunks.",
        {"chunk_index": 0, "chunk_count": 1, "bytes": len(SYNTH_JPEG)},
        expect_payload=S["TPATH_CHUNK_HDR_SIZE"] + len(SYNTH_JPEG),
    )

    bme_p = u32(0x0000BEEF) + u16(jpeg_crc)
    add(
        "BASEMAP_END",
        "phone->watch",
        "DATA",
        bme_p,
        frame(T["TPATH_MSG_BASEMAP_END"], bme_p, 22),
        "Closes the transfer; the watch verifies the CRC before decoding.",
        {"map_id": "0x0000BEEF", "crc16": f"0x{jpeg_crc:04X}"},
    )

    # --- watch -> phone, EVENT ------------------------------------------
    ack_p = u16(21) + u32(0x00000005) + u8(0)
    add(
        "ACK",
        "watch->phone",
        "EVENT",
        ack_p,
        frame(T["TPATH_MSG_ACK"], ack_p, 40, 0x01),
        "ack_seq 21 contiguous; bitmap bit 0 and bit 2 set => seq 22 and 24 "
        "also received. Watch acks phone DATA frames.",
        {"ack_seq": 21, "bitmap": "0x00000005", "nack_count": 0},
    )

    credit_p = u16(8)
    add(
        "CREDIT",
        "watch->phone",
        "EVENT",
        credit_p,
        frame(T["TPATH_MSG_CREDIT"], credit_p, 41),
        "At most 8 unacked DATA frames may be in flight.",
        {"window": 8},
    )

    ha_p = (
        u8(1)
        + u8(1)
        + u8(0)
        + u32(0x1F)
        + u16(517)
        + u16(8)
        + u16(0x0201)
        + u16(5216)
    )
    add(
        "HELLO_ACK",
        "watch->phone",
        "EVENT",
        ha_p,
        frame(T["TPATH_MSG_HELLO_ACK"], ha_p, 0, 0x01),
        "accepted=1, reason=0 (OK). att_mtu 517 needs DLE + 2M PHY.",
        {
            "proto_version": 1,
            "accepted": 1,
            "reason": "OK",
            "watch_caps": "0x1F",
            "att_mtu": 517,
            "credit_window": 8,
            "watch_app_version": "0x0201",
            "free_psram_kb": 5216,
        },
    )

    rr_p = u32(0x2A2A2A2A) + u16(12) + u16(3)
    add(
        "ROUTE_READY",
        "watch->phone",
        "EVENT",
        rr_p,
        frame(T["TPATH_MSG_ROUTE_READY"], rr_p, 12),
        "Polyline decoded into 12 points in 3 ms.",
        {"route_id": "0x2A2A2A2A", "decoded_points": 12, "decode_ms": 3},
    )

    br_p = u32(0x0000BEEF) + u16(41) + u8(1) + u8(0)
    add(
        "BASEMAP_READY",
        "watch->phone",
        "EVENT",
        br_p,
        frame(T["TPATH_MSG_BASEMAP_READY"], br_p, 85),
        "JPEG decoded into the PSRAM framebuffer in 41 ms, CRC verified.",
        {"map_id": "0x0000BEEF", "decode_ms": 41, "crc_ok": 1},
    )

    req_p = u8(0x03) + u16(0)
    add(
        "REQUEST",
        "watch->phone",
        "EVENT",
        req_p,
        frame(T["TPATH_MSG_REQUEST"], req_p, 60),
        "code 3 = REROUTE. The watch asks for a fresh route when it "
        "strays more than offroute_m from the geometry.",
        {"code": "REROUTE (0x03)", "value": 0},
    )

    ui_p = u8(0x01) + i16(234) + i16(120)
    add(
        "UI_EVENT",
        "watch->phone",
        "EVENT",
        ui_p,
        frame(T["TPATH_MSG_UI_EVENT"], ui_p, 61),
        "Tap at the centre of the dial; the phone answers with a "
        "re-centred basemap.",
        {"event": "TAP (0x01)", "x": 234, "y": 120},
    )

    st_p = (
        u8(0x06)
        + u8(0)
        + u8(87)
        + struct.pack("<b", -61)
        + u16(5216)
        + u16(168)
        + u32(3725)
    )
    add(
        "STATE",
        "watch->phone",
        "EVENT",
        st_p,
        frame(T["TPATH_MSG_STATE"], st_p, 62),
        "state 6 = NAVIGATING. rssi -61 dBm.",
        {
            "state": "NAVIGATING (0x06)",
            "reason": 0,
            "battery_pct": 87,
            "rssi_dbm": -61,
            "free_psram_kb": 5216,
            "free_dram_kb": 168,
            "uptime_s": 3725,
        },
    )

    err_p = u16(0x0005) + u8(0) + u8(0)
    add(
        "ERROR",
        "watch->phone",
        "EVENT",
        err_p,
        frame(T["TPATH_MSG_ERROR"], err_p, 63),
        "code 5 = CRC mismatch; the basemap is discarded.",
        {"code": "CRC (0x0005)", "detail": 0, "text": ""},
        expect_payload=S["TPATH_ERROR_FIXED_SIZE"],
    )

    pong_p = u32(0xDEADBEEF)
    add(
        "PONG",
        "watch->phone",
        "EVENT",
        pong_p,
        frame(T["TPATH_MSG_PONG"], pong_p, 4, 0x01),
        "Echo of the PING token.",
        {"token": "0xDEADBEEF"},
    )

    # --- STATUS characteristic -------------------------------------------
    status_p = (
        u8(0x06)
        + u8(1)
        + u8(1)
        + u8(0)
        + u32(0x2A2A2A2A)
        + u32(0x0000BEEF)
        + u16(42)
        + u16(5216)
    )
    add(
        "STATUS (read)",
        "watch->phone",
        "STATUS",
        status_p,
        status_p,
        "Read on connect to learn whether the watch still holds a valid "
        "route and basemap, so the phone can skip a 40 KB resend.",
        {
            "state": "NAVIGATING (0x06)",
            "has_route": 1,
            "has_basemap": 1,
            "route_id": "0x2A2A2A2A",
            "map_id": "0x0000BEEF",
            "route_age_s": 42,
            "free_psram_kb": 5216,
        },
        framed=False,
    )

    return v


# --------------------------------------------------------------------------
# Validation against the header
# --------------------------------------------------------------------------

EXPECTED_PAYLOAD_SIZES = {
    "HELLO": "TPATH_HELLO_FIXED_SIZE",
    "SET_VIEW": "TPATH_SET_VIEW_SIZE",
    "SET_OPTIONS": "TPATH_SET_OPTIONS_SIZE",
    "ROUTE_META": "TPATH_ROUTE_META_SIZE",
    "POLYLINE_CHUNK": "TPATH_CHUNK_HDR_SIZE",
    "STEP": "TPATH_STEP_FIXED_SIZE",
    "FIX": "TPATH_FIX_SIZE",
    "BASEMAP_BEGIN": "TPATH_BASEMAP_BEGIN_SIZE",
    "BASEMAP_END": "TPATH_BASEMAP_END_SIZE",
    "ACK": "TPATH_ACK_FIXED_SIZE",
    "CREDIT": "TPATH_CREDIT_SIZE",
    "REQUEST": "TPATH_REQUEST_SIZE",
    "UI_EVENT": "TPATH_UI_EVENT_SIZE",
    "STATE": "TPATH_STATE_SIZE",
    "ERROR": "TPATH_ERROR_FIXED_SIZE",
    "HELLO_ACK": "TPATH_HELLO_ACK_SIZE",
    "ROUTE_READY": "TPATH_ROUTE_READY_SIZE",
    "BASEMAP_READY": "TPATH_BASEMAP_READY_SIZE",
    "PING": "TPATH_PING_SIZE",
    "PONG": "TPATH_PING_SIZE",
    "STATUS (read)": "TPATH_STATUS_SIZE",
}


def validate(vectors: list, h: dict) -> list:
    """Check every frame against the header's declared sizes."""
    problems = []
    sizes = h["sizes"]

    for vec in vectors:
        raw = bytes.fromhex(vec["hex"])
        if vec["framed"]:
            if raw[0] != 0xA5:
                problems.append(f"{vec['name']}: bad magic 0x{raw[0]:02X}")
            if raw[1] != 1:
                problems.append(f"{vec['name']}: bad version {raw[1]}")
            declared_len = struct.unpack_from("<H", raw, 6)[0]
            if declared_len != len(raw) - 8:
                problems.append(
                    f"{vec['name']}: header length {declared_len} != "
                    f"actual payload {len(raw) - 8}"
                )
            if vec["total_len"] > 512:
                problems.append(f"{vec['name']}: frame {vec['total_len']} > 512 bytes")

        if vec.get("expect_payload") is not None:
            if vec["payload_len"] != vec["expect_payload"]:
                problems.append(
                    f"{vec['name']}: payload {vec['payload_len']} != expected "
                    f"{vec['expect_payload']}"
                )
            continue

        const = EXPECTED_PAYLOAD_SIZES.get(vec["name"])
        if const is None:
            continue
        if const not in sizes:
            problems.append(f"{vec['name']}: unknown size constant {const}")
            continue
        fixed = sizes[const]
        variable = len(vec["fields"]) and 0  # placeholder, never used
        payload_len = vec["payload_len"]
        # Variable-length messages carry a length prefix for their tail.
        variable_ok = vec["name"] in (
            "HELLO",
            "POLYLINE_CHUNK",
            "STEP",
            "ERROR",
            "BASEMAP_CHUNK",
        )
        expected_min = fixed
        if not variable_ok and payload_len != expected_min:
            problems.append(
                f"{vec['name']}: payload {payload_len} != {const} {expected_min}"
            )
        if variable_ok and payload_len < expected_min:
            problems.append(
                f"{vec['name']}: payload {payload_len} < {const} {expected_min}"
            )
        del variable

    # The CRC check value is a fixed property of CRC-16/CCITT-FALSE.
    if crc16_ccitt_false(b"123456789") != 0x29B1:
        problems.append("crc16 check value mismatch (expected 0x29B1)")

    return problems


# --------------------------------------------------------------------------
# Renderers
# --------------------------------------------------------------------------


def render_txt(vectors: list, h: dict) -> str:
    out = [
        "TPATH/1 test vectors",
        "=" * 72,
        "Generated by tools/gen_test_vectors.py from include/trip_path_protocol.h",
        "Do not edit by hand: regenerate instead.",
        "",
        f"Protocol version : {1}",
        f"Magic            : 0x{0xA5:02X}",
        f"Max frame        : {h['sizes'].get('TPATH_MAX_FRAME', 512)} bytes",
        "",
    ]
    for vec in vectors:
        raw = bytes.fromhex(vec["hex"])
        out.append("-" * 72)
        out.append(f"{vec['name']}  ({vec['direction']}, {vec['characteristic']})")
        type_txt = (
            f"type=0x{vec['type_code']:02X} ({vec['type_name']})  "
            if vec["framed"]
            else f"type={vec['type_name']}  "
        )
        out.append(
            f"  {type_txt}payload={vec['payload_len']}B  frame={vec['total_len']}B"
        )
        if vec["notes"]:
            out.append(f"  note: {vec['notes']}")
        for key, val in vec["fields"].items():
            out.append(f"    {key:<22} {val}")
        out.append(hexdump(raw))
        out.append("")
    return "\n".join(out)


def render_md(vectors: list, h: dict) -> str:
    rows = [
        "| Message | Dir | Char | Type | Payload | Frame |",
        "|---|---|---|---|---|---|",
    ]
    for vec in vectors:
        type_cell = f"`0x{vec['type_code']:02X}`" if vec["framed"] else "—"
        rows.append(
            f"| `{vec['name']}` | {vec['direction']} | {vec['characteristic']} | "
            f"{type_cell} | {vec['payload_len']} B | "
            f"{vec['total_len']} B |"
        )
    return "\n".join(rows)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--check",
        action="store_true",
        help="verify committed outputs match the current header (exit 1 on drift)",
    )
    args = ap.parse_args()

    header_text = HEADER.read_text(encoding="utf-8")
    h = parse_header(header_text)
    vectors = build_vectors(h)

    problems = validate(vectors, h)
    if problems:
        print("VALIDATION FAILED:", file=sys.stderr)
        for p in problems:
            print(f"  - {p}", file=sys.stderr)
        return 1
    print(f"validated {len(vectors)} vectors against the header")

    payloads = {
        "json": json.dumps(
            {
                "protocol": "TPATH/1",
                "generated_from": "include/trip_path_protocol.h",
                "crc": "CRC-16/CCITT-FALSE",
                "vectors": vectors,
            },
            indent=2,
        ),
        "txt": render_txt(vectors, h),
        "md": render_md(vectors, h),
    }

    OUTDIR.mkdir(parents=True, exist_ok=True)
    for ext, content in payloads.items():
        path = OUTDIR / f"vectors.{ext}"
        if args.check:
            if not path.exists():
                print(f"missing {path}", file=sys.stderr)
                return 1
            if path.read_text(encoding="utf-8") != content:
                print(f"out of date: {path}", file=sys.stderr)
                return 1
        else:
            path.write_text(content, encoding="utf-8")
            print(f"wrote {path.relative_to(ROOT)}")

    if args.check:
        print("test vectors are up to date")
    return 0


if __name__ == "__main__":
    sys.exit(main())
