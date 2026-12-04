// geo.cpp — portable map geometry.
// SPDX-License-Identifier: MIT
#include "geo.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace geo {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kEarthRadiusM = 6371008.8;
constexpr int32_t kE5ToE7 = 100;  // polyline precision 1e5 -> our 1e7

inline double deg2rad(double d) { return d * kPi / 180.0; }

}  // namespace

// --- encoded polyline ------------------------------------------------------
//
// Google's algorithm: signed deltas scaled by 1e5, emitted as base64 chunks
// of 5 bits, each character offset by 63. The first pair is an absolute
// position (delta from 0); every later pair is a delta from the previous.
//
// See https://developers.google.com/maps/documentation/utilities/polylinealgorithm

bool decode_polyline(const char * text, size_t len, std::vector<PointE7> & out)
{
    out.clear();
    if (text == nullptr || len == 0) {
        return false;
    }

    int64_t lat = 0;
    int64_t lon = 0;
    size_t i = 0;

    while (i < len) {
        int64_t deltas[2];
        for (int axis = 0; axis < 2; ++axis) {
            int64_t value = 0;
            int shift = 0;
            int count = 0;
            bool complete = false;

            while (i < len) {
                const uint8_t c = static_cast<uint8_t>(text[i]);
                if (c < 63 || c > 126) {
                    return false;  // not a valid polyline character
                }
                ++i;
                const uint8_t chunk = static_cast<uint8_t>(c - 63);
                value |= static_cast<int64_t>(chunk & 0x1F) << shift;
                shift += 5;
                ++count;
                if ((chunk & 0x20) == 0) {
                    complete = true;
                    break;
                }
                if (count >= 5) {
                    return false;  // malformed: value longer than 32 bits
                }
            }
            if (!complete) {
                return false;  // truncated value
            }
            // Sign-extend from 32 bits.
            deltas[axis] = (value & 0x1) ? ~(value >> 1) : (value >> 1);
        }

        lat += deltas[0];
        lon += deltas[1];

        PointE7 p;
        p.lat_e7 = static_cast<int32_t>(lat * kE5ToE7);
        p.lon_e7 = static_cast<int32_t>(lon * kE5ToE7);
        out.push_back(p);
    }
    return !out.empty();
}

bool decode_polyline(const std::string & text, std::vector<PointE7> & out)
{
    return decode_polyline(text.data(), text.size(), out);
}

// --- projection ------------------------------------------------------------

double mercator_x(double lon_deg)
{
    return (lon_deg + 180.0) / 360.0;
}

double mercator_y(double lat_deg)
{
    const double lat = std::max(-85.05112878, std::min(85.05112878, lat_deg));
    const double rad = deg2rad(lat);
    return (1.0 - std::log(std::tan(rad) + 1.0 / std::cos(rad)) / kPi) / 2.0;
}

double haversine_m(double lat1, double lon1, double lat2, double lon2)
{
    const double dlat = deg2rad(lat2 - lat1);
    const double dlon = deg2rad(lon2 - lon1);
    const double a = std::sin(dlat / 2) * std::sin(dlat / 2) +
                     std::cos(deg2rad(lat1)) * std::cos(deg2rad(lat2)) *
                         std::sin(dlon / 2) * std::sin(dlon / 2);
    return 2.0 * kEarthRadiusM * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
}

double polyline_length_m(const std::vector<PointE7> & pts)
{
    double total = 0.0;
    for (size_t i = 1; i < pts.size(); ++i) {
        total += haversine_m(pts[i - 1].lat(), pts[i - 1].lon(),
                             pts[i].lat(), pts[i].lon());
    }
    return total;
}

Bounds bounds_of(const std::vector<PointE7> & pts)
{
    Bounds b;
    if (pts.empty()) {
        return b;
    }
    double south = pts[0].lat();
    double north = pts[0].lat();
    double west = pts[0].lon();
    double east = pts[0].lon();
    for (const PointE7 & p : pts) {
        south = std::min(south, p.lat());
        north = std::max(north, p.lat());
        west = std::min(west, p.lon());
        east = std::max(east, p.lon());
    }
    b.south = south;
    b.north = north;
    b.west = west;
    b.east = east;
    b.valid = true;
    return b;
}

Bounds pad_bounds(const Bounds & b, double fraction)
{
    if (!b.valid) {
        return b;
    }
    Bounds p = b;
    const double dlat = (b.north - b.south) * fraction;
    const double dlon = (b.east - b.west) * fraction;
    p.south -= dlat;
    p.north += dlat;
    p.west -= dlon;
    p.east += dlon;
    return p;
}

bool project(const Bounds & bounds, int width, int height,
             double lat, double lon, int * px, int * py)
{
    if (!bounds.valid || width <= 0 || height <= 0) {
        return false;
    }
    const double x0 = mercator_x(bounds.west);
    const double x1 = mercator_x(bounds.east);
    const double y0 = mercator_y(bounds.north);  // north is y = 0
    const double y1 = mercator_y(bounds.south);
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    if (dx <= 0.0 || dy <= 0.0) {
        return false;
    }
    const double u = (mercator_x(lon) - x0) / dx;
    const double v = (mercator_y(lat) - y0) / dy;
    if (u < -0.05 || u > 1.05 || v < -0.05 || v > 1.05) {
        return false;
    }
    if (px) {
        *px = static_cast<int>(std::lround(u * (width - 1)));
    }
    if (py) {
        *py = static_cast<int>(std::lround(v * (height - 1)));
    }
    return true;
}

bool project_e7(const Bounds & bounds, int width, int height,
                const PointE7 & p, int * px, int * py)
{
    return project(bounds, width, height, p.lat(), p.lon(), px, py);
}

// --- snapping --------------------------------------------------------------

double snap_to_polyline_m(const std::vector<PointE7> & pts, const PointE7 & p,
                          PointE7 * snap, double * along_m)
{
    if (pts.empty()) {
        return 0.0;
    }
    if (pts.size() == 1) {
        const double d = haversine_m(pts[0].lat(), pts[0].lon(), p.lat(), p.lon());
        if (snap) {
            *snap = pts[0];
        }
        if (along_m) {
            *along_m = 0.0;
        }
        return d;
    }

    // Work in a local metre plane so the projection is accurate over the
    // short distances a single leg covers.
    const double lat0 = p.lat();
    const double mPerDegLat = kPi * kEarthRadiusM / 180.0;
    const double mPerDegLon = mPerDegLat * std::cos(deg2rad(lat0));

    double best_d2 = 1e300;
    double best_along = 0.0;
    double best_t = 0.0;
    size_t best_seg = 0;
    double acc = 0.0;

    for (size_t i = 1; i < pts.size(); ++i) {
        const double ax = (pts[i - 1].lon() - p.lon()) * mPerDegLon;
        const double ay = (pts[i - 1].lat() - lat0) * mPerDegLat;
        const double bx = (pts[i].lon() - p.lon()) * mPerDegLon;
        const double by = (pts[i].lat() - lat0) * mPerDegLat;
        const double dx = bx - ax;
        const double dy = by - ay;
        const double len2 = dx * dx + dy * dy;

        double t = 0.0;
        if (len2 > 1e-12) {
            t = -(ax * dx + ay * dy) / len2;
            t = std::max(0.0, std::min(1.0, t));
        }
        const double cx = ax + t * dx;
        const double cy = ay + t * dy;
        const double d2 = cx * cx + cy * cy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_along = acc + t * std::sqrt(len2);
            best_t = t;
            best_seg = i - 1;
        }
        acc += std::sqrt(len2);
    }

    if (snap) {
        const PointE7 & a = pts[best_seg];
        const PointE7 & b = pts[best_seg + 1];
        const double lat = a.lat() + (b.lat() - a.lat()) * best_t;
        const double lon = a.lon() + (b.lon() - a.lon()) * best_t;
        snap->lat_e7 = static_cast<int32_t>(std::lround(lat * 1e7));
        snap->lon_e7 = static_cast<int32_t>(std::lround(lon * 1e7));
    }
    if (along_m) {
        *along_m = best_along;
    }
    return std::sqrt(best_d2);
}

double bearing_deg(const PointE7 & a, const PointE7 & b)
{
    const double lat1 = deg2rad(a.lat());
    const double lat2 = deg2rad(b.lat());
    const double dlon = deg2rad(b.lon() - a.lon());
    const double y = std::sin(dlon) * std::cos(lat2);
    const double x = std::cos(lat1) * std::sin(lat2) -
                     std::sin(lat1) * std::cos(lat2) * std::cos(dlon);
    double deg = std::atan2(y, x) * 180.0 / kPi;
    if (deg < 0) {
        deg += 360.0;
    }
    return deg;
}

// --- formatting ------------------------------------------------------------

std::string format_distance_m(double metres)
{
    char buf[32];
    if (metres < 1000.0) {
        std::snprintf(buf, sizeof(buf), "%d m", static_cast<int>(metres + 0.5));
    } else if (metres < 10000.0) {
        std::snprintf(buf, sizeof(buf), "%.1f km", metres / 1000.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%d km", static_cast<int>(metres / 1000.0 + 0.5));
    }
    return std::string(buf);
}

std::string format_duration_s(double seconds)
{
    char buf[32];
    if (seconds < 60.0) {
        std::snprintf(buf, sizeof(buf), "%d s", static_cast<int>(seconds + 0.5));
    } else if (seconds < 3600.0) {
        std::snprintf(buf, sizeof(buf), "%d min", static_cast<int>(seconds / 60.0 + 0.5));
    } else {
        const int total = static_cast<int>(seconds / 60.0 + 0.5);
        std::snprintf(buf, sizeof(buf), "%d h %02d", total / 60, total % 60);
    }
    return std::string(buf);
}

}  // namespace geo
