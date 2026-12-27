/*
 * In-process tests of the tiffdither modules (tools/tiffdither/), linked
 * against the tool_tiffdither library.  This file checks the reset of the
 * tool's variables and tests options.c; dither.c is tested in
 * test_tool_tiffdither_internals_dither.cpp.  The command-line behaviour is
 * tested by test_tool_tiffdither*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its checks of the input, the
 * tags it sets and its loop over the directories are tested only by running
 * the program.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "tiffdither_internals.h"
#include "tool_state_scan.h"

using namespace tiffditherinternals;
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
#define TIFFDITHER_MEMBER(name, value) decltype(name) member_##name = name;
    TIFFDITHER_STATE(TIFFDITHER_MEMBER)
#undef TIFFDITHER_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFFDITHER_NAME(name, value) #name,
        TIFFDITHER_STATE(TIFFDITHER_NAME)
#undef TIFFDITHER_NAME
    };
}

TEST(TiffditherInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFFDITHER_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFFDITHER_STATE(TIFFDITHER_CHECK)
#undef TIFFDITHER_CHECK
}

/* A variable added to the tool must be added to TIFFDITHER_STATE, or it would
 * carry over from one test to the next. */
TEST(TiffditherInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFFDITHER_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffdither.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    EXPECT_EQ(moduleVariables(dir), listedVariables());
}

/* Every variable which the header declares is in the list too. */
TEST(TiffditherInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFFDITHER_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffdither.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    EXPECT_EQ(declaredVariables(dir + "/tiffdither.h"), listedVariables());
}

/* -------------------------------------------------------------------- */
/* options.c                                                              */

class TiffditherInternalsOptions : public TiffditherState
{
  protected:
    /* tiffdither_processCompressOptions() of a copy of @p argument, as it
     * takes a string which it may change. */
    static int process(std::string argument)
    {
        return tiffdither_processCompressOptions(argument.data());
    }

    static void g3(std::string argument)
    {
        tiffdither_processG3Options(argument.data());
    }
};

TEST_F(TiffditherInternalsOptions, NoneAndPackBits)
{
    EXPECT_EQ(process("none"), 1);
    EXPECT_EQ(tiffdither_compression, COMPRESSION_NONE);
    EXPECT_EQ(process("packbits"), 1);
    EXPECT_EQ(tiffdither_compression, COMPRESSION_PACKBITS);
}

TEST_F(TiffditherInternalsOptions, Group4)
{
    EXPECT_EQ(process("g4"), 1);
    EXPECT_EQ(tiffdither_compression, COMPRESSION_CCITTFAX4);
    EXPECT_EQ(tiffdither_group3options, 0U);
}

/* Each form of g3 from the start-up state.  Only the start of each option is
 * compared. */
TEST_F(TiffditherInternalsOptions, EveryFormOfGroup3)
{
    const uint32_t twoD = GROUP3OPT_2DENCODING;
    const uint32_t fill = GROUP3OPT_FILLBITS;
    const struct
    {
        const char *value;
        uint32_t expected;
    } cases[] = {{"g3", 0},
                 {"g3:1d", 0},
                 {"g3:2d", twoD},
                 {"g3:fill", fill},
                 {"g3:2d:fill", twoD | fill},
                 {"g3:fill:2d", twoD | fill},
                 {"g3:2d:1d", 0},
                 {"g3:fill:1d", fill},
                 {"g3junk", 0},
                 {"g3x:fill", fill},
                 {"g3:2dxx", twoD}};
    for (const auto &c : cases)
    {
        resetState();
        EXPECT_EQ(process(c.value), 1) << c.value;
        EXPECT_EQ(tiffdither_compression, COMPRESSION_CCITTFAX3) << c.value;
        EXPECT_EQ(tiffdither_group3options, c.expected) << c.value;
    }
}

/* The options of an earlier argument are kept; only 1d clears one. */
TEST_F(TiffditherInternalsOptions, Group3OptionsAccumulate)
{
    g3("g3:fill");
    g3("g3:2d");
    EXPECT_EQ(tiffdither_group3options,
              uint32_t{GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS});
    g3("g3");
    EXPECT_EQ(tiffdither_group3options,
              uint32_t{GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS});
    g3("g3:1d");
    EXPECT_EQ(tiffdither_group3options, uint32_t{GROUP3OPT_FILLBITS});
}

/* tiffdither_processG3Options() reads only what follows each ':', whatever
 * comes before the first, and leaves the compression alone. */
TEST_F(TiffditherInternalsOptions, Group3ReadsWhatFollowsEachColon)
{
    g3("anything:2d:fill");
    EXPECT_EQ(tiffdither_group3options,
              uint32_t{GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS});
    g3("2d");
    EXPECT_EQ(tiffdither_group3options,
              uint32_t{GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS});
    EXPECT_EQ(tiffdither_compression, COMPRESSION_PACKBITS);
}

/* lzw and zip take an optional predictor, any number of 16 bits; without one
 * the variable keeps its value.  Trailing characters after the name are
 * taken. */
TEST_F(TiffditherInternalsOptions, LzwAndZip)
{
    const struct
    {
        const char *value;
        uint16_t compression;
        uint16_t predictor;
    } cases[] = {{"lzw", COMPRESSION_LZW, 7},
                 {"lzw:0", COMPRESSION_LZW, 0},
                 {"lzw:2", COMPRESSION_LZW, 2},
                 {"lzw:65535", COMPRESSION_LZW, 65535},
                 {"lzwjunk", COMPRESSION_LZW, 7},
                 {"zip", COMPRESSION_ADOBE_DEFLATE, 7},
                 {"zip:0", COMPRESSION_ADOBE_DEFLATE, 0},
                 {"zip:3", COMPRESSION_ADOBE_DEFLATE, 3},
                 {"zipper", COMPRESSION_ADOBE_DEFLATE, 7}};
    for (const auto &c : cases)
    {
        tiffdither_predictor = 7;
        EXPECT_EQ(process(c.value), 1) << c.value;
        EXPECT_EQ(tiffdither_compression, c.compression) << c.value;
        EXPECT_EQ(tiffdither_predictor, c.predictor) << c.value;
    }
}

TEST_F(TiffditherInternalsOptions, AnUnknownNameChangesNothing)
{
    for (const char *value : {"", "bogus", "G3", "None", "nonex", "packbit",
                              "g4x", "g4:1", "jpeg", "deflate", "lz"})
    {
        EXPECT_EQ(process(value), 0) << "'" << value << "'";
    }
    EXPECT_EQ(tiffdither_compression, COMPRESSION_PACKBITS);
    EXPECT_EQ(tiffdither_predictor, 0);
    EXPECT_EQ(tiffdither_group3options, 0U);
}

/* -------------------------------------------------------------------- */
/* The places where options.c exits                                       */

#ifdef GTEST_HAS_DEATH_TEST

using TiffditherInternalsDeathTest = TiffditherState;

/* The usage text starts with the library's version, whose first line proves
 * that the usage function wrote it.  The command-line tests compare the whole
 * text, on both streams. */
const char *const kUsageAfterMarker = "calling\nLIBTIFF, Version ";

TEST_F(TiffditherInternalsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffdither_usage(2);
        },
        ::testing::ExitedWithCode(2), kUsageAfterMarker);
}

TEST_F(TiffditherInternalsDeathTest, ABadGroup3OptionExits)
{
    for (const char *value : {"g3:", "g3:3d", "g3:fill:", "g3::2d", "g3:2d:x"})
    {
        std::string argument = value;
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                tiffdither_processG3Options(argument.data());
            },
            ::testing::ExitedWithCode(EXIT_FAILURE), kUsageAfterMarker)
            << value;
    }
}

TEST_F(TiffditherInternalsDeathTest, ABadPredictorExits)
{
    for (const char *value : {"lzw:", "lzw:x", "lzw:-1", "lzw:65536", "lzw:2x",
                              "zip:", "zip:x", "zip:-1", "zip:65536"})
    {
        std::string argument = value;
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                (void)tiffdither_processCompressOptions(argument.data());
            },
            ::testing::ExitedWithCode(EXIT_FAILURE), kUsageAfterMarker)
            << value;
    }
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
