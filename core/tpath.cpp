// tpath.cpp — TPATH/1 codec.
// SPDX-License-Identifier: MIT
#include "tpath.h"

#include <cstring>

// The wire format is little-endian and this codec moves the packed structs
// with memcpy, so the host has to be little-endian too. Both targets (ESP32-S3
// and x86-64) are, but say so at compile time instead of assuming it.
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__,
              "TPATH/1 is little-endian on the wire; this codec memcpy's the "
              "packed structs and therefore needs a little-endian host.");
#endif

namespace tpath {
namespace {

template <typename T>
void put_pod(std::vector<uint8_t> & v, const T & pod)
{
    const uint8_t * p = reinterpret_cast<const uint8_t *>(&pod);
    v.insert(v.end(), p, p + sizeof(T));
}

template <typename T>
bool get_pod(const std::vector<uint8_t> & v, size_t offset, T & out)
{
    if (offset + sizeof(T) > v.size()) {
        return false;
    }
    std::memcpy(&out, v.data() + offset, sizeof(T));
    return true;
}

}  // namespace

// --- framing ---------------------------------------------------------------

size_t encode(const Frame & f, uint8_t * out, size_t cap)
{
    if (f.payload.size() > TPATH_MAX_PAYLOAD) {
        return 0;
    }
    // The caller states how much room `out` has, so honour it: checking only
    // the header size let a short buffer overflow on the payload memcpy.
    if (cap < TPATH_FRAME_HEADER_SIZE + f.payload.size()) {
        return 0;
    }
    tpath_header_t h;
    h.magic = TPATH_MAGIC;
    h.version = TPATH_PROTO_VERSION;
    h.type = f.type;
    h.flags = f.flags;
    h.seq = f.seq;
    h.length = static_cast<uint16_t>(f.payload.size());

    uint8_t * p = out;
    std::memcpy(p, &h, sizeof(h));
    p += sizeof(h);
    if (!f.payload.empty()) {
        std::memcpy(p, f.payload.data(), f.payload.size());
    }
    return sizeof(h) + f.payload.size();
}

bool append(const Frame & f, std::vector<uint8_t> & out)
{
    uint8_t buf[TPATH_MAX_FRAME];
    const size_t n = encode(f, buf, sizeof(buf));
    if (n == 0) {
        return false;
    }
    out.insert(out.end(), buf, buf + n);
    return true;
}

void FrameReader::feed(const uint8_t * data, size_t len)
{
    if (data && len) {
        buf_.insert(buf_.end(), data, data + len);
    }
}

bool FrameReader::next(Frame & out)
{
    for (;;) {
        // Drop everything before the next plausible header. A link that lost a
        // frame leaves junk behind, and skipping it in one pass costs far less
        // than one byte per notification.
        size_t start = 0;
        while (start < buf_.size() && buf_[start] != TPATH_MAGIC) {
            ++start;
        }
        if (start > 0) {
            buf_.erase(buf_.begin(),
                       buf_.begin() + static_cast<std::ptrdiff_t>(start));
        }
        if (buf_.size() < TPATH_FRAME_HEADER_SIZE) {
            return false;
        }

        tpath_header_t h;
        std::memcpy(&h, buf_.data(), sizeof(h));

        // A header that cannot be ours is not worth waiting for. Without these
        // two checks a corrupt length made the reader wait for up to 64 KB and
        // grow its buffer without bound, wedging the link for good.
        if (h.version != TPATH_PROTO_VERSION) {
            last_error_ = TPATH_ERR_BAD_VERSION;
            buf_.erase(buf_.begin());
            continue;
        }
        if (h.length > TPATH_MAX_PAYLOAD) {
            last_error_ = TPATH_ERR_BAD_LENGTH;
            buf_.erase(buf_.begin());
            continue;
        }

        const size_t total = TPATH_FRAME_HEADER_SIZE + h.length;
        if (buf_.size() < total) {
            return false;
        }
        out.type = h.type;
        out.flags = h.flags;
        out.seq = h.seq;
        out.payload.assign(buf_.begin() + TPATH_FRAME_HEADER_SIZE,
                           buf_.begin() + total);
        buf_.erase(buf_.begin(), buf_.begin() + total);
        return true;
    }
}

// --- builders --------------------------------------------------------------

Frame make_hello(uint16_t app_version, uint32_t phone_caps, uint32_t watch_caps,
                 const std::string & name)
{
    Frame f;
    f.type = TPATH_MSG_HELLO;
    f.require_ack();
    tpath_hello_t h{};
    h.proto_version = TPATH_PROTO_VERSION;
    h.phone_caps = static_cast<uint8_t>(phone_caps);
    h.phone_app_version = app_version;
    h.watch_caps = watch_caps;
    h.max_frame_bytes = TPATH_MAX_FRAME;
    h.name_len = static_cast<uint8_t>(name.size() > 63 ? 63 : name.size());
    put_pod(f.payload, h);
    f.payload.insert(f.payload.end(), name.begin(),
                     name.begin() + h.name_len);
    return f;
}

Frame make_set_view(uint8_t mode, uint8_t zoom, uint8_t padding_pct)
{
    Frame f;
    f.type = TPATH_MSG_SET_VIEW;
    tpath_set_view_t v{};
    v.mode = mode;
    v.zoom = zoom;
    v.padding_pct = padding_pct;
    put_pod(f.payload, v);
    return f;
}

Frame make_set_options(uint16_t flags, uint16_t offroute_m, uint16_t refresh_s)
{
    Frame f;
    f.type = TPATH_MSG_SET_OPTIONS;
    tpath_set_options_t o{};
    o.flags = flags;
    o.offroute_m = offroute_m;
    o.refresh_s = refresh_s;
    put_pod(f.payload, o);
    return f;
}

Frame make_ping(uint32_t token)
{
    Frame f;
    f.type = TPATH_MSG_PING;
    f.require_ack();
    tpath_ping_t p{token};
    put_pod(f.payload, p);
    return f;
}

Frame make_route_meta(uint32_t route_id, uint16_t polyline_len, uint16_t point_count,
                      uint32_t distance_m, uint32_t duration_s, uint16_t step_count,
                      int32_t south_e7, int32_t west_e7, int32_t north_e7,
                      int32_t east_e7, uint8_t zoom_hint, uint8_t flags)
{
    Frame f;
    f.type = TPATH_MSG_ROUTE_META;
    f.require_ack();
    f.set_fragment();
    tpath_route_meta_t m{};
    m.route_id = route_id;
    m.polyline_len = polyline_len;
    m.point_count = point_count;
    m.total_distance_m = distance_m;
    m.total_duration_s = duration_s;
    m.step_count = step_count;
    m.south_e7 = south_e7;
    m.west_e7 = west_e7;
    m.north_e7 = north_e7;
    m.east_e7 = east_e7;
    m.zoom_hint = zoom_hint;
    m.flags = flags;
    put_pod(f.payload, m);
    return f;
}

Frame make_polyline_chunk(uint16_t index, uint16_t count, const char * data, size_t len)
{
    Frame f;
    f.type = TPATH_MSG_POLYLINE_CHUNK;
    f.set_fragment();
    tpath_chunk_hdr_t h{index, count};
    put_pod(f.payload, h);
    if (data && len) {
        const size_t n = len > TPATH_MAX_CHUNK_PAYLOAD ? TPATH_MAX_CHUNK_PAYLOAD : len;
        f.payload.insert(f.payload.end(), data, data + n);
    }
    return f;
}

Frame make_step(uint16_t index, uint8_t maneuver, int32_t lat_e7, int32_t lon_e7,
                const std::string & text)
{
    Frame f;
    f.type = TPATH_MSG_STEP;
    tpath_step_t s{};
    s.step_index = index;
    s.maneuver = maneuver;
    s.flags = text.empty() ? 0u : static_cast<uint8_t>(TPATH_STEP_HAS_TEXT);
    s.lat_e7 = lat_e7;
    s.lon_e7 = lon_e7;
    s.text_len = static_cast<uint8_t>(text.size() > TPATH_MAX_TEXT ? TPATH_MAX_TEXT
                                                                    : text.size());
    put_pod(f.payload, s);
    f.payload.insert(f.payload.end(), text.begin(), text.begin() + s.text_len);
    return f;
}

Frame make_hazard(uint8_t kind, uint8_t speed_limit_kmh, uint16_t distance_m,
                  int32_t lat_e7, int32_t lon_e7)
{
    Frame f;
    f.type = TPATH_MSG_HAZARD;
    tpath_hazard_t h{};
    h.kind = kind;
    h.speed_limit_kmh = speed_limit_kmh;
    h.distance_m = distance_m;
    h.lat_e7 = lat_e7;
    h.lon_e7 = lon_e7;
    put_pod(f.payload, h);
    return f;
}

Frame make_fix(const Fix & fix)
{
    Frame f;
    f.type = TPATH_MSG_FIX;
    tpath_fix_t x{};
    x.lat_e7 = fix.lat_e7;
    x.lon_e7 = fix.lon_e7;
    x.speed_cms = fix.speed_cms;
    x.bearing_deg_x10 = fix.bearing_deg_x10;
    x.accuracy_cm = fix.accuracy_cm;
    x.unix_time = fix.unix_time;
    x.satellites = fix.satellites;
    x.flags = fix.flags;
    put_pod(f.payload, x);
    return f;
}

Frame make_basemap_begin(const BasemapBegin & b)
{
    Frame f;
    f.type = TPATH_MSG_BASEMAP_BEGIN;
    f.require_ack();
    f.set_fragment();
    tpath_basemap_begin_t x{};
    x.map_id = b.map_id;
    x.jpeg_len = b.jpeg_len;
    x.width = b.width;
    x.height = b.height;
    x.crc16 = b.crc16;
    x.zoom = b.zoom;
    x.format = b.format;
    x.south_e7 = b.south_e7;
    x.west_e7 = b.west_e7;
    x.north_e7 = b.north_e7;
    x.east_e7 = b.east_e7;
    put_pod(f.payload, x);
    return f;
}

Frame make_basemap_chunk(uint16_t index, uint16_t count, const uint8_t * data, size_t len)
{
    Frame f;
    f.type = TPATH_MSG_BASEMAP_CHUNK;
    f.set_fragment();
    tpath_chunk_hdr_t h{index, count};
    put_pod(f.payload, h);
    if (data && len) {
        const size_t n = len > TPATH_MAX_CHUNK_PAYLOAD ? TPATH_MAX_CHUNK_PAYLOAD : len;
        f.payload.insert(f.payload.end(), data, data + n);
    }
    return f;
}

Frame make_basemap_end(uint32_t map_id, uint16_t crc16)
{
    Frame f;
    f.type = TPATH_MSG_BASEMAP_END;
    tpath_basemap_end_t e{map_id, crc16};
    put_pod(f.payload, e);
    return f;
}

Frame make_hello_ack(const HelloAck & a)
{
    Frame f;
    f.type = TPATH_MSG_HELLO_ACK;
    tpath_hello_ack_t h{};
    h.proto_version = a.proto_version;
    h.accepted = a.accepted;
    h.reason = a.reason;
    h.watch_caps = a.watch_caps;
    h.att_mtu = a.att_mtu;
    h.credit_window = a.credit_window;
    h.watch_app_version = a.watch_app_version;
    h.free_psram_kb = a.free_psram_kb;
    put_pod(f.payload, h);
    return f;
}

Frame make_route_ready(uint32_t route_id, uint16_t points, uint16_t decode_ms)
{
    Frame f;
    f.type = TPATH_MSG_ROUTE_READY;
    tpath_route_ready_t r{route_id, points, decode_ms};
    put_pod(f.payload, r);
    return f;
}

Frame make_basemap_ready(uint32_t map_id, uint16_t decode_ms, bool crc_ok)
{
    Frame f;
    f.type = TPATH_MSG_BASEMAP_READY;
    tpath_basemap_ready_t b{map_id, decode_ms, static_cast<uint8_t>(crc_ok ? 1 : 0), 0};
    put_pod(f.payload, b);
    return f;
}

Frame make_ack(const Ack & a)
{
    Frame f;
    f.type = TPATH_MSG_ACK;
    tpath_ack_t h{};
    h.ack_seq = a.ack_seq;
    h.bitmap = a.bitmap;
    h.nack_count = static_cast<uint8_t>(a.nack.size() > 255 ? 255 : a.nack.size());
    put_pod(f.payload, h);
    for (uint16_t s : a.nack) {
        put_pod(f.payload, s);
    }
    return f;
}

Frame make_credit(uint16_t window)
{
    Frame f;
    f.type = TPATH_MSG_CREDIT;
    tpath_credit_t c{window};
    put_pod(f.payload, c);
    return f;
}

Frame make_request(uint8_t code, uint16_t value)
{
    Frame f;
    f.type = TPATH_MSG_REQUEST;
    tpath_request_t r{code, value};
    put_pod(f.payload, r);
    return f;
}

Frame make_ui_event(uint8_t event, int16_t x, int16_t y)
{
    Frame f;
    f.type = TPATH_MSG_UI_EVENT;
    tpath_ui_event_payload_t e{event, x, y};
    put_pod(f.payload, e);
    return f;
}

Frame make_state(const StateMsg & s)
{
    Frame f;
    f.type = TPATH_MSG_STATE;
    tpath_state_payload_t x{};
    x.state = s.state;
    x.reason = s.reason;
    x.battery_pct = s.battery_pct;
    x.rssi_dbm = s.rssi_dbm;
    x.free_psram_kb = s.free_psram_kb;
    x.free_dram_kb = s.free_dram_kb;
    x.uptime_s = s.uptime_s;
    put_pod(f.payload, x);
    return f;
}

Frame make_error(uint16_t code, uint8_t detail, const std::string & text)
{
    Frame f;
    f.type = TPATH_MSG_ERROR;
    tpath_error_t e{};
    e.code = code;
    e.detail = detail;
    e.text_len = static_cast<uint8_t>(text.size() > TPATH_MAX_TEXT ? TPATH_MAX_TEXT
                                                                   : text.size());
    put_pod(f.payload, e);
    f.payload.insert(f.payload.end(), text.begin(), text.begin() + e.text_len);
    return f;
}

Frame make_pong(uint32_t token)
{
    Frame f;
    f.type = TPATH_MSG_PONG;
    tpath_ping_t p{token};
    put_pod(f.payload, p);
    return f;
}

std::vector<uint8_t> encode_status(const Status & s)
{
    std::vector<uint8_t> v;
    tpath_status_t x{};
    x.state = s.state;
    x.has_route = s.has_route;
    x.has_basemap = s.has_basemap;
    x.route_id = s.route_id;
    x.map_id = s.map_id;
    x.route_age_s = s.route_age_s;
    x.free_psram_kb = s.free_psram_kb;
    put_pod(v, x);
    return v;
}

// --- parsers ---------------------------------------------------------------

bool parse_hello(const Frame & f, Hello & out)
{
    if (f.type != TPATH_MSG_HELLO) {
        return false;
    }
    tpath_hello_t h{};
    if (!get_pod(f.payload, 0, h)) {
        return false;
    }
    out.proto_version = h.proto_version;
    out.phone_caps = h.phone_caps;
    out.phone_app_version = h.phone_app_version;
    out.watch_caps = h.watch_caps;
    out.max_frame_bytes = h.max_frame_bytes;
    // The name is the tail of the payload; the declared length is trusted
    // only as far as the bytes actually present.
    const size_t fixed = sizeof(tpath_hello_t);
    size_t name_len = h.name_len;
    if (fixed + name_len > f.payload.size()) {
        name_len = f.payload.size() - fixed;
    }
    out.name.assign(reinterpret_cast<const char *>(f.payload.data()) + fixed,
                    name_len);
    return true;
}

bool parse_set_view(const Frame & f, SetView & out)
{
    if (f.type != TPATH_MSG_SET_VIEW) {
        return false;
    }
    tpath_set_view_t v{};
    if (!get_pod(f.payload, 0, v)) {
        return false;
    }
    out.mode = v.mode;
    out.zoom = v.zoom;
    out.padding_pct = v.padding_pct;
    return true;
}

bool parse_set_options(const Frame & f, SetOptions & out)
{
    if (f.type != TPATH_MSG_SET_OPTIONS) {
        return false;
    }
    tpath_set_options_t o{};
    if (!get_pod(f.payload, 0, o)) {
        return false;
    }
    out.flags = o.flags;
    out.offroute_m = o.offroute_m;
    out.refresh_s = o.refresh_s;
    return true;
}

bool parse_hello_ack(const Frame & f, HelloAck & out)
{
    if (f.type != TPATH_MSG_HELLO_ACK) {
        return false;
    }
    tpath_hello_ack_t h{};
    if (!get_pod(f.payload, 0, h)) {
        return false;
    }
    out.proto_version = h.proto_version;
    out.accepted = h.accepted;
    out.reason = h.reason;
    out.watch_caps = h.watch_caps;
    out.att_mtu = h.att_mtu;
    out.credit_window = h.credit_window;
    out.watch_app_version = h.watch_app_version;
    out.free_psram_kb = h.free_psram_kb;
    return true;
}

bool parse_route_meta(const Frame & f, RouteMeta & out)
{
    if (f.type != TPATH_MSG_ROUTE_META) {
        return false;
    }
    tpath_route_meta_t m{};
    if (!get_pod(f.payload, 0, m)) {
        return false;
    }
    out.route_id = m.route_id;
    out.polyline_len = m.polyline_len;
    out.point_count = m.point_count;
    out.total_distance_m = m.total_distance_m;
    out.total_duration_s = m.total_duration_s;
    out.step_count = m.step_count;
    out.south_e7 = m.south_e7;
    out.west_e7 = m.west_e7;
    out.north_e7 = m.north_e7;
    out.east_e7 = m.east_e7;
    out.zoom_hint = m.zoom_hint;
    out.flags = m.flags;
    return true;
}

bool parse_fix(const Frame & f, Fix & out)
{
    if (f.type != TPATH_MSG_FIX) {
        return false;
    }
    tpath_fix_t x{};
    if (!get_pod(f.payload, 0, x)) {
        return false;
    }
    out.lat_e7 = x.lat_e7;
    out.lon_e7 = x.lon_e7;
    out.speed_cms = x.speed_cms;
    out.bearing_deg_x10 = x.bearing_deg_x10;
    out.accuracy_cm = x.accuracy_cm;
    out.unix_time = x.unix_time;
    out.satellites = x.satellites;
    out.flags = x.flags;
    return true;
}

bool parse_step(const Frame & f, Step & out)
{
    if (f.type != TPATH_MSG_STEP) {
        return false;
    }
    tpath_step_t s{};
    if (!get_pod(f.payload, 0, s)) {
        return false;
    }
    out.step_index = s.step_index;
    out.maneuver = s.maneuver;
    out.flags = s.flags;
    out.lat_e7 = s.lat_e7;
    out.lon_e7 = s.lon_e7;
    const size_t n = s.text_len;
    if (TPATH_STEP_FIXED_SIZE + n > f.payload.size()) {
        return false;
    }
    out.text.assign(reinterpret_cast<const char *>(f.payload.data()) +
                        TPATH_STEP_FIXED_SIZE,
                    n);
    return true;
}

bool parse_hazard(const Frame & f, Hazard & out)
{
    if (f.type != TPATH_MSG_HAZARD) {
        return false;
    }
    tpath_hazard_t h{};
    if (!get_pod(f.payload, 0, h)) {
        return false;
    }
    out.kind = h.kind;
    out.speed_limit_kmh = h.speed_limit_kmh;
    out.distance_m = h.distance_m;
    out.lat_e7 = h.lat_e7;
    out.lon_e7 = h.lon_e7;
    return true;
}

bool parse_basemap_begin(const Frame & f, BasemapBegin & out)
{
    if (f.type != TPATH_MSG_BASEMAP_BEGIN) {
        return false;
    }
    tpath_basemap_begin_t b{};
    if (!get_pod(f.payload, 0, b)) {
        return false;
    }
    out.map_id = b.map_id;
    out.jpeg_len = b.jpeg_len;
    out.width = b.width;
    out.height = b.height;
    out.crc16 = b.crc16;
    out.zoom = b.zoom;
    out.format = b.format;
    out.south_e7 = b.south_e7;
    out.west_e7 = b.west_e7;
    out.north_e7 = b.north_e7;
    out.east_e7 = b.east_e7;
    return true;
}

bool parse_chunk(const Frame & f, uint16_t & index, uint16_t & count,
                 const uint8_t *& data, size_t & len)
{
    if (f.type != TPATH_MSG_POLYLINE_CHUNK && f.type != TPATH_MSG_BASEMAP_CHUNK) {
        return false;
    }
    tpath_chunk_hdr_t h{};
    if (!get_pod(f.payload, 0, h)) {
        return false;
    }
    index = h.chunk_index;
    count = h.chunk_count;
    data = f.payload.data() + TPATH_CHUNK_HDR_SIZE;
    len = f.payload.size() - TPATH_CHUNK_HDR_SIZE;
    return true;
}

bool parse_ack(const Frame & f, Ack & out)
{
    if (f.type != TPATH_MSG_ACK) {
        return false;
    }
    tpath_ack_t h{};
    if (!get_pod(f.payload, 0, h)) {
        return false;
    }
    out.ack_seq = h.ack_seq;
    out.bitmap = h.bitmap;
    out.nack.clear();
    size_t off = TPATH_ACK_FIXED_SIZE;
    for (uint8_t i = 0; i < h.nack_count; ++i) {
        uint16_t s = 0;
        if (!get_pod(f.payload, off, s)) {
            break;
        }
        out.nack.push_back(s);
        off += sizeof(s);
    }
    return true;
}

bool parse_request(const Frame & f, Request & out)
{
    if (f.type != TPATH_MSG_REQUEST) {
        return false;
    }
    tpath_request_t r{};
    if (!get_pod(f.payload, 0, r)) {
        return false;
    }
    out.code = r.code;
    out.value = r.value;
    return true;
}

bool parse_ui_event(const Frame & f, UiEvent & out)
{
    if (f.type != TPATH_MSG_UI_EVENT) {
        return false;
    }
    tpath_ui_event_payload_t e{};
    if (!get_pod(f.payload, 0, e)) {
        return false;
    }
    out.event = e.event;
    out.x = e.x;
    out.y = e.y;
    return true;
}

bool parse_state(const Frame & f, StateMsg & out)
{
    if (f.type != TPATH_MSG_STATE) {
        return false;
    }
    tpath_state_payload_t s{};
    if (!get_pod(f.payload, 0, s)) {
        return false;
    }
    out.state = s.state;
    out.reason = s.reason;
    out.battery_pct = s.battery_pct;
    out.rssi_dbm = s.rssi_dbm;
    out.free_psram_kb = s.free_psram_kb;
    out.free_dram_kb = s.free_dram_kb;
    out.uptime_s = s.uptime_s;
    return true;
}

bool parse_error(const Frame & f, ErrorMsg & out)
{
    if (f.type != TPATH_MSG_ERROR) {
        return false;
    }
    tpath_error_t e{};
    if (!get_pod(f.payload, 0, e)) {
        return false;
    }
    out.code = e.code;
    out.detail = e.detail;
    if (TPATH_ERROR_FIXED_SIZE + e.text_len > f.payload.size()) {
        return false;
    }
    out.text.assign(reinterpret_cast<const char *>(f.payload.data()) +
                        TPATH_ERROR_FIXED_SIZE,
                    e.text_len);
    return true;
}

bool decode_status(const uint8_t * data, size_t len, Status & out)
{
    if (!data || len < TPATH_STATUS_SIZE) {
        return false;
    }
    tpath_status_t s{};
    std::memcpy(&s, data, sizeof(s));
    out.state = s.state;
    out.has_route = s.has_route;
    out.has_basemap = s.has_basemap;
    out.route_id = s.route_id;
    out.map_id = s.map_id;
    out.route_age_s = s.route_age_s;
    out.free_psram_kb = s.free_psram_kb;
    return true;
}

}  // namespace tpath
