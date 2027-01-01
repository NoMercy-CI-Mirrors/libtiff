/*
 * In-process tests of the ppm2tiff modules (tools/ppm2tiff/), linked against
 * the tool_ppm2tiff library.  This file checks the reset of the tool's
 * variables and tests options.c; header.c is tested in
 * test_tool_ppm2tiff_internals_header.cpp and pack.c in
 * test_tool_ppm2tiff_internals_pack.cpp.  The command-line behaviour is tested
 * by test_tool_ppm2tiff*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its reading of the input, the
 * choice of the packer, the tags it writes and its reading loop are tested only
 * by running the program.
 */

#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "ppm2tiff_internals.h"

using namespace ppm2tiffinternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(Ppm2TiffInternalsState, PPM2TIFF_STATE,
                TIFFTEST_PPM2TIFF_SOURCE_DIR, "ppm2tiff.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

/* The result of -c with the argument @p argument, which the tool may write
 * to. */
int compressOption(std::string argument)
{
    return ppm2tiff_processCompressOptions(argument.data());
}

/* The Group 3 options which the argument @p argument gives, after @p before. */
uint32_t g3Options(std::string argument, uint32_t before = 0)
{
    ppm2tiff_g3opts = before;
    ppm2tiff_processG3Options(argument.data());
    return ppm2tiff_g3opts;
}

/* The variables as an option has left them. */
struct Settings
{
    const char *argument;
    uint16_t compression;
    uint16_t predictor;
    int quality;
    int jpegcolormode;
    uint32_t g3opts;
};

void expectSettings(const Settings &want)
{
    EXPECT_EQ(ppm2tiff_compression, want.compression);
    EXPECT_EQ(ppm2tiff_predictor, want.predictor);
    EXPECT_EQ(ppm2tiff_quality, want.quality);
    EXPECT_EQ(ppm2tiff_jpegcolormode, want.jpegcolormode);
    EXPECT_EQ(ppm2tiff_g3opts, want.g3opts);
}

using Ppm2TiffInternalsOptions = Ppm2tiffState;

constexpr int kRgb = JPEGCOLORMODE_RGB;
constexpr int kRaw = JPEGCOLORMODE_RAW;
constexpr uint32_t k2d = GROUP3OPT_2DENCODING;
constexpr uint32_t kFill = GROUP3OPT_FILLBITS;

/* Each form changes only what it names. */
TEST_F(Ppm2TiffInternalsOptions, EachFormSetsItsVariables)
{
    const Settings forms[] = {
        {"none", COMPRESSION_NONE, 0, 75, kRgb, 0},
        {"packbits", COMPRESSION_PACKBITS, 0, 75, kRgb, 0},
        {"jpeg", COMPRESSION_JPEG, 0, 75, kRgb, 0},
        {"jpeg:0", COMPRESSION_JPEG, 0, 0, kRgb, 0},
        {"jpeg:40", COMPRESSION_JPEG, 0, 40, kRgb, 0},
        {"jpeg:r", COMPRESSION_JPEG, 0, 75, kRaw, 0},
        {"jpeg:40:r", COMPRESSION_JPEG, 0, 40, kRaw, 0},
        {"jpeg:r:40", COMPRESSION_JPEG, 0, 40, kRaw, 0},
        {"jpeg:40:50", COMPRESSION_JPEG, 0, 50, kRgb, 0},
        {"g3", COMPRESSION_CCITTFAX3, 0, 75, kRgb, 0},
        {"g3:1d", COMPRESSION_CCITTFAX3, 0, 75, kRgb, 0},
        {"g3:2d", COMPRESSION_CCITTFAX3, 0, 75, kRgb, k2d},
        {"g3:fill", COMPRESSION_CCITTFAX3, 0, 75, kRgb, kFill},
        {"g3:2d:fill", COMPRESSION_CCITTFAX3, 0, 75, kRgb, k2d | kFill},
        {"g4", COMPRESSION_CCITTFAX4, 0, 75, kRgb, 0},
        {"lzw", COMPRESSION_LZW, 0, 75, kRgb, 0},
        {"lzw:2", COMPRESSION_LZW, 2, 75, kRgb, 0},
        {"lzw:65535", COMPRESSION_LZW, 65535, 75, kRgb, 0},
        {"zip", COMPRESSION_ADOBE_DEFLATE, 0, 75, kRgb, 0},
        {"zip:3", COMPRESSION_ADOBE_DEFLATE, 3, 75, kRgb, 0},
    };
    for (const Settings &form : forms)
    {
        SCOPED_TRACE(form.argument);
        ppm2tiff_compression = static_cast<uint16_t>(-1);
        ppm2tiff_predictor = 0;
        ppm2tiff_quality = 75;
        ppm2tiff_jpegcolormode = JPEGCOLORMODE_RGB;
        ppm2tiff_g3opts = 0;
        EXPECT_EQ(compressOption(form.argument), 1);
        expectSettings(form);
    }
}

/* "jpeg", "g3", "lzw" and "zip", and the words after "g3:", are matched as
 * prefixes, and what follows a predictor and a ':' is not looked at.
 *
 * See issue #1314. */
TEST_F(Ppm2TiffInternalsOptions, SchemesAreMatchedAsPrefixes)
{
    EXPECT_EQ(compressOption("jpegfoo"), 1);
    EXPECT_EQ(ppm2tiff_compression, COMPRESSION_JPEG);
    EXPECT_EQ(compressOption("g3xyz"), 1);
    EXPECT_EQ(ppm2tiff_compression, COMPRESSION_CCITTFAX3);
    EXPECT_EQ(compressOption("lzwfoo"), 1);
    EXPECT_EQ(ppm2tiff_compression, COMPRESSION_LZW);
    EXPECT_EQ(compressOption("zipper"), 1);
    EXPECT_EQ(ppm2tiff_compression, COMPRESSION_ADOBE_DEFLATE);
    EXPECT_EQ(compressOption("lzw:2:junk"), 1);
    EXPECT_EQ(ppm2tiff_predictor, 2);
}

/* A predictor and the JPEG settings stay for a later option.
 *
 * See issue #1314. */
TEST_F(Ppm2TiffInternalsOptions, ValuesAreKeptForALaterOption)
{
    EXPECT_EQ(compressOption("lzw:2"), 1);
    EXPECT_EQ(compressOption("jpeg:40:r"), 1);
    EXPECT_EQ(compressOption("zip"), 1);
    expectSettings({"zip", COMPRESSION_ADOBE_DEFLATE, 2, 40, kRaw, 0});
}

/* A quality above 100 is accepted.
 *
 * See issue #1314. */
TEST_F(Ppm2TiffInternalsOptions, AQualityAboveOneHundredIsAccepted)
{
    EXPECT_EQ(compressOption("jpeg:101"), 1);
    EXPECT_EQ(ppm2tiff_quality, 101);
}

TEST_F(Ppm2TiffInternalsOptions, OtherArgumentsChangeNothing)
{
    for (const char *argument : {"", "lz", "zi", "NONE", "none:1", "packbits2",
                                 "g4:1", "g4x", "ccitt", "jpe", "deflate"})
    {
        SCOPED_TRACE(argument);
        EXPECT_EQ(compressOption(argument), 0);
        expectSettings({argument, COMPRESSION_PACKBITS, 0, 75, kRgb, 0});
    }
}

TEST_F(Ppm2TiffInternalsOptions, EachGroup3Word)
{
    EXPECT_EQ(g3Options("g3:1d"), 0U);
    EXPECT_EQ(g3Options("g3:2d"), k2d);
    EXPECT_EQ(g3Options("g3:fill"), kFill);
    EXPECT_EQ(g3Options("g3:2d:fill"), k2d | kFill);
    EXPECT_EQ(g3Options("g3:fill:2d"), k2d | kFill);
    /* "1d" takes the two-dimensional coding away again, and nothing else */
    EXPECT_EQ(g3Options("g3:fill:2d:1d"), kFill);
}

TEST_F(Ppm2TiffInternalsOptions, AGroup3ArgumentStartsFromNoOptions)
{
    EXPECT_EQ(g3Options("g3", k2d | kFill), 0U);
    EXPECT_EQ(g3Options("g3:fill", k2d), kFill);
}

/* See issue #1314. */
TEST_F(Ppm2TiffInternalsOptions, Group3WordsArePrefixes)
{
    EXPECT_EQ(g3Options("g3:2dxx"), k2d);
    EXPECT_EQ(g3Options("g3:filler:1dzz"), kFill);
}

#ifdef GTEST_HAS_DEATH_TEST

using Ppm2TiffInternalsOptionsDeathTest = Ppm2tiffState;

/* The usage text starts with the library's version, whose first line proves
 * that the usage function wrote it. */
TEST_F(Ppm2TiffInternalsOptionsDeathTest, AValueWhichIsRefusedExits)
{
    for (const char *argument :
         {"jpeg:", "jpeg:x", "jpeg:R", "jpeg:40x", "jpeg:99999999999",
          "lzw:", "lzw:x", "lzw:65536", "lzw:-1", "zip:", "zip:2x"})
    {
        SCOPED_TRACE(argument);
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                compressOption(argument);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nLIBTIFF, Version ");
    }
}

TEST_F(Ppm2TiffInternalsOptionsDeathTest, AWordWhichIsNotAGroup3OptionExits)
{
    for (const char *argument : {"g3:", "g3:3d", "g3:FILL", "g3:2d:", "g3::2d"})
    {
        SCOPED_TRACE(argument);
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                g3Options(argument);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nLIBTIFF, Version ");
    }
}

TEST_F(Ppm2TiffInternalsOptionsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            ppm2tiff_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
