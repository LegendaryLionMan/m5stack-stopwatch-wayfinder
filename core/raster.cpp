// raster.cpp — portable RGB565 drawing primitives.
//
// SPDX-License-Identifier: MIT
#include "raster.h"

#include <algorithm>
#include <cstdlib>

namespace raster {

void put(uint16_t * buf, int w, int h, int x, int y, uint16_t colour)
{
    if (buf == nullptr || x < 0 || y < 0 || x >= w || y >= h) {
        return;
    }
    buf[static_cast<size_t>(y) * static_cast<size_t>(w) +
        static_cast<size_t>(x)] = colour;
}

void fill_rect(uint16_t * buf, int w, int h, int x, int y, int rw, int rh,
               uint16_t colour)
{
    if (buf == nullptr) {
        return;
    }
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(w, x + rw);
    const int y1 = std::min(h, y + rh);
    for (int yy = y0; yy < y1; ++yy) {
        uint16_t * row = buf + static_cast<size_t>(yy) * static_cast<size_t>(w);
        for (int xx = x0; xx < x1; ++xx) {
            row[xx] = colour;
        }
    }
}

void fill_circle(uint16_t * buf, int w, int h, int cx, int cy, int r,
                 uint16_t colour)
{
    if (buf == nullptr || r < 0) {
        return;
    }
    const int r2 = r * r;
    for (int y = -r; y <= r; ++y) {
        for (int x = -r; x <= r; ++x) {
            if (x * x + y * y <= r2) {
                put(buf, w, h, cx + x, cy + y, colour);
            }
        }
    }
}

void stroke_circle(uint16_t * buf, int w, int h, int cx, int cy, int r,
                   int thickness, uint16_t colour)
{
    if (buf == nullptr || r <= 0) {
        return;
    }
    const int inner = std::max(0, r - std::max(1, thickness));
    const int outer2 = r * r;
    const int inner2 = inner * inner;
    for (int y = -r; y <= r; ++y) {
        for (int x = -r; x <= r; ++x) {
            const int d2 = x * x + y * y;
            if (d2 <= outer2 && d2 > inner2) {
                put(buf, w, h, cx + x, cy + y, colour);
            }
        }
    }
}

void thick_line(uint16_t * buf, int w, int h, int x0, int y0, int x1, int y1,
                int thickness, uint16_t colour)
{
    if (buf == nullptr) {
        return;
    }
    const int r = std::max(1, thickness / 2);
    const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    if (steps == 0) {
        fill_circle(buf, w, h, x0, y0, r, colour);
        return;
    }
    for (int i = 0; i <= steps; ++i) {
        const int px = x0 + (x1 - x0) * i / steps;
        const int py = y0 + (y1 - y0) * i / steps;
        fill_circle(buf, w, h, px, py, r, colour);
    }
}

void hline(uint16_t * buf, int w, int h, int x0, int x1, int y, uint16_t colour)
{
    if (buf == nullptr) {
        return;
    }
    if (x1 < x0) {
        std::swap(x0, x1);
    }
    for (int x = x0; x <= x1; ++x) {
        put(buf, w, h, x, y, colour);
    }
}

void blit_rect(uint16_t * dst, int dw, int dh, int dx, int dy,
               const uint16_t * src, int sw, int sh, int sx, int sy, int w,
               int h)
{
    if (dst == nullptr || src == nullptr) {
        return;
    }
    for (int y = 0; y < h; ++y) {
        const int ty = dy + y;
        const int sry = sy + y;
        if (ty < 0 || ty >= dh || sry < 0 || sry >= sh) {
            continue;
        }
        for (int x = 0; x < w; ++x) {
            const int tx = dx + x;
            const int srx = sx + x;
            if (tx < 0 || tx >= dw || srx < 0 || srx >= sw) {
                continue;
            }
            dst[static_cast<size_t>(ty) * static_cast<size_t>(dw) +
                static_cast<size_t>(tx)] =
                src[static_cast<size_t>(sry) * static_cast<size_t>(sw) +
                    static_cast<size_t>(srx)];
        }
    }
}

}  // namespace raster
