// nav_face.h — the LVGL screen that draws the navigation view.
//
// Three layers, bottom to top:
//
//   1. the map: one RGB565 image holding the decoded basemap with the route
//      drawn over it by the watch (when the phone did not bake the route in)
//   2. the marker: a small image that moves every second
//   3. the HUD: LVGL objects for the next manoeuvre, the distance and the ETA
//
// The map image is panned (follow view) or scaled (north-up view) by moving
// the image offset, so LVGL only ever redraws the visible region.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

#include "geo.h"
#include "nav_model.h"

// LVGL 9 declares `typedef struct _lv_obj_t lv_obj_t;`, so the forward
// declaration has to use the same tagged name. Declaring `struct lv_obj_t;`
// instead would create a second, incompatible type.
typedef struct _lv_obj_t lv_obj_t;

namespace watch {
namespace ui {

/// A PSRAM-backed RGB565 buffer.
///
/// The basemap is up to 936x936 pixels: 1.75 MB. The ESP32-S3 has roughly
/// 250 KB of internal DRAM to spare, so a std::vector is not an option — the
/// buffer has to live in PSRAM, and whoever frees it has to know that.
class MapBuffer {
public:
    MapBuffer() = default;
    ~MapBuffer() { reset(); }
    MapBuffer(const MapBuffer &) = delete;
    MapBuffer & operator=(const MapBuffer &) = delete;

    /// Take ownership of a PSRAM buffer of `count` RGB565 words.
    void adopt(uint16_t * pixels, size_t count);
    /// Allocate a fresh buffer of `count` RGB565 words in PSRAM.
    bool allocate(size_t count);
    /// Release the buffer.
    void reset();

    uint16_t * data() { return pixels_; }
    const uint16_t * data() const { return pixels_; }
    size_t size() const { return count_; }
    bool valid() const { return pixels_ != nullptr; }

private:
    uint16_t * pixels_ = nullptr;
    size_t count_ = 0;
};

class NavFace {
public:
    ~NavFace();

    /// Build the screen under `parent`. Returns false when LVGL objects
    /// cannot be created.
    bool create(lv_obj_t * parent);
    /// Tear the screen down and release the buffers.
    void destroy();

    bool ready() const { return root_ != nullptr; }
    lv_obj_t * root() const { return root_; }
    /// The panel size read from the display at create() time. Zero until the
    /// face exists; callers must not assume 466 or 468.
    int panel_width() const { return panel_w_; }
    int panel_height() const { return panel_h_; }
    /// True while the screen should be shown instead of the watch face.
    bool visible() const { return visible_; }
    void set_visible(bool visible);

    /// The phone delivered a new basemap. `pixels` is RGB565, `w` x `h`, and
    /// must be a PSRAM buffer of w * h words. The face takes ownership of it:
    /// on success the caller must not free it, on failure the caller must.
    bool set_basemap(uint16_t * pixels, int w, int h, const geo::Bounds & bounds);
    /// The route geometry changed (or arrived). Redraws the map layer.
    void set_route(const std::vector<geo::PointE7> & route,
                   const geo::Bounds & bounds, bool geometry_only);
    /// The position moved.
    void set_position(const geo::PointE7 & position, double bearing_deg,
                      bool valid);
    /// Refresh the HUD from the navigation model.
    void update_hud(const nav::Model & model);
    /// TPATH_VIEW_NORTH_UP or TPATH_VIEW_FOLLOW.
    void set_view_mode(uint8_t mode) { view_mode_ = mode; }

private:
    void rebuild_map();
    void layout_map();
    void draw_marker_bitmap();
    void set_maneuver_icon(uint8_t maneuver);
    /// Rasterise the hazard camera glyph once; it never changes.
    void draw_hazard_bitmap();
    /// Lay the bottom pill out for a hazard — glyph plus two left-aligned
    /// labels, centred as one group — or restore the default centred labels.
    void apply_hazard_layout(bool on, const char * summary, const char * status);
    void update_marker_position();
    void hide_marker();
    /// The widest centred pill that fits inside the round panel when its top
    /// edge is at `top`. Zero when the band is outside the disc entirely.
    int pill_width(int top, int height) const;

    lv_obj_t * root_ = nullptr;
    lv_obj_t * map_ = nullptr;     // lv_image holding the composite buffer
    lv_obj_t * marker_ = nullptr;  // lv_image holding the marker dot
    lv_obj_t * hud_top_ = nullptr;
    lv_obj_t * hud_bottom_ = nullptr;
    lv_obj_t * icon_ = nullptr;    // lv_image holding the manoeuvre arrow
    lv_obj_t * distance_ = nullptr;
    lv_obj_t * instruction_ = nullptr;
    lv_obj_t * summary_ = nullptr;  // remaining distance and ETA
    lv_obj_t * status_ = nullptr;
    lv_obj_t * hazard_icon_ = nullptr;  // lv_image holding the camera glyph

    MapBuffer base_;     // the pristine decoded basemap
    MapBuffer composite_;  // basemap + the route drawn by the watch
    int map_w_ = 0;
    int map_h_ = 0;
    geo::Bounds map_bounds_{};
    std::vector<geo::PointE7> route_;
    geo::Bounds route_bounds_seen_{};
    bool geometry_only_ = false;
    bool has_basemap_ = false;

    uint32_t * marker_bitmap_ = nullptr;
    uint32_t * icon_bitmap_ = nullptr;
    uint32_t * hazard_bitmap_ = nullptr;
    /// The manoeuvre currently drawn into icon_bitmap_, so it is only
    /// rasterised when it changes.
    int icon_maneuver_ = -1;
    static constexpr int kMarkerSize = 24;
    /// The bottom pill's width, kept so the hazard layout can centre the glyph
    /// and the two labels inside it.
    int bottom_w_ = 0;
    /// The hazard the bottom pill is currently laid out for, so the layout is
    /// only rebuilt when the alert changes.
    bool hazard_layout_on_ = false;
    uint16_t hazard_layout_distance_ = 0;
    uint8_t hazard_layout_limit_ = 0;
    /// The usable radius of the round panel, read from the display at
    /// create() time. Every HUD element is laid out inside it.
    int panel_r_ = 0;
    /// False when the panel is too small for the HUD pills; the face then
    /// shows the map alone.
    bool hud_enabled_ = true;
    // Cached widget state, so a repeated call with the same values does not
    // invalidate anything.
    bool marker_shown_ = false;
    int marker_x_ = 0;
    int marker_y_ = 0;
    int map_offset_x_ = 0;
    int map_offset_y_ = 0;
    /// The colour currently applied to the status label, so it is only
    /// rewritten when the look actually changes.
    uint32_t status_colour_ = 0;

    geo::PointE7 position_{};
    double bearing_deg_ = 0.0;
    bool position_valid_ = false;
    uint8_t view_mode_ = 0;
    int panel_w_ = 0;
    int panel_h_ = 0;
    bool visible_ = false;
};

}  // namespace ui
}  // namespace watch
