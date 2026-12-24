// nav_model.h — the watch-side navigation model.
//
// Consumes TPATH frames and maintains the route, the position, the current
// step and the degraded/sleep state. Pure C++: no Arduino, no LVGL, no I/O,
// so it is exercised identically by the firmware and by the desktop simulator.
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_NAV_MODEL_H_
#define TRIP_PATH_NAV_MODEL_H_

#include <cstdint>
#include <string>
#include <vector>

#include "geo.h"
#include "tpath.h"

namespace nav {

/// Mirrors tpath_state_t in the wire protocol.
enum class State : uint8_t {
    Boot = 0,
    Idle = 1,
    Connecting = 2,
    Handshake = 3,
    RouteReady = 4,
    BasemapLoading = 5,
    Navigating = 6,
    Degraded = 7,
    Sleeping = 8,
    Error = 9,
};

const char * state_name(State s);

/// A maneuver, with the along-route distance the model derived for it.
struct StepInfo {
    uint16_t index = 0;
    uint8_t maneuver = 0;
    int32_t lat_e7 = 0;
    int32_t lon_e7 = 0;
    std::string text;
    double along_m = -1.0;  ///< distance from the route start, -1 if unsnapped
};

/// Description of the basemap the phone delivered.
struct BasemapInfo {
    bool valid = false;
    uint32_t map_id = 0;
    /// The JPEG size the phone announced in BASEMAP_BEGIN. Chunks that would
    /// write past it are rejected instead of growing the buffer.
    uint32_t jpeg_len = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t zoom = 0;
    geo::Bounds bounds;
};

class Model {
public:
    // --- input -----------------------------------------------------------

    /// Feed one decoded frame. Returns true when the model consumed it.
    bool on_frame(const tpath::Frame & f);

    /// The phone's HELLO arrived and was accepted. This is the watch side of
    /// the handshake: the watch answers with HELLO_ACK, it never receives one.
    void on_hello(const tpath::Hello & h);
    void on_route_meta(const tpath::RouteMeta & m);
    void on_polyline_chunk(uint16_t index, uint16_t count,
                           const uint8_t * data, size_t len);
    void on_step(const tpath::Step & s);
    void on_fix(const tpath::Fix & f);
    /// One hazard ahead of the driver, as decided by the phone.
    void on_hazard(const tpath::Hazard & h);
    void on_basemap_begin(const tpath::BasemapBegin & b);
    void on_basemap_chunk(uint16_t index, uint16_t count,
                          const uint8_t * data, size_t len);
    void on_basemap_end(uint32_t map_id, uint16_t crc);

    /// The transport layer decoded the basemap it was given. The model only
    /// treats the basemap as usable once the pixels exist: the CRC says the
    /// bytes arrived intact, the decode says they are a picture.
    ///
    /// `ok == false` leaves the watch without a map, so it keeps waiting for
    /// one instead of claiming to navigate with nothing on screen.
    void on_basemap_decoded(bool ok);

    /// Advance time. Drives the stale-fix check that raises Degraded, and
    /// the stale-basemap check.
    void tick(uint32_t now_ms);

    /// Drop the radio and go to sleep (the firmware does this on timeout).
    void enter_sleep();
    /// Wake back up to Idle.
    void wake();

    /// Forget the current route and basemap (ROUTE_CLEAR from the phone).
    void clear_route();

    // --- output ----------------------------------------------------------

    State state() const { return state_; }
    bool has_route() const { return route_ready_; }
    /// False when the phone's HELLO was refused (a version mismatch). The
    /// watch still answers with HELLO_ACK, with accepted=0 and a reason.
    bool hello_accepted() const { return hello_done_; }
    /// The route id the phone assigned, echoed back in ROUTE_READY.
    uint32_t route_id() const { return route_meta_.route_id; }
    /// True when the basemap does not contain the route, so the watch has to
    /// draw the route itself from the polyline.
    bool route_is_geometry_only() const { return geometry_only_; }
    /// True when the phone said no basemap will follow this route.
    bool route_without_basemap() const { return no_basemap_; }
    const std::vector<geo::PointE7> & route() const { return route_; }
    const geo::Bounds & route_bounds() const { return route_bounds_; }
    const std::vector<StepInfo> & steps() const { return steps_; }
    const BasemapInfo & basemap() const { return basemap_; }
    /// The raw basemap payload as delivered by the phone (verified by CRC).
    const std::vector<uint8_t> & basemap_bytes() const { return basemap_bytes_; }

    bool has_fix() const { return fix_valid_; }
    geo::PointE7 position() const {
        return geo::PointE7{fix_data_.lat_e7, fix_data_.lon_e7};
    }
    uint16_t speed_cms() const { return fix_data_.speed_cms; }
    uint16_t bearing_deg_x10() const { return fix_data_.bearing_deg_x10; }
    uint32_t fix_unix_time() const { return fix_data_.unix_time; }
    uint32_t fix_age_ms(uint32_t now_ms) const;

    /// Distance along the route at the snapped position.
    double progress_m() const { return progress_m_; }
    /// Distance from the snapped position to the end of the route.
    double remaining_m() const;
    /// Total route length in metres.
    double route_length_m() const { return route_length_m_; }
    /// Perpendicular distance from the current fix to the route.
    double off_route_m() const { return off_route_m_; }
    /// Estimated time to arrival in seconds, or 0 when unknown.
    double eta_s() const;

    /// The maneuver the driver should act on next, or nullptr.
    const StepInfo * next_step() const;
    /// The maneuver immediately after next_step() (for "Then" lookahead), or nullptr.
    const StepInfo * following_step() const;
    /// Distance to that maneuver along the route, or -1.
    double distance_to_next_step_m() const;
    /// True bearing (degrees clockwise from north) from current fix to next_step(), or -1.
    double bearing_to_next_step_deg() const;
    /// True bearing (degrees clockwise from north) from current fix to destination, or -1.
    double bearing_to_destination_deg() const;

    /// True when the fix is further than `threshold_m` from the route.
    bool off_route(double threshold_m) const;

    /// The bounds the basemap covers, padded for the HUD gutters.
    const geo::Bounds & display_bounds() const { return display_bounds_; }

    /// View configuration received from the phone.
    uint8_t view_mode() const { return view_mode_; }
    uint8_t zoom_hint() const { return zoom_hint_; }
    uint8_t padding_pct() const { return padding_pct_; }
    uint16_t option_flags() const { return options_flags_; }

    /// The hazard ahead of the driver. `kind` is TPATH_HAZARD_NONE when there
    /// is none; the phone owns the decision, the watch only displays it.
    const tpath::Hazard & hazard() const { return hazard_; }

    /// Human-readable one-line summary, used by the simulator and tests.
    std::string summary() const;

    // --- outgoing events ---------------------------------------------------
    //
    // The model raises these so the transport layer (BLE on the watch, TCP
    // in the simulator) can answer the phone. Each is a one-shot flag.

    /// The route geometry was decoded: the watch must send ROUTE_READY.
    bool take_route_ready_event();
    /// The basemap was decoded into pixels: the watch must send BASEMAP_READY.
    bool take_basemap_ready_event();
    /// The handshake completed: the watch must send HELLO_ACK.
    bool take_hello_event();
    /// A protocol error the transport must report to the phone as an ERROR
    /// frame (TPATH_ERR_POLYLINE, TPATH_ERR_TIMEOUT, ...). One-shot; returns 0
    /// when nothing is pending.
    uint16_t take_error_event();

private:
    void recompute_progress();
    void recompute_steps();
    void update_state();

    State state_ = State::Boot;
    bool hello_done_ = false;
    bool route_ready_ = false;
    bool geometry_only_ = false;
    bool no_basemap_ = false;
    bool fix_valid_ = false;
    bool step_have_fix_ = false;

    tpath::RouteMeta route_meta_{};
    std::vector<geo::PointE7> route_;
    std::string polyline_text_;
    uint32_t polyline_received_ = 0;
    /// Chunk bookkeeping. The phone may retransmit a chunk, so a plain byte
    /// counter cannot tell a complete object from a duplicated-and-holed one:
    /// `count` says how many chunks exist, the bitmap says which arrived.
    uint16_t polyline_chunk_count_ = 0;
    uint16_t polyline_chunks_seen_ = 0;
    std::vector<uint8_t> polyline_seen_;
    geo::Bounds route_bounds_{};
    geo::Bounds display_bounds_{};
    double route_length_m_ = 0.0;

    std::vector<StepInfo> steps_;
    uint32_t step_expect_bytes_ = 0;

    tpath::Fix fix_data_{};
    uint32_t fix_time_ms_ = 0;
    bool fix_time_valid_ = false;
    double progress_m_ = 0.0;
    double off_route_m_ = 0.0;

    tpath::Hazard hazard_{};

    BasemapInfo basemap_{};
    std::vector<uint8_t> basemap_bytes_;
    uint32_t basemap_received_ = 0;
    uint16_t basemap_chunk_count_ = 0;
    uint16_t basemap_chunks_seen_ = 0;
    std::vector<uint8_t> basemap_seen_;
    bool basemap_crc_ok_ = false;

    uint32_t now_ms_ = 0;

    // One-shot outgoing events.
    bool ev_route_ready_ = false;
    bool ev_basemap_ready_ = false;
    bool ev_hello_ = false;
    uint16_t ev_error_ = 0;

    /// Configuration, mirrored from SET_OPTIONS.
    uint16_t offroute_m_ = 60;
    uint16_t refresh_s_ = 30;
    uint32_t last_fix_ms_ = 0;
    bool have_last_fix_ = false;

    /// View configuration, mirrored from SET_VIEW.
    uint8_t view_mode_ = 0;
    uint8_t zoom_hint_ = 0;
    uint8_t padding_pct_ = 12;
    uint16_t options_flags_ = 0;
};

}  // namespace nav

#endif  // TRIP_PATH_NAV_MODEL_H_
