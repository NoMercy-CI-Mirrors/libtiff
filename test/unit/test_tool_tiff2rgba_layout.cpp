/*
 * Black-box tests of where tiff2rgba puts the pixels: each Orientation in the
 * three conversion paths, strips and tiles which are not full, the rows per
 * strip and the size of the tiles of the output.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tool_tiff2rgba.h"

using namespace tiff2rgbatool;

namespace
{

/* The colour of the pixel (x, y) of the pattern images. */
void patternPixel(uint32_t x, uint32_t y, uint8_t *rgb)
{
    rgb[0] = static_cast<uint8_t>(x * 7 + 1);
    rgb[1] = static_cast<uint8_t>(y * 11 + 2);
    rgb[2] = static_cast<uint8_t>(x + y);
}

/* A width by length RGB image of the pattern. */
Image pattern(uint32_t width, uint32_t length)
{
    Bytes rgb(size_t{width} * length * 3);
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            patternPixel(x, y, &rgb[(size_t{y} * width + x) * 3]);
        }
    }
    return rgbImage(width, length, rgb);
}

/* How an output pixel is found in the input: mirrored within a span of
 * @p spanX columns, and of @p spanY rows, the spans starting at multiples of
 * their size.  A span of the image's size mirrors the whole image. */
struct Mirror
{
    bool x = false;
    bool y = false;
    uint32_t spanX = 0;
    uint32_t spanY = 0;
};

uint32_t mirrored(uint32_t at, uint32_t span, uint32_t size)
{
    const uint32_t first = at / span * span;
    const uint32_t last = std::min(size, first + span) - 1;
    return last - (at - first);
}

/* The RGBA samples of a width by length pattern image written as
 * @p mirror says. */
Bytes patternOut(uint32_t width, uint32_t length, const Mirror &mirror = {})
{
    Bytes out(size_t{width} * length * 4);
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            uint8_t *const at = &out[(size_t{y} * width + x) * 4];
            patternPixel(mirror.x ? mirrored(x, mirror.spanX, width) : x,
                         mirror.y ? mirrored(y, mirror.spanY, length) : y, at);
            at[3] = 255;
        }
    }
    return out;
}

/* Whether the reader mirrors columns and rows for @p orientation.  The four
 * values which would transpose the image (5 to 8) are treated as 1 to 4. */
bool mirrorsColumns(uint16_t orientation)
{
    const uint16_t flip = static_cast<uint16_t>((orientation - 1) % 4 + 1);
    return flip == ORIENTATION_TOPRIGHT || flip == ORIENTATION_BOTRIGHT;
}

bool mirrorsRows(uint16_t orientation)
{
    const uint16_t flip = static_cast<uint16_t>((orientation - 1) % 4 + 1);
    return flip == ORIENTATION_BOTRIGHT || flip == ORIENTATION_BOTLEFT;
}

/* The run succeeded; its messages hold the rotation warning for the values
 * which the reader cannot rotate, and nothing otherwise. */
testing::AssertionResult converted(const ToolResult &result,
                                   uint16_t orientation)
{
    if (result.exitCode != 0 || !result.output.empty())
    {
        return testing::AssertionFailure()
               << "status " << result.exitCode << "\n"
               << result.errors;
    }
    const bool warned = tifftest::contains(
        result.errors, "TIFFRGBAImage cannot rotate but only flip");
    if (orientation > ORIENTATION_BOTLEFT ? !warned : !result.errors.empty())
    {
        return testing::AssertionFailure() << result.errors;
    }
    return testing::AssertionSuccess();
}

class Tiff2RgbaOrientation : public testing::TestWithParam<uint16_t>
{
};

/* Without -b the output is mirrored as a whole, and says it is top left.
 * For 5 to 8 it is not transposed as the input tag asks, though the output's
 * tag says top left.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2RgbaOrientation, WholeImageIsMirrored)
{
    const uint16_t orientation = GetParam();
    const Files files;
    Image image = oriented(pattern(8, 4), orientation);
    image.rowsPerStrip = 2;
    files.write({image});
    EXPECT_TRUE(converted(files.run(uncompressed()), orientation));
    EXPECT_EQ(tag16(files.out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(samples(files.out), patternOut(8, 4,
                                             {mirrorsColumns(orientation),
                                              mirrorsRows(orientation), 8, 4}));
}

/* By strips the rows are mirrored within each strip and the strips stay in
 * place, so an input with its first row at the bottom comes out in neither
 * order when it has more than one strip.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2RgbaOrientation, ByStripsMirrorsEachStrip)
{
    const uint16_t orientation = GetParam();
    const Files files;
    Image image = oriented(pattern(8, 4), orientation);
    image.rowsPerStrip = 2;
    files.write({image});
    EXPECT_TRUE(converted(files.run(uncompressed({"-b"})), orientation));
    EXPECT_EQ(tag16(files.out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(samples(files.out), patternOut(8, 4,
                                             {mirrorsColumns(orientation),
                                              mirrorsRows(orientation), 8, 2}));
}

/* By tiles the columns and rows are mirrored within each tile.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2RgbaOrientation, ByTilesMirrorsEachTile)
{
    const uint16_t orientation = GetParam();
    const Files files;
    const Image image = oriented(pattern(32, 32), orientation);
    tifftest::writeBytes(files.in, tiledFileBytes(image, 16, 16));
    EXPECT_TRUE(converted(files.run(uncompressed({"-b"})), orientation));
    EXPECT_EQ(tag16(files.out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(tag32(files.out, TIFFTAG_TILEWIDTH), 16U);
    EXPECT_EQ(samples(files.out),
              patternOut(32, 32,
                         {mirrorsColumns(orientation), mirrorsRows(orientation),
                          16, 16}));
}

/* Without -b a tiled input is mirrored as a whole. */
TEST_P(Tiff2RgbaOrientation, WholeTiledImageIsMirrored)
{
    const uint16_t orientation = GetParam();
    const Files files;
    const Image image = oriented(pattern(32, 32), orientation);
    tifftest::writeBytes(files.in, tiledFileBytes(image, 16, 16));
    EXPECT_TRUE(converted(files.run(uncompressed()), orientation));
    EXPECT_EQ(samples(files.out),
              patternOut(32, 32,
                         {mirrorsColumns(orientation), mirrorsRows(orientation),
                          32, 32}));
}

INSTANTIATE_TEST_SUITE_P(Orientations, Tiff2RgbaOrientation,
                         testing::Range(uint16_t{1}, uint16_t{9}));

/* ------------------------- partial blocks ---------------------------- */

TEST(Tiff2RgbaLayout, LastStripMayBeShort)
{
    const Files files;
    Image image = pattern(4, 5);
    image.rowsPerStrip = 2;
    /* strips of 2, 2 and 1 rows of 12 bytes, after the header */
    image.entries = {
        arrayEntry(TIFFTAG_STRIPOFFSETS, TIFF_LONG, {8, 32, 56}),
        arrayEntry(TIFFTAG_STRIPBYTECOUNTS, TIFF_LONG, {24, 24, 12})};
    files.write({image});
    for (const std::vector<std::string> &more :
         {std::vector<std::string>{}, std::vector<std::string>{"-b"}})
    {
        ASSERT_TRUE(quiet(files.run(uncompressed(more))));
        EXPECT_EQ(samples(files.out), patternOut(4, 5));
    }
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 2U);
}

/* 20 by 18 pixels in tiles of 16 by 16: the tiles of the right and bottom
 * edges are partly outside the image. */
TEST(Tiff2RgbaLayout, EdgeTilesArePartlyOutside)
{
    const Files files;
    tifftest::writeBytes(files.in, tiledFileBytes(pattern(20, 18), 16, 16));
    for (const std::vector<std::string> &more :
         {std::vector<std::string>{}, std::vector<std::string>{"-b"}})
    {
        ASSERT_TRUE(quiet(files.run(uncompressed(more))));
        EXPECT_EQ(samples(files.out), patternOut(20, 18));
    }
    EXPECT_EQ(tag32(files.out, TIFFTAG_TILEWIDTH), 16U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_TILELENGTH), 16U);
}

/* A tile size which is not a multiple of 16 is read with a warning and
 * converted without -b; with -b the output cannot be given that size, so the
 * tile write fails. */
TEST(Tiff2RgbaLayout, NonstandardTileSizeFailsByTiles)
{
    const Files files;
    tifftest::writeBytes(files.in, tiledFileBytes(pattern(16, 8), 8, 8));
    const ToolResult whole = files.run(uncompressed());
    EXPECT_EQ(whole.exitCode, 0) << whole.errors;
    EXPECT_TRUE(tifftest::contains(whole.errors, "Nonstandard tile width 8"));
    EXPECT_EQ(samples(files.out), patternOut(16, 8));
    const ToolResult byTiles = files.run(uncompressed({"-b"}));
    EXPECT_TRUE(tifftest::failsWith(byTiles, 1,
                                    "Can not write tiles to a striped image"));
    EXPECT_TRUE(
        tifftest::contains(byTiles.errors, "Bad value 8 for \"TileWidth\""));
    EXPECT_FALSE(tifftest::fileExists(files.out));
}

/* ------------------------- rows per strip ---------------------------- */

/* The library's default rows per strip of an RGBA image @p width pixels
 * wide. */
uint32_t defaultRows(uint32_t width)
{
    tifftest::MemoryTiff memory;
    TIFF *tif = memory.open("w");
    if (tif == nullptr)
    {
        return 0;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 24U);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 4);
    const uint32_t rows = TIFFDefaultStripSize(tif, 0);
    TIFFClose(tif);
    return rows;
}

/* -r and -t set the rows per strip without -b.  0 and values of 2^31 or
 * more are taken as the default by the library. */
TEST(Tiff2RgbaLayout, RowsPerStrip)
{
    const Files files;
    files.write({pattern(4, 24)});
    const uint32_t byDefault = defaultRows(4);
    const std::pair<const char *, uint32_t> cases[] = {
        {"1", 1},
        {"5", 5},
        {"24", 24},
        {"2147483647", 2147483647U},
        {"0", byDefault},
        {"-1", byDefault},
        {"4294967295", byDefault}};
    for (const auto &value : cases)
    {
        for (const char *option : {"-r", "-t"})
        {
            ASSERT_TRUE(quiet(files.run(uncompressed({option, value.first}))));
            EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), value.second)
                << option << " " << value.first;
            EXPECT_EQ(samples(files.out), patternOut(4, 24))
                << option << " " << value.first;
        }
    }
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), byDefault);
}

/* By strips the output keeps the input's rows per strip and -r is ignored;
 * by tiles -r is ignored too. */
TEST(Tiff2RgbaLayout, ByBlockIgnoresRowsPerStrip)
{
    const Files files;
    Image image = pattern(4, 6);
    image.rowsPerStrip = 3;
    files.write({image});
    ASSERT_TRUE(quiet(files.run(uncompressed({"-b", "-r", "1"}))));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 3U);
    EXPECT_EQ(samples(files.out), patternOut(4, 6));
    tifftest::writeBytes(files.in, tiledFileBytes(pattern(16, 16), 16, 16));
    ASSERT_TRUE(quiet(files.run(uncompressed({"-b", "-r", "1"}))));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 0U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_TILELENGTH), 16U);
}

/* The default rows per strip is worked out for the first image converted,
 * and then used for all the later ones. */
TEST(Tiff2RgbaLayout, DefaultRowsPerStripOfTheFirstImageIsKept)
{
    const Files files;
    files.write({pattern(4, 3), pattern(1000, 3)});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 0), defaultRows(4));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 1), defaultRows(4));
    files.write({pattern(1000, 3), pattern(4, 3)});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 0), defaultRows(1000));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 1), defaultRows(1000));
    EXPECT_NE(defaultRows(4), defaultRows(1000));
}

/* -b needs RowsPerStrip in the file: a compressed input without it, one
 * strip, is converted without -b and refused with it.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaLayout, ByStripsRefusesAnInputWithoutRowsPerStrip)
{
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    Image image = eight();
    image.data.assign(26, 0);
    image.data[0] = 11;
    image.data[13] = 11;
    const Bytes rgb = eightRgb();
    std::copy_n(rgb.begin(), 12, image.data.begin() + 1);
    std::copy_n(rgb.begin() + 12, 12, image.data.begin() + 14);
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
    image.omit = {TIFFTAG_ROWSPERSTRIP};
    files.write({image});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(samples(files.out), opaque(rgb));
    EXPECT_TRUE(
        tifftest::ranExactly(files.run(uncompressed({"-b"})), 1, "",
                             files.in + ": Source image not in strips.\n"));
    EXPECT_FALSE(tifftest::fileExists(files.out));
}

} /* namespace */
