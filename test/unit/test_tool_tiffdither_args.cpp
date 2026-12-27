/*
 * Black-box tests of the command line of tiffdither: usage, each option with
 * valid, invalid and repeated values, the operands, and an input named as the
 * output.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdither.h"

using namespace tiffdithertool;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::runTool;

namespace
{

/* The run with @p options printed the usage text on stderr, failed and wrote
 * no output. */
testing::AssertionResult refused(const std::vector<std::string> &options)
{
    const Files files;
    const testing::AssertionResult result =
        ranExactly(files.convert(gradient(), options), 1, "", usageText());
    if (result && fileExists(files.out))
    {
        return testing::AssertionFailure() << files.out << " was written";
    }
    return result;
}

TEST(TiffditherArgs, ExactUsage)
{
    EXPECT_TRUE(ranExactly(runTool("tiffdither", {"-h"}), 0, usageText(), ""));
    EXPECT_TRUE(ranExactly(runTool("tiffdither", {}), 1, "", usageText()));
}

/* Options are taken in order: the first of -h and a bad option decides. */
TEST(TiffditherArgs, HelpAndBadOptionInOrder)
{
    EXPECT_TRUE(ranExactly(runTool("tiffdither", {"-h", "-c", "bogus"}), 0,
                           usageText(), ""));
    EXPECT_TRUE(ranExactly(runTool("tiffdither", {"-c", "bogus", "-h"}), 1, "",
                           usageText()));
}

TEST(TiffditherArgs, ThreeOrNoOperands)
{
    EXPECT_TRUE(
        ranExactly(runTool("tiffdither", {"a", "b", "c"}), 1, "", usageText()));
    EXPECT_TRUE(
        ranExactly(runTool("tiffdither", {"-t", "1"}), 1, "", usageText()));
}

TEST(TiffditherArgs, BadThreshold)
{
    for (const char *value :
         {"", "x", "1x", "1.5", "0x10", "--1", "99999999999999999999",
          "2147483648", "-2147483649"})
    {
        EXPECT_TRUE(refused({"-t", value})) << "'" << value << "'";
    }
    EXPECT_TRUE(refused({"-t", "1", "-t", "x"}));
}

/* White space around a number and a plus sign are taken. */
TEST(TiffditherArgs, ThresholdWithSpacesAndSign)
{
    for (const char *value : {" 255", "+255", "255 "})
    {
        const Files files;
        ASSERT_TRUE(
            quiet(files.convert(gradient(), uncompressed({"-t", value}))));
        EXPECT_EQ(bitRows(files.out), std::vector<std::string>{"00000000"})
            << "'" << value << "'";
    }
}

TEST(TiffditherArgs, LaterThresholdWins)
{
    const Files files;
    ASSERT_TRUE(quiet(
        files.convert(gradient(), uncompressed({"-t", "255", "-t", "128"}))));
    EXPECT_EQ(bitRows(files.out), std::vector<std::string>{kGradientBits});
}

TEST(TiffditherArgs, BadFillOrder)
{
    for (const char *value : {"", "LSB2MSB", "msb2lsbx", "1", "lsb"})
    {
        EXPECT_TRUE(refused({"-f", value})) << "'" << value << "'";
    }
    EXPECT_TRUE(refused({"-f", "lsb2msb", "-f", "bad"}));
}

TEST(TiffditherArgs, BadRowsPerStrip)
{
    for (const char *value : {"", "x", "1x", "-2", "4294967296"})
    {
        EXPECT_TRUE(refused({"-r", value})) << "'" << value << "'";
    }
}

/* Every form of -c which is refused.  g3 options are read one by one, so an
 * empty or unknown one is refused; the predictor of lzw and zip is a number
 * from 0 to 65535. */
TEST(TiffditherArgs, BadCompression)
{
    for (const char *value :
         {"",        "bogus", "G3",    "None",     "nonex",
          "packbit", "g4x",   "g4:1",  "jpeg",     "deflate",
          "lz",      "g3:",   "g3:3d", "g3:fill:", "g3::2d",
          "g3:2d:x", "lzw:",  "lzw:x", "lzw:-1",   "lzw:65536",
          "lzw:2x",  "zip:",  "zip:x", "zip:-1",   "zip:65536"})
    {
        EXPECT_TRUE(refused({"-c", value})) << "'" << value << "'";
    }
    EXPECT_TRUE(refused({"-c", "none", "-c", "bogus"}));
}

/* ------------------------- input named as output ----------------------- */

/* On Windows a mapped input cannot be truncated, and the result has not been
 * seen there. */
#ifndef _WIN32

/* An invalid invocation: opening the output empties the input, so its image is
 * lost.  Where libtiff maps the input, a small image is then read as zeros and
 * the run succeeds with a black image in place of the white one; where it reads
 * the file instead, the read fails and the file is removed.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherArgs, SmallInputNamedAsOutputLosesItsImage)
{
    const Files files;
    files.write({grey(8, Bytes(64, 255))});
    const ToolResult result =
        runTool("tiffdither", {"-c", "none", files.in, files.in});
    ASSERT_FALSE(result.signalled) << result.errors;
    if (result.exitCode == 0)
    {
        EXPECT_EQ(bitRows(files.in), std::vector<std::string>(8, "00000000"));
    }
    else
    {
        EXPECT_EQ(result.exitCode, 1) << result.errors;
        EXPECT_TRUE(contains(result.errors, "Read error")) << result.errors;
        EXPECT_FALSE(fileExists(files.in));
    }
}

/* With an image of more than a page, mapped, the tool is killed by SIGBUS,
 * which the test must not pin as passing.  Reproducer: tiffdither -c none f.tif
 * f.tif with f.tif a 200 x 200 8-bit grey image.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherArgs, DISABLED_LargeInputNamedAsOutputDoesNotCrash)
{
    const Files files;
    files.write({grey(200, Bytes(40000, 255))});
    const ToolResult result =
        runTool("tiffdither", {"-c", "none", files.in, files.in});
    EXPECT_FALSE(result.signalled) << result.errors;
}

#endif

} // namespace
