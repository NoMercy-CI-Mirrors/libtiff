/*
 * Tests of tool_runner.h itself: how the unit_tool_* suites find the
 * executable of a tool, what they give it as standard input, and what they
 * report of how it ran.
 */

#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_postscript.h"
#include "tool_runner.h"

#ifndef _WIN32
#include <csignal>
#include <filesystem>
#include <sys/resource.h>
#endif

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
         {"fax2ps", "fax2tiff", "pal2rgb", "ppm2tiff", "raw2tiff", "rgb2ycbcr",
          "thumbnail", "tiff2bw", "tiff2pdf", "tiff2ps", "tiff2rgba", "tiffcmp",
          "tiffcp", "tiffdither", "tiffdump", "tiffinfo", "tiffmedian",
          "tiffset", "tiffsplit"})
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

#ifndef _WIN32
/* cat copies its standard input to its standard output, so it shows which
 * bytes each form of the runner returns.  It is run by its path, which the
 * form for the tools cannot name, so this does not show which form
 * runToolWithStdin() and runToolWithStdinRaw() ask for: no test fails if one
 * passes the wrong one, as no tool writes CR LF here. */
TEST(ToolRunnerStdin, RawOutputKeepsTheBytes)
{
    const std::string cat = "/bin/cat";
    if (!tifftest::fileExists(cat))
    {
        GTEST_SKIP() << cat << " is not there";
    }
    tifftest::ScratchNames names("tool_runner_");
    const std::string input = names.name("in.bin");
    const std::string bytes("a\r\nb\rc\n\x1a\0d\r\n", 12);
    ASSERT_TRUE(tifftest::writeTextFile(input, bytes));
    EXPECT_TRUE(tifftest::ranExactly(
        tifftest::internal::runWithStdin(cat, {}, input, true), 0, bytes, ""));
    EXPECT_TRUE(tifftest::ranExactly(
        tifftest::internal::runWithStdin(cat, {}, input, false), 0,
        std::string("a\nb\rc\n\x1a\0d\n", 10), ""));
}

/* fax2ps copies its standard input to a temporary file.  The input is a
 * TIFF, which is binary; the test is left out on Windows, where the tool may
 * read its standard input in text mode: it changes the mode only when the
 * build found setmode(), which it looks for in unistd.h. */
TEST(ToolRunnerStdin, RawOutputOfAToolWhichReadsStandardInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const std::string input = tifftest::imagePath("testfax4.tiff");
    const tifftest::ToolResult named = tifftest::runToolRaw("fax2ps", {input});
    const tifftest::ToolResult piped =
        tifftest::runToolWithStdinRaw("fax2ps", {}, input);
    ASSERT_EQ(named.exitCode, 0) << named.errors;
    ASSERT_TRUE(tifftest::contains(named.output, "%%EOF\n"));
    EXPECT_TRUE(tifftest::ranExactly(
        {piped.exitCode, piped.signalled,
         pstool::withoutCreationDate(piped.output), piped.errors},
        0, pstool::withoutCreationDate(named.output), named.errors));
}
#endif

TEST(ToolRunnerStdin, AFileWhichCannotBeOpenedRunsNoToolForRawOutput)
{
    tifftest::ScratchNames names("tool_runner_");
    for (const std::string &input : {names.name("missing.tif"), std::string()})
    {
        const tifftest::ToolResult r =
            tifftest::runToolWithStdinRaw("fax2ps", {}, input);
        EXPECT_EQ(r.exitCode, -1) << input;
        EXPECT_FALSE(r.signalled) << input;
        EXPECT_EQ(r.output, "") << input;
        EXPECT_EQ(r.errors, "") << input;
    }
}

#ifndef _WIN32
namespace
{

/* The shell shows what a program is started with and how it ends. */
class ToolRunnerProcess : public testing::Test
{
  protected:
    void SetUp() override
    {
        if (!tifftest::fileExists(shell))
        {
            GTEST_SKIP() << shell << " is not there";
        }
    }

    tifftest::ToolResult run(const std::string &script) const
    {
        return tifftest::runTool(shell, {"-c", script});
    }

    const std::string shell = "/bin/sh";
};

} // namespace

TEST_F(ToolRunnerProcess, TheExitStatusAndEachStreamAreReported)
{
    EXPECT_TRUE(tifftest::ranExactly(run("echo out; echo err >&2; exit 3"), 3,
                                     "out\n", "err\n"));
}

TEST_F(ToolRunnerProcess, DeathByASignalIsReported)
{
    const tifftest::ToolResult r = run("kill -TERM $$");
    EXPECT_TRUE(r.signalled);
    EXPECT_EQ(r.exitCode, -1);
}

TEST_F(ToolRunnerProcess, TheWorkingDirectoryIsThatOfTheTest)
{
    const tifftest::ToolResult r = run("pwd -P");
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(
        r.output,
        std::filesystem::canonical(std::filesystem::current_path()).string() +
            "\n");
}

TEST_F(ToolRunnerProcess, TheEnvironmentIsThatOfTheTest)
{
    const char *const name = "TIFFTEST_RUNNER_PROBE";
    ASSERT_EQ(setenv(name, "set by the test", 1), 0);
    const tifftest::ToolResult r = run("printf %s \"$TIFFTEST_RUNNER_PROBE\"");
    ASSERT_EQ(unsetenv(name), 0);
    EXPECT_TRUE(tifftest::ranExactly(r, 0, "set by the test", ""));
}

TEST_F(ToolRunnerProcess, AProgramWhichIsNotThereGivesStatus127)
{
    tifftest::ScratchNames names("tool_runner_");
    const tifftest::ToolResult r =
        tifftest::runTool(names.name("no-such-tool"), {});
    EXPECT_EQ(r.exitCode, 127);
    EXPECT_FALSE(r.signalled);
    EXPECT_EQ(r.output, "");
    EXPECT_EQ(r.errors, "");
}

/* The limit and the ignored signal are the child's alone: the test process has
 * what it had before. */
TEST_F(ToolRunnerProcess, AFileSizeLimitHoldsInTheProgramOnly)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    struct rlimit before = {};
    ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &before), 0);
    void (*const handler)(int) = signal(SIGXFSZ, SIG_DFL);
    ASSERT_NE(handler, SIG_ERR);

    tifftest::ScratchNames names("tool_runner_");
    const std::string out = names.name("out.bin");
    /* The second write starts at the limit, so it is refused on every host:
     * one which crosses the limit may be cut short or refused as a whole. */
    const tifftest::ToolResult r = tifftest::runTool(
        shell, {"-c", "{ printf 0123; printf 4567; } >\"$0\"", out}, false, 4);
    EXPECT_FALSE(r.signalled);
    EXPECT_NE(r.exitCode, 0);
    EXPECT_EQ(tifftest::readFile(out), "0123");

    struct rlimit after = {};
    ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &after), 0);
    EXPECT_EQ(after.rlim_cur, before.rlim_cur);
    EXPECT_EQ(after.rlim_max, before.rlim_max);
    EXPECT_EQ(signal(SIGXFSZ, handler), SIG_DFL);
}
#endif
