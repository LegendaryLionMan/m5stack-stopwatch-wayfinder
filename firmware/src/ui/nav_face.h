// nav_face.h — 4-mode production LVGL navigation screen for 468x468 AMOLED.
//
// Modes (swipe Left/Right or short-press Btn B) — zero duplicated data:
//   0. Map View     — instant-zoom map + bold royal-blue route + puck + turn card
//   1. Green Glance — pure #000000 AMOLED, teal card + "Then" + ETA + giant speed
//   2. Compass HSI  — 404x404 rotating compass rose + target arrow + distance/hdg
//   3. Ride Cockpit — radial BMI270 lean-angle arc + trip timer + 3 quick toggles
//
// Transparent vector icons & big speed numerals use LV_COLOR_FORMAT_A8 with
// image recoloring because LV_DRAW_SW_SUPPORT_ARGB8888 is disabled in the base
// firmware's lv_conf.h while LV_DRAW_SW_SUPPORT_A8 is enabled.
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

    /// Zoom step in range [-2, +2] -> scale {0.68, 0.84, 1.0, 1.45, 2.10}.
    int zoom_step() const { return zoom_step_; }
    void set_zoom_step(int step, uint32_t now_ms);

    bool night_mode() const { return night_mode_; }
    void set_night_mode(bool night);

    bool metric_units() const { return metric_; }
    void set_metric(bool metric);

    /// Explicit local UTC offset fallback in minutes (e.g. +60 for CET).
    void set_tz_offset_min(int offset_min);

    /// Live fused heading (degrees clockwise from North) for Compass & puck.
    void set_heading_deg(double heading_deg);

    /// Current monotonic tick (ms) for render throttling on real hardware.
    void set_now_ms(uint32_t now_ms) { now_ms_ = now_ms; }

    /// Lightweight render-time instrumentation (microseconds).
    void reset_perf_stats();
    uint32_t last_compass_us() const { return last_compass_us_; }
    uint32_t max_compass_us() const { return max_compass_us_; }
    uint32_t compass_frames() const { return compass_frames_; }
    uint32_t last_lean_us() const { return last_lean_us_; }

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
    void render_map_viewport();
    void bake_compass_bg();
    void bake_lean_bg();
    void render_compass_rose(double heading_deg, double target_bearing_deg, bool has_target);
    void render_lean_arc(float lean_deg, float peak_left, float peak_right);
    void set_glance_speed_digits(const char * text);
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
    lv_obj_t * glance_rem_ = nullptr;
    lv_obj_t * glance_speed_img_ = nullptr;
    lv_obj_t * glance_speed_unit_ = nullptr;

    // Mode 3: Production Aviation/Moto HSI Compass Rose
    lv_obj_t * compass_ = nullptr;
    lv_obj_t * compass_img_ = nullptr;
    lv_obj_t * compass_cardinals_[4] = {};  // N, E, S, W
    lv_obj_t * compass_needle_ = nullptr;
    lv_obj_t * compass_dist_ = nullptr;
    lv_obj_t * compass_heading_ = nullptr;
    lv_obj_t * compass_sub_ = nullptr;

    // Mode 4: Pure Motorcycle Lean-Angle Gauge + Trip + Tactile Controls
    lv_obj_t * telemetry_ = nullptr;
    lv_obj_t * telem_lean_img_ = nullptr;
    lv_obj_t * telem_lean_val_ = nullptr;
    lv_obj_t * telem_lean_peak_ = nullptr;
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

    // PSRAM-backed raster buffers.
    MapBuffer base_;
    MapBuffer viewport_;
    MapBuffer compass_bg_;
    MapBuffer compass_buf_;
    MapBuffer lean_bg_;
    MapBuffer lean_buf_;
    int map_w_ = 0;
    int map_h_ = 0;
    geo::Bounds map_bounds_{};
    std::vector<geo::PointE7> route_;
    geo::Bounds route_bounds_seen_{};
    bool geometry_only_ = false;
    bool has_basemap_ = false;

    // A8 icon & numeral bitmaps.
    uint8_t * icon_bitmap_ = nullptr;
    uint8_t * glance_icon_bitmap_ = nullptr;
    uint8_t * then_icon_bitmap_ = nullptr;
    uint8_t * glance_speed_bitmap_ = nullptr;
    uint8_t * puck_arrow_bitmap_ = nullptr;
    uint8_t * compass_needle_bitmap_ = nullptr;
    uint8_t * standby_dart_bitmap_ = nullptr;
    int icon_maneuver_ = -1;
    int glance_maneuver_ = -1;
    int then_maneuver_ = -1;
    char glance_speed_cache_[12] = {};
    int puck_bearing_bucket_ = -1;
    int compass_bucket_ = -1;
    int compass_rose_hdg_bucket_ = -999;
    int compass_rose_tgt_bucket_ = -999;
    bool compass_rose_has_tgt_ = false;
    int lean_render_key_ = -999999;
    uint32_t now_ms_ = 0;
    uint32_t last_compass_render_ms_ = 0;
    uint32_t last_lean_render_ms_ = 0;
    uint32_t last_compass_us_ = 0;
    uint32_t max_compass_us_ = 0;
    uint32_t compass_frames_ = 0;
    uint32_t last_lean_us_ = 0;

    // Viewport dirty tracking (avoid unnecessary 468x468 resamples).
    int vp_last_zoom_ = -99;
    int vp_last_mx_ = -9999;
    int vp_last_my_ = -9999;
    bool vp_last_night_ = false;
    bool vp_dirty_ = true;

    static constexpr int kPuckSize = 38;
    static constexpr int kPuckArrowSize = 24;
    static constexpr int kIconSize = 48;
    static constexpr int kGlanceIconSize = 58;
    static constexpr int kThenIconSize = 26;
    static constexpr int kGlanceSpeedW = 220;
    static constexpr int kGlanceSpeedH = 66;
    static constexpr int kCompassSize = 404;
    static constexpr int kCompassNeedleSize = 100;
    static constexpr int kLeanW = 340;
    static constexpr int kLeanH = 184;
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
    uint32_t status_colour_ = 0;
    int limit_font_bucket_ = -1;
    uint32_t limit_text_colour_ = 0;

    NavScreenMode mode_ = NavScreenMode::Map;
    int zoom_step_ = 0;  // -2=0.7x, -1=0.8x, 0=1.0x, +1=1.5x, +2=2.1x
    uint32_t zoom_pill_until_ms_ = 0;
    bool night_mode_ = false;
    bool metric_ = true;
    int tz_offset_min_ = 0;
    bool have_tz_offset_ = false;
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
