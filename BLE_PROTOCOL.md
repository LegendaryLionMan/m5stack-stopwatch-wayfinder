# TPATH/1 — BLE Protocol Specification

**Trip-path navigation link: Android companion app ↔ M5Stack StopWatch (ESP32-S3R8)**

| | |
|---|---|
| Protocol version | `1` (`TPATH_PROTO_VERSION`) |
| Transport | BLE GATT (phone = GATT central, watch = GATT peripheral) |
| Byte order | Little-endian for all multi-byte integers |
| Text | UTF-8, length-prefixed, never NUL-terminated |
| Normative header | [`include/trip_path_protocol.h`](include/trip_path_protocol.h) |
| Test vectors | [`testvectors/vectors.txt`](testvectors/vectors.txt) (24 vectors, machine-checked) |

> **This document and the header are one artefact.** Every size, code and offset below is asserted at compile time by the header's `TPATH_STATIC_ASSERT` block and re-validated by `tools/gen_test_vectors.py --check`. If the two ever disagree, the build fails — do not patch one without the other.

---

## 1. Scope and design goals

TPATH/1 carries a live navigation session from the phone to the watch:

1. **Route geometry** — the encoded polyline of the active route.
2. **Turn-by-turn steps** — maneuver codes and instruction text.
3. **Position fixes** — the phone's GPS, at 1 Hz.
4. **A basemap image** — a rendered map frame, refreshed occasionally.

Design goals, in priority order:

| Goal | Consequence |
|---|---|
| The watch must render **without any network** | All Google API calls happen on the phone; the watch never holds an API key |
| Payload must fit a **~30 KB/s** BLE link | The basemap is the only large object; the live channel is tens of bytes |
| Rendering must be **60 fps on the AMOLED** | The basemap is a static layer; only the marker and HUD are invalidated per frame |
| A dropped link must **not corrupt state** | Cumulative ACKs, CRC per object, explicit `STATUS` for resume |

### 1.1 What this protocol deliberately does *not* do

- **No image streaming at interactive rates.** A full 468×468 JPEG at ~30 KB/s takes ≈1 s. The basemap is therefore a *layer*, refreshed on a timer or on demand; the live layer is vector.
- **No Google-specific enums on the wire.** The watch never sees a `Maneuver` value from Google. The phone maps Google's maneuver types onto the TPATH table in §5.4 so the firmware stays independent of Google's numbering.
- **No API keys, tokens or account identifiers.** Ever. The watch is a dumb display with geometry.

---

## 2. GATT layout

One service, four characteristics.

```
Service  9C7A0001-1E4D-4B8A-9F35-6C0E2A8D5B71   "TPATH"
├─ CTRL   9C7A0002-…   Write, Write Without Response   phone → watch
├─ DATA   9C7A0003-…   Write, Write Without Response   phone → watch
├─ EVENT  9C7A0004-…   Notify, Write                   watch → phone
└─ STATUS 9C7A0005-…   Read, Notify                    watch → phone
```

**Why CTRL and DATA are separate.** CTRL carries small, idempotent, session-level commands (hello, view mode, options, ping) that must not be blocked behind a 40 KB basemap transfer. DATA carries the bulk stream and is subject to the credit window. Splitting them means a route refresh can proceed while a basemap is still in flight.

**Why STATUS is separate and readable.** On reconnect the phone reads STATUS to learn whether the watch still holds a valid route and basemap. If it does, the phone skips resending 40 KB of JPEG. This is the single biggest battery and latency win in the protocol.

### 2.1 Connection parameters

The watch is the peripheral; the phone is the central, so the phone drives the connection.

| Parameter | Value | Rationale |
|---|---|---|
| ATT MTU | 517 | Largest value that still fits one DLE link-layer packet without fragmentation |
| Data length | 251 bytes | ESP32-S3 DLE maximum |
| PHY | 2M PHY | Doubles the air rate; fall back to 1M if the phone refuses |
| Connection interval | 15–30 ms | A latency/power knob, not a throughput knob — pack more packets per event instead |

**Request MTU 517, DLE 251 and 2M PHY *after* the connection is established**, not at connect time: these are negotiated, and a phone that ignores the request must still be able to talk to the watch. This mirrors the tuning Meshtastic applies on ESP32-S3.

Expected throughput is **~30 KB/s with an iOS central and ~60 KB/s with an Android central** (measured on ESP32-S3 with DLE enabled). **Design for 20 KB/s.**

> Because the phone is the central, it owns the connection parameters. A watch-side request for a shorter interval can be ignored by the OS; treat connection interval as advisory and design the protocol so that a 200 ms interval is still usable. That is why the live channel is tiny.

### 2.2 Maximum frame size

| Limit | Value |
|---|---|
| Max whole frame (header + payload) | **512 bytes** |
| Max payload | 504 bytes |
| Max object chunk payload | 500 bytes |

512 is deliberately below the 514-byte ATT payload that a 517-byte MTU allows. The 2-byte margin absorbs characteristic-level overhead and keeps the common case comfortably inside one link-layer packet.

---

## 3. Frame format

Every frame on CTRL, DATA and EVENT uses the same 8-byte header.

```
offset  size  field     description
──────  ────  ────────  ─────────────────────────────────────────────
0       1     magic     0xA5 — constant
1       1     version   0x01 — TPATH_PROTO_VERSION
2       1     type      message type (§5)
3       1     flags     bit0 ACK_REQUIRED
                       bit1 FRAGMENT
                       bit2 URGENT
4       2     seq       sequence number, wraps at 0xFFFF
6       2     length    payload byte count, ≤ 504
8       …     payload   message-specific
```

```
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|A5| ver| type|flags|            seq            |     length    |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
```

### 3.1 Flags

| Flag | Meaning |
|---|---|
| `ACK_REQUIRED` (0x01) | The sender wants an ACK frame back. Set on every DATA frame. |
| `FRAGMENT` (0x02) | This frame is part of a multi-frame object (polyline, basemap). |
| `URGENT` (0x04) | Bypass the credit window — reserved for a cancel or an urgent state change. |

### 3.2 Sequence numbers

Two **independent** sequence spaces:

- `P` — phone → watch. Increments per frame sent on CTRL and DATA.
- `W` — watch → phone. Increments per frame notified on EVENT.

Both wrap at 0xFFFF. A receiver compares sequence numbers with wrap-aware arithmetic (`(int16_t)(a - b) > 0`).

### 3.3 Message type allocation

| Range | Direction | Transport |
|---|---|---|
| `0x01`–`0x7F` | phone → watch | CTRL or DATA |
| `0x80`–`0xFF` | watch → phone | EVENT |

The split is a hard invariant: **a receiver MUST reject a frame whose type falls outside its permitted direction**, and report `TPATH_ERR_UNKNOWN_TYPE`.

---

## 4. Object transfer

Two payloads exceed one frame: the route polyline (hundreds of bytes to a few KB) and the basemap JPEG (25–45 KB).

Both use the same three-step pattern:

```
  ROUTE_META        announce: id, lengths, counts, bounds
  POLYLINE_CHUNK ×N the payload, in order
                    (the receiver reassembles and validates)
```

```
  BASEMAP_BEGIN     announce: map_id, length, dimensions, CRC-16, bounds
  BASEMAP_CHUNK ×N  the JPEG body, in order
  BASEMAP_END       close: map_id + repeated CRC-16
```

### 4.1 Chunk frame layout

```
offset  size  field
──────  ────  ──────────
0       2     chunk_index   0-based
2       2     chunk_count   total chunks in this object
4       …     bytes         object data
```

`chunk_count` is announced in every chunk, so the receiver knows the expected total from the first frame and can detect a truncated object immediately.

### 4.2 Integrity

| Object | Check |
|---|---|
| Polyline | Length must equal `polyline_len` from `ROUTE_META`; the decoded point count must be plausible |
| Basemap | Length must equal `jpeg_len`; **CRC-16/CCITT-FALSE** over the whole JPEG must equal the value in `BASEMAP_BEGIN` and `BASEMAP_END` |

**CRC-16/CCITT-FALSE**: polynomial `0x1021`, initial value `0xFFFF`, no reflection, no final XOR. Check value for the ASCII string `123456789` is `0x29B1`. The reference implementation is `tpath_crc16()` in the header.

On CRC failure the receiver discards the object, replies `TPATH_ERR_CRC`, and does **not** replace the currently displayed basemap. A corrupt map must never replace a good one.

---

## 5. Message catalogue

Payload layouts below are normative. All multi-byte integers are little-endian.

### 5.1 Session control — phone → watch (CTRL)

#### `HELLO` — `0x01`

The first frame after connect. Always carries `ACK_REQUIRED`.

```
size  field
1    proto_version     0x01
1    phone_caps        bit0 STATIC_MAPS, bit1 ROUTES_API, bit2 OSRM_FALLBACK, bit3 MAPS_SDK
2    phone_app_version
4    watch_caps        bit0 PSRAM_8MB, bit1 JPEG_DECODE, bit2 RGB565, bit3 ROUTE_GEOM, bit4 STEP_ICONS
2    max_frame_bytes   sender's maximum whole-frame size
1    name_len
…    name              UTF-8, optional device label
```

#### `SET_VIEW` — `0x02`

```
size  field
1    mode          0 NORTH_UP · 1 HEADING_UP · 2 FOLLOW
1    zoom          0..22, informational
1    padding_pct   0..40, margin around the route as a percentage
1    reserved      0
```

#### `ROUTE_CLEAR` — `0x03`

Empty payload. Drops the route geometry, the cached basemap, and all steps.

#### `PING` — `0x04`

```
size  field
4    token
```

#### `SET_OPTIONS` — `0x05`

```
size  field
2    flags        bit0 METRIC, bit1 VOICE, bit2 AUTO_REFRESH, bit3 HAPTIC, bit4 OFFROUTE_ALERT
2    offroute_m   metres off-route that triggers an alert
2    refresh_s    basemap refresh period, seconds
2    reserved     0
```

### 5.2 Navigation data — phone → watch (DATA)

#### `ROUTE_META` — `0x10`

Announces a route. Always carries `ACK_REQUIRED | FRAGMENT`.

```
size  field
4    route_id             opaque, changes on every new route
2    polyline_len         bytes of ASCII encoded polyline that follow
2    point_count          decoded point count, informational
4    total_distance_m
4    total_duration_s
2    step_count
4    south_e7             ┐
4    west_e7              │ viewport bounds, degrees × 1e7
4    north_e7             │ (from routes.viewport)
4    east_e7              ┘
1    zoom_hint
1    flags                bit0 HAS_STEPS, bit1 TRAFFIC_AWARE,
                         bit2 GEOMETRY_ONLY, bit3 NO_BASEMAP
```

> **Bounds are mandatory.** They are the projection contract: the watch converts every fix and every polyline vertex to screen pixels using these bounds and the basemap dimensions. Without them the watch cannot place the marker.

**Route flags**

| Flag | Bit | Meaning |
| --- | --- | --- |
| `HAS_STEPS` | 0x01 | Turn-by-turn steps follow the polyline. |
| `TRAFFIC_AWARE` | 0x02 | The route was computed with live traffic. |
| `GEOMETRY_ONLY` | 0x04 | The basemap does **not** contain the route. The watch draws the route itself from the polyline. Set by a provider that cannot bake a path into the image, and whenever no basemap is sent. |
| `NO_BASEMAP` | 0x08 | No basemap will follow this route at all. The watch navigates from the route geometry alone and must not wait for a basemap that will never arrive. |

`GEOMETRY_ONLY` and `NO_BASEMAP` are independent: a route may come with a
basemap that does not have the route drawn on it (the watch draws it), a
route may come with a basemap that *does* have the route drawn on it (Google
bakes the path into the Static Maps image, so the flag is clear), or a route
may come with no basemap at all.

#### `POLYLINE_CHUNK` — `0x11`

Header per §4.1, then ASCII characters of the encoded polyline. The encoding is Google's polyline algorithm (precision 1e5) — the same string the Routes API returns in `routes.polyline.encodedPolyline`.

#### `STEP` — `0x12`

```
size  field
2    step_index
1    maneuver        TPATH maneuver code (§5.4)
1    flags           bit0 HAS_TEXT
4    lat_e7          location of the maneuver, degrees × 1e7
4    lon_e7
1    text_len
…    text            UTF-8 instruction, ≤ 120 bytes
```

> **The phone sends the maneuver's location, not a distance.** The watch snaps
> each maneuver onto the route polyline with the same projection maths it uses
> for the position marker, and derives its along-route distance locally. That
> keeps every piece of geometry on one side of the link, so the phone never
> needs a map projection and the two sides can never disagree about where a
> turn is.

#### `FIX` — `0x13`

The live channel. 20 bytes, sent at 1 Hz.

```
size  field
4    lat_e7            degrees × 1e7, signed
4    lon_e7            degrees × 1e7, signed
2    speed_cms         cm/s
2    bearing_deg_x10   degrees × 10, 0..3599
2    accuracy_cm       horizontal accuracy
4    unix_time         seconds since epoch, UTC
1    satellites
1    flags             bit0 VALID, bit1 HAS_BEARING, bit2 IS_MOVING
```

> `FIX` is **not** acknowledged individually. It is idempotent and superseded 1 s later; acknowledging it would triple the traffic for no benefit. It rides in the same credit window as the rest of the DATA stream.

#### `BASEMAP_BEGIN` — `0x14`

```
size  field
4    map_id
4    jpeg_len          total JPEG byte count
2    width             pixel width of the decoded image
2    height
2    crc16             CRC-16/CCITT-FALSE over the whole JPEG
1    zoom
1    format            1 = JPEG
4    south_e7          ┐
4    west_e7           │ geographic bounds covered by the image
4    north_e7          │
4    east_e7           ┘
```

#### `BASEMAP_CHUNK` — `0x15`

Header per §4.1, then raw JPEG bytes.

#### `BASEMAP_END` — `0x16`

```
size  field
4    map_id
2    crc16             repeat of the BASEMAP_BEGIN value
```

#### `HAZARD` — `0x17`

One hazard ahead of the driver. Sent only when it changes, without
`ACK_REQUIRED`; `kind == TPATH_HAZARD_NONE` clears it, so the watch never has
to time it out. The phone owns the decision, the watch only displays it.

```
size  field
1    kind              0x00 none · 0x01 speed camera
1    speed_limit_kmh   0 when the source has no limit
2    distance_m        along the route, 0 when unknown
4    lat_e7            degrees × 1e7
4    lon_e7            degrees × 1e7
```

The payload is exactly `TPATH_HAZARD_SIZE` (12) bytes. A frame with a short
payload is refused, like every other typed frame.

### 5.3 Watch → phone (EVENT)

#### `HELLO_ACK` — `0x80`

```
size  field
1    proto_version     echo of the phone's value
1    accepted          1 accepted, 0 rejected
1    reason            0 OK · 1 BAD_VERSION · 2 NO_PSRAM · 3 NO_JPEG · 4 BUSY
4    watch_caps
2    att_mtu           negotiated ATT MTU
2    credit_window     max unacked DATA frames in flight (default 8)
2    watch_app_version
2    free_psram_kb
```

If `accepted == 0`, the phone must stop and report the reason. The session does not proceed.

#### `ROUTE_READY` — `0x81`

```
size  field
4    route_id          echoes ROUTE_META
2    decoded_points
2    decode_ms
```

#### `BASEMAP_READY` — `0x82`

```
size  field
4    map_id
2    decode_ms
1    crc_ok            1 = verified
1    reserved
```

The watch sends this **only after the basemap has been decoded into pixels**.
A transfer that passes the CRC but does not decode is not a usable map, so it
does not produce `BASEMAP_READY`: the watch answers `ERROR` with
`TPATH_ERR_JPEG_DECODE` (`0x0007`) instead and keeps its previous map. The
same goes for a transfer that fails the CRC (`TPATH_ERR_CRC`, `0x0006`) or
arrives incomplete.

The phone can therefore treat `BASEMAP_READY` as "the map is on screen", not
as "the bytes arrived intact".

#### `ACK` — `0x83`

```
size  field
2    ack_seq      highest sequence received with no gap before it
4    bitmap       bit i set ⇒ sequence (ack_seq + 1 + i) was also received
1    nack_count
…    nack_seq     u16 each, sequences still missing
```

Only the watch acknowledges. Every phone → watch frame has a dedicated reply (`HELLO_ACK`, `ROUTE_READY`, `BASEMAP_READY`, `PONG`), so a generic phone → watch ACK would be redundant.

#### `CREDIT` — `0x84`

```
size  field
2    window       max unacked DATA frames the watch will accept
```

#### `REQUEST` — `0x85`

The watch asks the phone for something.

```
size  field
1    code          1 ROUTE_REFRESH · 2 BASEMAP_REFRESH · 3 REROUTE
                  4 RECENTER · 5 ROUTE_EXPIRED
2    value         context, e.g. requested zoom for RECENTER
```

#### `UI_EVENT` — `0x86`

```
size  field
1    event         1 TAP · 2 LONG_PRESS · 3 BUTTON_A · 4 BUTTON_B · 5 SHAKE
2    x             i16, touch coordinate; −1 when not a touch
2    y             i16
```

#### `STATE` — `0x87`

```
size  field
1    state         TPATH state code (§6)
1    reason
1    battery_pct
1    rssi_dbm      i8
2    free_psram_kb
2    free_dram_kb
4    uptime_s
```

#### `ERROR` — `0x88`

```
size  field
2    code          TPATH error code (§7)
1    detail
1    text_len
…    text          UTF-8, optional
```

#### `PONG` — `0x89`

```
size  field
4    token         echo of the PING token
```

### 5.4 Maneuver codes

The watch renders an icon and, when the phone sent one, a text string. It has no knowledge of Google's maneuver enumeration.

| Code | Name | Code | Name |
|---|---|---|---|
| `0x00` | `UNKNOWN` | `0x0C` | `ROUNDABOUT_EXIT` |
| `0x01` | `DEPART` | `0x0D` | `MERGE` |
| `0x02` | `ARRIVE` | `0x0E` | `FORK_LEFT` |
| `0x03` | `STRAIGHT` | `0x0F` | `FORK_RIGHT` |
| `0x04` | `TURN_LEFT` | `0x10` | `ON_RAMP` |
| `0x05` | `TURN_RIGHT` | `0x11` | `OFF_RAMP` |
| `0x06` | `SLIGHT_LEFT` | `0x12` | `FERRY` |
| `0x07` | `SLIGHT_RIGHT` | `0x13` | `KEEP_LEFT` |
| `0x08` | `SHARP_LEFT` | `0x14` | `KEEP_RIGHT` |
| `0x09` | `SHARP_RIGHT` | `0x15` | `CONTINUE` |
| `0x0A` | `UTURN` | | |
| `0x0B` | `ROUNDABOUT_ENTER` | | |

Unknown codes MUST be rendered as `UNKNOWN` rather than treated as an error.

---

## 6. Watch state machine

```
                    ┌──────────────────────────────┐
                    │                              ▼
  BOOT ──► IDLE ──► CONNECTING ──► HANDSHAKE ──► ROUTE_READY
   │        ▲                          │              │
   │        │                          │              ▼
   │        │                          │       BASEMAP_LOADING
   │        │                          │              │
   │        │                          │              ▼
   │        │                          └────────►  NAVIGATING
   │        │                                         │  ▲
   │        │                                         ▼  │
   │        │                                    DEGRADED
   │        │                                         │
   │        └────────────── SLEEPING ◄───────────────┘
   │                              ▲
   └──────────────────────────────┘

  any state ──► ERROR
```

| Code | State | Meaning |
|---|---|---|
| `0x00` | `BOOT` | Firmware starting, display bring-up not complete |
| `0x01` | `IDLE` | Advertising, no phone connected; BLE and Wi-Fi both off after the idle timeout |
| `0x02` | `CONNECTING` | BLE link up, handshake not yet sent |
| `0x03` | `HANDSHAKE` | `HELLO` received, `HELLO_ACK` sent |
| `0x04` | `ROUTE_READY` | Polyline decoded and projected; no basemap yet, so the dial shows a vector-only path |
| `0x05` | `BASEMAP_LOADING` | JPEG chunks arriving |
| `0x06` | `NAVIGATING` | Basemap displayed, fix fresh, marker on the route |
| `0x07` | `DEGRADED` | No valid fix, or the basemap is older than `refresh_s`, or the fix is more than `offroute_m` from the route. The last good frame stays on screen with a staleness indicator |
| `0x08` | `SLEEPING` | Light sleep with the panel asleep; BLE is off |
| `0x09` | `ERROR` | Unrecoverable; the watch clears the route and returns to `IDLE` |

**`DEGRADED` is a display state, not a failure.** The watch never blanks the map because the GPS dropped. It keeps the last frame, draws the marker greyed, and shows "no fix" plus the fix age.

---

## 7. Error codes

| Code | Name | Typical cause |
|---|---|---|
| `0x0001` | `BAD_MAGIC` | Frame did not start with `0xA5` |
| `0x0002` | `BAD_VERSION` | Protocol version mismatch |
| `0x0003` | `BAD_LENGTH` | Payload length inconsistent with the type |
| `0x0004` | `UNKNOWN_TYPE` | Type code unknown or wrong direction |
| `0x0005` | `CRC` | Basemap CRC mismatch |
| `0x0006` | `NO_MEMORY` | PSRAM allocation failed |
| `0x0007` | `JPEG_DECODE` | TJpgDec could not decode the image |
| `0x0008` | `POLYLINE` | Encoded polyline malformed or wrong length |
| `0x0009` | `SEQUENCE` | Out-of-order frame outside the reorder window |
| `0x000A` | `TIMEOUT` | Object transfer did not complete in time |
| `0x000B` | `STATE` | Message not legal in the current state |
| `0x000C` | `UNSUPPORTED` | Capability not advertised in `HELLO` |

---

## 8. Reliability

### 8.1 Cumulative ACK with a reorder bitmap

The watch acknowledges received DATA frames with `ACK`:

- `ack_seq` — the highest sequence received **with no gap before it**.
- `bitmap` — bit *i* set means sequence `ack_seq + 1 + i` was also received, out of order.

This tolerates reordering up to 32 frames in either direction without a retransmit, and detects a true loss (a zero bit below a set bit).

The phone retransmits any sequence still missing after **500 ms** (RTO), up to **3** attempts, then aborts the object and reports `TPATH_ERR_TIMEOUT`.

### 8.2 Credit-based flow control

The watch publishes `credit_window` (default **8**) in `HELLO_ACK` and may revise it with `CREDIT` frames. The phone must never have more than `window` unacknowledged DATA frames outstanding. `URGENT` frames bypass the window.

The window exists so a slow JPEG decode on the watch cannot cause the phone to queue megabytes in the ESP32-S3 BLE transmit buffer — the classic way a BLE app on this class of device runs out of memory.

### 8.3 Reconnection and resume

On reconnect the phone:

1. Sends `HELLO`.
2. Reads `STATUS` from the STATUS characteristic:

```
size  field
1    state
1    has_route
1    has_basemap
1    reserved
4    route_id
4    map_id
2    route_age_s
2    free_psram_kb
```

3. If `has_route == 1` and `route_id` matches the route it intends to push, **the route is not resent** — only the steps and the live fixes are. If `has_basemap == 1` and `map_id` matches, **the 40 KB JPEG is not resent**.

This is the difference between a reconnect that costs 400 ms and one that costs 8 seconds.

---

## 9. Reference flow — first navigation frame

```
phone                                                  watch
  │                                                      │
  │ ─── BLE connect, MTU 517 / DLE 251 / 2M PHY ──────► │
  │                                                      │
  │ ── HELLO (CTRL, ACK_REQUIRED) ──────────────────────► │
  │ ◄── HELLO_ACK (accepted=1, credit_window=8) ─────────│
  │                                                      │
  │ ── ROUTE_META (DATA) ───────────────────────────────► │
  │ ── POLYLINE_CHUNK ×N (DATA) ────────────────────────► │
  │ ◄── ROUTE_READY (decoded_points, decode_ms) ─────────│
  │                                                      │
  │ ── BASEMAP_BEGIN (DATA) ────────────────────────────► │
  │ ── BASEMAP_CHUNK ×N (DATA) ──────────────────────────► │
  │ ── BASEMAP_END (DATA) ───────────────────────────────► │
  │ ◄── BASEMAP_READY (decode_ms, crc_ok) ───────────────│
  │                                                      │
  │ ── STEP ×M (DATA) ──────────────────────────────────► │
  │ ── FIX @1 Hz (DATA) ────────────────────────────────► │
  │ ◄── STATE (NAVIGATING, battery, rssi) ───────────────│
```

The watch is `NAVIGATING` once it holds a basemap and has received at least one valid `FIX`. Before that it renders the vector-only path in `ROUTE_READY` — a usable fallback that costs no extra bandwidth.

---

## 10. Test vectors

`testvectors/vectors.txt` holds one representative frame per message type with a hex dump and a field breakdown. `testvectors/vectors.json` is the machine-readable form. Both are generated from the header:

```bash
python3 tools/gen_test_vectors.py            # regenerate
python3 tools/gen_test_vectors.py --check    # verify committed output matches the header
```

The `--check` mode fails if the header changes without the vectors being regenerated, which is the mechanism that keeps this document, the header and the firmware honest.

---

## 11. Versioning and compatibility

- The **major** version changes when an existing message's layout changes meaning or a field is removed.
- The **minor** version changes when a new message type is added. A receiver MUST ignore unknown types and MUST NOT treat them as fatal — but it MUST log them via `TPATH_ERR_UNKNOWN_TYPE`.
- `HELLO` carries both peers' versions. On mismatch the watch replies `HELLO_ACK` with `accepted = 0`, `reason = TPATH_REJECT_BAD_VERSION`, and the phone surfaces the error rather than proceeding with a half-understood protocol.
- The `watch_caps` and `phone_caps` bitmasks let either side negotiate optional behaviour without a version bump — for example, a watch without `TPATH_WATCH_CAP_STEP_ICONS` still receives `STEP` frames but renders the text only.

---

## 12. Security

| Concern | Mitigation |
|---|---|
| API key exposure | The key exists only in the phone app. It is never transmitted to the watch |
| Key extraction from the phone | Restrict the key by API and by Android app signing certificate in the Google Cloud console |
| URL tampering | Use the Static Maps **`signature`** parameter (HMAC of the URL) so a modified URL is rejected by Google |
| BLE eavesdropping | Pair with LE Secure Connections (Just Works is acceptable for a personal device — it protects against passive sniffing but not against an active MITM) |
| Location privacy | The watch holds route geometry and the last fix only. It never logs a track; the phone decides what is persisted |

### 12.1 Google Maps Platform terms

Two constraints are load-bearing and easy to get wrong:

1. **The Routes API is the supported routing product for new projects.** The Directions API is in Legacy status and, as of October 2026, cannot be enabled on new Google Cloud projects. Existing projects remain supported. If you fork an older project, migrate.
2. **Do not cache or bulk-download Google map imagery.** Rendering a Static Maps image on demand for display on your own device is the sanctioned use. Persisting the image for offline use is not. If the design ever needs offline maps, swap the phone side to OpenStreetMap data (OpenFreeMap vector tiles) — the TPATH wire format does not change, because only the polyline and the JPEG cross the link.
