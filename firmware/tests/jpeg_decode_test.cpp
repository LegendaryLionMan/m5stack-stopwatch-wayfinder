// jpeg_decode_test.cpp — run the firmware's real JPEG decoder on the desktop.
//
// The desktop simulator decodes the basemap with libjpeg, so the firmware's
// own TJpgDec path was never exercised offline. That is exactly how a broken
// decoder could reach the watch without the test suite noticing: the watch
// rejected every basemap, while the simulator happily decoded the same file.
//
// This test encodes a JPEG with libjpeg (the same encoder family the phone
// uses) and then decodes it with the firmware's decode_jpeg_rgb565(), which
// is the exact code the watch runs. The two results are compared pixel by
// pixel: a wrong channel order, a broken stride or a refused image all fail
// here.
//
// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <jpeglib.h>

#include <Arduino.h>

#include "hw/device_jpeg.h"

SerialStub Serial;

namespace {

/// The stub Arduino header declares Serial but does not define it.
SerialStub & serial_instance()
{
    static SerialStub instance;
    return instance;
}

void fail(const char * what)
{
    std::printf("jpeg_decode_test: FAIL %s\n", what);
}

void build_test_image(int width, int height, std::vector<uint8_t> & rgb)
{
    rgb.assign(static_cast<size_t>(width) * height * 3, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t i = (static_cast<size_t>(y) * width + x) * 3;
            // A gradient plus a few hard blocks: a gradient catches a wrong
            // channel order and a wrong stride, the blocks catch a decoder
            // that simply loses part of the image.
            rgb[i + 0] = static_cast<uint8_t>((x * 255) / (width > 1 ? width - 1 : 1));
            rgb[i + 1] = static_cast<uint8_t>((y * 255) / (height > 1 ? height - 1 : 1));
            rgb[i + 2] = static_cast<uint8_t>(((x + y) * 255) /
                                             (width + height > 2 ? width + height - 2 : 1));
            if ((x / 64 + y / 64) % 2 == 0) {
                rgb[i + 0] = 220;
                rgb[i + 1] = 40;
                rgb[i + 2] = 90;
            }
        }
    }
}

/// Encode the RGB buffer as a baseline JPEG, exactly as the phone does.
bool encode_jpeg(const std::vector<uint8_t> & rgb, int width, int height,
                 std::vector<uint8_t> & jpeg)
{
    jpeg.clear();
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    unsigned char * outbuffer = nullptr;
    unsigned long outsize = 0;
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &outbuffer, &outsize);
    cinfo.image_width = static_cast<JDIMENSION>(width);
    cinfo.image_height = static_cast<JDIMENSION>(height);
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 82, TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    const int stride = width * 3;
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = const_cast<JSAMPROW>(
            rgb.data() + static_cast<size_t>(cinfo.next_scanline) * stride);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    // libjpeg hands the buffer over to the caller.
    if (outbuffer != nullptr && outsize > 0) {
        jpeg.assign(outbuffer, outbuffer + outsize);
        std::free(outbuffer);
    }
    return !jpeg.empty();
}

/// Decode the JPEG with libjpeg, so there is an independent reference.
bool decode_reference(const std::vector<uint8_t> & jpeg, int width, int height,
                      std::vector<uint8_t> & rgb)
{
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_mgr jerr;
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, jpeg.data(), static_cast<unsigned long>(jpeg.size()));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.out_color_space = JCS_RGB;
    // The watch's decoder upsamples the 4:2:0 chroma planes by taking the
    // nearest neighbour. libjpeg defaults to "fancy" (triangle filter)
    // upsampling, which differs most exactly where the image has sharp
    // colour edges - so the reference has to use the same rule as the
    // hardware, otherwise the two are not comparable.
    cinfo.do_fancy_upsampling = FALSE;
    jpeg_start_decompress(&cinfo);
    rgb.assign(static_cast<size_t>(width) * height * 3, 0);
    const int stride = width * 3;
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = rgb.data() +
                       static_cast<size_t>(cinfo.output_scanline) * stride;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return true;
}

}  // namespace

int main()
{
    serial_instance();  // the firmware's Serial is only used for diagnostics

    int failures = 0;

    // The watch receives the basemap at twice the panel resolution, so the
    // decoder has to cope with a large image, not just a small one.
    const int sizes[][2] = {{64, 64}, {468, 468}, {936, 936}};

    for (const auto & size : sizes) {
        const int width = size[0];
        const int height = size[1];
        std::printf("jpeg_decode_test: %dx%d\n", width, height);

        std::vector<uint8_t> rgb;
        build_test_image(width, height, rgb);

        std::vector<uint8_t> jpeg;
        if (!encode_jpeg(rgb, width, height, jpeg)) {
            fail("libjpeg could not encode the test image");
            ++failures;
            continue;
        }
        std::printf("jpeg_decode_test: encoded %zu bytes\n", jpeg.size());

        // The JFIF APP0 header is what makes TJpgDec call the input callback
        // with a null buffer ("discard these bytes"). A decoder that mishandles
        // that path never sees the bug this test exists for, so the test image
        // has to contain such a header.
        bool has_app0 = false;
        for (size_t i = 0; i + 1 < jpeg.size() && i < 64; ++i) {
            if (jpeg[i] == 0xFF && jpeg[i + 1] == 0xE0) {
                has_app0 = true;
                break;
            }
        }
        if (!has_app0) {
            fail("the encoded JPEG has no APP0 header, so the skip path is never taken");
            ++failures;
            continue;
        }

        std::vector<uint8_t> reference;
        if (!decode_reference(jpeg, width, height, reference)) {
            fail("libjpeg could not decode the test image");
            ++failures;
            continue;
        }

        // The firmware decoder, exactly as the watch runs it.
        const size_t bytes = watch::hw::rgb565_bytes(width, height);
        std::vector<uint16_t> decoded(bytes / 2, 0);
        const bool ok = watch::hw::decode_jpeg_rgb565(
            jpeg.data(), jpeg.size(), decoded.data(), width, height);
        if (!ok) {
            fail("the firmware decoder refused a valid JPEG");
            ++failures;
            continue;
        }

        // Compare against the reference, in the same RGB565 packing.
        size_t exact = 0;
        size_t close = 0;
        int worst = 0;
        long long sum_err = 0;
        const size_t pixels = static_cast<size_t>(width) * height;
        for (size_t p = 0; p < pixels; ++p) {
            const uint8_t * s = &reference[p * 3];
            const uint16_t want = static_cast<uint16_t>(
                ((s[0] & 0xF8) << 8) | ((s[1] & 0xFC) << 3) | (s[2] >> 3));
            const uint16_t got = decoded[p];
            if (want == got) {
                ++exact;
                continue;
            }
            const int dr = std::abs(static_cast<int>((want >> 11) & 0x1F) -
                                    static_cast<int>((got >> 11) & 0x1F));
            const int dg = std::abs(static_cast<int>((want >> 5) & 0x3F) -
                                    static_cast<int>((got >> 5) & 0x3F));
            const int db = std::abs(static_cast<int>(want & 0x1F) -
                                    static_cast<int>(got & 0x1F));
            const int err = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
            sum_err += err;
            if (err <= 2) {
                ++close;
            }
            if (err > worst) {
                worst = err;
            }
        }

        std::printf("jpeg_decode_test: exact %zu/%zu  within 2 %zu  worst %d  mean %.3f\n",
                    exact, pixels, close, worst,
                    static_cast<double>(sum_err) / static_cast<double>(pixels));

        // The two IDCTs round differently, so a correct decode lands within a
        // couple of steps of the reference. A broken one is far off.
        if (worst > 8 || (exact + close) * 100 < pixels * 98) {
            fail("the firmware decoder does not match the reference");
            ++failures;
        }
    }

    if (failures == 0) {
        std::printf("jpeg_decode_test: OK\n");
        return 0;
    }
    std::printf("jpeg_decode_test: %d failure(s)\n", failures);
    return 1;
}
