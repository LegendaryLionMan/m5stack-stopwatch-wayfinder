// core_tests.cpp — unit tests for the portable core.
//
// These cover the parts that are easy to get subtly wrong and impossible to
// eyeball on a watch face: polyline decoding, the projection, route
// snapping, the frame codec and the navigation state machine.
//
//   make -C tests
//
// SPDX-License-Identifier: MIT

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "geo.h"
#include "nav_model.h"
#include "tpath.h"

namespace {

int g_checks = 0;
int g_failures = 0;
const char * g_group = "";

void group(const char * name)
{
    g_group = name;
    std::printf("\n[%s]\n", name);
}

void check(bool ok, const char * what)
{
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("  FAIL %s: %s\n", g_group, what);
    }
}

void check_near(double got, double want, double tol, const char * what)
{
    ++g_checks;
    if (!(std::fabs(got - want) <= tol)) {
        ++g_failures;
        std::printf("  FAIL %s: %s (got %.6f, want %.6f +/- %.6f)\n",
                    g_group, what, got, want, tol);
    }
}

void check_eq(long long got, long long want, const char * what)
{
    ++g_checks;
    if (got != want) {
        ++g_failures;
        std::printf("  FAIL %s: %s (got %lld, want %lld)\n", g_group, what,
                    got, want);
    }
}

void check_str(const std::string & got, const std::string & want,
               const char * what)
{
    ++g_checks;
    if (got != want) {
        ++g_failures;
        std::printf("  FAIL %s: %s (got \"%s\", want \"%s\")\n", g_group, what,
                    got.c_str(), want.c_str());
    }
}

// --- polyline ---------------------------------------------------------------

void test_polyline()
{
    group("polyline");

    // The example from the Google Maps encoded-polyline documentation: it
    // must decode to (38.5, -120.2), (40.7, -120.95), (43.252, -126.453).
    const std::string example = "_p~iF~ps|U_ulLnnqC_mqNvxq`@";
    std::vector<geo::PointE7> pts;
    const bool ok = geo::decode_polyline(example, pts);
    check(ok, "the documented polyline decodes");
    check_eq(static_cast<long long>(pts.size()), 3, "it has three points");
    if (pts.size() == 3) {
        check_near(pts[0].lat(), 38.5, 1e-5, "point 0 latitude");
        check_near(pts[0].lon(), -120.2, 1e-5, "point 0 longitude");
        check_near(pts[1].lat(), 40.7, 1e-5, "point 1 latitude");
        check_near(pts[1].lon(), -120.95, 1e-5, "point 1 longitude");
        check_near(pts[2].lat(), 43.252, 1e-5, "point 2 latitude");
        check_near(pts[2].lon(), -126.453, 1e-5, "point 2 longitude");
    }

    // A truncated polyline (an odd number of delta values) must be refused
    // rather than silently accepted with a missing point.
    std::vector<geo::PointE7> truncated;
    check(!geo::decode_polyline(example + "`", truncated),
          "a truncated polyline is refused");

    // A straight north-south route.
    const std::string north = "_p~iF~dzhVg^?g^?";
    std::vector<geo::PointE7> npts;
    check(geo::decode_polyline(north, npts), "the north-south polyline decodes");
    check_eq(static_cast<long long>(npts.size()), 3, "it has three points");
    if (npts.size() == 3) {
        check_near(npts[0].lat(), 38.500, 1e-5, "north point 0 latitude");
        check_near(npts[1].lat(), 38.505, 1e-5, "north point 1 latitude");
        check_near(npts[2].lat(), 38.510, 1e-5, "north point 2 latitude");
        check_near(npts[0].lon(), -122.200, 1e-5, "north point 0 longitude");
    }

    // Garbage in, nothing out.
    std::vector<geo::PointE7> bad;
    check(!geo::decode_polyline(std::string("not-a-polyline"), bad),
          "a malformed polyline is rejected");
    check(bad.empty(), "a rejected polyline leaves the output empty");
}

// --- geometry ---------------------------------------------------------------

void test_geometry()
{
    group("geometry");

    check_near(geo::mercator_x(-180.0), 0.0, 1e-9, "mercator x at -180");
    check_near(geo::mercator_x(180.0), 1.0, 1e-9, "mercator x at +180");
    check_near(geo::mercator_y(0.0), 0.5, 1e-9, "mercator y at the equator");

    // One degree of latitude is about 111.2 km.
    check_near(geo::haversine_m(0.0, 0.0, 1.0, 0.0), 111195.0, 50.0,
               "one degree of latitude");
    // One degree of longitude at the equator is the same.
    check_near(geo::haversine_m(0.0, 0.0, 0.0, 1.0), 111195.0, 50.0,
               "one degree of longitude at the equator");
    // At 60 degrees north it is about half.
    check_near(geo::haversine_m(60.0, 0.0, 60.0, 1.0), 55597.0, 50.0,
               "one degree of longitude at 60N");

    // Projection: the south-west corner is bottom-left, north-east is
    // top-right.
    geo::Bounds b;
    b.south = 38.0;
    b.west = -123.0;
    b.north = 39.0;
    b.east = -122.0;
    b.valid = true;

    int x = 0, y = 0;
    check(geo::project(b, 468, 468, b.south, b.west, &x, &y),
          "the south-west corner projects");
    check_eq(x, 0, "the south-west corner is at x = 0");
    check_eq(y, 467, "the south-west corner is at the bottom");

    check(geo::project(b, 468, 468, b.north, b.east, &x, &y),
          "the north-east corner projects");
    check_eq(x, 467, "the north-east corner is at the right edge");
    check_eq(y, 0, "the north-east corner is at the top");

    check(!geo::project(b, 468, 468, 50.0, 50.0, &x, &y),
          "a point far outside the bounds does not project");

    // Padding grows the bounds symmetrically.
    const geo::Bounds padded = geo::pad_bounds(b, 0.1);
    check(padded.south < b.south && padded.north > b.north &&
              padded.west < b.west && padded.east > b.east,
          "padding grows every edge");

    // Bearing: due north is 0, due east is 90.
    geo::PointE7 a{385000000, -122200000};
    geo::PointE7 north{386000000, -122200000};
    geo::PointE7 east{385000000, -122100000};
    check_near(geo::bearing_deg(a, north), 0.0, 0.5, "bearing due north");
    check_near(geo::bearing_deg(a, east), 90.0, 0.5, "bearing due east");

    // Formatting.
    check_str(geo::format_distance_m(340.0), "340 m", "distance in metres");
    check_str(geo::format_distance_m(3400.0), "3.4 km", "distance in km");
    check_str(geo::format_distance_m(12000.0), "12 km", "distance in whole km");
    check_str(geo::format_duration_s(45.0), "45 s", "duration in seconds");
    check_str(geo::format_duration_s(720.0), "12 min", "duration in minutes");
    check_str(geo::format_duration_s(3900.0), "1 h 05", "duration in hours");
}

void test_snapping()
{
    group("snapping");

    // A straight north-south route with three points.
    std::vector<geo::PointE7> route;
    route.push_back(geo::PointE7{385000000, -122200000});
    route.push_back(geo::PointE7{385050000, -122200000});
    route.push_back(geo::PointE7{385100000, -122200000});

    // Exactly on the route, half way along the first segment.
    geo::PointE7 on{385025000, -122200000};
    geo::PointE7 snapped;
    double along = -1.0;
    const double d = geo::snap_to_polyline_m(route, on, &snapped, &along);
    check_near(d, 0.0, 1.0, "a point on the route snaps to zero distance");
    check_near(along, 278.0, 5.0, "the along-route distance is half a segment");

    // Beside the route: 100 m east.
    geo::PointE7 beside{385025000, -122190000};
    const double d2 = geo::snap_to_polyline_m(route, beside, &snapped, &along);
    check_near(d2, 100.0, 15.0, "a point 100 m east is 100 m off the route");
    check_near(along, 278.0, 5.0, "the along-route distance is unchanged");

    // Beyond the end of the route.
    geo::PointE7 past{385200000, -122200000};
    const double d3 = geo::snap_to_polyline_m(route, past, &snapped, &along);
    check_near(d3, 1113.0, 20.0, "a point past the end is about 1.1 km away");
    check_near(along, 1113.0, 10.0, "the along-route distance is the route length");

    // An empty route is handled.
    std::vector<geo::PointE7> none;
    check_near(geo::snap_to_polyline_m(none, on, &snapped, &along), 0.0, 1e-9,
               "an empty route snaps to zero");
}

// --- framing ----------------------------------------------------------------

void test_framing()
{
    group("framing");

    tpath::Frame f;
    f.type = TPATH_MSG_PING;
    f.seq = 0x1234;
    f.payload.assign({1, 2, 3, 4});

    uint8_t buf[TPATH_MAX_FRAME];
    const size_t n = tpath::encode(f, buf, sizeof(buf));
    check_eq(static_cast<long long>(n), 8 + 4, "the encoded frame length");
    check_eq(buf[0], TPATH_MAGIC, "the magic byte");
    check_eq(buf[1], TPATH_PROTO_VERSION, "the version byte");
    check_eq(buf[2], TPATH_MSG_PING, "the type byte");
    check_eq(tpath_get_u16le(buf + 4), 0x1234, "the sequence number");
    check_eq(tpath_get_u16le(buf + 6), 4, "the payload length");

    // Feed the frame one byte at a time: the reader must not produce a frame
    // until the last byte arrives.
    tpath::FrameReader reader;
    tpath::Frame out;
    for (size_t i = 0; i + 1 < n; ++i) {
        reader.feed(buf + i, 1);
        check(!reader.next(out), "no frame is emitted before the last byte");
    }
    reader.feed(buf + n - 1, 1);
    check(reader.next(out), "the frame is emitted once complete");
    check_eq(out.type, TPATH_MSG_PING, "the reassembled type");
    check_eq(out.seq, 0x1234, "the reassembled sequence");
    check_eq(static_cast<long long>(out.payload.size()), 4, "the payload size");
    check(out.payload[0] == 1 && out.payload[3] == 4, "the payload bytes");

    // A payload that is too long for one frame is refused.
    tpath::Frame big;
    big.type = TPATH_MSG_POLYLINE_CHUNK;
    big.payload.assign(TPATH_MAX_PAYLOAD + 1, 0);
    check_eq(static_cast<long long>(tpath::encode(big, buf, sizeof(buf))), 0,
             "an oversized frame does not encode");

    // A corrupt magic byte resynchronises the stream instead of hanging.
    tpath::FrameReader bad;
    const uint8_t junk[3] = {0x00, 0x11, 0x22};
    bad.feed(junk, sizeof(junk));
    check(!bad.next(out), "junk produces no frame");

    // A header with the wrong version is skipped rather than waited for.
    tpath::FrameReader badver;
    uint8_t wrong[TPATH_FRAME_HEADER_SIZE] = {0};
    wrong[0] = TPATH_MAGIC;
    wrong[1] = static_cast<uint8_t>(TPATH_PROTO_VERSION + 1);
    badver.feed(wrong, sizeof(wrong));
    check(!badver.next(out), "a wrong version produces no frame");
    check_eq(badver.last_error(), TPATH_ERR_BAD_VERSION,
             "the reader reports the version error");
    check_eq(static_cast<long long>(badver.buffered()), 0,
             "the bad header is dropped, not buffered");

    // A length beyond the maximum used to make the reader wait for 64 KB and
    // grow its buffer without bound, wedging the link.
    tpath::FrameReader badlen;
    uint8_t huge[TPATH_FRAME_HEADER_SIZE] = {0};
    huge[0] = TPATH_MAGIC;
    huge[1] = TPATH_PROTO_VERSION;
    huge[6] = 0xFF;
    huge[7] = 0xFF;
    badlen.feed(huge, sizeof(huge));
    check(!badlen.next(out), "an oversized length produces no frame");
    check_eq(badlen.last_error(), TPATH_ERR_BAD_LENGTH,
             "the reader reports the length error");
    check_eq(static_cast<long long>(badlen.buffered()), 0,
             "nothing is buffered for a rejected header");

    // Junk in front of a good frame is skipped in a single call, not one byte
    // per notification.
    tpath::FrameReader mixed;
    mixed.feed(junk, sizeof(junk));
    mixed.feed(buf, n);
    check(mixed.next(out), "a frame behind junk is recovered in one call");
    check_eq(out.type, TPATH_MSG_PING, "and it is the right frame");
}

// --- CRC --------------------------------------------------------------------

void test_crc()
{
    group("crc");
    const char * check_string = "123456789";
    const uint16_t crc = tpath_crc16(reinterpret_cast<const uint8_t *>(check_string),
                                     9);
    check_eq(crc, 0x29B1, "the CRC-16/CCITT-FALSE check value");
    check_eq(tpath_crc16(nullptr, 0), 0xFFFF, "the CRC of nothing is the seed");
}

// --- message payloads -------------------------------------------------------

void test_messages()
{
    group("messages");

    // HELLO -> parse.
    tpath::Frame hello = tpath::make_hello(0x0102, 0x0F, 0x1F, "TrailPhone");
    tpath::Hello h;
    check(tpath::parse_hello(hello, h), "HELLO parses");
    check_eq(h.proto_version, TPATH_PROTO_VERSION, "the protocol version");
    check_eq(h.phone_caps, 0x0F, "the phone capabilities");
    check_eq(h.phone_app_version, 0x0102, "the phone app version");
    check_eq(h.watch_caps, 0x1F, "the watch capabilities");
    check_eq(h.max_frame_bytes, TPATH_MAX_FRAME, "the maximum frame size");
    check_str(h.name, "TrailPhone", "the device name");
    check_eq(static_cast<long long>(hello.payload.size()),
             TPATH_HELLO_FIXED_SIZE + 10, "the HELLO payload size");

    // ROUTE_META -> parse.
    tpath::Frame meta = tpath::make_route_meta(0x2A2A2A2A, 32, 12, 772, 165, 4,
                                               385000000, -122200000, 385200000,
                                               -122000000, 15,
                                               TPATH_ROUTE_FLAG_HAS_STEPS);
    tpath::RouteMeta m;
    check(tpath::parse_route_meta(meta, m), "ROUTE_META parses");
    check_eq(m.route_id, 0x2A2A2A2A, "the route id");
    check_eq(m.polyline_len, 32, "the polyline length");
    check_eq(m.point_count, 12, "the point count");
    check_eq(m.total_distance_m, 772, "the total distance");
    check_eq(m.total_duration_s, 165, "the total duration");
    check_eq(m.step_count, 4, "the step count");
    check_eq(m.south_e7, 385000000, "the southern bound");
    check_eq(m.east_e7, -122000000, "the eastern bound");
    check_eq(m.zoom_hint, 15, "the zoom hint");
    check_eq(m.flags, TPATH_ROUTE_FLAG_HAS_STEPS, "the route flags");

    // STEP -> parse.
    tpath::Frame step = tpath::make_step(3, TPATH_MAN_TURN_LEFT, 385000000,
                                          -122200000, "Turn left");
    tpath::Step s;
    check(tpath::parse_step(step, s), "STEP parses");
    check_eq(s.step_index, 3, "the step index");
    check_eq(s.maneuver, TPATH_MAN_TURN_LEFT, "the manoeuvre");
    check_eq(s.lat_e7, 385000000, "the manoeuvre latitude");
    check(s.has_text(), "the text flag");
    check_str(s.text, "Turn left", "the instruction text");

    // HAZARD -> parse.
    tpath::Frame hz = tpath::make_hazard(TPATH_HAZARD_SPEED_CAMERA, 50, 250,
                                         385000000, -122200000);
    tpath::Hazard hazard;
    check(tpath::parse_hazard(hz, hazard), "HAZARD parses");
    check_eq(hazard.kind, TPATH_HAZARD_SPEED_CAMERA, "the hazard kind");
    check_eq(hazard.speed_limit_kmh, 50, "the speed limit");
    check_eq(hazard.distance_m, 250, "the distance to the hazard");
    check_eq(hazard.lat_e7, 385000000, "the hazard latitude");
    check_eq(hazard.lon_e7, -122200000, "the hazard longitude");
    check_eq(hz.payload.size(), TPATH_HAZARD_SIZE, "the hazard payload size");

    // A truncated payload must be refused, not read past the end.
    tpath::Frame short_hz = hz;
    short_hz.payload.resize(4);
    check(!tpath::parse_hazard(short_hz, hazard), "a short HAZARD is refused");

    // FIX -> parse.
    tpath::Fix fix;
    fix.lat_e7 = 385000420;
    fix.lon_e7 = -122200150;
    fix.speed_cms = 1125;
    fix.bearing_deg_x10 = 2730;
    fix.accuracy_cm = 850;
    fix.unix_time = 1796112000;
    fix.flags = TPATH_FIX_VALID | TPATH_FIX_HAS_BEARING;
    tpath::Frame fixf = tpath::make_fix(fix);
    tpath::Fix parsed_fix;
    check(tpath::parse_fix(fixf, parsed_fix), "FIX parses");
    check(parsed_fix.valid(), "the fix is valid");
    check_eq(parsed_fix.speed_cms, 1125, "the speed");
    check_eq(parsed_fix.bearing_deg_x10, 2730, "the bearing");
    check_eq(parsed_fix.unix_time, 1796112000u, "the timestamp");

    // BASEMAP_BEGIN -> parse.
    tpath::BasemapBegin bb;
    bb.map_id = 0xBEEF;
    bb.jpeg_len = 31246;
    bb.width = 468;
    bb.height = 468;
    bb.crc16 = 0x1234;
    bb.zoom = 15;
    bb.format = TPATH_BASEMAP_FORMAT_JPEG;
    bb.south_e7 = 385000000;
    bb.west_e7 = -122200000;
    bb.north_e7 = 385200000;
    bb.east_e7 = -122000000;
    tpath::Frame bbf = tpath::make_basemap_begin(bb);
    tpath::BasemapBegin pb;
    check(tpath::parse_basemap_begin(bbf, pb), "BASEMAP_BEGIN parses");
    check_eq(pb.map_id, 0xBEEF, "the map id");
    check_eq(pb.jpeg_len, 31246, "the JPEG length");
    check_eq(pb.crc16, 0x1234, "the CRC");
    check_eq(pb.format, TPATH_BASEMAP_FORMAT_JPEG, "the format");
    check_eq(pb.north_e7, 385200000, "the northern bound");

    // ACK -> parse.
    tpath::Ack ack;
    ack.ack_seq = 21;
    ack.bitmap = 0x05;
    tpath::Frame ackf = tpath::make_ack(ack);
    tpath::Ack pa;
    check(tpath::parse_ack(ackf, pa), "ACK parses");
    check_eq(pa.ack_seq, 21, "the acknowledged sequence");
    check_eq(pa.bitmap, 0x05, "the reorder bitmap");

    // STATE -> parse.
    tpath::StateMsg st;
    st.state = TPATH_STATE_NAVIGATING;
    st.battery_pct = 87;
    st.rssi_dbm = -61;
    st.free_psram_kb = 5216;
    st.free_dram_kb = 168;
    st.uptime_s = 3725;
    tpath::Frame stf = tpath::make_state(st);
    tpath::StateMsg pst;
    check(tpath::parse_state(stf, pst), "STATE parses");
    check_eq(pst.state, TPATH_STATE_NAVIGATING, "the state");
    check_eq(pst.rssi_dbm, -61, "the RSSI");
    check_eq(pst.uptime_s, 3725u, "the uptime");

    // REQUEST -> parse.
    tpath::Frame reqf = tpath::make_request(TPATH_REQ_REROUTE, 0);
    tpath::Request req;
    check(tpath::parse_request(reqf, req), "REQUEST parses");
    check_eq(req.code, TPATH_REQ_REROUTE, "the request code");

    // UI_EVENT -> parse.
    tpath::Frame uif = tpath::make_ui_event(TPATH_UI_TAP, 234, 120);
    tpath::UiEvent ui;
    check(tpath::parse_ui_event(uif, ui), "UI_EVENT parses");
    check_eq(ui.event, TPATH_UI_TAP, "the event code");
    check_eq(ui.x, 234, "the touch x");
    check_eq(ui.y, 120, "the touch y");

    // ERROR -> parse.
    tpath::Frame errf = tpath::make_error(TPATH_ERR_CRC, 0, "bad crc");
    tpath::ErrorMsg err;
    check(tpath::parse_error(errf, err), "ERROR parses");
    check_eq(err.code, TPATH_ERR_CRC, "the error code");
    check_str(err.text, "bad crc", "the error text");

    // A frame of the wrong type is refused.
    check(!tpath::parse_fix(hello, parsed_fix), "a FIX parse rejects a HELLO");

    // STATUS is an unframed payload.
    tpath::Status stat;
    stat.state = TPATH_STATE_NAVIGATING;
    stat.has_route = 1;
    stat.has_basemap = 1;
    stat.route_id = 0x2A2A2A2A;
    stat.map_id = 0xBEEF;
    stat.route_age_s = 42;
    stat.free_psram_kb = 5216;
    const std::vector<uint8_t> encoded = tpath::encode_status(stat);
    check_eq(static_cast<long long>(encoded.size()), TPATH_STATUS_SIZE,
             "the STATUS payload size");
    tpath::Status decoded;
    check(tpath::decode_status(encoded.data(), encoded.size(), decoded),
          "STATUS decodes");
    check_eq(decoded.route_id, 0x2A2A2A2A, "the STATUS route id");
    check_eq(decoded.route_age_s, 42, "the STATUS route age");
}

// --- navigation model -------------------------------------------------------

/// A short route used by the model tests: due north for ~500 m, then east.
const char * kTestPolyline = "_p~iF~dzhVg^?g^?";

void test_nav_model()
{
    group("nav model");

    nav::Model model;

    // The handshake: the watch answers HELLO.
    tpath::Frame hello = tpath::make_hello(0x0102, 0x0F, 0x1F, "Phone");
    model.on_frame(hello);
    check(model.take_hello_event(), "the handshake raises an event");
    check(!model.take_hello_event(), "the event is raised only once");

    // A route.
    tpath::Frame meta = tpath::make_route_meta(1, static_cast<uint16_t>(
                                           std::strlen(kTestPolyline)),
                                               2, 700, 90, 1,
                                               385000000, -122200000, 385050000,
                                               -122200000, 15,
                                               TPATH_ROUTE_FLAG_HAS_STEPS |
                                                   TPATH_ROUTE_FLAG_GEOMETRY_ONLY);
    model.on_frame(meta);
    tpath::Frame chunk = tpath::make_polyline_chunk(0, 1, kTestPolyline,
                                                    std::strlen(kTestPolyline));
    model.on_frame(chunk);
    check(model.has_route(), "the route is ready");
    check(model.take_route_ready_event(), "the route raises an event");
    check(model.route_is_geometry_only(), "the route is geometry only");

    // A manoeuvre at the far end.
    tpath::Frame step = tpath::make_step(0, TPATH_MAN_ARRIVE, 385050000,
                                          -122200000, "Arrive");
    model.on_frame(step);

    // A fix at the start of the route.
    tpath::Fix fix;
    fix.lat_e7 = 385000000;
    fix.lon_e7 = -122200000;
    fix.speed_cms = 1000;
    fix.bearing_deg_x10 = 0;
    fix.flags = TPATH_FIX_VALID;
    model.on_frame(tpath::make_fix(fix));
    model.tick(1000);
    check(model.has_fix(), "the fix is accepted");
    check_near(model.progress_m(), 0.0, 5.0, "progress starts at zero");
    check_near(model.remaining_m(), model.route_length_m(), 5.0,
               "the remaining distance is the route length");

    // A fix further along the route.
    fix.lat_e7 = 385025000;
    model.on_frame(tpath::make_fix(fix));
    model.tick(2000);
    check(model.progress_m() > 200.0, "progress advanced");
    check(model.remaining_m() < model.route_length_m(),
          "the remaining distance shrank");

    // The next manoeuvre is the arrival, which is still ahead.
    const nav::StepInfo * next = model.next_step();
    check(next != nullptr, "there is a next manoeuvre");
    if (next) {
        check_eq(next->maneuver, TPATH_MAN_ARRIVE, "the manoeuvre is the arrival");
        check(model.distance_to_next_step_m() > 0.0, "it is ahead of us");
    }

    // Without a basemap the watch waits for one.
    check(model.state() == nav::State::BasemapLoading,
          "the watch waits for the basemap");

    // A basemap with a good CRC moves the watch on.
    const std::vector<uint8_t> jpeg(64, 0x42);
    tpath::BasemapBegin bb;
    bb.map_id = 7;
    bb.jpeg_len = static_cast<uint32_t>(jpeg.size());
    bb.width = 468;
    bb.height = 468;
    bb.crc16 = tpath_crc16(jpeg.data(), jpeg.size());
    bb.format = TPATH_BASEMAP_FORMAT_JPEG;
    bb.south_e7 = 385000000;
    bb.west_e7 = -122200000;
    bb.north_e7 = 385050000;
    bb.east_e7 = -122200000;
    model.on_frame(tpath::make_basemap_begin(bb));
    model.on_frame(tpath::make_basemap_chunk(0, 1, jpeg.data(), jpeg.size()));
    model.on_frame(tpath::make_basemap_end(7, bb.crc16));
    model.tick(3000);
    // The bytes passed the CRC, but they are not a picture yet: the watch
    // must not claim to be navigating until the JPEG has been decoded.
    check(!model.take_basemap_ready_event(),
          "a CRC-clean basemap raises no event before the decode");
    check(model.state() == nav::State::BasemapLoading,
          "the watch still waits for the basemap to be decoded");
    model.on_basemap_decoded(true);
    check(model.take_basemap_ready_event(), "the decoded basemap raises an event");
    check(model.state() == nav::State::Navigating, "the watch is navigating");

    // A stale fix degrades the watch: the route and the basemap are still
    // good, but the position is too old to trust.
    model.tick(100000);
    check(model.state() == nav::State::Degraded, "a stale fix degrades the watch");
    model.tick(100001);
    check(model.fix_age_ms(100001) > 5000, "the fix age grows");

    // A corrupt basemap is refused, and the watch stops trusting it.
    model.on_frame(tpath::make_basemap_begin(bb));
    model.on_frame(tpath::make_basemap_chunk(0, 1, jpeg.data(), jpeg.size()));
    model.on_frame(tpath::make_basemap_end(7, 0x0000));
    model.on_basemap_decoded(true);
    model.tick(100002);
    check(!model.take_basemap_ready_event(), "a corrupt basemap raises no event");
    check(!model.basemap().valid, "a corrupt basemap is not accepted");

    // A basemap that decodes badly leaves the watch without a map: it must
    // not report a basemap it never drew.
    model.on_frame(tpath::make_basemap_begin(bb));
    model.on_frame(tpath::make_basemap_chunk(0, 1, jpeg.data(), jpeg.size()));
    model.on_frame(tpath::make_basemap_end(7, bb.crc16));
    model.on_basemap_decoded(false);
    model.tick(100003);
    check(!model.take_basemap_ready_event(), "a failed decode raises no event");
    check(!model.basemap().valid, "a failed decode leaves no basemap");
    check(model.state() == nav::State::BasemapLoading,
          "the watch waits for a basemap it can actually draw");

    // ROUTE_CLEAR drops everything.
    model.on_frame(tpath::Frame());  // an empty frame type is ignored
    tpath::Frame clear;
    clear.type = TPATH_MSG_ROUTE_CLEAR;
    model.on_frame(clear);
    check(!model.has_route(), "ROUTE_CLEAR drops the route");

    // A hazard ahead, then cleared. The phone owns the decision, the watch
    // only holds it and shows it.
    model.on_frame(tpath::make_hazard(TPATH_HAZARD_SPEED_CAMERA, 50, 250,
                                      385050000, -122200000));
    check_eq(model.hazard().kind, TPATH_HAZARD_SPEED_CAMERA,
             "the model holds the hazard");
    check_eq(model.hazard().distance_m, 250, "the model holds the hazard distance");
    check_eq(model.hazard().speed_limit_kmh, 50, "the model holds the speed limit");
    model.on_frame(tpath::make_hazard(TPATH_HAZARD_NONE, 0, 0, 0, 0));
    check_eq(model.hazard().kind, TPATH_HAZARD_NONE,
             "a NONE frame clears the hazard");
    model.on_frame(tpath::make_hazard(TPATH_HAZARD_SPEED_CAMERA, 50, 250,
                                      385050000, -122200000));
    model.clear_route();
    check_eq(model.hazard().kind, TPATH_HAZARD_NONE,
             "clearing the route clears the hazard");
}

void test_nav_model_no_basemap()
{
    group("nav model without a basemap");

    nav::Model model;
    model.on_frame(tpath::make_hello(1, 0x0F, 0x1F, "Phone"));
    model.take_hello_event();

    tpath::Frame meta = tpath::make_route_meta(
        1, static_cast<uint16_t>(std::strlen(kTestPolyline)), 2, 700, 90, 0,
        385000000, -122200000, 385050000, -122200000, 15,
        TPATH_ROUTE_FLAG_GEOMETRY_ONLY | TPATH_ROUTE_FLAG_NO_BASEMAP);
    model.on_frame(meta);
    model.on_frame(tpath::make_polyline_chunk(0, 1, kTestPolyline,
                                               std::strlen(kTestPolyline)));
    check(model.has_route(), "the route is ready");
    check(model.route_without_basemap(), "the route says no basemap");

    tpath::Fix fix;
    fix.lat_e7 = 385000000;
    fix.lon_e7 = -122200000;
    fix.flags = TPATH_FIX_VALID;
    model.on_frame(tpath::make_fix(fix));
    model.tick(1000);
    check(model.state() == nav::State::Navigating,
          "the watch navigates without waiting for a basemap");
}

/// A route that arrives damaged must not be reported as ready.
///
/// These are the cases the old accounting got wrong: a retransmitted chunk
/// was counted twice, so a duplicate plus a lost chunk looked complete, and
/// the polyline decoder's failure was discarded so a truncated route still
/// raised ROUTE_READY.
void test_nav_model_damaged_route()
{
    group("nav model with a damaged route");

    // A duplicate chunk plus a missing one must not complete the object.
    {
        nav::Model model;
        model.on_frame(tpath::make_hello(1, 0x0F, 0x1F, "Phone"));
        model.take_hello_event();

        // Two chunks are announced, but only chunk 0 ever arrives — twice.
        const std::string text = std::string(kTestPolyline) + kTestPolyline;
        tpath::Frame meta = tpath::make_route_meta(
            1, static_cast<uint16_t>(text.size()), 4, 700, 90, 0,
            385000000, -122200000, 385050000, -122200000, 15,
            TPATH_ROUTE_FLAG_GEOMETRY_ONLY);
        model.on_frame(meta);

        const std::string first = text.substr(0, TPATH_MAX_CHUNK_PAYLOAD > 0
                                                     ? std::min<size_t>(
                                                           text.size(), 20)
                                                     : 20);
        model.on_frame(tpath::make_polyline_chunk(0, 2, first.data(),
                                                  first.size()));
        model.on_frame(tpath::make_polyline_chunk(0, 2, first.data(),
                                                  first.size()));
        check(!model.has_route(),
              "a duplicated chunk does not complete the route");
        check(!model.take_route_ready_event(),
              "and it raises no ROUTE_READY");
    }

    // A chunk index past the announced count is refused outright.
    {
        nav::Model model;
        model.on_frame(tpath::make_hello(1, 0x0F, 0x1F, "Phone"));
        model.take_hello_event();
        tpath::Frame meta = tpath::make_route_meta(
            1, static_cast<uint16_t>(std::strlen(kTestPolyline)), 2, 700, 90, 0,
            385000000, -122200000, 385050000, -122200000, 15,
            TPATH_ROUTE_FLAG_GEOMETRY_ONLY);
        model.on_frame(meta);
        model.on_frame(tpath::make_polyline_chunk(7, 1, kTestPolyline,
                                                  std::strlen(kTestPolyline)));
        check(!model.has_route(), "an out-of-range chunk index is refused");
        check_eq(model.take_error_event(), TPATH_ERR_BAD_LENGTH,
                 "and it raises a length error");
    }

    // A polyline that will not decode must not leave a truncated route behind.
    {
        nav::Model model;
        model.on_frame(tpath::make_hello(1, 0x0F, 0x1F, "Phone"));
        model.take_hello_event();

        const std::string bad = "not-a-polyline";
        tpath::Frame meta = tpath::make_route_meta(
            1, static_cast<uint16_t>(bad.size()), 2, 700, 90, 0,
            385000000, -122200000, 385050000, -122200000, 15,
            TPATH_ROUTE_FLAG_GEOMETRY_ONLY);
        model.on_frame(meta);
        model.on_frame(tpath::make_polyline_chunk(0, 1, bad.data(), bad.size()));

        check(!model.has_route(), "an undecodable polyline is not a route");
        check(!model.take_route_ready_event(),
              "and it raises no ROUTE_READY");
        check_eq(static_cast<long long>(model.route().size()), 0,
                 "no truncated geometry is left behind");
        check_eq(model.take_error_event(), TPATH_ERR_POLYLINE,
                 "it raises a polyline error");
    }

    // A refused handshake still raises the event, so the watch can answer
    // with accepted=0 instead of leaving the phone waiting.
    {
        nav::Model model;
        tpath::Frame hello = tpath::make_hello(1, 0x0F, 0x1F, "Phone");
        hello.payload[0] = static_cast<uint8_t>(TPATH_PROTO_VERSION + 1);
        model.on_frame(hello);
        check(model.take_hello_event(),
              "a bad version still raises the handshake event");
        check(!model.hello_accepted(), "the handshake is not accepted");
        check(model.state() == nav::State::Error, "the model goes to Error");
    }
}

void test_nav_model_lookahead_and_bearings()
{
    nav::Model model;
    model.on_frame(tpath::make_hello(1, 0x0F, 0x1F, "Phone"));
    model.take_hello_event();

    check(model.following_step() == nullptr, "no following step without route");
    check(model.bearing_to_next_step_deg() < 0.0, "no next bearing without fix");
    check(model.bearing_to_destination_deg() < 0.0, "no dest bearing without fix");

    const std::string poly = kTestPolyline;
    tpath::Frame meta = tpath::make_route_meta(
        2, static_cast<uint16_t>(poly.size()), 3, 2000, 180, 2,
        384900000, -1202000000, 432600000, -1202000000, 15,
        TPATH_ROUTE_FLAG_GEOMETRY_ONLY | TPATH_ROUTE_FLAG_NO_BASEMAP);
    model.on_frame(meta);
    model.on_frame(tpath::make_polyline_chunk(0, 1, poly.data(), poly.size()));
    model.take_route_ready_event();

    std::vector<geo::PointE7> pts;
    geo::decode_polyline(poly, pts);
    check(pts.size() >= 2, "decoded test polyline has >= 2 points");

    model.on_frame(tpath::make_step(0, TPATH_MAN_TURN_LEFT, pts[1].lat_e7, pts[1].lon_e7, "First turn"));
    model.on_frame(tpath::make_step(1, TPATH_MAN_TURN_RIGHT, pts.back().lat_e7, pts.back().lon_e7, "Second turn"));

    tpath::Fix fix;
    fix.lat_e7 = pts.front().lat_e7;
    fix.lon_e7 = pts.front().lon_e7;
    fix.speed_cms = 1000;
    fix.bearing_deg_x10 = 0;
    fix.accuracy_cm = 500;
    fix.unix_time = 1700000000;
    fix.satellites = 8;
    fix.flags = TPATH_FIX_VALID | TPATH_FIX_HAS_BEARING;
    model.on_frame(tpath::make_fix(fix));

    const nav::StepInfo * next = model.next_step();
    const nav::StepInfo * then = model.following_step();
    check(next != nullptr && next->index == 0, "next_step is step 0");
    check(then != nullptr && then->index == 1, "following_step is step 1");
    check(model.bearing_to_next_step_deg() >= 0.0 && model.bearing_to_next_step_deg() < 360.0,
          "bearing_to_next_step_deg is valid");
    check(model.bearing_to_destination_deg() >= 0.0 && model.bearing_to_destination_deg() < 360.0,
          "bearing_to_destination_deg is valid");

    // ETA prefers route_meta_.total_duration_s proportionally even at low GPS speed.
    fix.speed_cms = 100;  // 1 m/s (e.g. walking / jitter)
    model.on_frame(tpath::make_fix(fix));
    check_near(model.eta_s(), 180.0, 2.0,
               "eta_s preserves route total_duration_s at low speed");

    // Falls back to rem / speed when total_duration_s == 0.
    tpath::Frame meta_nodur = tpath::make_route_meta(
        3, static_cast<uint16_t>(poly.size()), 3, 2000, 0, 0,
        384900000, -1202000000, 432600000, -1202000000, 15,
        TPATH_ROUTE_FLAG_GEOMETRY_ONLY | TPATH_ROUTE_FLAG_NO_BASEMAP);
    model.on_frame(meta_nodur);
    model.on_frame(tpath::make_polyline_chunk(0, 1, poly.data(), poly.size()));
    model.take_route_ready_event();
    fix.speed_cms = 1000;  // 10 m/s
    model.on_frame(tpath::make_fix(fix));
    check_near(model.eta_s(), model.route_length_m() / 10.0, 2.0,
               "eta_s falls back to remaining / speed when duration is 0");
}

}  // namespace

int main()
{
    std::printf("TPATH core tests\n");
    test_polyline();
    test_geometry();
    test_snapping();
    test_framing();
    test_crc();
    test_messages();
    test_nav_model();
    test_nav_model_no_basemap();
    test_nav_model_damaged_route();
    test_nav_model_lookahead_and_bearings();

    std::printf("\n%d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
