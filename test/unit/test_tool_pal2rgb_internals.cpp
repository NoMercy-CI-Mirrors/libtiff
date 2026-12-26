/*
 * In-process tests of the pal2rgb modules (tools/pal2rgb/), linked against
 * the tool_pal2rgb library.  This file checks the reset of the tool's
 * variables and tests options.c; cmap.c and tags.c are tested in
 * test_tool_pal2rgb_internals_<module>.cpp.  The command-line behaviour is
 * tested by test_tool_pal2rgb*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its checks of the input,
 * the tags it sets, its scaling of a 16-bit colour map and its conversion
 * loop are tested only by running the program.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <ostream>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "pal2rgb_internals.h"
#include "tiff_test_support.h"
#include "tool_state_scan.h"

using pal2rgbinternals::Pal2rgbState;
using tifftest::capture;
using tifftest::Output;
using toolstate::declaredVariables;
using toolstate::moduleVariables;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

/* Each variable as it was when the program started: constant-initialised
 * variables have their values before any dynamic initialisation. */
struct Snapshot
{
#define PAL2RGB_MEMBER(name, value) decltype(name) member_##name = name;
    PAL2RGB_STATE(PAL2RGB_MEMBER)
#undef PAL2RGB_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define PAL2RGB_NAME(name, value) #name,
        PAL2RGB_STATE(PAL2RGB_NAME)
#undef PAL2RGB_NAME
    };
}

TEST(Pal2rgbInternalsState, ListedValuesAreTheStartUpValues)
{
#define PAL2RGB_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    PAL2RGB_STATE(PAL2RGB_CHECK)
#undef PAL2RGB_CHECK
}

/* A variable added to the tool must be added to PAL2RGB_STATE, or it would
 * carry over from one test to the next. */
TEST(Pal2rgbInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_PAL2RGB_SOURCE_DIR;
    if (!std::ifstream(dir + "/pal2rgb.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    EXPECT_EQ(moduleVariables(dir), listedVariables());
}

/* Every variable which the header declares is in the list too. */
TEST(Pal2rgbInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_PAL2RGB_SOURCE_DIR;
    if (!std::ifstream(dir + "/pal2rgb.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    EXPECT_EQ(declaredVariables(dir + "/pal2rgb.h"), listedVariables());
}

/* -------------------------------------------------------------------- */
/* options.c                                                              */

/* A -c argument, and the variables which it leaves. */
struct Form
{
    const char *name;
    const char *argument;
    uint16_t compression;
    uint16_t predictor;
    int quality;
    int colorMode;
};

/* GoogleTest prints a parameter with this. */
void PrintTo(const Form &form, std::ostream *out) { *out << form.argument; }

class Pal2rgbInternalsOptions : public Pal2rgbState,
                                public ::testing::WithParamInterface<Form>
{
};

TEST_P(Pal2rgbInternalsOptions, SetsTheCompressionVariables)
{
    const Form &form = GetParam();
    std::string argument = form.argument;
    int value = -1;
    const Output output = capture(
        [&] { value = pal2rgb_processCompressOptions(argument.data()); });
    EXPECT_EQ(value, 1);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(pal2rgb_compression, form.compression);
    EXPECT_EQ(pal2rgb_predictor, form.predictor);
    EXPECT_EQ(pal2rgb_quality, form.quality);
    EXPECT_EQ(pal2rgb_jpegcolormode, form.colorMode);
    /* The argument is not changed. */
    EXPECT_EQ(argument, form.argument);
}

constexpr int kRgb = JPEGCOLORMODE_RGB;
constexpr int kRaw = JPEGCOLORMODE_RAW;

/* TODO(maintainer): cite the issue number once filed.  Text after "lzw",
 * "zip" and "jpeg" is ignored, though "nonex" and "packbitsx" are refused:
 * the last three rows.
 *
 * TODO(maintainer): cite the issue number once filed.  A JPEG quality above
 * 100 is accepted: the row "jpegQualityAbove100". */
INSTANTIATE_TEST_SUITE_P(
    Forms, Pal2rgbInternalsOptions,
    ::testing::Values(
        Form{"none", "none", COMPRESSION_NONE, 0, 75, kRgb},
        Form{"packbits", "packbits", COMPRESSION_PACKBITS, 0, 75, kRgb},
        Form{"jpeg", "jpeg", COMPRESSION_JPEG, 0, 75, kRgb},
        Form{"jpegQuality", "jpeg:50", COMPRESSION_JPEG, 0, 50, kRgb},
        Form{"jpegZero", "jpeg:0", COMPRESSION_JPEG, 0, 0, kRgb},
        Form{"jpegQualityAbove100", "jpeg:101", COMPRESSION_JPEG, 0, 101, kRgb},
        Form{"jpegRaw", "jpeg:r", COMPRESSION_JPEG, 0, 75, kRaw},
        Form{"jpegQualityRaw", "jpeg:50:r", COMPRESSION_JPEG, 0, 50, kRaw},
        Form{"jpegRawQuality", "jpeg:r:50", COMPRESSION_JPEG, 0, 50, kRaw},
        Form{"lzw", "lzw", COMPRESSION_LZW, 0, 75, kRgb},
        Form{"lzwPredictor", "lzw:2", COMPRESSION_LZW, 2, 75, kRgb},
        Form{"lzwLargestPredictor", "lzw:65535", COMPRESSION_LZW, 65535, 75,
             kRgb},
        Form{"zip", "zip", COMPRESSION_ADOBE_DEFLATE, 0, 75, kRgb},
        Form{"zipPredictor", "zip:2", COMPRESSION_ADOBE_DEFLATE, 2, 75, kRgb},
        Form{"lzwTrailingText", "lzwfoo", COMPRESSION_LZW, 0, 75, kRgb},
        Form{"zipTrailingText", "zipfoo", COMPRESSION_ADOBE_DEFLATE, 0, 75,
             kRgb},
        Form{"jpegTrailingText", "jpegfoo", COMPRESSION_JPEG, 0, 75, kRgb}),
    [](const ::testing::TestParamInfo<Form> &info)
    { return std::string(info.param.name); });

using Pal2rgbInternalsCompressionNames = Pal2rgbState;

TEST_F(Pal2rgbInternalsCompressionNames, AnUnknownNameChangesNothing)
{
    for (const char *name : {"", "NONE", "nonex", "packbitsx", "g3", "g4",
                             "g3:1d:fill", "jpe", "lz", "deflate"})
    {
        SCOPED_TRACE(name);
        std::string argument = name;
        int value = -1;
        const Output output = capture(
            [&] { value = pal2rgb_processCompressOptions(argument.data()); });
        EXPECT_EQ(value, 0);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "");
        EXPECT_EQ(pal2rgb_compression, static_cast<uint16_t>(-1));
        EXPECT_EQ(pal2rgb_predictor, 0);
        EXPECT_EQ(pal2rgb_quality, 75);
        EXPECT_EQ(pal2rgb_jpegcolormode, JPEGCOLORMODE_RGB);
    }
}

/* A later -c replaces the compression, and keeps what it does not name. */
TEST_F(Pal2rgbInternalsCompressionNames, ALaterArgumentKeepsEarlierValues)
{
    for (const char *name : {"lzw:2", "jpeg:30:r", "zip"})
    {
        std::string argument = name;
        EXPECT_EQ(pal2rgb_processCompressOptions(argument.data()), 1) << name;
    }
    EXPECT_EQ(pal2rgb_compression, COMPRESSION_ADOBE_DEFLATE);
    EXPECT_EQ(pal2rgb_predictor, 2);
    EXPECT_EQ(pal2rgb_quality, 30);
    EXPECT_EQ(pal2rgb_jpegcolormode, JPEGCOLORMODE_RAW);
}

#ifdef GTEST_HAS_DEATH_TEST

using Pal2rgbInternalsDeathTest = Pal2rgbState;

TEST_F(Pal2rgbInternalsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    /* The text starts with the library's version, whose first line proves
     * that the usage function wrote it.  The command-line tests compare the
     * whole text. */
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            pal2rgb_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

/* A sub-option which cannot be read ends the program with the usage text. */
TEST_F(Pal2rgbInternalsDeathTest, ABadSubOptionExitsWithTheUsageText)
{
    for (const char *name : {"jpeg:x", "jpeg:", "jpeg:50:x", "jpeg:99999999999",
                             "lzw:", "lzw:x", "lzw:65536", "zip:-1", "zip:2x"})
    {
        SCOPED_TRACE(name);
        EXPECT_EXIT(
            {
                std::string argument = name;
                std::fputs("calling\n", stderr);
                pal2rgb_processCompressOptions(argument.data());
                std::exit(3);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nLIBTIFF, Version ");
    }
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
