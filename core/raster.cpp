// raster.cpp — portable RGB565 drawing primitives.
//
// SPDX-License-Identifier: MIT
#include "raster.h"

#include <algorithm>
#include <cmath>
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

void fill_triangle(uint16_t * buf, int w, int h, int x0, int y0, int x1, int y1,
                   int x2, int y2, uint16_t colour)
{
    if (buf == nullptr) {
        return;
    }
    const int min_x = std::max(0, std::min({x0, x1, x2}));
    const int max_x = std::min(w - 1, std::max({x0, x1, x2}));
    const int min_y = std::max(0, std::min({y0, y1, y2}));
    const int max_y = std::min(h - 1, std::max({y0, y1, y2}));
    auto edge = [](int ax, int ay, int bx, int by, int px, int py) -> int64_t {
        return static_cast<int64_t>(px - ax) * (by - ay) -
               static_cast<int64_t>(py - ay) * (bx - ax);
    };
    const int64_t area = edge(x0, y0, x1, y1, x2, y2);
    if (area == 0) {
        return;
    }
    const bool ccw = area > 0;
    for (int y = min_y; y <= max_y; ++y) {
        uint16_t * row = buf + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = min_x; x <= max_x; ++x) {
            const int64_t e0 = edge(x0, y0, x1, y1, x, y);
            const int64_t e1 = edge(x1, y1, x2, y2, x, y);
            const int64_t e2 = edge(x2, y2, x0, y0, x, y);
            if (ccw ? (e0 >= 0 && e1 >= 0 && e2 >= 0)
                    : (e0 <= 0 && e1 <= 0 && e2 <= 0)) {
                row[x] = colour;
            }
        }
    }
}

void draw_route_with_chevrons(uint16_t * buf, int w, int h, const int * xs,
                              const int * ys, size_t count, int scale)
{
    if (buf == nullptr || xs == nullptr || ys == nullptr || count < 2) {
        return;
    }
    const int s = std::max(1, scale);
    const uint16_t casing = rgb565(0x13, 0x41, 0xB8);  // deep royal blue
    const uint16_t core = rgb565(0x1D, 0x63, 0xED);    // bold royal blue
    const uint16_t chevron_white = 0xFFFF;
    const int casing_w = 9 * s + 2;
    const int core_w = 7 * s + 1;

    // Pass 1: casing across all segments so corners join cleanly.
    for (size_t i = 1; i < count; ++i) {
        thick_line(buf, w, h, xs[i - 1], ys[i - 1], xs[i], ys[i], casing_w,
                   casing);
    }
    // Pass 2: vibrant royal-blue core across all segments.
    for (size_t i = 1; i < count; ++i) {
        thick_line(buf, w, h, xs[i - 1], ys[i - 1], xs[i], ys[i], core_w, core);
    }

    // Pass 3: crisp white directional corner arrows centered on the true
    // sharpest vertex of each bend (local minimum of dot(in, out)).
    const double min_vec_len = 8.0 * s;
    const double min_spacing = 52.0 * s;
    const double cos_thresh = std::cos(35.0 * 3.14159265358979 / 180.0);
    const double shaft_back = 10.0 * s;
    const double shaft_fwd = 9.0 * s;
    const double head_len = 6.5 * s;
    const double head_half_w = 4.2 * s;
    const int shaft_w = 2 * s + 1;

    auto unit_vecs = [&](size_t idx, double * ux_in, double * uy_in,
                         double * ux_out, double * uy_out, double * dot_out) -> bool {
        // Immediate incoming segment length >= min_vec_len
        double in_dx = 0.0, in_dy = 0.0;
        for (size_t j = idx; j > 0; --j) {
            in_dx = static_cast<double>(xs[idx] - xs[j - 1]);
            in_dy = static_cast<double>(ys[idx] - ys[j - 1]);
            if (std::hypot(in_dx, in_dy) >= min_vec_len) {
                break;
            }
        }
        double out_dx = 0.0, out_dy = 0.0;
        for (size_t j = idx + 1; j < count; ++j) {
            out_dx = static_cast<double>(xs[j] - xs[idx]);
            out_dy = static_cast<double>(ys[j] - ys[idx]);
            if (std::hypot(out_dx, out_dy) >= min_vec_len) {
                break;
            }
        }
        const double in_len = std::hypot(in_dx, in_dy);
        const double out_len = std::hypot(out_dx, out_dy);
        if (in_len < min_vec_len || out_len < min_vec_len) {
            return false;
        }
        *ux_in = in_dx / in_len;
        *uy_in = in_dy / in_len;
        *ux_out = out_dx / out_len;
        *uy_out = out_dy / out_len;
        *dot_out = (*ux_in) * (*ux_out) + (*uy_in) * (*uy_out);
        return true;
    };

    auto draw_corner = [&](int cx, int cy, double ux_in, double uy_in,
                           double ux_out, double uy_out) {
        const int bx = cx - static_cast<int>(std::lround(ux_in * shaft_back));
        const int by = cy - static_cast<int>(std::lround(uy_in * shaft_back));
        const int fx = cx + static_cast<int>(std::lround(ux_out * shaft_fwd));
        const int fy = cy + static_cast<int>(std::lround(uy_out * shaft_fwd));
        thick_line(buf, w, h, bx, by, cx, cy, shaft_w, chevron_white);
        thick_line(buf, w, h, cx, cy, fx, fy, shaft_w, chevron_white);

        const double tip_x = fx + ux_out * head_len;
        const double tip_y = fy + uy_out * head_len;
        const double base_x = fx - ux_out * (1.5 * s);
        const double base_y = fy - uy_out * (1.5 * s);
        const double nx = -uy_out;
        const double ny = ux_out;
        fill_triangle(buf, w, h, static_cast<int>(std::lround(tip_x)),
                      static_cast<int>(std::lround(tip_y)),
                      static_cast<int>(std::lround(base_x + nx * head_half_w)),
                      static_cast<int>(std::lround(base_y + ny * head_half_w)),
                      static_cast<int>(std::lround(base_x - nx * head_half_w)),
                      static_cast<int>(std::lround(base_y - ny * head_half_w)),
                      chevron_white);
    };

    // Compute turning score at every interior vertex and pick local minima.
    double last_x = -1e9;
    double last_y = -1e9;
    for (size_t i = 1; i + 1 < count; ++i) {
        double ux_in = 0, uy_in = 0, ux_out = 0, uy_out = 0, dot = 1.0;
        if (!unit_vecs(i, &ux_in, &uy_in, &ux_out, &uy_out, &dot)) {
            continue;
        }
        if (dot > cos_thresh) {
            continue;
        }
        // Only draw at the sharpest vertex among immediate neighbors.
        double prev_dot = 1.0, next_dot = 1.0, dummy = 0.0;
        if (i > 1 && unit_vecs(i - 1, &dummy, &dummy, &dummy, &dummy, &prev_dot) &&
            prev_dot < dot) {
            continue;
        }
        if (i + 2 < count && unit_vecs(i + 1, &dummy, &dummy, &dummy, &dummy, &next_dot) &&
            next_dot <= dot) {
            continue;
        }
        if (std::hypot(xs[i] - last_x, ys[i] - last_y) < min_spacing) {
            continue;
        }
        draw_corner(xs[i], ys[i], ux_in, uy_in, ux_out, uy_out);
        last_x = xs[i];
        last_y = ys[i];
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
