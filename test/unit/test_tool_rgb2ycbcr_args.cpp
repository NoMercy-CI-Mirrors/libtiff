/*
 * Tests of the command line of rgb2ycbcr: the usage text, the values of
 * every option and the operands.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_rgb2ycbcr.h"

using namespace rgb2ycbcrtool;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::runTool;

namespace
{

/* A 4 by 2 image. */
Image eight() { return rgbImage(4, 2, pattern(4, 2)); }

} // namespace

/* rgb2ycbcr has no option which asks for help: -z is not listed, and the
 * manual page does not list it either.
 * See issue #1316. */
TEST(Rgb2YCbCrArgs, TheWholeUsageTextIsPrintedOnStderr)
{
    EXPECT_TRUE(ranExactly(runTool("rgb2ycbcr", {}), 1, "", usageText()));
}

TEST(Rgb2YCbCrArgs, ValuesWhichAreNotAcceptedShowUsage)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-h", "0"}, {"-h", "8"},  {"-h", "-1"},         {"-h", ""},
        {"-v", "0"}, {"-v", "8"},  {"-v", "2x"},         {"-v", "65537"},
        {"-r", ""},  {"-r", "-2"}, {"-r", "4294967296"}, {"-r", "1.5"},
        {"-c", ""},  {"-c", "g4"}, {"-c", "jpeg:75"},    {"-c", "LZW"}};
    const Files files;
    files.write({eight()});
    for (const auto &options : cases)
    {
        const ToolResult result = files.run(options);
        EXPECT_TRUE(ranExactly(result, 1, "", usageText()))
            << options[0] << " " << options[1];
        EXPECT_FALSE(fileExists(files.out)) << options[0] << " " << options[1];
    }
}

TEST(Rgb2YCbCrArgs, TheLastOfRepeatedOptionsIsUsed)
{
    const Files files;
    files.write({eight()});
    ASSERT_TRUE(quiet(files.run({"-c", "none", "-h", "4", "-h", "1", "-v", "4",
                                 "-v", "1", "-r", "1", "-r", "2"})));
    EXPECT_EQ(clumps(files.out),
              convert(pattern(4, 2), 4, 2, {1, 1, 0xFFFFFFFFU}));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 2U);
}

TEST(Rgb2YCbCrArgs, AttachedOptionValuesAreAccepted)
{
    const Files files;
    files.write({eight()});
    ASSERT_TRUE(quiet(files.run({"-cnone", "-h4", "-v1", "-r2", "-z"})));
    EXPECT_EQ(clumps(files.out),
              convert(pattern(4, 2), 4, 2, {4, 1, 2}, kHeadroom));
}

/* Naming the input as the output, an invalid invocation, destroys the input:
 * the output is opened, and truncated, before the input is read, and the
 * run which then fails removes it.
 * See issue #1316. */
TEST(Rgb2YCbCrArgs, InputNamedAsOutput)
{
    const Files files;
    files.write({eight()});
    const ToolResult result = runTool("rgb2ycbcr", {files.in, files.in});
    ASSERT_FALSE(result.signalled) << result.errors;
    EXPECT_FALSE(fileExists(files.in));
}
