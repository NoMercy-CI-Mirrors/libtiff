/*
 * In-process tests of the tiffinfo modules (tools/tiffinfo/), linked against
 * the tool_tiffinfo library.  This file checks the reset of the tool's
 * variables, and tests error.c and the usage function of options.c; the other
 * modules are tested in test_tool_tiffinfo_internals_<module>.cpp.  The
 * command-line behaviour is tested by test_tool_tiffinfo*.cpp, which run the
 * program.
 *
 * main() is not in the library: its option loop, the choice of directory and
 * the EXIF, GPS and SubIFD directories are tested only by running the
 * program.
 */

#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "tiffinfo_internals.h"
#include "tool_state_scan.h"

using tinfotest::capture;
using tinfotest::Output;
using tinfotest::TiffinfoState;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

TOOLSTATE_TESTS(TiffinfoInternalsState, TIFFINFO_STATE,
                TIFFTEST_TIFFINFO_SOURCE_DIR, "tiffinfo.h");

/* -------------------------------------------------------------------- */
/* error.c                                                               */

using TiffinfoInternalsError = TiffinfoState;

TEST_F(TiffinfoInternalsError, TheHandlerPassesOnToTheOneBefore)
{
    installHandler();
    TIFFError("SomeModule", "message %d", 5);
    ASSERT_EQ(errors().size(), 1U);
    EXPECT_EQ(errors()[0], "SomeModule: message 5");
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

/* With no handler before it, the tool's only records the failure. */
TEST_F(TiffinfoInternalsError, TheHandlerWithNoneBefore)
{
    TIFFSetErrorHandler(tiffinfo_PrivateErrorHandler);
    const Output output = capture([] { TIFFError("SomeModule", "message"); });
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "");
    EXPECT_TRUE(errors().empty());
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

TEST_F(TiffinfoInternalsError, TheHandlerReportsTheLibrarysErrors)
{
    installHandler();
    ASSERT_NE(openImage(tinfotest::stripLayout(), tinfotest::stripChunks()),
              nullptr);
    uint8_t byte = 0;
    EXPECT_EQ(TIFFReadEncodedStrip(tif_, 99, &byte, 1), -1);
    EXPECT_EQ(errors().size(), 1U);
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

TEST_F(TiffinfoInternalsError, TheMemoryLimitIsReported)
{
    tiffinfo_maxMalloc = 1024;
    const Output output = capture([] { tiffinfo_MemoryLimitExceeded(1025); });
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err,
              "Memory allocation attempt 1025 over memory limit (1024)\n");
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

/* -------------------------------------------------------------------- */
/* tiffinfo_usage()                                                      */

#ifdef GTEST_HAS_DEATH_TEST

using TiffinfoInternalsUsageDeathTest = TiffinfoState;

/* A status of success is tested through the command line (-h): a death test
 * which expects it fails under LeakSanitizer on macOS. */
TEST_F(TiffinfoInternalsUsageDeathTest, TheUsageTextExitsWithTheCodeGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffinfo_usage(EXIT_FAILURE);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE), "calling\nLIBTIFF, Version");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
