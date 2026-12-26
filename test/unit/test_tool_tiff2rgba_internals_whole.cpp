/*
 * In-process tests of whole.c of tiff2rgba: the conversion of a whole image
 * through one raster, with the rows per strip, the orientation, the removal
 * of the alpha sample by -n, the memory limit and the failures.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2rgba_internals.h"

using namespace tiff2rgbainternals;
using tifftest::capture;

namespace
{

class Tiff2rgbaInternalsWhole : public Tiff2rgbaState
{
  protected:
    /* Run tiff2rgba_cvt_whole_image() from @p in to @p out, expecting
     * @p result and @p errors on standard error. */
    static void convert(TIFF *in, Written &out, int result = 1,
                        const std::string &errors = {})
    {
        int value = -1;
        const tifftest::Output output =
            capture([&] { value = tiff2rgba_cvt_whole_image(in, out.tif()); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, errors);
    }
};

TEST_F(Tiff2rgbaInternalsWhole, WritesOpaquePixelsAndTheDefaultStripSize)
{
    MemoryInput in("in.tif", {rgbImage(4, 5, rampRgb(20))});
    Written out(4, 5);
    const uint32_t chosen =
        TIFFDefaultStripSize(out.tif(), static_cast<uint32_t>(-1));
    convert(in.get(), out);
    EXPECT_EQ(tiff2rgba_rowsperstrip, chosen);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(tag32(out.tif(), TIFFTAG_ROWSPERSTRIP), chosen);
    EXPECT_EQ(samples(out.tif()), opaque(rampRgb(20)));
}

/* The rows per strip which -r leaves is used, and the last strip holds the
 * rows left over. */
TEST_F(Tiff2rgbaInternalsWhole, TheLastStripIsPartial)
{
    tiff2rgba_rowsperstrip = 2;
    MemoryInput in("in.tif", {rgbImage(4, 5, rampRgb(20))});
    Written out(4, 5);
    convert(in.get(), out);
    ASSERT_TRUE(out.finish());
    ASSERT_EQ(TIFFNumberOfStrips(out.tif()), 3U);
    EXPECT_EQ(TIFFGetStrileByteCount(out.tif(), 1), 32U);
    EXPECT_EQ(TIFFGetStrileByteCount(out.tif(), 2), 16U);
    EXPECT_EQ(samples(out.tif()), opaque(rampRgb(20)));
}

/* The rows of the output are in order from the top whatever the input's. */
TEST_F(Tiff2rgbaInternalsWhole, ABottomLeftInputIsTurnedOver)
{
    const Bytes rgb = rampRgb(12);
    MemoryInput in("in.tif",
                   {oriented(rgbImage(4, 3, rgb), ORIENTATION_BOTLEFT)});
    Written out(4, 3);
    convert(in.get(), out);
    ASSERT_TRUE(out.finish());
    Bytes flipped(rgb.size());
    for (size_t y = 0; y < 3; y++)
    {
        for (size_t i = 0; i < 12; i++)
        {
            flipped[y * 12 + i] = rgb[(2 - y) * 12 + i];
        }
    }
    EXPECT_EQ(samples(out.tif()), opaque(flipped));
}

/* -n composites each colour against the background with the alpha and
 * writes three samples.  The reader has already multiplied the colours of
 * unassociated alpha by it, and those of associated alpha come multiplied.
 * See issue #1321. */
TEST_F(Tiff2rgbaInternalsWhole, NoAlphaCompositesAgainstTheBackground)
{
    const Bytes rgba{100, 50, 25, 128, 9, 8, 7, 255};
    for (const int background : {0, 200})
    {
        SCOPED_TRACE(background);
        tiff2rgba_no_alpha = 1;
        tiff2rgba_background = background;
        MemoryInput in("in.tif",
                       {rgbaImage(2, 1, rgba, EXTRASAMPLE_ASSOCALPHA)});
        Written out(2, 1, 3);
        convert(in.get(), out);
        ASSERT_TRUE(out.finish());
        Bytes expected(6);
        for (size_t p = 0; p < 2; p++)
        {
            const int alpha = rgba[4 * p + 3];
            for (size_t s = 0; s < 3; s++)
            {
                expected[3 * p + s] = static_cast<uint8_t>(
                    (rgba[4 * p + s] * alpha + background * (255 - alpha)) /
                    255);
            }
        }
        EXPECT_EQ(samples(out.tif()), expected);
        EXPECT_EQ(expected[0], background == 0 ? 50 : 149);
        EXPECT_EQ(expected[3], 9);
    }
}

TEST_F(Tiff2rgbaInternalsWhole, TheRasterIsLimitedByMaxMalloc)
{
    const Image image = rgbImage(4, 2, rampRgb(8));
    {
        tiff2rgba_maxMalloc = 31;
        MemoryInput in("in.tif", {image});
        Written out(4, 2);
        convert(in.get(), out, 0,
                "in.tif: Raster size 32 over memory limit (31), try -b "
                "option..\n");
        /* nothing was set or written */
        EXPECT_EQ(tiff2rgba_rowsperstrip, static_cast<uint32_t>(-1));
    }
    for (const tmsize_t limit : {tmsize_t{32}, tmsize_t{0}})
    {
        SCOPED_TRACE(limit);
        tiff2rgba_maxMalloc = limit;
        MemoryInput in("in.tif", {image});
        Written out(4, 2);
        convert(in.get(), out);
    }
}

/* The library refuses a file of no width or length when it opens it, so a
 * handle open for writing stands for the input. */
TEST_F(Tiff2rgbaInternalsWhole, AnImageOfNoSizeIsRefused)
{
    for (const bool noWidth : {true, false})
    {
        SCOPED_TRACE(noWidth);
        Written in(noWidth ? 0 : 4, noWidth ? 2 : 0);
        TIFFSetFileName(in.tif(), "in.tif");
        Written out;
        convert(in.tif(), out, 0,
                std::string("in.tif: Malformed input file; can't allocate "
                            "buffer for raster of ") +
                    (noWidth ? "0x2" : "4x0") + " size.\n");
    }
}

/* A raster of 2^31 by 2^31 pixels has a count which fits tmsize_t but not a
 * size in bytes, and one of 2^32 - 1 by 2^32 - 1 not even that. */
TEST_F(Tiff2rgbaInternalsWhole, ASizeWhichOverflowsIsRefused)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow earlier with a 32-bit tmsize_t";
    }
    tiff2rgba_maxMalloc = 0;
    for (const uint32_t side : {1U << 31, 0xFFFFFFFFU})
    {
        SCOPED_TRACE(side);
        Written in(side, side);
        Written out;
        convert(in.tif(), out, 0);
        EXPECT_TRUE(in.library().errorsContain("Integer overflow"));
    }
}

TEST_F(Tiff2rgbaInternalsWhole, AnInputWhichTheReaderRefusesFails)
{
    MemoryInput in("in.tif",
                   {greyImage(4, 2, Bytes(32, 0), PHOTOMETRIC_MINISBLACK, 32)});
    Written out(4, 2);
    convert(in.get(), out, 0);
    EXPECT_TRUE(in.library().errorsContain("32-bit samples"));
}

TEST_F(Tiff2rgbaInternalsWhole, ATruncatedFirstStripFails)
{
    MemoryInput in("in.tif", {truncated(rgbImage(4, 3, rampRgb(12)), 0)});
    Written out(4, 3);
    convert(in.get(), out, 0);
    EXPECT_TRUE(in.library().errorsContain("Read error"));
}

/* A later strip which cannot be read is left black and the conversion
 * succeeds.
 * See issue #1321. */
TEST_F(Tiff2rgbaInternalsWhole, ATruncatedLaterStripIsLeftBlack)
{
    const Bytes rgb = rampRgb(12);
    MemoryInput in("in.tif", {truncated(rgbImage(4, 3, rgb), 1)});
    Written out(4, 3);
    convert(in.get(), out, 1);
    EXPECT_TRUE(in.library().errorsContain("Read error"));
    ASSERT_TRUE(out.finish());
    Bytes expected(rgb);
    for (size_t i = 12; i < 24; i++)
    {
        expected[i] = 0;
    }
    EXPECT_EQ(samples(out.tif()), opaque(expected));
}

TEST_F(Tiff2rgbaInternalsWhole, AFailedWriteFails)
{
    MemoryInput in("in.tif", {rgbImage(4, 2, rampRgb(8))});
    Written out(4, 2);
    out.memory().failWritesAfter(0);
    convert(in.get(), out, 0);
    EXPECT_FALSE(out.library().errors().empty());
    out.memory().resetFaults();
}

} // namespace
