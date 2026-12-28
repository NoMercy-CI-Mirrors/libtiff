/*
 * Tests of tool_runner.h itself: how the unit_tool_* suites find the
 * executable of a tool, and what they give it as standard input.
 */

#include <string>

#include <gtest/gtest.h>

#include "tool_cli.h"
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
    for (const char *tool :
         {"fax2tiff", "pal2rgb", "ppm2tiff", "raw2tiff", "rgb2ycbcr",
          "thumbnail", "tiff2bw", "tiff2pdf", "tiff2rgba", "tiffcmp", "tiffcp",
          "tiffdither", "tiffdump", "tiffinfo", "tiffmedian", "tiffset",
          "tiffsplit"})
    {
        EXPECT_NE(tifftest::toolDir(tool), std::string(TIFFTEST_TOOLS_DIR))
            << tool;
    }
}

/* ppm2tiff reads standard input when it is given one file name. */
TEST(ToolRunnerStdin, TheNamedFileIsStandardInput)
{
    tifftest::ScratchNames names("tool_runner_");
    const std::string input = names.name("in.ppm");
    const std::string named = names.name("named.tif");
    const std::string piped = names.name("piped.tif");
    /* A 4 by 2 RGB image whose 24 samples are letters: none is 0x0A, 0x0D or
     * 0x1A, which a stream in text mode, as standard input is on Windows until
     * the program changes it, would translate or take for the end of the
     * file. */
    ASSERT_TRUE(tifftest::writeTextFile(input, "P6\n4 2\n255\n"
                                               "abcdefghijklmnopqrstuvwx"));
    ASSERT_TRUE(tifftest::ranExactly(
        tifftest::runTool("ppm2tiff",
                          tifftest::withoutMissingPackBits({input, named})),
        0, "", ""));
    ASSERT_TRUE(tifftest::ranExactly(
        tifftest::runToolWithStdin(
            "ppm2tiff", tifftest::withoutMissingPackBits({piped}), input),
        0, "", ""));
    ASSERT_FALSE(tifftest::readFile(named).empty());
    EXPECT_EQ(tifftest::readFile(piped), tifftest::readFile(named));
}

TEST(ToolRunnerStdin, StandardInputIsOtherwiseEmpty)
{
    tifftest::ScratchNames names("tool_runner_");
    const std::string out = names.name("out.tif");
    EXPECT_TRUE(tifftest::ranExactly(tifftest::runTool("ppm2tiff", {out}), 1,
                                     "", "<stdin>: Not a PPM file.\n"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(ToolRunnerStdin, AFileWhichCannotBeOpenedRunsNoTool)
{
    tifftest::ScratchNames names("tool_runner_");
    const std::string missing = names.name("missing.ppm");
    const std::string out = names.name("out.tif");
    for (const std::string &input : {missing, std::string()})
    {
        const tifftest::ToolResult r =
            tifftest::runToolWithStdin("ppm2tiff", {out}, input);
        EXPECT_EQ(r.exitCode, -1) << input;
        EXPECT_FALSE(r.signalled) << input;
        EXPECT_EQ(r.output, "") << input;
        EXPECT_EQ(r.errors, "") << input;
    }
    EXPECT_FALSE(tifftest::fileExists(out));
}
