/*
 * Black-box tests of the command line of tiff2bw: the usage text, each
 * option letter with valid, invalid and repeated values, the weights and
 * the operands.
 */

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2bw.h"

using namespace tiff2bwtool;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::readFile;
using tifftest::runTool;

namespace
{

/* A 4 by 2 RGB image of eightPixels(). */
Image eight() { return rgbImage(4, 2, eightPixels()); }

/* The run showed the usage text on standard error and failed, and wrote no
 * output. */
testing::AssertionResult refused(const ToolResult &result, const Files &files)
{
    if (fileExists(files.out))
    {
        return testing::AssertionFailure() << files.out << " was written";
    }
    return ranExactly(result, 1, "", usageText());
}

/* -------------------------------- help ------------------------------- */

TEST(Tiff2BwArgs, HelpWritesTheUsageTextToStandardOutput)
{
    EXPECT_TRUE(ranExactly(runTool("tiff2bw", {"-h"}), 0, usageText(), ""));
    EXPECT_TRUE(
        ranExactly(runTool("tiff2bw", {"-h", "-h"}), 0, usageText(), ""));
}

/* Options are handled in order, so -h ends the run before the operands and
 * the sum of the weights are looked at. */
TEST(Tiff2BwArgs, HelpWinsOverLaterChecks)
{
    EXPECT_TRUE(
        ranExactly(runTool("tiff2bw", {"-R", "50", "-h", "no-such-input"}), 0,
                   usageText(), ""));
}

TEST(Tiff2BwArgs, BadValueBeforeHelpFails)
{
    EXPECT_TRUE(ranExactly(runTool("tiff2bw", {"-R", "101", "-h"}), 1, "",
                           usageText()));
}

/* ------------------------------ operands ----------------------------- */

TEST(Tiff2BwArgs, WrongNumberOfOperandsIsRefused)
{
    for (const std::vector<std::string> &args :
         {std::vector<std::string>{}, std::vector<std::string>{"a.tif"},
          std::vector<std::string>{"a.tif", "b.tif", "c.tif"},
          std::vector<std::string>{"-r", "1"}})
    {
        EXPECT_TRUE(ranExactly(runTool("tiff2bw", args), 1, "", usageText()))
            << args.size() << " arguments";
    }
}

/* Every option which takes a value, without one. */
TEST(Tiff2BwArgs, OptionWithoutItsValueIsRefused)
{
    for (const char letter : {'c', 'r', 'R', 'G', 'B'})
    {
        const ToolResult result =
            runTool("tiff2bw", {std::string("-") + letter});
        EXPECT_TRUE(tifftest::failsWith(result, 1, usageText())) << letter;
        EXPECT_TRUE(tifftest::getoptMentions(result.errors, letter))
            << letter << ": " << result.errors;
    }
}

TEST(Tiff2BwArgs, UnknownOptionIsRefused)
{
    const ToolResult result = runTool("tiff2bw", {"-z", "a", "b"});
    EXPECT_TRUE(tifftest::failsWith(result, 1, usageText()));
    EXPECT_TRUE(tifftest::getoptMentions(result.errors, 'z')) << result.errors;
}

/* ------------------------------ weights ------------------------------ */

TEST(Tiff2BwArgs, WeightWhichIsNotAPercentageIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *option : {"-R", "-G", "-B"})
    {
        for (const char *value : {"101", "-1", "abc", "", "1.5", "30%", "0x1e"})
        {
            EXPECT_TRUE(refused(files.run({option, value}), files))
                << option << " '" << value << "'";
        }
    }
}

/* Each option alone changes the sum of the defaults, so is refused. */
TEST(Tiff2BwArgs, WeightsWhichDoNotSumToOneHundredAreRefused)
{
    const Files files;
    files.write({eight()});
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-R", "31"},
          std::vector<std::string>{"-G", "0"},
          std::vector<std::string>{"-B", "100"},
          std::vector<std::string>{"-R", "0", "-G", "0", "-B", "0"},
          std::vector<std::string>{"-R", "100", "-G", "100", "-B", "100"},
          std::vector<std::string>{"-R", "33", "-G", "33", "-B", "33"}})
    {
        EXPECT_TRUE(refused(files.run(options), files)) << options[1];
    }
}

/* The last value of a repeated weight is the one used, also for the sum. */
TEST(Tiff2BwArgs, RepeatedWeightKeepsTheLastValue)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(eight(), {"-R", "90", "-R", "50", "-G", "1", "-G",
                                      "25", "-B", "0", "-B", "25"})));
    EXPECT_EQ(samples(files.out), greys(eightPixels(), {50, 25, 25}));
}

/* A sign and leading white space are accepted. */
TEST(Tiff2BwArgs, WeightWithSignAndSpaceIsAccepted)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(eight(), {"-R", " +100", "-G", "-0", "-B", "0"})));
    EXPECT_EQ(samples(files.out), greys(eightPixels(), {100, 0, 0}));
}

/* ------------------------------- -r ---------------------------------- */

TEST(Tiff2BwArgs, RowsPerStripWhichIsNotANumberInRangeIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"abc", "", "1x", "1.0", "-2", "4294967296"})
    {
        EXPECT_TRUE(refused(files.run({"-r", value}), files))
            << "'" << value << "'";
    }
}

/* ------------------------------- -c ---------------------------------- */

TEST(Tiff2BwArgs, UnknownCompressionIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"", "bogus", "nonex", "packbitsx", "packbits:1",
                              "LZW", "deflate", "lzma", "zstd", "webp"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

/* The usage text of a build with the CCITT codecs lists g3 and g4, which
 * the tool does not take.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwArgs, FaxCompressionIsListedButRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"g3", "g3:1d", "g4"})
    {
        const ToolResult result = files.run({"-c", value});
        EXPECT_TRUE(refused(result, files)) << value;
        if (TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
        {
            EXPECT_TRUE(tifftest::contains(result.errors, " -c g3")) << value;
            EXPECT_TRUE(tifftest::contains(result.errors, " -c g4")) << value;
        }
    }
}

TEST(Tiff2BwArgs, JpegSuboptionWhichIsNeitherQualityNorRawIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"jpeg:", "jpeg:q", "jpeg: 5", "jpeg:-1", "jpeg:5x",
          "jpeg:75:", "jpeg:75:x", "jpeg:99999999999"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

TEST(Tiff2BwArgs, PredictorWhichIsNotANumberIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"lzw:", "lzw:x", "lzw:2x", "lzw:-1", "lzw:65536",
                              "zip:", "zip:x", "zip:2x"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

/* -------------------------- the same file ---------------------------- */

#ifndef _WIN32
/* Naming the input as the output destroys the input: it is truncated while
 * it is being read, and the run reports success.  What the file then holds
 * depends on the host (the input is memory-mapped where the build can), so
 * only that it is not the converted image is pinned.  Not run on Windows,
 * where a mapped file cannot be truncated.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwArgs, InputNamedAsOutputIsDestroyed)
{
    const Files files;
    files.write({eight()});
    const std::string before = readFile(files.in);
    EXPECT_EQ(runTool("tiff2bw", {files.in, files.in}).exitCode, 0);
    EXPECT_NE(readFile(files.in), before);
    EXPECT_NE(samples(files.in), greys(eightPixels()));
}

/* As above with an input of 768 KiB: on macOS this invalid invocation ends
 * with SIGBUS, leaving only a TIFF header in the file.  Disabled as the
 * tool is killed; run with --gtest_also_run_disabled_tests, or:
 *   tiff2bw big.tif big.tif   (big.tif: 512x512 8-bit RGB, uncompressed)
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwArgs, DISABLED_LargeInputNamedAsOutputDoesNotCrash)
{
    const Files files;
    files.write({rgbImage(512, 512, Bytes(size_t{512} * 512 * 3, 100))});
    const ToolResult result = runTool("tiff2bw", {files.in, files.in});
    EXPECT_FALSE(result.signalled) << result.errors;
}
#endif

/* ------------------------------ output ------------------------------- */

TEST(Tiff2BwArgs, OutputWhichIsADirectoryFails)
{
    const Files files;
    files.write({eight()});
    std::error_code ec;
    ASSERT_TRUE(std::filesystem::create_directory(files.out, ec));
    EXPECT_TRUE(tifftest::failsWith(files.run(), 1, files.out));
    EXPECT_TRUE(std::filesystem::is_directory(files.out, ec));
}

TEST(Tiff2BwArgs, ExistingOutputIsReplaced)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, std::string(4096, 'x')));
    ASSERT_TRUE(quiet(files.convert(eight())));
    EXPECT_EQ(samples(files.out), greys(eightPixels()));
}

} /* namespace */
