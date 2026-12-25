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
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffinfo_internals.h"
#include "tool_state_scan.h"

using tinfotest::capture;
using tinfotest::Output;
using tinfotest::TiffinfoState;
using toolstate::definedVariable;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

/* Each variable as it was when the program started: constant-initialised
 * variables have their values before any dynamic initialisation. */
struct Snapshot
{
#define TIFFINFO_MEMBER(name, value) decltype(name) member_##name = name;
    TIFFINFO_STATE(TIFFINFO_MEMBER)
#undef TIFFINFO_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFFINFO_NAME(name, value) #name,
        TIFFINFO_STATE(TIFFINFO_NAME)
#undef TIFFINFO_NAME
    };
}

TEST(TiffinfoInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFFINFO_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFFINFO_STATE(TIFFINFO_CHECK)
#undef TIFFINFO_CHECK
}

/* A variable added to the tool must be added to TIFFINFO_STATE, or it would
 * carry over from one test to the next. */
TEST(TiffinfoInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFFINFO_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffinfo.h"))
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
TEST(TiffinfoInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFFINFO_SOURCE_DIR;
    std::ifstream header(dir + "/tiffinfo.h");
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
