// main_native.cpp — desktop simulator for the M5Stack StopWatch navigation
// firmware.
//
// Speaks TPATH/1 over a TCP socket (the firmware speaks it over BLE), runs
// the *same* navigation model and geometry code, and renders the resulting
// 468x468 screen to PNG. That makes the whole phone -> watch data path
// testable without either device.
//
//   ./watch_sim --host 127.0.0.1 --port 5555 --out-dir out --duration-ms 20000
//
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "geo.h"
#include "nav_model.h"
#include "renderer.h"
#include "tpath.h"
#include "tpath_transport.h"

namespace {

constexpr int kPanel = 468;

constexpr uint16_t kRouteBlue = render::rgb565(0x2E, 0x9B, 0xFF);
constexpr uint16_t kRouteGlow = render::rgb565(0x0A, 0x3A, 0x6E);
constexpr uint16_t kMarkerFill = 0xFFFF;
constexpr uint16_t kText = 0xFFFF;
constexpr uint16_t kTextDim = render::rgb565(0x9A, 0xA4, 0xB8);
constexpr uint16_t kWarn = render::rgb565(0xFF, 0x6B, 0x35);
/// The hazard amber, mirroring the status colour in nav_face.cpp.
constexpr uint16_t kHazard = render::rgb565(0xFF, 0xB0, 0x20);
constexpr uint16_t kPanelBg = render::rgb565(0x14, 0x16, 0x1E);
constexpr uint16_t kPanelEdge = render::rgb565(0x2C, 0x31, 0x3F);

/// What the watch claims about itself in HELLO_ACK.
constexpr uint32_t kWatchCaps = TPATH_WATCH_CAP_PSRAM_8MB |
                                 TPATH_WATCH_CAP_JPEG_DECODE |
                                 TPATH_WATCH_CAP_RGB565 |
                                 TPATH_WATCH_CAP_ROUTE_GEOM |
                                 TPATH_WATCH_CAP_STEP_ICONS;
constexpr uint16_t kAttMtu = 517;
constexpr uint16_t kCreditWindow = 8;
constexpr uint16_t kWatchAppVersion = 0x0201;

struct Options {
    std::string host = "127.0.0.1";
    int port = 5555;
    std::string out_dir = "out";
    int png_interval_ms = 400;
    int duration_ms = 20000;
    bool quiet = false;
    /// Inject one HAZARD frame this many milliseconds into the run (0 = off).
    int hazard_after_ms = 0;
};

uint32_t now_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint32_t>(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

/// Draw a simple manoeuvre glyph. The firmware uses proper icons; this is a
/// stand-in so the desktop screenshots show the same information.
void draw_maneuver(render::Framebuffer & fb, int cx, int cy, uint8_t code,
                   uint16_t colour)
{
    switch (code) {
    case 0x01:  // DEPART
    case 0x03:  // STRAIGHT
    case 0x15:  // CONTINUE
        fb.draw_thick_line(cx, cy + 12, cx, cy - 12, 4, colour);
        fb.draw_thick_line(cx, cy - 12, cx - 7, cy - 3, 4, colour);
        fb.draw_thick_line(cx, cy - 12, cx + 7, cy - 3, 4, colour);
        break;
    case 0x04:  // TURN_LEFT
    case 0x06:  // SLIGHT_LEFT
    case 0x08:  // SHARP_LEFT
        fb.draw_thick_line(cx + 10, cy + 12, cx - 10, cy - 10, 4, colour);
        fb.draw_thick_line(cx - 10, cy - 10, cx - 10, cy + 2, 4, colour);
        fb.draw_thick_line(cx - 10, cy + 2, cx - 1, cy - 5, 4, colour);
        break;
    case 0x05:  // TURN_RIGHT
    case 0x07:  // SLIGHT_RIGHT
    case 0x09:  // SHARP_RIGHT
        fb.draw_thick_line(cx - 10, cy + 12, cx + 10, cy - 10, 4, colour);
        fb.draw_thick_line(cx + 10, cy - 10, cx + 10, cy + 2, 4, colour);
        fb.draw_thick_line(cx + 10, cy + 2, cx + 1, cy - 5, 4, colour);
        break;
    case 0x0A:  // UTURN
        fb.stroke_circle(cx, cy + 2, 10, colour);
        fb.draw_thick_line(cx, cy + 12, cx, cy - 12, 4, colour);
        fb.draw_thick_line(cx, cy - 12, cx - 7, cy - 3, 4, colour);
        fb.draw_thick_line(cx, cy - 12, cx + 7, cy - 3, 4, colour);
        break;
    case 0x02:  // ARRIVE
        fb.fill_circle(cx, cy, 12, colour);
        break;
    case 0x0B:  // ROUNDABOUT_ENTER
    case 0x0C:  // ROUNDABOUT_EXIT
        fb.stroke_circle(cx, cy, 11, colour);
        fb.fill_circle(cx, cy, 4, colour);
        break;
    default:
        fb.draw_thick_line(cx, cy + 12, cx, cy - 12, 4, colour);
        fb.fill_circle(cx, cy - 12, 4, colour);
        break;
    }
}

/// A speed-camera glyph for the hazard pill.
///
/// Mirrors `draw_camera_argb` in firmware/src/ui/nav_face.cpp: 30x20 body with
/// the corners cut, an 11x4 viewfinder bump, and a lens at the centre. The
/// firmware rasterises the same shape into an ARGB8888 buffer, so no asset
/// file is added on either side.
void draw_camera_glyph(render::Framebuffer & fb, int cx, int cy, uint16_t colour)
{
    const int w = 30;
    const int h = 20;
    const int x = cx - w / 2;
    const int y = cy - h / 2;
    // Body: a rectangle with the corners cut off.
    fb.fill_rect(x, y + 2, w, h - 4, colour);
    fb.fill_rect(x + 2, y, w - 4, h, colour);
    // The viewfinder bump on top.
    fb.fill_rect(x + 8, y - 4, 11, 5, colour);
    // The lens: a hole in the pill colour with a ring and a pupil.
    fb.fill_circle(cx, cy, 7, kPanelBg);
    fb.stroke_circle(cx, cy, 7, colour);
    fb.stroke_circle(cx, cy, 6, colour);
    fb.fill_circle(cx, cy, 3, colour);
}

/// Draw the position marker: a ringed dot with a heading arrow.
void draw_marker(render::Framebuffer & fb, int cx, int cy, double bearing_deg,
                 bool valid)
{
    if (!valid) {
        fb.stroke_circle(cx, cy, 10, kTextDim);
        return;
    }
    // Heading arrow, 18 px long, pointing along the bearing.
    const double rad = bearing_deg * 3.14159265358979 / 180.0;
    const int ax = cx + static_cast<int>(18.0 * std::sin(rad));
    const int ay = cy - static_cast<int>(18.0 * std::cos(rad));
    fb.draw_thick_line(cx, cy, ax, ay, 3, kRouteBlue);

    fb.fill_circle(cx, cy, 9, kMarkerFill);
    fb.stroke_circle(cx, cy, 9, kRouteBlue);
    fb.fill_circle(cx, cy, 3, kRouteBlue);
}

/// The usable radius of the round panel, and the HUD geometry that has to
/// fit inside it. These mirror firmware/src/ui/nav_face.cpp exactly: if the
/// two drift apart, the simulator's frames stop predicting what the watch
/// shows.
constexpr int kPanelRadius = kPanel / 2 - 1;
constexpr int kPillInset = 38;
constexpr int kTopPillHeight = 92;
constexpr int kBottomPillHeight = 66;
constexpr int kPillMaxWidth = 300;
constexpr int kPillMargin = 8;
/// The pill's inner padding, mirrored from nav_face.cpp.
constexpr int kPillPadding = 14;
/// The hazard glyph column and the gap to the text beside it, mirrored from
/// nav_face.cpp.
constexpr int kHazardGlyphW = 30;
constexpr int kHazardGap = 10;

/// The widest centred pill that fits inside the round panel when its top edge
/// is at `top`; zero when that band is outside the disc altogether.
int pill_width(int top, int height)
{
    const int cy = kPanel / 2;
    const int far = std::max(std::abs(top - cy), std::abs(top + height - cy));
    if (far >= kPanelRadius) {
        return 0;
    }
    const int half = static_cast<int>(std::sqrt(
        static_cast<double>(kPanelRadius) * kPanelRadius -
        static_cast<double>(far) * far));
    return std::min(kPillMaxWidth, 2 * half - 2 * kPillMargin);
}

/// A rounded translucent-looking pill behind the HUD text, sized so its
/// corners stay inside the round panel.
void draw_pill(render::Framebuffer & fb, int top, int height)
{
    const int width = pill_width(top, height);
    if (width <= 0) {
        return;
    }
    const int x = kPanel / 2 - width / 2;
    const int r = height / 2;
    fb.fill_rect(x + r, top, width - 2 * r, height, kPanelBg);
    fb.fill_circle(x + r, top + r, r, kPanelBg);
    fb.fill_circle(x + width - r - 1, top + r, r, kPanelBg);
}

/// Where the map is placed on the panel.
///
/// NORTH_UP (the default) fits the whole basemap on the panel and the marker
/// moves inside it. FOLLOW keeps the marker at a fixed point and pans the
/// basemap underneath, which is what a navigation app actually does.
struct ViewTransform {
    bool follow = false;
    int offset_x = 0;
    int offset_y = 0;
    /// The pixel size the basemap is projected into.
    int map_width = 0;
    int map_height = 0;
    /// The panel pixel the marker is pinned to in follow mode.
    int focus_x = 0;
    int focus_y = 0;
};

}  // namespace

int main(int argc, char ** argv)
{
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](int * dst) {
            if (i + 1 < argc) {
                *dst = std::atoi(argv[++i]);
            }
        };
        if (a == "--host" && i + 1 < argc) {
            opt.host = argv[++i];
        } else if (a == "--port") {
            next(&opt.port);
        } else if (a == "--out-dir" && i + 1 < argc) {
            opt.out_dir = argv[++i];
        } else if (a == "--png-interval-ms") {
            next(&opt.png_interval_ms);
        } else if (a == "--duration-ms") {
            next(&opt.duration_ms);
        } else if (a == "--quiet") {
            opt.quiet = true;
        } else if (a == "--hazard-after-ms") {
            next(&opt.hazard_after_ms);
        } else if (a == "--help" || a == "-h") {
            std::printf(
                "usage: watch_sim [--host H] [--port P] [--out-dir DIR]\n"
                "                  [--png-interval-ms MS] [--duration-ms MS]\n"
                "                  [--hazard-after-ms MS] [--quiet]\n");
            return 0;
        }
    }

    // The frames are the point of the simulator, so the output directory is
    // created rather than left to fail silently on every write.
    {
        std::error_code ec;
        std::filesystem::create_directories(opt.out_dir, ec);
        if (ec && !opt.quiet) {
            std::fprintf(stderr, "watch_sim: cannot create %s: %s\n",
                         opt.out_dir.c_str(), ec.message().c_str());
        }
    }

    tpath::TcpClient link;
    if (!link.connect_to(opt.host.c_str(), static_cast<uint16_t>(opt.port))) {
        std::fprintf(stderr, "watch_sim: cannot connect to %s:%d\n",
                     opt.host.c_str(), opt.port);
        return 2;
    }
    std::printf("watch_sim: connected to %s:%d\n", opt.host.c_str(), opt.port);
    std::fflush(stdout);

    nav::Model model;
    tpath::FrameReader reader;

    render::Framebuffer fb(kPanel, kPanel);
    render::Framebuffer basemap;
    bool basemap_ready = false;
    uint32_t basemap_id = 0;

    uint16_t out_seq = 1;
    uint16_t ack_seq = 0;
    uint32_t ack_bitmap = 0;
    bool have_ack = false;

    // Watch-side bookkeeping.
    uint32_t route_decode_start = 0;
    uint32_t route_decode_ms = 0;
    uint32_t basemap_decode_start = 0;
    uint32_t basemap_decode_ms = 0;
    uint32_t last_state_sent = 0;
    uint32_t last_ping = 0;

    auto send = [&](const tpath::Frame & f) {
        tpath::Frame copy = f;
        copy.seq = out_seq++;
        std::vector<uint8_t> wire;
        tpath::append(copy, wire);
        link.send(wire.data(), wire.size());
    };

    const uint32_t start = now_ms();
    uint32_t last_png = 0;
    uint32_t last_state_print = 0;
    const char * last_state_name_ = nullptr;
    int png_index = 0;
    bool hazard_sent = false;

    while (now_ms() - start < static_cast<uint32_t>(opt.duration_ms)) {
        uint8_t buf[4096];
        const int n = link.recv(buf, sizeof(buf), 50);
        if (n < 0) {
            std::printf("watch_sim: link closed\n");
            break;
        }
        if (n > 0) {
            reader.feed(buf, static_cast<size_t>(n));
        }

        tpath::Frame f;
        while (reader.next(f)) {
            // Sequence bookkeeping for the cumulative ACK.
            if (have_ack) {
                const uint16_t delta = static_cast<uint16_t>(f.seq - ack_seq);
                if (delta == 0) {
                    // duplicate, ignore
                } else if (delta < 32) {
                    ack_bitmap |= (1u << (delta - 1));
                }
            }

            if (f.type == TPATH_MSG_PING) {
                uint32_t token = 0;
                if (f.payload.size() >= 4) {
                    std::memcpy(&token, f.payload.data(), 4);
                }
                send(tpath::make_pong(token));
                continue;
            }

            if (f.type == TPATH_MSG_ROUTE_META) {
                route_decode_start = now_ms();
            }

            model.on_frame(f);

            // The model raises the handshake; the watch answers it.
            if (model.take_hello_event()) {
                tpath::HelloAck ack;
                ack.proto_version = TPATH_PROTO_VERSION;
                ack.accepted = 1;
                ack.reason = TPATH_REJECT_OK;
                ack.watch_caps = kWatchCaps;
                ack.att_mtu = kAttMtu;
                ack.credit_window = kCreditWindow;
                ack.watch_app_version = kWatchAppVersion;
                ack.free_psram_kb = 5120;
                send(tpath::make_hello_ack(ack));
                std::printf("watch_sim: HELLO_ACK sent\n");
                std::fflush(stdout);
            }
            if (model.take_route_ready_event()) {
                route_decode_ms = now_ms() - route_decode_start;
                send(tpath::make_route_ready(
                    model.route_id(),
                    static_cast<uint16_t>(model.route().size()),
                    static_cast<uint16_t>(route_decode_ms)));
                std::printf("watch_sim: ROUTE_READY (%u points, %u ms)\n",
                            static_cast<unsigned>(model.route().size()),
                            static_cast<unsigned>(route_decode_ms));
                std::fflush(stdout);
            }
            if (model.take_basemap_ready_event()) {
                basemap_decode_ms = now_ms() - basemap_decode_start;
                send(tpath::make_basemap_ready(basemap_id,
                                               static_cast<uint16_t>(basemap_decode_ms),
                                               true));
                std::printf("watch_sim: BASEMAP_READY (crc ok, %u ms)\n",
                            static_cast<unsigned>(basemap_decode_ms));
                std::fflush(stdout);
            }

            if (f.acked()) {
                if (!have_ack) {
                    ack_seq = f.seq;
                    ack_bitmap = 0;
                    have_ack = true;
                } else {
                    const uint16_t delta = static_cast<uint16_t>(f.seq - ack_seq);
                    if (delta >= 1 && delta < 33) {
                        ack_bitmap |= (1u << (delta - 1));
                        // Fold the bitmap into the cumulative ack.
                        uint16_t advance = 0;
                        while (advance < 32 && (ack_bitmap & (1u << advance))) {
                            ++advance;
                        }
                        if (advance > 0) {
                            ack_seq = static_cast<uint16_t>(ack_seq + advance);
                            ack_bitmap >>= advance;
                        }
                    }
                }
                tpath::Ack ack;
                ack.ack_seq = ack_seq;
                ack.bitmap = ack_bitmap;
                tpath::Frame af = tpath::make_ack(ack);
                af.seq = out_seq++;
                std::vector<uint8_t> wire;
                tpath::append(af, wire);
                link.send(wire.data(), wire.size());
            }

            if (f.type == TPATH_MSG_BASEMAP_BEGIN) {
                basemap_decode_start = now_ms();
            }
            if (f.type == TPATH_MSG_BASEMAP_END) {
                // The model validated the CRC; decode it for display.
                const std::vector<uint8_t> & bytes = model.basemap_bytes();
                bool decoded_ok = false;
                if (!bytes.empty()) {
                    render::Framebuffer decoded;
                    if (render::decode_jpeg(bytes.data(), bytes.size(), decoded)) {
                        basemap = std::move(decoded);
                        basemap_ready = true;
                        decoded_ok = true;
                        basemap_id = model.basemap().map_id;
                        std::printf("watch_sim: basemap %u decoded %dx%d\n",
                                    basemap_id, basemap.width(), basemap.height());
                    } else {
                        std::printf("watch_sim: basemap JPEG decode failed\n");
                    }
                }
                // The watch only reports the basemap as ready once the pixels
                // exist, exactly like the firmware does.
                model.on_basemap_decoded(decoded_ok);
                if (model.take_basemap_ready_event()) {
                    basemap_decode_ms = now_ms() - basemap_decode_start;
                    send(tpath::make_basemap_ready(basemap_id,
                                                   static_cast<uint16_t>(basemap_decode_ms),
                                                   true));
                    std::printf("watch_sim: BASEMAP_READY (decoded, %u ms)\n",
                                static_cast<unsigned>(basemap_decode_ms));
                    std::fflush(stdout);
                } else if (!decoded_ok) {
                    send(tpath::make_error(TPATH_ERR_JPEG_DECODE, 0,
                                           "the basemap could not be decoded"));
                    std::printf("watch_sim: basemap decode failed\n");
                    std::fflush(stdout);
                }
            }
        }

        // The demo has no real phone behind it, so the hazard frame is
        // injected here. It goes through the same on_frame() path a real
        // HAZARD would take.
        if (!hazard_sent && opt.hazard_after_ms > 0 &&
            now_ms() - start >= static_cast<uint32_t>(opt.hazard_after_ms)) {
            hazard_sent = true;
            model.on_frame(tpath::make_hazard(TPATH_HAZARD_SPEED_CAMERA, 50, 250,
                                              385050000, -122200000));
            std::printf("watch_sim: HAZARD injected (speed camera, 250 m, 50 km/h)\n");
            std::fflush(stdout);
        }

        const uint32_t t = now_ms();
        model.tick(t);

        // Periodic state report and liveness ping, exactly like the firmware.
        if (t - last_state_sent >= 1000) {
            last_state_sent = t;
            tpath::StateMsg st;
            st.state = static_cast<uint8_t>(model.state());
            st.reason = 0;
            st.battery_pct = 87;
            st.rssi_dbm = -61;
            st.free_psram_kb = 5120;
            st.free_dram_kb = 168;
            st.uptime_s = (t - start) / 1000u;
            send(tpath::make_state(st));
        }
        if (t - last_ping >= 5000) {
            last_ping = t;
            send(tpath::make_ping(0xA5A5A5A5u));
        }

        // Report a state change immediately and a full snapshot every
        // 250 ms. Reporting only on a timer would step over the short-lived
        // states (BASEMAP_LOADING lasts as long as the basemap transfer).
        const char * state = nav::state_name(model.state());
        const bool changed = (last_state_name_ == nullptr) ||
                             (std::strcmp(last_state_name_, state) != 0);
        if (changed || t - last_state_print >= 250) {
            last_state_print = t;
            last_state_name_ = state;
            const nav::StepInfo * s = model.next_step();
            std::printf(
                "STATE %s route=%d fix=%d progress=%d remaining=%d offroute=%d "
                "next=%d nextdist=%d eta=%d basemap=%d\n",
                nav::state_name(model.state()), model.has_route() ? 1 : 0,
                model.has_fix() ? 1 : 0,
                static_cast<int>(model.progress_m()),
                static_cast<int>(model.remaining_m()),
                static_cast<int>(model.off_route_m()),
                s ? static_cast<int>(s->index) : -1,
                static_cast<int>(model.distance_to_next_step_m()),
                static_cast<int>(model.eta_s()),
                basemap_ready ? 1 : 0);
            std::fflush(stdout);
        }

        if (t - last_png >= static_cast<uint32_t>(opt.png_interval_ms)) {
            last_png = t;

            // --- view transform ------------------------------------------
            //
            // The basemap's own bounds are the projection contract: the
            // phone baked the route into that image, and the watch has to
            // place the marker on it using the same bounds.
            ViewTransform view;
            geo::Bounds bounds = model.display_bounds();
            int map_w = kPanel;
            int map_h = kPanel;
            if (basemap_ready) {
                bounds = model.basemap().bounds;
                map_w = basemap.width();
                map_h = basemap.height();
            }
            view.map_width = map_w;
            view.map_height = map_h;
            view.focus_x = kPanel / 2;
            view.focus_y = 238;  // the middle of the area between the HUD bands

            view.follow = (model.view_mode() == TPATH_VIEW_FOLLOW) &&
                          model.has_fix() && basemap_ready;
            if (view.follow) {
                // Where the current position falls inside the basemap.
                int bx = 0, by = 0;
                if (geo::project_e7(bounds, map_w, map_h, model.position(), &bx, &by)) {
                    view.offset_x = view.focus_x - bx;
                    view.offset_y = view.focus_y - by;
                    // Never scroll the map out of sight: the basemap always
                    // covers the panel, and the marker drifts towards the
                    // edge when it cannot stay in the middle.
                    if (map_w <= kPanel) {
                        view.offset_x = (kPanel - map_w) / 2;
                    } else {
                        view.offset_x = std::max(kPanel - map_w, std::min(0, view.offset_x));
                    }
                    if (map_h <= kPanel) {
                        view.offset_y = (kPanel - map_h) / 2;
                    } else {
                        view.offset_y = std::max(kPanel - map_h, std::min(0, view.offset_y));
                    }
                } else {
                    view.follow = false;
                }
            }

            // Project a coordinate into panel space.
            auto to_screen = [&](const geo::PointE7 & p, int * sx, int * sy) {
                if (view.follow) {
                    int x = 0, y = 0;
                    if (!geo::project_e7(bounds, map_w, map_h, p, &x, &y)) {
                        return false;
                    }
                    *sx = x + view.offset_x;
                    *sy = y + view.offset_y;
                    return true;
                }
                return geo::project_e7(bounds, kPanel, kPanel, p, sx, sy);
            };

            fb.clear(kPanelBg);
            if (basemap_ready) {
                if (view.follow) {
                    fb.blit_at(basemap.pixels(), map_w, map_h, view.offset_x,
                               view.offset_y);
                } else {
                    fb.blit_scaled(basemap.pixels(), map_w, map_h);
                }
            }

            // The route is drawn by the watch only when the phone did not
            // bake it into the basemap.
            if (model.has_route() && model.route_is_geometry_only()) {
                const std::vector<geo::PointE7> & pts = model.route();
                std::vector<int> xs;
                std::vector<int> ys;
                xs.reserve(pts.size());
                ys.reserve(pts.size());
                for (const geo::PointE7 & p : pts) {
                    int x = 0, y = 0;
                    if (!to_screen(p, &x, &y)) {
                        xs.clear();
                        ys.clear();
                        continue;
                    }
                    xs.push_back(x);
                    ys.push_back(y);
                }
                // Two passes: the wide glow for every segment first, then the
                // bright core. Drawing them per segment would let the next
                // segment's glow paint over the previous core and bead the
                // line at every joint.
                for (size_t i = 1; i < xs.size(); ++i) {
                    fb.draw_thick_line(xs[i - 1], ys[i - 1], xs[i], ys[i], 8,
                                       kRouteGlow);
                }
                for (size_t i = 1; i < xs.size(); ++i) {
                    fb.draw_thick_line(xs[i - 1], ys[i - 1], xs[i], ys[i], 4,
                                       kRouteBlue);
                }
            }

            // Marker.
            if (model.has_fix()) {
                int x = 0, y = 0;
                if (to_screen(model.position(), &x, &y)) {
                    draw_marker(fb, x, y, model.bearing_deg_x10() / 10.0, true);
                }
            }

            // --- HUD -------------------------------------------------------
            const nav::StepInfo * s = model.next_step();

            // Upper pill: the next manoeuvre and the distance to it. Its width
            // comes from the chord of the round panel at this height, so the
            // text can never sit outside the visible disc.
            const int top_y = kPanel / 2 - kPanelRadius + kPillInset;
            const int top_w = pill_width(top_y, kTopPillHeight);
            draw_pill(fb, top_y, kTopPillHeight);
            if (s) {
                draw_maneuver(fb, kPanel / 2 - top_w / 2 + 14 + 28,
                              top_y + 6 + 28, s->maneuver, kText);
                const double d = model.distance_to_next_step_m();
                const std::string dist = geo::format_distance_m(d < 0 ? 0 : d);
                fb.draw_text(kPanel / 2 - top_w / 2 + 14 + 56 + 10, top_y + 22,
                             dist, kText, 3);
                if (!s->text.empty()) {
                    // Long instructions are clipped to the pill's width.
                    std::string t = s->text;
                    const int max_chars = std::max(8, (top_w - 28) / 6);
                    if (static_cast<int>(t.size()) > max_chars) {
                        t = t.substr(0, max_chars);
                    }
                    fb.draw_text_centred(kPanel / 2, top_y + kTopPillHeight - 22,
                                         t, kTextDim, 1);
                }
            } else {
                fb.draw_text_centred(kPanel / 2, top_y + 36, "NO ROUTE",
                                     kTextDim, 2);
            }

            // Lower pill: what is left, the ETA and the link state. A hazard
            // takes the whole pill, exactly as nav_face.cpp does it.
            const int bottom_y =
                kPanel / 2 + kPanelRadius - kPillInset - kBottomPillHeight;
            draw_pill(fb, bottom_y, kBottomPillHeight);
            const tpath::Hazard & hz = model.hazard();
            if (hz.kind != TPATH_HAZARD_NONE) {
                char alert[48];
                std::snprintf(alert, sizeof(alert), "CAMERA %u m",
                              static_cast<unsigned>(hz.distance_m));
                char limit[32];
                if (hz.speed_limit_kmh > 0) {
                    std::snprintf(limit, sizeof(limit), "LIMIT %u km/h",
                                  static_cast<unsigned>(hz.speed_limit_kmh));
                } else {
                    std::snprintf(limit, sizeof(limit), "SPEED CAMERA");
                }
                // The glyph and the two lines are centred as one group, the
                // same way nav_face.cpp lays them out: a group wider than the
                // pill falls back to the left padding.
                const int bottom_w = pill_width(bottom_y, kBottomPillHeight);
                const int pill_left = kPanel / 2 - bottom_w / 2;
                const int text_w = std::max(render::text_width(alert, 2),
                                            render::text_width(limit, 1));
                const int group = kHazardGlyphW + kHazardGap + text_w;
                const int left =
                    pill_left + std::max(kPillPadding, (bottom_w - group) / 2);
                const int text_x = left + kHazardGlyphW + kHazardGap;
                draw_camera_glyph(fb, left + kHazardGlyphW / 2, bottom_y + 29,
                                  kHazard);
                fb.draw_text(text_x, bottom_y + 10, alert, kText, 2);
                fb.draw_text(text_x, bottom_y + 40, limit, kHazard, 1);
            } else {
                char line1[96];
                std::snprintf(line1, sizeof(line1), "%s  -  %s",
                              geo::format_distance_m(model.remaining_m()).c_str(),
                              geo::format_duration_s(model.eta_s()).c_str());
                fb.draw_text_centred(kPanel / 2, bottom_y + 10, line1, kText, 2);
                if (model.off_route(60.0)) {
                    fb.draw_text_centred(kPanel / 2, bottom_y + 40, "OFF ROUTE",
                                         kWarn, 1);
                } else {
                    fb.draw_text_centred(kPanel / 2, bottom_y + 40,
                                         nav::state_name(model.state()), kTextDim,
                                         1);
                }
            }

            if (model.state() == nav::State::Degraded) {
                fb.draw_text_centred(kPanel / 2, 210, "NO FIX", kWarn, 2);
            }
            if (model.state() == nav::State::BasemapLoading) {
                fb.draw_text_centred(kPanel / 2, 210, "LOADING MAP", kTextDim, 2);
            }

            // The panel is round: anything outside the disc is simply not
            // there on the watch. Mask it so a frame cannot look acceptable
            // while the real display would cut it off.
            fb.mask_round(kPanel / 2, kPanel / 2, kPanelRadius);

            char path[512];
            std::snprintf(path, sizeof(path), "%s/frame_%04d.png",
                          opt.out_dir.c_str(), png_index++);
            if (!fb.write_png(path) && !opt.quiet) {
                std::fprintf(stderr, "watch_sim: cannot write %s\n", path);
            }
        }
    }

    link.close();
    std::printf("watch_sim: finished, wrote %d frames to %s\n", png_index,
                opt.out_dir.c_str());
    return 0;
}
