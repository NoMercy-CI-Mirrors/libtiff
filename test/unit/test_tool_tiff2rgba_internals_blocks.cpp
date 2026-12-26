/*
 * In-process tests of blocks.c of tiff2rgba: the conversion by strip and by
 * tile, with partial and edge blocks, the failures, and the places where the
 * tool exits.
 *
 * The two exits for a row buffer of no size are not reached: the size of the
 * raster, which is at least that of a row, is checked first.
 */

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2rgba_internals.h"

using namespace tiff2rgbainternals;
using tifftest::capture;

namespace
{

using Conversion = int (*)(TIFF *, TIFF *);

class Tiff2rgbaInternalsBlocks : public Tiff2rgbaState
{
  protected:
    /* Run @p call from @p in to @p out, expecting @p result and @p errors on
     * standard error. */
    static void convert(Conversion call, TIFF *in, Written &out, int result = 1,
                        const std::string &errors = {})
    {
        int value = -1;
        const tifftest::Output output =
            capture([&] { value = call(in, out.tif()); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, errors);
    }
};

/* The rows per strip is read from the input, replacing what -r left; the
 * last strip holds one row. */
TEST_F(Tiff2rgbaInternalsBlocks, StripsAreThoseOfTheInput)
{
    tiff2rgba_rowsperstrip = 100;
    MemoryInput in("in.tif", {threeStrips()});
    Written out(4, 5);
    convert(tiff2rgba_cvt_by_strip, in.get(), out);
    EXPECT_EQ(tiff2rgba_rowsperstrip, 2U);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(tag32(out.tif(), TIFFTAG_ROWSPERSTRIP), 2U);
    ASSERT_EQ(TIFFNumberOfStrips(out.tif()), 3U);
    EXPECT_EQ(TIFFGetStrileByteCount(out.tif(), 0), 32U);
    EXPECT_EQ(TIFFGetStrileByteCount(out.tif(), 2), 16U);
    EXPECT_EQ(samples(out.tif()), opaque(rampRgb(20)));
}

/* -n does not change what is written by blocks: four bytes to a pixel, into
 * an output of three samples.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(Tiff2rgbaInternalsBlocks, NoAlphaStillWritesFourBytesToAPixel)
{
    tiff2rgba_no_alpha = 1;
    MemoryInput in("in.tif", {threeStrips()});
    Written out(4, 5, 3);
    convert(tiff2rgba_cvt_by_strip, in.get(), out);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(TIFFGetStrileByteCount(out.tif(), 0), 32U);
    EXPECT_EQ(TIFFGetStrileByteCount(out.tif(), 2), 16U);
}

/* 40 by 24 in tiles of 16: three tiles across and two down, those at the
 * right and bottom edges holding less than a tile of the image. */
TEST_F(Tiff2rgbaInternalsBlocks, EdgeTilesAreWritten)
{
    const Bytes rgb = rampRgb(size_t{40} * 24);
    MemoryInput in("in.tif", tiledFileBytes(rgbImage(40, 24, rgb), 16, 16));
    Written out(40, 24);
    convert(tiff2rgba_cvt_by_tile, in.get(), out);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(tag32(out.tif(), TIFFTAG_TILEWIDTH), 16U);
    EXPECT_EQ(tag32(out.tif(), TIFFTAG_TILELENGTH), 16U);
    EXPECT_EQ(TIFFNumberOfTiles(out.tif()), 6U);
    EXPECT_EQ(samples(out.tif()), opaque(rgb));
}

TEST_F(Tiff2rgbaInternalsBlocks, AnInputWithoutTilesIsRefusedByTile)
{
    MemoryInput in("in.tif", {threeStrips()});
    Written out(4, 5);
    convert(tiff2rgba_cvt_by_tile, in.get(), out, 0,
            "in.tif: Source image not tiled.\n");
}

TEST_F(Tiff2rgbaInternalsBlocks, AnInputWithoutRowsPerStripIsRefusedByStrip)
{
    /* "c": the library gives a chopped strip a RowsPerStrip */
    Image image = rgbImage(4, 5, rampRgb(20));
    image.omit = {TIFFTAG_ROWSPERSTRIP};
    MemoryInput in("in.tif", tiffcmptool::fileBytes({image}), "rc");
    Written out(4, 5);
    convert(tiff2rgba_cvt_by_strip, in.get(), out, 0,
            "in.tif: Source image not in strips.\n");
}

/* A tile size which is not a multiple of 16 is read, but cannot be set on
 * the output, so writing the first tile fails. */
TEST_F(Tiff2rgbaInternalsBlocks, ANonstandardTileSizeCannotBeWritten)
{
    MemoryInput in("in.tif", tiledFileBytes(rgbImage(8, 8, rampRgb(64)), 8, 8));
    Written out(8, 8);
    int value = -1;
    const tifftest::Output output =
        capture([&] { value = tiff2rgba_cvt_by_tile(in.get(), out.tif()); });
    EXPECT_EQ(value, 0);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "");
    EXPECT_TRUE(out.library().errorsContain("Can not write tiles"));
}

TEST_F(Tiff2rgbaInternalsBlocks, ATruncatedBlockFails)
{
    {
        MemoryInput in("in.tif", {truncated(rgbImage(4, 5, rampRgb(20)), 1)});
        Written out(4, 5);
        convert(tiff2rgba_cvt_by_strip, in.get(), out, 0);
        EXPECT_TRUE(in.library().errorsContain("Read error"));
    }
    const Image image = rgbImage(32, 16, rampRgb(size_t{32} * 16));
    MemoryInput in("in.tif", tiledFileBytes(image, 16, 16, 1));
    Written out(32, 16);
    convert(tiff2rgba_cvt_by_tile, in.get(), out, 0);
    EXPECT_TRUE(in.library().errorsContain("Read error"));
}

TEST_F(Tiff2rgbaInternalsBlocks, AFailedWriteFails)
{
    {
        MemoryInput in("in.tif", {threeStrips()});
        Written out(4, 5);
        out.memory().failWritesAfter(0);
        convert(tiff2rgba_cvt_by_strip, in.get(), out, 0);
        out.memory().resetFaults();
    }
    MemoryInput in("in.tif",
                   tiledFileBytes(rgbImage(32, 16, rampRgb(512)), 16, 16));
    Written out(32, 16);
    out.memory().failWritesAfter(0);
    convert(tiff2rgba_cvt_by_tile, in.get(), out, 0);
    out.memory().resetFaults();
}

#ifdef GTEST_HAS_DEATH_TEST

using Tiff2rgbaInternalsBlocksDeathTest = Tiff2rgbaState;

/* The handles of a death test report to standard error, and are never
 * closed, as the tool exits. */
TIFF *reporting(tifftest::MemoryTiff &memory, const char *mode)
{
    TIFF *const tif = memory.open(mode);
    if (tif == nullptr)
    {
        std::exit(4);
    }
    TIFFSetFileName(tif, "in.tif");
    return tif;
}

/* Run @p call on a handle open for writing, which holds the tags which
 * @p set gives it and stands for the input; the call must end the program
 * with @p message after the marker. */
template <typename Set>
void expectExit(Conversion call, const Set &set, const std::string &message)
{
    EXPECT_EXIT(
        {
            tifftest::MemoryTiff memory;
            tifftest::MemoryTiff output;
            TIFF *const in = reporting(memory, "w");
            set(in);
            TIFF *const out = reporting(output, "w");
            std::fputs("calling\n", stderr);
            call(in, out);
            std::exit(3);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE), message);
}

void setSize(TIFF *tif, uint32_t width, uint32_t length)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length);
}

/* A file with a tile length of 0 is refused when it is opened, but a handle
 * open for writing takes it. */
TEST_F(Tiff2rgbaInternalsBlocksDeathTest, ATileLengthOfZeroExits)
{
    TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER();
    expectExit(
        tiff2rgba_cvt_by_tile,
        [](TIFF *tif)
        {
            setSize(tif, 4, 2);
            TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
            TIFFSetField(tif, TIFFTAG_TILELENGTH, 0);
        },
        "calling\nin.tif: Invalid zero tile length");
}

/* A tile width of 0 gives a raster of no size, which exits without a
 * message. */
TEST_F(Tiff2rgbaInternalsBlocksDeathTest, ATileWidthOfZeroExitsSilently)
{
    TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER();
    expectExit(
        tiff2rgba_cvt_by_tile,
        [](TIFF *tif)
        {
            setSize(tif, 4, 2);
            TIFFSetField(tif, TIFFTAG_TILEWIDTH, 0);
            TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
        },
        "^calling\n$");
}

TEST_F(Tiff2rgbaInternalsBlocksDeathTest, ATileRasterWhichOverflowsExits)
{
    TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER();
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow earlier with a 32-bit tmsize_t";
    }
    expectExit(
        tiff2rgba_cvt_by_tile,
        [](TIFF *tif)
        {
            setSize(tif, 4, 2);
            TIFFSetField(tif, TIFFTAG_TILEWIDTH, 1U << 31);
            TIFFSetField(tif, TIFFTAG_TILELENGTH, 1U << 31);
        },
        "calling\nraster buffer: Integer overflow in raster buffer");
}

TEST_F(Tiff2rgbaInternalsBlocksDeathTest, AStripRasterWhichOverflowsExits)
{
    TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER();
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow earlier with a 32-bit tmsize_t";
    }
    expectExit(
        tiff2rgba_cvt_by_strip,
        [](TIFF *tif)
        {
            /* 2^31 pixels by 2^31 rows of 4 bytes */
            setSize(tif, 1U << 31, 1);
            TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1U << 31);
        },
        "calling\nraster buffer: Integer overflow in raster buffer");
}

/* The library refuses a RowsPerStrip of 0, from a file and from
 * TIFFSetField(), so the input's tag methods give it. */
TIFFVGetMethod plainGetField = nullptr;

int zeroRowsPerStrip(TIFF *tif, uint32_t tag, va_list ap)
{
    if (tag == TIFFTAG_ROWSPERSTRIP)
    {
        *va_arg(ap, uint32_t *) = 0;
        return 1;
    }
    return plainGetField(tif, tag, ap);
}

TEST_F(Tiff2rgbaInternalsBlocksDeathTest, ZeroRowsPerStripExits)
{
    TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER();
    expectExit(
        tiff2rgba_cvt_by_strip,
        [](TIFF *tif)
        {
            setSize(tif, 4, 2);
            TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 2);
            TIFFTagMethods *const methods = TIFFAccessTagMethods(tif);
            plainGetField = methods->vgetfield;
            methods->vgetfield = zeroRowsPerStrip;
        },
        "calling\nin.tif: Invalid zero rows per strip");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
