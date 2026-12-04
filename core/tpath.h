// tpath.h — TPATH/1 codec, shared by the firmware and the desktop simulator.
//
// The wire layout lives in include/trip_path_protocol.h; this file only
// provides framing and per-message encode/decode helpers so neither side has
// to touch packed structs by hand.
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_TPATH_H_
#define TRIP_PATH_TPATH_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "trip_path_protocol.h"

namespace tpath {

/// One protocol frame: header fields plus the payload bytes.
struct Frame {
    uint8_t type = 0;
    uint8_t flags = 0;
    uint16_t seq = 0;
    std::vector<uint8_t> payload;

    bool is(uint8_t t) const { return type == t; }
    bool acked() const { return (flags & TPATH_FLAG_ACK_REQUIRED) != 0; }
    void require_ack() { flags |= TPATH_FLAG_ACK_REQUIRED; }
    void set_fragment() { flags |= TPATH_FLAG_FRAGMENT; }
};

// --- framing ---------------------------------------------------------------

/// Encode one frame into `out` (which must have room for TPATH_MAX_FRAME).
/// Returns the number of bytes written, or 0 if the frame does not fit.
size_t encode(const Frame & f, uint8_t * out, size_t cap);

/// Encode one frame and append it to a byte vector.
bool append(const Frame & f, std::vector<uint8_t> & out);

/// Reassembles frames from a byte stream. Feed whatever arrives; `next`
/// pops complete frames.
class FrameReader {
public:
    void feed(const uint8_t * data, size_t len);
    void feed(const std::vector<uint8_t> & data) { feed(data.data(), data.size()); }
    bool next(Frame & out);
    size_t buffered() const { return buf_.size(); }
    void reset() { buf_.clear(); last_error_ = 0; }

    /// The last framing error the reader hit (TPATH_ERR_BAD_VERSION or
    /// TPATH_ERR_BAD_LENGTH), or 0. A malformed header is skipped rather than
    /// waited for, so the link recovers; the transport can report the code.
    uint16_t last_error() const { return last_error_; }
    void clear_error() { last_error_ = 0; }

private:
    std::vector<uint8_t> buf_;
    uint16_t last_error_ = 0;
};

// --- message payloads (plain old data, no packed structs leak out) --------

struct HelloAck {
    uint8_t proto_version = 0;
    uint8_t accepted = 0;
    uint8_t reason = 0;
    uint32_t watch_caps = 0;
    uint16_t att_mtu = 0;
    uint16_t credit_window = 0;
    uint16_t watch_app_version = 0;
    uint16_t free_psram_kb = 0;
};

/// The phone's HELLO payload as the watch receives it.
struct Hello {
    uint8_t proto_version = 0;
    uint8_t phone_caps = 0;
    uint16_t phone_app_version = 0;
    uint32_t watch_caps = 0;
    uint16_t max_frame_bytes = 0;
    std::string name;
};

struct SetView {
    uint8_t mode = 0;
    uint8_t zoom = 0;
    uint8_t padding_pct = 0;
};

struct SetOptions {
    uint16_t flags = 0;
    uint16_t offroute_m = 0;
    uint16_t refresh_s = 0;
};

struct RouteMeta {
    uint32_t route_id = 0;
    uint16_t polyline_len = 0;
    uint16_t point_count = 0;
    uint32_t total_distance_m = 0;
    uint32_t total_duration_s = 0;
    uint16_t step_count = 0;
    int32_t south_e7 = 0;
    int32_t west_e7 = 0;
    int32_t north_e7 = 0;
    int32_t east_e7 = 0;
    uint8_t zoom_hint = 0;
    uint8_t flags = 0;
};

struct Fix {
    int32_t lat_e7 = 0;
    int32_t lon_e7 = 0;
    uint16_t speed_cms = 0;
    uint16_t bearing_deg_x10 = 0;
    uint16_t accuracy_cm = 0;
    uint32_t unix_time = 0;
    uint8_t satellites = 0;
    uint8_t flags = 0;

    bool valid() const { return (flags & TPATH_FIX_VALID) != 0; }
};

struct Step {
    uint16_t step_index = 0;
    uint8_t maneuver = 0;
    uint8_t flags = 0;
    int32_t lat_e7 = 0;
    int32_t lon_e7 = 0;
    std::string text;

    bool has_text() const { return (flags & TPATH_STEP_HAS_TEXT) != 0; }
};

struct Hazard {
    uint8_t kind = 0;
    uint8_t speed_limit_kmh = 0;
    uint16_t distance_m = 0;
    int32_t lat_e7 = 0;
    int32_t lon_e7 = 0;
};

struct BasemapBegin {
    uint32_t map_id = 0;
    uint32_t jpeg_len = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint16_t crc16 = 0;
    uint8_t zoom = 0;
    uint8_t format = 0;
    int32_t south_e7 = 0;
    int32_t west_e7 = 0;
    int32_t north_e7 = 0;
    int32_t east_e7 = 0;
};

struct Ack {
    uint16_t ack_seq = 0;
    uint32_t bitmap = 0;
    std::vector<uint16_t> nack;
};

struct Request {
    uint8_t code = 0;
    uint16_t value = 0;
};

struct UiEvent {
    uint8_t event = 0;
    int16_t x = 0;
    int16_t y = 0;
};

struct StateMsg {
    uint8_t state = 0;
    uint8_t reason = 0;
    uint8_t battery_pct = 0;
    int8_t rssi_dbm = 0;
    uint16_t free_psram_kb = 0;
    uint16_t free_dram_kb = 0;
    uint32_t uptime_s = 0;
};

struct ErrorMsg {
    uint16_t code = 0;
    uint8_t detail = 0;
    std::string text;
};

struct Status {
    uint8_t state = 0;
    uint8_t has_route = 0;
    uint8_t has_basemap = 0;
    uint32_t route_id = 0;
    uint32_t map_id = 0;
    uint16_t route_age_s = 0;
    uint16_t free_psram_kb = 0;
};

// --- builders (phone -> watch) --------------------------------------------

Frame make_hello(uint16_t app_version, uint32_t phone_caps, uint32_t watch_caps,
                 const std::string & name);
Frame make_set_view(uint8_t mode, uint8_t zoom, uint8_t padding_pct);
Frame make_set_options(uint16_t flags, uint16_t offroute_m, uint16_t refresh_s);
Frame make_ping(uint32_t token);
Frame make_route_meta(uint32_t route_id, uint16_t polyline_len, uint16_t point_count,
                      uint32_t distance_m, uint32_t duration_s, uint16_t step_count,
                      int32_t south_e7, int32_t west_e7, int32_t north_e7,
                      int32_t east_e7, uint8_t zoom_hint, uint8_t flags);
Frame make_polyline_chunk(uint16_t index, uint16_t count, const char * data, size_t len);
Frame make_step(uint16_t index, uint8_t maneuver, int32_t lat_e7, int32_t lon_e7,
                const std::string & text);
Frame make_hazard(uint8_t kind, uint8_t speed_limit_kmh, uint16_t distance_m,
                  int32_t lat_e7, int32_t lon_e7);
Frame make_fix(const Fix & fix);
Frame make_basemap_begin(const BasemapBegin & b);
Frame make_basemap_chunk(uint16_t index, uint16_t count, const uint8_t * data, size_t len);
Frame make_basemap_end(uint32_t map_id, uint16_t crc16);

// --- builders (watch -> phone) --------------------------------------------

Frame make_hello_ack(const HelloAck & a);
Frame make_route_ready(uint32_t route_id, uint16_t points, uint16_t decode_ms);
Frame make_basemap_ready(uint32_t map_id, uint16_t decode_ms, bool crc_ok);
Frame make_ack(const Ack & a);
Frame make_credit(uint16_t window);
Frame make_request(uint8_t code, uint16_t value);
Frame make_ui_event(uint8_t event, int16_t x, int16_t y);
Frame make_state(const StateMsg & s);
Frame make_error(uint16_t code, uint8_t detail, const std::string & text);
Frame make_pong(uint32_t token);

/// The STATUS characteristic payload (not a framed message).
std::vector<uint8_t> encode_status(const Status & s);

// --- parsers (watch side) --------------------------------------------------

bool parse_hello(const Frame & f, Hello & out);
bool parse_set_view(const Frame & f, SetView & out);
bool parse_set_options(const Frame & f, SetOptions & out);
bool parse_hello_ack(const Frame & f, HelloAck & out);
bool parse_route_meta(const Frame & f, RouteMeta & out);
bool parse_fix(const Frame & f, Fix & out);
bool parse_step(const Frame & f, Step & out);
bool parse_hazard(const Frame & f, Hazard & out);
bool parse_basemap_begin(const Frame & f, BasemapBegin & out);
bool parse_chunk(const Frame & f, uint16_t & index, uint16_t & count,
                 const uint8_t *& data, size_t & len);
bool parse_ack(const Frame & f, Ack & out);
bool parse_request(const Frame & f, Request & out);
bool parse_ui_event(const Frame & f, UiEvent & out);
bool parse_state(const Frame & f, StateMsg & out);
bool parse_error(const Frame & f, ErrorMsg & out);
bool decode_status(const uint8_t * data, size_t len, Status & out);

/// True when the type code belongs to the watch -> phone range.
inline bool is_watch_to_phone(uint8_t type) { return TPATH_IS_WATCH_TO_PHONE(type); }

}  // namespace tpath

#endif  // TRIP_PATH_TPATH_H_
