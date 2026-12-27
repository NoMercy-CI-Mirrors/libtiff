/*
 * Tests of tool_runner.h itself: how the unit_tool_* suites find the
 * executable of a tool.
 */

#include <string>

#include <gtest/gtest.h>

#include "tool_runner.h"

/* The table of the tools which have a directory of their own
 * (TIFFTEST_SPLIT_TOOL_DIRS; see tool_runner.h). */
TEST(ToolRunnerSplitToolDir, FindsEachEntry)
{
    using tifftest::internal::splitToolDir;
    const std::string table = "tiffcp=/b/tools/tiffcp|tiffsplit=/b/x";
    EXPECT_EQ(splitToolDir(table, "tiffcp"), "/b/tools/tiffcp");
    EXPECT_EQ(splitToolDir(table, "tiffsplit"), "/b/x");
    EXPECT_EQ(splitToolDir("tiffcp=C:/b d/t", "tiffcp"), "C:/b d/t");
}

TEST(ToolRunnerSplitToolDir, IgnoresSpacesAroundSeparators)
{
    using tifftest::internal::splitToolDir;
    const std::string table = " tiffcp=/b/tiffcp | \ttiffsplit=/b/x ";
    EXPECT_EQ(splitToolDir(table, "tiffcp"), "/b/tiffcp");
    EXPECT_EQ(splitToolDir(table, "tiffsplit"), "/b/x");
}

TEST(ToolRunnerSplitToolDir, MatchesWholeNamesOnly)
{
    using tifftest::internal::splitToolDir;
    const std::string table = "tiffcp=/a|tiff2pdf=/b";
    EXPECT_EQ(splitToolDir(table, "tiff"), "");
    EXPECT_EQ(splitToolDir(table, "tiffcpx"), "");
    EXPECT_EQ(splitToolDir(table, "cp"), "");
    EXPECT_EQ(splitToolDir(table, "tiffinfo"), "");
    /* A directory which contains a tool's name is not an entry for it. */
    EXPECT_EQ(splitToolDir("tiffcp=/a/tiffsplit=x", "tiffsplit"), "");
}

TEST(ToolRunnerSplitToolDir, EmptyTableAndEmptyEntries)
{
    using tifftest::internal::splitToolDir;
    EXPECT_EQ(splitToolDir("", "tiffcp"), "");
    EXPECT_EQ(splitToolDir("|", "tiffcp"), "");
    EXPECT_EQ(splitToolDir("tiffcp=", "tiffcp"), "");
    EXPECT_EQ(splitToolDir("tiffcp= ", "tiffcp"), "");
    EXPECT_EQ(splitToolDir("tiffcp", "tiffcp"), "");
    EXPECT_EQ(splitToolDir("||tiffcp=/a|", "tiffcp"), "/a");
}

/* The build's table gives each split tool its own directory. */
TEST(ToolRunnerSplitToolDir, SplitToolsHaveADirectoryOfTheirOwn)
{
    for (const char *tool : {"pal2rgb", "rgb2ycbcr", "tiff2bw", "tiff2pdf",
                             "tiff2rgba", "tiffcmp", "tiffcp", "tiffdither",
                             "tiffdump", "tiffinfo", "tiffset", "tiffsplit"})
    {
        EXPECT_NE(tifftest::toolDir(tool), std::string(TIFFTEST_TOOLS_DIR))
            << tool;
    }
}
