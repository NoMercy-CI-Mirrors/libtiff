/*
 * Tests of the command line of thumbnail: the usage text, the values of every
 * option and the operands.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_thumbnail.h"

using namespace thumbnailtool;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::runTool;

namespace
{

/* An 8 by 2 image. */
Image small() { return bilevel(8, 2, scatter(8, 2)); }

#ifndef _WIN32
/* @p path still holds small(). */
bool holdsSmall(const std::string &path)
{
    if (!fileExists(path))
    {
        return false;
    }
    const Output output(path);
    return output.tif != nullptr &&
           tag32(output.tif, TIFFTAG_IMAGEWIDTH) == 8 &&
           tag16(output.tif, TIFFTAG_BITSPERSAMPLE) == 1 &&
           scanlines(output.tif) == small().data;
}
#endif

class ThumbnailArgs : public NeedsPackBits
{
};

} // namespace

/* thumbnail has no option which asks for help. */
TEST_F(ThumbnailArgs, TheWholeUsageTextIsPrintedOnStderr)
{
    EXPECT_TRUE(ranExactly(runTool("thumbnail", {}), 1, "", usageText()));
}

TEST_F(ThumbnailArgs, ValuesWhichAreNotAcceptedShowUsage)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-w", "0"},       {"-w", ""},      {"-w", "abc"},   {"-w", "0x0"},
        {"-h", "-5"},      {"-h", "x8"},    {"-c", ""},      {"-c", "LINEAR"},
        {"-c", "linear "}, {"-c", "exp55"}, {"-c", "exp100"}};
    const Files files;
    files.write({small()});
    for (const auto &options : cases)
    {
        EXPECT_TRUE(ranExactly(files.run(options), 1, "", usageText()))
            << options[0] << " " << options[1];
        EXPECT_FALSE(fileExists(files.out)) << options[0] << " " << options[1];
    }
}

/* A size is read as strtol() reads it with a base of 0: hexadecimal and octal
 * numbers, leading spaces and trailing text are all accepted.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailArgs, SizesAreReadAsStrtolReadsThem)
{
    const std::vector<std::pair<std::string, uint32_t>> cases = {
        {"0x10", 16}, {"010", 8}, {" 8", 8}, {"8x", 8},
        {"3.9", 3},   {"+5", 5},  {"9 9", 9}};
    const Files files;
    for (const auto &[text, value] : cases)
    {
        ASSERT_TRUE(quiet(files.convert(small(), {"-w", text, "-h", text})))
            << text;
        EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), value) << text;
        EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), value) << text;
    }
}

/* A size above 32 bits loses its upper bits.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailArgs, SizeAbove32BitsIsTruncated)
{
    if (sizeof(long) < 8)
    {
        GTEST_SKIP() << "long has 32 bits";
    }
    const Files files;
    ASSERT_TRUE(quiet(
        files.convert(small(), {"-w", "4294967299", "-h", "4294967298"})));
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 3U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 2U);
}

/* A size whose lower 32 bits are zero fails with no message.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailArgs, SizeTruncatedToZeroFailsSilently)
{
    if (sizeof(long) < 8)
    {
        GTEST_SKIP() << "long has 32 bits";
    }
    const Files files;
    for (const char *option : {"-w", "-h"})
    {
        EXPECT_TRUE(ranExactly(files.convert(small(), {option, "4294967296"}),
                               1, "", ""))
            << option;
        EXPECT_FALSE(fileExists(files.out)) << option;
    }
}

/* The size of the thumbnail is checked before either file is opened. */
TEST_F(ThumbnailArgs, ThumbnailOfMoreThan32BitsOfPixels)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, "untouched"));
    EXPECT_TRUE(ranExactly(
        files.convert(small(), {"-w", "65536", "-h", "65536"}), 1, "",
        "allocating thumbnail buffer: Integer overflow in "
        "allocating thumbnail buffer.\n"));
    EXPECT_EQ(tifftest::readFile(files.out), "untouched");
}

TEST_F(ThumbnailArgs, TheLastOfRepeatedOptionsIsUsed)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(small(), {"-w", "9", "-h", "9", "-c", "exp", "-w",
                                      "4", "-h", "2", "-c", "linear"})));
    EXPECT_EQ(greys(files.out), thumbnailOf(scatter(8, 2), 8, 2, 4, 2));
}

TEST_F(ThumbnailArgs, AttachedOptionValuesAreAccepted)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(small(), {"-w4", "-h2", "-cexp90"})));
    EXPECT_EQ(greys(files.out),
              thumbnailOf(scatter(8, 2), 8, 2, 4, 2, Curve::exp90));
}

#ifndef _WIN32
/* Naming the input as the output, an invalid invocation, destroys the input.
 * With mmap the run here succeeds and leaves a thumbnail in its place;
 * without it the run fails and removes the file.  Not run on Windows, where a
 * mapped file cannot be truncated.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailArgs, InputNamedAsOutput)
{
    const Files files;
    files.write({small()});
    ASSERT_TRUE(holdsSmall(files.in));
    const ToolResult result = runTool("thumbnail", {files.in, files.in});
    ASSERT_FALSE(result.signalled) << result.errors;
    EXPECT_FALSE(holdsSmall(files.in));
}

/* The same with an image larger than a page of memory kills the tool with
 * SIGBUS where the input is mapped: thumbnail -w 8 -h 2 f.tif f.tif, f.tif
 * being a 400 by 400 bilevel image.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST_F(ThumbnailArgs, DISABLED_LargeInputNamedAsOutput)
{
    const Files files;
    files.write({bilevel(400, 400, scatter(400, 400))});
    const ToolResult result = runTool("thumbnail", {files.in, files.in});
    EXPECT_FALSE(result.signalled);
}
#endif
