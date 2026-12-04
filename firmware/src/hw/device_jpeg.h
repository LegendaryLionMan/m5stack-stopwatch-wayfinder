// device_jpeg.h — JPEG -> RGB565 decoding for the watch.
//
// The phone sends the basemap as a baseline JPEG (that is what the Static
// Maps API returns). TJpgDec decodes it straight into an RGB565 buffer, so
// no intermediate RGB888 copy is needed: a 936x936 map costs 1.75 MB of
// PSRAM instead of 3.5 MB.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>

namespace watch {
namespace hw {

/// Decode a JPEG into `out` as RGB565 (2 bytes per pixel, red in the top
/// five bits of each 16-bit word, which is LVGL's colour order). `out` must
/// have room for width * height * 2 bytes.
///
/// Returns false when the image is malformed or its dimensions do not match.
bool decode_jpeg_rgb565(const uint8_t * jpeg, size_t jpeg_len, uint16_t * out,
                         int width, int height);

/// The size in bytes of the RGB565 buffer a given image needs.
inline size_t rgb565_bytes(int width, int height)
{
    return static_cast<size_t>(width) * static_cast<size_t>(height) * 2u;
}

}  // namespace hw
}  // namespace watch
