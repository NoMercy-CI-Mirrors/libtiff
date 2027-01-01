/*
 * In-process tests of the rgb2ycbcr modules (tools/rgb2ycbcr/), linked
 * against the tool_rgb2ycbcr library.  This file checks the reset of the
 * tool's variables and tests options.c; the other modules are tested in
 * test_tool_rgb2ycbcr_internals_*.cpp.  The command-line behaviour is tested
 * by test_tool_rgb2ycbcr*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its opening of the files and
 * its loop over the inputs and their directories are tested only by running
 * the program.
 */

#include <cstdio>
#include <cstdlib>

#include <gtest/gtest.h>

#include "rgb2ycbcr_internals.h"

using namespace rgb2ycbcrinternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(Rgb2YCbCrInternalsState, RGB2YCBCR_STATE,
                TIFFTEST_RGB2YCBCR_SOURCE_DIR, "rgb2ycbcr.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

#ifdef GTEST_HAS_DEATH_TEST

using Rgb2YCbCrInternalsDeathTest = Rgb2YCbCrState;

/* The usage text starts with the library's version, whose first line proves
 * that the usage function wrote it.  The command-line tests compare the whole
 * text. */
TEST_F(Rgb2YCbCrInternalsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            rgb2ycbcr_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

/* EXIT_SUCCESS, which main() never gives it, prints the text to standard
 * output, which a death test does not read: only the status is checked. */
TEST_F(Rgb2YCbCrInternalsDeathTest, TheUsageTextOfSuccessExitsWithSuccess)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            rgb2ycbcr_usage(EXIT_SUCCESS);
        },
        ::testing::ExitedWithCode(EXIT_SUCCESS), "calling\n");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
