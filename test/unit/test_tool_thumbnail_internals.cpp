/*
 * In-process tests of the thumbnail modules (tools/thumbnail/), linked
 * against the tool_thumbnail library.  This file checks the reset of the
 * tool's variables and tests options.c; the other modules are tested in
 * test_tool_thumbnail_internals_*.cpp.  The command-line behaviour is tested
 * by test_tool_thumbnail*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its opening of the files,
 * its allocation of the thumbnail and its loop over the directories are
 * tested only by running the program.
 */

#include <cstdio>
#include <cstdlib>

#include <gtest/gtest.h>

#include "thumbnail_internals.h"

using namespace thumbnailinternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(ThumbnailInternalsState, THUMBNAIL_STATE,
                TIFFTEST_THUMBNAIL_SOURCE_DIR, "thumbnail.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

#ifdef GTEST_HAS_DEATH_TEST

using ThumbnailInternalsDeathTest = ThumbnailState;

/* The usage text starts with the library's version, whose first line proves
 * that the usage function wrote it.  The command-line tests compare the whole
 * text. */
TEST_F(ThumbnailInternalsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            thumbnail_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

/* EXIT_SUCCESS, which main() never gives it, prints the text to standard
 * output, which a death test does not read: only the status is checked. */
TEST_F(ThumbnailInternalsDeathTest, TheUsageTextOfSuccessExitsWithSuccess)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            thumbnail_usage(EXIT_SUCCESS);
        },
        ::testing::ExitedWithCode(EXIT_SUCCESS), "calling\n");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
