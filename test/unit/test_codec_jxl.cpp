/*
 * Black-box tests of the JXL codec (tif_jxl.c) through the public API.
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "tiff_test_support.h"
#include "tiffio.h"

#include <string.h>

namespace
{
using tifftest::GlobalDiagnostics;
using tifftest::isDiag;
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

uint8_t extraSample(size_t i)
{
    return static_cast<uint8_t>((i * 37 + (i / 64) * 11) & 0xFFU);
}

/* Write a 16 x 16 8-bit image as one strip, with the given extra samples and
 * distances, and return what it decodes to. The distances are left at their
 * defaults, which are lossless, if lossy is false. */
void roundTrip(const std::vector<uint8_t> &pixels, uint16_t photometric,
               uint16_t samples, const std::vector<uint16_t> &extra, bool lossy,
               double alphaDistance, std::vector<uint8_t> &out)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("w"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 16, samples, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, photometric), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_EXTRASAMPLES,
                           static_cast<int>(extra.size()), extra.data()),
              1);
    if (lossy)
    {
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JXL_LOSSYNESS, JXL_LOSSY), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JXL_DISTANCE, 2.0), 1);
    }
    ASSERT_EQ(
        TIFFSetField(tif.get(), TIFFTAG_JXL_ALPHA_DISTANCE, alphaDistance), 1);
    std::vector<uint8_t> data(pixels);
    const auto size = static_cast<tmsize_t>(data.size());
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, data.data(), size), size);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    out.assign(pixels.size(), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), size), size);
}

std::vector<uint8_t> samplePixels(uint16_t samples)
{
    std::vector<uint8_t> pixels(size_t{16} * 16 * samples);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        pixels[i] = extraSample(i);
    }
    return pixels;
}

TEST_F(Jxl, AlphaDistanceLimits)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("w"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 16, 4, 8, SAMPLEFORMAT_UINT));
    for (const double valid : {0.0, 0.5, 15.0, -1.0})
    {
        SCOPED_TRACE(valid);
        EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JXL_ALPHA_DISTANCE, valid),
                  1);
        float value = -2.0F;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JXL_ALPHA_DISTANCE, &value),
                  1);
        EXPECT_FLOAT_EQ(value, static_cast<float>(valid));
    }
    for (const double invalid : {-0.5, -1.5, 15.5})
    {
        SCOPED_TRACE(invalid);
        EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JXL_ALPHA_DISTANCE, invalid),
                  0);
        float value = -2.0F;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JXL_ALPHA_DISTANCE, &value),
                  1);
        EXPECT_FLOAT_EQ(value, -1.0F);
    }
}

size_t countWrong(const std::vector<uint8_t> &pixels,
                  const std::vector<uint8_t> &out, bool alpha)
{
    size_t wrong = 0;
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        if ((i % 4 == 3) == alpha && out[i] != pixels[i])
        {
            ++wrong;
        }
    }
    return wrong;
}

/* With lossless compression, the colours are exact whatever the alpha
 * distance, and so is alpha for a distance of 0 or the default of -1. */
TEST_F(Jxl, LosslessAlphaDistance)
{
    const std::vector<uint8_t> pixels = samplePixels(4);
    for (const double distance : {-1.0, 0.0, 15.0})
    {
        SCOPED_TRACE(distance);
        std::vector<uint8_t> out;
        ASSERT_NO_FATAL_FAILURE(roundTrip(pixels, PHOTOMETRIC_RGB, 4,
                                          {EXTRASAMPLE_UNASSALPHA}, false,
                                          distance, out));
        EXPECT_EQ(countWrong(pixels, out, false), 0U);
        if (distance <= 0.0)
        {
            EXPECT_EQ(countWrong(pixels, out, true), 0U);
        }
    }
}

/* With lossy compression, the default alpha distance of -1 means the same as
 * giving the colours' distance; other distances apply to alpha alone. libjxl
 * before 0.9 cannot set the alpha distance: libtiff then warns that it is
 * ignored, so changing it makes no difference. */
TEST_F(Jxl, LossyAlphaDistance)
{
    const std::vector<uint8_t> pixels = samplePixels(4);
    const std::vector<uint16_t> extra = {EXTRASAMPLE_UNASSALPHA};
    std::vector<uint8_t> byDefault;
    std::vector<uint8_t> same;
    std::vector<uint8_t> exact;
    std::vector<uint8_t> coarse;
    GlobalDiagnostics diag;
    ASSERT_NO_FATAL_FAILURE(
        roundTrip(pixels, PHOTOMETRIC_RGB, 4, extra, true, -1.0, byDefault));
    ASSERT_NO_FATAL_FAILURE(
        roundTrip(pixels, PHOTOMETRIC_RGB, 4, extra, true, 2.0, same));
    ASSERT_NO_FATAL_FAILURE(
        roundTrip(pixels, PHOTOMETRIC_RGB, 4, extra, true, 0.0, exact));
    ASSERT_NO_FATAL_FAILURE(
        roundTrip(pixels, PHOTOMETRIC_RGB, 4, extra, true, 15.0, coarse));
    EXPECT_GT(countWrong(pixels, byDefault, false), 0U);
    EXPECT_EQ(same, byDefault);
    if (GlobalDiagnostics::warnings().empty())
    {
        EXPECT_EQ(countWrong(pixels, exact, true), 0U);
        EXPECT_GT(countWrong(pixels, coarse, true), 0U);
    }
    else
    {
        for (const std::string &warning : GlobalDiagnostics::warnings())
        {
            EXPECT_TRUE(
                isDiag(warning, "JXLPostEncode", {"AlphaDistance ignored"}));
        }
        EXPECT_EQ(coarse, exact);
    }
}

/* Extra samples other than alpha, for RGB and greyscale images. */
TEST_F(Jxl, ExtraSamplesAreLossless)
{
    const std::vector<uint16_t> extra = {EXTRASAMPLE_UNSPECIFIED,
                                         EXTRASAMPLE_UNSPECIFIED};
    std::vector<uint8_t> out;
    const std::vector<uint8_t> rgb = samplePixels(5);
    ASSERT_NO_FATAL_FAILURE(
        roundTrip(rgb, PHOTOMETRIC_RGB, 5, extra, false, -1.0, out));
    EXPECT_EQ(out, rgb);
    const std::vector<uint8_t> grey = samplePixels(3);
    ASSERT_NO_FATAL_FAILURE(
        roundTrip(grey, PHOTOMETRIC_MINISBLACK, 3, extra, false, -1.0, out));
    EXPECT_EQ(out, grey);
}

} // namespace
