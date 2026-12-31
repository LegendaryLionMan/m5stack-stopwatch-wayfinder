// nav_model.cpp — the watch-side navigation model.
// SPDX-License-Identifier: MIT
#include "nav_model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace nav {

const char * state_name(State s)
{
    switch (s) {
    case State::Boot: return "BOOT";
    case State::Idle: return "IDLE";
    case State::Connecting: return "CONNECTING";
    case State::Handshake: return "HANDSHAKE";
    case State::RouteReady: return "ROUTE_READY";
    case State::BasemapLoading: return "BASEMAP_LOADING";
    case State::Navigating: return "NAVIGATING";
    case State::Degraded: return "DEGRADED";
    case State::Sleeping: return "SLEEPING";
    case State::Error: return "ERROR";
    }
    return "?";
}

namespace {
constexpr uint32_t kFixStaleMs = 5000;     ///< no fix for 5 s -> degraded
constexpr uint32_t kBasemapStaleMs = 90000; ///< basemap older than 90 s -> degraded
}  // namespace

// --- input -----------------------------------------------------------------

bool Model::on_frame(const tpath::Frame & f)
{
    switch (f.type) {
    case TPATH_MSG_HELLO: {
        tpath::Hello h;
        if (tpath::parse_hello(f, h)) {
            on_hello(h);
            return true;
        }
        return false;
    }
    case TPATH_MSG_SET_VIEW: {
        tpath::SetView v;
        if (tpath::parse_set_view(f, v)) {
            view_mode_ = v.mode;
            zoom_hint_ = v.zoom;
            padding_pct_ = v.padding_pct;
            return true;
        }
        return false;
    }
    case TPATH_MSG_SET_OPTIONS: {
        tpath::SetOptions o;
        if (tpath::parse_set_options(f, o)) {
            options_flags_ = o.flags;
            if (o.offroute_m > 0) {
                offroute_m_ = o.offroute_m;
            }
            refresh_s_ = o.refresh_s;
            return true;
        }
        return false;
    }
    case TPATH_MSG_ROUTE_CLEAR: {
        clear_route();
        return true;
    }
    case TPATH_MSG_ROUTE_META: {
        tpath::RouteMeta m;
        if (tpath::parse_route_meta(f, m)) {
            on_route_meta(m);
            return true;
        }
        return false;
    }
    case TPATH_MSG_POLYLINE_CHUNK: {
        uint16_t idx = 0, cnt = 0;
        const uint8_t * data = nullptr;
        size_t len = 0;
        if (tpath::parse_chunk(f, idx, cnt, data, len)) {
            on_polyline_chunk(idx, cnt, data, len);
            return true;
        }
        return false;
    }
    case TPATH_MSG_STEP: {
        tpath::Step s;
        if (tpath::parse_step(f, s)) {
            on_step(s);
            return true;
        }
        return false;
    }
    case TPATH_MSG_FIX: {
        tpath::Fix x;
        if (tpath::parse_fix(f, x)) {
            on_fix(x);
            return true;
        }
        return false;
    }
    case TPATH_MSG_HAZARD: {
        tpath::Hazard h;
        if (tpath::parse_hazard(f, h)) {
            on_hazard(h);
            return true;
        }
        return false;
    }
    case TPATH_MSG_BASEMAP_BEGIN: {
        tpath::BasemapBegin b;
        if (tpath::parse_basemap_begin(f, b)) {
            on_basemap_begin(b);
            return true;
        }
        return false;
    }
    case TPATH_MSG_BASEMAP_CHUNK: {
        uint16_t idx = 0, cnt = 0;
        const uint8_t * data = nullptr;
        size_t len = 0;
        if (tpath::parse_chunk(f, idx, cnt, data, len)) {
            on_basemap_chunk(idx, cnt, data, len);
            return true;
        }
        return false;
    }
    case TPATH_MSG_BASEMAP_END: {
        if (f.payload.size() >= TPATH_BASEMAP_END_SIZE) {
            uint32_t map_id = 0;
            uint16_t crc = 0;
            std::memcpy(&map_id, f.payload.data(), 4);
            std::memcpy(&crc, f.payload.data() + 4, 2);
            on_basemap_end(map_id, crc);
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

void Model::on_hello(const tpath::Hello & h)
{
    // The watch is the responder of the handshake: HELLO arrives, the watch
    // validates it and answers HELLO_ACK. A version mismatch is fatal, but the
    // phone still gets an answer: the protocol requires HELLO_ACK with
    // accepted=0 and a reason, and staying silent leaves it waiting forever.
    hello_done_ = (h.proto_version == TPATH_PROTO_VERSION);
    ev_hello_ = true;
    if (!hello_done_) {
        state_ = State::Error;
        return;
    }
    state_ = State::Handshake;
    update_state();
}

void Model::clear_route()
{
    route_meta_ = tpath::RouteMeta{};
    route_.clear();
    polyline_text_.clear();
    polyline_received_ = 0;
    polyline_chunk_count_ = 0;
    polyline_chunks_seen_ = 0;
    polyline_seen_.clear();
    route_ready_ = false;
    geometry_only_ = false;
    no_basemap_ = false;
    route_bounds_ = geo::Bounds{};
    display_bounds_ = geo::Bounds{};
    route_length_m_ = 0.0;
    steps_.clear();
    basemap_ = BasemapInfo{};
    basemap_bytes_.clear();
    basemap_received_ = 0;
    basemap_chunk_count_ = 0;
    basemap_chunks_seen_ = 0;
    basemap_seen_.clear();
    basemap_crc_ok_ = false;
    progress_m_ = 0.0;
    off_route_m_ = 0.0;
    hazard_ = tpath::Hazard{};
    state_ = State::RouteReady;
    update_state();
}

void Model::on_route_meta(const tpath::RouteMeta & m){
    route_meta_ = m;
    route_.clear();
    polyline_text_.clear();
    polyline_received_ = 0;
    polyline_chunk_count_ = 0;
    polyline_chunks_seen_ = 0;
    polyline_seen_.clear();
    route_ready_ = false;
    geometry_only_ = (m.flags & TPATH_ROUTE_FLAG_GEOMETRY_ONLY) != 0;
    no_basemap_ = (m.flags & TPATH_ROUTE_FLAG_NO_BASEMAP) != 0;
    route_bounds_ = geo::Bounds{};
    route_bounds_.south = geo::PointE7{m.south_e7, 0}.lat();
    route_bounds_.north = geo::PointE7{m.north_e7, 0}.lat();
    route_bounds_.west = geo::PointE7{0, m.west_e7}.lon();
    route_bounds_.east = geo::PointE7{0, m.east_e7}.lon();
    route_bounds_.valid = true;
    display_bounds_ = geo::pad_bounds(route_bounds_, 0.08);
    state_ = State::RouteReady;
    update_state();
}

void Model::on_polyline_chunk(uint16_t index, uint16_t count,
                              const uint8_t * data, size_t len)
{
    // `count` is the number of chunks the object was split into, so a chunk
    // with an index past it does not belong to this object at all.
    if (count == 0 || index >= count) {
        ev_error_ = TPATH_ERR_BAD_LENGTH;
        return;
    }
    if (polyline_chunk_count_ == 0) {
        polyline_chunk_count_ = count;
        polyline_seen_.assign((static_cast<size_t>(count) + 7u) / 8u, 0);
    } else if (count != polyline_chunk_count_) {
        // A chunk from a different object: this one is still incomplete.
        return;
    }
    const size_t offset = static_cast<size_t>(index) * TPATH_MAX_CHUNK_PAYLOAD;
    if (offset + len > route_meta_.polyline_len) {
        ev_error_ = TPATH_ERR_BAD_LENGTH;
        return;
    }
    if (polyline_text_.size() < offset + len) {
        polyline_text_.resize(offset + len, '\0');
    }
    std::memcpy(&polyline_text_[offset], data, len);

    // A retransmitted chunk must not be counted twice, or a duplicate plus a
    // lost chunk looks complete while the text still has a hole in it.
    const size_t byte = index / 8u;
    const uint8_t mask = static_cast<uint8_t>(1u << (index % 8u));
    if ((polyline_seen_[byte] & mask) != 0) {
        return;
    }
    polyline_seen_[byte] = static_cast<uint8_t>(polyline_seen_[byte] | mask);
    ++polyline_chunks_seen_;
    polyline_received_ += static_cast<uint32_t>(len);

    if (polyline_chunks_seen_ < polyline_chunk_count_) {
        update_state();
        return;
    }
    if (polyline_received_ != route_meta_.polyline_len) {
        // Every chunk index arrived, so nothing more is coming, but the bytes
        // do not add up to the object the phone announced. Say so instead of
        // sitting in ROUTE_READY for ever.
        ev_error_ = TPATH_ERR_BAD_LENGTH;
        update_state();
        return;
    }

    polyline_text_.resize(route_meta_.polyline_len);
    route_.clear();
    const bool decoded = geo::decode_polyline(polyline_text_, route_);
    if (!decoded || route_.size() < 2) {
        // The decoder pushes points before it fails, so a rejected polyline
        // would otherwise leave a truncated route that still reports
        // ROUTE_READY and gets drawn.
        route_.clear();
        route_ready_ = false;
        route_length_m_ = 0.0;
        ev_error_ = TPATH_ERR_POLYLINE;
        update_state();
        return;
    }
    route_length_m_ = geo::polyline_length_m(route_);
    const geo::Bounds b = geo::bounds_of(route_);
    if (b.valid) {
        route_bounds_ = b;
        display_bounds_ = geo::pad_bounds(b, 0.08);
    }
    route_ready_ = true;
    ev_route_ready_ = true;
    recompute_steps();
    recompute_progress();
    update_state();
}

void Model::on_step(const tpath::Step & s)
{
    for (StepInfo & existing : steps_) {
        if (existing.index == s.step_index) {
            existing.maneuver = s.maneuver;
            existing.lat_e7 = s.lat_e7;
            existing.lon_e7 = s.lon_e7;
            existing.text = s.text;
            recompute_steps();
            return;
        }
    }
    StepInfo info;
    info.index = s.step_index;
    info.maneuver = s.maneuver;
    info.lat_e7 = s.lat_e7;
    info.lon_e7 = s.lon_e7;
    info.text = s.text;
    steps_.push_back(info);
    std::sort(steps_.begin(), steps_.end(),
              [](const StepInfo & a, const StepInfo & b) { return a.index < b.index; });
    recompute_steps();
}

void Model::on_fix(const tpath::Fix & f)
{
    fix_data_ = f;
    fix_valid_ = f.valid();
    last_fix_ms_ = now_ms_;
    have_last_fix_ = true;
    recompute_progress();
    update_state();
}

void Model::on_hazard(const tpath::Hazard & h)
{
    // The phone decides; the watch holds the last thing it was told. A frame
    // with kind == TPATH_HAZARD_NONE clears it, so nothing has to time out.
    hazard_ = h;
}

void Model::on_basemap_begin(const tpath::BasemapBegin & b)
{
    basemap_.valid = false;
    basemap_.map_id = b.map_id;
    basemap_.jpeg_len = b.jpeg_len;
    basemap_.width = b.width;
    basemap_.height = b.height;
    basemap_.zoom = b.zoom;
    basemap_.bounds.south = geo::PointE7{b.south_e7, 0}.lat();
    basemap_.bounds.north = geo::PointE7{b.north_e7, 0}.lat();
    basemap_.bounds.west = geo::PointE7{0, b.west_e7}.lon();
    basemap_.bounds.east = geo::PointE7{0, b.east_e7}.lon();
    basemap_.bounds.valid = true;
    basemap_bytes_.clear();
    basemap_bytes_.reserve(b.jpeg_len);
    basemap_received_ = 0;
    basemap_chunk_count_ = 0;
    basemap_chunks_seen_ = 0;
    basemap_seen_.clear();
    basemap_crc_ok_ = false;
    state_ = State::BasemapLoading;
    update_state();
}

void Model::on_basemap_chunk(uint16_t index, uint16_t count,
                             const uint8_t * data, size_t len)
{
    if (count == 0 || index >= count) {
        ev_error_ = TPATH_ERR_BAD_LENGTH;
        return;
    }
    if (basemap_chunk_count_ == 0) {
        basemap_chunk_count_ = count;
        basemap_seen_.assign((static_cast<size_t>(count) + 7u) / 8u, 0);
    } else if (count != basemap_chunk_count_) {
        return;
    }
    const size_t offset = static_cast<size_t>(index) * TPATH_MAX_CHUNK_PAYLOAD;
    if (offset + len > static_cast<size_t>(basemap_.jpeg_len)) {
        ev_error_ = TPATH_ERR_BAD_LENGTH;
        return;
    }
    if (basemap_bytes_.size() < offset + len) {
        basemap_bytes_.resize(offset + len, 0);
    }
    std::memcpy(&basemap_bytes_[offset], data, len);

    // Same rule as the polyline: a retransmission is not new data.
    const size_t byte = index / 8u;
    const uint8_t mask = static_cast<uint8_t>(1u << (index % 8u));
    if ((basemap_seen_[byte] & mask) != 0) {
        return;
    }
    basemap_seen_[byte] = static_cast<uint8_t>(basemap_seen_[byte] | mask);
    ++basemap_chunks_seen_;
    basemap_received_ += static_cast<uint32_t>(len);
}

void Model::on_basemap_end(uint32_t /*map_id*/, uint16_t crc)
{
    // The object is only whole when every chunk index arrived exactly once.
    if (basemap_chunk_count_ == 0 ||
        basemap_chunks_seen_ != basemap_chunk_count_) {
        basemap_crc_ok_ = false;
        ev_error_ = TPATH_ERR_TIMEOUT;
        update_state();
        return;
    }
    basemap_bytes_.resize(basemap_.jpeg_len);
    basemap_crc_ok_ =
        tpath_crc16(basemap_bytes_.data(), basemap_bytes_.size()) == crc;
    // The bytes arrived intact, but they are not a picture yet. The basemap
    // only becomes usable when the transport layer reports that it decoded
    // the JPEG, so the watch never claims to navigate with an empty screen.
    update_state();
}

void Model::on_basemap_decoded(bool ok)
{
    basemap_.valid = ok && basemap_crc_ok_;
    if (basemap_.valid) {
        ev_basemap_ready_ = true;
    }
    update_state();
}

void Model::tick(uint32_t now_ms)
{
    now_ms_ = now_ms;
    update_state();
}

void Model::enter_sleep()
{
    state_ = State::Sleeping;
}

void Model::wake()
{
    state_ = State::Idle;
    update_state();
}

// --- derived ---------------------------------------------------------------

void Model::recompute_progress()
{
    if (!route_ready_ || route_.empty() || !fix_valid_) {
        progress_m_ = 0.0;
        off_route_m_ = 0.0;
        return;
    }
    geo::PointE7 snapped;
    double along = 0.0;
    const geo::PointE7 here{fix_data_.lat_e7, fix_data_.lon_e7};
    off_route_m_ = geo::snap_to_polyline_m(route_, here, &snapped, &along);
    progress_m_ = along;
}

void Model::recompute_steps()
{
    if (!route_ready_ || route_.empty()) {
        return;
    }
    for (StepInfo & s : steps_) {
        geo::PointE7 p{s.lat_e7, s.lon_e7};
        double along = 0.0;
        geo::snap_to_polyline_m(route_, p, nullptr, &along);
        s.along_m = along;
    }
}

void Model::update_state()
{
    if (state_ == State::Error || state_ == State::Sleeping ||
        state_ == State::Boot) {
        return;
    }
    if (!hello_done_) {
        state_ = State::Handshake;
        return;
    }
    if (!route_ready_) {
        state_ = State::RouteReady;
        return;
    }
    // A basemap is expected unless the phone said none would follow; in that
    // case the watch navigates from the route geometry alone.
    if (!basemap_.valid && !no_basemap_) {
        state_ = State::BasemapLoading;
        return;
    }
    // We have a route and (maybe) a basemap. Is the fix good enough to
    // navigate?
    const bool fix_stale =
        !have_last_fix_ || (now_ms_ - last_fix_ms_) > kFixStaleMs;
    if (!fix_valid_ || fix_stale) {
        state_ = State::Degraded;
        return;
    }
    state_ = State::Navigating;
}

bool Model::take_route_ready_event()
{
    const bool v = ev_route_ready_;
    ev_route_ready_ = false;
    return v;
}

bool Model::take_basemap_ready_event()
{
    const bool v = ev_basemap_ready_;
    ev_basemap_ready_ = false;
    return v;
}

bool Model::take_hello_event()
{
    const bool v = ev_hello_;
    ev_hello_ = false;
    return v;
}

uint16_t Model::take_error_event()
{
    const uint16_t v = ev_error_;
    ev_error_ = 0;
    return v;
}

double Model::remaining_m() const
{
    const double r = route_length_m_ - progress_m_;
    return r > 0.0 ? r : 0.0;
}

double Model::eta_s() const
{
    const double rem = remaining_m();
    if (rem <= 0.0) {
        return 0.0;
    }
    if (route_length_m_ > 1.0 && route_meta_.total_duration_s > 0) {
        const double frac = std::max(0.0, std::min(1.0, progress_m_ / route_length_m_));
        return route_meta_.total_duration_s * (1.0 - frac);
    }
    if (fix_data_.speed_cms > 50) {  // faster than 0.5 m/s
        const double speed = static_cast<double>(fix_data_.speed_cms) / 100.0;
        return rem / speed;
    }
    return 0.0;
}

const StepInfo * Model::next_step() const
{
    if (steps_.empty() || !route_ready_) {
        return nullptr;
    }
    // The next maneuver is the first one that is still ahead of us. When we
    // have passed every maneuver, the last one (the arrival) is shown.
    for (const StepInfo & s : steps_) {
        if (s.along_m < 0.0) {
            continue;
        }
        if (s.along_m > progress_m_ + 5.0) {
            return &s;
        }
    }
    return &steps_.back();
}

const StepInfo * Model::following_step() const
{
    const StepInfo * cur = next_step();
    if (!cur || steps_.size() < 2) {
        return nullptr;
    }
    for (size_t i = 0; i + 1 < steps_.size(); ++i) {
        if (&steps_[i] == cur) {
            return &steps_[i + 1];
        }
    }
    return nullptr;
}

double Model::distance_to_next_step_m() const
{
    const StepInfo * s = next_step();
    if (!s || s->along_m < 0.0) {
        return -1.0;
    }
    const double d = s->along_m - progress_m_;
    return d > 0.0 ? d : 0.0;
}

double Model::bearing_to_next_step_deg() const
{
    if (!fix_valid_) {
        return -1.0;
    }
    const StepInfo * s = next_step();
    if (!s) {
        return -1.0;
    }
    const geo::PointE7 dst{s->lat_e7, s->lon_e7};
    return geo::bearing_deg(position(), dst);
}

double Model::bearing_to_destination_deg() const
{
    if (!fix_valid_ || !route_ready_ || route_.empty()) {
        return -1.0;
    }
    return geo::bearing_deg(position(), route_.back());
}

bool Model::off_route(double threshold_m) const
{
    return fix_valid_ && off_route_m_ > threshold_m;
}

uint32_t Model::fix_age_ms(uint32_t now_ms) const
{
    if (!have_last_fix_) {
        return 0xFFFFFFFFu;
    }
    return now_ms - last_fix_ms_;
}

std::string Model::summary() const
{
    char buf[256];
    const StepInfo * s = next_step();
    std::snprintf(buf, sizeof(buf),
                  "%s route=%d fix=%d progress=%dm remaining=%dm offroute=%dm "
                  "next=%s eta=%s",
                  state_name(state_), route_ready_ ? 1 : 0, fix_valid_ ? 1 : 0,
                  static_cast<int>(progress_m_),
                  static_cast<int>(remaining_m()),
                  static_cast<int>(off_route_m_),
                  s ? (s->text.empty() ? "-" : s->text.c_str()) : "-",
                  geo::format_duration_s(eta_s()).c_str());
    return std::string(buf);
}

}  // namespace nav
