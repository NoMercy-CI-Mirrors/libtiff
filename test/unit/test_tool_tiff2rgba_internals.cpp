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
#include <fstream>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "tiff2rgba_internals.h"
#include "tool_state_scan.h"

using namespace tiff2rgbainternals;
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
#define TIFF2RGBA_MEMBER(name, value) decltype(name) member_##name = name;
    TIFF2RGBA_STATE(TIFF2RGBA_MEMBER)
#undef TIFF2RGBA_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFF2RGBA_NAME(name, value) #name,
        TIFF2RGBA_STATE(TIFF2RGBA_NAME)
#undef TIFF2RGBA_NAME
    };
}

TEST(Tiff2rgbaInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFF2RGBA_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFF2RGBA_STATE(TIFF2RGBA_CHECK)
#undef TIFF2RGBA_CHECK
}

/* A variable added to the tool must be added to TIFF2RGBA_STATE, or it would
 * carry over from one test to the next. */
TEST(Tiff2rgbaInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFF2RGBA_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiff2rgba.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    EXPECT_EQ(moduleVariables(dir), listedVariables());
}

/* Every variable which the header declares is in the list too. */
TEST(Tiff2rgbaInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFF2RGBA_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiff2rgba.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    EXPECT_EQ(declaredVariables(dir + "/tiff2rgba.h"), listedVariables());
}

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
