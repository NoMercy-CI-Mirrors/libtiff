/*
 * In-process tests of the fax2tiff modules (tools/fax2tiff/), linked against
 * the tool_fax2tiff library.  This file checks the reset of the tool's
 * variables, whose start-up values are those of options.c and copy.c, and
 * tests the usage function; copy.c is tested in
 * test_tool_fax2tiff_internals_copy.cpp.  The command-line behaviour is tested
 * by test_tool_fax2tiff*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, its row buffers, the input
 * handle, the tags it writes and its loop over the inputs are tested only by
 * running the program.
 */

#include <cstdio>

#include <gtest/gtest.h>

#include "fax2tiff_internals.h"

using namespace fax2tiffinternals;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(Fax2TiffInternalsState, FAX2TIFF_STATE,
                TIFFTEST_FAX2TIFF_SOURCE_DIR, "fax2tiff.h");

/* -------------------------------------------------------------------- */
/* options.c                                                              */

#ifdef GTEST_HAS_DEATH_TEST

using Fax2TiffInternalsOptionsDeathTest = Fax2tiffState;

/* The usage text goes to standard error with any status but success, which
 * the command-line tests show with "-h". */
TEST_F(Fax2TiffInternalsOptionsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            fax2tiff_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
