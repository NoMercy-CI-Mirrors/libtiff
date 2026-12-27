/*
 * Tests of the data which rgb2ycbcr writes: the samples under each
 * subsampling and range, the layout in strips, the kinds of input and the
 * compression schemes.  The expected data are worked out by
 * rgb2ycbcrtool::convert().
 */

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_rgb2ycbcr.h"

using namespace rgb2ycbcrtool;
using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::imagesClose;

namespace
{

/* Width, height, horizontal and vertical subsampling, and -z. */
using Case = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, bool>;

std::string caseName(const testing::TestParamInfo<Case> &info)
{
    const auto &[width, height, hs, vs, headroom] = info.param;
    return std::to_string(width) + "x" + std::to_string(height) + "_h" +
           std::to_string(hs) + "v" + std::to_string(vs) +
           (headroom ? "_headroom" : "_full");
}

/* -h and -v as strings. */
std::vector<std::string> subsamplingOptions(uint32_t hs, uint32_t vs)
{
    return {"-h", std::to_string(hs), "-v", std::to_string(vs)};
}

/* The run on @p image with "-c none" and @p options succeeded silently. */
testing::AssertionResult converted(const Files &files, const Image &image,
                                   const std::vector<std::string> &options = {})
{
    return quiet(files.convert(image, uncompressed(options)));
}

/* An 8-bit RGB image of one colour. */
Image flat(uint32_t width, uint32_t height)
{
    Bytes rgb(size_t{width} * height * 3);
    for (size_t i = 0; i < rgb.size(); i += 3)
    {
        rgb[i] = 180;
        rgb[i + 1] = 90;
        rgb[i + 2] = 30;
    }
    return rgbImage(width, height, rgb);
}

/* Run the tool on @p image with -c jpeg and @p hs by @p vs sampling, and
 * decode the input and the output. */
void convertToJpeg(const Files &files, const Image &image, uint32_t hs,
                   uint32_t vs, std::optional<DecodedImage> &source,
                   std::optional<DecodedImage> &decoded)
{
    ASSERT_TRUE(
        quiet(files.convert(image, {"-c", "jpeg", "-h", std::to_string(hs),
                                    "-v", std::to_string(vs)})));
    ASSERT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    std::string error;
    source = decodeRGBA(files.in, 0, &error);
    ASSERT_TRUE(source.has_value()) << error;
    decoded = decodeRGBA(files.out, 0, &error);
    ASSERT_TRUE(decoded.has_value()) << error;
}

class Rgb2YCbCrSamples : public testing::TestWithParam<Case>
{
};

} // namespace

TEST_P(Rgb2YCbCrSamples, AreThoseOfTheCoefficients)
{
    const auto &[width, height, hs, vs, headroom] = GetParam();
    const Files files;
    const std::vector<std::string> options = subsamplingOptions(hs, vs);
    const Bytes rgb = pattern(width, height);
    ASSERT_TRUE(quiet(files.convert(
        rgbImage(width, height, rgb),
        uncompressed(headroom ? std::vector<std::string>{"-z", options[0],
                                                         options[1], options[2],
                                                         options[3]}
                              : options))));
    EXPECT_EQ(clumps(files.out),
              convert(rgb, width, height, {hs, vs, 0xFFFFFFFFU},
                      headroom ? kHeadroom : kFullRange));
}

INSTANTIATE_TEST_SUITE_P(
    Small, Rgb2YCbCrSamples,
    testing::Values(Case{4, 4, 1, 1, false}, Case{4, 4, 1, 1, true},
                    Case{4, 4, 2, 2, false}, Case{4, 4, 2, 2, true},
                    Case{4, 4, 4, 2, false}, Case{4, 4, 4, 2, true},
                    Case{5, 3, 1, 1, false}, Case{5, 3, 1, 1, true},
                    Case{5, 3, 2, 2, false}, Case{5, 3, 2, 2, true},
                    Case{5, 3, 4, 2, false}, Case{5, 3, 4, 2, true},
                    Case{5, 3, 2, 1, false}, Case{5, 3, 4, 1, false},
                    Case{5, 5, 4, 4, false}, Case{1, 4, 4, 2, false},
                    Case{4, 1, 2, 4, false}, Case{1, 1, 4, 4, true}),
    caseName);

/* The clump of red, green, blue and white, written out, so that the
 * reference arithmetic is itself checked. */
TEST(Rgb2YCbCrConvertData, PrimariesAndWhiteInOneClump)
{
    const Files files;
    const Bytes rgb = {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255};
    ASSERT_TRUE(converted(files, rgbImage(2, 2, rgb)));
    EXPECT_EQ(clumps(files.out), (Bytes{76, 150, 29, 255, 128, 128}));
}

/* The chrominance of pure blue and pure red is past the last code. */
TEST(Rgb2YCbCrConvertData, ExtremeChrominanceIsLimitedTo255)
{
    const Files files;
    const Bytes rgb = {0, 0, 255, 255, 0, 0};
    ASSERT_TRUE(
        converted(files, rgbImage(2, 1, rgb), subsamplingOptions(1, 1)));
    EXPECT_EQ(clumps(files.out), (Bytes{29, 255, 107, 76, 85, 255}));
}

/* A luminance sample beyond the image is that of black: 16 with -z. */
TEST(Rgb2YCbCrConvertData, PaddingIsTheCodeOfBlack)
{
    const Files files;
    const Bytes rgb = {200, 100, 50};
    ASSERT_TRUE(converted(files, rgbImage(1, 1, rgb), {"-z"}));
    const Bytes data = clumps(files.out);
    ASSERT_EQ(data.size(), 6U);
    EXPECT_EQ(data[1], 16);
    EXPECT_EQ(data[2], 16);
    EXPECT_EQ(data[3], 16);
    EXPECT_EQ(data, convert(rgb, 1, 1, {2, 2, 0xFFFFFFFFU}, kHeadroom));
}

/* -r splits the image into strips, each of which pads its own last clump
 * row, so that rows of one clump may come from two strips.  A rows-per-strip
 * which is not a multiple of the vertical subsampling is written as given,
 * against the TIFF specification.
 * See issue #1316. */
TEST(Rgb2YCbCrConvertData, RowsPerStripIsTakenAsGiven)
{
    const Files files;
    const Bytes rgb = pattern(4, 5);
    for (const uint32_t rows : {1U, 2U, 3U, 4U})
    {
        ASSERT_TRUE(converted(files, rgbImage(4, 5, rgb),
                              {"-r", std::to_string(rows)}));
        EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), rows);
        EXPECT_EQ(clumps(files.out), convert(rgb, 4, 5, {2, 2, rows}))
            << "-r " << rows;
    }
}

/* -r 0 and -r -1 ask for the default, about 8 KiB to a strip. */
TEST(Rgb2YCbCrConvertData, RowsPerStripZeroAndMinusOneAreTheDefault)
{
    const Files files;
    const Bytes rgb = pattern(4, 4);
    for (const char *rows : {"0", "-1"})
    {
        ASSERT_TRUE(converted(files, rgbImage(4, 4, rgb), {"-r", rows}));
        EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 1365U) << rows;
        EXPECT_EQ(clumps(files.out), convert(rgb, 4, 4, {})) << rows;
    }
}

/* The default for a 4-pixel-wide image is 1365 rows, odd although the
 * vertical subsampling is 2.
 * See issue #1316. */
TEST(Rgb2YCbCrConvertData, DefaultRowsPerStripIsNotAMultipleOfTheSubsampling)
{
    const Files files;
    const Bytes rgb = pattern(4, 1367);
    ASSERT_TRUE(converted(files, rgbImage(4, 1367, rgb)));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 1365U);
    const Bytes data = clumps(files.out);
    /* 683 clump rows in the first strip, one in the second, of two clumps of
     * six bytes. */
    EXPECT_EQ(data.size(), 684U * 12);
    EXPECT_EQ(data, convert(rgb, 4, 1367, {2, 2, 1365}));
}

/* The default rows per strip is worked out from the first image only, and
 * used for every later one.
 * See issue #1316. */
TEST(Rgb2YCbCrConvertData, FirstImagesRowsPerStripIsUsedForLaterOnes)
{
    const Files files;
    files.write({rgbImage(2000, 20, Bytes(size_t{2000} * 20 * 3, 9)),
                 rgbImage(4, 20, pattern(4, 20))});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 0), 2U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 1), 2U);
    EXPECT_EQ(clumps(files.out, 1), convert(pattern(4, 20), 4, 20, {2, 2, 2}));

    files.write({rgbImage(4, 20, pattern(4, 20)),
                 rgbImage(2000, 20, Bytes(size_t{2000} * 20 * 3, 9))});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 0), 1365U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 1), 1365U);
}

/* -h smaller than -v is accepted, although the TIFF specification does not
 * allow it; libtiff cannot show the images with a vertical subsampling of 4
 * and a horizontal one below 4.
 * See issue #1316. */
TEST(Rgb2YCbCrConvertData, VerticalAboveHorizontalIsAccepted)
{
    const Files files;
    const Bytes rgb = pattern(8, 8);
    for (const auto &[hs, vs, readable] :
         {std::tuple<uint32_t, uint32_t, bool>{1, 2, true},
          std::tuple<uint32_t, uint32_t, bool>{1, 4, false},
          std::tuple<uint32_t, uint32_t, bool>{2, 4, false}})
    {
        ASSERT_TRUE(
            converted(files, rgbImage(8, 8, rgb), subsamplingOptions(hs, vs)));
        EXPECT_EQ(clumps(files.out), convert(rgb, 8, 8, {hs, vs, 0xFFFFFFFFU}));
        std::string error;
        EXPECT_EQ(decodeRGBA(files.out, 0, &error).has_value(), readable)
            << hs << "x" << vs << " " << error;
    }
}

/* --------------------------- kinds of input ----------------------------- */

TEST(Rgb2YCbCrConvertData, GreyInputHasNeutralChrominance)
{
    const Files files;
    const Bytes grey = {0, 40, 200, 255};
    ASSERT_TRUE(converted(files, greyImage(2, 2, grey)));
    EXPECT_EQ(clumps(files.out), (Bytes{0, 40, 200, 255, 128, 128}));
}

/* 0 is white. */
TEST(Rgb2YCbCrConvertData, MinIsWhiteBilevelInput)
{
    const Files files;
    ASSERT_TRUE(converted(
        files, greyImage(2, 2, Bytes{0x40, 0x80}, PHOTOMETRIC_MINISWHITE, 1),
        subsamplingOptions(1, 1)));
    EXPECT_EQ(clumps(files.out),
              (Bytes{255, 128, 128, 0, 128, 128, 0, 128, 128, 255, 128, 128}));
}

TEST(Rgb2YCbCrConvertData, PaletteInputUsesTheColourMap)
{
    const Files files;
    ColourMap map = rampMap(0, 0, 0, 1);
    const uint32_t colours[2][3] = {{40, 90, 150}, {200, 3, 77}};
    for (size_t i = 0; i < 2; i++)
    {
        map.red[i + 1] = 257 * colours[i][0];
        map.green[i + 1] = 257 * colours[i][1];
        map.blue[i + 1] = 257 * colours[i][2];
    }
    ASSERT_TRUE(converted(files, paletteImage(2, 1, map, Bytes{1, 2}),
                          subsamplingOptions(1, 1)));
    EXPECT_EQ(clumps(files.out), convert(Bytes{40, 90, 150, 200, 3, 77}, 2, 1,
                                         {1, 1, 0xFFFFFFFFU}));
}

/* 16-bit samples are reduced to 8. */
TEST(Rgb2YCbCrConvertData, SixteenBitInput)
{
    const Files files;
    Image image = rgbImage(2, 1, Bytes{});
    image.bits = 16;
    image.data = packSamples(
        {257 * 10, 257 * 100, 257 * 200, 65535, 0, 257 * 77}, 6, 16);
    ASSERT_TRUE(converted(files, image, subsamplingOptions(1, 1)));
    EXPECT_EQ(clumps(files.out), convert(Bytes{10, 100, 200, 255, 0, 77}, 2, 1,
                                         {1, 1, 0xFFFFFFFFU}));
}

TEST(Rgb2YCbCrConvertData, SeparatePlanesAndTilesGiveTheSameData)
{
    const Files files;
    const Bytes rgb = pattern(4, 4);
    const Bytes expected = convert(rgb, 4, 4, {});
    ASSERT_TRUE(converted(files, rgbImage(4, 4, rgb, PLANARCONFIG_SEPARATE)));
    EXPECT_EQ(clumps(files.out), expected);
    /* One tile of 16 by 16, of which the image is a corner. */
    tifftest::writeBytes(files.in, tiledFileBytes(rgbImage(4, 4, rgb), 16, 16));
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(clumps(files.out), expected);
}

/* Unassociated alpha is applied to the colours; associated alpha has been
 * already.  The alpha channel itself is dropped. */
TEST(Rgb2YCbCrConvertData, AlphaInputDropsTheAlphaChannel)
{
    const Files files;
    const Bytes rgba = {200, 100, 50, 128, 60, 20, 10, 0};
    ASSERT_TRUE(converted(files, rgbaImage(2, 1, rgba, EXTRASAMPLE_UNASSALPHA),
                          subsamplingOptions(1, 1)));
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
    EXPECT_EQ(clumps(files.out),
              convert(Bytes{100, 50, 25, 0, 0, 0}, 2, 1, {1, 1, 0xFFFFFFFFU}));

    ASSERT_TRUE(converted(files, rgbaImage(2, 1, rgba, EXTRASAMPLE_ASSOCALPHA),
                          subsamplingOptions(1, 1)));
    EXPECT_EQ(clumps(files.out), convert(Bytes{200, 100, 50, 60, 20, 10}, 2, 1,
                                         {1, 1, 0xFFFFFFFFU}));
}

/* An image stored bottom up is written top down. */
TEST(Rgb2YCbCrConvertData, OrientationIsApplied)
{
    const Files files;
    const Bytes stored = {10, 10, 10, 200, 200, 200};
    ASSERT_TRUE(converted(files,
                          oriented(rgbImage(1, 2, stored), ORIENTATION_BOTLEFT),
                          subsamplingOptions(1, 1)));
    EXPECT_EQ(tag16(files.out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(clumps(files.out), (Bytes{200, 128, 128, 10, 128, 128}));
}

/* ------------------------------ compression ----------------------------- */

TEST(Rgb2YCbCrConvertData, PackBitsIsTheDefaultCompression)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const Files files;
    ASSERT_TRUE(quiet(files.convert(rgbImage(4, 4, pattern(4, 4)))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(clumps(files.out), convert(pattern(4, 4), 4, 4, {}));
}

TEST(Rgb2YCbCrConvertData, LosslessCompressionsKeepTheData)
{
    const Files files;
    files.write({rgbImage(5, 3, pattern(5, 3))});
    for (const auto &[name, scheme] :
         {std::pair<const char *, uint16_t>{"none", COMPRESSION_NONE},
          std::pair<const char *, uint16_t>{"packbits", COMPRESSION_PACKBITS},
          std::pair<const char *, uint16_t>{"lzw", COMPRESSION_LZW},
          std::pair<const char *, uint16_t>{"zip", COMPRESSION_ADOBE_DEFLATE}})
    {
        if (!TIFFIsCODECConfigured(scheme))
        {
            continue;
        }
        ASSERT_TRUE(quiet(files.run({"-c", name}))) << name;
        EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), scheme) << name;
        EXPECT_EQ(clumps(files.out), convert(pattern(5, 3), 5, 3, {})) << name;
    }
}

/* JPEG is lossy: an even colour of a size which needs no padding decodes to
 * nearly the input. */
TEST(Rgb2YCbCrConvertData, JpegDecodesCloseToTheInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    for (const auto &[hs, vs] :
         {std::pair<uint32_t, uint32_t>{1, 1}, {2, 2}, {4, 2}})
    {
        std::optional<DecodedImage> source;
        std::optional<DecodedImage> decoded;
        ASSERT_NO_FATAL_FAILURE(
            convertToJpeg(files, flat(16, 16), hs, vs, source, decoded));
        EXPECT_TRUE(imagesClose(*source, *decoded, 4)) << hs << "x" << vs;
    }
}

/* The clumps of a 5 by 3 image are padded with black luminance, which JPEG
 * spreads into the edge of the image.  Without subsampling there is no
 * padding in a clump, and the same image decodes to nearly the input.
 * See issue #1316. */
TEST(Rgb2YCbCrConvertData, JpegPaddingChangesTheEdge)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    std::optional<DecodedImage> source;
    std::optional<DecodedImage> decoded;
    ASSERT_NO_FATAL_FAILURE(
        convertToJpeg(files, flat(5, 3), 1, 1, source, decoded));
    EXPECT_TRUE(imagesClose(*source, *decoded, 4));
    for (const auto &[hs, vs] : {std::pair<uint32_t, uint32_t>{2, 2}, {4, 2}})
    {
        ASSERT_NO_FATAL_FAILURE(
            convertToJpeg(files, flat(5, 3), hs, vs, source, decoded));
        EXPECT_FALSE(imagesClose(*source, *decoded, 8)) << hs << "x" << vs;
        EXPECT_TRUE(imagesClose(*source, *decoded, 32)) << hs << "x" << vs;
    }
}

/* With JPEG, the rows per strip is rounded up to a multiple of 8 times the
 * vertical subsampling. */
TEST(Rgb2YCbCrConvertData, JpegRoundsRowsPerStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    ASSERT_TRUE(quiet(files.convert(rgbImage(5, 40, Bytes(600, 90)),
                                    {"-c", "jpeg", "-r", "3"})));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 16U);
    std::string error;
    EXPECT_TRUE(decodeRGBA(files.out, 0, &error).has_value()) << error;
}
