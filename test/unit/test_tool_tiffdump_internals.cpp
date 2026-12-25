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
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffdump_internals.h"
#include "tool_state_scan.h"

using tiffdumptool::capture;
using tiffdumptool::Output;
using tiffdumptool::TiffdumpState;
using toolstate::definedVariable;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

/* Each variable as it was when the program started: constant-initialised
 * variables have their values before any dynamic initialisation. */
struct Snapshot
{
#define TIFFDUMP_MEMBER(name, value) decltype(name) member_##name = name;
    TIFFDUMP_STATE(TIFFDUMP_MEMBER)
#undef TIFFDUMP_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFFDUMP_NAME(name, value) #name,
        TIFFDUMP_STATE(TIFFDUMP_NAME)
#undef TIFFDUMP_NAME
    };
}

TEST(TiffdumpInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFFDUMP_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFFDUMP_STATE(TIFFDUMP_CHECK)
#undef TIFFDUMP_CHECK
}

/* A variable added to the tool must be added to TIFFDUMP_STATE, or it would
 * carry over from one test to the next. */
TEST(TiffdumpInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFFDUMP_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffdump.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    std::set<std::string> found;
    /* Every module of the library: all the C files but main.c. */
    std::vector<std::filesystem::path> modules;
    for (const auto &entry : std::filesystem::directory_iterator(dir))
    {
        const std::filesystem::path &path = entry.path();
        if (path.extension() == ".c" && path.filename() != "main.c")
        {
            modules.push_back(path);
        }
    }
    ASSERT_FALSE(modules.empty()) << dir;
    for (const std::filesystem::path &module : modules)
    {
        std::ifstream source(module);
        ASSERT_TRUE(source) << module;
        std::string line;
        while (std::getline(source, line))
        {
            const std::string name = definedVariable(line);
            if (!name.empty())
            {
                found.insert(name);
            }
        }
    }
    EXPECT_EQ(found, listedVariables());
}

/* Every variable which the header declares is in the list too. */
TEST(TiffdumpInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFFDUMP_SOURCE_DIR;
    std::ifstream header(dir + "/tiffdump.h");
    if (!header)
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    std::set<std::string> declared;
    std::string line;
    while (std::getline(header, line))
    {
        const size_t at = line.find("extern ");
        if (at == std::string::npos || line.find(';') == std::string::npos)
        {
            continue;
        }
        const std::string name =
            definedVariable(line.substr(at + std::string("extern ").size()));
        ASSERT_FALSE(name.empty()) << line;
        declared.insert(name);
    }
    EXPECT_EQ(declared, listedVariables());
}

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
