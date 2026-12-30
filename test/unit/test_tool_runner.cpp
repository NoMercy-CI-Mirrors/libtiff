/*
 * Tests of tool_runner.h itself: how the unit_tool_* suites find the
 * executable of a tool, what they give it as standard input, and what they
 * report of how it ran.
 */

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_postscript.h"
#include "tool_runner.h"

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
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

/* The build's table has an entry for each split tool and no other, and each
 * of the programs is where toolPath() says it is.  The directory may be that
 * of other tools: all programs can be built into one. */
TEST(ToolRunnerSplitToolDir, EverySplitToolIsListedAndBuilt)
{
    const char *const tools[] = {
        "fax2ps",    "fax2tiff",  "pal2rgb",    "ppm2tiff", "raw2tiff",
        "rgb2ycbcr", "thumbnail", "tiff2bw",    "tiff2pdf", "tiff2ps",
        "tiff2rgba", "tiffcmp",   "tiffcp",     "tiffcrop", "tiffdither",
        "tiffdump",  "tiffinfo",  "tiffmedian", "tiffset",  "tiffsplit"};
#ifdef TIFFTEST_SPLIT_TOOL_DIRS
    const std::string table = TIFFTEST_SPLIT_TOOL_DIRS;
    EXPECT_EQ(std::count(table.begin(), table.end(), '|') + 1,
              static_cast<std::ptrdiff_t>(std::size(tools)))
        << table;
#endif
    for (const char *tool : tools)
    {
#ifdef TIFFTEST_SPLIT_TOOL_DIRS
        EXPECT_NE(tifftest::internal::splitToolDir(table, tool), "") << tool;
#endif
        std::error_code error;
        EXPECT_TRUE(
            std::filesystem::is_regular_file(tifftest::toolPath(tool), error))
            << tifftest::toolPath(tool) << ": " << error.message();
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

/* The descriptors, of the first 1024, which this process has open. */
std::vector<int> openDescriptors()
{
    const auto isOpen = [](int fd) { return fcntl(fd, F_GETFD) != -1; };
    size_t count = 0;
    for (int fd = 0; fd < 1024; fd++)
    {
        count += isOpen(fd) ? 1 : 0;
    }
    std::vector<int> descriptors(count);
    size_t next = 0;
    for (int fd = 0; fd < 1024 && next < count; fd++)
    {
        if (isOpen(fd))
        {
            descriptors[next++] = fd;
        }
    }
    return descriptors;
}

/* Sets, or with a null value removes, a variable of the test process, and
 * puts back what was there. */
class EnvironmentVariable
{
  public:
    EnvironmentVariable(const char *variable, const char *value)
        : name(variable)
    {
        const char *const before = std::getenv(variable);
        wasSet = before != nullptr;
        old = wasSet ? before : "";
        EXPECT_EQ(value != nullptr ? setenv(variable, value, 1)
                                   : unsetenv(variable),
                  0);
    }
    /* A failure here cannot be reported: a destructor must not throw. */
    ~EnvironmentVariable()
    {
        (void)(wasSet ? setenv(name.c_str(), old.c_str(), 1)
                      : unsetenv(name.c_str()));
    }
    EnvironmentVariable(const EnvironmentVariable &) = delete;
    EnvironmentVariable &operator=(const EnvironmentVariable &) = delete;

  private:
    const std::string name;
    std::string old;
    bool wasSet = false;
};

/* A directory which its owner cannot write to, removed with this object. */
class UnwritableDirectory
{
  public:
    explicit UnwritableDirectory(const std::string &directory)
        : name(std::filesystem::absolute(directory).string()),
          made(mkdir(name.c_str(), 0500) == 0)
    {
    }
    /* A failure here cannot be reported: a destructor must not throw. */
    ~UnwritableDirectory()
    {
        if (made)
        {
            (void)chmod(name.c_str(), 0700);
            (void)rmdir(name.c_str());
        }
    }
    UnwritableDirectory(const UnwritableDirectory &) = delete;
    UnwritableDirectory &operator=(const UnwritableDirectory &) = delete;

    bool ready() const { return made; }
    const std::string &path() const { return name; }

  private:
    const std::string name;
    const bool made;
};

/* The lines of @p text which begin with @p prefix, without it. */
std::vector<std::string> linesAfter(const std::string &text,
                                    const std::string &prefix)
{
    std::vector<std::string> found;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line))
    {
        if (line.compare(0, prefix.size(), prefix) == 0)
        {
            found.push_back(line.substr(prefix.size()));
        }
    }
    return found;
}

/* Says where a coverage runtime would be told to write, whether that is
 * there already, and then writes a file below it, as the runtime would. */
const char *const writeCoverage =
    "printf 'gcov=%s\\nllvm=%s\\nerrors=%s\\n' \"$GCOV_PREFIX\" "
    "\"$LLVM_PROFILE_FILE\" \"$GCOV_ERROR_FILE\"; "
    "if [ -e \"$GCOV_PREFIX\" ]; then echo there; else echo absent; fi; "
    "/bin/mkdir -p \"${GCOV_PREFIX:?}/below\" && : "
    ">\"$GCOV_PREFIX/below/counters\" "
    "&& "
    "echo written";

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

/* tiffcp fails to append here under either limit, as the file is already as
 * long as the larger one.  The message is longer than the smaller one, which
 * covers what the tool writes to files and not what it says. */
TEST_F(ToolRunnerProcess, TheDiagnosticIsWholeUnderASmallerFileSizeLimit)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames names("tool_runner_");
    const std::string out = names.name("out.tif");
    const std::string source = tifftest::imagePath("rgb-3c-8b.tiff");
    ASSERT_EQ(tifftest::runTool("tiffcp", {source, out}).exitCode, 0);
    const size_t size = tifftest::readFile(out).size();

    const tifftest::ToolResult large =
        tifftest::runToolWithFileSizeLimit("tiffcp", {"-a", source, out}, size);
    ASSERT_EQ(large.exitCode, 1) << large.errors;
    ASSERT_TRUE(
        tifftest::contains(large.errors, "TIFFAppendToStrip: Write error"));
    ASSERT_LT(large.errors.size(), size);

    const tifftest::ToolResult underSmall =
        tifftest::runToolWithFileSizeLimit("tiffcp", {"-a", source, out}, 7);
    EXPECT_EQ(underSmall.exitCode, 1);
    EXPECT_FALSE(underSmall.signalled);
    EXPECT_EQ(underSmall.errors, large.errors);
}

/* A pipe holds less than tiffinfo writes here, so the runner has to read
 * while the tool runs. */
TEST_F(ToolRunnerProcess, AFileSizeLimitDoesNotBoundALongDiagnostic)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames names("tool_runner_");
    const std::string missing = names.name("missing.tif");
    const tifftest::ToolResult one = tifftest::runTool("tiffinfo", {missing});
    ASSERT_FALSE(one.errors.empty());

    constexpr size_t times = 2000;
    const tifftest::ToolResult r = tifftest::runToolWithFileSizeLimit(
        "tiffinfo", std::vector<std::string>(times, missing), 7);
    std::string expected;
    for (size_t i = 0; i < times; i++)
    {
        expected += one.errors;
    }
    ASSERT_GT(expected.size(), size_t{65536});
    EXPECT_FALSE(r.signalled);
    EXPECT_EQ(r.exitCode, one.exitCode);
    EXPECT_EQ(r.errors, expected);
}

/* The second write starts at the limit, so it is refused on every host: a
 * write which crosses the limit may be cut short or refused as a whole. */
TEST_F(ToolRunnerProcess, AFileSizeLimitCutsStandardOutputButNotStandardError)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const tifftest::ToolResult r = tifftest::runTool(
        shell,
        {"-c", "printf 0123; printf 456789; echo a whole diagnostic >&2"},
        false, 4);
    EXPECT_FALSE(r.signalled);
    EXPECT_EQ(r.output, "0123");
    EXPECT_TRUE(tifftest::contains(r.errors, "a whole diagnostic\n"))
        << r.errors;
}

/* The pipe which carries standard error under a limit leaves no further
 * descriptor open in the program. */
TEST_F(ToolRunnerProcess, AFileSizeLimitAddsNoDescriptor)
{
    if (!tifftest::canLimitFileSize() || !tifftest::fileExists("/dev/fd/0"))
    {
        GTEST_SKIP() << "file sizes cannot be limited, or descriptors listed";
    }
    /* By its path: the iOS simulator gives the shell no PATH to it. */
    const std::string script = "/bin/ls /dev/fd";
    const tifftest::ToolResult without = run(script);
    ASSERT_EQ(without.exitCode, 0) << without.errors;
    EXPECT_TRUE(tifftest::ranExactly(
        tifftest::runTool(shell, {"-c", script}, false, 1U << 20U), 0,
        without.output, ""));
}

/* A limited run makes a pipe, of which the runner keeps neither end, whether
 * or not the program could be started. */
TEST_F(ToolRunnerProcess, TheTestKeepsNoDescriptorAfterALimitedRun)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames names("tool_runner_");
    const std::vector<int> before = openDescriptors();

    const tifftest::ToolResult ran =
        tifftest::runTool(shell, {"-c", "echo said >&2"}, false, 4);
    EXPECT_TRUE(tifftest::ranExactly(ran, 0, "", "said\n"));
    EXPECT_EQ(openDescriptors(), before);

    const tifftest::ToolResult notRun =
        tifftest::runTool(names.name("no-such-tool"), {}, false, 4);
    EXPECT_EQ(notRun.exitCode, 127);
    EXPECT_EQ(openDescriptors(), before);
}

/* A tool under a limit would leave a counter file of its coverage cut short,
 * so it is told to write to a directory which is there for that run only. */
TEST_F(ToolRunnerProcess, ALimitedRunWritesItsCoverageToADirectoryOfItsOwn)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const tifftest::ToolResult r =
        tifftest::runTool(shell, {"-c", writeCoverage}, false, 1U << 20U);
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(tifftest::contains(r.output, "there\nwritten\n")) << r.output;
    const std::vector<std::string> gcov = linesAfter(r.output, "gcov=");
    const std::vector<std::string> llvm = linesAfter(r.output, "llvm=");
    ASSERT_EQ(gcov.size(), 1U);
    ASSERT_EQ(llvm.size(), 1U);
    ASSERT_FALSE(gcov[0].empty());
    EXPECT_EQ(std::filesystem::path(gcov[0]).parent_path() / "",
              std::filesystem::temp_directory_path() / "");
    EXPECT_EQ(llvm[0], gcov[0] + "/default.profraw");
    EXPECT_EQ(linesAfter(r.output, "errors="),
              std::vector<std::string>{"/dev/null"});
    EXPECT_FALSE(std::filesystem::exists(gcov[0]));
}

/* A directory with a counter file which was cut short is of no further use,
 * so each run has another. */
TEST_F(ToolRunnerProcess, TwoLimitedRunsWriteTheirCoverageApart)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const std::vector<std::string> args = {"-c", writeCoverage};
    const tifftest::ToolResult first =
        tifftest::runTool(shell, args, false, 1U << 20U);
    const tifftest::ToolResult second =
        tifftest::runTool(shell, args, false, 1U << 20U);
    ASSERT_EQ(first.exitCode, 0) << first.errors;
    ASSERT_EQ(second.exitCode, 0) << second.errors;
    ASSERT_EQ(linesAfter(first.output, "gcov=").size(), 1U);
    ASSERT_EQ(linesAfter(second.output, "gcov=").size(), 1U);
    EXPECT_NE(linesAfter(first.output, "gcov="),
              linesAfter(second.output, "gcov="));
}

/* The directory is reserved for the run before the program starts, so where
 * none can be made the program does not run. */
TEST_F(ToolRunnerProcess,
       ALimitedRunFailsItsSetupWhenNoCoverageDirectoryCanBeMade)
{
    if (!tifftest::canLimitFileSize() || geteuid() == 0)
    {
        GTEST_SKIP() << "file sizes cannot be limited, or the user is root";
    }
    tifftest::ScratchNames names("tool_runner_");
    const UnwritableDirectory temporary(names.name("unwritable"));
    ASSERT_TRUE(temporary.ready());
    const EnvironmentVariable tmpdir("TMPDIR", temporary.path().c_str());

    const tifftest::ToolResult r =
        tifftest::runTool(shell, {"-c", "echo ran"}, false, 1U << 20U);
    EXPECT_EQ(r.exitCode, -1);
    EXPECT_FALSE(r.signalled);
    EXPECT_EQ(r.output, "");
    EXPECT_EQ(r.errors, "");
}

/* As above, where there is no directory for temporary files at all. */
TEST_F(ToolRunnerProcess,
       ALimitedRunFailsItsSetupWhenTheTemporaryDirectoryIsMissing)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames names("tool_runner_");
    const std::string missing =
        std::filesystem::absolute(names.name("missing")).string();
    const EnvironmentVariable tmpdir("TMPDIR", missing.c_str());

    const tifftest::ToolResult r =
        tifftest::runTool(shell, {"-c", "echo ran"}, false, 1U << 20U);
    EXPECT_EQ(r.exitCode, -1);
    EXPECT_FALSE(r.signalled);
    EXPECT_EQ(r.output, "");
    EXPECT_EQ(r.errors, "");
}

/* The directory is made before the failure is found, here an input file which
 * cannot be opened, so the runner has to remove it. */
TEST_F(ToolRunnerProcess,
       ALimitedRunWhichFailsItsSetupLeavesNoCoverageDirectory)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames names("tool_runner_");
    const std::string temporary =
        std::filesystem::absolute(names.name("temporary")).string();
    ASSERT_TRUE(std::filesystem::create_directory(temporary));
    const std::string missing = names.name("missing");
    {
        const EnvironmentVariable tmpdir("TMPDIR", temporary.c_str());
        const tifftest::ToolResult r = tifftest::runTool(
            shell, {"-c", "echo ran"}, false, 1U << 20U, missing);
        EXPECT_EQ(r.exitCode, -1);
        EXPECT_FALSE(r.signalled);
        EXPECT_EQ(r.output, "");
        EXPECT_EQ(r.errors, "");
    }
    EXPECT_TRUE(std::filesystem::is_empty(temporary));
    std::filesystem::remove_all(temporary);
}

TEST_F(ToolRunnerProcess, ALimitedRunIsGivenANewEmptyCoverageDirectory)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const tifftest::ToolResult r =
        tifftest::runTool(shell,
                          {"-c", "printf '%s\\n' \"$GCOV_PREFIX\"; /bin/ls -A "
                                 "\"$GCOV_PREFIX\" | /usr/bin/wc -l"},
                          false, 1U << 20U);
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(r.errors, "");
    std::istringstream lines(r.output);
    std::string directory;
    int entries = -1;
    ASSERT_TRUE(std::getline(lines, directory)) << r.output;
    ASSERT_TRUE(lines >> entries) << r.output;
    EXPECT_EQ(entries, 0);
    const std::string name =
        std::filesystem::path(directory).filename().string();
    EXPECT_EQ(name.rfind("tifftest-coverage-", 0), 0U) << directory;
    EXPECT_FALSE(std::filesystem::exists(directory));
}

TEST_F(ToolRunnerProcess, AnUnlimitedRunHasTheCoverageVariablesOfTheTest)
{
    const std::string script = "printf '%s,%s,%s' \"${GCOV_PREFIX-unset}\" "
                               "\"${LLVM_PROFILE_FILE-unset}\" "
                               "\"${GCOV_ERROR_FILE-unset}\"";
    {
        const EnvironmentVariable gcov("GCOV_PREFIX", "gcov of the test");
        const EnvironmentVariable llvm("LLVM_PROFILE_FILE", "llvm of the test");
        const EnvironmentVariable errors("GCOV_ERROR_FILE",
                                         "errors of the test");
        EXPECT_TRUE(tifftest::ranExactly(
            run(script), 0,
            "gcov of the test,llvm of the test,errors of the test", ""));
    }
    const EnvironmentVariable gcov("GCOV_PREFIX", nullptr);
    const EnvironmentVariable llvm("LLVM_PROFILE_FILE", nullptr);
    const EnvironmentVariable errors("GCOV_ERROR_FILE", nullptr);
    EXPECT_TRUE(tifftest::ranExactly(run(script), 0, "unset,unset,unset", ""));
}

/* env shows the environment as it was given, where a shell would keep one of
 * two entries of a name.  The other variables are those of the test. */
TEST_F(ToolRunnerProcess, ALimitedRunReplacesTheCoverageVariablesOfTheTest)
{
    const std::string env = "/usr/bin/env";
    if (!tifftest::canLimitFileSize() || !tifftest::fileExists(env))
    {
        GTEST_SKIP() << "file sizes cannot be limited, or " << env
                     << " is not there";
    }
    const EnvironmentVariable gcov("GCOV_PREFIX", "gcov of the test");
    const EnvironmentVariable llvm("LLVM_PROFILE_FILE", "llvm of the test");
    const EnvironmentVariable errors("GCOV_ERROR_FILE", "errors of the test");
    const EnvironmentVariable other("TIFFTEST_RUNNER_PROBE", "kept");
    const tifftest::ToolResult r = tifftest::runTool(env, {}, false, 1U << 20U);
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    const std::vector<std::string> prefix =
        linesAfter(r.output, "GCOV_PREFIX=");
    const std::vector<std::string> file =
        linesAfter(r.output, "LLVM_PROFILE_FILE=");
    ASSERT_EQ(prefix.size(), 1U);
    ASSERT_EQ(file.size(), 1U);
    EXPECT_NE(prefix[0], "gcov of the test");
    EXPECT_EQ(file[0], prefix[0] + "/default.profraw");
    EXPECT_EQ(linesAfter(r.output, "GCOV_ERROR_FILE="),
              std::vector<std::string>{"/dev/null"});
    EXPECT_EQ(linesAfter(r.output, "TIFFTEST_RUNNER_PROBE="),
              std::vector<std::string>{"kept"});
}
#endif
