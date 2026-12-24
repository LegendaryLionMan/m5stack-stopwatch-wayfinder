// renderer.h — desktop simulator framebuffer and drawing primitives.
//
// Mirrors what the firmware does with M5GFX/LVGL, but as a plain RGB565
// buffer that can be written out as a PNG. The panel is 468x468.
//
// SPDX-License-Identifier: MIT
#ifndef TRIP_PATH_RENDERER_H_
#define TRIP_PATH_RENDERER_H_

#include <cstdint>
#include <string>
#include <vector>

namespace render {

/// RGB565 helpers.
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

constexpr uint16_t rgb565(uint32_t rgb)
{
    return rgb565(static_cast<uint8_t>((rgb >> 16) & 0xFF),
                  static_cast<uint8_t>((rgb >> 8) & 0xFF),
                  static_cast<uint8_t>(rgb & 0xFF));
}

class Framebuffer {
public:
    Framebuffer(int width, int height);
    /// Empty buffer; assign a decoded image into it.
    Framebuffer() = default;

    int width() const { return width_; }
    int height() const { return height_; }
    const uint16_t * pixels() const { return px_.data(); }
    uint16_t * pixels() { return px_.data(); }

    void clear(uint16_t colour);
    void fill_rect(int x, int y, int w, int h, uint16_t colour);
    /// Draw a single pixel (clipped to the buffer).
    void put(int x, int y, uint16_t c);
    /// Alpha-blend a single pixel (alpha 0..255).
    void blend_pixel(int x, int y, uint16_t colour, uint8_t alpha);
    /// Draw a one-pixel horizontal rule.
    void hline(int x0, int x1, int y, uint16_t colour);
    void fill_circle(int cx, int cy, int r, uint16_t colour);
    void fill_circle_alpha(int cx, int cy, int r, uint16_t colour, uint8_t alpha);
    void stroke_circle(int cx, int cy, int r, uint16_t colour);
    void stroke_circle_thick(int cx, int cy, int r, int thickness, uint16_t colour);
    void fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2,
                       uint16_t colour);
    void fill_rounded_rect_alpha(int x, int y, int w, int h, int radius,
                                 uint16_t colour, uint8_t alpha);
    void stroke_rounded_rect(int x, int y, int w, int h, int radius,
                             uint16_t colour);
    void draw_line(int x0, int y0, int x1, int y1, uint16_t colour);
    void draw_thick_line(int x0, int y0, int x1, int y1, int width, uint16_t colour);
    void draw_text(int x, int y, const std::string & text, uint16_t colour,
                   int scale = 1);
    void draw_text_centred(int cx, int y, const std::string & text,
                           uint16_t colour, int scale = 1);
    /// Blit a smaller RGB565 image (the decoded basemap) scaled to fit.
    void blit_scaled(const uint16_t * src, int sw, int sh, uint16_t transparent_key = 0);
    /// Blit a RGB565 image 1:1 at an offset, clipped to the buffer. This is the
    /// panning used by the follow view.
    void blit_at(const uint16_t * src, int sw, int sh, int dx, int dy);

    /// Black out everything outside the disc, the way the round panel hides
    /// it. Without this the simulator renders a square and happily shows
    /// HUD content that the real watch cannot display at all.
    void mask_round(int cx, int cy, int r);

    /// Write the buffer as a PNG. Returns false on failure.
    bool write_png(const std::string & path) const;

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<uint16_t> px_;
};

/// Decode a JPEG into a new RGB565 framebuffer. Returns false on failure.
bool decode_jpeg(const uint8_t * data, size_t len, Framebuffer & out);

/// Width of a string in pixels at the given scale.
int text_width(const std::string & text, int scale = 1);

}  // namespace render

#endif  // TRIP_PATH_RENDERER_H_
