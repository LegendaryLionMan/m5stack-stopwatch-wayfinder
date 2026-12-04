// nav_face.cpp — the LVGL screen that draws the navigation view.
//
// SPDX-License-Identifier: MIT
#include "ui/nav_face.h"

#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "raster.h"

namespace watch {
namespace ui {
namespace {

constexpr uint16_t kRouteBlue = raster::rgb565(0x2E, 0x9B, 0xFF);
constexpr uint16_t kRouteGlow = raster::rgb565(0x0A, 0x3A, 0x6E);
constexpr uint16_t kBackground = raster::rgb565(0x10, 0x12, 0x18);
constexpr uint16_t kHudBg = raster::rgb565(0x14, 0x16, 0x1E);
constexpr uint16_t kHudEdge = raster::rgb565(0x2C, 0x31, 0x3F);
constexpr uint16_t kText = 0xFFFF;
constexpr uint16_t kTextDim = raster::rgb565(0x9A, 0xA4, 0xB8);
constexpr uint16_t kWarn = raster::rgb565(0xFF, 0x6B, 0x35);

constexpr int kHudTopHeight = 96;
constexpr int kHudBottomHeight = 88;

/// The manoeuvre glyphs are drawn as small ASCII art in a monospace font.
const char * maneuver_symbol(uint8_t maneuver)
{
    switch (maneuver) {
    case TPATH_MAN_DEPART: return "^";
    case TPATH_MAN_ARRIVE: return "*";
    case TPATH_MAN_TURN_LEFT: return "<";
    case TPATH_MAN_TURN_RIGHT: return ">";
    case TPATH_MAN_SLIGHT_LEFT: return "<";
    case TPATH_MAN_SLIGHT_RIGHT: return ">";
    case TPATH_MAN_SHARP_LEFT: return "<<";
    case TPATH_MAN_SHARP_RIGHT: return ">>";
    case TPATH_MAN_UTURN: return "X";
    case TPATH_MAN_ROUNDABOUT_ENTER:
    case TPATH_MAN_ROUNDABOUT_EXIT: return "O";
    case TPATH_MAN_MERGE: return "Y";
    case TPATH_MAN_FORK_LEFT: return "<";
    case TPATH_MAN_FORK_RIGHT: return ">";
    case TPATH_MAN_ON_RAMP: return "/";
    case TPATH_MAN_OFF_RAMP: return "\\";
    case TPATH_MAN_FERRY: return "=";
    case TPATH_MAN_KEEP_LEFT: return "<";
    case TPATH_MAN_KEEP_RIGHT: return ">";
    case TPATH_MAN_STRAIGHT:
    case TPATH_MAN_CONTINUE: return "^";
    default: return "^";
    }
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

    // The HUD.
    hud_top_ = lv_obj_create(root_);
    lv_obj_set_size(hud_top_, panel_w_, kHudTopHeight);
    lv_obj_set_pos(hud_top_, 0, 0);
    lv_obj_set_style_bg_color(hud_top_, lv_color_hex(0x14161E), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(hud_top_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(hud_top_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hud_top_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(hud_top_, false);
    lv_obj_set_floating(hud_top_, true);

    icon_ = lv_label_create(hud_top_);
    lv_obj_set_pos(icon_, 12, 22);
    lv_obj_set_style_text_color(icon_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(icon_, &lv_font_montserrat_28, LV_PART_MAIN);

    distance_ = lv_label_create(hud_top_);
    lv_obj_set_pos(distance_, 60, 12);
    lv_obj_set_style_text_color(distance_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(distance_, &lv_font_montserrat_28, LV_PART_MAIN);

    instruction_ = lv_label_create(hud_top_);
    lv_obj_set_pos(instruction_, 60, 50);
    lv_obj_set_width(instruction_, panel_w_ - 72);
    lv_label_set_long_mode(instruction_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(instruction_, lv_color_hex(0x9AA4B8),
                                 LV_PART_MAIN);
    lv_obj_set_style_text_font(instruction_, &lv_font_montserrat_14, LV_PART_MAIN);

    hud_bottom_ = lv_obj_create(root_);
    lv_obj_set_size(hud_bottom_, panel_w_, kHudBottomHeight);
    lv_obj_set_pos(hud_bottom_, 0, panel_h_ - kHudBottomHeight);
    lv_obj_set_style_bg_color(hud_bottom_, lv_color_hex(0x14161E), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(hud_bottom_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(hud_bottom_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(hud_bottom_, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(hud_bottom_, false);
    lv_obj_set_floating(hud_bottom_, true);

    remaining_ = lv_label_create(hud_bottom_);
    lv_obj_set_pos(remaining_, 14, 8);
    lv_obj_set_style_text_color(remaining_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(remaining_, &lv_font_montserrat_28, LV_PART_MAIN);

    eta_ = lv_label_create(hud_bottom_);
    lv_obj_set_pos(eta_, panel_w_ - 150, 12);
    lv_obj_set_style_text_color(eta_, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(eta_, &lv_font_montserrat_20, LV_PART_MAIN);

    status_ = lv_label_create(hud_bottom_);
    lv_obj_set_pos(status_, 14, 48);
    lv_obj_set_width(status_, panel_w_ - 28);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(status_, lv_color_hex(0x9AA4B8), LV_PART_MAIN);
    lv_obj_set_style_text_font(status_, &lv_font_montserrat_14, LV_PART_MAIN);

    lv_obj_move_foreground(hud_top_);
    lv_obj_move_foreground(hud_bottom_);
    lv_obj_move_foreground(marker_);

    lv_obj_set_hidden(root_, true);
    Serial.printf("[nav] face created on a %dx%d panel\n", panel_w_, panel_h_);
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
    remaining_ = nullptr;
    eta_ = nullptr;
    status_ = nullptr;
    if (marker_bitmap_ != nullptr) {
        delete[] marker_bitmap_;
        marker_bitmap_ = nullptr;
    }
    base_.reset();
    composite_.reset();
    map_w_ = 0;
    map_h_ = 0;
    has_basemap_ = false;
    // The cached widget state belongs to objects that no longer exist.
    visible_ = false;
    marker_shown_ = false;
    off_route_shown_ = false;
    map_offset_x_ = 0;
    map_offset_y_ = 0;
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
    marker_bitmap_ = new uint16_t[static_cast<size_t>(kMarkerSize) *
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
            uint16_t colour = 0;
            if (d2 <= 3 * 3) {
                colour = kRouteBlue;
            } else if (d2 <= 8 * 8) {
                colour = 0xFFFF;
            } else if (d2 <= 9 * 9) {
                colour = kRouteBlue;
            }
            marker_bitmap_[static_cast<size_t>(y) * kMarkerSize + x] = colour;
        }
    }
    static lv_image_dsc_t marker_dsc;
    describe_image(&marker_dsc, marker_bitmap_, kMarkerSize, kMarkerSize);
    if (marker_ != nullptr) {
        lv_image_set_src(marker_, &marker_dsc);
    }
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
        // Keep the marker at the focus point and move the map under it.
        const int focus_x = panel_w_ / 2;
        const int focus_y = (kHudTopHeight + (panel_h_ - kHudBottomHeight)) / 2;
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
    if (root_ == nullptr) {
        return;
    }
    // on_tick runs on every loop iteration and lv_label_set_text invalidates
    // the label even when the string is unchanged, so only write on a change.
    const nav::StepInfo * step = model.next_step();
    if (step != nullptr) {
        set_text_if_changed(icon_, maneuver_symbol(step->maneuver));
        const double d = model.distance_to_next_step_m();
        set_text_if_changed(distance_,
                            geo::format_distance_m(d < 0 ? 0 : d).c_str());
        set_text_if_changed(instruction_, step->text.empty()
                                            ? maneuver_name(step->maneuver)
                                            : step->text.c_str());
    } else {
        set_text_if_changed(icon_, "-");
        set_text_if_changed(distance_, "--");
        set_text_if_changed(instruction_, "waiting for a route");
    }
    set_text_if_changed(remaining_,
                        geo::format_distance_m(model.remaining_m()).c_str());
    set_text_if_changed(eta_, geo::format_duration_s(model.eta_s()).c_str());

    char line[96];
    std::snprintf(line, sizeof(line), "%s   %s",
                  nav::state_name(model.state()),
                  step ? maneuver_name(step->maneuver) : "-");
    set_text_if_changed(status_, line);

    const bool off_route = model.off_route(60.0);
    if (off_route != off_route_shown_) {
        lv_obj_set_style_text_color(
            status_, lv_color_hex(off_route ? 0xFF6B35 : 0x9AA4B8),
            LV_PART_MAIN);
        off_route_shown_ = off_route;
    }
}

}  // namespace ui
}  // namespace watch
