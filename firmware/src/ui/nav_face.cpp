// nav_face.cpp — 4-mode LVGL navigation screen for the 468x468 round AMOLED.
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
constexpr uint32_t kTealSubHex = 0xD1FAE5u;

// Standby & cockpit palette.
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
constexpr int kIconSize = 48;
constexpr int kThenIconSize = 20;
constexpr int kCompassNeedleSize = 88;
constexpr int kStandbyEmblemSize = 88;
constexpr int kStandbyEmblemBorder = 2;
constexpr int kStandbyDartSize = 48;
constexpr int kStandbyPillW = 214;
constexpr int kStandbyPillH = 36;

constexpr int kTelemBtnW = 100;
constexpr int kTelemBtnH = 46;
constexpr int kTelemBtnGap = 8;

constexpr double kPi = 3.14159265358979323846;

// --- A8 alpha-mask drawing helpers ------------------------------------------

inline void put_a8(uint8_t * px, int size, int x, int y, uint8_t a)
{
    if (x < 0 || y < 0 || x >= size || y >= size) {
        return;
    }
    uint8_t & dst = px[static_cast<size_t>(y) * size + x];
    if (a > dst) {
        dst = a;
    }
}

void disc_a8(uint8_t * px, int size, double cx, double cy, double r)
{
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - r - 1.0)));
    const int x1 = std::min(size - 1, static_cast<int>(std::ceil(cx + r + 1.0)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - r - 1.0)));
    const int y1 = std::min(size - 1, static_cast<int>(std::ceil(cy + r + 1.0)));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double d = std::hypot(x - cx, y - cy);
            if (d <= r - 0.5) {
                put_a8(px, size, x, y, 255);
            } else if (d < r + 0.5) {
                put_a8(px, size, x, y, static_cast<uint8_t>(std::lround((r + 0.5 - d) * 255.0)));
            }
        }
    }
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
                put_a8(px, size, x, y, 255);
            } else if (d < half + 0.5) {
                put_a8(px, size, x, y, static_cast<uint8_t>(std::lround((half + 0.5 - d) * 255.0)));
            }
        }
    }
}

void line_a8(uint8_t * px, int size, double x0, double y0, double x1, double y1,
             double thickness)
{
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    const double len2 = dx * dx + dy * dy;
    const double r = thickness * 0.5;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - r - 1.0)));
    const int max_x = std::min(size - 1, static_cast<int>(std::ceil(std::max(x0, x1) + r + 1.0)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - r - 1.0)));
    const int max_y = std::min(size - 1, static_cast<int>(std::ceil(std::max(y0, y1) + r + 1.0)));
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            double t = 0.0;
            if (len2 > 1e-6) {
                t = std::max(0.0, std::min(1.0, ((x - x0) * dx + (y - y0) * dy) / len2));
            }
            const double d = std::hypot(x - (x0 + t * dx), y - (y0 + t * dy));
            if (d <= r - 0.5) {
                put_a8(px, size, x, y, 255);
            } else if (d < r + 0.5) {
                put_a8(px, size, x, y, static_cast<uint8_t>(std::lround((r + 0.5 - d) * 255.0)));
            }
        }
    }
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
                put_a8(px, size, x, y, 255);
            } else if (dmin > -0.5) {
                put_a8(px, size, x, y, static_cast<uint8_t>(std::lround((dmin + 0.5) * 255.0)));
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
    const double t = std::max(2.0, 6.2 * s);
    const double hl = 13.0 * s;
    const double hw = 9.5 * s;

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
        ring_a8(px, size, c, c, 15.0 * s, std::max(1.8, 4.5 * s));
        disc_a8(px, size, c, c, 6.5 * s);
        return;
    case TPATH_MAN_ROUNDABOUT_ENTER:
    case TPATH_MAN_ROUNDABOUT_EXIT:
        ring_a8(px, size, c, c - 2.0 * s, 11.0 * s, std::max(1.8, 4.5 * s));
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

    const double tip_x = c + ux * 8.8 * s;
    const double tip_y = c + uy * 8.8 * s;
    const double tail_l_x = c - ux * 6.8 * s + nx * 6.4 * s;
    const double tail_l_y = c - uy * 6.8 * s + ny * 6.4 * s;
    const double tail_r_x = c - ux * 6.8 * s - nx * 6.4 * s;
    const double tail_r_y = c - uy * 6.8 * s - ny * 6.4 * s;
    const double notch_x = c - ux * 3.0 * s;
    const double notch_y = c - uy * 3.0 * s;

    triangle_a8(px, size, tip_x, tip_y, tail_l_x, tail_l_y, notch_x, notch_y);
    triangle_a8(px, size, tip_x, tip_y, notch_x, notch_y, tail_r_x, tail_r_y);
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
    if (label == nullptr || text == nullptr) {
        return;
    }
    const char * current = lv_label_get_text(label);
    if (current != nullptr && std::strcmp(current, text) == 0) {
        return;
    }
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

void format_clock_hhmm(const nav::Model & model, char * out, size_t out_len)
{
    const std::time_t now_sys = std::time(nullptr);
    struct tm local_tm{};
    if (now_sys >= 1577836800 && safe_localtime(&now_sys, &local_tm) &&
        local_tm.tm_year + 1900 >= 2020) {
        std::snprintf(out, out_len, "%02d:%02d", local_tm.tm_hour, local_tm.tm_min);
        return;
    }
    const uint32_t fix_ts = model.fix_unix_time();
    if (fix_ts >= 1577836800u) {
        const std::time_t ft = static_cast<std::time_t>(fix_ts);
        if (safe_gmtime(&ft, &local_tm)) {
            std::snprintf(out, out_len, "%02d:%02d", local_tm.tm_hour, local_tm.tm_min);
            return;
        }
    }
    std::snprintf(out, out_len, "--:--");
}

void format_arrival_hhmm(const nav::Model & model, double eta_s, char * out, size_t out_len)
{
    if (eta_s <= 0.0) {
        std::snprintf(out, out_len, "--:--");
        return;
    }
    const std::time_t now_sys = std::time(nullptr);
    struct tm local_tm{};
    if (now_sys >= 1577836800) {
        const std::time_t arr = now_sys + static_cast<std::time_t>(eta_s);
        if (safe_localtime(&arr, &local_tm) && local_tm.tm_year + 1900 >= 2020) {
            std::snprintf(out, out_len, "%02d:%02d", local_tm.tm_hour, local_tm.tm_min);
            return;
        }
    }
    const uint32_t fix_ts = model.fix_unix_time();
    if (fix_ts >= 1577836800u) {
        const std::time_t arr = static_cast<std::time_t>(fix_ts) + static_cast<std::time_t>(eta_s);
        if (safe_gmtime(&arr, &local_tm)) {
            std::snprintf(out, out_len, "%02d:%02d", local_tm.tm_hour, local_tm.tm_min);
            return;
        }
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

const char * cardinal_label(double deg)
{
    static const char * const kNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    double n = std::fmod(deg, 360.0);
    if (n < 0.0) n += 360.0;
    const int idx = static_cast<int>(std::lround(n / 45.0)) % 8;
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
    if (count == 0) {
        return false;
    }
    uint16_t * pixels = static_cast<uint16_t *>(
        heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (pixels == nullptr) {
        pixels = static_cast<uint16_t *>(
            heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_8BIT));
    }
    if (pixels == nullptr) {
        Serial.printf("[nav] no memory for a %u pixel map\n", static_cast<unsigned>(count));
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
    if (far >= panel_r_) {
        return 0;
    }
    const int half = static_cast<int>(std::sqrt(
        static_cast<double>(panel_r_) * panel_r_ - static_cast<double>(far) * far));
    return std::min(kCardMaxWidth, 2 * half - 2 * kCardMargin);
}

bool NavFace::create(lv_obj_t * parent)
{
    if (root_ != nullptr) {
        return true;
    }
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
    style_dark_pill(zoom_pill_, LV_RADIUS_CIRCLE, 225);
    lv_obj_set_size(zoom_pill_, 68, 26);
    lv_obj_set_pos(zoom_pill_, cx - 34, clock_y + kClockHeight + 6);
    zoom_label_ = make_label(zoom_pill_, 0, 4, 66, &lv_font_montserrat_12,
                             kSkyBlueHex, LV_TEXT_ALIGN_CENTER, "1.0x");
    lv_obj_set_hidden(zoom_pill_, true);

    const int safe_card_w = std::max(1, card_w_);
    hud_bottom_ = lv_obj_create(root_);
    style_dark_pill(hud_bottom_, kCardRadius, 225);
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
    lv_obj_set_size(glance_card_, 304, 152);
    lv_obj_set_pos(glance_card_, cx - 152, cy - 166);
    lv_obj_set_style_bg_color(glance_card_, lv_color_hex(kTealCardHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glance_card_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(glance_card_, lv_color_hex(kTealBorderHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(glance_card_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(glance_card_, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(glance_card_, 26, LV_PART_MAIN);
    lv_obj_set_style_pad_all(glance_card_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(glance_card_, false);

    glance_icon_ = lv_image_create(glance_card_);
    lv_obj_set_pos(glance_icon_, 18, 18);
    lv_obj_set_style_image_recolor(glance_icon_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(glance_icon_, LV_OPA_COVER, LV_PART_MAIN);
    set_glance_icon(TPATH_MAN_STRAIGHT);

    glance_dist_ = make_label(glance_card_, 74, 20, 214,
                              &lv_font_montserrat_40, 0xFFFFFF,
                              LV_TEXT_ALIGN_LEFT, "--");
    lv_label_set_long_mode(glance_dist_, LV_LABEL_LONG_MODE_DOTS);

    glance_street_ = make_label(glance_card_, 16, 84, 272,
                                &lv_font_montserrat_20, kTealTextHex,
                                LV_TEXT_ALIGN_CENTER, "Waiting for route");
    lv_label_set_long_mode(glance_street_, LV_LABEL_LONG_MODE_DOTS);

    glance_then_pill_ = lv_obj_create(glance_);
    lv_obj_set_size(glance_then_pill_, 132, 34);
    lv_obj_set_pos(glance_then_pill_, cx - 66, cy - 4);
    lv_obj_set_style_bg_color(glance_then_pill_, lv_color_hex(kTealThenHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glance_then_pill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(glance_then_pill_, lv_color_hex(kTealBorderHex), LV_PART_MAIN);
    lv_obj_set_style_border_opa(glance_then_pill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(glance_then_pill_, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(glance_then_pill_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(glance_then_pill_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(glance_then_pill_, false);

    glance_then_label_ = make_label(glance_then_pill_, 20, 8, 66,
                                    &lv_font_montserrat_14, kTealSubHex,
                                    LV_TEXT_ALIGN_LEFT, "Then");
    glance_then_icon_ = lv_image_create(glance_then_pill_);
    lv_obj_set_pos(glance_then_icon_, 90, 6);
    lv_obj_set_style_image_recolor(glance_then_icon_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(glance_then_icon_, LV_OPA_COVER, LV_PART_MAIN);
    set_then_icon(TPATH_MAN_TURN_LEFT);
    lv_obj_set_hidden(glance_then_pill_, true);

    glance_eta_ = make_label(glance_, cx - 140, cy + 52, 280,
                             &lv_font_montserrat_28, 0xFFFFFF,
                             LV_TEXT_ALIGN_CENTER, "-- · --:--");
    glance_sub_ = make_label(glance_, cx - 140, cy + 94, 280,
                             &lv_font_montserrat_16, kStandbyHintHex,
                             LV_TEXT_ALIGN_CENTER, "-- · 0 km/h");
    lv_obj_set_hidden(glance_, true);

    // --------------------------------------------------------- Mode 3: Compass
    compass_ = make_fullscreen_panel(root_, panel_w_, panel_h_, 0x000000);
    compass_ring_ = lv_obj_create(compass_);
    lv_obj_set_size(compass_ring_, 380, 380);
    lv_obj_set_pos(compass_ring_, cx - 190, cy - 190);
    lv_obj_set_style_bg_color(compass_ring_, lv_color_hex(0x09111F), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(compass_ring_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(compass_ring_, lv_color_hex(0x1E3A5F), LV_PART_MAIN);
    lv_obj_set_style_border_opa(compass_ring_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(compass_ring_, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(compass_ring_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_scrollable(compass_ring_, false);

    static const char * const kCards[4] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; ++i) {
        compass_cardinals_[i] = make_label(
            compass_, cx - 12, cy - 166, 24, &lv_font_montserrat_16,
            (i == 0) ? kRedNorthHex : kStandbyHintHex, LV_TEXT_ALIGN_CENTER, kCards[i]);
    }

    compass_dest_dot_ = lv_obj_create(compass_);
    lv_obj_set_size(compass_dest_dot_, 14, 14);
    lv_obj_set_pos(compass_dest_dot_, cx - 7, cy - 195);
    lv_obj_set_style_bg_color(compass_dest_dot_, lv_color_hex(kRoyalBlueHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(compass_dest_dot_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(compass_dest_dot_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_border_width(compass_dest_dot_, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(compass_dest_dot_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_hidden(compass_dest_dot_, true);

    compass_needle_ = lv_image_create(compass_);
    lv_obj_set_pos(compass_needle_, cx - kCompassNeedleSize / 2, cy - 78);
    lv_obj_set_style_image_recolor(compass_needle_, lv_color_hex(kSkyBlueHex), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(compass_needle_, LV_OPA_COVER, LV_PART_MAIN);
    set_compass_needle(0.0);

    compass_dist_ = make_label(compass_, cx - 120, cy + 40, 240,
                               &lv_font_montserrat_32, 0xFFFFFF,
                               LV_TEXT_ALIGN_CENTER, "--");
    compass_heading_ = make_label(compass_, cx - 120, cy + 84, 240,
                                  &lv_font_montserrat_14, kStandbyHintHex,
                                  LV_TEXT_ALIGN_CENTER, "N · 000°");
    compass_eta_ = make_label(compass_, cx - 120, cy + 108, 240,
                              &lv_font_montserrat_14, kSkyBlueHex,
                              LV_TEXT_ALIGN_CENTER, "--:--");
    lv_obj_set_hidden(compass_, true);

    // --------------------------------------------------------- Mode 4: Telemetry
    telemetry_ = make_fullscreen_panel(root_, panel_w_, panel_h_, 0x000000);
    telem_lean_val_ = make_label(telemetry_, cx - 100, cy - 178, 200,
                                 &lv_font_montserrat_16, 0xFFFFFF,
                                 LV_TEXT_ALIGN_CENTER, "0°");
    telem_lean_bg_ = lv_obj_create(telemetry_);
    lv_obj_set_size(telem_lean_bg_, 240, 16);
    lv_obj_set_pos(telem_lean_bg_, cx - 120, cy - 150);
    lv_obj_set_style_bg_color(telem_lean_bg_, lv_color_hex(0x1E293B), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(telem_lean_bg_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(telem_lean_bg_, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(telem_lean_bg_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_scrollable(telem_lean_bg_, false);

    telem_lean_fill_ = lv_obj_create(telem_lean_bg_);
    lv_obj_set_size(telem_lean_fill_, 4, 16);
    lv_obj_set_pos(telem_lean_fill_, 118, 0);
    lv_obj_set_style_bg_color(telem_lean_fill_, lv_color_hex(kSkyBlueHex), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(telem_lean_fill_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(telem_lean_fill_, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(telem_lean_fill_, LV_RADIUS_CIRCLE, LV_PART_MAIN);

    telem_lean_tick_ = lv_obj_create(telemetry_);
    lv_obj_set_size(telem_lean_tick_, 2, 24);
    lv_obj_set_pos(telem_lean_tick_, cx - 1, cy - 154);
    lv_obj_set_style_bg_color(telem_lean_tick_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(telem_lean_tick_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(telem_lean_tick_, 0, LV_PART_MAIN);

    telem_lean_peak_ = make_label(telemetry_, cx - 120, cy - 124, 240,
                                  &lv_font_montserrat_12, kStandbyHintHex,
                                  LV_TEXT_ALIGN_CENTER, "MAX L 0° · R 0°");

    telem_speed_ = make_label(telemetry_, cx - 110, cy - 96, 220,
                              &lv_font_montserrat_40, 0xFFFFFF,
                              LV_TEXT_ALIGN_CENTER, "0");
    telem_speed_unit_ = make_label(telemetry_, cx - 120, cy - 48, 240,
                                   &lv_font_montserrat_14, kStandbyHintHex,
                                   LV_TEXT_ALIGN_CENTER, "km/h · MAX 0");

    telem_trip_ = make_label(telemetry_, cx - 130, cy - 12, 260,
                             &lv_font_montserrat_16, kSkyBlueHex,
                             LV_TEXT_ALIGN_CENTER, "00:00:00 · 0.0 km");
    telem_trip_state_ = make_label(telemetry_, cx - 130, cy + 14, 260,
                                   &lv_font_montserrat_12, kStandbyBleHex,
                                   LV_TEXT_ALIGN_CENTER, "PAUSED · Btn A start/pause");

    const int btn_row_x = cx - (3 * kTelemBtnW + 2 * kTelemBtnGap) / 2;
    const int btn_y = cy + 46;
    auto make_pill_btn = [&](int bx, uint32_t border_hex, const char * txt,
                             lv_obj_t ** out_lbl) -> lv_obj_t * {
        lv_obj_t * b = lv_obj_create(telemetry_);
        lv_obj_set_size(b, kTelemBtnW, kTelemBtnH);
        lv_obj_set_pos(b, bx, btn_y);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x132038), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(b, lv_color_hex(border_hex), LV_PART_MAIN);
        lv_obj_set_style_border_width(b, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(b, 14, LV_PART_MAIN);
        lv_obj_set_style_pad_all(b, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(b, false);
        *out_lbl = make_label(b, 0, 14, kTelemBtnW - 2, &lv_font_montserrat_12,
                              0xFFFFFF, LV_TEXT_ALIGN_CENTER, txt);
        return b;
    };
    telem_btn_theme_ = make_pill_btn(btn_row_x, kStandbyAccentHex, "DAY", &telem_btn_theme_lbl_);
    telem_btn_sound_ = make_pill_btn(btn_row_x + kTelemBtnW + kTelemBtnGap, kEmeraldHex, "SND ON", &telem_btn_sound_lbl_);
    telem_btn_zero_ = make_pill_btn(btn_row_x + 2 * (kTelemBtnW + kTelemBtnGap), kAmberWarnHex, "ZERO 0°", &telem_btn_zero_lbl_);

    telem_power_ = make_label(telemetry_, cx - 120, cy + 112, 240,
                              &lv_font_montserrat_12, kStandbyHintHex,
                              LV_TEXT_ALIGN_CENTER, "BAT --%");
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
                                 LV_TEXT_ALIGN_CENTER, "READY · BLE ON");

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

    Serial.printf("[nav] face created on a %dx%d panel (usable radius %d, card %dx%d @ y=%d)\n",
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
    glance_eta_ = glance_sub_ = nullptr;
    compass_ = compass_ring_ = compass_dest_dot_ = compass_needle_ = nullptr;
    compass_dist_ = compass_heading_ = compass_eta_ = nullptr;
    for (int i = 0; i < 4; ++i) compass_cardinals_[i] = nullptr;
    telemetry_ = telem_lean_val_ = telem_lean_bg_ = telem_lean_fill_ = nullptr;
    telem_lean_tick_ = telem_lean_peak_ = telem_speed_ = telem_speed_unit_ = nullptr;
    telem_trip_ = telem_trip_state_ = telem_btn_theme_ = telem_btn_theme_lbl_ = nullptr;
    telem_btn_sound_ = telem_btn_sound_lbl_ = telem_btn_zero_ = telem_btn_zero_lbl_ = nullptr;
    telem_power_ = nullptr;
    standby_ = standby_emblem_ = standby_dart_ = standby_title_ = nullptr;
    standby_clock_ = standby_pill_ = standby_status_ = standby_hint_ = nullptr;
    standby_ble_ = standby_bat_ = nullptr;

    delete[] icon_bitmap_; icon_bitmap_ = nullptr;
    delete[] glance_icon_bitmap_; glance_icon_bitmap_ = nullptr;
    delete[] then_icon_bitmap_; then_icon_bitmap_ = nullptr;
    delete[] puck_arrow_bitmap_; puck_arrow_bitmap_ = nullptr;
    delete[] compass_needle_bitmap_; compass_needle_bitmap_ = nullptr;
    delete[] standby_dart_bitmap_; standby_dart_bitmap_ = nullptr;

    base_.reset();
    composite_.reset();
    map_w_ = map_h_ = 0;
    has_basemap_ = visible_ = navigating_ = marker_shown_ = false;
    icon_maneuver_ = glance_maneuver_ = then_maneuver_ = -1;
    puck_bearing_bucket_ = compass_bucket_ = -1;
    limit_font_bucket_ = -1;
    top_row_dist_w_ = -1;
    hazard_badge_on_ = false;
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
}

void NavFace::cycle_mode(int delta)
{
    const int cur = static_cast<int>(mode_);
    const int next = ((cur + delta) % 4 + 4) % 4;
    set_mode(static_cast<NavScreenMode>(next));
}

void NavFace::set_zoom_step(int step, uint32_t now_ms)
{
    zoom_step_ = std::max(0, std::min(2, step));
    zoom_pill_until_ms_ = now_ms + 1600u;
    if (zoom_label_ != nullptr) {
        const char * lbl = (zoom_step_ == 0) ? "1.0x" : (zoom_step_ == 1 ? "1.5x" : "2.0x");
        set_text_if_changed(zoom_label_, lbl);
    }
    if (zoom_pill_ != nullptr && navigating_ && mode_ == NavScreenMode::Map) {
        lv_obj_set_hidden(zoom_pill_, false);
    }
    layout_map();
    update_marker_position();
}

void NavFace::set_night_mode(bool night)
{
    if (night_mode_ == night) return;
    night_mode_ = night;
    if (root_ == nullptr) return;
    apply_theme_styles();
}

void NavFace::set_metric(bool metric)
{
    metric_ = metric;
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
    const int cy = panel_h_ / 2;
    const int btn_row_x = cx - (3 * kTelemBtnW + 2 * kTelemBtnGap) / 2;
    const int btn_y = cy + 46;
    if (y < btn_y - 6 || y > btn_y + kTelemBtnH + 6) {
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
    map_w_ = map_h_ = map_offset_x_ = map_offset_y_ = 0;
    if (map_ != nullptr) {
        lv_image_set_src(map_, nullptr);
        lv_obj_set_hidden(map_, true);
    }
    base_.reset();
    composite_.reset();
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
    // Fresh tiles arrive at the requested zoom level, so snap visual scale crisp.
    zoom_step_ = 0;
    rebuild_map();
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
    rebuild_map();
}

void NavFace::rebuild_map()
{
    if (root_ == nullptr || map_w_ <= 0 || map_h_ <= 0) return;
    const size_t count = static_cast<size_t>(map_w_) * static_cast<size_t>(map_h_);
    const bool draw_route = geometry_only_ && route_.size() >= 2;
    uint16_t * pixels = nullptr;

    if (draw_route || !has_basemap_) {
        if (!composite_.allocate(count)) return;
        uint16_t * dst = composite_.data();
        if (has_basemap_) {
            std::memcpy(dst, base_.data(), count * sizeof(uint16_t));
        } else {
            const uint16_t bg = night_mode_ ? kMapBackgroundNight : kMapBackgroundDay;
            for (size_t i = 0; i < count; ++i) dst[i] = bg;
        }
        pixels = dst;
    } else {
        pixels = base_.data();
    }

    if (draw_route) {
        const int route_scale = std::max(1, map_w_ / 468);
        std::vector<int> xs, ys;
        xs.reserve(route_.size());
        ys.reserve(route_.size());
        auto flush_run = [&]() {
            if (xs.size() >= 2) {
                raster::draw_route_with_chevrons(pixels, map_w_, map_h_,
                                                 xs.data(), ys.data(),
                                                 xs.size(), route_scale);
            }
            xs.clear();
            ys.clear();
        };
        for (const geo::PointE7 & p : route_) {
            int x = 0, y = 0;
            if (!geo::project_e7(map_bounds_, map_w_, map_h_, p, &x, &y)) {
                flush_run();
                continue;
            }
            xs.push_back(x);
            ys.push_back(y);
        }
        flush_run();
    }

    static lv_image_dsc_t map_dsc;
    describe_image(&map_dsc, pixels, map_w_, map_h_);
    lv_image_set_src(map_, &map_dsc);
    if (navigating_ && mode_ == NavScreenMode::Map) {
        lv_obj_set_hidden(map_, false);
    }
    layout_map();
    update_marker_position();
}

void NavFace::layout_map()
{
    if (map_ == nullptr) return;
    const int zoom_mul = (zoom_step_ == 0) ? 256 : (zoom_step_ == 1 ? 384 : 512);
    if (view_mode_ == TPATH_VIEW_FOLLOW) {
        lv_image_set_scale(map_, static_cast<uint32_t>(zoom_mul));
        lv_obj_set_pos(map_, 0, 0);
    } else {
        const int base_scale = (map_w_ > 0) ? static_cast<int>((256ll * panel_w_) / map_w_) : 256;
        lv_image_set_scale(map_, static_cast<uint32_t>((base_scale * zoom_mul) / 256));
        lv_obj_set_pos(map_, 0, 0);
    }
    lv_obj_invalidate(map_);
}

void NavFace::set_puck_arrow(double bearing_deg)
{
    double norm = std::fmod(bearing_deg, 360.0);
    if (norm < 0.0) norm += 360.0;
    const int bucket = static_cast<int>(std::lround(norm / 5.0)) % 72;
    if (bucket == puck_bearing_bucket_ && puck_arrow_bitmap_ != nullptr) return;
    puck_bearing_bucket_ = bucket;
    if (puck_arrow_bitmap_ == nullptr) {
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
        glance_icon_bitmap_ = new uint8_t[static_cast<size_t>(kIconSize) * kIconSize];
        if (!glance_icon_bitmap_) return;
    }
    std::memset(glance_icon_bitmap_, 0, static_cast<size_t>(kIconSize) * kIconSize);
    draw_maneuver_a8(glance_icon_bitmap_, kIconSize, maneuver);
    static lv_image_dsc_t dsc;
    describe_image_a8(&dsc, glance_icon_bitmap_, kIconSize, kIconSize);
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
    if (norm < 0.0) norm += 360.0;
    const int bucket = static_cast<int>(std::lround(norm / 5.0)) % 72;
    if (bucket == compass_bucket_ && compass_needle_bitmap_ != nullptr) return;
    compass_bucket_ = bucket;
    if (!compass_needle_bitmap_) {
        compass_needle_bitmap_ = new uint8_t[static_cast<size_t>(kCompassNeedleSize) * kCompassNeedleSize];
        if (!compass_needle_bitmap_) return;
    }
    std::memset(compass_needle_bitmap_, 0, static_cast<size_t>(kCompassNeedleSize) * kCompassNeedleSize);
    draw_puck_dart_a8(compass_needle_bitmap_, kCompassNeedleSize, bucket * 5.0);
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
        Serial.printf("[nav] hazard badge laid out: cx=%d cy=%d r=%d limit=%u dist=%u\n",
                      limit_cx_, limit_cy_, kLimitSize / 2,
                      static_cast<unsigned>(hazard.speed_limit_kmh),
                      static_cast<unsigned>(hazard.distance_m));
    }
}

void NavFace::set_position(const geo::PointE7 & position, double bearing_deg, bool valid)
{
    position_ = position;
    bearing_deg_ = bearing_deg;
    position_valid_ = valid;
    set_puck_arrow(bearing_deg);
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

    int sx = 0, sy = 0;
    if (view_mode_ == TPATH_VIEW_FOLLOW) {
        const int focus_x = panel_w_ / 2;
        const int focus_y = hud_enabled_ ? (card_y_ - 66) : (panel_h_ / 2);
        int offset_x = focus_x - mx;
        int offset_y = focus_y - my;
        offset_x = (map_w_ <= panel_w_) ? (panel_w_ - map_w_) / 2
                                        : std::max(panel_w_ - map_w_, std::min(0, offset_x));
        offset_y = (map_h_ <= panel_h_) ? (panel_h_ - map_h_) / 2
                                        : std::max(panel_h_ - map_h_, std::min(0, offset_y));
        if (offset_x != map_offset_x_ || offset_y != map_offset_y_) {
            lv_image_set_offset_x(map_, offset_x);
            lv_image_set_offset_y(map_, offset_y);
            map_offset_x_ = offset_x;
            map_offset_y_ = offset_y;
        }
        sx = (zoom_step_ == 0) ? (mx + offset_x) : focus_x;
        sy = (zoom_step_ == 0) ? (my + offset_y) : focus_y;
    } else {
        const int scale = (map_w_ > 0) ? static_cast<int>((256ll * panel_w_) / map_w_) : 256;
        sx = (mx * scale) / 256;
        sy = (my * scale) / 256;
    }

    const int px = sx - kPuckSize / 2;
    const int py = sy - kPuckSize / 2;
    if (!marker_shown_ || px != marker_x_ || py != marker_y_) {
        lv_obj_set_pos(puck_, px, py);
        marker_x_ = px;
        marker_y_ = py;
    }
    marker_shown_ = true;
    if (navigating_ && mode_ == NavScreenMode::Map) {
        lv_obj_set_hidden(puck_, false);
    } else {
        lv_obj_set_hidden(puck_, true);
    }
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

    // Standby battery pill
    if (standby_bat_) {
        char buf[32];
        if (t.battery_valid) {
            std::snprintf(buf, sizeof(buf), "BAT %u%% · %s",
                          static_cast<unsigned>(t.battery_pct),
                          t.usb_powered ? "USB" : "BATT");
        } else {
            std::snprintf(buf, sizeof(buf), "%s", t.usb_powered ? "USB POWER" : "BATTERY");
        }
        set_text_if_changed(standby_bat_, buf);
    }

    // Auto-hide transient zoom pill.
    if (zoom_pill_ && zoom_pill_until_ms_ != 0 &&
        static_cast<int32_t>(t.now_ms - zoom_pill_until_ms_) >= 0) {
        lv_obj_set_hidden(zoom_pill_, true);
        zoom_pill_until_ms_ = 0;
    }

    if (!navigating_ || mode_ != NavScreenMode::Telemetry) return;

    const int cx = panel_w_ / 2;
    const int cy = panel_h_ / 2;
    const float lean = std::max(-60.0f, std::min(60.0f, t.lean_deg));
    const int abs_lean = static_cast<int>(std::lround(std::fabs(lean)));
    char buf[48];
    if (abs_lean <= 1) {
        std::snprintf(buf, sizeof(buf), "0°");
    } else {
        std::snprintf(buf, sizeof(buf), "%c %d°", lean < 0 ? 'L' : 'R', abs_lean);
    }
    set_text_if_changed(telem_lean_val_, buf);

    const int fill_w = std::max(4, static_cast<int>(std::lround((std::fabs(lean) / 60.0f) * 118.0f)));
    const int fill_x = (lean < 0) ? (120 - fill_w) : 120;
    const uint32_t lean_col = (abs_lean >= 40) ? kRedNorthHex
                              : (abs_lean >= 30 ? kAmberWarnHex : kSkyBlueHex);
    lv_obj_set_size(telem_lean_fill_, fill_w, 16);
    lv_obj_set_pos(telem_lean_fill_, fill_x, 0);
    lv_obj_set_style_bg_color(telem_lean_fill_, lv_color_hex(lean_col), LV_PART_MAIN);
    (void)cx;
    (void)cy;

    std::snprintf(buf, sizeof(buf), "MAX L %d° · R %d°",
                  static_cast<int>(std::lround(t.peak_left_deg)),
                  static_cast<int>(std::lround(t.peak_right_deg)));
    set_text_if_changed(telem_lean_peak_, buf);

    const uint32_t hh = t.trip_s / 3600u;
    const uint32_t mm = (t.trip_s % 3600u) / 60u;
    const uint32_t ss = t.trip_s % 60u;
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u · %s",
                  static_cast<unsigned>(hh), static_cast<unsigned>(mm),
                  static_cast<unsigned>(ss),
                  format_dist_units(t.trip_m, metric_).c_str());
    set_text_if_changed(telem_trip_, buf);
    set_text_if_changed(telem_trip_state_, t.trip_running
                                               ? "RUNNING · Btn A pause"
                                               : "PAUSED · Btn A start");
    set_text_if_changed(telem_btn_sound_lbl_, t.sound_on ? "SND ON" : "MUTED");
    set_text_if_changed(telem_btn_theme_lbl_, night_mode_ ? "NIGHT" : "DAY");

    if (t.battery_valid) {
        std::snprintf(buf, sizeof(buf), "BAT %u%% · %s",
                      static_cast<unsigned>(t.battery_pct),
                      t.usb_powered ? "USB MOUNT" : "BATTERY");
    } else {
        std::snprintf(buf, sizeof(buf), "%s", t.usb_powered ? "USB MOUNT" : "BATTERY");
    }
    set_text_if_changed(telem_power_, buf);
}

void NavFace::update_hud(const nav::Model & model)
{
    if (!root_) return;

    char clock_buf[16];
    format_clock_hhmm(model, clock_buf, sizeof(clock_buf));
    if (standby_clock_) set_text_if_changed(standby_clock_, clock_buf);

    const nav::State st = model.state();
    const char * standby_pill = "READY · BLE ON";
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
    format_arrival_hhmm(model, eta, arr_buf, sizeof(arr_buf));
    const double kmh = (static_cast<double>(model.speed_cms()) / 100.0) * 3.6;
    const double disp_speed = metric_ ? kmh : (kmh * 0.621371);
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

    // Mode 1: Map
    if (mode_ == NavScreenMode::Map && hud_enabled_) {
        set_text_if_changed(clock_label_, clock_buf);
        set_maneuver_icon(man);
        set_text_if_changed(distance_, dist_str.c_str());
        set_text_if_changed(instruction_, street_str.c_str());
        layout_top_row(dist_str.c_str());

        char footer[64];
        if (off_route) {
            std::snprintf(footer, sizeof(footer), "OFF ROUTE");
        } else if (no_fix) {
            std::snprintf(footer, sizeof(footer), "NO FIX");
        } else {
            std::snprintf(footer, sizeof(footer), "%s · %s · %s",
                          format_dist_units(model.remaining_m(), metric_).c_str(),
                          geo::format_duration_s(eta).c_str(), arr_buf);
        }
        set_text_if_changed(status_, footer);
        const uint32_t col = (off_route || no_fix) ? kOffRouteHex : kFooterDimHex;
        if (col != status_colour_) {
            lv_obj_set_style_text_color(status_, lv_color_hex(col), LV_PART_MAIN);
            status_colour_ = col;
        }
    }

    // Mode 2: Green Glance
    if (mode_ == NavScreenMode::GreenGlance) {
        set_glance_icon(man);
        set_text_if_changed(glance_dist_, dist_str.c_str());
        set_text_if_changed(glance_street_, street_str.c_str());

        if (then_step != nullptr) {
            set_then_icon(then_step->maneuver);
            lv_obj_set_hidden(glance_then_pill_, false);
        } else {
            lv_obj_set_hidden(glance_then_pill_, true);
        }

        char eta_line[48];
        if (off_route) {
            std::snprintf(eta_line, sizeof(eta_line), "OFF ROUTE");
        } else {
            std::snprintf(eta_line, sizeof(eta_line), "%s · %s",
                          geo::format_duration_s(eta).c_str(), arr_buf);
        }
        set_text_if_changed(glance_eta_, eta_line);

        char sub_line[64];
        std::snprintf(sub_line, sizeof(sub_line), "%s · %d %s",
                      format_dist_units(model.remaining_m(), metric_).c_str(),
                      static_cast<int>(std::lround(disp_speed)), speed_unit);
        set_text_if_changed(glance_sub_, sub_line);
    }

    // Mode 3: Compass / Beeline
    if (mode_ == NavScreenMode::Compass) {
        const int cx = panel_w_ / 2;
        const int cy = panel_h_ / 2;
        const double hdg = bearing_deg_;
        for (int i = 0; i < 4; ++i) {
            if (!compass_cardinals_[i]) continue;
            const double ang = (i * 90.0 - hdg) * kPi / 180.0;
            const int lx = cx + static_cast<int>(std::lround(std::sin(ang) * 166.0)) - 12;
            const int ly = cy - static_cast<int>(std::lround(std::cos(ang) * 166.0)) - 9;
            lv_obj_set_pos(compass_cardinals_[i], lx, ly);
        }
        const double dest_b = model.bearing_to_destination_deg();
        if (compass_dest_dot_) {
            if (dest_b >= 0.0) {
                const double ang = (dest_b - hdg) * kPi / 180.0;
                const int dx = cx + static_cast<int>(std::lround(std::sin(ang) * 188.0)) - 7;
                const int dy = cy - static_cast<int>(std::lround(std::cos(ang) * 188.0)) - 7;
                lv_obj_set_pos(compass_dest_dot_, dx, dy);
                lv_obj_set_hidden(compass_dest_dot_, false);
            } else {
                lv_obj_set_hidden(compass_dest_dot_, true);
            }
        }
        const double next_b = model.bearing_to_next_step_deg();
        set_compass_needle(next_b >= 0.0 ? (next_b - hdg) : 0.0);
        set_text_if_changed(compass_dist_, dist_str.c_str());

        char hbuf[32];
        double nh = std::fmod(hdg, 360.0);
        if (nh < 0.0) nh += 360.0;
        std::snprintf(hbuf, sizeof(hbuf), "%s · %03d°", cardinal_label(nh),
                      static_cast<int>(std::lround(nh)) % 360);
        set_text_if_changed(compass_heading_, hbuf);

        char ebuf[40];
        std::snprintf(ebuf, sizeof(ebuf), "%s · %s", arr_buf, geo::format_duration_s(eta).c_str());
        set_text_if_changed(compass_eta_, ebuf);
    }

    // Mode 4: Speedometer update (lean/trip/power updated in update_telemetry)
    if (mode_ == NavScreenMode::Telemetry) {
        char sbuf[16];
        std::snprintf(sbuf, sizeof(sbuf), "%d", static_cast<int>(std::lround(disp_speed)));
        set_text_if_changed(telem_speed_, sbuf);
        const int max_disp = static_cast<int>(std::lround(
            metric_ ? telemetry_cache_.max_kmh : (telemetry_cache_.max_kmh * 0.621371)));
        char ubuf[40];
        std::snprintf(ubuf, sizeof(ubuf), "%s · MAX %d", speed_unit, max_disp);
        set_text_if_changed(telem_speed_unit_, ubuf);
    }
}

}  // namespace ui
}  // namespace watch
