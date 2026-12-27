/*
 * The -c option of ppm2tiff (tools/ppm2tiff.c): every form of every codec, what
 * one -c leaves for the next, and the images a codec refuses.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_ppm2tiff.h"

namespace
{

using namespace ppm2tifftool;

/* The samples of an 8 by 8 grey image of a ramp. */
Bytes ramp()
{
    Bytes data(64);
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = static_cast<uint8_t>(3 * i + 1);
    }
    return data;
}

std::string greyRamp() { return pnm("P5\n8 8\n255\n", ramp()); }

/* The rows of a 16 by 4 bilevel image. */
Bytes bilevelRows() { return {0x0F, 0xF0, 0x55, 0x55, 0x00, 0x00, 0xFF, 0x81}; }

std::string bilevel() { return pnm("P4\n16 4\n", bilevelRows()); }

/* An 8 by 8 image in which every sample is 128, which JPEG holds exactly. */
std::string flat(const char *magic, size_t samples)
{
    return pnm(std::string(magic) + "\n8 8\n255\n", Bytes(64 * samples, 128));
}

/* Each pixel of the output @p path has the value 128 in every colour. */
testing::AssertionResult isFlat(const std::string &path)
{
    std::string error;
    const auto image = tifftest::decodeRGBA(path, 0, &error);
    if (!image.has_value())
    {
        return testing::AssertionFailure() << error;
    }
    for (const uint32_t pixel : image->pixels)
    {
        if (pixel != 0xFF808080U)
        {
            return testing::AssertionFailure() << "a pixel is " << pixel;
        }
    }
    return testing::AssertionSuccess();
}

/* A predictor of 0 in a case means that the tag is not there. */
struct LosslessCase
{
    const char *name;
    const char *option;
    uint16_t compression;
    uint16_t predictor;
};

class Ppm2TiffLossless : public testing::TestWithParam<LosslessCase>
{
};

TEST_P(Ppm2TiffLossless, WritesTheSchemeAndTheSamples)
{
    const LosslessCase &param = GetParam();
    SKIP_WITHOUT_CODEC(param.compression, param.name);
    const Files files;
    EXPECT_TRUE(quiet(files.convert(greyRamp(), {"-c", param.option})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), param.compression);
    EXPECT_EQ(hasTag(files.out, TIFFTAG_PREDICTOR), param.predictor != 0);
    if (param.predictor != 0)
    {
        EXPECT_EQ(tag16(files.out, TIFFTAG_PREDICTOR), param.predictor);
    }
    EXPECT_EQ(rows(files.out), ramp());
}

/* TODO(maintainer): cite the issue number once filed.  "lzw" and "zip" are
 * matched as prefixes, and what follows a second colon is not read. */
INSTANTIATE_TEST_SUITE_P(
    Forms, Ppm2TiffLossless,
    testing::Values(
        LosslessCase{"None", "none", COMPRESSION_NONE, 0},
        LosslessCase{"Packbits", "packbits", COMPRESSION_PACKBITS, 0},
        LosslessCase{"Lzw", "lzw", COMPRESSION_LZW, 0},
        LosslessCase{"LzwPredictorZero", "lzw:0", COMPRESSION_LZW, 0},
        LosslessCase{"LzwPredictorOne", "lzw:1", COMPRESSION_LZW, 1},
        LosslessCase{"LzwPredictorTwo", "lzw:2", COMPRESSION_LZW, 2},
        LosslessCase{"LzwPrefix", "lzwfoo", COMPRESSION_LZW, 0},
        LosslessCase{"LzwPrefixPredictor", "lzwfoo:2", COMPRESSION_LZW, 2},
        LosslessCase{"LzwSecondColon", "lzw:2:junk", COMPRESSION_LZW, 2},
        LosslessCase{"Zip", "zip", COMPRESSION_ADOBE_DEFLATE, 0},
        LosslessCase{"ZipPredictorTwo", "zip:2", COMPRESSION_ADOBE_DEFLATE, 2},
        LosslessCase{"ZipPrefix", "zipper", COMPRESSION_ADOBE_DEFLATE, 0}),
    [](const testing::TestParamInfo<LosslessCase> &info)
    { return info.param.name; });

TEST(Ppm2TiffCompression, TheDefaultIsPackBits)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const Files files;
    EXPECT_TRUE(quiet(files.convert(greyRamp(), {})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(rows(files.out), ramp());
}

struct FaxCase
{
    const char *name;
    const char *option;
    uint16_t compression;
    uint32_t options; /* Group3Options; not looked at for Group 4 */
};

class Ppm2TiffFax : public testing::TestWithParam<FaxCase>
{
};

TEST_P(Ppm2TiffFax, WritesTheSchemeItsOptionsAndTheRows)
{
    const FaxCase &param = GetParam();
    SKIP_WITHOUT_CODEC(param.compression, "CCITT");
    const Files files;
    EXPECT_TRUE(quiet(files.convert(bilevel(), {"-c", param.option})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), param.compression);
    const bool group3 = param.compression == COMPRESSION_CCITTFAX3;
    EXPECT_EQ(hasTag(files.out, TIFFTAG_GROUP3OPTIONS), group3);
    if (group3)
    {
        EXPECT_EQ(tag32(files.out, TIFFTAG_GROUP3OPTIONS), param.options);
    }
    EXPECT_EQ(rows(files.out), bilevelRows());
}

/* TODO(maintainer): cite the issue number once filed.  "g3" is matched as a
 * prefix, and each of its options too. */
INSTANTIATE_TEST_SUITE_P(
    Forms, Ppm2TiffFax,
    testing::Values(
        FaxCase{"G3", "g3", COMPRESSION_CCITTFAX3, 0},
        FaxCase{"G3Prefix", "g3xyz", COMPRESSION_CCITTFAX3, 0},
        FaxCase{"OneDimension", "g3:1d", COMPRESSION_CCITTFAX3, 0},
        FaxCase{"TwoDimensions", "g3:2d", COMPRESSION_CCITTFAX3,
                GROUP3OPT_2DENCODING},
        FaxCase{"Fill", "g3:fill", COMPRESSION_CCITTFAX3, GROUP3OPT_FILLBITS},
        FaxCase{"TwoDimensionsAndFill", "g3:2d:fill", COMPRESSION_CCITTFAX3,
                GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS},
        FaxCase{"LastDimensionCounts", "g3:2d:1d", COMPRESSION_CCITTFAX3, 0},
        FaxCase{"OptionPrefix", "g3:2dxx", COMPRESSION_CCITTFAX3,
                GROUP3OPT_2DENCODING},
        FaxCase{"G4", "g4", COMPRESSION_CCITTFAX4, 0}),
    [](const testing::TestParamInfo<FaxCase> &info)
    { return info.param.name; });

struct JpegCase
{
    const char *name;
    const char *option;
    uint16_t colourPhotometric;
};

class Ppm2TiffJpeg : public testing::TestWithParam<JpegCase>
{
};

TEST_P(Ppm2TiffJpeg, GreyIsGrey)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    EXPECT_TRUE(quiet(files.convert(flat("P5", 1), {"-c", GetParam().option})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    EXPECT_TRUE(isFlat(files.out));
}

TEST_P(Ppm2TiffJpeg, ColourIsYCbCrUnlessRawIsAskedFor)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    EXPECT_TRUE(quiet(files.convert(flat("P6", 3), {"-c", GetParam().option})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC),
              GetParam().colourPhotometric);
    EXPECT_TRUE(isFlat(files.out));
}

/* TODO(maintainer): cite the issue number once filed.  "jpeg" and "r" are
 * matched as prefixes. */
INSTANTIATE_TEST_SUITE_P(
    Forms, Ppm2TiffJpeg,
    testing::Values(JpegCase{"Jpeg", "jpeg", PHOTOMETRIC_YCBCR},
                    JpegCase{"Prefix", "jpegfoo", PHOTOMETRIC_YCBCR},
                    JpegCase{"Quality", "jpeg:50", PHOTOMETRIC_YCBCR},
                    JpegCase{"Raw", "jpeg:r", PHOTOMETRIC_RGB},
                    JpegCase{"QualityAndRaw", "jpeg:50:r", PHOTOMETRIC_RGB},
                    JpegCase{"RawAndQuality", "jpeg:r:50", PHOTOMETRIC_RGB},
                    JpegCase{"RawPrefix", "jpeg:rxyz", PHOTOMETRIC_RGB}),
    [](const testing::TestParamInfo<JpegCase> &info)
    { return info.param.name; });

/* The bytes of the output of @p options on the ramp, which show the quality
 * through the quantisation tables. */
std::string written(const std::vector<std::string> &options)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(greyRamp(), options)));
    return readFile(files.out);
}

/* TODO(maintainer): cite the issue number once filed.  A quality above the
 * 100 of the usage text is accepted and nothing is said. */
TEST(Ppm2TiffCompression, AQualityAboveOneHundredIsAccepted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    EXPECT_EQ(written({"-c", "jpeg:101"}), written({"-c", "jpeg:100"}));
    EXPECT_NE(written({"-c", "jpeg:101"}), written({"-c", "jpeg"}));
}

TEST(Ppm2TiffCompression, TheQualityIsKeptForALaterOption)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const std::string low = written({"-c", "jpeg:40"});
    EXPECT_EQ(written({"-c", "jpeg:40", "-c", "jpeg"}), low);
    EXPECT_NE(written({"-c", "jpeg"}), low);
}

TEST(Ppm2TiffCompression, TheRawColourModeIsKeptForALaterOption)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(flat("P6", 3), {"-c", "jpeg:r", "-c", "jpeg"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
}

TEST(Ppm2TiffCompression, ALaterSchemeReplacesJpeg)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(flat("P6", 3), {"-c", "jpeg", "-c", "none"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
}

/* The library rounds the rows of a strip up to 16 for a grey image too. */
TEST(Ppm2TiffCompression, JpegRoundsTheRowsPerStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files grey;
    EXPECT_TRUE(quiet(grey.convert(flat("P5", 1), {"-c", "jpeg", "-r", "1"})));
    EXPECT_EQ(tag32(grey.out, TIFFTAG_ROWSPERSTRIP), 16U);
    const Files colour;
    EXPECT_TRUE(
        quiet(colour.convert(flat("P6", 3), {"-c", "jpeg", "-r", "1"})));
    EXPECT_EQ(tag32(colour.out, TIFFTAG_ROWSPERSTRIP), 16U);
}

/* TODO(maintainer): cite the issue number once filed.  A predictor stays set
 * for a later -c which takes one. */
TEST(Ppm2TiffCompression, ThePredictorIsKeptForALaterOption)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const Files toZip;
    EXPECT_TRUE(quiet(toZip.convert(greyRamp(), {"-c", "lzw:2", "-c", "zip"})));
    EXPECT_EQ(tag16(toZip.out, TIFFTAG_PREDICTOR), 2);
    const Files toLzw;
    EXPECT_TRUE(quiet(toLzw.convert(greyRamp(), {"-c", "zip:2", "-c", "lzw"})));
    EXPECT_EQ(tag16(toLzw.out, TIFFTAG_PREDICTOR), 2);
}

TEST(Ppm2TiffCompression, ThePredictorIsNotWrittenForASchemeWithoutOne)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(greyRamp(), {"-c", "lzw:2", "-c", "none"})));
    EXPECT_EQ(rows(files.out), ramp());
    EXPECT_FALSE(hasTag(files.out, TIFFTAG_PREDICTOR));
}

TEST(Ppm2TiffCompression, EachGroup3OptionBeginsAfresh)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT");
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(bilevel(), {"-c", "g3:2d:fill", "-c", "g3"})));
    EXPECT_TRUE(hasTag(files.out, TIFFTAG_GROUP3OPTIONS));
    EXPECT_EQ(tag32(files.out, TIFFTAG_GROUP3OPTIONS), 0U);
    EXPECT_TRUE(quiet(files.convert(bilevel(), {"-c", "g3:fill", "-c", "g4"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_CCITTFAX4);
    EXPECT_FALSE(hasTag(files.out, TIFFTAG_GROUP3OPTIONS));
}

TEST(Ppm2TiffCompression, RefusedForms)
{
    for (const char *option : {"",         "None",
                               "packbit",  "packbits2",
                               "G3",       "g4x",
                               "g3:",      "g3:3d",
                               "g3:2d:x",  "jpg",
                               "jpeg:",    "jpeg:q",
                               "jpeg:-1",  "jpeg:99999999999",
                               "jpeg:50x", "jpeg:50:",
                               "lz",       "lzw:",
                               "lzw:x",    "lzw:65536",
                               "zi",       "zip:",
                               "zip:-1"})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("ppm2tiff", {"-c", option, "a", "b"}), 1, "", usageText()))
            << option;
    }
}

/* The tool does not check that the scheme suits the image; the codec refuses
 * the first row, and the output is removed. */
TEST(Ppm2TiffCompression, AFaxSchemeRefusesAGreyImage)
{
    for (const char *option : {"g3", "g4"})
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
        const Files files;
        EXPECT_TRUE(
            tifftest::failsWith(files.convert(greyRamp(), {"-c", option}), 1,
                                "Bits/sample must be 1 for Group 3/4"))
            << option;
        EXPECT_FALSE(fileExists(files.out)) << option;
    }
}

TEST(Ppm2TiffCompression, ABilevelImageRefusesJpeg)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    EXPECT_TRUE(tifftest::failsWith(files.convert(bilevel(), {"-c", "jpeg"}), 1,
                                    "BitsPerSample 1 not allowed for JPEG"));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Ppm2TiffCompression, ABilevelImageRefusesThePredictor)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Files files;
    EXPECT_TRUE(tifftest::failsWith(files.convert(bilevel(), {"-c", "lzw:2"}),
                                    1, "not supported with 1-bit samples"));
    EXPECT_FALSE(fileExists(files.out));
}

} // namespace
