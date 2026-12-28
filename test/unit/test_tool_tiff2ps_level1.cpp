/*
 * Tests of the image data which tiff2ps (tools/tiff2ps.c) writes at
 * PostScript level 1: the banner, the procedures and the operator, and the
 * hexadecimal data decoded back to the samples of the input, for grey, RGB
 * and CMYK images of each depth, with each arrangement of the planes and
 * with extra samples.  Palette images are in test_tool_tiff2ps_palette.cpp.
 */

#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiff_test_support.h"
#include "tool_bits.h"
#include "tool_converter_inputs.h"
#include "tool_converter_readback.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using convertertool::greyImage;
using convertertool::rgbImage;
using convertertool::tiled;
using tiff2psinputs::cmykImage;
using tiff2psinputs::withExtra;
using toolbits::hostBytes;
using toolinputs::Image;

/* The image of @p output has the banner @p banner, the operator @p op, the
 * data @p data and in its preamble @p preamble. */
void expectLevel1(const std::string &output, const std::string &banner,
                  const std::string &preamble, const std::string &op,
                  const Bytes &data)
{
    const Level1Image image = level1Of(output);
    EXPECT_EQ(image.banner, "%ImageData: " + banner);
    EXPECT_TRUE(contains(image.preamble, preamble)) << image.preamble;
    EXPECT_EQ(image.op, op);
    EXPECT_EQ(dataOf(image), data);
    EXPECT_TRUE(contains(output, "showpage\n"));
}

TEST(Tiff2PsLevel1, GreyEightBits)
{
    const std::string output = converted({}, greyImage(4, 2, ramp(8)));
    expectLevel1(output, "4 2 8 1 0 1 2 \"image\"",
                 "/scanLine 4 string def\n"
                 "4 2 8\n"
                 "[4 0 0 -2 0 2]\n"
                 "{currentfile scanLine readhexstring pop} bind\n",
                 "image", ramp(8));
}

/* MinIsWhite samples are inverted, the padding bits of a row with them. */
TEST(Tiff2PsLevel1, MinIsWhiteIsInverted)
{
    const std::string output = converted(
        {}, greyImage(4, 1, {0x00, 0x01, 0xfe, 0xff}, PHOTOMETRIC_MINISWHITE));
    expectLevel1(output, "4 1 8 1 0 1 2 \"image\"", "/scanLine 4 string def",
                 "image", {0xff, 0xfe, 0x01, 0x00});
    /* 9 pixels of 1 bit: two bytes to a row, 7 of them padding. */
    const std::string bits =
        converted({}, greyImage(9, 2, {0xF0, 0x80, 0x0F, 0x00},
                                PHOTOMETRIC_MINISWHITE, 1));
    expectLevel1(bits, "9 2 1 1 0 1 2 \"image\"",
                 "/scanLine 2 string def\n9 2 1\n[9 0 0 -2 0 2]", "image",
                 {0x0F, 0x7F, 0xF0, 0xFF});
}

struct Depth
{
    const char *name;
    uint16_t bits;
    uint32_t width;
    size_t rowBytes;
};

inline void PrintTo(const Depth &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel1Depth : public testing::TestWithParam<Depth>
{
};

/* Samples of fewer than 8 bits are written packed as they are. */
TEST_P(Tiff2PsLevel1Depth, IsWrittenPacked)
{
    const Depth &depth = GetParam();
    const Bytes data = ramp(depth.rowBytes * 2);
    const std::string output =
        converted({}, greyImage(depth.width, 2, data, PHOTOMETRIC_MINISBLACK,
                                depth.bits));
    const std::string width = std::to_string(depth.width);
    const std::string bits = std::to_string(depth.bits);
    expectLevel1(output, width + " 2 " + bits + " 1 0 1 2 \"image\"",
                 "/scanLine " + std::to_string(depth.rowBytes) +
                     " string def\n" + width + " 2 " + bits + "\n",
                 "image", data);
}

INSTANTIATE_TEST_SUITE_P(Depths, Tiff2PsLevel1Depth,
                         testing::Values(Depth{"one", 1, 9, 2},
                                         Depth{"two", 2, 5, 2},
                                         Depth{"four", 4, 3, 2}),
                         [](const testing::TestParamInfo<Depth> &info)
                         { return std::string(info.param.name); });

/* 16-bit samples are written most significant byte first, whatever the byte
 * order of the file.  The banner says 16 bits, which PostScript does not
 * allow an image to have.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SixteenBitsAreWrittenMostSignificantByteFirst)
{
    /* The values 0x1234, 0x5678, 0x9abc and 0xdef0. */
    const Bytes msb = {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0};
    const Bytes lsb = {0x34, 0x12, 0x78, 0x56, 0xbc, 0x9a, 0xf0, 0xde};
    for (const bool big : {false, true})
    {
        const std::string output = convertedFile(
            {}, sixteenBitFile(big ? tifftest::RawTiff::ByteOrder::big
                                   : tifftest::RawTiff::ByteOrder::little,
                               2, 2, PHOTOMETRIC_MINISBLACK, big ? msb : lsb));
        expectLevel1(output, "2 2 16 1 0 1 2 \"image\"",
                     "/scanLine 4 string def\n2 2 16\n", "image", msb);
    }
}

TEST(Tiff2PsLevel1, SixteenBitsMinIsWhiteAreInvertedThenOrdered)
{
    const std::string output = convertedFile(
        {}, sixteenBitFile(tifftest::RawTiff::ByteOrder::little, 1, 1,
                           PHOTOMETRIC_MINISWHITE, {0x34, 0x12}));
    expectLevel1(output, "1 1 16 1 0 1 2 \"image\"", "/scanLine 2 string def",
                 "image", {0xed, 0xcb});
}

/* The strips are read one after another, the last one holding one row. */
TEST(Tiff2PsLevel1, StripsAreJoined)
{
    expectLevel1(
        convertedFile(
            {}, stripFileBytes(4, 5, 1, PHOTOMETRIC_MINISBLACK, 2, ramp(20))),
        "4 5 8 1 0 1 2 \"image\"", "[4 0 0 -5 0 5]", "image", ramp(20));
    expectLevel1(convertedFile(
                     {}, stripFileBytes(2, 5, 3, PHOTOMETRIC_RGB, 2, ramp(30))),
                 "2 5 8 3 0 1 2 \"false 3 colorimage\"", "/line 6 string def",
                 "false 3 colorimage", ramp(30));
}

/* A line of hexadecimal data is ended before the item which brings it to 36
 * bytes: 35 bytes of grey, 11 pixels of RGB. */
TEST(Tiff2PsLevel1, LineLengths)
{
    for (const bool colour : {false, true})
    {
        const Image image =
            colour ? rgbImage(30, 2, ramp(180)) : greyImage(90, 2, ramp(180));
        const Level1Image written = level1Of(converted({}, image));
        const size_t line = colour ? 66 : 70;
        EXPECT_EQ(written.data.find('\n'), line) << colour;
        EXPECT_EQ(written.data.find('\n', line + 1), 2 * line + 1) << colour;
        EXPECT_EQ(dataOf(written), ramp(180)) << colour;
    }
}

/* RGB defines bwproc and, where there is none, colorimage. */
TEST(Tiff2PsLevel1, RgbContiguous)
{
    const std::string output = converted({}, rgbImage(4, 2, ramp(24)));
    expectLevel1(output, "4 2 8 3 0 1 2 \"false 3 colorimage\"",
                 "/line 12 string def\n4 2 8\n[4 0 0 -2 0 2]\n"
                 "{currentfile line readhexstring pop} bind\n",
                 "false 3 colorimage", ramp(24));
    EXPECT_TRUE(contains(output, "/bwproc {\n    rgbproc\n"));
    EXPECT_TRUE(contains(output, "/colorimage where {pop} {\n"));
}

/* 16-bit RGB: each sample most significant byte first. */
TEST(Tiff2PsLevel1, RgbSixteenBits)
{
    Image image = rgbImage(2, 1, {});
    image.bits = 16;
    image.data = ramp(12);
    Bytes swapped = ramp(12);
    for (size_t i = 0; i < swapped.size(); i += 2)
    {
        std::swap(swapped[i], swapped[i + 1]);
    }
    expectLevel1(converted({}, image), "2 1 16 3 0 1 2 \"false 3 colorimage\"",
                 "/line 12 string def\n2 1 16\n", "false 3 colorimage",
                 swapped);
}

/* Of 16-bit samples with an extra one, the bytes are taken as samples: three
 * of every four bytes are written, after the swap.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SixteenBitExtraSamplesAreSkippedByTheByte)
{
    Image image = withExtra(rgbImage(2, 1, {}), 4, {EXTRASAMPLE_UNSPECIFIED});
    image.bits = 16;
    image.data = ramp(16);
    const Bytes in = ramp(16);
    /* bytes 1,0,3 then 5,4,7, 9,8,11 and 13,12,15 of the input */
    const Bytes expected = {in[1], in[0], in[3],  in[5],  in[4],  in[7],
                            in[9], in[8], in[11], in[13], in[12], in[15]};
    expectLevel1(converted({}, image), "2 1 16 3 0 1 2 \"false 3 colorimage\"",
                 "/line 12 string def", "false 3 colorimage", expected);
}

struct Narrow
{
    const char *name;
    uint16_t bits;
    uint32_t width;
    size_t rowBytes;
    size_t line;    /* the string which the tool defines */
    size_t written; /* the bytes of one row which are written */
};

inline void PrintTo(const Narrow &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel1NarrowRgb : public testing::TestWithParam<Narrow>
{
};

/* Of packed RGB rows only whole groups of three bytes are written, and the
 * string of the row is three times a third of the row.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsLevel1NarrowRgb, LosesTheBytesPastAMultipleOfThree)
{
    const Narrow &narrow = GetParam();
    Image image = rgbImage(narrow.width, 1, {});
    image.bits = narrow.bits;
    image.data = ramp(narrow.rowBytes);
    const std::string width = std::to_string(narrow.width);
    const std::string bits = std::to_string(narrow.bits);
    expectLevel1(converted({}, image),
                 width + " 1 " + bits + " 3 0 1 2 \"false 3 colorimage\"",
                 "/line " + std::to_string(narrow.line) + " string def",
                 "false 3 colorimage", ramp(narrow.written));
}

INSTANTIATE_TEST_SUITE_P(Depths, Tiff2PsLevel1NarrowRgb,
                         testing::Values(Narrow{"four_odd", 4, 3, 5, 3, 3},
                                         Narrow{"four_even", 4, 4, 6, 6, 6},
                                         Narrow{"two", 2, 5, 4, 3, 3},
                                         Narrow{"one", 1, 4, 2, 0, 0}),
                         [](const testing::TestParamInfo<Narrow> &info)
                         { return std::string(info.param.name); });

/* Extra samples which are not associated alpha are left out of RGB and
 * CMYK. */
TEST(Tiff2PsLevel1, ExtraSamplesAreLeftOut)
{
    const Bytes rgba = {1, 2, 3, 4, 11, 12, 13, 14};
    const Bytes rgb = {1, 2, 3, 11, 12, 13};
    for (const uint16_t meaning :
         {uint16_t{EXTRASAMPLE_UNSPECIFIED}, uint16_t{EXTRASAMPLE_UNASSALPHA}})
    {
        expectLevel1(
            converted({}, convertertool::rgbaImage(2, 1, rgba, meaning)),
            "2 1 8 3 0 1 2 \"false 3 colorimage\"", "/line 6 string def",
            "false 3 colorimage", rgb);
    }
    Image two = withExtra(rgbImage(1, 1, {}), 5, {0, 0});
    two.data = {1, 2, 3, 4, 5};
    expectLevel1(converted({}, two), "1 1 8 3 0 1 2 \"false 3 colorimage\"",
                 "/line 3 string def", "false 3 colorimage", {1, 2, 3});
    Image cmyk = withExtra(cmykImage(2, 1, {}), 5, {0});
    cmyk.data = {1, 2, 3, 4, 5, 11, 12, 13, 14, 15};
    expectLevel1(converted({}, cmyk), "2 1 8 4 0 1 2 \"false 4 colorimage\"",
                 "/line 8 string def", "false 4 colorimage",
                 {1, 2, 3, 4, 11, 12, 13, 14});
}

/* Associated alpha is matted against white: each colour sample has 255 less
 * the alpha added, in a byte, so a sample which is greater than the alpha
 * wraps. */
TEST(Tiff2PsLevel1, AssociatedAlphaIsMattedAgainstWhite)
{
    const Image image = convertertool::rgbaImage(
        4, 1, {10, 20, 30, 255, 100, 110, 120, 200, 0, 0, 0, 0, 200, 0, 0, 100},
        EXTRASAMPLE_ASSOCALPHA);
    expectLevel1(converted({}, image), "4 1 8 3 0 1 2 \"false 3 colorimage\"",
                 "/line 12 string def", "false 3 colorimage",
                 {10, 20, 30, 155, 165, 175, 255, 255, 255, 99, 155, 155});
    const Image grey =
        withExtra(greyImage(4, 1, {10, 255, 100, 200, 5, 128, 0, 0}), 2,
                  {EXTRASAMPLE_ASSOCALPHA});
    expectLevel1(converted({}, grey), "4 1 8 1 0 1 2 \"image\"",
                 "/scanLine 4 string def", "image", {10, 155, 132, 255});
}

/* CMYK with associated alpha is matted too. */
TEST(Tiff2PsLevel1, CmykAlphaIsMatted)
{
    Image image = withExtra(cmykImage(2, 1, {}), 5, {EXTRASAMPLE_ASSOCALPHA});
    image.data = {10, 20, 30, 40, 255, 100, 110, 120, 130, 200};
    expectLevel1(converted({}, image), "2 1 8 4 0 1 2 \"false 4 colorimage\"",
                 "/line 8 string def", "false 4 colorimage",
                 {10, 20, 30, 40, 155, 165, 175, 185});
}

/* A grey image with an extra sample which is not alpha has all its samples
 * written, to an image of one sample to a pixel.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, GreyExtraSamplesAreWrittenAsPixels)
{
    Image image = withExtra(greyImage(4, 1, ramp(8)), 2, {0});
    expectLevel1(converted({}, image), "4 1 8 1 0 1 2 \"image\"",
                 "/scanLine 4 string def", "image", ramp(8));
}

/* 16-bit grey with associated alpha: the matting takes the bytes, not the
 * samples.  Grey 0x1020 (opaque) and 0x3040 (alpha 0x8000).
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SixteenBitGreyAlphaIsMattedByTheByte)
{
    Image image = withExtra(greyImage(2, 1, {}), 2, {EXTRASAMPLE_ASSOCALPHA});
    image.bits = 16;
    image.data = {0x20, 0x10, 0xff, 0xff, 0x40, 0x30, 0x00, 0x80};
    expectLevel1(converted({}, image), "2 1 16 1 0 1 2 \"image\"",
                 "/scanLine 4 string def", "image", {0xef, 0xff, 0xef, 0x7f});
}

/* Separate planes of RGB and CMYK are read row by row, one procedure to a
 * plane. */
TEST(Tiff2PsLevel1, SeparatePlanes)
{
    const std::string rgb = converted(
        {}, rgbImage(2, 2, {1, 11, 21, 2, 12, 22, 3, 13, 23, 4, 14, 24},
                     PLANARCONFIG_SEPARATE));
    expectLevel1(rgb, "2 2 8 3 0 2 2 \"true 3 colorimage\"",
                 "/line0 2 string def\n/line1 2 string def\n"
                 "/line2 2 string def\n2 2 8\n[2 0 0 -2 0 2] \n"
                 "{currentfile line0 readhexstring pop}bind\n"
                 "{currentfile line1 readhexstring pop}bind\n"
                 "{currentfile line2 readhexstring pop}bind\n",
                 "true 3 colorimage",
                 {1, 2, 11, 12, 21, 22, 3, 4, 13, 14, 23, 24});
    Image cmyk = cmykImage(2, 2, {});
    cmyk.planar = PLANARCONFIG_SEPARATE;
    cmyk.data = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    expectLevel1(converted({}, cmyk), "2 2 8 4 0 2 2 \"true 4 colorimage\"",
                 "/line3 2 string def\n", "true 4 colorimage",
                 {1, 2, 5, 6, 9, 10, 13, 14, 3, 4, 7, 8, 11, 12, 15, 16});
}

/* 16-bit separate planes are not swapped: the samples are written as the
 * host holds them.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SixteenBitSeparatePlanesAreInTheHostsOrder)
{
    Image image = rgbImage(2, 1, {}, PLANARCONFIG_SEPARATE);
    image.bits = 16;
    /* The values 0x0201, 0x0403, ... as a little-endian file holds them. */
    image.data = ramp(12);
    std::vector<uint16_t> values(6);
    const Bytes in = ramp(12);
    for (size_t i = 0; i < values.size(); i++)
    {
        values[i] = static_cast<uint16_t>(in[2 * i] | (in[2 * i + 1] << 8));
    }
    expectLevel1(converted({}, image), "2 1 16 3 0 4 2 \"true 3 colorimage\"",
                 "/line0 4 string def", "true 3 colorimage", hostBytes(values));
}

/* The extra samples of separate planes are ignored, with a warning, and are
 * yet taken off the length of the string of a row.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SeparatePlanesWithAnExtraSampleHaveNoRowString)
{
    Image image = withExtra(rgbImage(2, 1, {}, PLANARCONFIG_SEPARATE), 4, {1});
    image.data = {1, 2, 11, 12, 21, 22, 31, 32};
    Files files;
    const ToolResult result = tiff2ps({}, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(contains(result.errors, "Ignoring extra samples"));
    expectLevel1(result.output, "2 1 8 3 0 0 2 \"true 3 colorimage\"",
                 "/line0 0 string def", "true 3 colorimage",
                 {1, 2, 11, 12, 21, 22});
}

/* Grey with associated alpha in separate planes: each plane is matted as if
 * it held grey and alpha in turn.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SeparateGreyAlphaPlanesAreMattedWithThemselves)
{
    Image image = withExtra(greyImage(4, 1, {}), 2, {EXTRASAMPLE_ASSOCALPHA});
    image.planar = PLANARCONFIG_SEPARATE;
    image.data = {100, 200, 40, 30, 255, 255, 0, 0};
    Files files;
    const ToolResult result = tiff2ps({}, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(contains(result.errors, "Ignoring extra samples"));
    expectLevel1(result.output, "4 1 8 1 0 1 2 \"image\"",
                 "/scanLine 0 string def", "image", {155, 9, 255, 255});
}

/* The planar extra samples make the row size negative: an error which names
 * an integer overflow, a page without data, status 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel1, SeparatePlanesWithTwoExtraSamplesAreRefusedInThePage)
{
    Image image =
        withExtra(rgbImage(2, 1, {}, PLANARCONFIG_SEPARATE), 5, {0, 0});
    image.data = ramp(10);
    Files files;
    const ToolResult result = tiff2ps({}, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(contains(result.errors, "Integer overflow detected while "
                                        "calculating PS row size"))
        << result.errors;
    EXPECT_FALSE(contains(result.output, "%ImageData"));
    EXPECT_TRUE(contains(result.output, "gsave\n100 dict begin\n"));
    EXPECT_TRUE(contains(result.output, "end\ngrestore\nshowpage\n"));
}

struct Tiled
{
    const char *name;
    Image image;
    const char *banner;
};

inline void PrintTo(const Tiled &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel1Tiled : public testing::TestWithParam<Tiled>
{
};

/* Level 1 does not read tiles: the page has its procedures and no data, the
 * status being 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsLevel1Tiled, HasNoData)
{
    Files files;
    const ToolResult result =
        tiff2ps({}, {files.write({tiled(GetParam().image)})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(
        contains(result.errors, "Can not read scanlines from a tiled image") ||
        contains(result.errors, "Can not read strips from a tiled image"))
        << result.errors;
    const Level1Image image = level1Of(result.output);
    EXPECT_EQ(image.banner, std::string("%ImageData: ") + GetParam().banner);
    EXPECT_EQ(dataOf(image), Bytes());
    EXPECT_TRUE(contains(result.output, "showpage\n"));
}

INSTANTIATE_TEST_SUITE_P(
    Models, Tiff2PsLevel1Tiled,
    testing::Values(Tiled{"grey", greyImage(16, 16, ramp(256)),
                          "16 16 8 1 0 1 2 \"image\""},
                    Tiled{"rgb", rgbImage(16, 16, ramp(768)),
                          "16 16 8 3 0 1 2 \"false 3 colorimage\""},
                    Tiled{"cmyk", cmykImage(16, 16, ramp(1024)),
                          "16 16 8 4 0 1 2 \"false 4 colorimage\""},
                    Tiled{"planes",
                          rgbImage(16, 16, ramp(768), PLANARCONFIG_SEPARATE),
                          "16 16 8 3 0 16 2 \"true 3 colorimage\""}),
    [](const testing::TestParamInfo<Tiled> &info)
    { return std::string(info.param.name); });

/* Images of test/images, of several strips: the data is the samples of the
 * input. */
struct Real
{
    const char *name;
    const char *file;
    const char *banner;
};

inline void PrintTo(const Real &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel1Real : public testing::TestWithParam<Real>
{
};

TEST_P(Tiff2PsLevel1Real, DataIsThatOfTheInput)
{
    const std::string input = tifftest::imagePath(GetParam().file);
    const convertertool::Output file(input);
    ASSERT_NE(file.tif, nullptr);
    Bytes expected = convertertool::scanlines(file.tif);
    ASSERT_FALSE(expected.empty());
    const uint16_t bits = convertertool::tag16(file.tif, TIFFTAG_BITSPERSAMPLE);
    const uint16_t photometric =
        convertertool::tag16(file.tif, TIFFTAG_PHOTOMETRIC);
    if (photometric == PHOTOMETRIC_MINISWHITE)
    {
        for (uint8_t &byte : expected)
        {
            byte = static_cast<uint8_t>(~byte);
        }
    }
    if (bits == 16)
    {
        /* The scanlines are in the host's order. */
        for (size_t i = 0; i + 1 < expected.size(); i += 2)
        {
            uint16_t value = 0;
            std::memcpy(&value, &expected[i], 2);
            expected[i] = static_cast<uint8_t>(value >> 8);
            expected[i + 1] = static_cast<uint8_t>(value);
        }
    }
    const std::string output = outputOf(tiff2ps({}, {input}));
    const Level1Image image = level1Of(output);
    EXPECT_EQ(image.banner, std::string("%ImageData: ") + GetParam().banner);
    EXPECT_EQ(dataOf(image), expected);
}

INSTANTIATE_TEST_SUITE_P(
    Images, Tiff2PsLevel1Real,
    testing::Values(
        Real{"grey8", "minisblack-1c-8b.tiff", "157 151 8 1 0 1 2 \"image\""},
        Real{"grey16", "minisblack-1c-16b.tiff",
             "157 151 16 1 0 1 2 \"image\""},
        Real{"bilevel", "miniswhite-1c-1b.tiff", "157 151 1 1 0 1 2 \"image\""},
        Real{"rgb8", "rgb-3c-8b.tiff",
             "157 151 8 3 0 1 2 \"false 3 colorimage\""},
        Real{"rgb16", "rgb-3c-16b.tiff",
             "157 151 16 3 0 1 2 \"false 3 colorimage\""}),
    [](const testing::TestParamInfo<Real> &info)
    { return std::string(info.param.name); });

} // namespace
