/*
 * Black-box tests of the JXL codec (tif_jxl.c) through the public API.
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "tiff_test_support.h"
#include "tiffio.h"

#include <string.h>

namespace
{
using tifftest::MemoryTiff;
using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

class Jxl : public testing::Test
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_JXL_DNG_1_7))
        {
            GTEST_SKIP() << "JPEG-XL codec not configured";
        }
    }
};

void setFields(TIFF *tif, uint32_t width, uint32_t height, uint16_t samples,
               uint16_t bits, uint16_t format,
               uint16_t planar = PLANARCONFIG_CONTIG)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, height), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bits), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, format), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, samples), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                     samples == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB),
        1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, planar), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JXL_DNG_1_7),
              1);
}

uint8_t expectedRgb(size_t i)
{
    return static_cast<uint8_t>(i * 13 + (i / 48) * 7);
}

TEST_F(Jxl, strip)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 32, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    std::array<uint8_t, 768> pixels{};
    for (uint32_t i = 0; i < 2; ++i)
    {
        for (int px = 0; px < 768; ++px)
        {
            pixels[px] = expectedRgb(i + px);
        }
        ASSERT_EQ(
            TIFFWriteEncodedStrip(tif.get(), i, pixels.data(), pixels.size()),
            static_cast<tmsize_t>(pixels.size()));
    }

    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    for (uint32_t i = 0; i < 2; ++i)
    {
        memset(pixels.data(), 0, pixels.size());
        ASSERT_EQ(
            TIFFReadEncodedStrip(tif.get(), i, pixels.data(), pixels.size()),
            static_cast<tmsize_t>(pixels.size()));
        for (int px = 0; px < 768; ++px)
        {
            EXPECT_EQ(pixels[px], expectedRgb(i + px));
        }
    }
}

TEST_F(Jxl, tile)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 32, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILELENGTH, 16), 1);
    std::array<uint8_t, 768> pixels{};
    for (uint32_t i = 0; i < 2; ++i)
    {
        for (int px = 0; px < 768; ++px)
        {
            pixels[px] = expectedRgb(i + px);
        }
        ASSERT_EQ(
            TIFFWriteEncodedTile(tif.get(), i, pixels.data(), pixels.size()),
            static_cast<tmsize_t>(pixels.size()));
    }

    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    for (uint32_t i = 0; i < 2; ++i)
    {
        memset(pixels.data(), 0, pixels.size());
        ASSERT_EQ(
            TIFFReadEncodedTile(tif.get(), i, pixels.data(), pixels.size()),
            static_cast<tmsize_t>(pixels.size()));
        for (int px = 0; px < 768; ++px)
        {
            EXPECT_EQ(pixels[px], expectedRgb(i + px));
        }
    }
}

/* With CHUNKY_STRIP_READ_SUPPORT, TIFFReadScanline() on an unmapped file
 * loads a large strip in parts. The codestream must be read whole, or the
 * decoder sees it truncated (#1263). MemoryTiff is unmapped by default. */
TEST_F(Jxl, LargeStripScanlinesWithoutMapping)
{
    constexpr uint32_t size = 256;
    std::vector<uint8_t> pixels(static_cast<size_t>(size) * size);
    uint32_t state = 12345;
    for (auto &pixel : pixels)
    {
        state = state * 1103515245U + 12345U;
        pixel = static_cast<uint8_t>(state >> 16);
    }
    for (const int compression : {COMPRESSION_JXL_DNG_1_7, COMPRESSION_JXL})
    {
        SCOPED_TRACE(compression);
        MemoryTiff mem;
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), size, size, 1, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION, compression), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, size), 1);
        auto input = pixels;
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, input.data(),
                                        static_cast<tmsize_t>(input.size())),
                  static_cast<tmsize_t>(input.size()));
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
        tif.reset();
        tif.reset(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        /* Noise does not compress, so the strip is much larger than the part
         * that a chunked scanline read loads first. */
        ASSERT_GT(TIFFGetStrileByteCount(tif.get(), 0), 32U * 1024U);
        std::vector<uint8_t> row(size);
        for (uint32_t y = 0; y < size; ++y)
        {
            ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), y, 0), 1) << y;
            ASSERT_TRUE(std::equal(row.begin(), row.end(),
                                   pixels.begin() +
                                       static_cast<std::ptrdiff_t>(y) * size))
                << y;
        }
    }
}

} // namespace
