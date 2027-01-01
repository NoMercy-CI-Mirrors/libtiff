/*
 * Tests of the thumbnails which thumbnail computes: the box filter, the
 * contrast curves, the photometric of the input, and one thumbnail for each
 * directory.  The expected greys are worked out by thumbnailOf().
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_thumbnail.h"

using namespace thumbnailtool;
using tifftest::directoryCount;

namespace
{

/* Image width and height, and thumbnail width and height. */
using Case = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>;

std::string caseName(const testing::TestParamInfo<Case> &info)
{
    const auto &[imageWidth, imageHeight, width, height] = info.param;
    return std::to_string(imageWidth) + "x" + std::to_string(imageHeight) +
           "_to_" + std::to_string(width) + "x" + std::to_string(height);
}

class ThumbnailBoxFilter : public testing::TestWithParam<Case>
{
  protected:
    void SetUp() override
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    }
};

class ThumbnailScale : public NeedsPackBits
{
};

/* A row of eight windows of @p per pixels, of which the window k has k / 8 of
 * them set, and after them one of which all are set. */
Pixels steps(uint32_t per)
{
    Pixels pixels(size_t{9} * per);
    for (uint32_t window = 0; window < 9; window++)
    {
        for (uint32_t i = 0; i < window * per / 8; i++)
        {
            pixels[size_t{window} * per + i] = 1;
        }
    }
    return pixels;
}

/* The greys of steps(8) for a curve, min-is-white and min-is-black: the
 * levels of the windows are 0, 31, 63, 95, 127, 159, 191, 223 and 255. */
struct Ramp
{
    const char *name;
    Curve curve;
    Bytes minIsWhite;
    Bytes minIsBlack;
};

const std::vector<Ramp> &ramps()
{
    static const std::vector<Ramp> table = {
        {"linear",
         Curve::linear,
         {0, 30, 62, 94, 126, 159, 191, 223, 255},
         {255, 224, 192, 159, 127, 95, 63, 31, 0}},
        {"exp50",
         Curve::exp50,
         {0, 0, 0, 0, 0, 118, 134, 148, 255},
         {255, 149, 134, 118, 100, 0, 0, 0, 0}},
        {"exp60",
         Curve::exp60,
         {0, 0, 0, 0, 100, 118, 134, 148, 255},
         {255, 149, 134, 118, 100, 0, 0, 0, 0}},
        {"exp70",
         Curve::exp70,
         {0, 0, 0, 79, 100, 118, 134, 148, 255},
         {255, 149, 134, 118, 100, 79, 0, 0, 0}},
        {"exp80",
         Curve::exp80,
         {0, 0, 55, 79, 100, 118, 134, 148, 255},
         {255, 149, 134, 118, 100, 79, 56, 0, 0}},
        {"exp90",
         Curve::exp90,
         {0, 29, 55, 79, 100, 118, 134, 148, 255},
         {255, 149, 134, 118, 100, 79, 56, 30, 0}},
        {"exp",
         Curve::exp,
         {0, 29, 55, 79, 100, 118, 134, 148, 255},
         {255, 149, 134, 118, 100, 79, 56, 30, 0}},
    };
    return table;
}

/* A directory of @p width by @p height for each test of state between
 * directories. */
Image page(uint32_t width, uint32_t height, uint16_t photometric)
{
    return bilevel(width, height, scatter(width, height), photometric);
}

} // namespace

TEST_P(ThumbnailBoxFilter, AveragesTheWindows)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const auto &[imageWidth, imageHeight, width, height] = GetParam();
    const Files files;
    const Pixels pixels = scatter(imageWidth, imageHeight);
    ASSERT_TRUE(quiet(files.convert(bilevel(imageWidth, imageHeight, pixels),
                                    sized(width, height))));
    EXPECT_EQ(greys(files.out),
              thumbnailOf(pixels, imageWidth, imageHeight, width, height));
}

/* One column of the thumbnail covers from less than a byte to more than eight
 * whole bytes of the image. */
INSTANTIATE_TEST_SUITE_P(
    Small, ThumbnailBoxFilter,
    testing::Values(Case{8, 8, 8, 8}, Case{16, 4, 4, 2}, Case{13, 7, 5, 3},
                    Case{3, 2, 7, 5}, Case{1, 1, 3, 3}, Case{23, 5, 3, 2},
                    Case{9, 2, 1, 1}, Case{17, 2, 1, 1}, Case{25, 2, 1, 1},
                    Case{33, 2, 1, 1}, Case{41, 2, 1, 1}, Case{49, 2, 1, 1},
                    Case{57, 2, 1, 1}, Case{65, 2, 1, 1}, Case{73, 2, 1, 1},
                    Case{90, 2, 1, 1}, Case{200, 3, 2, 3}, Case{7, 20, 2, 3},
                    Case{40, 256, 3, 1}),
    caseName);

/* Every name which -c takes, with each photometric, on windows of which from
 * none to all of the pixels are set. */
TEST_F(ThumbnailScale, EachContrastCurve)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    for (const Ramp &ramp : ramps())
    {
        for (const bool minIsWhite : {true, false})
        {
            const uint16_t photometric =
                minIsWhite ? PHOTOMETRIC_MINISWHITE : PHOTOMETRIC_MINISBLACK;
            const std::vector<std::string> options = {"-w", "9",  "-h",
                                                      "1",  "-c", ramp.name};
            ASSERT_TRUE(quiet(
                files.convert(bilevel(72, 1, steps(8), photometric), options)));
            const Bytes &expected =
                minIsWhite ? ramp.minIsWhite : ramp.minIsBlack;
            EXPECT_EQ(greys(files.out), expected)
                << ramp.name << " " << minIsWhite;
            /* The reference arithmetic agrees. */
            EXPECT_EQ(
                thumbnailOf(steps(8), 72, 1, 9, 1, ramp.curve, minIsWhite),
                expected)
                << ramp.name << " " << minIsWhite;
        }
    }
}

/* Windows of 16 pixels with 1 and with 15 of them set, levels 15 and 239,
 * where the 90% and the pure exponential curves differ. */
TEST_F(ThumbnailScale, NinetyPercentAndPureExponentialDiffer)
{
    const Files files;
    Pixels pixels(32);
    pixels[0] = 1;
    for (size_t i = 16; i < 31; i++)
    {
        pixels[i] = 1;
    }
    const std::vector<std::tuple<const char *, uint16_t, Bytes>> cases = {
        {"exp90", PHOTOMETRIC_MINISWHITE, {0, 155}},
        {"exp", PHOTOMETRIC_MINISWHITE, {14, 155}},
        {"exp90", PHOTOMETRIC_MINISBLACK, {155, 0}},
        {"exp", PHOTOMETRIC_MINISBLACK, {155, 15}}};
    for (const auto &[name, photometric, expected] : cases)
    {
        ASSERT_TRUE(quiet(files.convert(bilevel(32, 1, pixels, photometric),
                                        {"-w", "2", "-h", "1", "-c", name})));
        EXPECT_EQ(greys(files.out), expected) << name << " " << photometric;
    }
}

/* The linear curve is not the identity: in single precision many levels come
 * out one grey lighter than the level itself.
 * See issue #1317. */
TEST_F(ThumbnailScale, LinearCurveLosesOneGreyAtManyLevels)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    /* A window of 255 pixels with k of them set has the level k. */
    Pixels pixels(size_t{255} * 4);
    const std::vector<uint32_t> set = {1, 31, 128, 129};
    for (size_t window = 0; window < set.size(); window++)
    {
        for (uint32_t i = 0; i < set[window]; i++)
        {
            pixels[window * 255 + i] = 1;
        }
    }
    ASSERT_TRUE(quiet(files.convert(bilevel(1020, 1, pixels), sized(4, 1))));
    EXPECT_EQ(greys(files.out), (Bytes{0, 30, 127, 129}));
}

/* An exponential curve jumps at the darkest level: a window all of whose 255
 * pixels are set is black, and one with 254 is a much lighter grey.
 * See issue #1317. */
TEST_F(ThumbnailScale, ExponentialCurveJumpsAtTheDarkestLevel)
{
    const Files files;
    Pixels pixels(size_t{255} * 2);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = i != 0 ? 1 : 0;
    }
    ASSERT_TRUE(quiet(files.convert(bilevel(510, 1, pixels),
                                    {"-w", "2", "-h", "1", "-c", "exp"})));
    EXPECT_EQ(greys(files.out), (Bytes{160, 255}));
}

/* The default curve is the linear one and the default size 216 by 274, here
 * larger than the image. */
TEST_F(ThumbnailScale, DefaultsEnlargeASmallImage)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    const Pixels pixels = scatter(10, 12);
    ASSERT_TRUE(quiet(files.convert(bilevel(10, 12, pixels))));
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 216U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 274U);
    EXPECT_EQ(greys(files.out), thumbnailOf(pixels, 10, 12, 216, 274));
}

/* A window of more than 256 rows is judged by its first 256 rows alone.
 * See issue #1317. */
TEST_F(ThumbnailScale, RowsBeyond256OfAWindowAreIgnored)
{
    const Files files;
    for (const uint32_t top : {0U, 1U})
    {
        Pixels pixels(size_t{8} * 1024);
        for (size_t i = 0; i < pixels.size(); i++)
        {
            pixels[i] = i < 8 * 256 ? top : 1 - top;
        }
        ASSERT_TRUE(
            quiet(files.convert(bilevel(8, 1024, pixels), sized(1, 1))));
        EXPECT_EQ(greys(files.out), (Bytes{static_cast<uint8_t>(top * 255)}));
        /* With two windows of 512 rows, the second starts at row 512. */
        ASSERT_TRUE(
            quiet(files.convert(bilevel(8, 1024, pixels), sized(1, 2))));
        EXPECT_EQ(greys(files.out),
                  (Bytes{static_cast<uint8_t>(top * 255),
                         static_cast<uint8_t>((1 - top) * 255)}));
    }
}

/* The rows of the strips follow one another, whatever the rows of the last
 * one: 11 rows of 3 bytes, in strips of 4, 4 and 3 rows. */
TEST_F(ThumbnailScale, RowsAreReadFromEveryStrip)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    const Pixels pixels = scatter(20, 11);
    const Bytes data = packSamples(pixels, 20, 1);
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const auto first = static_cast<uint32_t>(raw.addData(data.data(), 12));
    const auto second =
        static_cast<uint32_t>(raw.addData(data.data() + 12, 12));
    const auto third = static_cast<uint32_t>(raw.addData(data.data() + 24, 9));
    raw.addIfd({longEntry(TIFFTAG_IMAGEWIDTH, {20}),
                longEntry(TIFFTAG_IMAGELENGTH, {11}),
                shortEntry(TIFFTAG_BITSPERSAMPLE, {1}),
                shortEntry(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISWHITE}),
                longEntry(TIFFTAG_STRIPOFFSETS, {first, second, third}),
                longEntry(TIFFTAG_ROWSPERSTRIP, {4}),
                longEntry(TIFFTAG_STRIPBYTECOUNTS, {12, 12, 9})});
    tifftest::writeBytes(files.in, raw.bytes());
    ASSERT_TRUE(quiet(files.run(sized(6, 5))));
    EXPECT_EQ(greys(files.out), thumbnailOf(pixels, 20, 11, 6, 5));
    EXPECT_EQ(copiedRows(files.out), data);
}

/* The library reverses the bits of a FillOrder 2 image as it decodes it. */
TEST_F(ThumbnailScale, FillOrderTwoIsDecoded)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    const Pixels pixels = {1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    /* The bytes of the rows above with the first pixel in bit 0. */
    Image image = greyImage(8, 2, Bytes{0x07, 0x10}, PHOTOMETRIC_MINISWHITE, 1);
    image.entries = {shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB})};
    ASSERT_TRUE(quiet(files.convert(image, sized(2, 2))));
    EXPECT_EQ(greys(files.out), thumbnailOf(pixels, 8, 2, 2, 2));
}

/* One thumbnail in the main chain for each directory, each followed by the
 * copy of its image in a SubIFD, with the steps worked out again when the
 * width changes. */
TEST_F(ThumbnailScale, EveryDirectoryGetsAThumbnailAndACopy)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = {
        {24, 6}, {40, 9}, {40, 2}, {5, 30}};
    files.write({page(24, 6, PHOTOMETRIC_MINISWHITE),
                 page(40, 9, PHOTOMETRIC_MINISWHITE),
                 page(40, 2, PHOTOMETRIC_MINISWHITE),
                 page(5, 30, PHOTOMETRIC_MINISWHITE)});
    ASSERT_TRUE(quiet(files.run(sized(5, 4))));
    ASSERT_EQ(directoryCount(files.out), sizes.size());
    for (size_t i = 0; i < sizes.size(); i++)
    {
        const auto &[width, height] = sizes[i];
        const Pixels pixels = scatter(width, height);
        const int directory = static_cast<int>(i);
        EXPECT_EQ(greys(files.out, directory),
                  thumbnailOf(pixels, width, height, 5, 4))
            << i;
        EXPECT_EQ(copiedRows(files.out, directory),
                  packSamples(pixels, width, 1))
            << i;
    }
}

/* The curve is made again for the photometric of each directory. */
TEST_F(ThumbnailScale, PhotometricOfEachDirectoryIsUsed)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    files.write({page(16, 4, PHOTOMETRIC_MINISBLACK),
                 page(16, 4, PHOTOMETRIC_MINISWHITE)});
    ASSERT_TRUE(quiet(files.run(sized(4, 2))));
    const Pixels pixels = scatter(16, 4);
    EXPECT_EQ(greys(files.out, 0),
              thumbnailOf(pixels, 16, 4, 4, 2, Curve::linear, false));
    EXPECT_EQ(greys(files.out, 1),
              thumbnailOf(pixels, 16, 4, 4, 2, Curve::linear, true));
}

/* A directory without a photometric keeps that of the one before, or is
 * taken as min-is-white when it is the first.
 * See issue #1317. */
TEST_F(ThumbnailScale, MissingPhotometricKeepsThePreviousOne)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    Image missing = page(16, 4, PHOTOMETRIC_MINISWHITE);
    missing.omit = {TIFFTAG_PHOTOMETRIC};
    const Pixels pixels = scatter(16, 4);
    ASSERT_TRUE(quiet(files.convert(missing, sized(4, 2))));
    EXPECT_EQ(greys(files.out), thumbnailOf(pixels, 16, 4, 4, 2));

    files.write({page(16, 4, PHOTOMETRIC_MINISBLACK), missing});
    ASSERT_TRUE(quiet(files.run(sized(4, 2))));
    EXPECT_EQ(greys(files.out, 1),
              thumbnailOf(pixels, 16, 4, 4, 2, Curve::linear, false));
}

/* A 1-bit image which is neither min-is-white nor min-is-black has no curve:
 * the first directory gives a blank thumbnail, and a later one is read
 * through the curve of the directory before.
 * See issue #1317. */
TEST_F(ThumbnailScale, OtherPhotometricsUseNoCurveOfTheirOwn)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Files files;
    Image palette = page(16, 4, PHOTOMETRIC_PALETTE);
    palette.entries = {colourMapEntry(rampMap(65535, 65535, 65535, 65536, 2))};
    const Image mask = page(16, 4, PHOTOMETRIC_MASK);
    const Pixels pixels = scatter(16, 4);
    const Bytes blank(8);
    for (const Image &image : {palette, mask})
    {
        ASSERT_TRUE(quiet(files.convert(image, sized(4, 2))));
        EXPECT_EQ(greys(files.out), blank) << image.photometric;
    }
    files.write({page(16, 4, PHOTOMETRIC_MINISBLACK), mask, palette});
    ASSERT_TRUE(quiet(files.run(sized(4, 2))));
    const Bytes black = thumbnailOf(pixels, 16, 4, 4, 2, Curve::linear, false);
    EXPECT_EQ(greys(files.out, 1), black);
    EXPECT_EQ(greys(files.out, 2), black);
}
