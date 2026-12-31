// lvgl_sim.cpp — Pixel-accurate headless LVGL 9.6 simulator for ALL Wayfinder
// screens. Compiles the EXACT firmware/src/ui/nav_face.cpp against the real
// LVGL 9.6 library and esp32/lv_conf.h so every font, A8 icon, pixel, and
// safe-area boundary matches the M5Stack StopWatch C152 1:1.
//
// SPDX-License-Identifier: MIT
#include <lvgl.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "geo.h"
#include "nav_model.h"
#include "raster.h"
#include "trip_path_protocol.h"
#include "ui/nav_face.h"

namespace {

constexpr int kW = 468;
constexpr int kH = 468;

uint16_t g_fb[kW * kH];
uint16_t g_draw_buf[kW * 64];

void my_flush(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    const uint16_t * src = reinterpret_cast<const uint16_t *>(px_map);
    const int w = area->x2 - area->x1 + 1;
    for (int y = area->y1; y <= area->y2; ++y) {
        if (y >= 0 && y < kH) {
            const int x0 = (area->x1 < 0) ? 0 : area->x1;
            const int x1 = (area->x2 >= kW) ? (kW - 1) : area->x2;
            const int src_skip = x0 - area->x1;
            const int copy_w = x1 - x0 + 1;
            if (copy_w > 0) {
                std::memcpy(g_fb + static_cast<size_t>(y) * kW + x0,
                            src + static_cast<size_t>(y - area->y1) * w + src_skip,
                            static_cast<size_t>(copy_w) * sizeof(uint16_t));
            }
        }
    }
    lv_display_flush_ready(disp);
}

void write_raw_rgb565(const std::string & path)
{
    FILE * f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "Failed to open %s\n", path.c_str());
        std::exit(1);
    }
    std::fwrite(g_fb, sizeof(uint16_t), kW * kH, f);
    std::fclose(f);
    std::printf("Wrote %s (%dx%d RGB565)\n", path.c_str(), kW, kH);
}

void settle_lvgl()
{
    for (int i = 0; i < 6; ++i) {
        lv_tick_inc(20);
        lv_timer_handler();
    }
    lv_refr_now(nullptr);
}

std::string encode_polyline_local(const std::vector<geo::PointE7> & pts)
{
    auto enc_val = [](std::string & out, int32_t v) {
        int32_t sv = v < 0 ? ~(v << 1) : (v << 1);
        while (sv >= 0x20) {
            out.push_back(static_cast<char>((0x20 | (sv & 0x1F)) + 63));
            sv >>= 5;
        }
        out.push_back(static_cast<char>(sv + 63));
    };
    std::string out;
    int32_t prev_lat = 0, prev_lon = 0;
    for (const auto & p : pts) {
        const int32_t lat5 = p.lat_e7 / 100;
        const int32_t lon5 = p.lon_e7 / 100;
        enc_val(out, lat5 - prev_lat);
        enc_val(out, lon5 - prev_lon);
        prev_lat = lat5;
        prev_lon = lon5;
    }
    return out;
}

// Crisp light-mode street map matching Google Maps / OSM styling (with subtle
// blocks, green park, secondary streets, and white main avenues).
uint16_t * build_synthetic_map(int w, int h)
{
    uint16_t * px = static_cast<uint16_t *>(std::malloc(static_cast<size_t>(w) * h * sizeof(uint16_t)));
    const uint16_t bg = raster::rgb565(0xF1, 0xF3, 0xF7);
    const uint16_t park = raster::rgb565(0xD8, 0xEE, 0xD2);
    const uint16_t bldg = raster::rgb565(0xE4, 0xE8, 0xF0);
    const uint16_t road_edge = raster::rgb565(0xC9, 0xD1, 0xDF);
    const uint16_t road_fill = raster::rgb565(0xFF, 0xFF, 0xFF);
    const uint16_t water = raster::rgb565(0xC9, 0xE2, 0xF8);

    for (int i = 0; i < w * h; ++i) px[i] = bg;

    // Subtle parks & river accent
    raster::fill_rect(px, w, h, 36, 48, 128, 96, park);
    raster::fill_rect(px, w, h, 310, 220, 120, 130, park);
    raster::thick_line(px, w, h, 0, 110, w - 1, 70, 28, water);

    // City blocks
    for (int by = 30; by < h; by += 74) {
        for (int bx = 24; bx < w; bx += 84) {
            if ((bx + by) % 3 != 0) {
                raster::fill_rect(px, w, h, bx, by, 54, 42, bldg);
            }
        }
    }

    // Secondary grid roads (casing then fill)
    const int xs[] = {76, 162, 234, 314, 398};
    const int ys[] = {64, 152, 234, 318, 398};
    for (int x : xs) raster::thick_line(px, w, h, x, 0, x, h - 1, 12, road_edge);
    for (int y : ys) raster::thick_line(px, w, h, 0, y, w - 1, y, 12, road_edge);
    raster::thick_line(px, w, h, 32, 420, 420, 40, 16, road_edge);
    raster::thick_line(px, w, h, 90, 20, 380, 440, 14, road_edge);

    for (int x : xs) raster::thick_line(px, w, h, x, 0, x, h - 1, 8, road_fill);
    for (int y : ys) raster::thick_line(px, w, h, 0, y, w - 1, y, 8, road_fill);
    raster::thick_line(px, w, h, 32, 420, 420, 40, 12, road_fill);
    raster::thick_line(px, w, h, 90, 20, 380, 440, 10, road_fill);

    // Main avenues slightly wider
    raster::thick_line(px, w, h, 234, 0, 234, h - 1, 18, road_edge);
    raster::thick_line(px, w, h, 0, 152, w - 1, 152, 18, road_edge);
    raster::thick_line(px, w, h, 234, 0, 234, h - 1, 14, road_fill);
    raster::thick_line(px, w, h, 0, 152, w - 1, 152, 14, road_fill);
    return px;
}

}  // namespace

int main(int argc, char ** argv)
{
    const std::string out_dir = (argc >= 2) ? argv[1] : "qa_screenshots";

    lv_init();
    lv_display_t * disp = lv_display_create(kW, kH);
    lv_display_set_flush_cb(disp, my_flush);
    lv_display_set_buffers(disp, g_draw_buf, nullptr, sizeof(g_draw_buf),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);

    watch::ui::NavFace face;
    if (!face.create(lv_screen_active())) {
        std::fprintf(stderr, "NavFace::create failed\n");
        return 1;
    }

    // Build a realistic short route centered on Mirandela (41.486, -7.186).
    std::vector<geo::PointE7> route = {
        geo::PointE7{414835000, -71860000},  // start (south)
        geo::PointE7{414848000, -71860000},  // current position
        geo::PointE7{414862000, -71860000},  // turn right onto R. Mira Vila
        geo::PointE7{414862000, -71842000},  // then turn left
        geo::PointE7{414878000, -71842000},  // destination
    };
    const std::string poly = encode_polyline_local(route);

    nav::Model model;
    model.on_frame(tpath::make_hello(0x0200, 0x0F, 0x1F, "Phone|TZ+0"));
    model.take_hello_event();

    const tpath::Frame meta = tpath::make_route_meta(
        1, static_cast<uint16_t>(poly.size()), static_cast<uint16_t>(route.size()),
        850, 180, 3,
        414820000, -71890000, 414900000, -71830000, 16,
        TPATH_ROUTE_FLAG_HAS_STEPS | TPATH_ROUTE_FLAG_GEOMETRY_ONLY);
    model.on_frame(meta);
    model.on_frame(tpath::make_polyline_chunk(0, 1, poly.data(), poly.size()));
    model.take_route_ready_event();

    model.on_frame(tpath::make_step(0, TPATH_MAN_TURN_RIGHT,
                                    414862000, -71860000, "R. Mira Vila"));
    model.on_frame(tpath::make_step(1, TPATH_MAN_TURN_LEFT,
                                    414862000, -71842000, "Av. Central"));
    model.on_frame(tpath::make_step(2, TPATH_MAN_ARRIVE,
                                    414878000, -71842000, "Destination"));

    // Fixed timestamp: 2026-12-24 17:16:00 UTC -> arrival 17:18/17:19.
    tpath::Fix fix;
    fix.lat_e7 = 414848000;
    fix.lon_e7 = -71860000;
    fix.speed_cms = 1778;  // 64 km/h
    fix.bearing_deg_x10 = 240;  // 024° NNE
    fix.accuracy_cm = 400;
    fix.unix_time = 1798132560u;  // 2026-12-24 17:16:00Z
    fix.satellites = 10;
    fix.flags = TPATH_FIX_VALID | TPATH_FIX_HAS_BEARING | TPATH_FIX_IS_MOVING;
    model.on_frame(tpath::make_fix(fix));
    model.on_basemap_decoded(true);
    model.tick(10000);

    // 1. Standby screen (before navigation starts)
    face.set_tz_offset_min(0);
    face.set_visible(true);
    face.set_navigating(false);
    watch::ui::TelemetryData td;
    td.lean_deg = -28.0f;
    td.peak_left_deg = 38.0f;
    td.peak_right_deg = 35.0f;
    td.trip_s = 14 * 60 + 22;
    td.trip_m = 6400.0;
    td.trip_running = true;
    td.max_kmh = 84;
    td.battery_pct = 92;
    td.battery_valid = true;
    td.usb_powered = true;
    td.sound_on = true;
    td.ble_connected = true;
    td.now_ms = 10000;
    face.update_hud(model);
    face.update_telemetry(td);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_07_standby.rgb565");

    // Load map + route into face
    geo::Bounds map_b;
    map_b.south = 41.4820;
    map_b.north = 41.4900;
    map_b.west = -7.1890;
    map_b.east = -7.1830;
    map_b.valid = true;
    uint16_t * basemap = build_synthetic_map(kW, kH);
    face.set_basemap(basemap, kW, kH, map_b);
    face.set_route(model.route(), map_b, true);
    face.set_view_mode(TPATH_VIEW_FOLLOW);
    face.set_heading_deg(24.0);
    face.set_position(model.position(), 24.0, true);
    face.set_navigating(true);

    // 2. Mode 1 — Map View (nominal 1.0x)
    face.set_mode(watch::ui::NavScreenMode::Map);
    face.update_hud(model);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_01_map.rgb565");

    // 3. Mode 1 — Map View (zoomed 2.1x with zoom pill visible)
    face.set_zoom_step(2, 10000);
    face.update_hud(model);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_02_map_zoomed.rgb565");

    // 4. Mode 1 — Map View with speed-camera hazard 50 @ 250 m
    face.set_zoom_step(0, 20000);
    td.now_ms = 20000;
    face.update_telemetry(td);
    model.on_frame(tpath::make_hazard(TPATH_HAZARD_SPEED_CAMERA, 50, 250, 0, 0));
    face.update_hud(model);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_03_map_hazard.rgb565");

    // 5. Mode 2 — Green Glance (with "Then", ETA, arrival clock, giant speed)
    model.on_frame(tpath::make_hazard(TPATH_HAZARD_NONE, 0, 0, 0, 0));
    face.set_mode(watch::ui::NavScreenMode::GreenGlance);
    face.update_hud(model);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_04_glance.rgb565");

    // 6. Mode 3 — Compass HSI Rose (heavy 120-step 360-deg sweep + edge values)
    face.set_mode(watch::ui::NavScreenMode::Compass);
    face.reset_perf_stats();
    const double edge_angles[] = {-45.0, 0.0, 360.0, 725.0, -720.0};
    for (double ea : edge_angles) {
        face.set_heading_deg(ea);
        face.update_hud(model);
    }
    for (int i = 0; i < 120; ++i) {
        face.set_heading_deg(static_cast<double>(i * 3));
        face.update_hud(model);
    }
    std::printf("[stress] compass sweep frames=%u (expected >= 120)\n",
                static_cast<unsigned>(face.compass_frames()));
    if (face.compass_frames() < 120u) {
        std::fprintf(stderr, "ERROR: compass_frames too low: %u\n",
                     static_cast<unsigned>(face.compass_frames()));
        return 2;
    }
    face.set_heading_deg(24.0);
    face.update_hud(model);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_05_compass.rgb565");

    // 7. Mode 4 — Ride Cockpit (curved lean-angle arc + trip + 3 tactile toggles)
    face.set_mode(watch::ui::NavScreenMode::Telemetry);
    face.update_hud(model);
    face.update_telemetry(td);
    settle_lvgl();
    write_raw_rgb565(out_dir + "/sim_06_ride.rgb565");

    return 0;
}
