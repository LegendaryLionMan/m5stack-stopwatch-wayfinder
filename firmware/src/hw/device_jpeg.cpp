// device_jpeg.cpp — JPEG -> RGB565 decoding for the watch.
//
// Uses ChaN's TJpgDec (vendored next to this file as tjpgd.c / tjpgd.h).
// TJpgDec decompresses straight into RGB565, so there is no intermediate
// RGB888 copy: a 936x936 map costs 1.75 MB of PSRAM instead of 3.5 MB.
//
// SPDX-License-Identifier: MIT
#include "hw/device_jpeg.h"

#include <Arduino.h>
#include "tjpgd.h"

#include <cstring>
#include <new>

namespace watch {
namespace hw {
namespace {

/// TJpgDec carves one work area out of this pool: the stream input buffer,
/// the Huffman tables, the quantisation tables, the IDCT scratch and the MCU
/// buffer. Upstream documents 3500 bytes for a baseline 4:2:0 JPEG; 8 KB
/// leaves room for 4:4:4 streams and for the extra tables a large image
/// uses, so a decode never fails for want of a pool.
constexpr size_t kWorkPoolBytes = 8192;

uint8_t * s_work_pool = nullptr;

/// Everything the decoder needs. It hangs off JDEC::device so that both the
/// input and the output callback can reach it.
struct DecodeContext {
    const uint8_t * jpeg = nullptr;  // the compressed bytes
    size_t jpeg_len = 0;
    size_t jpeg_pos = 0;             // how far the input function has read
    uint16_t * out = nullptr;        // the RGB565 destination
    int width = 0;
    int height = 0;
};

/// TJpgDec pulls the compressed stream through this callback. It returns the
/// number of bytes copied, and 0 once the stream is exhausted.
///
/// A null `buff` is TJpgDec's way of saying "discard these bytes": it uses
/// that to step over the segments it does not need (the JFIF APP0 header,
/// EXIF, comments). The stream must still advance in that case and the
/// number of consumed bytes must still be returned, otherwise the decoder
/// reports the truncated stream as a device error (JDR_INP) and refuses the
/// whole image.
size_t jpeg_input(JDEC * jdec, uint8_t * buff, size_t nbyte)
{
    DecodeContext * ctx = static_cast<DecodeContext *>(jdec->device);
    if (ctx == nullptr) {
        return 0;
    }
    const size_t remaining = ctx->jpeg_len - ctx->jpeg_pos;
    const size_t n = (remaining < nbyte) ? remaining : nbyte;
    if (n > 0) {
        if (buff != nullptr) {
            std::memcpy(buff, ctx->jpeg + ctx->jpeg_pos, n);
        }
        ctx->jpeg_pos += n;
    }
    return n;
}

/// Called by TJpgDec once per decoded rectangle of scanlines. `bitmap` holds
/// RGB565 words with red in the top five bits, which is exactly LVGL's
/// colour order. Returning 0 aborts the decode.
int on_pixels(JDEC * jdec, void * bitmap, JRECT * rect)
{
    DecodeContext * ctx = static_cast<DecodeContext *>(jdec->device);
    if (ctx == nullptr || rect == nullptr || bitmap == nullptr) {
        return 0;
    }
    const int x0 = static_cast<int>(rect->left);
    const int y0 = static_cast<int>(rect->top);
    const int w = static_cast<int>(rect->right) - x0 + 1;
    const int h = static_cast<int>(rect->bottom) - y0 + 1;
    if (w <= 0 || h <= 0) {
        return 0;
    }
    // The rectangle must lie inside the destination buffer.
    if (x0 >= ctx->width || y0 >= ctx->height) {
        return 0;
    }
    const int copy_w = (w < (ctx->width - x0)) ? w : (ctx->width - x0);
    const int copy_h = (h < (ctx->height - y0)) ? h : (ctx->height - y0);
    const uint16_t * src = static_cast<const uint16_t *>(bitmap);
    for (int y = 0; y < copy_h; ++y) {
        uint16_t * dst = ctx->out +
            static_cast<size_t>(y0 + y) * static_cast<size_t>(ctx->width) +
            static_cast<size_t>(x0);
        const uint16_t * row = src + static_cast<size_t>(y) * static_cast<size_t>(w);
        std::memcpy(dst, row, static_cast<size_t>(copy_w) * sizeof(uint16_t));
    }
    return 1;
}

}  // namespace

bool decode_jpeg_rgb565(const uint8_t * jpeg, size_t jpeg_len, uint16_t * out,
                        int width, int height)
{
    if (jpeg == nullptr || jpeg_len == 0 || out == nullptr || width <= 0 ||
        height <= 0) {
        return false;
    }
    if (s_work_pool == nullptr) {
        s_work_pool = new (std::nothrow) uint8_t[kWorkPoolBytes];
        if (s_work_pool == nullptr) {
            Serial.println("[jpeg] no work area");
            return false;
        }
    }

    DecodeContext ctx;
    ctx.jpeg = jpeg;
    ctx.jpeg_len = jpeg_len;
    ctx.out = out;
    ctx.width = width;
    ctx.height = height;

    JDEC jdec;
    std::memset(&jdec, 0, sizeof(jdec));
    const JRESULT prepared =
        jd_prepare(&jdec, jpeg_input, s_work_pool, kWorkPoolBytes, &ctx);
    if (prepared != JDR_OK) {
        Serial.printf("[jpeg] jd_prepare failed (%d)\n", static_cast<int>(prepared));
        return false;
    }
    if (jdec.width != static_cast<uint16_t>(width) ||
        jdec.height != static_cast<uint16_t>(height)) {
        Serial.printf("[jpeg] size mismatch: %ux%u vs %dx%d\n",
                      static_cast<unsigned>(jdec.width),
                      static_cast<unsigned>(jdec.height), width, height);
        return false;
    }

    // swap = 0 keeps each pixel as one RGB565 word with red in the top five
    // bits, which is the order LVGL reads. (swap = 1 would store the words
    // byte-reversed, for display libraries that push raw bytes.)
    jdec.swap = 0;

    // scale 0 is 1:1. The phone sends the basemap at the size it announced
    // in BASEMAP_BEGIN, so the decoder must not resample it.
    const JRESULT decoded = jd_decomp(&jdec, on_pixels, 0);
    if (decoded != JDR_OK) {
        Serial.printf("[jpeg] jd_decomp failed (%d)\n", static_cast<int>(decoded));
        return false;
    }
    return true;
}

}  // namespace hw
}  // namespace watch
