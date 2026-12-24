// nav_face.h — 4-mode LVGL navigation screen for the 468x468 round AMOLED.
//
// Modes (swipe Left/Right or short-press Btn B):
//   0. Map View     — zoomable map + bold royal-blue route + puck + turn card
//   1. Green Glance — pure #000000 AMOLED, Google-style teal card + "Then" + ETA
//   2. Compass View — rotating N/E/S/W ring + giant relative-bearing arrow
//   3. Telemetry    — BMI270 lean angle + km/h + trip stopwatch + quick toggles
//
// Transparent vector icons use LV_COLOR_FORMAT_A8 with image recoloring
// because LV_DRAW_SW_SUPPORT_ARGB8888 is disabled in the base firmware's
// lv_conf.h while LV_DRAW_SW_SUPPORT_A8 is enabled.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

#include "geo.h"
#include "nav_model.h"

typedef struct _lv_obj_t lv_obj_t;

namespace watch {
namespace ui {

enum class NavScreenMode : uint8_t {
    Map = 0,
    GreenGlance = 1,
    Compass = 2,
    Telemetry = 3,
};

enum class TelemetryAction : uint8_t {
    None = 0,
    ToggleTheme = 1,
    ToggleSound = 2,
    ZeroLean = 3,
};

struct TelemetryData {
    float lean_deg = 0.0f;
    float peak_left_deg = 0.0f;
    float peak_right_deg = 0.0f;
    uint32_t trip_s = 0;
    double trip_m = 0.0;
    bool trip_running = false;
    uint16_t max_kmh = 0;
    uint8_t battery_pct = 0;
    bool battery_valid = false;
    bool usb_powered = false;
    bool sound_on = true;
    bool ble_connected = false;
    uint32_t now_ms = 0;
};

/// A PSRAM-backed RGB565 buffer.
class MapBuffer {
public:
    MapBuffer() = default;
    ~MapBuffer() { reset(); }
    MapBuffer(const MapBuffer &) = delete;
    MapBuffer & operator=(const MapBuffer &) = delete;

    void adopt(uint16_t * pixels, size_t count);
    bool allocate(size_t count);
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

    bool create(lv_obj_t * parent);
    void destroy();

    bool ready() const { return root_ != nullptr; }
    lv_obj_t * root() const { return root_; }
    int panel_width() const { return panel_w_; }
    int panel_height() const { return panel_h_; }

    bool visible() const { return visible_; }
    void set_visible(bool visible);
    bool navigating() const { return navigating_; }
    void set_navigating(bool navigating);

    NavScreenMode mode() const { return mode_; }
    void set_mode(NavScreenMode mode);
    void cycle_mode(int delta);

    int zoom_step() const { return zoom_step_; }
    void set_zoom_step(int step, uint32_t now_ms);

    bool night_mode() const { return night_mode_; }
    void set_night_mode(bool night);

    bool metric_units() const { return metric_; }
    void set_metric(bool metric);

    void set_standby_shift(int dx, int dy);
    TelemetryAction hit_test_telemetry(int16_t x, int16_t y) const;

    bool set_basemap(uint16_t * pixels, int w, int h, const geo::Bounds & bounds);
    void set_route(const std::vector<geo::PointE7> & route,
                   const geo::Bounds & bounds, bool geometry_only);
    void set_position(const geo::PointE7 & position, double bearing_deg,
                      bool valid);
    void update_hud(const nav::Model & model);
    void update_telemetry(const TelemetryData & t);
    void clear();
    void set_view_mode(uint8_t mode) { view_mode_ = mode; }

private:
    void apply_mode_visibility();
    void apply_theme_styles();
    void update_page_dots();
    void rebuild_map();
    void layout_map();
    void set_puck_arrow(double bearing_deg);
    void set_maneuver_icon(uint8_t maneuver);
    void set_glance_icon(uint8_t maneuver);
    void set_then_icon(uint8_t maneuver);
    void set_compass_needle(double rel_deg);
    void layout_top_row(const char * distance_text);
    void update_hazard_badge(const tpath::Hazard & hazard);
    void update_marker_position();
    void hide_marker();
    int pill_width(int top, int height) const;

    lv_obj_t * root_ = nullptr;

    // Mode 1: Map View
    lv_obj_t * map_ = nullptr;
    lv_obj_t * puck_ = nullptr;
    lv_obj_t * puck_arrow_ = nullptr;
    lv_obj_t * clock_pill_ = nullptr;
    lv_obj_t * clock_label_ = nullptr;
    lv_obj_t * zoom_pill_ = nullptr;
    lv_obj_t * zoom_label_ = nullptr;
    lv_obj_t * hud_bottom_ = nullptr;
    lv_obj_t * icon_ = nullptr;
    lv_obj_t * distance_ = nullptr;
    lv_obj_t * instruction_ = nullptr;
    lv_obj_t * status_ = nullptr;

    // Shared floating speed-limit badge (shown on Map & Green Glance).
    lv_obj_t * limit_badge_ = nullptr;
    lv_obj_t * limit_label_ = nullptr;
    lv_obj_t * hazard_dist_pill_ = nullptr;
    lv_obj_t * hazard_dist_label_ = nullptr;

    // 4-dot mode indicator (top center when navigating).
    lv_obj_t * page_dots_[4] = {};

    // Mode 2: Google Maps Green Glance Mode
    lv_obj_t * glance_ = nullptr;
    lv_obj_t * glance_card_ = nullptr;
    lv_obj_t * glance_icon_ = nullptr;
    lv_obj_t * glance_dist_ = nullptr;
    lv_obj_t * glance_street_ = nullptr;
    lv_obj_t * glance_then_pill_ = nullptr;
    lv_obj_t * glance_then_label_ = nullptr;
    lv_obj_t * glance_then_icon_ = nullptr;
    lv_obj_t * glance_eta_ = nullptr;
    lv_obj_t * glance_sub_ = nullptr;

    // Mode 3: Compass / Beeline View
    lv_obj_t * compass_ = nullptr;
    lv_obj_t * compass_ring_ = nullptr;
    lv_obj_t * compass_cardinals_[4] = {};  // N, E, S, W
    lv_obj_t * compass_dest_dot_ = nullptr;
    lv_obj_t * compass_needle_ = nullptr;
    lv_obj_t * compass_dist_ = nullptr;
    lv_obj_t * compass_heading_ = nullptr;
    lv_obj_t * compass_eta_ = nullptr;

    // Mode 4: Ride Telemetry & StopWatch Cockpit
    lv_obj_t * telemetry_ = nullptr;
    lv_obj_t * telem_lean_val_ = nullptr;
    lv_obj_t * telem_lean_bg_ = nullptr;
    lv_obj_t * telem_lean_fill_ = nullptr;
    lv_obj_t * telem_lean_tick_ = nullptr;
    lv_obj_t * telem_lean_peak_ = nullptr;
    lv_obj_t * telem_speed_ = nullptr;
    lv_obj_t * telem_speed_unit_ = nullptr;
    lv_obj_t * telem_trip_ = nullptr;
    lv_obj_t * telem_trip_state_ = nullptr;
    lv_obj_t * telem_btn_theme_ = nullptr;
    lv_obj_t * telem_btn_theme_lbl_ = nullptr;
    lv_obj_t * telem_btn_sound_ = nullptr;
    lv_obj_t * telem_btn_sound_lbl_ = nullptr;
    lv_obj_t * telem_btn_zero_ = nullptr;
    lv_obj_t * telem_btn_zero_lbl_ = nullptr;
    lv_obj_t * telem_power_ = nullptr;

    // Standby overlay (covers Casio idle dial permanently).
    lv_obj_t * standby_ = nullptr;
    lv_obj_t * standby_emblem_ = nullptr;
    lv_obj_t * standby_dart_ = nullptr;
    lv_obj_t * standby_title_ = nullptr;
    lv_obj_t * standby_clock_ = nullptr;
    lv_obj_t * standby_pill_ = nullptr;
    lv_obj_t * standby_status_ = nullptr;
    lv_obj_t * standby_hint_ = nullptr;
    lv_obj_t * standby_ble_ = nullptr;
    lv_obj_t * standby_bat_ = nullptr;

    MapBuffer base_;
    MapBuffer composite_;
    int map_w_ = 0;
    int map_h_ = 0;
    geo::Bounds map_bounds_{};
    std::vector<geo::PointE7> route_;
    geo::Bounds route_bounds_seen_{};
    bool geometry_only_ = false;
    bool has_basemap_ = false;

    uint8_t * icon_bitmap_ = nullptr;
    uint8_t * glance_icon_bitmap_ = nullptr;
    uint8_t * then_icon_bitmap_ = nullptr;
    uint8_t * puck_arrow_bitmap_ = nullptr;
    uint8_t * compass_needle_bitmap_ = nullptr;
    uint8_t * standby_dart_bitmap_ = nullptr;
    int icon_maneuver_ = -1;
    int glance_maneuver_ = -1;
    int then_maneuver_ = -1;
    int puck_bearing_bucket_ = -1;
    int compass_bucket_ = -1;

    static constexpr int kPuckSize = 38;
    static constexpr int kPuckArrowSize = 24;
    static constexpr int kIconSize = 48;
    static constexpr int kThenIconSize = 20;
    static constexpr int kCompassNeedleSize = 88;
    static constexpr int kLimitSize = 64;

    int card_y_ = 0;
    int card_w_ = 0;
    int limit_cx_ = 0;
    int limit_cy_ = 0;
    int top_row_dist_w_ = -1;

    bool hazard_badge_on_ = false;
    uint16_t hazard_badge_distance_ = 0;
    uint8_t hazard_badge_limit_ = 0;

    int panel_r_ = 0;
    bool hud_enabled_ = true;

    bool marker_shown_ = false;
    int marker_x_ = 0;
    int marker_y_ = 0;
    int map_offset_x_ = 0;
    int map_offset_y_ = 0;
    uint32_t status_colour_ = 0;
    int limit_font_bucket_ = -1;
    uint32_t limit_text_colour_ = 0;

    NavScreenMode mode_ = NavScreenMode::Map;
    int zoom_step_ = 0;  // 0=1.0x, 1=1.5x, 2=2.0x
    uint32_t zoom_pill_until_ms_ = 0;
    bool night_mode_ = false;
    bool metric_ = true;
    int standby_dx_ = 0;
    int standby_dy_ = 0;
    TelemetryData telemetry_cache_{};

    geo::PointE7 position_{};
    double bearing_deg_ = 0.0;
    bool position_valid_ = false;
    uint8_t view_mode_ = 0;
    int panel_w_ = 0;
    int panel_h_ = 0;
    bool visible_ = false;
    bool navigating_ = false;
};

}  // namespace ui
}  // namespace watch
