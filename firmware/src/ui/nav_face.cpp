// nav_face.cpp — 4-mode production LVGL navigation screen for 468x468 AMOLED.
//
// SPDX-License-Identifier: MIT
#include "ui/nav_face.h"

#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "raster.h"

namespace watch {
namespace ui {
namespace {

constexpr uint16_t kMapBackgroundDay = raster::rgb565(0xED, 0xF0, 0xF6);
constexpr uint16_t kMapBackgroundNight = raster::rgb565(0x0F, 0x17, 0x2A);

// --- Shared palette ---------------------------------------------------------
constexpr uint32_t kDarkCardHex = 0x1A1E26u;
constexpr uint32_t kDarkBorderHex = 0x364052u;
constexpr uint32_t kNightCardHex = 0x0A0F1Au;
constexpr uint32_t kNightBorderHex = 0x2563EBu;
constexpr uint32_t kRoyalBlueHex = 0x1D63EDu;
constexpr uint32_t kSkyBlueHex = 0x38BDF8u;
constexpr uint32_t kSignRedHex = 0xDC2626u;
constexpr uint32_t kSignTextHex = 0x111827u;
constexpr uint32_t kHazardAmberHex = 0xFFB020u;
constexpr uint32_t kOffRouteHex = 0xFF6B35u;
constexpr uint32_t kStreetHex = 0xE5E9F0u;
constexpr uint32_t kFooterDimHex = 0x9CA3AFu;
constexpr uint32_t kPuckBorderHex = 0xB6C2D4u;
constexpr uint32_t kShadowHex = 0x0F172Au;

// Green Glance palette (Google Maps dark teal).
constexpr uint32_t kTealCardHex = 0x0A5C4Du;
constexpr uint32_t kTealBorderHex = 0x10B981u;
constexpr uint32_t kTealThenHex = 0x074338u;
constexpr uint32_t kTealTextHex = 0xE6FFF9u;
constexpr uint32_t kEmeraldBrightHex = 0x34D399u;

// Standby, compass & cockpit palette.
constexpr uint32_t kStandbyBgHex = 0x0B1220u;
constexpr uint32_t kStandbyEmblemBgHex = 0x132038u;
constexpr uint32_t kStandbyPillBgHex = 0x152238u;
constexpr uint32_t kStandbyAccentHex = 0x2563EBu;
constexpr uint32_t kStandbyLightBlueHex = 0x60A5FAu;
constexpr uint32_t kStandbyPillTextHex = 0x93C5FDu;
constexpr uint32_t kStandbyHintHex = 0x94A3B8u;
constexpr uint32_t kStandbyBleHex = 0x64748Bu;
constexpr uint32_t kRedNorthHex = 0xEF4444u;
constexpr uint32_t kAmberWarnHex = 0xF59E0Bu;
constexpr uint32_t kEmeraldHex = 0x10B981u;

// RGB565 constants for fast direct-rendered instrument faces.
constexpr uint16_t kRgbBlack = 0x0000u;
constexpr uint16_t kRgbWhite = 0xFFFFu;
constexpr uint16_t kRgbNavyDial = raster::rgb565(0x07, 0x0D, 0x19);
constexpr uint16_t kRgbBezelOuter = raster::rgb565(0x28, 0x48, 0x70);
constexpr uint16_t kRgbBezelInner = raster::rgb565(0x16, 0x28, 0x42);
constexpr uint16_t kRgbBezelSubtle = raster::rgb565(0x0F, 0x1E, 0x33);
constexpr uint16_t kRgbTickMajor = raster::rgb565(0xE2, 0xE8, 0xF0);
constexpr uint16_t kRgbTickMid = raster::rgb565(0x64, 0x74, 0x8B);
constexpr uint16_t kRgbTickMinor = raster::rgb565(0x33, 0x41, 0x55);
constexpr uint16_t kRgbRedNorth = raster::rgb565(0xEF, 0x44, 0x44);
constexpr uint16_t kRgbSkyBlue = raster::rgb565(0x38, 0xBD, 0xF8);
constexpr uint16_t kRgbAmber = raster::rgb565(0xF5, 0x9E, 0x0B);
constexpr uint16_t kRgbTrack = raster::rgb565(0x1E, 0x29, 0x3B);

// --- Round-panel layout geometry -------------------------------------------
constexpr int kClockWidth = 88;
constexpr int kClockHeight = 30;
constexpr int kClockTopInset = 24;

constexpr int kCardHeight = 114;
constexpr int kCardBottomInset = 39;
constexpr int kCardMaxWidth = 276;
constexpr int kCardMinWidth = 176;
constexpr int kCardMargin = 8;
constexpr int kCardRadius = 28;
constexpr int kCardArrowGap = 10;
constexpr int kCardPadX = 16;

constexpr int kLimitSize = 64;
constexpr int kLimitBorder = 6;
constexpr int kLimitDistHeight = 22;

constexpr int kPuckSize = 38;
constexpr int kPuckBorder = 2;
constexpr int kPuckArrowSize = 24;
constexpr int kStandbyEmblemSize = 88;
constexpr int kStandbyEmblemBorder = 2;
constexpr int kStandbyDartSize = 48;
constexpr int kStandbyPillW = 214;
constexpr int kStandbyPillH = 36;

constexpr int kTelemBtnW = 104;
constexpr int kTelemBtnH = 48;
constexpr int kTelemBtnGap = 8;
constexpr int kTelemBtnY = 300;

constexpr double kPi = 3.14159265358979323846;

double zoom_scale_for_step(int step)
{
    static constexpr double kScales[5] = {0.68, 0.84, 1.0, 1.45, 2.10};
    const int idx = std::max(0, std::min(4, step + 2));
    return kScales[idx];
}

const char * zoom_label_for_step(int step)
{
    static constexpr const char * kLabels[5] = {"0.7x", "0.8x", "1.0x", "1.5x", "2.1x"};
    const int idx = std::max(0, std::min(4, step + 2));
    return kLabels[idx];
}

// --- A8 alpha-mask drawing helpers ------------------------------------------

inline void put_a8(uint8_t * px, int size_w, int size_h, int x, int y, uint8_t a)
{
    if (x < 0 || y < 0 || x >= size_w || y >= size_h) {
        return;
    }
    uint8_t & dst = px[static_cast<size_t>(y) * size_w + x];
    if (a > dst) {
        dst = a;
    }
}

void disc_a8_wh(uint8_t * px, int w, int h, double cx, double cy, double r)
{
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - r - 1.0)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + r + 1.0)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - r - 1.0)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(cy + r + 1.0)));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double d = std::hypot(x - cx, y - cy);
            if (d <= r - 0.5) {
                put_a8(px, w, h, x, y, 255);
            } else if (d < r + 0.5) {
                put_a8(px, w, h, x, y, static_cast<uint8_t>(std::lround((r + 0.5 - d) * 255.0)));
            }
        }
    }
}

void disc_a8(uint8_t * px, int size, double cx, double cy, double r)
{
    disc_a8_wh(px, size, size, cx, cy, r);
}

void ring_a8(uint8_t * px, int size, double cx, double cy, double r, double thickness)
{
    const double half = thickness * 0.5;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - r - half - 1.0)));
    const int x1 = std::min(size - 1, static_cast<int>(std::ceil(cx + r + half + 1.0)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - r - half - 1.0)));
    const int y1 = std::min(size - 1, static_cast<int>(std::ceil(cy + r + half + 1.0)));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double d = std::fabs(std::hypot(x - cx, y - cy) - r);
            if (d <= half - 0.5) {
                put_a8(px, size, size, x, y, 255);
            } else if (d < half + 0.5) {
                put_a8(px, size, size, x, y, static_cast<uint8_t>(std::lround((half + 0.5 - d) * 255.0)));
            }
        }
    }
}

void line_a8_wh(uint8_t * px, int w, int h, double x0, double y0,
                double x1, double y1, double thickness)
{
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    const double len2 = dx * dx + dy * dy;
    const double r = thickness * 0.5;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - r - 1.0)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + r + 1.0)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - r - 1.0)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + r + 1.0)));
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            double t = 0.0;
            if (len2 > 1e-6) {
                t = std::max(0.0, std::min(1.0, ((x - x0) * dx + (y - y0) * dy) / len2));
            }
            const double d = std::hypot(x - (x0 + t * dx), y - (y0 + t * dy));
            if (d <= r - 0.5) {
                put_a8(px, w, h, x, y, 255);
            } else if (d < r + 0.5) {
                put_a8(px, w, h, x, y, static_cast<uint8_t>(std::lround((r + 0.5 - d) * 255.0)));
            }
        }
    }
}

void line_a8(uint8_t * px, int size, double x0, double y0, double x1, double y1,
             double thickness)
{
    line_a8_wh(px, size, size, x0, y0, x1, y1, thickness);
}

void triangle_a8(uint8_t * px, int size, double x0, double y0, double x1,
                 double y1, double x2, double y2)
{
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min({x0, x1, x2}) - 1.0)));
    const int max_x = std::min(size - 1, static_cast<int>(std::ceil(std::max({x0, x1, x2}) + 1.0)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min({y0, y1, y2}) - 1.0)));
    const int max_y = std::min(size - 1, static_cast<int>(std::ceil(std::max({y0, y1, y2}) + 1.0)));
    auto edge = [](double ax, double ay, double bx, double by, double px_, double py_) {
        return (px_ - ax) * (by - ay) - (py_ - ay) * (bx - ax);
    };
    const double area = edge(x0, y0, x1, y1, x2, y2);
    if (std::fabs(area) < 1e-6) {
        return;
    }
    const double sign = area > 0.0 ? 1.0 : -1.0;
    const double e0l = std::hypot(x1 - x0, y1 - y0);
    const double e1l = std::hypot(x2 - x1, y2 - y1);
    const double e2l = std::hypot(x0 - x2, y0 - y2);
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            const double d0 = (sign * edge(x0, y0, x1, y1, x, y)) / std::max(1e-6, e0l);
            const double d1 = (sign * edge(x1, y1, x2, y2, x, y)) / std::max(1e-6, e1l);
            const double d2 = (sign * edge(x2, y2, x0, y0, x, y)) / std::max(1e-6, e2l);
            const double dmin = std::min({d0, d1, d2});
            if (dmin >= 0.5) {
                put_a8(px, size, size, x, y, 255);
            } else if (dmin > -0.5) {
                put_a8(px, size, size, x, y, static_cast<uint8_t>(std::lround((dmin + 0.5) * 255.0)));
            }
        }
    }
}

struct Pt {
    double x;
    double y;
};

void arrow_head_a8(uint8_t * px, int size, double tip_x, double tip_y,
                   double dir_deg, double length, double half_w)
{
    const double a = dir_deg * kPi / 180.0;
    const double ux = std::cos(a);
    const double uy = std::sin(a);
    const double nx = -uy;
    const double ny = ux;
    const double bx = tip_x - ux * length;
    const double by = tip_y - uy * length;
    triangle_a8(px, size, tip_x, tip_y,
                bx + nx * half_w, by + ny * half_w,
                bx - nx * half_w, by - ny * half_w);
}

void arrow_path_a8(uint8_t * px, int size, const Pt * pts, int count,
                   double thickness, double head_len, double head_half_w)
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

    const double shaft_end_x = tip.x - ux * (head_len * 0.54);
    const double shaft_end_y = tip.y - uy * (head_len * 0.54);
    for (int i = 1; i < count - 1; ++i) {
        line_a8(px, size, pts[i - 1].x, pts[i - 1].y, pts[i].x, pts[i].y, thickness);
    }
    line_a8(px, size, prev.x, prev.y, shaft_end_x, shaft_end_y, thickness);
    arrow_head_a8(px, size, tip.x, tip.y, dir, head_len, head_half_w);
}

void draw_maneuver_a8(uint8_t * px, int size, uint8_t maneuver)
{
    const double s = static_cast<double>(size) / 48.0;
    const double c = (size - 1) * 0.5;
    const double t = std::max(2.2, 6.4 * s);
    const double hl = 13.5 * s;
    const double hw = 9.8 * s;

    const Pt straight[] = {{c, c + 17 * s}, {c, c - 17 * s}};
    const Pt left[] = {{c + 9 * s, c + 16 * s}, {c + 9 * s, c - 2 * s}, {c - 15 * s, c - 2 * s}};
    const Pt right[] = {{c - 9 * s, c + 16 * s}, {c - 9 * s, c - 2 * s}, {c + 15 * s, c - 2 * s}};
    const Pt slight_left[] = {{c + 9 * s, c + 16 * s}, {c + 9 * s, c + 3 * s}, {c - 12 * s, c - 15 * s}};
    const Pt slight_right[] = {{c - 9 * s, c + 16 * s}, {c - 9 * s, c + 3 * s}, {c + 12 * s, c - 15 * s}};
    const Pt sharp_left[] = {{c + 11 * s, c + 16 * s}, {c + 11 * s, c + 4 * s}, {c - 2 * s, c + 4 * s}, {c - 11 * s, c - 16 * s}};
    const Pt sharp_right[] = {{c - 11 * s, c + 16 * s}, {c - 11 * s, c + 4 * s}, {c + 2 * s, c + 4 * s}, {c + 11 * s, c - 16 * s}};
    const Pt uturn[] = {{c - 9 * s, c + 16 * s}, {c - 9 * s, c - 9 * s}, {c + 9 * s, c - 9 * s}, {c + 9 * s, c + 14 * s}};
    const Pt merge[] = {{c - 13 * s, c + 16 * s}, {c, c}, {c, c - 17 * s}};
    const Pt ramp[] = {{c - 9 * s, c + 16 * s}, {c - 9 * s, c + 4 * s}, {c + 13 * s, c - 15 * s}};

    switch (maneuver) {
    case TPATH_MAN_ARRIVE:
        ring_a8(px, size, c, c, 15.0 * s, std::max(2.0, 4.6 * s));
        disc_a8(px, size, c, c, 6.5 * s);
        return;
    case TPATH_MAN_ROUNDABOUT_ENTER:
    case TPATH_MAN_ROUNDABOUT_EXIT:
        ring_a8(px, size, c, c - 2.0 * s, 11.0 * s, std::max(2.0, 4.6 * s));
        line_a8(px, size, c, c + 17.0 * s, c, c + 9.0 * s, t);
        arrow_head_a8(px, size, c + 16.0 * s, c - 2.0 * s, 0.0, 11.0 * s, 8.0 * s);
        return;
    case TPATH_MAN_FERRY:
        line_a8(px, size, c - 14.0 * s, c - 6.0 * s, c + 14.0 * s, c - 6.0 * s, t);
        line_a8(px, size, c - 14.0 * s, c + 6.0 * s, c + 14.0 * s, c + 6.0 * s, t);
        return;
    case TPATH_MAN_UTURN:
        arrow_path_a8(px, size, uturn, 4, t, hl, hw);
        return;
    case TPATH_MAN_TURN_LEFT:
    case TPATH_MAN_FORK_LEFT:
    case TPATH_MAN_KEEP_LEFT:
        arrow_path_a8(px, size, left, 3, t, hl, hw);
        return;
    case TPATH_MAN_TURN_RIGHT:
    case TPATH_MAN_FORK_RIGHT:
    case TPATH_MAN_KEEP_RIGHT:
        arrow_path_a8(px, size, right, 3, t, hl, hw);
        return;
    case TPATH_MAN_SLIGHT_LEFT:
        arrow_path_a8(px, size, slight_left, 3, t, hl, hw);
        return;
    case TPATH_MAN_SLIGHT_RIGHT:
        arrow_path_a8(px, size, slight_right, 3, t, hl, hw);
        return;
    case TPATH_MAN_SHARP_LEFT:
        arrow_path_a8(px, size, sharp_left, 4, t, hl, hw);
        return;
    case TPATH_MAN_SHARP_RIGHT:
        arrow_path_a8(px, size, sharp_right, 4, t, hl, hw);
        return;
    case TPATH_MAN_MERGE:
        arrow_path_a8(px, size, merge, 3, t, hl, hw);
        line_a8(px, size, c + 13.0 * s, c + 16.0 * s, c, c, t);
        return;
    case TPATH_MAN_ON_RAMP:
    case TPATH_MAN_OFF_RAMP:
        arrow_path_a8(px, size, ramp, 3, t, hl, hw);
        return;
    default:
        arrow_path_a8(px, size, straight, 2, t, hl, hw);
        return;
    }
}

void draw_puck_dart_a8(uint8_t * px, int size, double bearing_deg)
{
    const double c = (size - 1) * 0.5;
    const double s = static_cast<double>(size) / 24.0;
    const double rad = bearing_deg * kPi / 180.0;
    const double ux = std::sin(rad);
    const double uy = -std::cos(rad);
    const double nx = -uy;
    const double ny = ux;

    // Single crisp dart shape with center spine overlap to eliminate any AA seam.
    const double tip_x = c + ux * 9.2 * s;
    const double tip_y = c + uy * 9.2 * s;
    const double tail_l_x = c - ux * 7.4 * s + nx * 7.0 * s;
    const double tail_l_y = c - uy * 7.4 * s + ny * 7.0 * s;
    const double tail_r_x = c - ux * 7.4 * s - nx * 7.0 * s;
    const double tail_r_y = c - uy * 7.4 * s - ny * 7.0 * s;
    const double notch_x = c - ux * 2.6 * s;
    const double notch_y = c - uy * 2.6 * s;

    triangle_a8(px, size, tip_x, tip_y, tail_l_x, tail_l_y, notch_x, notch_y);
    triangle_a8(px, size, tip_x, tip_y, notch_x, notch_y, tail_r_x, tail_r_y);
    line_a8(px, size, tip_x - ux * 1.6 * s, tip_y - uy * 1.6 * s,
            notch_x, notch_y, std::max(1.8, 1.4 * s));
}

// Crisp anti-aliased rounded 7-segment-style big numerals (56 px tall) so the
// Green Glance speedometer is readable from a full meter away.
void draw_big_glyph_a8(uint8_t * px, int buf_w, int buf_h, int x0, int y0, char ch)
{
    // Glyph box: 34 wide x 58 tall, bold 8.8 px stroke for 1 m legibility.
    constexpr double t = 8.8;
    const double lx = x0 + 4.5;
    const double rx = x0 + 29.5;
    const double ty = y0 + 5.0;
    const double my = y0 + 31.0;
    const double by = y0 + 57.0;

    auto seg = [&](int s) {
        switch (s) {
        case 0: line_a8_wh(px, buf_w, buf_h, lx + 2.0, ty, rx - 2.0, ty, t); break;         // top
        case 1: line_a8_wh(px, buf_w, buf_h, rx, ty + 2.0, rx, my - 2.0, t); break;         // upper-right
        case 2: line_a8_wh(px, buf_w, buf_h, rx, my + 2.0, rx, by - 2.0, t); break;         // lower-right
        case 3: line_a8_wh(px, buf_w, buf_h, lx + 2.0, by, rx - 2.0, by, t); break;         // bottom
        case 4: line_a8_wh(px, buf_w, buf_h, lx, my + 2.0, lx, by - 2.0, t); break;         // lower-left
        case 5: line_a8_wh(px, buf_w, buf_h, lx, ty + 2.0, lx, my - 2.0, t); break;         // upper-left
        case 6: line_a8_wh(px, buf_w, buf_h, lx + 2.0, my, rx - 2.0, my, t); break;         // middle
        default: break;
        }
    };

    static const uint8_t kSegs[10] = {
        0b0111111,  // 0
        0b0000110,  // 1
        0b1011011,  // 2
        0b1001111,  // 3
        0b1100110,  // 4
        0b1101101,  // 5
        0b1111101,  // 6
        0b0000111,  // 7
        0b1111111,  // 8
        0b1101111,  // 9
    };
    if (ch >= '0' && ch <= '9') {
        const uint8_t mask = kSegs[ch - '0'];
        for (int s = 0; s < 7; ++s) {
            if (mask & (1u << s)) seg(s);
        }
    } else if (ch == '-') {
        seg(6);
    }
}

void draw_big_digits_a8(uint8_t * px, int buf_w, int buf_h, const char * text)
{
    std::memset(px, 0, static_cast<size_t>(buf_w) * static_cast<size_t>(buf_h));
    if (!text || !text[0]) return;
    const int n = static_cast<int>(std::strlen(text));
    constexpr int gw = 34;
    constexpr int gap = 10;
    const int total_w = n * gw + (n - 1) * gap;
    int x = (buf_w - total_w) / 2;
    for (int i = 0; i < n; ++i) {
        draw_big_glyph_a8(px, buf_w, buf_h, x, 1, text[i]);
        x += gw + gap;
    }
}

// --- Direct RGB565 anti-aliased instrument drawing helpers ------------------

inline void blend_rgb565(uint16_t * px, int w, int h, int x, int y, uint16_t fg, uint8_t alpha)
{
    if (x < 0 || y < 0 || x >= w || y >= h || alpha == 0) return;
    uint16_t & dst = px[static_cast<size_t>(y) * w + x];
    if (alpha == 255) {
        dst = fg;
        return;
    }
    const uint16_t bg = dst;
    const uint32_t inv = 255u - alpha;
    const uint32_t fr = (fg >> 11) & 0x1Fu;
    const uint32_t fg_c = (fg >> 5) & 0x3Fu;
    const uint32_t fb = fg & 0x1Fu;
    const uint32_t br = (bg >> 11) & 0x1Fu;
    const uint32_t bg_c = (bg >> 5) & 0x3Fu;
    const uint32_t bb = bg & 0x1Fu;
    const uint32_t r = (fr * alpha + br * inv + 127u) / 255u;
    const uint32_t g = (fg_c * alpha + bg_c * inv + 127u) / 255u;
    const uint32_t b = (fb * alpha + bb * inv + 127u) / 255u;
    dst = static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void draw_disc_565(uint16_t * px, int w, int h, float cx, float cy, float r, uint16_t col)
{
    const float r_in = r - 0.5f;
    const float r_out = r + 0.5f;
    const float r_in2 = r_in > 0.0f ? (r_in * r_in) : -1.0f;
    const float r_out2 = r_out * r_out;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - r_out)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + r_out)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - r_out)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(cy + r_out)));
    for (int y = y0; y <= y1; ++y) {
        const float dy = static_cast<float>(y) - cy;
        const float dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            const float dx = static_cast<float>(x) - cx;
            const float d2 = dx * dx + dy2;
            if (d2 >= r_out2) continue;
            if (d2 <= r_in2) {
                px[static_cast<size_t>(y) * w + x] = col;
            } else {
                const float d = std::sqrt(d2);
                const uint8_t a = static_cast<uint8_t>((r_out - d) * 255.0f + 0.5f);
                blend_rgb565(px, w, h, x, y, col, a);
            }
        }
    }
}

void draw_ring_565(uint16_t * px, int w, int h, float cx, float cy, float r,
                   float thickness, uint16_t col)
{
    const float half = thickness * 0.5f;
    const float ri_out = std::max(0.0f, r - half - 0.5f);
    const float ri_in = std::max(0.0f, r - half + 0.5f);
    const float ro_in = std::max(0.0f, r + half - 0.5f);
    const float ro_out = r + half + 0.5f;
    const float ri_out2 = ri_out * ri_out;
    const float ro_out2 = ro_out * ro_out;
    const float ri_in2 = ri_in * ri_in;
    const float ro_in2 = ro_in * ro_in;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - ro_out)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + ro_out)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - ro_out)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(cy + ro_out)));
    for (int y = y0; y <= y1; ++y) {
        const float dy = static_cast<float>(y) - cy;
        const float dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            const float dx = static_cast<float>(x) - cx;
            const float d2 = dx * dx + dy2;
            if (d2 >= ro_out2 || d2 <= ri_out2) continue;
            if (d2 >= ri_in2 && d2 <= ro_in2) {
                px[static_cast<size_t>(y) * w + x] = col;
            } else {
                const float d = std::fabs(std::sqrt(d2) - r);
                const uint8_t a = static_cast<uint8_t>((half + 0.5f - d) * 255.0f + 0.5f);
                blend_rgb565(px, w, h, x, y, col, a);
            }
        }
    }
}

void draw_line_565(uint16_t * px, int w, int h, float x0, float y0,
                   float x1, float y1, float thickness, uint16_t col)
{
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;
    const float inv_len2 = (len2 > 1e-6f) ? (1.0f / len2) : 0.0f;
    const float r = thickness * 0.5f;
    const float r_in = r - 0.5f;
    const float r_out = r + 0.5f;
    const float r_in2 = r_in > 0.0f ? (r_in * r_in) : -1.0f;
    const float r_out2 = r_out * r_out;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - r_out)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + r_out)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - r_out)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + r_out)));
    for (int y = min_y; y <= max_y; ++y) {
        const float py = static_cast<float>(y) - y0;
        for (int x = min_x; x <= max_x; ++x) {
            const float px_ = static_cast<float>(x) - x0;
            float t = (px_ * dx + py * dy) * inv_len2;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            const float ex = px_ - t * dx;
            const float ey = py - t * dy;
            const float d2 = ex * ex + ey * ey;
            if (d2 >= r_out2) continue;
            if (d2 <= r_in2) {
                px[static_cast<size_t>(y) * w + x] = col;
            } else {
                const float d = std::sqrt(d2);
                const uint8_t a = static_cast<uint8_t>((r_out - d) * 255.0f + 0.5f);
                blend_rgb565(px, w, h, x, y, col, a);
            }
        }
    }
}

void draw_triangle_565(uint16_t * px, int w, int h, float x0, float y0,
                       float x1, float y1, float x2, float y2, uint16_t col)
{
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min({x0, x1, x2}) - 1.0f)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max({x0, x1, x2}) + 1.0f)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min({y0, y1, y2}) - 1.0f)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max({y0, y1, y2}) + 1.0f)));
    const float area = (x2 - x0) * (y1 - y0) - (y2 - y0) * (x1 - x0);
    if (std::fabs(area) < 1e-5f) return;
    const float sign = area > 0.0f ? 1.0f : -1.0f;
    const float i0 = sign / std::max(1e-5f, std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)));
    const float i1 = sign / std::max(1e-5f, std::sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)));
    const float i2 = sign / std::max(1e-5f, std::sqrt((x0 - x2) * (x0 - x2) + (y0 - y2) * (y0 - y2)));
    for (int y = min_y; y <= max_y; ++y) {
        const float fy = static_cast<float>(y);
        for (int x = min_x; x <= max_x; ++x) {
            const float fx = static_cast<float>(x);
            const float d0 = ((fx - x0) * (y1 - y0) - (fy - y0) * (x1 - x0)) * i0;
            if (d0 <= -0.5f) continue;
            const float d1 = ((fx - x1) * (y2 - y1) - (fy - y1) * (x2 - x1)) * i1;
            if (d1 <= -0.5f) continue;
            const float d2 = ((fx - x2) * (y0 - y2) - (fy - y2) * (x0 - x2)) * i2;
            if (d2 <= -0.5f) continue;
            const float dmin = std::min({d0, d1, d2});
            if (dmin >= 0.5f) {
                px[static_cast<size_t>(y) * w + x] = col;
            } else {
                blend_rgb565(px, w, h, x, y, col, static_cast<uint8_t>((dmin + 0.5f) * 255.0f + 0.5f));
            }
        }
    }
}

void draw_arc_565(uint16_t * px, int w, int h, float cx, float cy, float r,
                  float thickness, float a0_deg, float a1_deg, uint16_t col)
{
    if (a0_deg > a1_deg) std::swap(a0_deg, a1_deg);
    const int steps = std::max(4, static_cast<int>(std::ceil((a1_deg - a0_deg) / 3.0f)));
    const float kDegToRad = static_cast<float>(kPi) / 180.0f;
    float prev_x = cx + std::sin(a0_deg * kDegToRad) * r;
    float prev_y = cy - std::cos(a0_deg * kDegToRad) * r;
    for (int i = 1; i <= steps; ++i) {
        const float ang = (a0_deg + ((a1_deg - a0_deg) * i) / steps) * kDegToRad;
        const float nx = cx + std::sin(ang) * r;
        const float ny = cy - std::cos(ang) * r;
        draw_line_565(px, w, h, prev_x, prev_y, nx, ny, thickness, col);
        prev_x = nx;
        prev_y = ny;
    }
}

// --- Image descriptors & helpers --------------------------------------------

void describe_image(lv_image_dsc_t * dsc, uint16_t * pixels, int w, int h)
{
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.flags = 0;
    dsc->header.w = static_cast<uint32_t>(w);
    dsc->header.h = static_cast<uint32_t>(h);
    dsc->header.stride = static_cast<uint32_t>(w) * 2u;
    dsc->data_size = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 2u;
    dsc->data = reinterpret_cast<const uint8_t *>(pixels);
    dsc->reserved = nullptr;
    dsc->reserved_2 = nullptr;
}

void describe_image_a8(lv_image_dsc_t * dsc, const uint8_t * pixels, int w, int h)
{
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_A8;
    dsc->header.flags = 0;
    dsc->header.w = static_cast<uint32_t>(w);
    dsc->header.h = static_cast<uint32_t>(h);
    dsc->header.stride = static_cast<uint32_t>(w);
    dsc->data_size = static_cast<uint32_t>(w) * static_cast<uint32_t>(h);
    dsc->data = pixels;
    dsc->reserved = nullptr;
    dsc->reserved_2 = nullptr;
}

void set_text_if_changed(lv_obj_t * label, const char * text)
{
    if (label == nullptr || text == nullptr) return;
    const char * current = lv_label_get_text(label);
    if (current != nullptr && std::strcmp(current, text) == 0) return;
    lv_label_set_text(label, text);
}

const char * maneuver_name(uint8_t maneuver)
{
    switch (maneuver) {
    case TPATH_MAN_DEPART: return "Depart";
    case TPATH_MAN_ARRIVE: return "Arrive";
    case TPATH_MAN_TURN_LEFT: return "Turn left";
    case TPATH_MAN_TURN_RIGHT: return "Turn right";
    case TPATH_MAN_SLIGHT_LEFT: return "Slight left";
    case TPATH_MAN_SLIGHT_RIGHT: return "Slight right";
    case TPATH_MAN_SHARP_LEFT: return "Sharp left";
    case TPATH_MAN_SHARP_RIGHT: return "Sharp right";
    case TPATH_MAN_UTURN: return "U-turn";
    case TPATH_MAN_ROUNDABOUT_ENTER: return "Roundabout";
    case TPATH_MAN_ROUNDABOUT_EXIT: return "Roundabout exit";
    case TPATH_MAN_MERGE: return "Merge";
    case TPATH_MAN_FORK_LEFT: return "Fork left";
    case TPATH_MAN_FORK_RIGHT: return "Fork right";
    case TPATH_MAN_ON_RAMP: return "On ramp";
    case TPATH_MAN_OFF_RAMP: return "Off ramp";
    case TPATH_MAN_FERRY: return "Ferry";
    case TPATH_MAN_KEEP_LEFT: return "Keep left";
    case TPATH_MAN_KEEP_RIGHT: return "Keep right";
    case TPATH_MAN_STRAIGHT: return "Straight";
    case TPATH_MAN_CONTINUE: return "Continue";
    default: return "Continue";
    }
}

bool safe_localtime(const std::time_t * t, struct tm * dst)
{
#ifdef _WIN32
    return localtime_s(dst, t) == 0;
#else
    return localtime_r(t, dst) != nullptr;
#endif
}

bool safe_gmtime(const std::time_t * t, struct tm * dst)
{
#ifdef _WIN32
    return gmtime_s(dst, t) == 0;
#else
    return gmtime_r(t, dst) != nullptr;
#endif
}

void format_unix_local(std::time_t unix_ts, bool have_offset, int tz_offset_min,
                       char * out, size_t out_len)
{
    struct tm tm_buf{};
    if (have_offset) {
        const std::time_t shifted = unix_ts + static_cast<std::time_t>(tz_offset_min) * 60;
        if (safe_gmtime(&shifted, &tm_buf)) {
            std::snprintf(out, out_len, "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
            return;
        }
    }
    if (safe_localtime(&unix_ts, &tm_buf) && tm_buf.tm_year + 1900 >= 2020) {
        std::snprintf(out, out_len, "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
        return;
    }
    if (safe_gmtime(&unix_ts, &tm_buf)) {
        std::snprintf(out, out_len, "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
        return;
    }
    std::snprintf(out, out_len, "--:--");
}

void format_clock_hhmm(const nav::Model & model, bool have_offset, int tz_offset_min,
                       char * out, size_t out_len)
{
    const std::time_t now_sys = std::time(nullptr);
    if (now_sys >= 1577836800) {
        format_unix_local(now_sys, have_offset, tz_offset_min, out, out_len);
        return;
    }
    const uint32_t fix_ts = model.fix_unix_time();
    if (fix_ts >= 1577836800u) {
        format_unix_local(static_cast<std::time_t>(fix_ts), have_offset, tz_offset_min, out, out_len);
        return;
    }
    std::snprintf(out, out_len, "--:--");
}

void format_arrival_hhmm(const nav::Model & model, double eta_s, bool have_offset,
                         int tz_offset_min, char * out, size_t out_len)
{
    if (eta_s <= 0.0) {
        std::snprintf(out, out_len, "--:--");
        return;
    }
    const std::time_t now_sys = std::time(nullptr);
    if (now_sys >= 1577836800) {
        format_unix_local(now_sys + static_cast<std::time_t>(eta_s),
                          have_offset, tz_offset_min, out, out_len);
        return;
    }
    const uint32_t fix_ts = model.fix_unix_time();
    if (fix_ts >= 1577836800u) {
        format_unix_local(static_cast<std::time_t>(fix_ts) + static_cast<std::time_t>(eta_s),
                          have_offset, tz_offset_min, out, out_len);
        return;
    }
    std::snprintf(out, out_len, "--:--");
}

std::string format_dist_units(double metres, bool metric)
{
    if (metric) {
        return geo::format_distance_m(metres < 0.0 ? 0.0 : metres);
    }
    const double m = metres < 0.0 ? 0.0 : metres;
    char buf[32];
    const double ft = m * 3.28084;
    if (ft < 1000.0) {
        std::snprintf(buf, sizeof(buf), "%d ft", static_cast<int>(ft + 0.5));
    } else {
        const double mi = m / 1609.344;
        if (mi < 10.0) {
            std::snprintf(buf, sizeof(buf), "%.1f mi", mi);
        } else {
            std::snprintf(buf, sizeof(buf), "%d mi", static_cast<int>(mi + 0.5));
        }
    }
    return std::string(buf);
}

const char * cardinal_label16(double deg)
{
    static const char * const kNames[16] = {
        "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
        "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW",
    };
    double n = std::fmod(deg, 360.0);
    if (n < 0.0) n += 360.0;
    const int idx = static_cast<int>(std::lround(n / 22.5)) % 16;
    return kNames[idx];
}

void style_dark_pill(lv_obj_t * obj, int radius, uint8_t bg_opa)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(kDarkCardHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, static_cast<lv_opa_t>(bg_opa), LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, lv_color_hex(kDarkBorderHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, radius, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_floating(obj, true);
}

lv_obj_t * make_fullscreen_panel(lv_obj_t * parent, int w, int h, uint32_t bg_hex)
{
    lv_obj_t * p = lv_obj_create(parent);
    lv_obj_set_size(p, w, h);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(bg_hex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(p, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(p, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(p, false);
    return p;
}

lv_obj_t * make_label(lv_obj_t * parent, int x, int y, int w, const lv_font_t * font,
                      uint32_t hex, lv_text_align_t align, const char * text)
{
    lv_obj_t * lbl = lv_label_create(parent);
    lv_obj_set_pos(lbl, x, y);
    lv_obj_set_width(lbl, w);
    lv_obj_set_style_text_align(lbl, align, LV_PART_MAIN);
    lv_obj_set_style_text_color(lbl, lv_color_hex(hex), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, font, LV_PART_MAIN);
    lv_label_set_text(lbl, text);
    return lbl;
}

}  // namespace

// ---------------------------------------------------------------------------
// MapBuffer
// ---------------------------------------------------------------------------

void MapBuffer::adopt(uint16_t * pixels, size_t count)
{
    reset();
    pixels_ = pixels;
    count_ = (pixels != nullptr) ? count : 0;
}

bool MapBuffer::allocate(size_t count)
{
    reset();
    if (count == 0) return false;
    uint16_t * pixels = static_cast<uint16_t *>(
        heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (pixels == nullptr) {
        pixels = static_cast<uint16_t *>(
            heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_8BIT));
    }
    if (pixels == nullptr) {
        Serial.printf("[nav] no memory for a %u pixel buffer\n", static_cast<unsigned>(count));
        return false;
    }
    pixels_ = pixels;
    count_ = count;
    return true;
}

void MapBuffer::reset()
{
    if (pixels_ != nullptr) {
        heap_caps_free(pixels_);
        pixels_ = nullptr;
    }
    count_ = 0;
}

NavFace::~NavFace()
{
    destroy();
}

int NavFace::pill_width(int top, int height) const
{
    const int cy = panel_h_ / 2;
    const int far = std::max(std::abs(top - cy), std::abs(top + height - cy));
    if (far >= panel_r_) return 0;
    const int half = static_cast<int>(std::sqrt(
        static_cast<double>(panel_r_) * panel_r_ - static_cast<double>(far) * far));
    return std::min(kCardMaxWidth, 2 * half - 2 * kCardMargin);
}

bool NavFace::create(lv_obj_t * parent)
{
    if (root_ != nullptr) return true;
    panel_w_ = static_cast<int>(M5.Display.width());
    panel_h_ = static_cast<int>(M5.Display.height());
    if (panel_w_ <= 0 || panel_h_ <= 0) {
        Serial.println("[nav] the display size is unknown");
        return false;
    }
    const int cx = panel_w_ / 2;
    const int cy = panel_h_ / 2;
    panel_r_ = std::min(panel_w_, panel_h_) / 2 - 1;

    root_ = make_fullscreen_panel(parent, panel_w_, panel_h_, 0xEDF0F6);

    // Pre-allocate PSRAM raster buffers for instant zoom, HSI compass, lean arc.
    viewport_.allocate(static_cast<size_t>(panel_w_) * static_cast<size_t>(panel_h_));
    compass_bg_.allocate(static_cast<size_t>(kCompassSize) * static_cast<size_t>(kCompassSize));
    compass_buf_.allocate(static_cast<size_t>(kCompassSize) * static_cast<size_t>(kCompassSize));
    lean_bg_.allocate(static_cast<size_t>(kLeanW) * static_cast<size_t>(kLeanH));
    lean_buf_.allocate(static_cast<size_t>(kLeanW) * static_cast<size_t>(kLeanH));
    bake_compass_bg();
    bake_lean_bg();

    // --------------------------------------------------------- Mode 1: Map
    map_ = lv_image_create(root_);
    lv_obj_set_pos(map_, 0, 0);
    lv_image_set_inner_align(map_, LV_IMAGE_ALIGN_CENTER);

    puck_ = lv_obj_create(root_);
    lv_obj_set_size(puck_, kPuckSize, kPuckSize);
    lv_obj_set_style_bg_color(puck_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(puck_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(puck_, lv_color_hex(kPuckBorderHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(puck_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(puck_, kPuckBorder, LV_PART_MAIN);
    lv_obj_set_style_radius(puck_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(puck_, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(puck_, 10, LV_PART_MAIN);
    lv_obj_set_style_shadow_offset_y(puck_, 2, LV_PART_MAIN);
    lv_obj_set_style_shadow_color(puck_, lv_color_hex(kShadowHex), LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(puck_, static_cast<lv_opa_t>(95), LV_PART_MAIN);
    lv_obj_set_scrollable(puck_, false);
    lv_obj_set_floating(puck_, true);

    puck_arrow_ = lv_image_create(puck_);
    const int arrow_inset = (kPuckSize - 2 * kPuckBorder - kPuckArrowSize) / 2;
    lv_obj_set_pos(puck_arrow_, arrow_inset, arrow_inset);
    lv_obj_set_style_image_recolor(puck_arrow_, lv_color_hex(kRoyalBlueHex), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(puck_arrow_, LV_OPA_COVER, LV_PART_MAIN);
    set_puck_arrow(0.0);
    lv_obj_set_hidden(puck_, true);

    card_y_ = cy + panel_r_ - kCardBottomInset - kCardHeight;
    card_w_ = pill_width(card_y_, kCardHeight);
    hud_enabled_ = card_w_ >= kCardMinWidth;

    const int clock_y = cy - panel_r_ + kClockTopInset;
    clock_pill_ = lv_obj_create(root_);
    style_dark_pill(clock_pill_, LV_RADIUS_CIRCLE, 215);
    lv_obj_set_size(clock_pill_, kClockWidth, kClockHeight);
    lv_obj_set_pos(clock_pill_, cx - kClockWidth / 2, clock_y);
    clock_label_ = make_label(clock_pill_, 0, 5, kClockWidth - 2,
                              &lv_font_montserrat_16, 0xFFFFFF,
                              LV_TEXT_ALIGN_CENTER, "--:--");

    zoom_pill_ = lv_obj_create(root_);
    style_dark_pill(zoom_pill_, LV_RADIUS_CIRCLE, 230);
    lv_obj_set_size(zoom_pill_, 76, 28);
    lv_obj_set_pos(zoom_pill_, cx - 38, clock_y + kClockHeight + 6);
    zoom_label_ = make_label(zoom_pill_, 0, 5, 74, &lv_font_montserrat_14,
                             kSkyBlueHex, LV_TEXT_ALIGN_CENTER, "1.0x");
    lv_obj_set_hidden(zoom_pill_, true);

    const int safe_card_w = std::max(1, card_w_);
    hud_bottom_ = lv_obj_create(root_);
    style_dark_pill(hud_bottom_, kCardRadius, 228);
    lv_obj_set_size(hud_bottom_, safe_card_w, kCardHeight);
    lv_obj_set_pos(hud_bottom_, cx - safe_card_w / 2, card_y_);

    icon_ = lv_image_create(hud_bottom_);
    lv_obj_set_pos(icon_, kCardPadX, 10);
    lv_obj_set_style_image_recolor(icon_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(icon_, LV_OPA_COVER, LV_PART_MAIN);
    set_maneuver_icon(TPATH_MAN_STRAIGHT);

    distance_ = make_label(hud_bottom_, kCardPadX + kIconSize + kCardArrowGap, 16,
                           std::max(1, safe_card_w - 2 * kCardPadX - kIconSize - kCardArrowGap),
                           &lv_font_montserrat_32, 0xFFFFFF, LV_TEXT_ALIGN_LEFT, "--");
    lv_label_set_long_mode(distance_, LV_LABEL_LONG_MODE_DOTS);

    instruction_ = make_label(hud_bottom_, 14, 62, std::max(1, safe_card_w - 28),
                              &lv_font_montserrat_16, kStreetHex,
                              LV_TEXT_ALIGN_CENTER, "Waiting for route");
    lv_label_set_long_mode(instruction_, LV_LABEL_LONG_MODE_DOTS);

    status_ = make_label(hud_bottom_, 18, 88, std::max(1, safe_card_w - 36),
                         &lv_font_montserrat_12, kFooterDimHex,
                         LV_TEXT_ALIGN_CENTER, "IDLE");
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    status_colour_ = kFooterDimHex;

    // --------------------------------------------------------- Mode 2: Green Glance
    glance_ = make_fullscreen_panel(root_, panel_w_, panel_h_, 0x000000);

    glance_card_ = lv_obj_create(glance_);
    lv_obj_set_size(glance_card_, 332, 152);
    lv_obj_set_pos(glance_card_, cx - 166, 56);
    lv_obj_set_style_bg_color(glance_card_, lv_color_hex(kTealCardHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glance_card_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(glance_card_, lv_color_hex(kTealBorderHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(glance_card_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(glance_card_, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(glance_card_, 36, LV_PART_MAIN);
    lv_obj_set_style_pad_all(glance_card_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(glance_card_, false);

    glance_icon_ = lv_image_create(glance_card_);
    lv_obj_set_pos(glance_icon_, 20, 14);
    lv_obj_set_style_image_recolor(glance_icon_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(glance_icon_, LV_OPA_COVER, LV_PART_MAIN);
    set_glance_icon(TPATH_MAN_STRAIGHT);

    glance_dist_ = make_label(glance_card_, 88, 22, 226,
                              &lv_font_montserrat_40, 0xFFFFFF,
                              LV_TEXT_ALIGN_LEFT, "--");
    lv_label_set_long_mode(glance_dist_, LV_LABEL_LONG_MODE_DOTS);

    glance_street_ = make_label(glance_card_, 18, 92, 296,
                                &lv_font_montserrat_24, kTealTextHex,
                                LV_TEXT_ALIGN_CENTER, "Waiting for route");
    lv_label_set_long_mode(glance_street_, LV_LABEL_LONG_MODE_DOTS);

    // Docked "Then" pill right beneath the teal turn card.
    glance_then_pill_ = lv_obj_create(glance_);
    lv_obj_set_size(glance_then_pill_, 156, 40);
    lv_obj_set_pos(glance_then_pill_, cx - 78, 200);
    lv_obj_set_style_bg_color(glance_then_pill_, lv_color_hex(kTealThenHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glance_then_pill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(glance_then_pill_, lv_color_hex(kTealBorderHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(glance_then_pill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(glance_then_pill_, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(glance_then_pill_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(glance_then_pill_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(glance_then_pill_, false);

    glance_then_label_ = make_label(glance_then_pill_, 20, 8, 76,
                                    &lv_font_montserrat_20, kTealTextHex,
                                    LV_TEXT_ALIGN_LEFT, "Then");
    glance_then_icon_ = lv_image_create(glance_then_pill_);
    lv_obj_set_pos(glance_then_icon_, 104, 5);
    lv_obj_set_style_image_recolor(glance_then_icon_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(glance_then_icon_, LV_OPA_COVER, LV_PART_MAIN);
    set_then_icon(TPATH_MAN_TURN_LEFT);
    lv_obj_set_hidden(glance_then_pill_, true);

    glance_eta_ = make_label(glance_, cx - 155, 250, 310,
                             &lv_font_montserrat_28, 0xFFFFFF,
                             LV_TEXT_ALIGN_CENTER, "-- | --:--");
    glance_rem_ = make_label(glance_, cx - 140, 286, 280,
                             &lv_font_montserrat_20, kEmeraldBrightHex,
                             LV_TEXT_ALIGN_CENTER, "--");

    glance_speed_img_ = lv_image_create(glance_);
    lv_obj_set_pos(glance_speed_img_, cx - kGlanceSpeedW / 2, 320);
    lv_obj_set_style_image_recolor(glance_speed_img_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(glance_speed_img_, LV_OPA_COVER, LV_PART_MAIN);
    set_glance_speed_digits("0");

    glance_speed_unit_ = make_label(glance_, cx - 70, 392, 140,
                                    &lv_font_montserrat_20, kStandbyHintHex,
                                    LV_TEXT_ALIGN_CENTER, "km/h");
    lv_obj_set_hidden(glance_, true);

    // --------------------------------------------------------- Mode 3: Compass HSI
    compass_ = make_fullscreen_panel(root_, panel_w_, panel_h_, 0x000000);
    compass_img_ = lv_image_create(compass_);
    lv_obj_set_pos(compass_img_, cx - kCompassSize / 2, cy - kCompassSize / 2);

    static const char * const kCards[4] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; ++i) {
        compass_cardinals_[i] = make_label(
            compass_, cx - 14, cy - 150, 28,
            (i == 0) ? &lv_font_montserrat_24 : &lv_font_montserrat_20,
            (i == 0) ? kRedNorthHex : 0xE2E8F0u,
            LV_TEXT_ALIGN_CENTER, kCards[i]);
    }

    compass_needle_ = lv_image_create(compass_);
    lv_obj_set_pos(compass_needle_, cx - kCompassNeedleSize / 2, cy - 92);
    lv_obj_set_style_image_recolor(compass_needle_, lv_color_hex(kSkyBlueHex), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(compass_needle_, LV_OPA_COVER, LV_PART_MAIN);
    set_compass_needle(0.0);

    compass_dist_ = make_label(compass_, cx - 125, cy + 16, 250,
                               &lv_font_montserrat_40, 0xFFFFFF,
                               LV_TEXT_ALIGN_CENTER, "--");
    compass_heading_ = make_label(compass_, cx - 125, cy + 68, 250,
                                  &lv_font_montserrat_24, kSkyBlueHex,
                                  LV_TEXT_ALIGN_CENTER, "N  000°");
    compass_sub_ = make_label(compass_, cx - 120, cy + 104, 240,
                              &lv_font_montserrat_14, kStandbyHintHex,
                              LV_TEXT_ALIGN_CENTER, "FREE COMPASS");
    render_compass_rose(0.0, 0.0, false);
    lv_obj_set_hidden(compass_, true);

    // --------------------------------------------------------- Mode 4: Ride Cockpit
    telemetry_ = make_fullscreen_panel(root_, panel_w_, panel_h_, 0x000000);
    telem_lean_img_ = lv_image_create(telemetry_);
    lv_obj_set_pos(telem_lean_img_, cx - kLeanW / 2, 48);

    telem_lean_val_ = make_label(telemetry_, cx - 105, 132, 210,
                                 &lv_font_montserrat_40, 0xFFFFFF,
                                 LV_TEXT_ALIGN_CENTER, "0°");
    telem_lean_peak_ = make_label(telemetry_, cx - 125, 186, 250,
                                  &lv_font_montserrat_16, kStandbyHintHex,
                                  LV_TEXT_ALIGN_CENTER, "MAX L 0°   R 0°");

    telem_trip_ = make_label(telemetry_, cx - 150, 232, 300,
                             &lv_font_montserrat_24, kSkyBlueHex,
                             LV_TEXT_ALIGN_CENTER, "00:00:00 | 0.0 km");
    telem_trip_state_ = make_label(telemetry_, cx - 135, 266, 270,
                                   &lv_font_montserrat_14, kStandbyBleHex,
                                   LV_TEXT_ALIGN_CENTER, "PAUSED - Btn A start");

    const int btn_row_x = cx - (3 * kTelemBtnW + 2 * kTelemBtnGap) / 2;
    auto make_pill_btn = [&](int bx, uint32_t border_hex, const char * txt,
                             lv_obj_t ** out_lbl) -> lv_obj_t * {
        lv_obj_t * b = lv_obj_create(telemetry_);
        lv_obj_set_size(b, kTelemBtnW, kTelemBtnH);
        lv_obj_set_pos(b, bx, kTelemBtnY);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x132038), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(b, lv_color_hex(border_hex), LV_PART_MAIN);
        lv_obj_set_style_border_width(b, 2, LV_PART_MAIN);
        lv_obj_set_style_radius(b, 16, LV_PART_MAIN);
        lv_obj_set_style_pad_all(b, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(b, false);
        *out_lbl = make_label(b, 0, 14, kTelemBtnW - 4, &lv_font_montserrat_14,
                              0xFFFFFF, LV_TEXT_ALIGN_CENTER, txt);
        return b;
    };
    telem_btn_theme_ = make_pill_btn(btn_row_x, kStandbyAccentHex, "DAY", &telem_btn_theme_lbl_);
    telem_btn_sound_ = make_pill_btn(btn_row_x + kTelemBtnW + kTelemBtnGap, kEmeraldHex, "SND ON", &telem_btn_sound_lbl_);
    telem_btn_zero_ = make_pill_btn(btn_row_x + 2 * (kTelemBtnW + kTelemBtnGap), kAmberWarnHex, "ZERO 0°", &telem_btn_zero_lbl_);

    telem_power_ = make_label(telemetry_, cx - 130, 372, 260,
                              &lv_font_montserrat_14, kStandbyHintHex,
                              LV_TEXT_ALIGN_CENTER, "BAT --%");
    render_lean_arc(0.0f, 0.0f, 0.0f);
    lv_obj_set_hidden(telemetry_, true);

    // --------------------------------------------------------- Shared Hazard Badge
    limit_cx_ = cx - 142;
    limit_cy_ = cy - 110;
    const int limit_x = limit_cx_ - kLimitSize / 2;
    const int limit_y = limit_cy_ - kLimitSize / 2;

    limit_badge_ = lv_obj_create(root_);
    lv_obj_set_size(limit_badge_, kLimitSize, kLimitSize);
    lv_obj_set_pos(limit_badge_, limit_x, limit_y);
    lv_obj_set_style_bg_color(limit_badge_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(limit_badge_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(limit_badge_, lv_color_hex(kSignRedHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(limit_badge_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(limit_badge_, kLimitBorder, LV_PART_MAIN);
    lv_obj_set_style_radius(limit_badge_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(limit_badge_, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(limit_badge_, 10, LV_PART_MAIN);
    lv_obj_set_style_shadow_offset_y(limit_badge_, 2, LV_PART_MAIN);
    lv_obj_set_style_shadow_color(limit_badge_, lv_color_hex(kShadowHex), LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(limit_badge_, static_cast<lv_opa_t>(85), LV_PART_MAIN);
    lv_obj_set_scrollable(limit_badge_, false);
    lv_obj_set_floating(limit_badge_, true);

    limit_label_ = make_label(limit_badge_, 0, 12, kLimitSize - 2 * kLimitBorder,
                              &lv_font_montserrat_24, kSignTextHex,
                              LV_TEXT_ALIGN_CENTER, "50");
    limit_font_bucket_ = 24;
    limit_text_colour_ = kSignTextHex;
    lv_obj_set_hidden(limit_badge_, true);

    hazard_dist_pill_ = lv_obj_create(root_);
    style_dark_pill(hazard_dist_pill_, kLimitDistHeight / 2, 220);
    lv_obj_set_size(hazard_dist_pill_, kLimitSize, kLimitDistHeight);
    lv_obj_set_pos(hazard_dist_pill_, limit_x, limit_y + kLimitSize + 2);
    hazard_dist_label_ = make_label(hazard_dist_pill_, 0, 3, kLimitSize - 2,
                                    &lv_font_montserrat_12, kHazardAmberHex,
                                    LV_TEXT_ALIGN_CENTER, "");
    lv_obj_set_hidden(hazard_dist_pill_, true);

    // --------------------------------------------------------- 4-Dot Page Indicator
    const int dots_start_x = cx - 25;
    const int dots_y = cy - panel_r_ + 10;
    for (int i = 0; i < 4; ++i) {
        page_dots_[i] = lv_obj_create(root_);
        lv_obj_set_size(page_dots_[i], 8, 8);
        lv_obj_set_pos(page_dots_[i], dots_start_x + i * 14, dots_y);
        lv_obj_set_style_bg_color(page_dots_[i], lv_color_hex(i == 0 ? kSkyBlueHex : 0x475569), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(page_dots_[i], LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(page_dots_[i], 0, LV_PART_MAIN);
        lv_obj_set_style_radius(page_dots_[i], LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_floating(page_dots_[i], true);
        lv_obj_set_hidden(page_dots_[i], true);
    }

    // --------------------------------------------------------- Standby Overlay
    standby_ = make_fullscreen_panel(root_, panel_w_, panel_h_, kStandbyBgHex);

    standby_emblem_ = lv_obj_create(standby_);
    lv_obj_set_size(standby_emblem_, kStandbyEmblemSize, kStandbyEmblemSize);
    lv_obj_set_pos(standby_emblem_, cx - kStandbyEmblemSize / 2, cy - 176);
    lv_obj_set_style_bg_color(standby_emblem_, lv_color_hex(kStandbyEmblemBgHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(standby_emblem_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(standby_emblem_, lv_color_hex(kStandbyAccentHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(standby_emblem_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(standby_emblem_, kStandbyEmblemBorder, LV_PART_MAIN);
    lv_obj_set_style_radius(standby_emblem_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(standby_emblem_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(standby_emblem_, false);

    standby_dart_bitmap_ = new uint8_t[static_cast<size_t>(kStandbyDartSize) * kStandbyDartSize];
    if (standby_dart_bitmap_ != nullptr) {
        std::memset(standby_dart_bitmap_, 0, static_cast<size_t>(kStandbyDartSize) * kStandbyDartSize);
        draw_puck_dart_a8(standby_dart_bitmap_, kStandbyDartSize, 0.0);
        static lv_image_dsc_t standby_dart_dsc;
        describe_image_a8(&standby_dart_dsc, standby_dart_bitmap_, kStandbyDartSize, kStandbyDartSize);
        standby_dart_ = lv_image_create(standby_emblem_);
        const int dart_inset = (kStandbyEmblemSize - 2 * kStandbyEmblemBorder - kStandbyDartSize) / 2;
        lv_obj_set_pos(standby_dart_, dart_inset, dart_inset);
        lv_obj_set_style_image_recolor(standby_dart_, lv_color_hex(kStandbyLightBlueHex), LV_PART_MAIN);
        lv_obj_set_style_image_recolor_opa(standby_dart_, LV_OPA_COVER, LV_PART_MAIN);
        lv_image_set_src(standby_dart_, &standby_dart_dsc);
    }

    standby_title_ = make_label(standby_, cx - 100, cy - 76, 200,
                                &lv_font_montserrat_16, kStandbyLightBlueHex,
                                LV_TEXT_ALIGN_CENTER, "WAYFINDER");
    standby_clock_ = make_label(standby_, cx - 110, cy - 42, 220,
                                &lv_font_montserrat_40, 0xFFFFFF,
                                LV_TEXT_ALIGN_CENTER, "--:--");

    standby_pill_ = lv_obj_create(standby_);
    lv_obj_set_size(standby_pill_, kStandbyPillW, kStandbyPillH);
    lv_obj_set_pos(standby_pill_, cx - kStandbyPillW / 2, cy + 28);
    lv_obj_set_style_bg_color(standby_pill_, lv_color_hex(kStandbyPillBgHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(standby_pill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(standby_pill_, lv_color_hex(kStandbyAccentHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(standby_pill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(standby_pill_, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(standby_pill_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(standby_pill_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(standby_pill_, false);
    standby_status_ = make_label(standby_pill_, 0, 9, kStandbyPillW - 2,
                                 &lv_font_montserrat_14, kStandbyPillTextHex,
                                 LV_TEXT_ALIGN_CENTER, "READY | BLE ON");

    standby_hint_ = make_label(standby_, cx - 120, cy + 84, 240,
                               &lv_font_montserrat_14, kStandbyHintHex,
                               LV_TEXT_ALIGN_CENTER, "Waiting for phone");
    standby_ble_ = make_label(standby_, cx - 100, cy + 112, 200,
                              &lv_font_montserrat_12, kStandbyBleHex,
                              LV_TEXT_ALIGN_CENTER, "BLE: M5StopWatch");
    standby_bat_ = make_label(standby_, cx - 100, cy + 138, 200,
                              &lv_font_montserrat_12, kStandbyLightBlueHex,
                              LV_TEXT_ALIGN_CENTER, "BAT --%");

    navigating_ = false;
    mode_ = NavScreenMode::Map;
    apply_theme_styles();
    apply_mode_visibility();
    lv_obj_set_hidden(standby_, false);
    lv_obj_move_foreground(standby_);
    lv_obj_set_hidden(root_, true);

    Serial.printf("[nav] v2.1 face created on %dx%d (r=%d, card=%dx%d @ y=%d)\n",
                  panel_w_, panel_h_, panel_r_, safe_card_w, kCardHeight, card_y_);
    return true;
}

void NavFace::destroy()
{
    if (root_ != nullptr) {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    map_ = puck_ = puck_arrow_ = clock_pill_ = clock_label_ = nullptr;
    zoom_pill_ = zoom_label_ = hud_bottom_ = icon_ = distance_ = nullptr;
    instruction_ = status_ = limit_badge_ = limit_label_ = nullptr;
    hazard_dist_pill_ = hazard_dist_label_ = nullptr;
    for (int i = 0; i < 4; ++i) page_dots_[i] = nullptr;
    glance_ = glance_card_ = glance_icon_ = glance_dist_ = glance_street_ = nullptr;
    glance_then_pill_ = glance_then_label_ = glance_then_icon_ = nullptr;
    glance_eta_ = glance_rem_ = glance_speed_img_ = glance_speed_unit_ = nullptr;
    compass_ = compass_img_ = compass_needle_ = nullptr;
    compass_dist_ = compass_heading_ = compass_sub_ = nullptr;
    for (int i = 0; i < 4; ++i) compass_cardinals_[i] = nullptr;
    telemetry_ = telem_lean_img_ = telem_lean_val_ = telem_lean_peak_ = nullptr;
    telem_trip_ = telem_trip_state_ = telem_btn_theme_ = telem_btn_theme_lbl_ = nullptr;
    telem_btn_sound_ = telem_btn_sound_lbl_ = telem_btn_zero_ = telem_btn_zero_lbl_ = nullptr;
    telem_power_ = nullptr;
    standby_ = standby_emblem_ = standby_dart_ = standby_title_ = nullptr;
    standby_clock_ = standby_pill_ = standby_status_ = standby_hint_ = nullptr;
    standby_ble_ = standby_bat_ = nullptr;

    delete[] icon_bitmap_; icon_bitmap_ = nullptr;
    delete[] glance_icon_bitmap_; glance_icon_bitmap_ = nullptr;
    delete[] then_icon_bitmap_; then_icon_bitmap_ = nullptr;
    delete[] glance_speed_bitmap_; glance_speed_bitmap_ = nullptr;
    delete[] puck_arrow_bitmap_; puck_arrow_bitmap_ = nullptr;
    delete[] compass_needle_bitmap_; compass_needle_bitmap_ = nullptr;
    delete[] standby_dart_bitmap_; standby_dart_bitmap_ = nullptr;

    base_.reset();
    viewport_.reset();
    compass_bg_.reset();
    compass_buf_.reset();
    lean_bg_.reset();
    lean_buf_.reset();
    map_w_ = map_h_ = 0;
    has_basemap_ = visible_ = navigating_ = marker_shown_ = false;
    icon_maneuver_ = glance_maneuver_ = then_maneuver_ = -1;
    glance_speed_cache_[0] = '\0';
    puck_bearing_bucket_ = compass_bucket_ = -1;
    compass_rose_hdg_bucket_ = compass_rose_tgt_bucket_ = -999;
    lean_render_key_ = -999999;
    limit_font_bucket_ = -1;
    top_row_dist_w_ = -1;
    hazard_badge_on_ = false;
    vp_dirty_ = true;
}

void NavFace::set_visible(bool visible)
{
    if (visible == visible_) return;
    visible_ = visible;
    if (root_ == nullptr) return;
    lv_obj_set_hidden(root_, !visible);
    if (visible) lv_obj_move_foreground(root_);
}

void NavFace::set_navigating(bool navigating)
{
    if (navigating == navigating_) return;
    navigating_ = navigating;
    if (root_ == nullptr) return;
    apply_mode_visibility();
}

void NavFace::set_mode(NavScreenMode mode)
{
    if (mode_ == mode) return;
    mode_ = mode;
    if (root_ == nullptr) return;
    apply_mode_visibility();
    if (mode_ == NavScreenMode::Map && navigating_) {
        render_map_viewport();
    }
}

void NavFace::cycle_mode(int delta)
{
    const int cur = static_cast<int>(mode_);
    const int next = ((cur + delta) % 4 + 4) % 4;
    set_mode(static_cast<NavScreenMode>(next));
}

void NavFace::set_zoom_step(int step, uint32_t now_ms)
{
    zoom_step_ = std::max(-2, std::min(2, step));
    zoom_pill_until_ms_ = now_ms + 1800u;
    if (zoom_label_ != nullptr) {
        set_text_if_changed(zoom_label_, zoom_label_for_step(zoom_step_));
    }
    if (zoom_pill_ != nullptr && navigating_ && mode_ == NavScreenMode::Map) {
        lv_obj_set_hidden(zoom_pill_, false);
        lv_obj_move_foreground(zoom_pill_);
    }
    vp_dirty_ = true;
    render_map_viewport();
    update_marker_position();
}

void NavFace::set_night_mode(bool night)
{
    if (night_mode_ == night) return;
    night_mode_ = night;
    vp_dirty_ = true;
    if (root_ == nullptr) return;
    apply_theme_styles();
    if (navigating_ && mode_ == NavScreenMode::Map) {
        render_map_viewport();
    }
}

void NavFace::set_metric(bool metric)
{
    metric_ = metric;
}

void NavFace::set_tz_offset_min(int offset_min)
{
    tz_offset_min_ = offset_min;
    have_tz_offset_ = true;
}

void NavFace::set_heading_deg(double heading_deg)
{
    double norm = std::fmod(heading_deg, 360.0);
    if (norm < 0.0) norm += 360.0;
    bearing_deg_ = norm;
    set_puck_arrow(norm);
}

void NavFace::set_standby_shift(int dx, int dy)
{
    if (standby_ == nullptr || (dx == standby_dx_ && dy == standby_dy_)) return;
    standby_dx_ = dx;
    standby_dy_ = dy;
    const int cx = panel_w_ / 2 + dx;
    const int cy = panel_h_ / 2 + dy;
    if (standby_emblem_) lv_obj_set_pos(standby_emblem_, cx - kStandbyEmblemSize / 2, cy - 176);
    if (standby_title_) lv_obj_set_pos(standby_title_, cx - 100, cy - 76);
    if (standby_clock_) lv_obj_set_pos(standby_clock_, cx - 110, cy - 42);
    if (standby_pill_) lv_obj_set_pos(standby_pill_, cx - kStandbyPillW / 2, cy + 28);
    if (standby_hint_) lv_obj_set_pos(standby_hint_, cx - 120, cy + 84);
    if (standby_ble_) lv_obj_set_pos(standby_ble_, cx - 100, cy + 112);
    if (standby_bat_) lv_obj_set_pos(standby_bat_, cx - 100, cy + 138);
}

TelemetryAction NavFace::hit_test_telemetry(int16_t x, int16_t y) const
{
    if (!navigating_ || mode_ != NavScreenMode::Telemetry) {
        return TelemetryAction::None;
    }
    const int cx = panel_w_ / 2;
    const int btn_row_x = cx - (3 * kTelemBtnW + 2 * kTelemBtnGap) / 2;
    if (y < kTelemBtnY - 8 || y > kTelemBtnY + kTelemBtnH + 8) {
        return TelemetryAction::None;
    }
    if (x >= btn_row_x && x <= btn_row_x + kTelemBtnW) {
        return TelemetryAction::ToggleTheme;
    }
    const int b2 = btn_row_x + kTelemBtnW + kTelemBtnGap;
    if (x >= b2 && x <= b2 + kTelemBtnW) {
        return TelemetryAction::ToggleSound;
    }
    const int b3 = btn_row_x + 2 * (kTelemBtnW + kTelemBtnGap);
    if (x >= b3 && x <= b3 + kTelemBtnW) {
        return TelemetryAction::ZeroLean;
    }
    return TelemetryAction::None;
}

void NavFace::apply_theme_styles()
{
    if (root_ == nullptr) return;
    const uint32_t bg = night_mode_ ? 0x0A0F1Au : 0xEDF0F6u;
    const uint32_t card_bg = night_mode_ ? kNightCardHex : kDarkCardHex;
    const uint32_t card_border = night_mode_ ? kNightBorderHex : kDarkBorderHex;
    lv_obj_set_style_bg_color(root_, lv_color_hex(bg), LV_PART_MAIN);
    if (hud_bottom_ != nullptr) {
        lv_obj_set_style_bg_color(hud_bottom_, lv_color_hex(card_bg), LV_PART_MAIN);
        lv_obj_set_style_border_color(hud_bottom_, lv_color_hex(card_border), LV_PART_MAIN);
    }
    if (clock_pill_ != nullptr) {
        lv_obj_set_style_bg_color(clock_pill_, lv_color_hex(card_bg), LV_PART_MAIN);
        lv_obj_set_style_border_color(clock_pill_, lv_color_hex(card_border), LV_PART_MAIN);
    }
    if (telem_btn_theme_lbl_ != nullptr) {
        set_text_if_changed(telem_btn_theme_lbl_, night_mode_ ? "NIGHT" : "DAY");
    }
    if (standby_ != nullptr) {
        lv_obj_set_style_bg_color(standby_, lv_color_hex(night_mode_ ? 0x000000u : kStandbyBgHex), LV_PART_MAIN);
    }
}

void NavFace::update_page_dots()
{
    const int active = static_cast<int>(mode_);
    for (int i = 0; i < 4; ++i) {
        if (page_dots_[i] == nullptr) continue;
        lv_obj_set_hidden(page_dots_[i], !navigating_);
        lv_obj_set_style_bg_color(page_dots_[i],
                                  lv_color_hex(i == active ? kSkyBlueHex : 0x475569u),
                                  LV_PART_MAIN);
        if (navigating_) lv_obj_move_foreground(page_dots_[i]);
    }
}

void NavFace::apply_mode_visibility()
{
    if (!navigating_) {
        if (glance_) lv_obj_set_hidden(glance_, true);
        if (compass_) lv_obj_set_hidden(compass_, true);
        if (telemetry_) lv_obj_set_hidden(telemetry_, true);
        if (zoom_pill_) lv_obj_set_hidden(zoom_pill_, true);
        if (limit_badge_) lv_obj_set_hidden(limit_badge_, true);
        if (hazard_dist_pill_) lv_obj_set_hidden(hazard_dist_pill_, true);
        if (standby_) {
            lv_obj_set_hidden(standby_, false);
            lv_obj_move_foreground(standby_);
        }
        update_page_dots();
        return;
    }

    if (standby_) lv_obj_set_hidden(standby_, true);
    const bool show_map = (mode_ == NavScreenMode::Map);
    const bool show_glance = (mode_ == NavScreenMode::GreenGlance);
    const bool show_compass = (mode_ == NavScreenMode::Compass);
    const bool show_telem = (mode_ == NavScreenMode::Telemetry);

    if (map_) lv_obj_set_hidden(map_, !show_map || (!has_basemap_ && route_.empty()));
    if (puck_) lv_obj_set_hidden(puck_, !show_map || !marker_shown_);
    if (clock_pill_) lv_obj_set_hidden(clock_pill_, !show_map || !hud_enabled_);
    if (hud_bottom_) lv_obj_set_hidden(hud_bottom_, !show_map || !hud_enabled_);
    if (zoom_pill_ && !show_map) lv_obj_set_hidden(zoom_pill_, true);
    if (glance_) lv_obj_set_hidden(glance_, !show_glance);
    if (compass_) lv_obj_set_hidden(compass_, !show_compass);
    if (telemetry_) lv_obj_set_hidden(telemetry_, !show_telem);

    const bool allow_hazard = (show_map || show_glance) && hazard_badge_on_;
    if (limit_badge_) {
        lv_obj_set_hidden(limit_badge_, !allow_hazard);
        if (allow_hazard) lv_obj_move_foreground(limit_badge_);
    }
    if (hazard_dist_pill_) {
        const bool show_dist = allow_hazard && hazard_badge_distance_ > 0;
        lv_obj_set_hidden(hazard_dist_pill_, !show_dist);
        if (show_dist) lv_obj_move_foreground(hazard_dist_pill_);
    }

    update_page_dots();
}

void NavFace::clear()
{
    route_.clear();
    route_bounds_seen_ = geo::Bounds{};
    geometry_only_ = false;
    has_basemap_ = false;
    map_bounds_ = geo::Bounds{};
    map_w_ = map_h_ = 0;
    vp_dirty_ = true;
    if (map_ != nullptr) {
        lv_image_set_src(map_, nullptr);
        lv_obj_set_hidden(map_, true);
    }
    base_.reset();
    hide_marker();
    if (limit_badge_) lv_obj_set_hidden(limit_badge_, true);
    if (hazard_dist_pill_) lv_obj_set_hidden(hazard_dist_pill_, true);
    hazard_badge_on_ = false;
    hazard_badge_distance_ = 0;
    hazard_badge_limit_ = 0;
    top_row_dist_w_ = -1;
}

bool NavFace::set_basemap(uint16_t * pixels, int w, int h, const geo::Bounds & bounds)
{
    if (pixels == nullptr || w <= 0 || h <= 0) return false;
    base_.adopt(pixels, static_cast<size_t>(w) * static_cast<size_t>(h));
    map_w_ = w;
    map_h_ = h;
    map_bounds_ = bounds;
    map_bounds_.valid = true;
    has_basemap_ = true;
    vp_dirty_ = true;
    render_map_viewport();
    return true;
}

void NavFace::set_route(const std::vector<geo::PointE7> & route,
                        const geo::Bounds & bounds, bool geometry_only)
{
    const bool unchanged =
        geometry_only == geometry_only_ &&
        route.size() == route_.size() &&
        bounds.valid == route_bounds_seen_.valid &&
        bounds.south == route_bounds_seen_.south &&
        bounds.north == route_bounds_seen_.north &&
        bounds.west == route_bounds_seen_.west &&
        bounds.east == route_bounds_seen_.east &&
        (route.empty() ||
         std::memcmp(route.data(), route_.data(), route.size() * sizeof(geo::PointE7)) == 0);
    if (unchanged) return;
    route_bounds_seen_ = bounds;
    route_ = route;
    geometry_only_ = geometry_only;
    if (!has_basemap_ && bounds.valid) {
        map_bounds_ = geo::pad_bounds(bounds, 0.08);
        map_w_ = panel_w_;
        map_h_ = panel_h_;
    }
    vp_dirty_ = true;
    render_map_viewport();
}

void NavFace::render_map_viewport()
{
    if (root_ == nullptr || !viewport_.valid() || map_w_ <= 0 || map_h_ <= 0) return;

    const double scale = zoom_scale_for_step(zoom_step_);
    const int focus_x = panel_w_ / 2;
    const int focus_y = hud_enabled_ ? (card_y_ - 66) : (panel_h_ / 2);

    int map_cx = map_w_ / 2;
    int map_cy = map_h_ / 2;
    int scr_cx = panel_w_ / 2;
    int scr_cy = panel_h_ / 2;
    if (position_valid_ && map_bounds_.valid && view_mode_ == TPATH_VIEW_FOLLOW) {
        int mx = 0, my = 0;
        if (geo::project_e7(map_bounds_, map_w_, map_h_, position_, &mx, &my)) {
            map_cx = mx;
            map_cy = my;
            scr_cx = focus_x;
            scr_cy = focus_y;
        }
    } else if (view_mode_ != TPATH_VIEW_FOLLOW && map_w_ > panel_w_) {
        // Fit whole basemap when in OVERVIEW.
        const double fit = static_cast<double>(panel_w_) / static_cast<double>(map_w_);
        map_cx = map_w_ / 2;
        map_cy = map_h_ / 2;
        scr_cx = panel_w_ / 2;
        scr_cy = panel_h_ / 2;
        if (!vp_dirty_ && zoom_step_ == vp_last_zoom_ &&
            map_cx == vp_last_mx_ && map_cy == vp_last_my_ &&
            night_mode_ == vp_last_night_) {
            return;
        }
        vp_last_zoom_ = zoom_step_;
        vp_last_mx_ = map_cx;
        vp_last_my_ = map_cy;
        vp_last_night_ = night_mode_;
        vp_dirty_ = false;

        const double eff_scale = fit * scale;
        const int32_t inv_fp = static_cast<int32_t>(std::lround(65536.0 / eff_scale));
        uint16_t * dst = viewport_.data();
        const uint16_t bg = night_mode_ ? kMapBackgroundNight : kMapBackgroundDay;
        const uint16_t * src = has_basemap_ ? base_.data() : nullptr;
        for (int y = 0; y < panel_h_; ++y) {
            const int32_t sy = map_cy + static_cast<int32_t>((static_cast<int64_t>(y - scr_cy) * inv_fp) >> 16);
            uint16_t * row = dst + static_cast<size_t>(y) * panel_w_;
            if (!src || sy < 0 || sy >= map_h_) {
                for (int x = 0; x < panel_w_; ++x) row[x] = bg;
                continue;
            }
            const uint16_t * srow = src + static_cast<size_t>(sy) * map_w_;
            for (int x = 0; x < panel_w_; ++x) {
                const int32_t sx = map_cx + static_cast<int32_t>((static_cast<int64_t>(x - scr_cx) * inv_fp) >> 16);
                row[x] = (sx >= 0 && sx < map_w_) ? srow[sx] : bg;
            }
        }
        if (geometry_only_ && route_.size() >= 2) {
            std::vector<int> xs, ys;
            xs.reserve(route_.size());
            ys.reserve(route_.size());
            for (const geo::PointE7 & p : route_) {
                int mx = 0, my = 0;
                if (geo::project_e7(map_bounds_, map_w_, map_h_, p, &mx, &my)) {
                    xs.push_back(scr_cx + static_cast<int>(std::lround((mx - map_cx) * eff_scale)));
                    ys.push_back(scr_cy + static_cast<int>(std::lround((my - map_cy) * eff_scale)));
                }
            }
            if (xs.size() >= 2) {
                raster::draw_route_with_chevrons(dst, panel_w_, panel_h_, xs.data(), ys.data(), xs.size(), 1);
            }
        }
        static lv_image_dsc_t vp_dsc;
        describe_image(&vp_dsc, dst, panel_w_, panel_h_);
        lv_image_set_src(map_, &vp_dsc);
        lv_image_set_scale(map_, 256);
        lv_image_set_offset_x(map_, 0);
        lv_image_set_offset_y(map_, 0);
        lv_obj_set_pos(map_, 0, 0);
        if (navigating_ && mode_ == NavScreenMode::Map) lv_obj_set_hidden(map_, false);
        lv_obj_invalidate(map_);
        return;
    }

    if (!vp_dirty_ && zoom_step_ == vp_last_zoom_ &&
        map_cx == vp_last_mx_ && map_cy == vp_last_my_ &&
        night_mode_ == vp_last_night_) {
        return;
    }
    vp_last_zoom_ = zoom_step_;
    vp_last_mx_ = map_cx;
    vp_last_my_ = map_cy;
    vp_last_night_ = night_mode_;
    vp_dirty_ = false;

    const int32_t inv_fp = static_cast<int32_t>(std::lround(65536.0 / scale));
    uint16_t * dst = viewport_.data();
    const uint16_t bg = night_mode_ ? kMapBackgroundNight : kMapBackgroundDay;
    const uint16_t * src = has_basemap_ ? base_.data() : nullptr;

    for (int y = 0; y < panel_h_; ++y) {
        const int32_t sy = map_cy + static_cast<int32_t>((static_cast<int64_t>(y - scr_cy) * inv_fp) >> 16);
        uint16_t * row = dst + static_cast<size_t>(y) * panel_w_;
        if (!src || sy < 0 || sy >= map_h_) {
            for (int x = 0; x < panel_w_; ++x) row[x] = bg;
            continue;
        }
        const uint16_t * srow = src + static_cast<size_t>(sy) * map_w_;
        for (int x = 0; x < panel_w_; ++x) {
            const int32_t sx = map_cx + static_cast<int32_t>((static_cast<int64_t>(x - scr_cx) * inv_fp) >> 16);
            row[x] = (sx >= 0 && sx < map_w_) ? srow[sx] : bg;
        }
    }

    if (geometry_only_ && route_.size() >= 2) {
        std::vector<int> xs, ys;
        xs.reserve(route_.size());
        ys.reserve(route_.size());
        auto flush_run = [&]() {
            if (xs.size() >= 2) {
                raster::draw_route_with_chevrons(dst, panel_w_, panel_h_,
                                                 xs.data(), ys.data(),
                                                 xs.size(), 1);
            }
            xs.clear();
            ys.clear();
        };
        for (const geo::PointE7 & p : route_) {
            int mx = 0, my = 0;
            if (!geo::project_e7(map_bounds_, map_w_, map_h_, p, &mx, &my)) {
                flush_run();
                continue;
            }
            const int sx = scr_cx + static_cast<int>(std::lround((mx - map_cx) * scale));
            const int sy = scr_cy + static_cast<int>(std::lround((my - map_cy) * scale));
            xs.push_back(sx);
            ys.push_back(sy);
        }
        flush_run();
    }

    static lv_image_dsc_t vp_dsc;
    describe_image(&vp_dsc, dst, panel_w_, panel_h_);
    lv_image_set_src(map_, &vp_dsc);
    lv_image_set_scale(map_, 256);
    lv_image_set_offset_x(map_, 0);
    lv_image_set_offset_y(map_, 0);
    lv_obj_set_pos(map_, 0, 0);
    if (navigating_ && mode_ == NavScreenMode::Map) {
        lv_obj_set_hidden(map_, false);
    }
    lv_obj_invalidate(map_);
}

void NavFace::reset_perf_stats()
{
    last_compass_us_ = 0;
    max_compass_us_ = 0;
    compass_frames_ = 0;
    last_lean_us_ = 0;
}

void NavFace::bake_compass_bg()
{
    if (!compass_bg_.valid()) return;
    uint16_t * px = compass_bg_.data();
    std::memset(px, 0, static_cast<size_t>(kCompassSize) * static_cast<size_t>(kCompassSize) * sizeof(uint16_t));
    const float cx = (kCompassSize - 1) * 0.5f;
    const float cy = (kCompassSize - 1) * 0.5f;
    // Static dial disc, metallic bezels, and 12-o'clock lubber triangle rendered ONCE at boot.
    draw_disc_565(px, kCompassSize, kCompassSize, cx, cy, 198.0f, kRgbNavyDial);
    draw_ring_565(px, kCompassSize, kCompassSize, cx, cy, 197.0f, 3.0f, kRgbBezelOuter);
    draw_ring_565(px, kCompassSize, kCompassSize, cx, cy, 173.0f, 1.5f, kRgbBezelInner);
    draw_ring_565(px, kCompassSize, kCompassSize, cx, cy, 118.0f, 1.2f, kRgbBezelSubtle);
    draw_triangle_565(px, kCompassSize, kCompassSize,
                      cx, cy - 183.0f,
                      cx - 8.5f, cy - 200.0f,
                      cx + 8.5f, cy - 200.0f,
                      kRgbAmber);
}

void NavFace::bake_lean_bg()
{
    if (!lean_bg_.valid()) return;
    uint16_t * px = lean_bg_.data();
    std::memset(px, 0, static_cast<size_t>(kLeanW) * static_cast<size_t>(kLeanH) * sizeof(uint16_t));
    constexpr float cx = 170.0f;
    constexpr float cy = 174.0f;
    constexpr float r = 148.0f;
    draw_arc_565(px, kLeanW, kLeanH, cx, cy, r, 18.0f, -60.0f, 60.0f, kRgbTrack);
    const float kDegToRad = static_cast<float>(kPi) / 180.0f;
    for (int d = -60; d <= 60; d += 15) {
        const float ang = d * kDegToRad;
        const float s = std::sin(ang);
        const float c = -std::cos(ang);
        const float r0 = (d == 0) ? (r - 16.0f) : (r - 13.0f);
        const float r1 = (d == 0) ? (r + 16.0f) : (r + 13.0f);
        const uint16_t tcol = (d == 0) ? kRgbWhite : kRgbTickMid;
        draw_line_565(px, kLeanW, kLeanH, cx + s * r0, cy + c * r0,
                      cx + s * r1, cy + c * r1, (d == 0) ? 3.0f : 2.0f, tcol);
    }
}

void NavFace::render_compass_rose(double heading_deg, double target_bearing_deg, bool has_target)
{
    if (!compass_buf_.valid() || !compass_bg_.valid() || !compass_img_) return;

    float nh = static_cast<float>(std::fmod(heading_deg, 360.0));
    if (!std::isfinite(nh)) nh = 0.0f;
    if (nh < 0.0f) nh += 360.0f;
    const int hdg_bucket = static_cast<int>(std::lround(nh / 3.0f)) % 120;
    float nt = static_cast<float>(std::fmod(target_bearing_deg, 360.0));
    if (!std::isfinite(nt)) nt = 0.0f;
    if (nt < 0.0f) nt += 360.0f;
    const int tgt_bucket = has_target ? (static_cast<int>(std::lround(nt / 3.0f)) % 120) : -1;

    if (hdg_bucket == compass_rose_hdg_bucket_ &&
        tgt_bucket == compass_rose_tgt_bucket_ &&
        has_target == compass_rose_has_tgt_) {
        return;
    }
    const bool first_draw = (compass_rose_hdg_bucket_ == -999);
    if (!first_draw && now_ms_ != 0 && (now_ms_ - last_compass_render_ms_ < 80u)) {
        return;
    }
    last_compass_render_ms_ = now_ms_;
    compass_rose_hdg_bucket_ = hdg_bucket;
    compass_rose_tgt_bucket_ = tgt_bucket;
    compass_rose_has_tgt_ = has_target;

    const uint32_t t0_us = micros();
    uint16_t * px = compass_buf_.data();
    std::memcpy(px, compass_bg_.data(),
                static_cast<size_t>(kCompassSize) * static_cast<size_t>(kCompassSize) * sizeof(uint16_t));
    const float cx = (kCompassSize - 1) * 0.5f;
    const float cy = (kCompassSize - 1) * 0.5f;
    const float kDegToRad = static_cast<float>(kPi) / 180.0f;
    const float hdg_q = static_cast<float>(hdg_bucket * 3);

    // 72 rotating tick marks (tight bounding boxes, hardware float).
    for (int deg = 0; deg < 360; deg += 5) {
        const float ang = (static_cast<float>(deg) - hdg_q) * kDegToRad;
        const float s = std::sin(ang);
        const float c = -std::cos(ang);
        float r_in = 186.0f;
        float thick = 1.4f;
        uint16_t col = kRgbTickMinor;
        if (deg % 30 == 0) {
            r_in = 176.0f;
            thick = 3.0f;
            col = (deg == 0) ? kRgbRedNorth : kRgbTickMajor;
        } else if (deg % 15 == 0) {
            r_in = 181.0f;
            thick = 2.0f;
            col = kRgbTickMid;
        }
        draw_line_565(px, kCompassSize, kCompassSize,
                      cx + s * r_in, cy + c * r_in,
                      cx + s * 194.0f, cy + c * 194.0f, thick, col);
    }

    // Rotating North red pointer triangle on bezel.
    {
        const float ang = -hdg_q * kDegToRad;
        const float ux = std::sin(ang);
        const float uy = -std::cos(ang);
        const float nx = -uy;
        const float ny = ux;
        draw_triangle_565(px, kCompassSize, kCompassSize,
                          cx + ux * 164.0f, cy + uy * 164.0f,
                          cx + ux * 177.0f + nx * 7.5f, cy + uy * 177.0f + ny * 7.5f,
                          cx + ux * 177.0f - nx * 7.5f, cy + uy * 177.0f - ny * 7.5f,
                          kRgbRedNorth);
    }

    // Glowing sky-blue target beacon dot around bezel when a route exists.
    if (has_target) {
        const float ang = (static_cast<float>(tgt_bucket * 3) - hdg_q) * kDegToRad;
        const float bx = cx + std::sin(ang) * 185.0f;
        const float by = cy - std::cos(ang) * 185.0f;
        draw_disc_565(px, kCompassSize, kCompassSize, bx, by, 10.0f, kRgbSkyBlue);
        draw_disc_565(px, kCompassSize, kCompassSize, bx, by, 4.5f, kRgbWhite);
    }

    static lv_image_dsc_t compass_dsc;
    describe_image(&compass_dsc, px, kCompassSize, kCompassSize);
    lv_image_set_src(compass_img_, &compass_dsc);
    lv_obj_invalidate(compass_img_);

    const uint32_t dt_us = micros() - t0_us;
    last_compass_us_ = dt_us;
    if (dt_us > max_compass_us_) max_compass_us_ = dt_us;
    ++compass_frames_;
}

void NavFace::render_lean_arc(float lean_deg, float peak_left, float peak_right)
{
    if (!lean_buf_.valid() || !lean_bg_.valid() || !telem_lean_img_) return;
    if (!std::isfinite(lean_deg)) lean_deg = 0.0f;
    if (!std::isfinite(peak_left)) peak_left = 0.0f;
    if (!std::isfinite(peak_right)) peak_right = 0.0f;
    const int cl = std::max(-60, std::min(60, static_cast<int>(std::lround(lean_deg / 2.0f)) * 2));
    const int pl = std::max(0, std::min(60, static_cast<int>(std::lround(peak_left))));
    const int pr = std::max(0, std::min(60, static_cast<int>(std::lround(peak_right))));
    const int key = (cl + 64) * 10000 + pl * 100 + pr;
    if (key == lean_render_key_) return;
    const bool first_draw = (lean_render_key_ == -999999);
    if (!first_draw && now_ms_ != 0 && (now_ms_ - last_lean_render_ms_ < 80u)) {
        return;
    }
    last_lean_render_ms_ = now_ms_;
    lean_render_key_ = key;

    const uint32_t t0_us = micros();
    uint16_t * px = lean_buf_.data();
    std::memcpy(px, lean_bg_.data(),
                static_cast<size_t>(kLeanW) * static_cast<size_t>(kLeanH) * sizeof(uint16_t));
    constexpr float cx = 170.0f;
    constexpr float cy = 174.0f;
    constexpr float r = 148.0f;
    const float kDegToRad = static_cast<float>(kPi) / 180.0f;

    if (std::abs(cl) > 0) {
        const uint16_t col = (std::abs(cl) >= 40) ? kRgbRedNorth
                             : (std::abs(cl) >= 30 ? kRgbAmber : kRgbSkyBlue);
        draw_arc_565(px, kLeanW, kLeanH, cx, cy, r, 14.0f, 0.0f, static_cast<float>(cl), col);
    }

    auto peak_dot = [&](int deg) {
        if (std::abs(deg) < 3) return;
        const float ang = deg * kDegToRad;
        const float bx = cx + std::sin(ang) * r;
        const float by = cy - std::cos(ang) * r;
        const uint16_t col = (std::abs(deg) >= 40) ? kRgbRedNorth : kRgbAmber;
        draw_disc_565(px, kLeanW, kLeanH, bx, by, 9.0f, col);
        draw_disc_565(px, kLeanW, kLeanH, bx, by, 4.0f, kRgbWhite);
    };
    peak_dot(-pl);
    peak_dot(pr);

    static lv_image_dsc_t lean_dsc;
    describe_image(&lean_dsc, px, kLeanW, kLeanH);
    lv_image_set_src(telem_lean_img_, &lean_dsc);
    lv_obj_invalidate(telem_lean_img_);
    last_lean_us_ = micros() - t0_us;
}

void NavFace::set_glance_speed_digits(const char * text)
{
    if (!text || std::strcmp(glance_speed_cache_, text) == 0) return;
    std::snprintf(glance_speed_cache_, sizeof(glance_speed_cache_), "%s", text);
    if (!glance_speed_bitmap_) {
        glance_speed_bitmap_ = new uint8_t[static_cast<size_t>(kGlanceSpeedW) * static_cast<size_t>(kGlanceSpeedH)];
        if (!glance_speed_bitmap_) return;
    }
    draw_big_digits_a8(glance_speed_bitmap_, kGlanceSpeedW, kGlanceSpeedH, text);
    static lv_image_dsc_t spd_dsc;
    describe_image_a8(&spd_dsc, glance_speed_bitmap_, kGlanceSpeedW, kGlanceSpeedH);
    if (glance_speed_img_) {
        lv_image_set_src(glance_speed_img_, &spd_dsc);
        lv_obj_invalidate(glance_speed_img_);
    }
}

void NavFace::set_puck_arrow(double bearing_deg)
{
    double norm = std::fmod(bearing_deg, 360.0);
    if (norm < 0.0) norm += 360.0;
    const int bucket = static_cast<int>(std::lround(norm / 5.0)) % 72;
    if (bucket == puck_bearing_bucket_ && puck_arrow_bitmap_ != nullptr) return;
    puck_bearing_bucket_ = bucket;
    if (!puck_arrow_bitmap_) {
        puck_arrow_bitmap_ = new uint8_t[static_cast<size_t>(kPuckArrowSize) * kPuckArrowSize];
        if (!puck_arrow_bitmap_) return;
    }
    std::memset(puck_arrow_bitmap_, 0, static_cast<size_t>(kPuckArrowSize) * kPuckArrowSize);
    draw_puck_dart_a8(puck_arrow_bitmap_, kPuckArrowSize, bucket * 5.0);
    static lv_image_dsc_t puck_dsc;
    describe_image_a8(&puck_dsc, puck_arrow_bitmap_, kPuckArrowSize, kPuckArrowSize);
    if (puck_arrow_) lv_image_set_src(puck_arrow_, &puck_dsc);
}

void NavFace::set_maneuver_icon(uint8_t maneuver)
{
    if (icon_maneuver_ == static_cast<int>(maneuver)) return;
    icon_maneuver_ = static_cast<int>(maneuver);
    if (!icon_bitmap_) {
        icon_bitmap_ = new uint8_t[static_cast<size_t>(kIconSize) * kIconSize];
        if (!icon_bitmap_) return;
    }
    std::memset(icon_bitmap_, 0, static_cast<size_t>(kIconSize) * kIconSize);
    draw_maneuver_a8(icon_bitmap_, kIconSize, maneuver);
    static lv_image_dsc_t icon_dsc;
    describe_image_a8(&icon_dsc, icon_bitmap_, kIconSize, kIconSize);
    if (icon_) lv_image_set_src(icon_, &icon_dsc);
}

void NavFace::set_glance_icon(uint8_t maneuver)
{
    if (glance_maneuver_ == static_cast<int>(maneuver)) return;
    glance_maneuver_ = static_cast<int>(maneuver);
    if (!glance_icon_bitmap_) {
        glance_icon_bitmap_ = new uint8_t[static_cast<size_t>(kGlanceIconSize) * kGlanceIconSize];
        if (!glance_icon_bitmap_) return;
    }
    std::memset(glance_icon_bitmap_, 0, static_cast<size_t>(kGlanceIconSize) * kGlanceIconSize);
    draw_maneuver_a8(glance_icon_bitmap_, kGlanceIconSize, maneuver);
    static lv_image_dsc_t dsc;
    describe_image_a8(&dsc, glance_icon_bitmap_, kGlanceIconSize, kGlanceIconSize);
    if (glance_icon_) lv_image_set_src(glance_icon_, &dsc);
}

void NavFace::set_then_icon(uint8_t maneuver)
{
    if (then_maneuver_ == static_cast<int>(maneuver)) return;
    then_maneuver_ = static_cast<int>(maneuver);
    if (!then_icon_bitmap_) {
        then_icon_bitmap_ = new uint8_t[static_cast<size_t>(kThenIconSize) * kThenIconSize];
        if (!then_icon_bitmap_) return;
    }
    std::memset(then_icon_bitmap_, 0, static_cast<size_t>(kThenIconSize) * kThenIconSize);
    draw_maneuver_a8(then_icon_bitmap_, kThenIconSize, maneuver);
    static lv_image_dsc_t dsc;
    describe_image_a8(&dsc, then_icon_bitmap_, kThenIconSize, kThenIconSize);
    if (glance_then_icon_) lv_image_set_src(glance_then_icon_, &dsc);
}

void NavFace::set_compass_needle(double rel_deg)
{
    double norm = std::fmod(rel_deg, 360.0);
    if (!std::isfinite(norm)) norm = 0.0;
    if (norm < 0.0) norm += 360.0;
    const int bucket = static_cast<int>(std::lround(norm / 3.0)) % 120;
    if (bucket == compass_bucket_ && compass_needle_bitmap_ != nullptr) return;
    compass_bucket_ = bucket;
    if (!compass_needle_bitmap_) {
        compass_needle_bitmap_ = new uint8_t[static_cast<size_t>(kCompassNeedleSize) * kCompassNeedleSize];
        if (!compass_needle_bitmap_) return;
    }
    std::memset(compass_needle_bitmap_, 0, static_cast<size_t>(kCompassNeedleSize) * kCompassNeedleSize);
    draw_puck_dart_a8(compass_needle_bitmap_, kCompassNeedleSize, bucket * 3.0);
    static lv_image_dsc_t dsc;
    describe_image_a8(&dsc, compass_needle_bitmap_, kCompassNeedleSize, kCompassNeedleSize);
    if (compass_needle_) lv_image_set_src(compass_needle_, &dsc);
}

void NavFace::layout_top_row(const char * distance_text)
{
    if (!icon_ || !distance_ || card_w_ <= 0) return;
    lv_point_t dist_size{};
    lv_text_get_size(&dist_size, distance_text, &lv_font_montserrat_32, 0, 0,
                     LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (dist_size.x == top_row_dist_w_) return;
    top_row_dist_w_ = dist_size.x;
    const int inner_w = card_w_ - 2 * kCardPadX;
    const int group_w = kIconSize + kCardArrowGap + dist_size.x;
    const int start_x = kCardPadX + std::max(0, (inner_w - group_w) / 2);
    const int dist_x = start_x + kIconSize + kCardArrowGap;
    const int dist_w = std::max(1, card_w_ - kCardPadX - dist_x);
    lv_obj_set_pos(icon_, start_x, 10);
    lv_obj_set_pos(distance_, dist_x, 16);
    lv_obj_set_width(distance_, dist_w);
}

void NavFace::update_hazard_badge(const tpath::Hazard & hazard)
{
    if (!limit_badge_ || !limit_label_) return;
    const bool on = hazard.kind != TPATH_HAZARD_NONE;
    if (!on) {
        if (hazard_badge_on_) {
            lv_obj_set_hidden(limit_badge_, true);
            if (hazard_dist_pill_) lv_obj_set_hidden(hazard_dist_pill_, true);
            hazard_badge_on_ = false;
            hazard_badge_distance_ = 0;
            hazard_badge_limit_ = 0;
            Serial.println("[nav] hazard badge cleared");
        }
        return;
    }

    char limit_buf[16];
    int font_bucket = 24;
    uint32_t text_col = kSignTextHex;
    int label_y = 12;
    if (hazard.speed_limit_kmh > 0) {
        std::snprintf(limit_buf, sizeof(limit_buf), "%u", static_cast<unsigned>(hazard.speed_limit_kmh));
        if (hazard.speed_limit_kmh >= 100) { font_bucket = 20; label_y = 14; }
    } else {
        std::snprintf(limit_buf, sizeof(limit_buf), "CAM");
        font_bucket = 14;
        text_col = kSignRedHex;
        label_y = 18;
    }

    if (font_bucket != limit_font_bucket_) {
        const lv_font_t * font = (font_bucket == 20) ? &lv_font_montserrat_20
                                 : (font_bucket == 14 ? &lv_font_montserrat_14 : &lv_font_montserrat_24);
        lv_obj_set_style_text_font(limit_label_, font, LV_PART_MAIN);
        lv_obj_set_pos(limit_label_, 0, label_y);
        limit_font_bucket_ = font_bucket;
    }
    if (text_col != limit_text_colour_) {
        lv_obj_set_style_text_color(limit_label_, lv_color_hex(text_col), LV_PART_MAIN);
        limit_text_colour_ = text_col;
    }
    set_text_if_changed(limit_label_, limit_buf);

    const bool allow_show = navigating_ && (mode_ == NavScreenMode::Map || mode_ == NavScreenMode::GreenGlance);
    if (hazard_dist_pill_ && hazard_dist_label_) {
        if (hazard.distance_m > 0) {
            set_text_if_changed(hazard_dist_label_, format_dist_units(hazard.distance_m, metric_).c_str());
            lv_obj_set_hidden(hazard_dist_pill_, !allow_show);
            if (allow_show) lv_obj_move_foreground(hazard_dist_pill_);
        } else {
            lv_obj_set_hidden(hazard_dist_pill_, true);
        }
    }

    if (!hazard_badge_on_ || hazard.distance_m != hazard_badge_distance_ ||
        hazard.speed_limit_kmh != hazard_badge_limit_) {
        lv_obj_set_hidden(limit_badge_, !allow_show);
        if (allow_show) lv_obj_move_foreground(limit_badge_);
        hazard_badge_on_ = true;
        hazard_badge_distance_ = hazard.distance_m;
        hazard_badge_limit_ = hazard.speed_limit_kmh;
    }
}

void NavFace::set_position(const geo::PointE7 & position, double bearing_deg, bool valid)
{
    position_ = position;
    bearing_deg_ = bearing_deg;
    position_valid_ = valid;
    set_puck_arrow(bearing_deg);
    if (navigating_ && mode_ == NavScreenMode::Map) {
        render_map_viewport();
    }
    update_marker_position();
}

void NavFace::update_marker_position()
{
    if (!puck_) return;
    if (!position_valid_ || map_w_ <= 0 || map_h_ <= 0) {
        hide_marker();
        return;
    }
    int mx = 0, my = 0;
    if (!geo::project_e7(map_bounds_, map_w_, map_h_, position_, &mx, &my)) {
        hide_marker();
        return;
    }

    int sx = panel_w_ / 2;
    int sy = hud_enabled_ ? (card_y_ - 66) : (panel_h_ / 2);
    if (view_mode_ != TPATH_VIEW_FOLLOW) {
        const double fit = (map_w_ > panel_w_) ? (static_cast<double>(panel_w_) / map_w_) : 1.0;
        const double eff_scale = fit * zoom_scale_for_step(zoom_step_);
        sx = panel_w_ / 2 + static_cast<int>(std::lround((mx - map_w_ / 2) * eff_scale));
        sy = panel_h_ / 2 + static_cast<int>(std::lround((my - map_h_ / 2) * eff_scale));
    }

    const int px = sx - kPuckSize / 2;
    const int py = sy - kPuckSize / 2;
    if (!marker_shown_ || px != marker_x_ || py != marker_y_) {
        lv_obj_set_pos(puck_, px, py);
        marker_x_ = px;
        marker_y_ = py;
    }
    marker_shown_ = true;
    lv_obj_set_hidden(puck_, !(navigating_ && mode_ == NavScreenMode::Map));
}

void NavFace::hide_marker()
{
    if (puck_ && marker_shown_) lv_obj_set_hidden(puck_, true);
    marker_shown_ = false;
}

void NavFace::update_telemetry(const TelemetryData & t)
{
    telemetry_cache_ = t;
    if (!root_) return;

    if (standby_bat_) {
        char buf[32];
        if (t.battery_valid) {
            std::snprintf(buf, sizeof(buf), "BAT %u%%  |  %s",
                          static_cast<unsigned>(t.battery_pct),
                          t.usb_powered ? "USB" : "BATT");
        } else {
            std::snprintf(buf, sizeof(buf), "%s", t.usb_powered ? "USB POWER" : "BATTERY");
        }
        set_text_if_changed(standby_bat_, buf);
    }

    if (zoom_pill_ && zoom_pill_until_ms_ != 0 &&
        static_cast<int32_t>(t.now_ms - zoom_pill_until_ms_) >= 0) {
        lv_obj_set_hidden(zoom_pill_, true);
        zoom_pill_until_ms_ = 0;
    }

    if (!navigating_ || mode_ != NavScreenMode::Telemetry) return;

    const float lean = std::max(-60.0f, std::min(60.0f, t.lean_deg));
    render_lean_arc(lean, t.peak_left_deg, t.peak_right_deg);

    const int abs_lean = static_cast<int>(std::lround(std::fabs(lean)));
    char buf[56];
    if (abs_lean <= 1) {
        std::snprintf(buf, sizeof(buf), "0°");
    } else {
        std::snprintf(buf, sizeof(buf), "%c %d°", lean < 0 ? 'L' : 'R', abs_lean);
    }
    set_text_if_changed(telem_lean_val_, buf);

    std::snprintf(buf, sizeof(buf), "MAX L %d°   R %d°",
                  static_cast<int>(std::lround(t.peak_left_deg)),
                  static_cast<int>(std::lround(t.peak_right_deg)));
    set_text_if_changed(telem_lean_peak_, buf);

    const uint32_t hh = t.trip_s / 3600u;
    const uint32_t mm = (t.trip_s % 3600u) / 60u;
    const uint32_t ss = t.trip_s % 60u;
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u  |  %s",
                  static_cast<unsigned>(hh), static_cast<unsigned>(mm),
                  static_cast<unsigned>(ss),
                  format_dist_units(t.trip_m, metric_).c_str());
    set_text_if_changed(telem_trip_, buf);
    set_text_if_changed(telem_trip_state_, t.trip_running
                                               ? "RUNNING  -  Btn A pause"
                                               : "PAUSED  -  Btn A start");
    set_text_if_changed(telem_btn_sound_lbl_, t.sound_on ? "SND ON" : "MUTED");
    set_text_if_changed(telem_btn_theme_lbl_, night_mode_ ? "NIGHT" : "DAY");

    if (t.battery_valid) {
        std::snprintf(buf, sizeof(buf), "BAT %u%%  |  %s  |  %s",
                      static_cast<unsigned>(t.battery_pct),
                      t.usb_powered ? "USB" : "BATT",
                      t.ble_connected ? "BLE ON" : "NO BLE");
    } else {
        std::snprintf(buf, sizeof(buf), "%s  |  %s",
                      t.usb_powered ? "USB" : "BATTERY",
                      t.ble_connected ? "BLE ON" : "NO BLE");
    }
    set_text_if_changed(telem_power_, buf);
}

void NavFace::update_hud(const nav::Model & model)
{
    if (!root_) return;

    char clock_buf[16];
    format_clock_hhmm(model, have_tz_offset_, tz_offset_min_, clock_buf, sizeof(clock_buf));
    if (standby_clock_) set_text_if_changed(standby_clock_, clock_buf);

    const nav::State st = model.state();
    const char * standby_pill = "READY  |  BLE ON";
    const char * standby_hint = "Waiting for phone";
    if (st == nav::State::Connecting) {
        standby_pill = "CONNECTING";
        standby_hint = "Linking to phone...";
    } else if (st == nav::State::Handshake || st == nav::State::RouteReady) {
        standby_pill = "PHONE LINKED";
        standby_hint = "Open Google Maps or Share";
    }
    if (standby_status_) set_text_if_changed(standby_status_, standby_pill);
    if (standby_hint_) set_text_if_changed(standby_hint_, standby_hint);

    if (!navigating_) return;

    update_hazard_badge(model.hazard());

    const nav::StepInfo * step = model.next_step();
    const nav::StepInfo * then_step = model.following_step();
    const double eta = model.eta_s();
    char arr_buf[16];
    format_arrival_hhmm(model, eta, have_tz_offset_, tz_offset_min_, arr_buf, sizeof(arr_buf));
    const double kmh = (static_cast<double>(model.speed_cms()) / 100.0) * 3.6;
    const int disp_speed = static_cast<int>(std::lround(metric_ ? kmh : (kmh * 0.621371)));
    const char * speed_unit = metric_ ? "km/h" : "mph";

    std::string dist_str = "--";
    std::string street_str = "Waiting for route";
    uint8_t man = TPATH_MAN_STRAIGHT;
    if (step != nullptr) {
        man = step->maneuver;
        dist_str = format_dist_units(model.distance_to_next_step_m(), metric_);
        street_str = step->text.empty() ? maneuver_name(man) : step->text;
    }

    const bool off_route = model.off_route(60.0);
    const bool no_fix = st == nav::State::Degraded && !off_route;

    // Mode 1: Map View (NO duplicated arrival time — lives on Green Glance!)
    if (mode_ == NavScreenMode::Map && hud_enabled_) {
        set_text_if_changed(clock_label_, clock_buf);
        set_maneuver_icon(man);
        set_text_if_changed(distance_, dist_str.c_str());
        set_text_if_changed(instruction_, street_str.c_str());
        layout_top_row(dist_str.c_str());

        char footer[48];
        if (off_route) {
            std::snprintf(footer, sizeof(footer), "OFF ROUTE");
        } else if (no_fix) {
            std::snprintf(footer, sizeof(footer), "NO FIX");
        } else {
            std::snprintf(footer, sizeof(footer), "%s left",
                          format_dist_units(model.remaining_m(), metric_).c_str());
        }
        set_text_if_changed(status_, footer);
        const uint32_t col = (off_route || no_fix) ? kOffRouteHex : kFooterDimHex;
        if (col != status_colour_) {
            lv_obj_set_style_text_color(status_, lv_color_hex(col), LV_PART_MAIN);
            status_colour_ = col;
        }
    }

    // Mode 2: Green Glance (arm's-length turn + "Then" + ETA + giant speed)
    if (mode_ == NavScreenMode::GreenGlance) {
        set_glance_icon(man);
        set_text_if_changed(glance_dist_, dist_str.c_str());
        set_text_if_changed(glance_street_, street_str.c_str());

        const bool has_then = (then_step != nullptr);
        if (has_then) {
            set_then_icon(then_step->maneuver);
            lv_obj_set_hidden(glance_then_pill_, false);
            lv_obj_set_pos(glance_eta_, panel_w_ / 2 - 155, 250);
            lv_obj_set_pos(glance_rem_, panel_w_ / 2 - 140, 286);
        } else {
            lv_obj_set_hidden(glance_then_pill_, true);
            lv_obj_set_pos(glance_eta_, panel_w_ / 2 - 155, 232);
            lv_obj_set_pos(glance_rem_, panel_w_ / 2 - 140, 270);
        }

        char eta_line[48];
        if (off_route) {
            std::snprintf(eta_line, sizeof(eta_line), "OFF ROUTE");
        } else {
            std::snprintf(eta_line, sizeof(eta_line), "%s  |  %s",
                          geo::format_duration_s(eta).c_str(), arr_buf);
        }
        set_text_if_changed(glance_eta_, eta_line);

        char rem_line[40];
        std::snprintf(rem_line, sizeof(rem_line), "%s left",
                      format_dist_units(model.remaining_m(), metric_).c_str());
        set_text_if_changed(glance_rem_, rem_line);

        char spd_buf[12];
        std::snprintf(spd_buf, sizeof(spd_buf), "%d", std::max(0, std::min(999, disp_speed)));
        set_glance_speed_digits(spd_buf);
        set_text_if_changed(glance_speed_unit_, speed_unit);
    }

    // Mode 3: Production Aviation/Moto HSI Compass (NO speed/ETA/clock!)
    if (mode_ == NavScreenMode::Compass) {
        const int cx = panel_w_ / 2;
        const int cy = panel_h_ / 2;
        const double hdg = bearing_deg_;
        const double next_b = model.bearing_to_next_step_deg();
        const double dest_b = model.bearing_to_destination_deg();
        const bool has_tgt = (next_b >= 0.0 || dest_b >= 0.0);
        const double tgt_b = (next_b >= 0.0) ? next_b : dest_b;

        render_compass_rose(hdg, has_tgt ? tgt_b : 0.0, has_tgt);

        for (int i = 0; i < 4; ++i) {
            if (!compass_cardinals_[i]) continue;
            const double ang = (i * 90.0 - hdg) * kPi / 180.0;
            const int lx = cx + static_cast<int>(std::lround(std::sin(ang) * 138.0)) - 14;
            const int ly = cy - static_cast<int>(std::lround(std::cos(ang) * 138.0)) - ((i == 0) ? 13 : 11);
            lv_obj_set_pos(compass_cardinals_[i], lx, ly);
        }
        set_compass_needle(has_tgt ? (tgt_b - hdg) : -hdg);
        set_text_if_changed(compass_dist_, dist_str.c_str());

        char hbuf[32];
        double nh = std::fmod(hdg, 360.0);
        if (nh < 0.0) nh += 360.0;
        std::snprintf(hbuf, sizeof(hbuf), "%s  %03d°", cardinal_label16(nh),
                      static_cast<int>(std::lround(nh)) % 360);
        set_text_if_changed(compass_heading_, hbuf);
        set_text_if_changed(compass_sub_, has_tgt ? "NEXT TURN" : "FREE COMPASS");
    }
}

}  // namespace ui
}  // namespace watch
