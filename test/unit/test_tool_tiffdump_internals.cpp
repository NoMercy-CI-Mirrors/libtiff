/*
 * In-process tests of the tiffdump modules (tools/tiffdump/), linked against
 * the tool_tiffdump library.  This file checks the reset of the tool's
 * variables, and tests error.c and the usage function of options.c; the other
 * modules are tested in test_tool_tiffdump_internals_<module>.cpp.  The
 * command-line behaviour is tested by test_tool_tiffdump*.cpp, which run the
 * program.
 *
 * main() is not in the library: its option loop, the opening of each file and
 * the name printed before it are tested only by running the program.
 */

#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "tiffdump_internals.h"
#include "tool_state_scan.h"

using tiffdumptool::capture;
using tiffdumptool::Output;
using tiffdumptool::TiffdumpState;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(TiffdumpInternalsState, TIFFDUMP_STATE,
                TIFFTEST_TIFFDUMP_SOURCE_DIR, "tiffdump.h");

/* -------------------------------------------------------------------- */
/* error.c                                                               */

using TiffdumpInternalsError = TiffdumpState;

TEST_F(TiffdumpInternalsError, ADiagnosticNamesTheCurrentFile)
{
    const Output output =
        capture([] { tiffdump_Error("value %d of tag %s", 5, "x"); });
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "scratch.tif: value 5 of tag x.\n");
}

/* -------------------------------------------------------------------- */
/* The functions which exit                                              */

#ifdef GTEST_HAS_DEATH_TEST

using TiffdumpInternalsDeathTest = TiffdumpState;

TEST_F(TiffdumpInternalsDeathTest, FatalReportsAndExits)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffdump_Fatal("broken at %u", 7U);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nscratch.tif: broken at 7.\n");
}

TEST_F(TiffdumpInternalsDeathTest, ReadErrorNamesWhatWasRead)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffdump_ReadError("the thing");
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nscratch.tif: Error while reading the thing.\n");
}

TEST_F(TiffdumpInternalsDeathTest, TheUsageTextExitsWithAFailureStatus)
{
    char program[] = "dumper";
    tiffdump_appname = program;
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffdump_usage();
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\n\nDisplay directory information from TIFF files\n\n"
        "usage: dumper ");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
