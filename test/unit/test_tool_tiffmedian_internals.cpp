/*
 * In-process tests of the tiffmedian modules (tools/tiffmedian/), linked
 * against the tool_tiffmedian library.  This file checks the reset of the
 * tool's variables and tests options.c; the other modules are tested in
 * test_tool_tiffmedian_internals_*.cpp.  The command-line behaviour is tested
 * by test_tool_tiffmedian*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its opening and checking of
 * the files, its making of the colour boxes, the colour map which it takes
 * from them, the tags it writes and the two allocations which make it exit
 * are tested only by running the program.
 */

#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "tiffmedian_internals.h"

using namespace tiffmedianinternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(TiffmedianInternalsState, TIFFMEDIAN_STATE,
                TIFFTEST_TIFFMEDIAN_SOURCE_DIR, "tiffmedian.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

/* The result of -c with the argument @p argument, which the tool may write
 * to. */
int compressOption(std::string argument)
{
    return tiffmedian_processCompressOptions(argument.data());
}

using TiffmedianInternalsOptions = TiffmedianState;

struct Form
{
    const char *argument;
    uint16_t compression;
    uint16_t predictor;
};

TEST_F(TiffmedianInternalsOptions, EachSchemeSetsTheCompression)
{
    const Form forms[] = {
        {"none", COMPRESSION_NONE, 0},
        {"packbits", COMPRESSION_PACKBITS, 0},
        {"lzw", COMPRESSION_LZW, 0},
        {"lzw:2", COMPRESSION_LZW, 2},
        {"zip", COMPRESSION_ADOBE_DEFLATE, 0},
        {"zip:3", COMPRESSION_ADOBE_DEFLATE, 3},
        /* what follows a predictor and a ':' is not looked at */
        {"lzw:2:9", COMPRESSION_LZW, 2},
        {"zip:65535", COMPRESSION_ADOBE_DEFLATE, 65535},
    };
    for (const Form &form : forms)
    {
        SCOPED_TRACE(form.argument);
        tiffmedian_predictor = 0;
        tiffmedian_compression = static_cast<uint16_t>(-1);
        EXPECT_EQ(compressOption(form.argument), 1);
        EXPECT_EQ(tiffmedian_compression, form.compression);
        EXPECT_EQ(tiffmedian_predictor, form.predictor);
    }
}

/* "lzw" and "zip" are matched as prefixes, and a predictor stays for a later
 * option without one.
 *
 * See issue #1328. */
TEST_F(TiffmedianInternalsOptions, LzwAndZipArePrefixes)
{
    EXPECT_EQ(compressOption("lzwfoo:2"), 1);
    EXPECT_EQ(tiffmedian_compression, COMPRESSION_LZW);
    EXPECT_EQ(tiffmedian_predictor, 2);
    EXPECT_EQ(compressOption("zipper"), 1);
    EXPECT_EQ(tiffmedian_compression, COMPRESSION_ADOBE_DEFLATE);
    EXPECT_EQ(tiffmedian_predictor, 2);
}

TEST_F(TiffmedianInternalsOptions, OtherArgumentsChangeNothing)
{
    for (const char *argument :
         {"", "lz", "zi", "NONE", "none:1", "packbits2", "jpeg", "g4"})
    {
        SCOPED_TRACE(argument);
        EXPECT_EQ(compressOption(argument), 0);
        EXPECT_EQ(tiffmedian_compression, static_cast<uint16_t>(-1));
        EXPECT_EQ(tiffmedian_predictor, 0);
    }
}

#ifdef GTEST_HAS_DEATH_TEST

using TiffmedianInternalsOptionsDeathTest = TiffmedianState;

/* The usage text starts with the library's version, whose first line proves
 * that the usage function wrote it. */
TEST_F(TiffmedianInternalsOptionsDeathTest, APredictorWhichIsNoNumberExits)
{
    for (const char *argument :
         {"lzw:", "lzw:x", "lzw:65536", "lzw:-1", "zip:", "zip:2x"})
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

TEST_F(TiffmedianInternalsOptionsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffmedian_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
