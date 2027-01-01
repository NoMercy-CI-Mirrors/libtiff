/*
 * In-process tests of the raw2tiff modules (tools/raw2tiff/), linked against
 * the tool_raw2tiff library.  This file checks the reset of the tool's
 * variables and tests options.c; swab.c is tested in
 * test_tool_raw2tiff_internals_swab.cpp and guess.c in
 * test_tool_raw2tiff_internals_guess.cpp.  The command-line behaviour is
 * tested by test_tool_raw2tiff*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its checks of the sizes, the
 * tags it writes and its reading loop are tested only by running the program.
 */

/* Before any system header: where it selects 64-bit file offsets, the type of
 * the header size which raw2tiff_guessSize() takes depends on it. */
#include "tif_config.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "raw2tiff_internals.h"

using namespace raw2tiffinternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(Raw2TiffInternalsState, RAW2TIFF_STATE,
                TIFFTEST_RAW2TIFF_SOURCE_DIR, "raw2tiff.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

/* The result of -c with the argument @p argument, which the tool may write
 * to. */
int compressOption(std::string argument)
{
    return raw2tiff_processCompressOptions(argument.data());
}

/* The variables as an option has left them. */
struct Settings
{
    const char *argument;
    uint16_t compression;
    uint16_t predictor;
    int quality;
    int jpegcolormode;
};

void expectSettings(const Settings &want)
{
    EXPECT_EQ(raw2tiff_compression, want.compression);
    EXPECT_EQ(raw2tiff_predictor, want.predictor);
    EXPECT_EQ(raw2tiff_quality, want.quality);
    EXPECT_EQ(raw2tiff_jpegcolormode, want.jpegcolormode);
}

constexpr int kRgb = JPEGCOLORMODE_RGB;
constexpr int kRaw = JPEGCOLORMODE_RAW;

class Raw2TiffInternalsOptions : public Raw2tiffState
{
  protected:
    static void startAgain() { reset(); }
};

/* Each form changes only what it names. */
TEST_F(Raw2TiffInternalsOptions, EachFormSetsItsVariables)
{
    const Settings forms[] = {
        {"none", COMPRESSION_NONE, 0, 75, kRgb},
        {"packbits", COMPRESSION_PACKBITS, 0, 75, kRgb},
        {"jpeg", COMPRESSION_JPEG, 0, 75, kRgb},
        {"jpeg:0", COMPRESSION_JPEG, 0, 0, kRgb},
        {"jpeg:40", COMPRESSION_JPEG, 0, 40, kRgb},
        {"jpeg:r", COMPRESSION_JPEG, 0, 75, kRaw},
        {"jpeg:40:r", COMPRESSION_JPEG, 0, 40, kRaw},
        {"jpeg:r:40", COMPRESSION_JPEG, 0, 40, kRaw},
        {"jpeg:40:50", COMPRESSION_JPEG, 0, 50, kRgb},
        {"lzw", COMPRESSION_LZW, 0, 75, kRgb},
        {"lzw:2", COMPRESSION_LZW, 2, 75, kRgb},
        {"lzw:65535", COMPRESSION_LZW, 65535, 75, kRgb},
        {"zip", COMPRESSION_ADOBE_DEFLATE, 0, 75, kRgb},
        {"zip:3", COMPRESSION_ADOBE_DEFLATE, 3, 75, kRgb},
    };
    for (const Settings &form : forms)
    {
        SCOPED_TRACE(form.argument);
        startAgain();
        EXPECT_EQ(compressOption(form.argument), 1);
        expectSettings(form);
    }
}

/* "jpeg", "lzw" and "zip" are matched as prefixes, what follows a predictor
 * and a ':' is not looked at, and any word which starts with 'r' selects the
 * raw colour mode.
 *
 * See issue #1315. */
TEST_F(Raw2TiffInternalsOptions, SchemesAreMatchedAsPrefixes)
{
    EXPECT_EQ(compressOption("jpegfoo"), 1);
    EXPECT_EQ(raw2tiff_compression, COMPRESSION_JPEG);
    EXPECT_EQ(compressOption("jpeg:rubbish"), 1);
    EXPECT_EQ(raw2tiff_jpegcolormode, kRaw);
    EXPECT_EQ(compressOption("lzwfoo"), 1);
    EXPECT_EQ(raw2tiff_compression, COMPRESSION_LZW);
    EXPECT_EQ(compressOption("zipper"), 1);
    EXPECT_EQ(raw2tiff_compression, COMPRESSION_ADOBE_DEFLATE);
    EXPECT_EQ(compressOption("lzw:2:junk"), 1);
    EXPECT_EQ(raw2tiff_predictor, 2);
}

/* A predictor and the JPEG settings stay for a later option.
 *
 * See issue #1315. */
TEST_F(Raw2TiffInternalsOptions, ValuesAreKeptForALaterOption)
{
    EXPECT_EQ(compressOption("lzw:2"), 1);
    EXPECT_EQ(compressOption("jpeg:40:r"), 1);
    EXPECT_EQ(compressOption("zip"), 1);
    expectSettings({"zip", COMPRESSION_ADOBE_DEFLATE, 2, 40, kRaw});
}

/* A quality above 100 is accepted.
 *
 * See issue #1315. */
TEST_F(Raw2TiffInternalsOptions, AQualityAboveOneHundredIsAccepted)
{
    EXPECT_EQ(compressOption("jpeg:101"), 1);
    EXPECT_EQ(raw2tiff_quality, 101);
}

TEST_F(Raw2TiffInternalsOptions, OtherArgumentsChangeNothing)
{
    for (const char *argument : {"", "lz", "zi", "jpe", "NONE", "none:1",
                                 "packbits2", "g3", "g4", "deflate"})
    {
        SCOPED_TRACE(argument);
        EXPECT_EQ(compressOption(argument), 0);
        expectSettings({argument, static_cast<uint16_t>(-1), 0, 75, kRgb});
    }
}

#ifdef GTEST_HAS_DEATH_TEST

using Raw2TiffInternalsOptionsDeathTest = Raw2tiffState;

/* The usage text starts with the library's version, whose first line proves
 * that the usage function wrote it. */
TEST_F(Raw2TiffInternalsOptionsDeathTest, AValueWhichIsRefusedExits)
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

TEST_F(Raw2TiffInternalsOptionsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            raw2tiff_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
