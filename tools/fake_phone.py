#!/usr/bin/env python3
"""fake_phone.py — host-side simulation of the Wayfinder companion app.

Speaks TPATH/1 to the desktop watch simulator over a TCP socket, exactly as
the Android app speaks it over BLE. It plays the phone's half of the
protocol: HELLO, route geometry, turn-by-turn steps, an optional rendered
basemap, and a 1 Hz stream of position fixes.

Two providers supply the data:

  synthetic  A generated route and, when Pillow is installed, a generated
             basemap image. Needs no network and no API key.
  google     The real Google Maps Platform: the Routes API for geometry and
             maneuvers, the Static Maps API for the rendered basemap.
             Requires --api-key.

Run it on its own:

    python3 tools/fake_phone.py --port 5555 --provider synthetic

The phone is the TCP server; the watch connects to it.
"""

from __future__ import annotations

import argparse
import io
import json
import math
import os
import socket
import struct
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from typing import Callable, Optional

# --- TPATH wire constants (mirror include/trip_path_protocol.h) ------------

MAGIC = 0xA5
VERSION = 1
HEADER = 8
MAX_FRAME = 512
MAX_PAYLOAD = MAX_FRAME - HEADER
MAX_CHUNK = 500

FLAG_ACK_REQUIRED = 0x01
FLAG_FRAGMENT = 0x02
FLAG_URGENT = 0x04

# message types
MSG_HELLO = 0x01
MSG_SET_VIEW = 0x02
MSG_ROUTE_CLEAR = 0x03
MSG_PING = 0x04
MSG_SET_OPTIONS = 0x05
MSG_ROUTE_META = 0x10
MSG_POLYLINE_CHUNK = 0x11
MSG_STEP = 0x12
MSG_FIX = 0x13
MSG_BASEMAP_BEGIN = 0x14
MSG_BASEMAP_CHUNK = 0x15
MSG_BASEMAP_END = 0x16
MSG_HAZARD = 0x17
MSG_HELLO_ACK = 0x80
MSG_ROUTE_READY = 0x81
MSG_BASEMAP_READY = 0x82
MSG_ACK = 0x83
MSG_CREDIT = 0x84
MSG_REQUEST = 0x85
MSG_UI_EVENT = 0x86
MSG_STATE = 0x87
MSG_ERROR = 0x88
MSG_PONG = 0x89

# route flags
ROUTE_HAS_STEPS = 0x01
ROUTE_TRAFFIC_AWARE = 0x02
ROUTE_GEOMETRY_ONLY = 0x04
ROUTE_NO_BASEMAP = 0x08

# fix flags
FIX_VALID = 0x01
FIX_HAS_BEARING = 0x02
FIX_IS_MOVING = 0x04

# hazard kinds
HAZARD_NONE = 0x00
HAZARD_SPEED_CAMERA = 0x01

# step flags
STEP_HAS_TEXT = 0x01

# TPATH maneuver codes
MANEUVER_CODES = {
    "DEPART": 0x01,
    "ARRIVE": 0x02,
    "STRAIGHT": 0x03,
    "TURN_LEFT": 0x04,
    "TURN_RIGHT": 0x05,
    "TURN_SLIGHT_LEFT": 0x06,
    "TURN_SLIGHT_RIGHT": 0x07,
    "TURN_SHARP_LEFT": 0x08,
    "TURN_SHARP_RIGHT": 0x09,
    "TURN_U": 0x0A,
    "ROUNDABOUT_ENTER": 0x0B,
    "ROUNDABOUT_EXIT": 0x0C,
    "MERGE": 0x0D,
    "FORK_LEFT": 0x0E,
    "FORK_RIGHT": 0x0F,
    "ON_RAMP": 0x10,
    "OFF_RAMP": 0x11,
    "FERRY": 0x12,
    "KEEP_LEFT": 0x13,
    "KEEP_RIGHT": 0x14,
    "CONTINUE": 0x15,
}

# request codes
REQ_ROUTE_REFRESH = 0x01
REQ_BASEMAP_REFRESH = 0x02
REQ_REROUTE = 0x03
REQ_RECENTER = 0x04
REQ_ROUTE_EXPIRED = 0x05


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def hazard_payload(kind: int, speed_limit_kmh: int, distance_m: int,
                   lat: float, lon: float) -> bytes:
    """The 12-byte HAZARD payload of include/trip_path_protocol.h.

    kind u8, speed_limit_kmh u8, distance_m u16, lat_e7 i32, lon_e7 i32 — packed,
    little-endian, exactly what tpath_hazard_t is on the wire.
    """
    return struct.pack("<BBHii", kind & 0xFF, speed_limit_kmh & 0xFF,
                       max(0, min(0xFFFF, int(distance_m))),
                       int(lat * 1e7), int(lon * 1e7))


def encode_polyline(points: list[tuple[float, float]]) -> str:
    """Encode (lat, lon) pairs with Google's polyline algorithm."""
    out: list[str] = []
    prev_lat = prev_lon = 0
    for lat, lon in points:
        ilat = int(round(lat * 1e5))
        ilon = int(round(lon * 1e5))
        _encode_value(ilat - prev_lat, out)
        _encode_value(ilon - prev_lon, out)
        prev_lat, prev_lon = ilat, ilon
    return "".join(out)


def _encode_value(value: int, out: list[str]) -> None:
    v = ~(value << 1) if value < 0 else (value << 1)
    while v >= 0x20:
        out.append(chr((0x20 | (v & 0x1F)) + 63))
        v >>= 5
    out.append(chr(v + 63))


def haversine_m(a: tuple[float, float], b: tuple[float, float]) -> float:
    lat1, lon1 = a
    lat2, lon2 = b
    r = 6371008.8
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp = math.radians(lat2 - lat1)
    dl = math.radians(lon2 - lon1)
    h = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * r * math.asin(math.sqrt(h))


def pad_bounds(south: float, west: float, north: float, east: float,
               fraction: float) -> tuple[float, float, float, float]:
    """Grow a bounding box by a fraction on every side.

    The basemap is padded around the route so that the watch can centre the
    driver on the map instead of pressing them against its edge.
    """
    dlat = (north - south) * fraction
    dlon = (east - west) * fraction
    return (south - dlat, west - dlon, north + dlat, east + dlon)


def bearing_deg(a: tuple[float, float], b: tuple[float, float]) -> float:
    lat1, lon1 = math.radians(a[0]), math.radians(a[1])
    lat2, lon2 = math.radians(b[0]), math.radians(b[1])
    y = math.sin(lon2 - lon1) * math.cos(lat2)
    x = math.cos(lat1) * math.sin(lat2) - math.sin(lat1) * math.cos(lat2) * math.cos(lon2 - lon1)
    return (math.degrees(math.atan2(y, x)) + 360.0) % 360.0


# --- data model -------------------------------------------------------------


@dataclass
class Step:
    index: int
    maneuver: int
    lat: float
    lon: float
    text: str


@dataclass
class Route:
    route_id: int
    points: list[tuple[float, float]]
    polyline: str
    distance_m: int
    duration_s: int
    steps: list[Step] = field(default_factory=list)
    south: float = 0.0
    west: float = 0.0
    north: float = 0.0
    east: float = 0.0
    geometry_only: bool = False
    no_basemap: bool = False

    def length_m(self) -> float:
        return sum(haversine_m(self.points[i - 1], self.points[i])
                   for i in range(1, len(self.points)))

    def point_at(self, along_m: float) -> tuple[tuple[float, float], float]:
        """Point and bearing at a distance along the route."""
        acc = 0.0
        for i in range(1, len(self.points)):
            seg = haversine_m(self.points[i - 1], self.points[i])
            if acc + seg >= along_m or i == len(self.points) - 1:
                t = 0.0 if seg <= 0 else min(1.0, (along_m - acc) / seg)
                a, b = self.points[i - 1], self.points[i]
                lat = a[0] + (b[0] - a[0]) * t
                lon = a[1] + (b[1] - a[1]) * t
                return (lat, lon), bearing_deg(a, b)
            acc += seg
        return self.points[-1], 0.0


# --- providers --------------------------------------------------------------


class Provider:
    """Supplies a route and, optionally, a rendered basemap."""

    name = "provider"

    #: The basemap is rendered at twice the panel resolution so the watch can
    #: pan inside it in the follow view without running out of image.
    BASEMAP_SCALE = 2

    def route(self, origin, destination) -> Route:
        raise NotImplementedError

    def basemap(self, route: Route) -> Optional[tuple[bytes, int, int]]:
        """Return (jpeg bytes, width, height) or None."""
        return None


class SyntheticProvider(Provider):
    """A generated route that looks like a city drive. No network needed."""

    name = "synthetic"

    def __init__(self, origin=None, destination=None):
        self.origin = origin or (38.5000, -122.2000)
        self.destination = destination or (38.5200, -122.1800)
        self._basemap = None
        self.map_bounds = None

    def route(self, origin, destination) -> Route:
        ox, oy = self.origin
        dx, dy = self.destination
        pts: list[tuple[float, float]] = []
        steps: list[Step] = []

        # A right-angled city grid: (dlat, dlon) legs, east first.
        legs = [
            (0.0000, 0.0045),   # east
            (0.0045, 0.0000),   # north
            (0.0045, 0.0030),   # east
            (0.0030, 0.0040),   # north
            (0.0030, 0.0020),   # east
        ]
        cur = (ox, oy)
        pts.append(cur)
        idx = 0
        for step in legs:
            nxt = (cur[0] + step[0], cur[1] + step[1])
            # A straight leg is sampled every ~20 m so the projection and the
            # progress maths have something realistic to work with.
            leg_len = haversine_m(cur, nxt)
            n = max(2, int(leg_len / 20))
            for k in range(1, n + 1):
                t = k / n
                pts.append((cur[0] + (nxt[0] - cur[0]) * t,
                            cur[1] + (nxt[1] - cur[1]) * t))
            man = "TURN_RIGHT" if step[1] != 0 else "TURN_LEFT"
            if idx == 0:
                man = "DEPART"
            steps.append(Step(idx, MANEUVER_CODES[man], nxt[0], nxt[1],
                              f"Head {'north' if step[0] else 'east'} "
                              f"for {leg_len:.0f} m"))
            idx += 1
            cur = nxt
        steps.append(Step(idx, MANEUVER_CODES["ARRIVE"], cur[0], cur[1],
                          "Destination reached"))

        poly = encode_polyline(pts)
        lats = [p[0] for p in pts]
        lons = [p[1] for p in pts]
        route = Route(
            route_id=1,
            points=pts,
            polyline=poly,
            distance_m=int(sum(haversine_m(pts[i - 1], pts[i])
                               for i in range(1, len(pts)))),
            duration_s=0,
            steps=steps,
            south=min(lats), west=min(lons), north=max(lats), east=max(lons),
            geometry_only=True,
        )
        route.duration_s = int(route.length_m() / 10.0)
        return route

    def basemap(self, route: Route) -> Optional[tuple[bytes, int, int]]:
        if self._basemap is None:
            self._basemap = self._render_basemap(route)
        return self._basemap

    def _render_basemap(self, route: Route):
        try:
            from PIL import Image, ImageDraw  # type: ignore
        except ImportError:
            return None

        s = self.BASEMAP_SCALE
        w = h = 468 * s
        # Crisp light-mode map aesthetic matching the motorcycle mini-navigator.
        im = Image.new("RGB", (w, h), (237, 240, 246))
        d = ImageDraw.Draw(im)

        # Subtle pale-green park blocks and a soft blue river/water band.
        d.polygon([(36 * s, 44 * s), (156 * s, 28 * s), (172 * s, 118 * s),
                   (48 * s, 134 * s)], fill=(218, 236, 214))
        d.polygon([(296 * s, 252 * s), (424 * s, 238 * s), (442 * s, 344 * s),
                   (308 * s, 356 * s)], fill=(218, 236, 214))
        d.polygon([(0, 392 * s), (140 * s, 376 * s), (288 * s, 412 * s),
                   (w, 384 * s), (w, h), (0, h)], fill=(204, 226, 248))

        # The map is padded around the route so the watch can centre the
        # driver on it.
        south, west, north, east = pad_bounds(
            min(p[0] for p in route.points), min(p[1] for p in route.points),
            max(p[0] for p in route.points), max(p[1] for p in route.points),
            0.3)
        self.map_bounds = (south, west, north, east)

        # Secondary residential grid (casing then crisp near-white fill).
        for i in range(-1, 16):
            x = i * 32 * s
            d.line([(x, 0), (x - 44 * s, h)], fill=(212, 221, 235), width=6 * s)
        for j in range(-1, 16):
            y = j * 32 * s
            d.line([(0, y), (w, y + 32 * s)], fill=(212, 221, 235), width=6 * s)
        for i in range(-1, 16):
            x = i * 32 * s
            d.line([(x, 0), (x - 44 * s, h)], fill=(248, 250, 252), width=4 * s)
        for j in range(-1, 16):
            y = j * 32 * s
            d.line([(0, y), (w, y + 32 * s)], fill=(248, 250, 252), width=4 * s)

        # Primary streets (soft gray-blue casing then pure white road fill).
        # The route is deliberately NOT baked in: this provider advertises
        # ROUTE_GEOMETRY_ONLY, so the watch draws the bold royal-blue route
        # and white corner chevrons itself from the polyline.
        for i in range(-2, 12):
            x = i * 64 * s
            d.line([(x, 0), (x - 60 * s, h)], fill=(198, 209, 226), width=11 * s)
        for j in range(-2, 12):
            y = j * 64 * s
            d.line([(0, y), (w, y + 40 * s)], fill=(198, 209, 226), width=11 * s)
        for i in range(-2, 12):
            x = i * 64 * s
            d.line([(x, 0), (x - 60 * s, h)], fill=(255, 255, 255), width=7 * s)
        for j in range(-2, 12):
            y = j * 64 * s
            d.line([(0, y), (w, y + 40 * s)], fill=(255, 255, 255), width=7 * s)

        def to_px(lat: float, lon: float) -> tuple[int, int]:
            x = int((lon - west) / (east - west) * (w - 1))
            y = int((north - lat) / (north - south) * (h - 1))
            return x, y

        sx, sy = to_px(route.points[0][0], route.points[0][1])
        ex, ey = to_px(route.points[-1][0], route.points[-1][1])
        d.ellipse([sx - 8 * s, sy - 8 * s, sx + 8 * s, sy + 8 * s],
                  fill=(255, 255, 255), outline=(22, 163, 74), width=3 * s)
        d.ellipse([ex - 8 * s, ey - 8 * s, ex + 8 * s, ey + 8 * s],
                  fill=(220, 38, 38), outline=(255, 255, 255), width=3 * s)

        buf = io.BytesIO()
        im.save(buf, "JPEG", quality=82)
        return buf.getvalue(), w, h


class GoogleProvider(Provider):
    """The real Routes API + Static Maps API."""

    name = "google"

    ROUTES_URL = "https://routes.googleapis.com/directions/v2:computeRoutes"
    STATIC_URL = "https://maps.googleapis.com/maps/api/staticmap"
    FIELD_MASK = ",".join([
        "routes.distanceMeters",
        "routes.duration",
        "routes.polyline.encodedPolyline",
        "routes.viewport",
        "routes.legs.steps.navigationInstruction",
        "routes.legs.steps.startLocation",
        "routes.legs.steps.endLocation",
        "routes.legs.steps.distanceMeters",
    ])

    def __init__(self, api_key: str):
        self.api_key = api_key
        self.map_bounds = None

    def _post_json(self, url: str, body: dict) -> dict:
        data = json.dumps(body).encode()
        req = urllib.request.Request(url, data=data, method="POST")
        req.add_header("Content-Type", "application/json")
        req.add_header("X-Goog-Api-Key", self.api_key)
        req.add_header("X-Goog-FieldMask", self.FIELD_MASK)
        with urllib.request.urlopen(req, timeout=30) as resp:
            return json.loads(resp.read().decode())

    def route(self, origin, destination) -> Route:
        body = {
            "origin": {"location": {"latitude": origin[0], "longitude": origin[1]}},
            "destination": {"location": {"latitude": destination[0],
                                         "longitude": destination[1]}},
            "travelMode": "DRIVE",
            "routingPreference": "TRAFFIC_AWARE",
            "polylineQuality": "HIGH_QUALITY",
            "polylineEncoding": "ENCODED_POLYLINE",
            "languageCode": "en-US",
            "units": "METRIC",
        }
        data = self._post_json(self.ROUTES_URL, body)
        if "routes" not in data or not data["routes"]:
            raise RuntimeError(f"Routes API returned no route: {json.dumps(data)[:400]}")

        r = data["routes"][0]
        poly = r["polyline"]["encodedPolyline"]
        pts = decode_polyline(poly)

        steps: list[Step] = []
        idx = 0
        for leg in r.get("legs", []):
            for st in leg.get("steps", []):
                nav = st.get("navigationInstruction", {})
                man_name = nav.get("maneuver", "") or ""
                if man_name and man_name.startswith("TURN_"):
                    man_name = "TURN_" + man_name.split("TURN_", 1)[1]
                code = MANEUVER_CODES.get(man_name, 0x00)
                loc = nav.get("maneuver", {}) or {}
                ll = st.get("startLocation", {}).get("latLng", {})
                lat = ll.get("latitude", 0.0)
                lon = ll.get("longitude", 0.0)
                text = nav.get("instructions", "") or man_name
                steps.append(Step(idx, code, lat, lon, text))
                idx += 1

        vp = r.get("viewport") or r.get("bounds") or {}
        low = vp.get("low", vp.get("southWest", {})).get("latLng", {})
        high = vp.get("high", vp.get("northEast", {})).get("latLng", {})
        south = low.get("latitude", min(p[0] for p in pts))
        west = low.get("longitude", min(p[1] for p in pts))
        north = high.get("latitude", max(p[0] for p in pts))
        east = high.get("longitude", max(p[1] for p in pts))

        duration = 0
        dur = r.get("duration", "0s")
        try:
            duration = int(dur.rstrip("s"))
        except ValueError:
            duration = 0

        return Route(
            route_id=1,
            points=pts,
            polyline=poly,
            distance_m=int(r.get("distanceMeters", 0)),
            duration_s=duration,
            steps=steps,
            south=south, west=west, north=north, east=east,
            geometry_only=False,
        )

    def basemap(self, route: Route) -> Optional[tuple[bytes, int, int]]:
        # The map is padded around the route so the watch can centre the
        # driver on it.
        south, west, north, east = pad_bounds(route.south, route.west,
                                              route.north, route.east, 0.3)
        self.map_bounds = (south, west, north, east)
        params = {
            "size": "468x468",
            # scale=2 returns a 936x936 image for the same geographic bounds,
            # so the watch has pixels to pan inside when it follows the user.
            "scale": "2",
            "format": "jpeg",
            "maptype": "roadmap",
            "path": "weight:6|color:0x1D63ED|opacity:1.0|enc:" + route.polyline,
            "visible": f"{south},{west}|{north},{east}",
            "key": self.api_key,
        }
        url = self.STATIC_URL + "?" + urllib.parse.urlencode(params, safe="|:,")
        req = urllib.request.Request(url, headers={"User-Agent": "trip-path-sim/1"})
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                data = resp.read()
        except urllib.error.HTTPError as exc:
            # A rejected key, an over-quota account or an unsupported size all
            # land here. The phone degrades to geometry-only navigation rather
            # than failing the session.
            print(f"[phone] Static Maps failed ({exc}); continuing without a "
                  f"basemap", file=sys.stderr, flush=True)
            return None
        except urllib.error.URLError as exc:
            print(f"[phone] Static Maps unreachable ({exc}); continuing without "
                  f"a basemap", file=sys.stderr, flush=True)
            return None
        if not data.startswith(b"\xff\xd8"):
            raise RuntimeError("Static Maps API did not return a JPEG")
        return data, 468 * self.BASEMAP_SCALE, 468 * self.BASEMAP_SCALE


def decode_polyline(text: str) -> list[tuple[float, float]]:
    """Reference decoder, used to verify the encoder round-trips."""
    out: list[tuple[float, float]] = []
    i = 0
    lat = 0
    lon = 0
    n = len(text)
    while i < n:
        vals = []
        for _ in range(2):
            shift = 0
            value = 0
            while i < n:
                c = ord(text[i]) - 63
                i += 1
                value |= (c & 0x1F) << shift
                shift += 5
                if not (c & 0x20):
                    break
            vals.append(~(value >> 1) if value & 1 else (value >> 1))
        lat += vals[0]
        lon += vals[1]
        out.append((lat / 1e5, lon / 1e5))
    return out


# --- the phone --------------------------------------------------------------


class LinkClosed(Exception):
    """Raised when the watch hangs up."""


class Phone:
    """The phone half of TPATH/1, over a TCP socket."""

    def __init__(self, provider: Provider, host: str = "127.0.0.1", port: int = 5555,
                 speed_mps: float = 10.0, off_route_after_ms: int = 0,
                 off_route_offset_m: float = 120.0, verbose: bool = True):
        self.provider = provider
        self.host = host
        self.port = port
        self.speed_mps = speed_mps
        self.off_route_after_ms = off_route_after_ms
        self.off_route_offset_m = off_route_offset_m
        self.verbose = verbose

        self.seq = 1
        self.sock: Optional[socket.socket] = None
        self.route: Optional[Route] = None
        self.basemap: Optional[tuple[bytes, int, int]] = None
        self.unacked: dict[int, bytes] = {}
        self.max_unacked = 8
        self.started = time.monotonic()
        self.credit = 8

    # -- logging ---------------------------------------------------------
    def log(self, msg: str) -> None:
        if self.verbose:
            print(f"[phone] {msg}", flush=True)

    # -- framing ---------------------------------------------------------
    def frame(self, mtype: int, payload: bytes = b"", flags: int = 0) -> bytes:
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFFFF
        head = struct.pack("<BBBBHH", MAGIC, VERSION, mtype, flags, seq, len(payload))
        return head + payload

    def send_raw(self, data: bytes) -> None:
        if self.sock is None:
            return
        try:
            self.sock.sendall(data)
        except (BrokenPipeError, ConnectionResetError, OSError) as exc:
            self.log(f"link lost: {exc}")
            self.sock = None
            raise LinkClosed() from exc

    def send_frame(self, mtype: int, payload: bytes = b"", flags: int = 0,
                   track: bool = False) -> None:
        data = self.frame(mtype, payload, flags)
        if track:
            self.unacked[self.seq - 1] = data
        self.send_raw(data)

    # -- message builders ------------------------------------------------
    def send_hello(self) -> None:
        name = b"wayfinder-sim"
        payload = struct.pack("<BBHIHB", VERSION, 0x0F, 0x0100, 0x1F, MAX_FRAME,
                               len(name)) + name
        self.send_frame(MSG_HELLO, payload, FLAG_ACK_REQUIRED, track=True)
        self.log("HELLO sent")

    def send_route(self, route: Route) -> None:
        flags = ROUTE_HAS_STEPS
        if route.geometry_only:
            flags |= ROUTE_GEOMETRY_ONLY
        if route.no_basemap:
            flags |= ROUTE_NO_BASEMAP
        payload = struct.pack(
            "<IHHIIHiiiiBB",
            route.route_id,
            len(route.polyline),
            len(route.points),
            route.distance_m,
            route.duration_s,
            len(route.steps),
            int(route.south * 1e7),
            int(route.west * 1e7),
            int(route.north * 1e7),
            int(route.east * 1e7),
            15,
            flags,
        )
        self.send_frame(MSG_ROUTE_META, payload, FLAG_ACK_REQUIRED | FLAG_FRAGMENT,
                        track=True)
        poly = route.polyline.encode()
        chunks = [poly[i:i + MAX_CHUNK] for i in range(0, len(poly), MAX_CHUNK)] or [b""]
        for i, chunk in enumerate(chunks):
            self.send_frame(MSG_POLYLINE_CHUNK,
                            struct.pack("<HH", i, len(chunks)) + chunk,
                            FLAG_FRAGMENT)
        self.log(f"route sent: {len(route.points)} points, {len(chunks)} chunk(s), "
                 f"{route.distance_m} m, flags=0x{flags:02X}")

    def send_steps(self, route: Route) -> None:
        for s in route.steps:
            text = s.text.encode("utf-8")[:120]
            payload = struct.pack("<HBBiiB", s.index, s.maneuver,
                                  STEP_HAS_TEXT if text else 0,
                                  int(s.lat * 1e7), int(s.lon * 1e7),
                                  len(text)) + text
            self.send_frame(MSG_STEP, payload)
        self.log(f"{len(route.steps)} steps sent")

    def send_basemap(self, jpeg: bytes, width: int, height: int) -> None:
        crc = crc16_ccitt_false(jpeg)
        south, west, north, east = getattr(self.provider, "map_bounds", None) or (
            self.route.south, self.route.west, self.route.north, self.route.east)
        payload = struct.pack("<IIHHHBBiiii", 0xBEEF, len(jpeg), width, height,
                               crc, 15, 1,
                               int(south * 1e7),
                               int(west * 1e7),
                               int(north * 1e7),
                               int(east * 1e7))
        self.send_frame(MSG_BASEMAP_BEGIN, payload,
                        FLAG_ACK_REQUIRED | FLAG_FRAGMENT, track=True)
        chunks = [jpeg[i:i + MAX_CHUNK] for i in range(0, len(jpeg), MAX_CHUNK)]
        for i, chunk in enumerate(chunks):
            self.send_frame(MSG_BASEMAP_CHUNK,
                            struct.pack("<HH", i, len(chunks)) + chunk,
                            FLAG_FRAGMENT)
        self.send_frame(MSG_BASEMAP_END, struct.pack("<IH", 0xBEEF, crc))
        self.log(f"basemap sent: {len(jpeg)} bytes in {len(chunks)} chunk(s)")

    def send_fix(self, lat: float, lon: float, speed_cms: int, bearing: float,
                 accuracy_cm: int = 800) -> None:
        payload = struct.pack("<iiHHHIBB", int(lat * 1e7), int(lon * 1e7),
                              speed_cms, int(bearing * 10) % 3600, accuracy_cm,
                              int(time.time()), 9,
                              FIX_VALID | FIX_HAS_BEARING | FIX_IS_MOVING)
        self.send_frame(MSG_FIX, payload)

    # -- inbound ---------------------------------------------------------
    def on_frame(self, mtype: int, flags: int, seq: int, payload: bytes) -> None:
        if mtype == MSG_ACK:
            if len(payload) >= 7:
                ack_seq, bitmap, nack_count = struct.unpack_from("<HIB", payload, 0)
                self.credit = max(1, self.max_unacked)
                # Drop everything at or below the cumulative ack, plus any
                # sequence the bitmap reports as received.
                for s in list(self.unacked):
                    if s <= ack_seq:
                        del self.unacked[s]
                    elif ((s - ack_seq - 1) < 32 and
                          (bitmap & (1 << (s - ack_seq - 1)))):
                        del self.unacked[s]
        elif mtype == MSG_HELLO_ACK:
            accepted = payload[1] if len(payload) > 1 else 0
            reason = payload[2] if len(payload) > 2 else 0
            mtu = struct.unpack_from("<H", payload, 7)[0] if len(payload) >= 9 else 0
            self.log(f"HELLO_ACK accepted={accepted} reason={reason} "
                     f"att_mtu={mtu}")
        elif mtype == MSG_ROUTE_READY:
            self.log("watch decoded the route")
        elif mtype == MSG_BASEMAP_READY:
            ok = payload[6] if len(payload) > 6 else 0
            self.log(f"watch decoded the basemap (crc_ok={ok})")
        elif mtype == MSG_ERROR:
            code = struct.unpack_from("<H", payload, 0)[0] if len(payload) >= 2 else 0
            names = {0x0005: "CRC", 0x0006: "NO_MEMORY", 0x0007: "JPEG_DECODE",
                     0x0008: "POLYLINE", 0x0009: "SEQUENCE", 0x000A: "TIMEOUT"}
            self.log(f"watch reported error {names.get(code, code)}")
        elif mtype == MSG_REQUEST:
            code = payload[0] if payload else 0
            self.log(f"watch request code={code}")
            if code == REQ_REROUTE:
                self.push_route(reroute=True)
        elif mtype == MSG_PING:
            token = struct.unpack_from("<I", payload, 0)[0] if len(payload) >= 4 else 0
            self.send_frame(MSG_PONG, struct.pack("<I", token))
        elif mtype == MSG_STATE:
            if len(payload) >= 12:
                st = payload[0]
                names = {0: "BOOT", 1: "IDLE", 2: "CONNECTING", 3: "HANDSHAKE",
                         4: "ROUTE_READY", 5: "BASEMAP_LOADING", 6: "NAVIGATING",
                         7: "DEGRADED", 8: "SLEEPING", 9: "ERROR"}
                self.log(f"watch state = {names.get(st, st)}")

    def reader(self) -> None:
        buf = b""
        assert self.sock is not None
        while True:
            try:
                data = self.sock.recv(4096)
            except OSError:
                return
            if not data:
                return
            buf += data
            while len(buf) >= HEADER:
                magic, ver, mtype, flags, seq, length = struct.unpack_from(
                    "<BBBBHH", buf, 0)
                if magic != MAGIC:
                    buf = buf[1:]
                    continue
                if len(buf) < HEADER + length:
                    break
                payload = buf[HEADER:HEADER + length]
                buf = buf[HEADER + length:]
                try:
                    self.on_frame(mtype, flags, seq, payload)
                except Exception as exc:  # keep the session alive
                    self.log(f"error handling frame: {exc}")

    # -- session ---------------------------------------------------------
    def push_route(self, reroute: bool = False) -> None:
        origin = (38.5, -122.2)
        destination = (38.52, -122.18)
        self.route = self.provider.route(origin, destination)
        if reroute:
            self.route.route_id += 1

        # Fetch the basemap BEFORE announcing the route: the route flags tell
        # the watch whether a basemap is coming, and the watch must never sit
        # in BASEMAP_LOADING waiting for one that will not arrive.
        bm = self.provider.basemap(self.route)
        self.route.no_basemap = bm is None
        if bm is None:
            # No basemap at all means the watch has to draw the route itself.
            self.route.geometry_only = True

        self.send_route(self.route)
        self.send_steps(self.route)
        if bm:
            self.send_basemap(*bm)
        else:
            self.log("no basemap available: the watch will draw the route")

    def run(self) -> None:
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind((self.host, self.port))
        srv.listen(1)
        self.log(f"listening on {self.host}:{self.port}")
        print(f"PORT {self.port}", flush=True)
        srv.settimeout(120)
        try:
            conn, addr = srv.accept()
        except socket.timeout:
            self.log("no watch connected within 120 s")
            return
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock = conn
        self.log(f"watch connected from {addr}")

        t = threading.Thread(target=self.reader, daemon=True)
        t.start()

        try:
            self.send_hello()
            time.sleep(0.2)
            # Tell the watch how it should behave.
            self.send_frame(MSG_SET_OPTIONS,
                            struct.pack("<HHHH", 0x001F, 60, 30, 0))
            self.send_frame(MSG_SET_VIEW, struct.pack("<BBBB", 2, 15, 12, 0))
            self.push_route()

            # Drive the watch along the route at a fixed speed, 1 Hz.
            along = 0.0
            tick = 0
            ping_tick = 0
            while True:
                time.sleep(1.0)
                tick += 1
                ping_tick += 1
                if not self.route:
                    continue
                along += self.speed_mps
                total = self.route.length_m()
                if along > total:
                    along = total
                (lat, lon), brg = self.route.point_at(along)

                # Optionally drift off the route so the degraded path is
                # exercised.
                if (self.off_route_after_ms and
                        tick * 1000 >= self.off_route_after_ms):
                    lat += self.off_route_offset_m / 111320.0

                self.send_fix(lat, lon, int(self.speed_mps * 100), brg)

                # Liveness probe; the watch answers PONG.
                if ping_tick % 5 == 0:
                    self.send_frame(MSG_PING, struct.pack("<I", 0xC0FFEE00))

                # Retransmit anything the watch has not acknowledged.
                if self.unacked:
                    for s, data in list(self.unacked.items()):
                        self.send_raw(data)
                        self.log(f"retransmitted seq {s}")
        except LinkClosed:
            self.log("watch disconnected")
        finally:
            try:
                if self.sock:
                    self.sock.close()
            except OSError:
                pass
            self.sock = None
            srv.close()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=5555)
    ap.add_argument("--provider", choices=["synthetic", "google"], default="synthetic")
    ap.add_argument("--api-key", default=os.environ.get("GOOGLE_MAPS_API_KEY", ""))
    ap.add_argument("--speed-mps", type=float, default=10.0)
    ap.add_argument("--off-route-after-ms", type=int, default=0)
    ap.add_argument("--off-route-offset-m", type=float, default=120.0)
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    if args.provider == "google":
        if not args.api_key:
            print("fake_phone: --provider google needs --api-key or "
                  "GOOGLE_MAPS_API_KEY", file=sys.stderr)
            return 2
        provider = GoogleProvider(args.api_key)
    else:
        provider = SyntheticProvider()

    phone = Phone(provider, args.host, args.port, args.speed_mps,
                  args.off_route_after_ms, args.off_route_offset_m,
                  verbose=not args.quiet)
    try:
        phone.run()
    except KeyboardInterrupt:
        print("\n[phone] stopped", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
