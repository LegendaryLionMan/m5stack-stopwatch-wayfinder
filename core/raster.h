// raster.h — portable RGB565 drawing primitives.
//
// Shared by the ESP32 firmware (which paints into a PSRAM buffer that LVGL
// then displays) and by the desktop simulator (which paints into its own
// framebuffer). One implementation means the route the simulator shows is
// pixel-for-pixel the route the watch shows.
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_RASTER_H_
#define TRIP_PATH_RASTER_H_

#include <cstddef>
#include <cstdint>

namespace raster {

/// Pack 8-bit RGB into the RGB565 word LVGL expects.
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/// A clipped single pixel.
void put(uint16_t * buf, int w, int h, int x, int y, uint16_t colour);

/// A filled axis-aligned rectangle.
void fill_rect(uint16_t * buf, int w, int h, int x, int y, int rw, int rh,
               uint16_t colour);

/// A filled circle.
void fill_circle(uint16_t * buf, int w, int h, int cx, int cy, int r,
                 uint16_t colour);

/// A filled triangle.
void fill_triangle(uint16_t * buf, int w, int h, int x0, int y0, int x1, int y1,
                   int x2, int y2, uint16_t colour);

/// Draw a bold royal-blue route polyline with crisp white directional corner
/// chevrons on significant bends. `scale` is 1 for ~468px maps, 2 for ~936px.
void draw_route_with_chevrons(uint16_t * buf, int w, int h, const int * xs,
                              const int * ys, size_t count, int scale = 1);

/// A circle outline of the given thickness.
void stroke_circle(uint16_t * buf, int w, int h, int cx, int cy, int r,
                   int thickness, uint16_t colour);

/// A line of the given thickness, drawn as a chain of round caps.
void thick_line(uint16_t * buf, int w, int h, int x0, int y0, int x1, int y1,
                int thickness, uint16_t colour);

/// A 1 px horizontal rule.
void hline(uint16_t * buf, int w, int h, int x0, int x1, int y,
           uint16_t colour);

/// Copy a rectangle from one RGB565 buffer to another, clipping both.
void blit_rect(uint16_t * dst, int dw, int dh, int dx, int dy,
               const uint16_t * src, int sw, int sh, int sx, int sy, int w,
               int h);

}  // namespace raster

#endif  // TRIP_PATH_RASTER_H_
