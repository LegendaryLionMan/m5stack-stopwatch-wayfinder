// main_native.cpp — desktop simulator for the M5Stack StopWatch navigation
// firmware.
//
// Speaks TPATH/1 over a TCP socket (the firmware speaks it over BLE), runs
// the *same* navigation model, geometry, and route rasterizer, and renders the
// resulting 468x468 motorcycle mini-navigator screen to PNG.
//
//   ./watch_sim --host 127.0.0.1 --port 5555 --out-dir out --duration-ms 20000
//
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#include "geo.h"
#include "nav_model.h"
#include "raster.h"
#include "renderer.h"
#include "tpath.h"
#include "tpath_transport.h"

namespace {

constexpr int kPanel = 468;
constexpr int kPanelRadius = kPanel / 2 - 1;
constexpr double kPi = 3.14159265358979323846;

// --- Palette (mirrors firmware/src/ui/nav_face.cpp) -------------------------
constexpr uint16_t kMapBackground = render::rgb565(0xED, 0xF0, 0xF6);
constexpr uint16_t kDarkCard = render::rgb565(0x1A, 0x1E, 0x26);
constexpr uint16_t kDarkBorder = render::rgb565(0x36, 0x40, 0x52);
constexpr uint16_t kRoyalBlue = render::rgb565(0x1D, 0x63, 0xED);
constexpr uint16_t kSignRed = render::rgb565(0xDC, 0x26, 0x26);
constexpr uint16_t kSignText = render::rgb565(0x11, 0x18, 0x27);
constexpr uint16_t kHazardAmber = render::rgb565(0xFF, 0xB0, 0x20);
constexpr uint16_t kOffRoute = render::rgb565(0xFF, 0x6B, 0x35);
constexpr uint16_t kStreetText = render::rgb565(0xE5, 0xE9, 0xF0);
constexpr uint16_t kFooterDim = render::rgb565(0x9C, 0xA3, 0xAF);
constexpr uint16_t kPuckBorder = render::rgb565(0xB6, 0xC2, 0xD4);
constexpr uint16_t kShadow = render::rgb565(0x0F, 0x17, 0x2A);
constexpr uint16_t kWhite = 0xFFFF;

// --- Geometry (mirrors firmware/src/ui/nav_face.cpp) ------------------------
constexpr int kClockWidth = 88;
constexpr int kClockHeight = 30;
constexpr int kClockTopInset = 18;

constexpr int kCardHeight = 114;
constexpr int kCardBottomInset = 39;
constexpr int kCardMaxWidth = 276;
constexpr int kCardMargin = 8;
constexpr int kCardRadius = 28;
constexpr int kCardArrowGap = 10;
constexpr int kCardPadX = 16;

constexpr int kLimitSize = 64;
constexpr int kLimitBorder = 6;
constexpr int kLimitDistHeight = 22;

constexpr int kPuckRadius = 19;
constexpr int kIconSize = 48;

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

struct Pt {
    double x;
    double y;
};

void draw_arrow_head(render::Framebuffer & fb, double tip_x, double tip_y,
                     double dir_deg, double length, double half_w,
                     uint16_t colour)
{
    const double a = dir_deg * kPi / 180.0;
    const double ux = std::cos(a);
    const double uy = std::sin(a);
    const double nx = -uy;
    const double ny = ux;
    const double bx = tip_x - ux * length;
    const double by = tip_y - uy * length;
    fb.fill_triangle(static_cast<int>(std::lround(tip_x)),
                     static_cast<int>(std::lround(tip_y)),
                     static_cast<int>(std::lround(bx + nx * half_w)),
                     static_cast<int>(std::lround(by + ny * half_w)),
                     static_cast<int>(std::lround(bx - nx * half_w)),
                     static_cast<int>(std::lround(by - ny * half_w)), colour);
}

void draw_arrow_path(render::Framebuffer & fb, int ox, int oy, const Pt * pts,
                     int count, int thickness, uint16_t colour)
{
    if (count < 2) {
        return;
    }
    const Pt & tip = pts[count - 1];
    const Pt & prev = pts[count - 2];
    const double dx = tip.x - prev.x;
    const double dy = tip.y - prev.y;
    const double seg_len = std::max(1e-6, std::hypot(dx, dy));
    const double ux = dx / seg_len;
    const double uy = dy / seg_len;
    const double dir = std::atan2(dy, dx) * 180.0 / kPi;

    for (int i = 1; i < count - 1; ++i) {
        fb.draw_thick_line(ox + static_cast<int>(std::lround(pts[i - 1].x)),
                           oy + static_cast<int>(std::lround(pts[i - 1].y)),
                           ox + static_cast<int>(std::lround(pts[i].x)),
                           oy + static_cast<int>(std::lround(pts[i].y)),
                           thickness, colour);
    }
    const double end_x = tip.x - ux * 7.0;
    const double end_y = tip.y - uy * 7.0;
    fb.draw_thick_line(ox + static_cast<int>(std::lround(prev.x)),
                       oy + static_cast<int>(std::lround(prev.y)),
                       ox + static_cast<int>(std::lround(end_x)),
                       oy + static_cast<int>(std::lround(end_y)),
                       thickness, colour);
    draw_arrow_head(fb, ox + tip.x, oy + tip.y, dir, 13.0, 9.5, colour);
}

/// Bold white maneuver arrow mirroring draw_maneuver_a8 in nav_face.cpp.
void draw_maneuver(render::Framebuffer & fb, int left_x, int top_y,
                   uint8_t code, uint16_t colour)
{
    const double c = (kIconSize - 1) * 0.5;
    const int t = 6;

    const Pt straight[] = {{c, c + 17}, {c, c - 17}};
    const Pt left[] = {{c + 9, c + 16}, {c + 9, c - 2}, {c - 15, c - 2}};
    const Pt right[] = {{c - 9, c + 16}, {c - 9, c - 2}, {c + 15, c - 2}};
    const Pt slight_left[] = {{c + 9, c + 16}, {c + 9, c + 3}, {c - 12, c - 15}};
    const Pt slight_right[] = {{c - 9, c + 16}, {c - 9, c + 3}, {c + 12, c - 15}};
    const Pt sharp_left[] = {{c + 11, c + 16}, {c + 11, c + 4}, {c - 2, c + 4}, {c - 11, c - 16}};
    const Pt sharp_right[] = {{c - 11, c + 16}, {c - 11, c + 4}, {c + 2, c + 4}, {c + 11, c - 16}};
    const Pt uturn[] = {{c - 9, c + 16}, {c - 9, c - 9}, {c + 9, c - 9}, {c + 9, c + 14}};
    const Pt merge[] = {{c - 13, c + 16}, {c, c}, {c, c - 17}};
    const Pt ramp[] = {{c - 9, c + 16}, {c - 9, c + 4}, {c + 13, c - 15}};

    const int cx = left_x + static_cast<int>(std::lround(c));
    const int cy = top_y + static_cast<int>(std::lround(c));

    switch (code) {
    case TPATH_MAN_ARRIVE:
        fb.stroke_circle_thick(cx, cy, 15, 5, colour);
        fb.fill_circle(cx, cy, 6, colour);
        return;
    case TPATH_MAN_ROUNDABOUT_ENTER:
    case TPATH_MAN_ROUNDABOUT_EXIT:
        fb.stroke_circle_thick(cx, cy - 2, 11, 4, colour);
        fb.draw_thick_line(cx, cy + 17, cx, cy + 9, t, colour);
        draw_arrow_head(fb, cx + 16, cy - 2, 0.0, 11.0, 8.0, colour);
        return;
    case TPATH_MAN_FERRY:
        fb.draw_thick_line(cx - 14, cy - 6, cx + 14, cy - 6, t, colour);
        fb.draw_thick_line(cx - 14, cy + 6, cx + 14, cy + 6, t, colour);
        return;
    case TPATH_MAN_UTURN:
        draw_arrow_path(fb, left_x, top_y, uturn, 4, t, colour);
        return;
    case TPATH_MAN_TURN_LEFT:
    case TPATH_MAN_FORK_LEFT:
    case TPATH_MAN_KEEP_LEFT:
        draw_arrow_path(fb, left_x, top_y, left, 3, t, colour);
        return;
    case TPATH_MAN_TURN_RIGHT:
    case TPATH_MAN_FORK_RIGHT:
    case TPATH_MAN_KEEP_RIGHT:
        draw_arrow_path(fb, left_x, top_y, right, 3, t, colour);
        return;
    case TPATH_MAN_SLIGHT_LEFT:
        draw_arrow_path(fb, left_x, top_y, slight_left, 3, t, colour);
        return;
    case TPATH_MAN_SLIGHT_RIGHT:
        draw_arrow_path(fb, left_x, top_y, slight_right, 3, t, colour);
        return;
    case TPATH_MAN_SHARP_LEFT:
        draw_arrow_path(fb, left_x, top_y, sharp_left, 4, t, colour);
        return;
    case TPATH_MAN_SHARP_RIGHT:
        draw_arrow_path(fb, left_x, top_y, sharp_right, 4, t, colour);
        return;
    case TPATH_MAN_MERGE:
        draw_arrow_path(fb, left_x, top_y, merge, 3, t, colour);
        fb.draw_thick_line(left_x + static_cast<int>(c + 13),
                           top_y + static_cast<int>(c + 16), cx, cy, t, colour);
        return;
    case TPATH_MAN_ON_RAMP:
    case TPATH_MAN_OFF_RAMP:
        draw_arrow_path(fb, left_x, top_y, ramp, 3, t, colour);
        return;
    default:
        draw_arrow_path(fb, left_x, top_y, straight, 2, t, colour);
        return;
    }
}

/// Circular white navigation puck with soft shadow, slate rim, and rotated
/// filled royal-blue directional dart.
void draw_puck(render::Framebuffer & fb, int cx, int cy, double bearing_deg,
               bool valid)
{
    // Soft drop shadow
    fb.fill_circle_alpha(cx, cy + 3, kPuckRadius + 2, kShadow, 40);
    fb.fill_circle_alpha(cx, cy + 2, kPuckRadius + 1, kShadow, 70);
    // White puck body + slate border
    fb.fill_circle(cx, cy, kPuckRadius, kWhite);
    fb.stroke_circle_thick(cx, cy, kPuckRadius, 2, valid ? kPuckBorder : kFooterDim);

    const double rad = bearing_deg * kPi / 180.0;
    const double ux = std::sin(rad);
    const double uy = -std::cos(rad);
    const double nx = -uy;
    const double ny = ux;

    const double tip_x = cx + ux * 9.0;
    const double tip_y = cy + uy * 9.0;
    const double tail_l_x = cx - ux * 6.5 + nx * 6.5;
    const double tail_l_y = cy - uy * 6.5 + ny * 6.5;
    const double tail_r_x = cx - ux * 6.5 - nx * 6.5;
    const double tail_r_y = cy - uy * 6.5 - ny * 6.5;
    const double notch_x = cx - ux * 3.0;
    const double notch_y = cy - uy * 3.0;

    const uint16_t dart_col = valid ? kRoyalBlue : kFooterDim;
    fb.fill_triangle(static_cast<int>(std::lround(tip_x)),
                     static_cast<int>(std::lround(tip_y)),
                     static_cast<int>(std::lround(tail_l_x)),
                     static_cast<int>(std::lround(tail_l_y)),
                     static_cast<int>(std::lround(notch_x)),
                     static_cast<int>(std::lround(notch_y)), dart_col);
    fb.fill_triangle(static_cast<int>(std::lround(tip_x)),
                     static_cast<int>(std::lround(tip_y)),
                     static_cast<int>(std::lround(notch_x)),
                     static_cast<int>(std::lround(notch_y)),
                     static_cast<int>(std::lround(tail_r_x)),
                     static_cast<int>(std::lround(tail_r_y)), dart_col);
}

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
    return std::min(kCardMaxWidth, 2 * half - 2 * kCardMargin);
}

void format_clock(const nav::Model & model, char * out, size_t out_len)
{
    const uint32_t fix_ts = model.fix_unix_time();
    if (fix_ts >= 1577836800u) {
        const std::time_t ft = static_cast<std::time_t>(fix_ts);
        struct tm * tm_utc = std::gmtime(&ft);
        if (tm_utc != nullptr) {
            std::snprintf(out, out_len, "%02d:%02d", tm_utc->tm_hour,
                          tm_utc->tm_min);
            return;
        }
    }
    std::snprintf(out, out_len, "--:--");
}

void draw_clock_pill(render::Framebuffer & fb, const nav::Model & model)
{
    const int cx = kPanel / 2;
    const int y = kPanel / 2 - kPanelRadius + kClockTopInset;
    const int x = cx - kClockWidth / 2;
    fb.fill_rounded_rect_alpha(x, y, kClockWidth, kClockHeight, kClockHeight / 2,
                               kDarkCard, 215);
    fb.stroke_rounded_rect(x, y, kClockWidth, kClockHeight, kClockHeight / 2,
                           kDarkBorder);
    char buf[16];
    format_clock(model, buf, sizeof(buf));
    fb.draw_text_centred(cx, y + 8, buf, kWhite, 2);
}

void draw_speed_limit_badge(render::Framebuffer & fb, const tpath::Hazard & hz)
{
    if (hz.kind == TPATH_HAZARD_NONE) {
        return;
    }
    const int cx = kPanel / 2 - 142;
    const int cy = kPanel / 2 - 110;
    const int r = kLimitSize / 2;

    // Soft shadow
    fb.fill_circle_alpha(cx, cy + 3, r + 2, kShadow, 40);
    fb.fill_circle_alpha(cx, cy + 2, r + 1, kShadow, 70);
    // White circle + thick European red ring
    fb.fill_circle(cx, cy, r, kWhite);
    fb.stroke_circle_thick(cx, cy, r, kLimitBorder, kSignRed);

    char num[16];
    if (hz.speed_limit_kmh > 0) {
        std::snprintf(num, sizeof(num), "%u",
                      static_cast<unsigned>(hz.speed_limit_kmh));
        const int scale = (hz.speed_limit_kmh >= 100) ? 2 : 3;
        const int ty = cy - (7 * scale) / 2;
        fb.draw_text_centred(cx, ty, num, kSignText, scale);
    } else {
        fb.draw_text_centred(cx, cy - 7, "CAM", kSignRed, 2);
    }

    if (hz.distance_m > 0) {
        const int dx = cx - r;
        const int dy = cy + r + 2;
        fb.fill_rounded_rect_alpha(dx, dy, kLimitSize, kLimitDistHeight,
                                   kLimitDistHeight / 2, kDarkCard, 220);
        fb.stroke_rounded_rect(dx, dy, kLimitSize, kLimitDistHeight,
                               kLimitDistHeight / 2, kDarkBorder);
        char dist[20];
        std::snprintf(dist, sizeof(dist), "%u m",
                      static_cast<unsigned>(hz.distance_m));
        fb.draw_text_centred(cx, dy + 7, dist, kHazardAmber, 1);
    }
}

struct ViewTransform {
    bool follow = false;
    int offset_x = 0;
    int offset_y = 0;
    int map_width = 0;
    int map_height = 0;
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
            if (have_ack) {
                const uint16_t delta = static_cast<uint16_t>(f.seq - ack_seq);
                if (delta > 0 && delta < 32) {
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

            const int card_y = kPanel / 2 + kPanelRadius - kCardBottomInset - kCardHeight;
            const int card_w = pill_width(card_y, kCardHeight);
            const int card_x = kPanel / 2 - card_w / 2;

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
            view.focus_y = card_y - 66;  // lower-center forward lookahead (248)

            view.follow = (model.view_mode() == TPATH_VIEW_FOLLOW) &&
                          model.has_fix() && basemap_ready;
            if (view.follow) {
                int bx = 0, by = 0;
                if (geo::project_e7(bounds, map_w, map_h, model.position(), &bx, &by)) {
                    view.offset_x = view.focus_x - bx;
                    view.offset_y = view.focus_y - by;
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

            fb.clear(kMapBackground);
            if (basemap_ready) {
                if (view.follow) {
                    fb.blit_at(basemap.pixels(), map_w, map_h, view.offset_x,
                               view.offset_y);
                } else {
                    fb.blit_scaled(basemap.pixels(), map_w, map_h);
                }
            }

            // Bold royal-blue route polyline with crisp white corner chevrons
            // (shared core rasterizer, identical to firmware).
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
                const int route_scale = (view.follow && map_w >= 800) ? 2 : 1;
                raster::draw_route_with_chevrons(fb.pixels(), fb.width(),
                                                 fb.height(), xs.data(),
                                                 ys.data(), xs.size(),
                                                 route_scale);
            }

            // Circular white navigation puck with royal-blue directional arrow.
            if (model.has_fix()) {
                int x = 0, y = 0;
                if (to_screen(model.position(), &x, &y)) {
                    draw_puck(fb, x, y, model.bearing_deg_x10() / 10.0, true);
                }
            }

            // Compact top-center clock pill.
            draw_clock_pill(fb, model);

            // Floating European circular speed-limit badge + amber distance pill.
            draw_speed_limit_badge(fb, model.hazard());

            // High-contrast dark translucent bottom turn-by-turn card.
            fb.fill_rounded_rect_alpha(card_x, card_y, card_w, kCardHeight,
                                       kCardRadius, kDarkCard, 225);
            fb.stroke_rounded_rect(card_x, card_y, card_w, kCardHeight,
                                   kCardRadius, kDarkBorder);

            const nav::StepInfo * s = model.next_step();
            if (s) {
                const double d = model.distance_to_next_step_m();
                const std::string dist = geo::format_distance_m(d < 0 ? 0 : d);
                const int dist_w = render::text_width(dist, 3);
                const int inner_w = card_w - 2 * kCardPadX;
                const int group_w = kIconSize + kCardArrowGap + dist_w;
                const int start_x = card_x + kCardPadX + std::max(0, (inner_w - group_w) / 2);

                draw_maneuver(fb, start_x, card_y + 10, s->maneuver, kWhite);
                fb.draw_text(start_x + kIconSize + kCardArrowGap, card_y + 24,
                             dist, kWhite, 3);

                if (!s->text.empty()) {
                    std::string t = s->text;
                    const int fit2 = (card_w - 28) / 12;
                    const int scale = (static_cast<int>(t.size()) <= fit2) ? 2 : 1;
                    const int max_chars = std::max(10, (card_w - 28) / (6 * scale));
                    if (static_cast<int>(t.size()) > max_chars) {
                        t = t.substr(0, max_chars - 2) + "..";
                    }
                    const int ty = (scale == 2) ? (card_y + 66) : (card_y + 69);
                    fb.draw_text_centred(kPanel / 2, ty, t, kStreetText, scale);
                }
            } else {
                draw_maneuver(fb, card_x + kCardPadX + 18, card_y + 10,
                              TPATH_MAN_STRAIGHT, kFooterDim);
                fb.draw_text(card_x + kCardPadX + 76, card_y + 24, "--", kWhite, 3);
                fb.draw_text_centred(kPanel / 2, card_y + 69, "Waiting for route",
                                     kStreetText, 1);
            }

            // Footer: OFF ROUTE / NO FIX or compact remaining · ETA.
            const bool off_route = model.off_route(60.0);
            const bool no_fix = model.state() == nav::State::Degraded && !off_route;
            char footer[64];
            uint16_t footer_col = kFooterDim;
            if (off_route) {
                std::snprintf(footer, sizeof(footer), "OFF ROUTE");
                footer_col = kOffRoute;
            } else if (no_fix) {
                std::snprintf(footer, sizeof(footer), "NO FIX");
                footer_col = kOffRoute;
            } else {
                std::snprintf(footer, sizeof(footer), "%s - %s",
                              geo::format_distance_m(model.remaining_m()).c_str(),
                              geo::format_duration_s(model.eta_s()).c_str());
            }
            fb.draw_text_centred(kPanel / 2, card_y + 92, footer, footer_col, 1);

            if (model.state() == nav::State::BasemapLoading) {
                fb.fill_rounded_rect_alpha(kPanel / 2 - 74, 198, 148, 30, 15,
                                           kDarkCard, 220);
                fb.draw_text_centred(kPanel / 2, 209, "LOADING MAP", kWhite, 1);
            }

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
