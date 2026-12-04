// nav_face.cpp — the LVGL screen that draws the navigation view.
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

#include "raster.h"

namespace watch {
namespace ui {
namespace {

constexpr uint16_t kRouteBlue = raster::rgb565(0x2E, 0x9B, 0xFF);
constexpr uint16_t kRouteGlow = raster::rgb565(0x0A, 0x3A, 0x6E);
constexpr uint16_t kBackground = raster::rgb565(0x10, 0x12, 0x18);
constexpr uint16_t kText = 0xFFFF;
constexpr uint16_t kTextDim = raster::rgb565(0x9A, 0xA4, 0xB8);
constexpr uint16_t kWarn = raster::rgb565(0xFF, 0x6B, 0x35);

// --- the round panel --------------------------------------------------------
//
// The panel is a circle, so anything drawn near an edge has to fit inside it.
// The old layout put full-width bars at y=0 and y=panel_h-height: on a 468 px
// panel the manoeuvre glyph at x=12 and the distance at x=60 were entirely
// outside the visible disc. Every HUD element is now centred and its width is
// derived from the chord of the circle at its own height.

/// Distance from the top of the circle to the top of the upper pill, and from
/// the bottom of the circle to the bottom of the lower one.
constexpr int kPillInset = 38;
constexpr int kTopPillHeight = 92;
constexpr int kBottomPillHeight = 66;
/// Never wider than this, however roomy the panel is.
constexpr int kPillMaxWidth = 300;
/// Below this a pill cannot hold a line of text, so the HUD is dropped and
/// the watch shows the map alone rather than clipped labels.
constexpr int kPillMinWidth = 160;
/// Clearance kept between a pill's corners and the edge of the disc.
constexpr int kPillMargin = 8;
constexpr int kPillPadding = 14;

/// The manoeuvre badge: a blue disc with a white arrow.
constexpr int kIconSize = 56;

/// The hazard glyph in the bottom pill: a camera, rasterised the same way the
/// manoeuvre badge is, so no asset file is added.
///
/// The buffer is square because the ARGB helpers below index a square; the
/// camera itself is 30 px wide inside it, and the layout uses that width.
constexpr int kHazardIconSize = 32;
constexpr int kHazardGlyphW = 30;
/// The glyph's top edge inside the pill: the drawn camera spans rows 4..27 of
/// the buffer, so this centres it on the two labels (8..50).
constexpr int kHazardIconY = 12;
constexpr int kHazardIconGap = 10;
/// The amber the hazard alert uses for the glyph and the status line.
constexpr uint32_t kHazardAmber = 0xFFB020u;

// --- ARGB8888 drawing for the small transparent bitmaps ---------------------

constexpr uint32_t argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
{
    return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

void put_argb(uint32_t * px, int size, int x, int y, uint32_t colour)
{
    if (x < 0 || y < 0 || x >= size || y >= size) {
        return;
    }
    px[static_cast<size_t>(y) * size + x] = colour;
}

void disc_argb(uint32_t * px, int size, int cx, int cy, int r, uint32_t colour)
{
    for (int y = cy - r; y <= cy + r; ++y) {
        for (int x = cx - r; x <= cx + r; ++x) {
            const int dx = x - cx;
            const int dy = y - cy;
            if (dx * dx + dy * dy <= r * r) {
                put_argb(px, size, x, y, colour);
            }
        }
    }
}

void ring_argb(uint32_t * px, int size, int cx, int cy, int r, int thickness,
               uint32_t colour)
{
    const int inner = r - thickness;
    for (int y = cy - r; y <= cy + r; ++y) {
        for (int x = cx - r; x <= cx + r; ++x) {
            const int dx = x - cx;
            const int dy = y - cy;
            const int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= inner * inner) {
                put_argb(px, size, x, y, colour);
            }
        }
    }
}

/// A round-capped line: the same look as raster::thick_line, drawn straight
/// into an ARGB buffer so the icon can be transparent around it.
void line_argb(uint32_t * px, int size, int x0, int y0, int x1, int y1,
               int thickness, uint32_t colour)
{
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int steps = std::max(std::abs(dx), std::abs(dy));
    const int radius = thickness / 2;
    if (steps == 0) {
        disc_argb(px, size, x0, y0, radius, colour);
        return;
    }
    for (int i = 0; i <= steps; ++i) {
        const int x = x0 + dx * i / steps;
        const int y = y0 + dy * i / steps;
        disc_argb(px, size, x, y, radius, colour);
    }
}

/// The two barbs of an arrow head at (x, y), pointing along `dir_deg`.
/// Screen angles: 0 is +x, 90 is +y (downwards).
void arrow_head_argb(uint32_t * px, int size, int x, int y, double dir_deg,
                     int length, int thickness, uint32_t colour)
{
    for (const double spread : {-38.0, 38.0}) {
        const double a = (dir_deg + spread) * 3.14159265358979 / 180.0;
        const int ex = x - static_cast<int>(std::lround(std::cos(a) * length));
        const int ey = y - static_cast<int>(std::lround(std::sin(a) * length));
        line_argb(px, size, x, y, ex, ey, thickness, colour);
    }
}

struct Point {
    int x;
    int y;
};

/// Stroke a polyline and put an arrow head on its last segment.
void arrow_path_argb(uint32_t * px, int size, const Point * pts, int count,
                     int thickness, uint32_t colour)
{
    for (int i = 1; i < count; ++i) {
        line_argb(px, size, pts[i - 1].x, pts[i - 1].y, pts[i].x, pts[i].y,
                  thickness, colour);
    }
    if (count < 2) {
        return;
    }
    const Point & tip = pts[count - 1];
    const Point & prev = pts[count - 2];
    const double dir =
        std::atan2(static_cast<double>(tip.y - prev.y),
                   static_cast<double>(tip.x - prev.x)) *
        180.0 / 3.14159265358979;
    arrow_head_argb(px, size, tip.x, tip.y, dir, 11, thickness, colour);
}

/// Draw the manoeuvre glyph for `maneuver` into a kIconSize square.
///
/// The glyphs used to be ASCII art in a text font — "<", ">", "^" — which
/// read as debug output rather than as a navigation cue.
void draw_maneuver(uint32_t * px, int size, uint8_t maneuver)
{
    const uint32_t white = argb(255, 255, 255, 255);
    const int c = size / 2;
    const int t = 7;  // stroke thickness

    // The badge.
    disc_argb(px, size, c, c, c - 1, argb(255, 0x1E, 0x6F, 0xD0));
    ring_argb(px, size, c, c, c - 1, 2, argb(255, 0x5C, 0xB4, 0xFF));

    const Point straight[] = {{c, c + 18}, {c, c - 16}};
    const Point left[] = {{c + 10, c + 18}, {c + 10, c - 2}, {c - 14, c - 2}};
    const Point right[] = {{c - 10, c + 18}, {c - 10, c - 2}, {c + 14, c - 2}};
    const Point slight_left[] = {{c + 10, c + 18}, {c + 10, c + 2}, {c - 12, c - 14}};
    const Point slight_right[] = {{c - 10, c + 18}, {c - 10, c + 2}, {c + 12, c - 14}};
    const Point sharp_left[] = {{c + 12, c + 18}, {c + 12, c + 6}, {c - 2, c + 6}, {c - 10, c - 16}};
    const Point sharp_right[] = {{c - 12, c + 18}, {c - 12, c + 6}, {c + 2, c + 6}, {c + 10, c - 16}};
    const Point uturn[] = {{c - 10, c + 18}, {c - 10, c - 8}, {c + 10, c - 8}, {c + 10, c + 12}};
    const Point merge[] = {{c - 14, c + 18}, {c, c}, {c, c - 16}};
    const Point ramp[] = {{c - 10, c + 18}, {c - 10, c + 4}, {c + 14, c - 14}};

    switch (maneuver) {
    case TPATH_MAN_ARRIVE:
        ring_argb(px, size, c, c, 16, 4, white);
        disc_argb(px, size, c, c, 7, white);
        return;
    case TPATH_MAN_ROUNDABOUT_ENTER:
    case TPATH_MAN_ROUNDABOUT_EXIT: {
        ring_argb(px, size, c, c - 2, 12, 4, white);
        line_argb(px, size, c, c + 18, c, c + 10, t, white);
        arrow_head_argb(px, size, c + 14, c - 2, 0.0, 10, 4, white);
        return;
    }
    case TPATH_MAN_FERRY: {
        line_argb(px, size, c - 14, c - 6, c + 14, c - 6, t, white);
        line_argb(px, size, c - 14, c + 6, c + 14, c + 6, t, white);
        return;
    }
    case TPATH_MAN_UTURN:
        arrow_path_argb(px, size, uturn, 4, t, white);
        return;
    case TPATH_MAN_TURN_LEFT:
    case TPATH_MAN_FORK_LEFT:
    case TPATH_MAN_KEEP_LEFT:
        arrow_path_argb(px, size, left, 3, t, white);
        return;
    case TPATH_MAN_TURN_RIGHT:
    case TPATH_MAN_FORK_RIGHT:
    case TPATH_MAN_KEEP_RIGHT:
        arrow_path_argb(px, size, right, 3, t, white);
        return;
    case TPATH_MAN_SLIGHT_LEFT:
        arrow_path_argb(px, size, slight_left, 3, t, white);
        return;
    case TPATH_MAN_SLIGHT_RIGHT:
        arrow_path_argb(px, size, slight_right, 3, t, white);
        return;
    case TPATH_MAN_SHARP_LEFT:
        arrow_path_argb(px, size, sharp_left, 4, t, white);
        return;
    case TPATH_MAN_SHARP_RIGHT:
        arrow_path_argb(px, size, sharp_right, 4, t, white);
        return;
    case TPATH_MAN_MERGE:
        arrow_path_argb(px, size, merge, 3, t, white);
        line_argb(px, size, c + 14, c + 18, c, c, t, white);
        return;
    case TPATH_MAN_ON_RAMP:
    case TPATH_MAN_OFF_RAMP:
        arrow_path_argb(px, size, ramp, 3, t, white);
        return;
    default:
        arrow_path_argb(px, size, straight, 2, t, white);
        return;
    }
}

/// The camera glyph for the hazard pill, drawn into a kHazardIconSize square.
///
/// The lens is a transparent hole, so the pill behind the image shows through
/// and the glyph needs no background colour of its own. The geometry matches
/// `draw_camera_glyph` in native/main_native.cpp: 30x20 body, 11x4 viewfinder
/// bump, lens at the centre.
void draw_camera_argb(uint32_t * px, int size)
{
    const uint32_t amber = argb(255, 0xFF, 0xB0, 0x20);
    const uint32_t clear = 0;

    // Body, with the four corners cut off.
    for (int y = 8; y <= 27; ++y) {
        for (int x = 1; x <= 30; ++x) {
            put_argb(px, size, x, y, amber);
        }
    }
    put_argb(px, size, 1, 8, clear);
    put_argb(px, size, 2, 8, clear);
    put_argb(px, size, 1, 9, clear);
    put_argb(px, size, 30, 8, clear);
    put_argb(px, size, 29, 8, clear);
    put_argb(px, size, 30, 9, clear);
    put_argb(px, size, 1, 27, clear);
    put_argb(px, size, 2, 27, clear);
    put_argb(px, size, 1, 26, clear);
    put_argb(px, size, 30, 27, clear);
    put_argb(px, size, 29, 27, clear);
    put_argb(px, size, 30, 26, clear);

    // The viewfinder bump.
    for (int y = 4; y <= 7; ++y) {
        for (int x = 8; x <= 18; ++x) {
            put_argb(px, size, x, y, amber);
        }
    }

    // The lens: a hole, a ring and a pupil.
    disc_argb(px, size, 16, 18, 7, clear);
    ring_argb(px, size, 16, 18, 7, 2, amber);
    disc_argb(px, size, 16, 18, 3, amber);
}

/// Fill an LVGL image descriptor for a runtime RGB565 buffer.
///
/// LVGL 9.6 wants the header magic, the colour format, the size, the stride
/// and the byte count. LV_DRAW_BUF_STRIDE_ALIGN is 1 in this firmware, so
/// the stride is simply width * 2.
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

/// The same for an ARGB8888 buffer, which is what the marker and the
/// manoeuvre badge use: they sit on top of the map, so they need real
/// transparency rather than a black square around them.
void describe_image_argb(lv_image_dsc_t * dsc, const uint32_t * pixels, int w,
                         int h)
{
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_ARGB8888;
    dsc->header.flags = 0;
    dsc->header.w = static_cast<uint32_t>(w);
    dsc->header.h = static_cast<uint32_t>(h);
    dsc->header.stride = static_cast<uint32_t>(w) * 4u;
    dsc->data_size = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 4u;
    dsc->data = reinterpret_cast<const uint8_t *>(pixels);
    dsc->reserved = nullptr;
    dsc->reserved_2 = nullptr;
}

/// Write a label only when its text actually changes.
///
/// `lv_label_set_text` invalidates the label even for an identical string, and
/// the HUD is refreshed from on_tick on every loop iteration.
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
    case TPATH_MAN_DEPART: return "DEPART";
    case TPATH_MAN_ARRIVE: return "ARRIVE";
    case TPATH_MAN_TURN_LEFT: return "TURN LEFT";
    case TPATH_MAN_TURN_RIGHT: return "TURN RIGHT";
    case TPATH_MAN_SLIGHT_LEFT: return "SLIGHT LEFT";
    case TPATH_MAN_SLIGHT_RIGHT: return "SLIGHT RIGHT";
    case TPATH_MAN_SHARP_LEFT: return "SHARP LEFT";
    case TPATH_MAN_SHARP_RIGHT: return "SHARP RIGHT";
    case TPATH_MAN_UTURN: return "U TURN";
    case TPATH_MAN_ROUNDABOUT_ENTER: return "ROUNDABOUT";
    case TPATH_MAN_ROUNDABOUT_EXIT: return "ROUNDABOUT";
    case TPATH_MAN_MERGE: return "MERGE";
    case TPATH_MAN_FORK_LEFT: return "FORK LEFT";
    case TPATH_MAN_FORK_RIGHT: return "FORK RIGHT";
    case TPATH_MAN_ON_RAMP: return "ON RAMP";
    case TPATH_MAN_OFF_RAMP: return "OFF RAMP";
    case TPATH_MAN_FERRY: return "FERRY";
    case TPATH_MAN_KEEP_LEFT: return "KEEP LEFT";
    case TPATH_MAN_KEEP_RIGHT: return "KEEP RIGHT";
    case TPATH_MAN_STRAIGHT: return "STRAIGHT";
    case TPATH_MAN_CONTINUE: return "CONTINUE";
    default: return "TURN";
    }
}

/// A translucent rounded pill: the HUD's backing, sized to the circle.
void style_pill(lv_obj_t * obj, int height)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x14161E), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, static_cast<lv_opa_t>(205), LV_PART_MAIN);
    lv_obj_set_style_border_color(obj, lv_color_hex(0x2C313F), LV_PART_MAIN);
    lv_obj_set_style_border_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(obj, height / 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_floating(obj, true);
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
    // PSRAM first: the basemap does not fit in internal DRAM. Fall back to
    // internal RAM only if the device has no usable PSRAM.
    uint16_t * pixels = static_cast<uint16_t *>(
        heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (pixels == nullptr) {
        pixels = static_cast<uint16_t *>(
            heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_8BIT));
    }
    if (pixels == nullptr) {
        Serial.printf("[nav] no memory for a %u pixel map\n",
                      static_cast<unsigned>(count));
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
    // The corner farthest from the centre is the one that leaves the disc.
    const int far = std::max(std::abs(top - cy), std::abs(top + height - cy));
    if (far >= panel_r_) {
        return 0;
    }
    const int half = static_cast<int>(std::sqrt(
        static_cast<double>(panel_r_) * panel_r_ - static_cast<double>(far) * far));
    const int width = 2 * half - 2 * kPillMargin;
    return std::min(kPillMaxWidth, width);
}

bool NavFace::create(lv_obj_t * parent)
{
    if (root_ != nullptr) {
        return true;
    }
    panel_w_ = static_cast<int>(M5.Display.width());
    panel_h_ = static_cast<int>(M5.Display.height());
    if (panel_w_ <= 0 || panel_h_ <= 0) {
        // The panel size is read at runtime: the documentation says 466x466,
        // the reference firmware says 468x468. Never assume either.
        Serial.println("[nav] the display size is unknown");
        return false;
    }
    const int cx = panel_w_ / 2;
    const int cy = panel_h_ / 2;
    panel_r_ = std::min(panel_w_, panel_h_) / 2 - 1;

    root_ = lv_obj_create(parent);
    lv_obj_set_size(root_, panel_w_, panel_h_);
    lv_obj_set_pos(root_, 0, 0);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x101218), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(root_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(root_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(root_, false);

    // The map layer.
    map_ = lv_image_create(root_);
    lv_obj_set_pos(map_, 0, 0);
    lv_image_set_inner_align(map_, LV_IMAGE_ALIGN_CENTER);

    // The marker.
    marker_ = lv_image_create(root_);
    draw_marker_bitmap();
    lv_obj_set_pos(marker_, 0, 0);
    lv_obj_set_hidden(marker_, true);

    // Upper pill: the next manoeuvre and the distance to it. Its width comes
    // from the chord of the round panel at this height, so the text can never
    // sit outside the visible disc.
    const int top_y = cy - panel_r_ + kPillInset;
    const int top_w = pill_width(top_y, kTopPillHeight);
    // Lower pill: what is left, and the link state.
    const int bottom_y = cy + panel_r_ - kPillInset - kBottomPillHeight;
    const int bottom_w = pill_width(bottom_y, kBottomPillHeight);
    // On a panel too small for either pill, show the map alone: a negative
    // label width would be worse than no HUD.
    hud_enabled_ = top_w >= kPillMinWidth && bottom_w >= kPillMinWidth;
    if (!hud_enabled_) {
        Serial.println("[nav] the panel is too small for the HUD; map only");
    }

    hud_top_ = lv_obj_create(root_);
    style_pill(hud_top_, kTopPillHeight);
    lv_obj_set_size(hud_top_, std::max(1, top_w), kTopPillHeight);
    lv_obj_set_pos(hud_top_, cx - top_w / 2, top_y);

    icon_ = lv_image_create(hud_top_);
    lv_obj_set_pos(icon_, kPillPadding, 6);

    const int distance_x = kPillPadding + kIconSize + 10;
    distance_ = lv_label_create(hud_top_);
    lv_obj_set_pos(distance_, distance_x, 18);
    lv_obj_set_width(distance_, std::max(1, top_w - distance_x - kPillPadding));
    lv_label_set_long_mode(distance_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(distance_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(distance_, &lv_font_montserrat_28, LV_PART_MAIN);

    instruction_ = lv_label_create(hud_top_);
    lv_obj_set_pos(instruction_, kPillPadding, kTopPillHeight - 28);
    lv_obj_set_width(instruction_, std::max(1, top_w - 2 * kPillPadding));
    lv_label_set_long_mode(instruction_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(instruction_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(instruction_, lv_color_hex(0xC3CBD9),
                                 LV_PART_MAIN);
    lv_obj_set_style_text_font(instruction_, &lv_font_montserrat_14, LV_PART_MAIN);

    hud_bottom_ = lv_obj_create(root_);
    style_pill(hud_bottom_, kBottomPillHeight);
    lv_obj_set_size(hud_bottom_, std::max(1, bottom_w), kBottomPillHeight);
    lv_obj_set_pos(hud_bottom_, cx - bottom_w / 2, bottom_y);

    summary_ = lv_label_create(hud_bottom_);
    lv_obj_set_pos(summary_, kPillPadding, 8);
    lv_obj_set_width(summary_, std::max(1, bottom_w - 2 * kPillPadding));
    lv_label_set_long_mode(summary_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(summary_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(summary_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(summary_, &lv_font_montserrat_20, LV_PART_MAIN);

    status_ = lv_label_create(hud_bottom_);
    lv_obj_set_pos(status_, kPillPadding, 36);
    lv_obj_set_width(status_, std::max(1, bottom_w - 2 * kPillPadding));
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_, lv_color_hex(0x9AA4B8), LV_PART_MAIN);
    lv_obj_set_style_text_font(status_, &lv_font_montserrat_14, LV_PART_MAIN);

    // The hazard glyph: rasterised once, hidden until a hazard arrives.
    bottom_w_ = bottom_w;
    hazard_icon_ = lv_image_create(hud_bottom_);
    draw_hazard_bitmap();
    lv_obj_set_pos(hazard_icon_, kPillPadding - 1, kHazardIconY);
    lv_obj_set_hidden(hazard_icon_, true);

    if (!hud_enabled_) {
        lv_obj_set_hidden(hud_top_, true);
        lv_obj_set_hidden(hud_bottom_, true);
    }

    lv_obj_move_foreground(hud_top_);
    lv_obj_move_foreground(hud_bottom_);
    lv_obj_move_foreground(marker_);

    lv_obj_set_hidden(root_, true);
    Serial.printf("[nav] face created on a %dx%d panel (usable radius %d)\n",
                  panel_w_, panel_h_, panel_r_);
    return true;
}

void NavFace::destroy()
{
    if (root_ != nullptr) {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    map_ = nullptr;
    marker_ = nullptr;
    hud_top_ = nullptr;
    hud_bottom_ = nullptr;
    icon_ = nullptr;
    distance_ = nullptr;
    instruction_ = nullptr;
    summary_ = nullptr;
    status_ = nullptr;
    hazard_icon_ = nullptr;
    if (marker_bitmap_ != nullptr) {
        delete[] marker_bitmap_;
        marker_bitmap_ = nullptr;
    }
    if (icon_bitmap_ != nullptr) {
        delete[] icon_bitmap_;
        icon_bitmap_ = nullptr;
    }
    if (hazard_bitmap_ != nullptr) {
        delete[] hazard_bitmap_;
        hazard_bitmap_ = nullptr;
    }
    base_.reset();
    composite_.reset();
    map_w_ = 0;
    map_h_ = 0;
    has_basemap_ = false;
    // The cached widget state belongs to objects that no longer exist.
    visible_ = false;
    marker_shown_ = false;
    status_colour_ = 0;
    bottom_w_ = 0;
    hazard_layout_on_ = false;
    hazard_layout_distance_ = 0;
    hazard_layout_limit_ = 0;
    map_offset_x_ = 0;
    map_offset_y_ = 0;
    icon_maneuver_ = -1;
}

void NavFace::set_visible(bool visible)
{
    if (visible == visible_) {
        // Nothing changed. Re-issuing move_foreground would invalidate the
        // whole screen, and on_tick runs on every loop iteration.
        return;
    }
    visible_ = visible;
    if (root_ == nullptr) {
        return;
    }
    if (visible) {
        lv_obj_set_hidden(root_, false);
        lv_obj_move_foreground(root_);
    } else {
        lv_obj_set_hidden(root_, true);
    }
}

bool NavFace::set_basemap(uint16_t * pixels, int w, int h,
                          const geo::Bounds & bounds)
{
    if (pixels == nullptr || w <= 0 || h <= 0) {
        return false;
    }
    // The buffer is adopted, not copied: it is already a PSRAM allocation
    // made by the decoder, and copying it would cost another 1.75 MB.
    base_.adopt(pixels, static_cast<size_t>(w) * static_cast<size_t>(h));
    map_w_ = w;
    map_h_ = h;
    map_bounds_ = bounds;
    map_bounds_.valid = true;
    has_basemap_ = true;
    rebuild_map();
    return true;
}

void NavFace::set_route(const std::vector<geo::PointE7> & route,
                        const geo::Bounds & bounds, bool geometry_only)
{
    // on_tick calls this every loop iteration. Rebuilding the composite and
    // invalidating the map each time means a 1.75 MB memcpy plus a full
    // PSRAM-backed redraw per iteration, so only rebuild when something the
    // map layer depends on actually changed.
    const bool unchanged =
        geometry_only == geometry_only_ &&
        route.size() == route_.size() &&
        bounds.valid == route_bounds_seen_.valid &&
        bounds.south == route_bounds_seen_.south &&
        bounds.north == route_bounds_seen_.north &&
        bounds.west == route_bounds_seen_.west &&
        bounds.east == route_bounds_seen_.east &&
        (route.empty() ||
         std::memcmp(route.data(), route_.data(),
                     route.size() * sizeof(geo::PointE7)) == 0);
    if (unchanged) {
        return;
    }
    route_bounds_seen_ = bounds;

    route_ = route;
    geometry_only_ = geometry_only;
    if (!has_basemap_ && bounds.valid) {
        // No basemap yet: use the route bounds and the panel size, so the
        // watch can still show the geometry.
        map_bounds_ = geo::pad_bounds(bounds, 0.08);
        map_w_ = panel_w_;
        map_h_ = panel_h_;
    }
    rebuild_map();
}

void NavFace::rebuild_map()
{
    if (root_ == nullptr) {
        return;
    }
    if (map_w_ <= 0 || map_h_ <= 0) {
        return;
    }
    const size_t count = static_cast<size_t>(map_w_) *
                         static_cast<size_t>(map_h_);

    // A second buffer is only needed when the watch draws the route itself.
    // When the phone baked the route into the JPEG, the basemap *is* the
    // composite, and holding 1.75 MB of PSRAM twice would be wasteful.
    const bool draw_route = geometry_only_ && route_.size() >= 2;
    uint16_t * pixels = nullptr;

    if (draw_route || !has_basemap_) {
        if (!composite_.allocate(count)) {
            return;
        }
        uint16_t * dst = composite_.data();
        if (has_basemap_) {
            std::memcpy(dst, base_.data(), count * sizeof(uint16_t));
        } else {
            for (size_t i = 0; i < count; ++i) {
                dst[i] = kBackground;
            }
        }
        pixels = dst;
    } else {
        pixels = base_.data();
    }

    // The watch draws the route itself when the basemap does not contain it.
    if (draw_route) {
        std::vector<int> xs;
        std::vector<int> ys;
        xs.reserve(route_.size());
        ys.reserve(route_.size());
        for (const geo::PointE7 & p : route_) {
            int x = 0;
            int y = 0;
            if (!geo::project_e7(map_bounds_, map_w_, map_h_, p, &x, &y)) {
                xs.clear();
                ys.clear();
                continue;
            }
            xs.push_back(x);
            ys.push_back(y);
        }
        // The glow first for every segment, then the bright core: drawing
        // them per segment would let the next segment's glow paint over the
        // previous core and bead the line at every joint.
        for (size_t i = 1; i < xs.size(); ++i) {
            raster::thick_line(pixels, map_w_, map_h_, xs[i - 1],
                               ys[i - 1], xs[i], ys[i], 8, kRouteGlow);
        }
        for (size_t i = 1; i < xs.size(); ++i) {
            raster::thick_line(pixels, map_w_, map_h_, xs[i - 1],
                               ys[i - 1], xs[i], ys[i], 4, kRouteBlue);
        }
    }

    static lv_image_dsc_t map_dsc;
    describe_image(&map_dsc, pixels, map_w_, map_h_);
    lv_image_set_src(map_, &map_dsc);
    layout_map();
    update_marker_position();
}

void NavFace::layout_map()
{
    if (map_ == nullptr) {
        return;
    }
    if (view_mode_ == TPATH_VIEW_FOLLOW) {
        // The image stays at its natural size and is panned with the
        // offset; LVGL only redraws the visible region.
        lv_image_set_scale(map_, 256);
        lv_obj_set_pos(map_, 0, 0);
    } else {
        // North up: scale the map so the whole route fits the panel.
        const int scale = (map_w_ > 0)
                              ? static_cast<int>((256ll * panel_w_) / map_w_)
                              : 256;
        lv_image_set_scale(map_, scale);
        lv_obj_set_pos(map_, 0, 0);
    }
    lv_obj_invalidate(map_);
}

void NavFace::draw_marker_bitmap()
{
    if (marker_bitmap_ != nullptr) {
        delete[] marker_bitmap_;
    }
    marker_bitmap_ = new uint32_t[static_cast<size_t>(kMarkerSize) *
                                  static_cast<size_t>(kMarkerSize)];
    if (marker_bitmap_ == nullptr) {
        return;
    }
    const int c = kMarkerSize / 2;
    for (int y = 0; y < kMarkerSize; ++y) {
        for (int x = 0; x < kMarkerSize; ++x) {
            const int dx = x - c;
            const int dy = y - c;
            const int d2 = dx * dx + dy * dy;
            uint32_t colour = 0;  // fully transparent
            if (d2 <= 4 * 4) {
                colour = argb(255, 0x2E, 0x9B, 0xFF);
            } else if (d2 <= 9 * 9) {
                colour = argb(255, 255, 255, 255);
            } else if (d2 <= 11 * 11) {
                // A dark rim keeps the dot readable over a bright map.
                colour = argb(200, 0x0A, 0x1A, 0x2E);
            }
            marker_bitmap_[static_cast<size_t>(y) * kMarkerSize + x] = colour;
        }
    }
    static lv_image_dsc_t marker_dsc;
    describe_image_argb(&marker_dsc, marker_bitmap_, kMarkerSize, kMarkerSize);
    if (marker_ != nullptr) {
        lv_image_set_src(marker_, &marker_dsc);
    }
}

void NavFace::set_maneuver_icon(uint8_t maneuver)
{
    if (icon_maneuver_ == static_cast<int>(maneuver)) {
        return;
    }
    icon_maneuver_ = static_cast<int>(maneuver);
    if (icon_bitmap_ == nullptr) {
        icon_bitmap_ = new uint32_t[static_cast<size_t>(kIconSize) *
                                    static_cast<size_t>(kIconSize)];
        if (icon_bitmap_ == nullptr) {
            return;
        }
    }
    std::memset(icon_bitmap_, 0,
                static_cast<size_t>(kIconSize) * kIconSize * sizeof(uint32_t));
    draw_maneuver(icon_bitmap_, kIconSize, maneuver);
    static lv_image_dsc_t icon_dsc;
    describe_image_argb(&icon_dsc, icon_bitmap_, kIconSize, kIconSize);
    if (icon_ != nullptr) {
        lv_image_set_src(icon_, &icon_dsc);
    }
}

void NavFace::draw_hazard_bitmap()
{
    if (hazard_bitmap_ == nullptr) {
        hazard_bitmap_ = new uint32_t[static_cast<size_t>(kHazardIconSize) *
                                      static_cast<size_t>(kHazardIconSize)];
        if (hazard_bitmap_ == nullptr) {
            return;
        }
    }
    std::memset(hazard_bitmap_, 0,
                static_cast<size_t>(kHazardIconSize) * kHazardIconSize *
                    sizeof(uint32_t));
    draw_camera_argb(hazard_bitmap_, kHazardIconSize);
    static lv_image_dsc_t hazard_dsc;
    describe_image_argb(&hazard_dsc, hazard_bitmap_, kHazardIconSize,
                        kHazardIconSize);
    if (hazard_icon_ != nullptr) {
        lv_image_set_src(hazard_icon_, &hazard_dsc);
    }
}

void NavFace::apply_hazard_layout(bool on, const char * summary,
                                  const char * status)
{
    if (summary_ == nullptr || status_ == nullptr) {
        return;
    }

    if (!on) {
        if (!hazard_layout_on_) {
            return;
        }
        // Back to the default: both labels centred across the whole pill.
        const int width = std::max(1, bottom_w_ - 2 * kPillPadding);
        lv_obj_set_pos(summary_, kPillPadding, 8);
        lv_obj_set_width(summary_, width);
        lv_obj_set_style_text_align(summary_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_pos(status_, kPillPadding, 36);
        lv_obj_set_width(status_, width);
        lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        if (hazard_icon_ != nullptr) {
            lv_obj_set_hidden(hazard_icon_, true);
        }
        hazard_layout_on_ = false;
        Serial.println("[nav] hazard pill cleared");
        return;
    }

    // Measure both lines so the glyph and the text are centred as one group.
    // Without this the alert would sit off-centre whenever the distance grows
    // a digit.
    lv_point_t summary_size{};
    lv_point_t status_size{};
    lv_text_get_size(&summary_size, summary, &lv_font_montserrat_20, 0, 0,
                     LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&status_size, status, &lv_font_montserrat_14, 0, 0,
                     LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int text_w = std::max(summary_size.x, status_size.x);
    const int group = kHazardGlyphW + kHazardIconGap + text_w;
    // A group wider than the pill falls back to the left padding, and the
    // labels' long mode clips it with dots rather than drawing outside.
    const int left = std::max(kPillPadding, (bottom_w_ - group) / 2);
    const int text_x = left + kHazardGlyphW + kHazardIconGap;
    const int width = std::max(1, bottom_w_ - kPillPadding - text_x);

    if (hazard_icon_ != nullptr) {
        // The camera starts one pixel into the square buffer.
        lv_obj_set_pos(hazard_icon_, left - 1, kHazardIconY);
        lv_obj_set_hidden(hazard_icon_, false);
    }
    lv_obj_set_pos(summary_, text_x, 8);
    lv_obj_set_width(summary_, width);
    lv_obj_set_style_text_align(summary_, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    lv_obj_set_pos(status_, text_x, 36);
    lv_obj_set_width(status_, width);
    lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    hazard_layout_on_ = true;
    // The host cannot see the panel, so say that the alert really reached the
    // screen, with the geometry it was laid out with.
    Serial.printf("[nav] hazard pill laid out: glyph x=%d text x=%d text w=%d "
                  "pill w=%d\n",
                  left, text_x, text_w, bottom_w_);
}

void NavFace::set_position(const geo::PointE7 & position, double bearing_deg,
                           bool valid)
{
    position_ = position;
    bearing_deg_ = bearing_deg;
    position_valid_ = valid;
    update_marker_position();
}

void NavFace::update_marker_position()
{
    if (marker_ == nullptr) {
        return;
    }
    if (!position_valid_ || map_w_ <= 0 || map_h_ <= 0) {
        hide_marker();
        return;
    }
    int mx = 0;
    int my = 0;
    if (!geo::project_e7(map_bounds_, map_w_, map_h_, position_, &mx, &my)) {
        hide_marker();
        return;
    }

    int sx = 0;
    int sy = 0;
    if (view_mode_ == TPATH_VIEW_FOLLOW) {
        // Keep the marker at the centre of the panel and move the map under
        // it. The HUD pills sit above and below, so the centre is the one
        // place that is always clear.
        const int focus_x = panel_w_ / 2;
        const int focus_y = panel_h_ / 2;
        int offset_x = focus_x - mx;
        int offset_y = focus_y - my;
        // Never scroll the map out of sight: the basemap always covers the
        // panel, and the marker drifts towards the edge when it cannot stay
        // in the middle.
        if (map_w_ <= panel_w_) {
            offset_x = (panel_w_ - map_w_) / 2;
        } else {
            offset_x = std::max(panel_w_ - map_w_, std::min(0, offset_x));
        }
        if (map_h_ <= panel_h_) {
            offset_y = (panel_h_ - map_h_) / 2;
        } else {
            offset_y = std::max(panel_h_ - map_h_, std::min(0, offset_y));
        }
        // Setting the same offset again would invalidate the whole map.
        if (offset_x != map_offset_x_ || offset_y != map_offset_y_) {
            lv_image_set_offset_x(map_, offset_x);
            lv_image_set_offset_y(map_, offset_y);
            map_offset_x_ = offset_x;
            map_offset_y_ = offset_y;
        }
        sx = mx + offset_x;
        sy = my + offset_y;
    } else {
        const int scale = (map_w_ > 0)
                              ? static_cast<int>((256ll * panel_w_) / map_w_)
                              : 256;
        sx = (mx * scale) / 256;
        sy = (my * scale) / 256;
    }

    const int px = sx - kMarkerSize / 2;
    const int py = sy - kMarkerSize / 2;
    if (!marker_shown_ || px != marker_x_ || py != marker_y_) {
        lv_obj_set_pos(marker_, px, py);
        marker_x_ = px;
        marker_y_ = py;
    }
    if (!marker_shown_) {
        lv_obj_set_hidden(marker_, false);
        lv_obj_move_foreground(marker_);
        marker_shown_ = true;
    }
}

void NavFace::hide_marker()
{
    if (marker_ != nullptr && marker_shown_) {
        lv_obj_set_hidden(marker_, true);
    }
    marker_shown_ = false;
}

void NavFace::update_hud(const nav::Model & model)
{
    if (root_ == nullptr || !hud_enabled_) {
        return;
    }
    // on_tick runs on every loop iteration and lv_label_set_text invalidates
    // the label even when the string is unchanged, so only write on a change.
    const nav::StepInfo * step = model.next_step();
    if (step != nullptr) {
        set_maneuver_icon(step->maneuver);
        const double d = model.distance_to_next_step_m();
        set_text_if_changed(distance_,
                            geo::format_distance_m(d < 0 ? 0 : d).c_str());
        set_text_if_changed(instruction_, step->text.empty()
                                            ? maneuver_name(step->maneuver)
                                            : step->text.c_str());
    } else {
        set_maneuver_icon(TPATH_MAN_STRAIGHT);
        set_text_if_changed(distance_, "--");
        set_text_if_changed(instruction_, "waiting for a route");
    }

    const bool off_route = model.off_route(60.0);
    const tpath::Hazard & hazard = model.hazard();
    const bool hazard_on = hazard.kind != TPATH_HAZARD_NONE;

    char line[64];
    if (hazard_on) {
        // A hazard takes the whole pill: the distance to it replaces the
        // remaining distance and ETA, which matter less for the next few
        // hundred metres.
        std::snprintf(line, sizeof(line), "CAMERA %u m",
                      static_cast<unsigned>(hazard.distance_m));
    } else {
        std::snprintf(line, sizeof(line), "%s  ·  %s",
                      geo::format_distance_m(model.remaining_m()).c_str(),
                      geo::format_duration_s(model.eta_s()).c_str());
    }
    set_text_if_changed(summary_, line);

    // The manoeuvre name is already on screen as an arrow, so the status line
    // carries the state; the off-route warning and a hazard take it over.
    char status_text[32];
    if (hazard_on) {
        if (hazard.speed_limit_kmh > 0) {
            std::snprintf(status_text, sizeof(status_text), "LIMIT %u km/h",
                          static_cast<unsigned>(hazard.speed_limit_kmh));
        } else {
            std::snprintf(status_text, sizeof(status_text), "SPEED CAMERA");
        }
    } else {
        std::snprintf(status_text, sizeof(status_text), "%s",
                      off_route ? "OFF ROUTE" : nav::state_name(model.state()));
    }
    set_text_if_changed(status_, status_text);

    // The status line has three looks: dim for the state, orange when off
    // route, amber for a hazard. Only touch the colour when the look changes,
    // because a style write invalidates the label.
    const uint32_t status_colour =
        hazard_on ? kHazardAmber : (off_route ? 0xFF6B35u : 0x9AA4B8u);
    if (status_colour != status_colour_) {
        lv_obj_set_style_text_color(status_, lv_color_hex(status_colour),
                                    LV_PART_MAIN);
        status_colour_ = status_colour;
    }

    // The glyph and the two labels move as one group, so the layout is rebuilt
    // only when the alert itself changes.
    if (hazard_on != hazard_layout_on_ ||
        (hazard_on && (hazard.distance_m != hazard_layout_distance_ ||
                       hazard.speed_limit_kmh != hazard_layout_limit_))) {
        apply_hazard_layout(hazard_on, line, status_text);
        hazard_layout_distance_ = hazard.distance_m;
        hazard_layout_limit_ = hazard.speed_limit_kmh;
    }
}

}  // namespace ui
}  // namespace watch
