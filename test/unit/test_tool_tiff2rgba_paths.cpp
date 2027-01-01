/*
 * Black-box tests of the three conversion paths of tiff2rgba (the whole image
 * at once, -b by strips and -b by tiles) for each kind of input, and of -n,
 * which drops the alpha sample, and -B, the background it composites against.
 *
 * Every input repeats a block of 4 by 2 pixels, given with the RGBA pixels
 * which tiff2rgba writes for it: the RGBA reader's conversion, the alpha of
 * an unassociated-alpha input being multiplied in as (v * a + 127) / 255, a
 * 16-bit RGB sample reduced as (v + 128) / 257, a 16-bit grey sample and a
 * 16-bit colour map value by their high byte.  The rows of the block differ,
 * so that a row written out of place is seen.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ostream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2rgba.h"

using namespace tiff2rgbatool;

namespace
{

/* One kind of input. */
struct Case
{
    const char *name;
    uint16_t bits;
    uint16_t samples;
    uint16_t photometric;
    uint16_t planar;
    std::vector<uint32_t> block; /* 8 pixels of samples values each */
    std::vector<Entry> entries;
    Bytes rgba;                    /* the 8 output pixels */
    int tolerance = 0;             /* for each output sample */
    const char *warning = nullptr; /* expected among the messages */
};

void PrintTo(const Case &what, std::ostream *out) { *out << what.name; }

/* A grey block of @p values, output as @p grey, opaque. */
Bytes greyOut(const std::vector<uint8_t> &grey)
{
    Bytes rgb(grey.size() * 3);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = grey[i / 3];
    }
    return opaque(rgb);
}

std::vector<uint32_t> values(const Bytes &bytes)
{
    return std::vector<uint32_t>(bytes.begin(), bytes.end());
}

/* Four colours of each row, each with an alpha sample, as unassociated
 * alpha.  Some colours exceed their alpha, so these are not valid
 * associated-alpha pixels: rgbaPremultiplied() serves for those. */
std::vector<uint32_t> rgbaBlock()
{
    return {200, 100, 50,  128, 200, 100, 50,  0,   200, 100, 50,
            255, 100, 100, 100, 64,  10,  20,  30,  255, 90,  80,
            70,  77,  1,   2,   3,   4,   255, 255, 255, 1};
}

/* rgbaBlock() premultiplied as (v * a + 127) / 255. */
Bytes rgbaPremultiplied()
{
    return {100, 50, 25, 128, 0,  0,  0,  0,  200, 100, 50, 255, 25, 25, 25, 64,
            10,  20, 30, 255, 27, 24, 21, 77, 0,   0,   0,  4,   1,  1,  1,  1};
}

std::vector<Entry> extraSamples(uint16_t meaning)
{
    return {shortEntry(TIFFTAG_EXTRASAMPLES, {meaning})};
}

/* A 16-bit colour map of 256 entries, the first eight with distinct high and
 * low bytes. */
ColourMap map16() { return rampMap(0x1234, 0x2345, 0x3456, 65536); }

/* An 8-bit colour map, whose entry i is (i, 3i, 7i) modulo 256. */
ColourMap map8() { return rampMap(1, 3, 7, 256); }

/* The output pixels of indices 0 to 7 of @p map, each value reduced by
 * @p shift bits. */
Bytes mapped(const ColourMap &map, int shift)
{
    Bytes rgb(24);
    for (size_t i = 0; i < 8; i++)
    {
        rgb[3 * i] = static_cast<uint8_t>(map.red[i] >> shift);
        rgb[3 * i + 1] = static_cast<uint8_t>(map.green[i] >> shift);
        rgb[3 * i + 2] = static_cast<uint8_t>(map.blue[i] >> shift);
    }
    return opaque(rgb);
}

std::vector<Case> cases()
{
    const std::vector<uint32_t> rgb = values(eightRgb());
    const std::vector<uint32_t> rgba = rgbaBlock();
    const std::vector<uint32_t> indices = {0, 1, 2, 3, 4, 5, 6, 7};
    const std::vector<uint32_t> grey = {0, 1, 127, 128, 254, 255, 33, 90};
    const std::vector<uint32_t> grey16 = {0,      0x00FF, 0x0100, 0x1234,
                                          0x7FFF, 0x8000, 0xFEFF, 0xFFFF};
    const std::vector<uint32_t> rgb16 = {
        0,      0x00FF, 0x0180, 0x1234, 0x7FFF, 0x8000, 0xFEFF, 0xFFFF,
        0x0101, 128,    129,    385,    386,    40000,  50000,  60000,
        0,      0,      0,      0xFFFF, 0xFFFF, 0xFFFF, 257,    514};
    /* (v + 128) / 257 of rgb16 */
    const Bytes rgb16Out = {0, 1, 1, 18,  127, 128, 254, 255,
                            1, 0, 1, 1,   2,   156, 195, 233,
                            0, 0, 0, 255, 255, 255, 1,   2};
    /* Neutral chroma gives the luma; Cr 228 with Y 100 gives
     * (100 + 1.402 * 100, 100 - 0.714 * 100, 100), with one step of
     * rounding. */
    const std::vector<uint32_t> ycbcr = {
        0,   128, 128, 80,  128, 128, 200, 128, 128, 255, 128, 128,
        100, 128, 228, 100, 128, 128, 16,  128, 128, 235, 128, 128};
    const Bytes ycbcrOut = {0,   0,   0,   255, 80,  80,  80,  255,
                            200, 200, 200, 255, 255, 255, 255, 255,
                            240, 29,  100, 255, 100, 100, 100, 255,
                            16,  16,  16,  255, 235, 235, 235, 255};

    return {
        {"Rgb",
         8,
         3,
         PHOTOMETRIC_RGB,
         PLANARCONFIG_CONTIG,
         rgb,
         {},
         opaque(eightRgb())},
        {"RgbSeparate",
         8,
         3,
         PHOTOMETRIC_RGB,
         PLANARCONFIG_SEPARATE,
         rgb,
         {},
         opaque(eightRgb())},
        {"RgbaAssociated", 8, 4, PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG,
         values(rgbaPremultiplied()), extraSamples(EXTRASAMPLE_ASSOCALPHA),
         rgbaPremultiplied()},
        {"RgbaUnassociated", 8, 4, PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG, rgba,
         extraSamples(EXTRASAMPLE_UNASSALPHA), rgbaPremultiplied()},
        {"MinIsBlack",
         8,
         1,
         PHOTOMETRIC_MINISBLACK,
         PLANARCONFIG_CONTIG,
         grey,
         {},
         greyOut({0, 1, 127, 128, 254, 255, 33, 90})},
        {"MinIsWhite",
         8,
         1,
         PHOTOMETRIC_MINISWHITE,
         PLANARCONFIG_CONTIG,
         grey,
         {},
         greyOut({255, 254, 128, 127, 1, 0, 222, 165})},
        {"Bilevel",
         1,
         1,
         PHOTOMETRIC_MINISBLACK,
         PLANARCONFIG_CONTIG,
         {1, 0, 0, 1, 0, 1, 1, 0},
         {},
         greyOut({255, 0, 0, 255, 0, 255, 255, 0})},
        {"BilevelMinIsWhite",
         1,
         1,
         PHOTOMETRIC_MINISWHITE,
         PLANARCONFIG_CONTIG,
         {1, 0, 0, 1, 0, 1, 1, 0},
         {},
         greyOut({0, 255, 255, 0, 255, 0, 0, 255})},
        {"Grey16",
         16,
         1,
         PHOTOMETRIC_MINISBLACK,
         PLANARCONFIG_CONTIG,
         grey16,
         {},
         greyOut({0, 0, 1, 18, 127, 128, 254, 255})},
        {"Rgb16",
         16,
         3,
         PHOTOMETRIC_RGB,
         PLANARCONFIG_CONTIG,
         rgb16,
         {},
         opaque(rgb16Out)},
        {"Palette16",
         8,
         1,
         PHOTOMETRIC_PALETTE,
         PLANARCONFIG_CONTIG,
         indices,
         {colourMapEntry(map16())},
         mapped(map16(), 8)},
        {"Palette8",
         8,
         1,
         PHOTOMETRIC_PALETTE,
         PLANARCONFIG_CONTIG,
         indices,
         {colourMapEntry(map8())},
         mapped(map8(), 0),
         0,
         "Assuming 8-bit colormap"},
        {"Ycbcr",
         8,
         3,
         PHOTOMETRIC_YCBCR,
         PLANARCONFIG_CONTIG,
         ycbcr,
         {shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1})},
         ycbcrOut,
         1},
    };
}

enum class Path
{
    whole,      /* 4 by 4 pixels in strips of 2 rows */
    strips,     /* the same, with -b */
    wholeTiled, /* one tile of 16 by 16, without -b */
    tiles       /* the same, with -b */
};

const char *pathName(Path path)
{
    switch (path)
    {
        case Path::whole:
            return "Whole";
        case Path::strips:
            return "ByStrips";
        case Path::wholeTiled:
            return "WholeTiled";
        default:
            return "ByTiles";
    }
}

bool isTiledPath(Path path)
{
    return path == Path::wholeTiled || path == Path::tiles;
}

uint32_t side(Path path) { return isTiledPath(path) ? 16 : 4; }

/* The input of @p what which repeats its block over @p size by @p size. */
Image input(const Case &what, Path path)
{
    const uint32_t size = side(path);
    const size_t samples = what.samples;
    std::vector<uint32_t> all(size_t{size} * size * samples);
    for (size_t y = 0; y < size; y++)
    {
        for (size_t x = 0; x < size; x++)
        {
            for (size_t s = 0; s < samples; s++)
            {
                all[(y * size + x) * samples + s] =
                    what.block[((y % 2) * 4 + x % 4) * samples + s];
            }
        }
    }
    Image image;
    image.width = size;
    image.length = size;
    image.bits = what.bits;
    image.samples = what.samples;
    image.photometric = what.photometric;
    image.planar = what.planar;
    image.data = packSamples(all, size * samples, what.bits);
    if (what.planar == PLANARCONFIG_SEPARATE)
    {
        image.data = toPlanes(image.data, samples);
    }
    image.entries = what.entries;
    if (isTiledPath(path))
    {
        image.tiled = true;
    }
    else
    {
        image.rowsPerStrip = 2;
    }
    return image;
}

/* The block @p rgba repeated over @p size by @p size. */
Bytes repeated(const Bytes &rgba, uint32_t size)
{
    Bytes out(size_t{size} * size * 4);
    for (size_t y = 0; y < size; y++)
    {
        for (size_t x = 0; x < size; x++)
        {
            for (size_t c = 0; c < 4; c++)
            {
                out[(y * size + x) * 4 + c] =
                    rgba[((y % 2) * 4 + x % 4) * 4 + c];
            }
        }
    }
    return out;
}

/* Each sample of @p got is within @p tolerance of @p expected. */
testing::AssertionResult within(const Bytes &got, const Bytes &expected,
                                int tolerance)
{
    if (got.size() != expected.size())
    {
        return testing::AssertionFailure()
               << got.size() << " samples, not " << expected.size();
    }
    for (size_t i = 0; i < got.size(); i++)
    {
        if (std::abs(int{got[i]} - int{expected[i]}) > tolerance)
        {
            return testing::AssertionFailure()
                   << "sample " << i << " is " << int{got[i]} << ", not "
                   << int{expected[i]};
        }
    }
    return testing::AssertionSuccess();
}

/* Write the input of @p what for @p path to the input of @p files. */
void writeInput(const Files &files, const Case &what, Path path)
{
    const Image image = input(what, path);
    files.write({image});
}

/* The options of @p path, followed by @p more, writing uncompressed. */
std::vector<std::string> options(Path path, std::vector<std::string> more = {})
{
    if (path == Path::strips || path == Path::tiles)
    {
        more.emplace(more.begin(), "-b");
    }
    return uncompressed(more);
}

class Tiff2RgbaPaths : public testing::TestWithParam<std::tuple<Case, Path>>
{
};

TEST_P(Tiff2RgbaPaths, WritesTheRgbaPixels)
{
    const Case &what = std::get<0>(GetParam());
    const Path path = std::get<1>(GetParam());
    const Files files;
    writeInput(files, what, path);
    const ToolResult result = files.run(options(path));
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.output, "");
    if (what.warning == nullptr)
    {
        EXPECT_EQ(result.errors, "");
    }
    else
    {
        EXPECT_TRUE(tifftest::contains(result.errors, what.warning))
            << result.errors;
    }
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 4);
    EXPECT_EQ(tag16(files.out, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    /* The output is tiled only when a tiled input is read by tiles. */
    EXPECT_EQ(tag32(files.out, TIFFTAG_TILEWIDTH),
              path == Path::tiles ? 16U : 0U);
    EXPECT_TRUE(within(samples(files.out), repeated(what.rgba, side(path)),
                       what.tolerance));
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Tiff2RgbaPaths,
    testing::Combine(testing::ValuesIn(cases()),
                     testing::Values(Path::whole, Path::strips,
                                     Path::wholeTiled, Path::tiles)),
    [](const testing::TestParamInfo<std::tuple<Case, Path>> &info)
    {
        std::string name = std::get<0>(info.param).name;
        name += pathName(std::get<1>(info.param));
        return name;
    });

/* ------------------------------ -n and -B ---------------------------- */

/* Composite the RGBA pixels @p rgba against @p background as the tool does
 * without -b: each colour (c * a + background * (255 - a)) / 255,
 * truncated, and the alpha dropped. */
Bytes composite(const Bytes &rgba, uint32_t background)
{
    Bytes rgb(rgba.size() / 4 * 3);
    for (size_t i = 0; i < rgba.size() / 4; i++)
    {
        const uint32_t a = rgba[4 * i + 3];
        for (size_t c = 0; c < 3; c++)
        {
            rgb[3 * i + c] = static_cast<uint8_t>(
                (rgba[4 * i + c] * a + background * (255 - a)) / 255);
        }
    }
    return rgb;
}

Case rgbaCase(uint16_t meaning)
{
    for (Case &what : cases())
    {
        if (what.name == std::string(meaning == EXTRASAMPLE_ASSOCALPHA
                                         ? "RgbaAssociated"
                                         : "RgbaUnassociated"))
        {
            return what;
        }
    }
    return {};
}

/* Without -b, -n composites the reader's colours, which are already
 * multiplied by alpha, and multiplies them by alpha again: a colour of 100
 * with associated alpha 128 over black gives 50, not 100.  The background
 * given by -B is used for every input, whatever its alpha.
 * See issue #1321. */
TEST(Tiff2RgbaPaths, NoAlphaAppliesAlphaASecondTime)
{
    for (const uint16_t meaning :
         {uint16_t{EXTRASAMPLE_ASSOCALPHA}, uint16_t{EXTRASAMPLE_UNASSALPHA}})
    {
        const Case what = rgbaCase(meaning);
        for (const Path path : {Path::whole, Path::wholeTiled})
        {
            for (const uint32_t background : {0U, 255U, 7U})
            {
                const Files files;
                writeInput(files, what, path);
                const std::vector<std::string> more =
                    background == 0
                        ? std::vector<std::string>{"-n"}
                        : std::vector<std::string>{"-n", "-B",
                                                   std::to_string(background)};
                ASSERT_TRUE(quiet(files.run(options(path, more))));
                EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
                EXPECT_EQ(tag16(files.out, TIFFTAG_EXTRASAMPLES), 0xFFFF);
                EXPECT_EQ(
                    samples(files.out),
                    composite(repeated(what.rgba, side(path)), background))
                    << what.name << " " << pathName(path) << " " << background;
            }
        }
    }
    /* the first pixel of the associated block, over black and white */
    EXPECT_EQ(composite({100, 50, 25, 128}, 0), (Bytes{50, 25, 12}));
    EXPECT_EQ(composite({100, 50, 25, 128}, 255), (Bytes{177, 152, 139}));
}

/* Without -n, the background is not used. */
TEST(Tiff2RgbaPaths, BackgroundWithoutNoAlphaChangesNothing)
{
    const Case what = rgbaCase(EXTRASAMPLE_UNASSALPHA);
    for (const Path path : {Path::whole, Path::strips, Path::tiles})
    {
        const Files files;
        writeInput(files, what, path);
        ASSERT_TRUE(quiet(files.run(options(path, {"-B", "255"}))));
        EXPECT_EQ(samples(files.out), repeated(what.rgba, side(path)))
            << pathName(path);
    }
}

/* -B takes any integer and keeps its low eight bits.
 * See issue #1321. */
TEST(Tiff2RgbaPaths, BackgroundOutOfRangeIsReducedModulo256)
{
    const Case what = rgbaCase(EXTRASAMPLE_ASSOCALPHA);
    const std::pair<const char *, uint32_t> values[] = {
        {"-1", 255}, {"256", 0},          {"263", 7},
        {"-249", 7}, {"2147483647", 255}, {"-2147483648", 0}};
    for (const auto &value : values)
    {
        const Files files;
        writeInput(files, what, Path::whole);
        ASSERT_TRUE(
            quiet(files.run(options(Path::whole, {"-n", "-B", value.first}))));
        EXPECT_EQ(samples(files.out),
                  composite(repeated(what.rgba, 4), value.second))
            << value.first;
    }
}

/* The strips (rows of @p rows) or the one tile of an -b -n output hold the
 * first three quarters of the RGBA raster, read as three samples to a pixel.
 * Both conversions ignore -n and -B: a raster of 4 bytes a pixel is written
 * to an image which says 3. */
Bytes rasterReadAsRgb(const Bytes &rgba, uint32_t width, uint32_t length,
                      uint32_t rows)
{
    Bytes out(size_t{width} * length * 3);
    for (uint32_t top = 0; top < length; top += rows)
    {
        const size_t count = size_t{width} * std::min(rows, length - top) * 3;
        std::copy_n(
            rgba.begin() + static_cast<std::ptrdiff_t>(size_t{top} * width * 4),
            count,
            out.begin() + static_cast<std::ptrdiff_t>(size_t{top} * width * 3));
    }
    return out;
}

/* With -b, -n only changes SamplesPerPixel: the raster written still holds
 * four bytes a pixel.  By strips they are all written, so the strips are a
 * third longer than the tags allow; by tiles the tile is cut short.  The run
 * reports success and the image is garbled.
 * See issue #1321. */
TEST(Tiff2RgbaPaths, ByBlockNoAlphaWritesFourSamplesAsThree)
{
    const Case what = rgbaCase(EXTRASAMPLE_ASSOCALPHA);
    for (const Path path : {Path::strips, Path::tiles})
    {
        const uint32_t size = side(path);
        const uint32_t rows = path == Path::strips ? 2 : 16;
        for (const std::vector<std::string> &more :
             {std::vector<std::string>{"-n"},
              std::vector<std::string>{"-n", "-B", "255"}})
        {
            const Files files;
            writeInput(files, what, path);
            ASSERT_TRUE(quiet(files.run(options(path, more))));
            EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
            EXPECT_EQ(
                samples(files.out),
                rasterReadAsRgb(repeated(what.rgba, size), size, size, rows))
                << pathName(path);
        }
    }
    /* By strips of 2 rows of 4 pixels: 32 bytes stored for 24. */
    const Files files;
    writeInput(files, what, Path::strips);
    ASSERT_TRUE(quiet(files.run(options(Path::strips, {"-n"}))));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(TIFFStripSize(output.tif), 24);
    EXPECT_EQ(TIFFRawStripSize(output.tif, 0), 32);
    EXPECT_EQ(TIFFRawStripSize(output.tif, 1), 32);
}

} /* namespace */
