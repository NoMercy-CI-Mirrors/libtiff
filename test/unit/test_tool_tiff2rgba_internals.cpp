/*
 * In-process tests of the tiff2rgba modules (tools/tiff2rgba/), linked
 * against the tool_tiff2rgba library.  This file checks the reset of the
 * tool's variables and tests options.c; the other modules are tested in
 * test_tool_tiff2rgba_internals_<module>.cpp.  The command-line behaviour is
 * tested by test_tool_tiff2rgba*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its opening of the files
 * and its loop over the directories are tested only by running the program.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "tiff2rgba_internals.h"
#include "tool_state_scan.h"

using namespace tiff2rgbainternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(Tiff2rgbaInternalsState, TIFF2RGBA_STATE,
                TIFFTEST_TIFF2RGBA_SOURCE_DIR, "tiff2rgba.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

#ifdef GTEST_HAS_DEATH_TEST

using Tiff2rgbaInternalsDeathTest = Tiff2rgbaState;

TEST_F(Tiff2rgbaInternalsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    /* The text starts with the library's version, whose first line proves
     * that the usage function wrote it.  The command-line tests compare the
     * whole text, on both streams. */
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiff2rgba_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
