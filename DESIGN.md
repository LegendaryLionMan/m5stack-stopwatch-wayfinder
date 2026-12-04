# Trip-Path Navigation for M5Stack StopWatch — Design Document

**An Android companion app that turns an M5Stack StopWatch into a live Google Maps trip-path navigator.**

| | |
|---|---|
| Device | M5Stack StopWatch, SKU C152 (ESP32-S3R8, CO5300 round AMOLED, 468×468 per the template / 466×466 per the M5Stack product page) |
| Phone | Android 10+, Kotlin, foreground service, BLE GATT client |
| Map source | Google Maps Static API (rendered basemap) + Routes API (geometry and maneuvers) |
| Link | BLE GATT, TPATH/1 — see [`BLE_PROTOCOL.md`](BLE_PROTOCOL.md) |
| Base firmware | [`LegendaryLionMan/m5stack-stopwatch-casio`](https://github.com/LegendaryLionMan/m5stack-stopwatch-casio) (MIT) |

---

## 1. The decision in one paragraph

The watch cannot route, cannot geolocate, and must not hold a Google API key. The phone can do all three. So the phone computes the route, renders the map, and pushes both to the watch over BLE; the watch draws a three-layer canvas and shows where you are on the route. The basemap is a static layer refreshed occasionally; the route is a static layer refreshed on reroute; only the marker and the HUD change per frame. That split is what makes 60 fps on a 468×468 AMOLED possible over a ~30 KB/s BLE link, and it is the same split the reference template already uses for its watch face.

---

## 2. Relationship to the `m5stack-stopwatch-casio` template

That repository is not a competitor to this design — it is the **base firmware** this project builds on. It is the most complete public StopWatch project I found: production display bring-up, USB-safe sleep, NVS persistence with a crash guard, a web provisioning portal, a native desktop simulator with pixel-exact screenshot QA, and a measured performance harness. Rebuilding any of that would be wasted work.

### 2.1 What the template already solves — and therefore what this project does *not* re-solve

| Area | Template solution | This project |
|---|---|---|
| AMOLED bring-up | `M5IOE1` expander pins `gpio4/5/8` driven **high before `M5.begin()`**, otherwise the CO5300 stays black even though LVGL flushes cleanly | Reused verbatim |
| Flash/PSRAM layout | `qio_opi` memory type, `default_16MB.csv` partitions, PSRAM-first allocation for LVGL buffers and canvases | Reused verbatim |
| Panel dimensions | Passes `M5.Display.width()` / `M5.Display.height()` into `lv_display_create()` rather than hard-coding | **Adopted, and it resolves a documentation conflict** (below) |
| USB-safe sleep | Never calls `esp_light_sleep_start()` while VBUS ≥ 4000 mV — the ESP32-S3's internal USB-Serial/JTAG drops host serial ports. GPIO 1/2 wake instead of EXT1 | Reused verbatim, extended for BLE wake |
| Radio discipline | TLS/HTTP pinned to a Core-0 FreeRTOS task; Wi-Fi duty-cycled in 5-minute bursts then `WiFi.disconnect(true); WiFi.mode(WIFI_OFF)` | **Inverted** — see §2.3 |
| Secret hygiene | `include/watch_config.h` gitignored; password fields masked in JSON exports | Reused; extended (the API key never leaves the phone at all) |
| Crash resilience | 3-strike safe mode, `esp_core_dump` inspection, NVS `Preferences` | Reused verbatim |
| Diagnostics | 24-entry RAM `LogRing` | Reused; extended with protocol events |
| Desktop QA | Native SDL2 build of the same LVGL UI, pixel-exact PNG regression via `tools/qa_native.ps1` | **Adopted and extended** — see §8 |

### 2.2 Rendering optimizations reused, and how they map onto a map view

The template's measured wins (48.6 FPS chrono, draw 220 µs avg / 1200 µs max, zero spurious label flushes when idle) come from a specific set of techniques. Each transfers directly, and two of them become *more* important with a map than with a watch face.

| Template technique | Trip-path equivalent | Why it matters more here |
|---|---|---|
| **Boot-prebaked PSRAM backdrop pool** (`s_lcd_static_pool`) | The decoded basemap JPEG in a PSRAM RGB565 canvas *is* the pre-baked backdrop. The route polyline is a second static layer | The map is the largest static asset on the device; baking it once per refresh is the whole design |
| **Even-aligned multi-rect partial invalidation** (`PartialRectList`) | Invalidate only the union of the marker's old and new rectangles, aligned to even `CO5300` coordinates | A marker moving across a static map would otherwise redraw the entire dial |
| **Unchanged-widget gating** (`compute_outer_ui_sig`, `UiStyleCache`, `set_label_text_if_changed`) | The HUD (distance, ETA, next instruction) is compared before invalidation; the "no fix" badge appears only on a state change | The HUD changes at 1 Hz while the canvas is at 60 Hz — gating is what keeps the idle frame free |
| **`auto_display = true` (M5GFX)** | **Keep.** Disjoint dirty rects are transmitted separately | With `auto_display = false` the driver QSPI-transmits the *bounding-box union* of disjoint dirty rects — for a small marker in a large static map that means re-sending the whole 468×468 frame on every move. The template measured this as nearly doubling `flush_max_us` |
| **Trimmed LVGL** — `RGB565` + `A8` only | Same. The map canvas is RGB565; `A8` covers the marker mask | ~63 KB flash saved |
| **`IRAM_ATTR` on `lv_tick_inc` / `lv_timer_handler` / `lv_display_flush_ready`** | Same | Keeps the flush path out of flash during QSPI DMA |
| **Selective `-O2` (`WATCH_HOT_FN`)** on tight rasterizers | Apply to the **Web Mercator projection** and the **polyline rasterizer** — the two hot loops this project adds | These run per marker update, at 60 Hz |
| **`LV_DEF_REFR_PERIOD 16`** (~60 Hz), never 33 ms | Same | The marker must move smoothly |
| **CPU floor 80 MHz, 240 MHz burst on user activity** | Same, plus a 240 MHz burst when a new basemap decode starts | 40 MHz halves the APB clock and breaks M5GFX QSPI / internal I²C timing |
| **`wasPressed()` over `wasSingleClicked()`**; touch zones for secondary actions | Tap = recentre, hold = toggle north-up/heading-up, button B = cycle map type | Avoids multi-click waits on a 2-button device |
| **No `sqrtf()` in the polygon rasterizer**; precomputed edge normals | The map's projection needs `sin`/`cos` only for the Mercator transform, not per-pixel; keep it out of the inner loop | Per-pixel `sqrtf` is what kills software rasterizers on this class of chip |

### 2.3 The one real conflict: BLE

The template's guidance is explicit: *"Keep Bluetooth/NimBLE disabled unless explicitly required (~82 KB extra internal DRAM stays free and avoids RF coexistence jitter)."* This project **requires** BLE. The resolution is not to ignore the rule but to satisfy its intent:

1. **BLE is on only during a navigation session.** Outside a session the watch disables BLE entirely and returns the DRAM — matching the template's `IDLE` → `SLEEPING` power posture.
2. **The watch's Wi-Fi and BLE never run concurrently.** The watch uses Wi-Fi only for provisioning, OTA and time sync — the template's existing duty-cycled bursts. Because this design pushes data from the phone over BLE rather than pulling it over Wi-Fi, the radio contention the template warns about simply does not arise during navigation.
3. **Budget the ~82 KB explicitly.** It is spent out of the template's reported ~5.2 MB free PSRAM and ~250 KB free DRAM, which is comfortable, but it must appear in the memory budget (§6.1) rather than being discovered late.

The template's second rule — *never run blocking TLS/HTTP on Core 1* — generalises into this project's single most important scheduling constraint: **all blocking work (JPEG decode, BLE reassembly, CRC over 40 KB) runs on a Core-0 worker; Core 1 only ever draws.**

### 2.4 The panel resolution discrepancy

| Source | Resolution |
|---|---|
| `docs.m5stack.com/en/core/StopWatch` | 466 × 466 |
| `m5stack-stopwatch-casio` `AGENTS.md` and `design-stopwatch-layout` | 468 × 468 |

**Measured on the real device: 468 × 468.** The driver prints
`StopWatch display: board=30, panel=468 x 468`, so the 466 figure in the
product documentation is simply wrong for this hardware. The code reads the
size at runtime either way, so the question never mattered — but the
measured value is 468.

Both cannot be right, and the template's own layout skill quietly uses both numbers (it centres on `(234, 234)` but specifies a `466 px` safe area with `r ≤ 233`). The resolution adopted here:

- **Never hard-code either value.** Read `M5.Display.width()` / `M5.Display.height()` at runtime, exactly as the template does, and derive the centre and radii from them.
- **Design to the smaller of the two.** All content must sit inside `r = min(w, h) / 2 − 1` (233 px for 466, 233 px for 468 — the circle is the binding constraint, not the corner). Interactive content keeps a further 8 px inset.
- The centring point is `(w/2, h/2)` computed at runtime, never `(234, 234)`.

This is a small thing that would otherwise produce a 1–2 px off-centre dial, and the template's own skill file contains the inconsistency that would cause it.

### 2.5 What this project adds to the template

| Addition | Where it lives |
|---|---|
| `TPATH/1` BLE transport | `src/hw/device_ble.{h,cpp}` — new; a `hw/` module alongside the existing ones |
| Polyline decode + Web Mercator projection | `src/watch/geo.{h,cpp}` — new; pure model, natively testable, no Arduino dependency |
| Basemap decode + layer compositor | `src/ui/nav_face.{h,cpp}` — new; alongside `watch_face.cpp` |
| `WatchApp` implementation | `src/app/nav_app.{h,cpp}` — new; plugs into the existing `WatchApp` lifecycle |
| Speed-camera hazard | `android/.../data/{OsmSpeedCameraClient,RouteProjection,HazardTracker}.kt` — phone side; `nav_model`, `nav_face` — watch side |
| Hazard country policy | `android/.../data/{CountryPolicy,CountryResolver,GeocoderCountryResolver}.kt` — alerts by default, opt-out per country; no key, no permission |
| Protocol test vectors | `testvectors/` — generated from the normative header |

The template's `WatchApp` interface is exactly the right seam:

```cpp
virtual void on_start(const AppContext& ctx);
virtual void on_tick(const AppContext& ctx);
virtual bool on_button(ButtonId btn, ButtonEvent ev, const AppContext& ctx);
virtual bool on_touch(int16_t x, int16_t y, const AppContext& ctx);
virtual bool on_shake(const AppContext& ctx);
virtual void on_sleep();
virtual void on_wake();
```

A navigation app is a first-class citizen of that interface, and `on_wake` is precisely where a BLE reconnect belongs.

---

## 3. System architecture

![System architecture](diagrams/architecture.html)

**Division of labour**

| Concern | Phone | Watch |
|---|---|---|
| Location | `LocationManager` (GPS + network), 1 Hz | Receives `FIX` frames |
| Routing | Routes API (`computeRoutes`) | None — consumes geometry |
| Map rendering | Static Maps API → JPEG | Decodes JPEG, composites layers |
| Maneuvers | Parses `navigationInstruction`, maps to TPATH codes | Renders icon + text |
| Off-route detection | Compares fix against geometry | Projects the fix onto the route locally |
| Connection management | GATT central | GATT peripheral |
| Rendering | — | 60 fps canvas |

**The phone is the only component that knows about Google.** That single constraint buys three things: no API key on the device, no network radio on the device during navigation, and the freedom to swap map providers without touching the firmware.

### 3.1 Alternative considered: the watch pulls over Wi-Fi

The watch has 2.4 GHz Wi-Fi. It could call the Routes API and the Static Maps API itself, with the API key in NVS.

Rejected because it forces the watch to keep the Wi-Fi radio alive (the template's measured worst case for battery), puts an API key on a device with no secure-storage story, and requires shipping a Google API key in firmware that is trivially extractable from a flash dump. The BLE-bridge design keeps the key in an app where it can be restricted by package name and signing certificate.

### 3.2 Alternative considered: HTTP over the template's SoftAP portal

The template already runs a SoftAP HTTP portal with a REST API. The phone could push a route to `http://192.168.4.1/api/route` over the existing association — no BLE, no new transport.

Kept as a **documented fallback** (§10.3) rather than the primary path, because a SoftAP association is far more power-hungry than a BLE link and requires the phone to switch to the watch's network. It is a good escape hatch for a device with a broken BLE stack, and it costs nothing to keep because the portal already exists.

---

## 4. Phone app design (Android)

### 4.1 Components

| Component | Responsibility |
|---|---|
| `NavService` (foreground) | Owns the BLE connection, the location subscription and the route state machine |
| `RouteProvider` | Calls the Routes API, caches the active route, emits `RouteUpdate` |
| `BasemapRenderer` | Builds the Static Maps URL, downloads the JPEG, emits `BasemapUpdate` |
| `TpathBleClient` | Encodes TPATH frames, handles ACKs, credits, retransmission and resume |
| `LocationSource` | Fused location at 1 Hz, plus a "significant change" fallback for battery |

### 4.2 Google API calls

**Route — Routes API.** The Directions API is in Legacy status and, as of October 2026, cannot be enabled on new Google Cloud projects, so the Routes API is the only correct target for a new build.

```http
POST https://routes.googleapis.com/directions/v2:computeRoutes
Content-Type: application/json
X-Goog-Api-Key: $KEY
X-Goog-FieldMask: routes.distanceMeters,routes.duration,routes.polyline.encodedPolyline,
                  routes.viewport,routes.legs.steps.navigationInstruction,
                  routes.legs.steps.startLocation,routes.legs.steps.endLocation,
                  routes.legs.steps.distanceMeters

{
  "origin":       { "location": { "latitude": 38.5, "longitude": -122.2 } },
  "destination":  { "location": { "latitude": 38.52, "longitude": -122.2 } },
  "travelMode":   "DRIVE",
  "routingPreference": "TRAFFIC_AWARE",
  "polylineQuality": "HIGH_QUALITY",
  "polylineEncoding": "ENCODED_POLYLINE",
  "languageCode": "en-US",
  "units":        "METRIC"
}
```

Notes on the field mask, which is not optional — the endpoint rejects a request without one:

- `routes.polyline.encodedPolyline` — the route geometry, in Google's polyline format (precision 1e5). `HIGH_QUALITY` is worth the extra bytes here: the watch projects the geometry onto the route to compute progress and off-route distance, and `OVERVIEW` (the default) is decimated.
- `routes.viewport` — the bounding box of the polyline. **This is the projection contract** the watch needs; without it the watch cannot place the marker.
- `routes.legs.steps.navigationInstruction` — maneuver type and instruction text.
- Google explicitly discourages `*` and top-level `routes` masks: they cost latency, response size and a higher billing tier.

**Basemap — Static Maps API.**

```http
GET https://maps.googleapis.com/maps/api/staticmap
    ?size=468x468
    &scale=2
    &format=jpeg
    &maptype=roadmap
    &colorscheme=dark
    &path=weight:4|color:0x2E9BFF|opacity:1.0|enc:<ENCODED_POLYLINE>
    &visible=<south>,<west>|<north>,<east>
    &key=$KEY
    &signature=<HMAC>
```

| Parameter | Why this value |
|---|---|
| `size=468x468&scale=2` | Returns a 936×936 image for the same geographic bounds. The watch needs pixels it can pan inside: in the follow view the marker stays at a fixed point and the map moves under it, which is impossible if the image is exactly the size of the panel. At `scale=1` the image is a dead end for the follow view |
| `format=jpeg` | JPEG compresses a flat-colour map far better than PNG. Typical size 25–45 KB — the deciding factor for the transfer budget |
| `colorscheme=dark` | Matches an AMOLED panel, where black pixels are physically off. Applies to `roadmap` and `terrain` |
| `path=…\|enc:<polyline>` | The **same** polyline the Routes API returned, encoded. Baking the route into the image means the route is drawn by Google's own renderer, with correct road-following geometry and styling, instead of being re-implemented on the watch |
| `visible=` | Fits the route's `viewport` bounds into the frame. With a `path` present, `center` and `zoom` become optional |
| `signature=` | HMAC of the URL, so a tampered URL is rejected by Google. Recommended even though the key is app-restricted |

**The polyline is sent twice, on purpose.** Once inside the `path=` parameter (so Google renders it) and once as `POLYLINE_CHUNK` frames (so the watch can compute progress and off-route distance). The duplication costs a few kilobytes and buys correct rendering plus local geometry math.

**Two rendering modes.** When the basemap comes from Google the route is already baked into the JPEG, so the watch does not draw it. When the provider cannot bake a path into the image — or when there is no basemap at all — the route flags say so (`TPATH_ROUTE_FLAG_GEOMETRY_ONLY`, `TPATH_ROUTE_FLAG_NO_BASEMAP`) and the watch draws the polyline itself with the shared rasteriser in `core/raster.cpp`. Both modes use the same geometry, so the progress and off-route numbers do not depend on who drew the line.

> The `visible` parameter uses `lat,lng` pairs; the `path` parameter uses `enc:` prefixed encoded polylines. Mixing the two forms is the most common Static Maps mistake.

### 4.3 Route lifecycle

```
IDLE ──destination set──► ROUTING ──route returned──► NAVIGATING
  ▲                          │                           │
  │                          │ error                     │ fix off-route
  │                          ▼                           │ > offroute_m
  └──────────────────── RETRYING                         ▼
                                                       REROUTING
                                                          │
                             NAVIGATING ◄───new route──────┘
```

Refresh triggers: destination changed · off-route beyond `offroute_m` · the Routes API reported a traffic-aware duration change beyond a threshold · the user requested a refresh from the watch.

**The phone never re-fetches the basemap on a reroute if the viewport is unchanged.** The route polyline changes; the map frame does not. Re-rendering a Static Maps image costs a billable request and 40 KB of BLE traffic for a pixel-identical result, so the basemap refresh is gated on a viewport or style change.

### 4.4 Battery cost on the phone

The phone is not power-constrained, but it is a shared device. The app uses the framework `LocationManager` rather than `FusedLocationProvider`: it removes the only third-party dependency from the build, and the API key handling, the BLE link and the protocol are the parts that actually need care. The fixes are requested at 1 Hz, which is sufficient for a 468×468 dial, and the app asks for the network provider as well as GPS so a fix keeps coming indoors.

---

## 5. Watch firmware design

### 5.1 Rendering pipeline

Three layers, composited once per frame:

```
Layer 2  HUD          LVGL widgets    ── invalidated at 1 Hz (gated)
Layer 1  Marker       LVGL object     ── invalidated at 60 Hz (old ∪ new rect)
Layer 0  Basemap      PSRAM canvas    ── invalidated only on refresh
```

- **Layer 0** is an RGB565 canvas in PSRAM (438 KB for 468×468, 1.75 MB for the 936×936 image the follow view needs). It holds the decoded Static Maps JPEG. When the provider cannot bake the route into the image, the watch draws the polyline into this same canvas. The buffer **must** be allocated with `heap_caps_malloc(MALLOC_CAP_SPIRAM)`: a `std::vector<uint16_t>` lands in internal DRAM, which has only ~250 KB free, so a 1.75 MB basemap would fail to allocate outright. The face also *adopts* the decoder's buffer instead of copying it, so only one copy of the map is ever resident.
- **Layer 1** is the position marker. Moving it invalidates only the union of its previous and current rectangles, aligned to even `CO5300` coordinates.
- **Layer 2** is the HUD: distance to the next maneuver, the instruction, remaining distance and ETA, battery, link quality.

Panning the basemap in the follow view is an *image offset*, not a redraw: LVGL moves the image and only the newly exposed region is invalidated. The route, when the watch draws it, lives in the same buffer, so it pans with the map.

The watch always keeps the decoded polyline as *geometry* — for progress, off-route distance and heading — whether or not it also draws it.

This is the same separation the template uses between its pre-baked `s_lcd_static_pool` backdrop and its live widgets, and it inherits the template's measured result: zero spurious flushes when idle.

### 5.2 Screen layout

![Round screen layout](diagrams/screen-layout.html)

The round panel's corner mask is the binding layout constraint: every element must fit inside `r ≤ 233`. The template's `design-stopwatch-layout` skill specifies the full numeric procedure — bounding-box overlap tests, inner-dial-ring clearance, and worst-case string measurement — and those rules apply unchanged to the navigation face.

| Region | Content | Constraint |
|---|---|---|
| Top pill | Next maneuver badge + distance, instruction below | Centred; width from the chord of the circle at that height, so it fits inside `r ≤ 233` at any panel size |
| Centre | Map canvas, marker | Full canvas; the corners are masked by the round panel. The marker sits at the panel centre, the one place both pills leave clear |
| Bottom pill | Remaining distance · ETA · link state | Centred; two lines; the off-route warning replaces the state line |

The pills are deliberately **not** full-width bars. A bar at `y = 0` puts its
corners outside the disc: on a 468 px panel the usable half-width at `y = 22` is
only 99 px, so a left-aligned glyph at `x = 12` is not displayed at all. Every
HUD element is centred and its width is computed from
`sqrt(r² − dy²)` at its own height. The desktop simulator masks the frame with
the same disc before writing a PNG, so a frame that looks right in `out/` is a
frame the watch can actually show.

### 5.3 Geo maths

Two functions, both pure and natively testable:

```
mercator_x(lon) = (lon + 180) / 360                     → 0..1
mercator_y(lat) = (1 - ln(tan(lat) + sec(lat)) / π) / 2 → 0..1
```

The watch receives the basemap's geographic bounds (`south_e7`, `west_e7`, `north_e7`, `east_e7`) and the image dimensions, so it converts any fix to a pixel:

```
px = (mercator_x(lon) − x0) / (x1 − x0) × width
py = (mercator_y(lat) − y0) / (y1 − y0) × height
```

Progress along the route is computed by projecting the fix onto the nearest polyline segment and accumulating the lengths of the segments before it. The template's `map_geo.h` in the `0015/map_tiles` component does exactly this, including point-to-segment projection, and is a reasonable reference implementation.

**No `sqrtf()` in the inner loop** — the template's rule for polygon rasterizers applies equally to the segment projection. Precompute segment lengths once when the route is decoded; the per-fix cost is then a handful of multiply-adds.

### 5.4 Scheduling

The template's rule — *never block Core 1* — is the organising constraint of this firmware:

| Thread | Core | Work |
|---|---|---|
| Render | Core 1 | LVGL `lv_timer_handler()`, draws only. Never blocks. |
| BLE | Core 0 or a low-priority task | GATT callbacks (kept short), frame reassembly, CRC |
| Decode | Core 0 worker | JPEG decode into the back buffer, CRC-16 over the body |
| Phone stack (optional) | Core 0 | TLS/HTTP during provisioning bursts |

**Double-buffered basemap.** The new basemap is decoded into a back canvas; on success the two swap and the front canvas is invalidated once. The user never sees a half-drawn map, and the decode never stalls the render loop.

### 5.5 Wear and tear

The panel is AMOLED, so static pixels burn in. Two mitigations:

1. The template's **AOD posture** — a dimmed, near-black screen before light sleep — is retained.
2. In navigation the map is the one layer that is *always* changing, which is burn-in-friendly. The HUD, by contrast, is static text in a fixed position; it is rotated or offset every few minutes, or drawn at low contrast, to avoid a ghost.

---

## 6. Performance budget

### 6.1 Memory

| Allocation | Size | Location |
|---|---|---|
| Basemap canvas | 468 × 468 × 2 = **438 KB** | PSRAM |
| Back buffer for decode | 438 KB | PSRAM |
| Decoded polyline (worst case ~3000 points × 8 B) | 24 KB | PSRAM |
| LVGL draw buffer (48 lines) | ~45 KB | PSRAM |
| BLE reassembly ring | 64 KB | PSRAM |
| BLE host stack | ~82 KB | Internal DRAM |
| **Total above the template's baseline** | **~1.05 MB PSRAM, 82 KB DRAM** | |

The template reports ~5.2 MB PSRAM free with BLE off, so the budget fits comfortably — but the figure must be re-measured with BLE enabled, because the template's own guidance is that the BLE stack costs ~82 KB of *internal* DRAM, not PSRAM.

### 6.2 Frame budget

At 60 Hz the frame budget is 16.6 ms. The template's chrono mode measures draw 220 µs avg / 1200 µs max and LVGL 13 µs. This design adds one moving object, so:

| Stage | Budget | Basis |
|---|---|---|
| `lv_timer_handler` | ≤ 2 ms | Template measurement |
| Marker redraw (2 small rects) | ≤ 1.2 ms | Template's worst-case flush |
| Projection (fix → pixel) | ≤ 50 µs | Pure arithmetic over a cached segment index |
| **Total** | **≤ 4 ms** | Leaves headroom for the QSPI flush |

**Acceptance target: 55 FPS sustained during navigation, no frame above 8 ms.** The template's bench harness (`STOPWATCH_BENCH=1` plus `tools/bench_hw.py`) measures exactly these numbers and must be extended with a `nav_running` workload.

### 6.3 Link budget

| Item | Bytes | Frequency | Rate |
|---|---|---|---|
| `FIX` | 20 | 1 Hz | 20 B/s |
| `STEP` | ~30 | per maneuver | negligible |
| Basemap | ~35 000 | every 30 s | ~1.2 KB/s average |
| **Worst case** | | | **~1.3 KB/s** |

Against a ~30 KB/s link that is **~4 % utilisation**. The design is deliberately slow-bandwidth: a basemap refresh at 30 s intervals costs ~1.2 s of link time, spread across the interval with the credit window.

**Frame limit.** TPATH caps a whole frame at **512 bytes** (8-byte header + 504-byte payload), so a single BLE write never exceeds the negotiated 514-byte ATT payload with margin to spare. The basemap therefore needs ~70 frames of 500-byte chunks; the live channel is one frame of 20 bytes per second.

---

## 7. Power, sleep and radio policy

| Phase | BLE | Wi-Fi | Panel | Notes |
|---|---|---|---|---|
| Booting | off | off | on | Bring-up per the template's invariant |
| Idle | off | off | AOD dim | Template's posture; DRAM recovered |
| Advertising | on (adv only) | off | AOD dim | Awaiting the phone |
| Navigating | on (connected) | off | on | BLE is the only radio active |
| Provisioning | off | on (SoftAP) | on | Template's portal; scan *before* `softAP()` |
| Sleeping | off | off | asleep | Light sleep, GPIO 1/2 wake, USB guard applies |

**The BLE radio must not be left on indefinitely.** The watch disables BLE after `IDLE_TIMEOUT` (default 5 min without a connection) and re-enables it on wrist raise (the BMI270 tilt-wake the template already implements) or a button press. This is what keeps the template's ~82 KB DRAM saving intact for the majority of the device's life.

**USB guard.** The template's invariant — never `esp_light_sleep_start()` while VBUS ≥ 4000 mV — applies unchanged. A BLE wake source does not change it.

**SoftAP safety.** The template's rule — never `WiFi.scanNetworks()` while the SoftAP is running, scan first and serve the cached list — applies unchanged. Provisioning and navigation never overlap, so BLE/Wi-Fi coexistence never arises.

---

## 8. Testing and QA

The template's verification loop is adopted and extended. **Nothing is flashed to hardware until the native build passes.**

| Stage | Tool | Gate |
|---|---|---|
| Unit | Native unit tests for `geo.cpp` (projection, progress, off-route) and the polyline decoder | All pass |
| Layout | Native SDL render of every UI state, inspected at 1:1 | No clipping, no overlap, inside `r ≤ 233` |
| Pixel regression | `qa_native.ps1` (port to Linux/macOS) | Byte-identical to the reference PNGs |
| Protocol | `tools/gen_test_vectors.py --check` plus a host-side TPATH codec under test | Header, vectors and firmware agree |
| Hardware | Flash, run the `nav_running` bench workload | ≥ 55 FPS, no frame > 8 ms |
| Field | Real route, real GPS, real basemap | Marker tracks, reroute fires, battery acceptable |

**The protocol test vectors are the contract between the two sides.** The phone app and the firmware are written against the same header, and the generator derives the expected bytes from that header — so a field rename or a size change cannot silently diverge.

**Faking the GPS.** The template's simulator already injects synthetic state. A route simulator should be added: a recorded polyline replayed as a synthetic `FIX` stream at 1 Hz, so the whole navigation path — progress, next-step advance, off-route detection, reroute request — is exercised with no phone, no network and no GPS.

### 8.1 Testability requirement for the new modules

| Module | Constraint |
|---|---|
| `src/watch/geo.cpp` | No Arduino, no M5 headers. Pure C++. Compiles in the native env |
| `src/hw/device_ble.cpp` | Arduino/M5 only. Behind a thin interface so the protocol logic can be tested natively |
| `src/ui/nav_face.cpp` | LVGL only. Renders in the native env via the existing `include/native/lv_conf.h` |

---

## 9. Security

| Concern | Mitigation |
|---|---|
| **API key** | Lives only in the phone app. Never transmitted to the watch. Restricted in Google Cloud by API and by Android app signing certificate |
| **Static Maps URL tampering** | Use the `signature=` HMAC parameter |
| **BLE pairing** | LE Secure Connections, Just Works (acceptable for a personal device: it defeats passive sniffing, not an active MITM) |
| **Route data at rest** | The watch holds the current route and last fix in RAM only. Nothing is written to NVS unless the user explicitly saves a trip |
| **Location privacy** | The watch never logs a track. The phone decides what persists |
| **Portal exposure** | The SoftAP is provisioned with a random SSID suffix (`CASIO-SW-XXXX` in the template) and is only active on demand |

---

## 10. Risks and mitigations

| # | Risk | Impact | Mitigation |
|---|---|---|---|
| 1 | **BLE + Wi-Fi + PSRAM do not fit together** | Blocking, late | Measure the BLE-enabled memory profile on hardware *first*, before writing the renderer. The template's numbers are BLE-off |
| 2 | **Static Maps billing** | Cost | One request per 30 s during navigation ≈ 120/hour. Cache by viewport and refresh only on change. Consider the free-tier quota before shipping |
| 3 | **Jpeg decode time (~40 ms) blocks the UI** | Jank | Decode on the Core-0 worker into a back buffer; the front canvas keeps rendering |
| 4 | **Route geometry does not match the rendered path** | Misleading map | Both come from the same `encodedPolyline`, and the bounds come from `routes.viewport`. Assert on-device that the first and last polyline vertices fall inside the basemap bounds |
| 5 | **AMOLED burn-in from a static HUD** | Ghosting | Rotate or offset the HUD every few minutes; keep the map moving |
| 6 | **Phone disconnects mid-navigation** | Lost guidance | The watch holds the last frame and shows the fix age. The phone reconnects, reads `STATUS`, and resumes without resending the basemap |
| 7 | **Direction API Legacy lock-in** | Future breakage | The TPATH wire format is provider-agnostic. The phone's `RouteProvider` is the only component that knows about Google; an OSRM or Valhalla backend is a drop-in replacement |
| 8 | **Tooling is Windows-centric** | Blocked on Linux/macOS | The template's `qa_native.ps1` and SDL2 paths assume MSYS2 on Windows. Port to a portable script before starting |

### 10.3 Escape hatch: HTTP over the SoftAP portal

If BLE proves unworkable on the target phone, the existing portal already exposes `GET/POST /api/*`. Adding `POST /api/route` with the same TPATH payload shape is a few dozen lines and requires no new transport. The trade-off is power: a SoftAP association is heavier than BLE.

---

## 11. Milestones

| # | Milestone | Exit criteria |
|---|---|---|
| 0 | **Hardware probe** | Flash the template, measure PSRAM/DRAM with BLE enabled, confirm the `M5IOE1` bring-up and the real panel dimensions |
| 1 | **Protocol skeleton** | `trip_path_protocol.h` + `TpathBleClient` (Android) + a host-side C codec under test, passing `gen_test_vectors.py --check` |
| 2 | **Vector-only navigation** | The watch renders the polyline and a marker from `FIX` frames with no basemap. Proves the geo maths and the projection contract |
| 3 | **Basemap path** | JPEG transfer, CRC, decode into the back buffer, layer swap. Vector path still works as the fallback |
| 4 | **Full navigation** | Steps, off-route detection, reroute, reconnect-and-resume |
| 5 | **QA hardening** | Native pixel regression extended to every navigation state; `nav_running` bench workload at ≥ 55 FPS |
| 6 | **Field validation** | A real route on a real phone; battery measured over a 30-minute drive |

Milestone 2 before milestone 3 is deliberate: the vector-only path is the fallback for every failure mode (no network, expired key, dropped basemap), so it must work on its own.

---

## 12. Open questions

1. **Does the watch need to work without the phone?** If yes, the design changes materially: it needs a GNSS module (M5Stack's `Module GPS v2.1` uses the AT6668 over UART) and the map data must move to the SD card. The `0015/map_tiles` component already does turn-by-turn navigation offline on a 466×466 round AMOLED, and its `v2/01.Navigation_ESP32-S3-Touch-AMOLED-1.75` example targets the same panel.
2. **Should the route be baked into the basemap or drawn by the watch?** Baking is proposed because Google's renderer is better. The cost is that a reroute within the same viewport still requires a new Static Maps request. Drawing the route on the watch from the polyline would make reroutes free of map requests but requires reimplementing Google's route styling.
3. **Should the phone also drive turn-by-turn voice?** The watch has a speaker and an ES8311 codec, and the template already plays tones. The phone could stream spoken instructions over BLE as compressed audio — a natural extension, but it changes the bandwidth profile and the BLE link would need an audio stream characteristic.
4. **Should the basemap be refreshed on a timer or on movement?** A timer is simple and bounds cost. Movement-based refresh (re-render when the fix leaves the current viewport) reduces requests but makes the map jump.

---

## Appendix A — Files

| Path | Role |
|---|---|
| [`BLE_PROTOCOL.md`](BLE_PROTOCOL.md) | The wire format specification |
| [`include/trip_path_protocol.h`](include/trip_path_protocol.h) | Normative header; the source of truth for the byte layout |
| [`tools/gen_test_vectors.py`](tools/gen_test_vectors.py) | Generates and validates the test vectors from the header |
| [`testvectors/vectors.txt`](testvectors/vectors.txt) | Human-readable hex dumps, one per message type |
| [`testvectors/vectors.json`](testvectors/vectors.json) | Machine-readable vectors |
| [`diagrams/`](diagrams/) | Architecture, startup sequence, state machine, screen layout |

## Appendix B — Sources

- M5Stack StopWatch documentation — <https://docs.m5stack.com/en/core/StopWatch>
- M5Stack StopWatch-UserDemo — <https://github.com/m5stack/M5StopWatch-UserDemo>
- `LegendaryLionMan/m5stack-stopwatch-casio` — <https://github.com/LegendaryLionMan/m5stack-stopwatch-casio>
- Routes API: computeRoutes — <https://developers.google.com/maps/documentation/routes/reference/rest/v2/TopLevel/computeRoutes>
- Routes API: get a route — <https://developers.google.com/maps/documentation/routes/compute_route_directions>
- Routes API: request route polylines — <https://developers.google.com/maps/documentation/routes/traffic_on_polylines>
- Maps Static API — <https://developers.google.com/maps/documentation/maps-static/start>
- Encoded polyline algorithm — <https://developers.google.com/maps/documentation/utilities/polylinealgorithm>
- Roads API: snap to roads — <https://developers.google.com/maps/documentation/roads/snap>
- ESP-IDF BLE throughput notes — <https://github.com/espressif/esp-idf/issues/13637>
- ESP32-S3 NimBLE throughput benchmarks — <https://github.com/espressif/esp-idf/blob/master/examples/bluetooth/nimble/throughput_app/README.md>
- `0015/map_tiles` component (offline navigation on a 466×466 round AMOLED) — <https://components.espressif.com/components/0015/map_tiles/versions/2.0.0/readme>
- `m5stack-stopwatch-simulator` — <https://github.com/ochyai/m5stack-stopwatch-simulator>
