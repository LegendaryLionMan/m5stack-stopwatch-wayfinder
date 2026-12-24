// renderer.cpp — desktop simulator framebuffer and drawing primitives.
// SPDX-License-Identifier: MIT
#include "renderer.h"

#include <png.h>
#include <setjmp.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "font5x7.h"
#include "raster.h"

extern "C" {
#include <jpeglib.h>
}

namespace render {

Framebuffer::Framebuffer(int width, int height)
    : width_(width), height_(height), px_(static_cast<size_t>(width) * height, 0)
{
}

void Framebuffer::put(int x, int y, uint16_t c)
{
    raster::put(px_.data(), width_, height_, x, y, c);
}

void Framebuffer::blend_pixel(int x, int y, uint16_t colour, uint8_t alpha)
{
    if (x < 0 || y < 0 || x >= width_ || y >= height_ || alpha == 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(y) * width_ + x;
    if (alpha == 255) {
        px_[idx] = colour;
        return;
    }
    const uint16_t bg = px_[idx];
    const uint32_t inv = 255u - alpha;
    const uint32_t fr = (colour >> 11) & 0x1Fu;
    const uint32_t fg = (colour >> 5) & 0x3Fu;
    const uint32_t fb = colour & 0x1Fu;
    const uint32_t br = (bg >> 11) & 0x1Fu;
    const uint32_t bgc = (bg >> 5) & 0x3Fu;
    const uint32_t bb = bg & 0x1Fu;
    const uint32_t r = (fr * alpha + br * inv + 127u) / 255u;
    const uint32_t g = (fg * alpha + bgc * inv + 127u) / 255u;
    const uint32_t b = (fb * alpha + bb * inv + 127u) / 255u;
    px_[idx] = static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void Framebuffer::clear(uint16_t colour)
{
    std::fill(px_.begin(), px_.end(), colour);
}

void Framebuffer::fill_rect(int x, int y, int w, int h, uint16_t colour)
{
    raster::fill_rect(px_.data(), width_, height_, x, y, w, h, colour);
}

void Framebuffer::hline(int x0, int x1, int y, uint16_t colour)
{
    raster::hline(px_.data(), width_, height_, x0, x1, y, colour);
}

void Framebuffer::fill_circle(int cx, int cy, int r, uint16_t colour)
{
    raster::fill_circle(px_.data(), width_, height_, cx, cy, r, colour);
}

void Framebuffer::fill_circle_alpha(int cx, int cy, int r, uint16_t colour,
                                    uint8_t alpha)
{
    if (r < 0) {
        return;
    }
    const int r2 = r * r;
    for (int y = -r; y <= r; ++y) {
        for (int x = -r; x <= r; ++x) {
            if (x * x + y * y <= r2) {
                blend_pixel(cx + x, cy + y, colour, alpha);
            }
        }
    }
}

void Framebuffer::stroke_circle(int cx, int cy, int r, uint16_t colour)
{
    raster::stroke_circle(px_.data(), width_, height_, cx, cy, r, 2, colour);
}

void Framebuffer::stroke_circle_thick(int cx, int cy, int r, int thickness,
                                      uint16_t colour)
{
    raster::stroke_circle(px_.data(), width_, height_, cx, cy, r, thickness,
                          colour);
}

void Framebuffer::fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2,
                                uint16_t colour)
{
    raster::fill_triangle(px_.data(), width_, height_, x0, y0, x1, y1, x2, y2,
                          colour);
}

namespace {
double rounded_rect_sdf(double px, double py, double x, double y, double w,
                        double h, double r)
{
    const double cx = x + w * 0.5;
    const double cy = y + h * 0.5;
    const double hx = std::max(0.0, w * 0.5 - r);
    const double hy = std::max(0.0, h * 0.5 - r);
    const double dx = std::fabs(px - cx) - hx;
    const double dy = std::fabs(py - cy) - hy;
    const double ox = std::max(dx, 0.0);
    const double oy = std::max(dy, 0.0);
    return std::hypot(ox, oy) + std::min(std::max(dx, dy), 0.0) - r;
}
}  // namespace

void Framebuffer::fill_rounded_rect_alpha(int x, int y, int w, int h,
                                          int radius, uint16_t colour,
                                          uint8_t alpha)
{
    const int r = std::min(radius, std::min(w, h) / 2);
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(width_, x + w);
    const int y1 = std::min(height_, y + h);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            const double d = rounded_rect_sdf(px + 0.5, py + 0.5, x, y, w, h, r);
            if (d <= 0.0) {
                blend_pixel(px, py, colour, alpha);
            }
        }
    }
}

void Framebuffer::stroke_rounded_rect(int x, int y, int w, int h, int radius,
                                      uint16_t colour)
{
    const int r = std::min(radius, std::min(w, h) / 2);
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(width_, x + w);
    const int y1 = std::min(height_, y + h);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            const double d = rounded_rect_sdf(px + 0.5, py + 0.5, x, y, w, h, r);
            if (d <= 0.0 && d > -1.2) {
                put(px, py, colour);
            }
        }
    }
}

void Framebuffer::draw_line(int x0, int y0, int x1, int y1, uint16_t colour)
{
    raster::thick_line(px_.data(), width_, height_, x0, y0, x1, y1, 1, colour);
}

void Framebuffer::draw_thick_line(int x0, int y0, int x1, int y1, int width,
                                  uint16_t colour)
{
    raster::thick_line(px_.data(), width_, height_, x0, y0, x1, y1, width,
                       colour);
}

void Framebuffer::mask_round(int cx, int cy, int r)
{
    const int r2 = r * r;
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const int dx = x - cx;
            const int dy = y - cy;
            if (dx * dx + dy * dy > r2) {
                px_[static_cast<size_t>(y) * width_ + x] = 0;
            }
        }
    }
}

// --- text ------------------------------------------------------------------

namespace {

const uint8_t * glyph_for(char ch)
{
    const int c = static_cast<unsigned char>(ch);
    if (c < font5x7::kFirstChar || c > font5x7::kLastChar) {
        return nullptr;
    }
    return font5x7::kGlyphs[c - font5x7::kFirstChar];
}

}  // namespace

int text_width(const std::string & text, int scale)
{
    return static_cast<int>(text.size()) * (font5x7::kGlyphWidth + 1) * scale;
}

void Framebuffer::draw_text(int x, int y, const std::string & text, uint16_t colour,
                            int scale)
{
    int cx = x;
    for (char ch : text) {
        const uint8_t * g = glyph_for(ch);
        if (g) {
            for (int col = 0; col < font5x7::kGlyphWidth; ++col) {
                for (int row = 0; row < font5x7::kGlyphHeight; ++row) {
                    if (g[col] & (1u << row)) {
                        for (int sy = 0; sy < scale; ++sy) {
                            for (int sx = 0; sx < scale; ++sx) {
                                put(cx + col * scale + sx, y + row * scale + sy, colour);
                            }
                        }
                    }
                }
            }
        }
        cx += (font5x7::kGlyphWidth + 1) * scale;
    }
}

void Framebuffer::draw_text_centred(int cx, int y, const std::string & text,
                                    uint16_t colour, int scale)
{
    draw_text(cx - text_width(text, scale) / 2, y, text, colour, scale);
}

void Framebuffer::blit_scaled(const uint16_t * src, int sw, int sh,
                              uint16_t transparent_key)
{
    if (!src || sw <= 0 || sh <= 0) {
        return;
    }
    for (int y = 0; y < height_; ++y) {
        const int sy = y * sh / height_;
        for (int x = 0; x < width_; ++x) {
            const int sx = x * sw / width_;
            const uint16_t c = src[static_cast<size_t>(sy) * sw + sx];
            if (c != transparent_key) {
                put(x, y, c);
            }
        }
    }
}

void Framebuffer::blit_at(const uint16_t * src, int sw, int sh, int dx, int dy)
{
    if (!src || sw <= 0 || sh <= 0) {
        return;
    }
    for (int y = 0; y < sh; ++y) {
        const int ty = y + dy;
        if (ty < 0 || ty >= height_) {
            continue;
        }
        for (int x = 0; x < sw; ++x) {
            const int tx = x + dx;
            if (tx < 0 || tx >= width_) {
                continue;
            }
            px_[static_cast<size_t>(ty) * width_ + tx] =
                src[static_cast<size_t>(y) * sw + x];
        }
    }
}

// --- PNG -------------------------------------------------------------------

bool Framebuffer::write_png(const std::string & path) const
{
    FILE * fp = std::fopen(path.c_str(), "wb");
    if (!fp) {
        return false;
    }
    png_structp png =
        png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) {
        std::fclose(fp);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_write_struct(&png, nullptr);
        std::fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        return false;
    }

    png_init_io(png, fp);
    png_set_IHDR(png, info, static_cast<png_uint_32>(width_),
                 static_cast<png_uint_32>(height_), 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    // RGB565 -> RGB888, one row at a time.
    std::vector<png_byte> row(static_cast<size_t>(width_) * 3);
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const uint16_t c = px_[static_cast<size_t>(y) * width_ + x];
            row[static_cast<size_t>(x) * 3 + 0] =
                static_cast<png_byte>(((c >> 11) & 0x1F) * 255 / 31);
            row[static_cast<size_t>(x) * 3 + 1] =
                static_cast<png_byte>(((c >> 5) & 0x3F) * 255 / 63);
            row[static_cast<size_t>(x) * 3 + 2] =
                static_cast<png_byte>((c & 0x1F) * 255 / 31);
        }
        png_write_row(png, row.data());
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    return true;
}

// --- JPEG ------------------------------------------------------------------

namespace {

struct JpegErrorMgr {
    jpeg_error_mgr pub;
    jmp_buf jump;
    char message[JMSG_LENGTH_MAX];
};

void jpeg_error_exit(j_common_ptr cinfo)
{
    JpegErrorMgr * err = reinterpret_cast<JpegErrorMgr *>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, err->message);
    longjmp(err->jump, 1);
}

}  // namespace

bool decode_jpeg(const uint8_t * data, size_t len, Framebuffer & out)
{
    if (!data || len == 0) {
        return false;
    }
    struct jpeg_decompress_struct cinfo;
    JpegErrorMgr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_error_exit;
    if (setjmp(jerr.jump)) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, static_cast<unsigned long>(len));
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    const int w = static_cast<int>(cinfo.output_width);
    const int h = static_cast<int>(cinfo.output_height);
    const int comps = cinfo.output_components;
    if (w <= 0 || h <= 0) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    Framebuffer fb(w, h);
    std::vector<uint8_t> row(static_cast<size_t>(w) * comps);
    uint8_t * rowptr = row.data();
    while (cinfo.output_scanline < cinfo.output_height) {
        jpeg_read_scanlines(&cinfo, &rowptr, 1);
        for (int x = 0; x < w; ++x) {
            const uint8_t r = row[static_cast<size_t>(x) * comps + 0];
            const uint8_t g = row[static_cast<size_t>(x) * comps + 1];
            const uint8_t b = row[static_cast<size_t>(x) * comps + 2];
            fb.pixels()[static_cast<size_t>(cinfo.output_scanline - 1) * w + x] =
                rgb565(r, g, b);
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    out = std::move(fb);
    return true;
}

}  // namespace render
