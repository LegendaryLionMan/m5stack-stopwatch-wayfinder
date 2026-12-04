// geo.h — portable map geometry, no Arduino, no LVGL, no I/O.
//
// Compiles identically for the ESP32-S3 firmware and for the desktop
// simulator, so the maths that places the marker on the screen is the same
// code in both places.
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_GEO_H_
#define TRIP_PATH_GEO_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace geo {

/// A WGS84 coordinate in E7 fixed point (degrees x 1e7).
struct PointE7 {
    int32_t lat_e7 = 0;
    int32_t lon_e7 = 0;

    double lat() const { return static_cast<double>(lat_e7) / 1e7; }
    double lon() const { return static_cast<double>(lon_e7) / 1e7; }
    bool operator==(const PointE7 & o) const {
        return lat_e7 == o.lat_e7 && lon_e7 == o.lon_e7;
    }
};

/// Geographic rectangle, degrees. west/east may span the antimeridian.
struct Bounds {
    double south = 0.0;
    double west = 0.0;
    double north = 0.0;
    double east = 0.0;
    bool valid = false;
};

/// Decode Google's encoded polyline (precision 1e5, ASCII) into E7 points.
/// Returns false on malformed input; `out` is cleared first.
bool decode_polyline(const char * text, size_t len, std::vector<PointE7> & out);

/// Decode a std::string encoded polyline.
bool decode_polyline(const std::string & text, std::vector<PointE7> & out);

/// Web Mercator, normalised to [0,1] over the whole world.
double mercator_x(double lon_deg);
double mercator_y(double lat_deg);

/// Great-circle distance in metres.
double haversine_m(double lat1, double lon1, double lat2, double lon2);

/// Total length of a polyline in metres.
double polyline_length_m(const std::vector<PointE7> & pts);

/// Bounding box of a polyline, in degrees.
Bounds bounds_of(const std::vector<PointE7> & pts);

/// Expand bounds by a fractional margin on every side (0.1 == +10%).
Bounds pad_bounds(const Bounds & b, double fraction);

/// Project a coordinate into a pixel inside an image that covers `bounds`.
/// Returns false when the point falls outside the image.
bool project(const Bounds & bounds, int width, int height,
             double lat, double lon, int * px, int * py);

/// Project an E7 coordinate into a pixel. Convenience wrapper.
bool project_e7(const Bounds & bounds, int width, int height,
                const PointE7 & p, int * px, int * py);

/// Snap a coordinate onto the nearest point of a polyline.
/// Returns the distance to that point in metres. When `snap` is non-null it
/// receives the snapped coordinate. `along_m` receives the distance from the
/// start of the polyline to the snapped point.
double snap_to_polyline_m(const std::vector<PointE7> & pts, const PointE7 & p,
                          PointE7 * snap, double * along_m);

/// Initial bearing from a to b, in degrees clockwise from north (0..360).
double bearing_deg(const PointE7 & a, const PointE7 & b);

/// Format a distance for the HUD: "340 m", "3.4 km", "12 km".
std::string format_distance_m(double metres);

/// Format a duration for the HUD: "45 s", "12 min", "1 h 05".
std::string format_duration_s(double seconds);

}  // namespace geo

#endif  // TRIP_PATH_GEO_H_
