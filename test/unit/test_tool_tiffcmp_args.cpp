/*
 * Black-box tests of the tiffcmp command line: the options, the arguments
 * and the files which cannot be opened.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffcmp.h"

using tiffcmptool::differs;
using tiffcmptool::Image;
using tiffcmptool::Pair;
using tiffcmptool::reports;
using tiffcmptool::says;
using tifftest::getoptMentions;
using tifftest::runTool;
using tifftest::ScratchFiles;
using tifftest::ToolResult;

namespace
{

std::string usageText()
{
    return std::string(TIFFGetVersion()) +
           "\n\n"
           "Compare the tags and data in two TIFF files\n\n"
           "usage: tiffcmp [options] file1 file2\n"
           "where options are:\n"
           " -l\t\tlist each byte of image data that differs between the "
           "files\n"
           " -z #\t\tlist specified number of bytes that differs between the "
           "files\n"
           " -t\t\tlist every difference in the directory tags, and compare "
           "the image data even when tags differ\n";
}

/* An 8-bit 4 x 2 image, all of whose samples differ from that of Image(). */
Image ones()
{
    Image image;
    image.data.assign(8, 1);
    return image;
}

/* The lines for the first @p count of the differences from Image() to
 * ones(). */
std::string differences(unsigned count)
{
    std::string text;
    for (unsigned i = 0; i < count; i++)
    {
        text += differs(i / 4, i % 4, 0, "00", "01");
    }
    return text;
}

} // namespace

TEST(TiffcmpArgs, HelpIsTheWholeUsageText)
{
    EXPECT_TRUE(says(runTool("tiffcmp", {"-h"}), 0, usageText()));
    /* -h ends the run where it is seen. */
    EXPECT_TRUE(says(runTool("tiffcmp", {"-l", "-h", "-Q"}), 0, usageText()));
}

TEST(TiffcmpArgs, TooFewFilesShowTheUsage)
{
    for (const std::vector<std::string> &args :
         std::vector<std::vector<std::string>>{
             {}, {"a.tif"}, {"-l"}, {"-t", "a.tif"}, {"--", "a.tif"}})
    {
        EXPECT_TRUE(says(runTool("tiffcmp", args), 2, "", usageText()));
    }
}

TEST(TiffcmpArgs, UnknownOptionIsNamedAndShowsTheUsage)
{
    const ToolResult result = runTool("tiffcmp", {"-Q", "a.tif", "b.tif"});
    EXPECT_TRUE(reports(result, 2, "", usageText()));
    EXPECT_TRUE(getoptMentions(result.errors, 'Q')) << result.errors;
}

TEST(TiffcmpArgs, MissingCountIsNamedAndShowsTheUsage)
{
    const ToolResult result = runTool("tiffcmp", {"-z"});
    EXPECT_TRUE(reports(result, 2, "", usageText()));
    EXPECT_TRUE(getoptMentions(result.errors, 'z')) << result.errors;
}

TEST(TiffcmpArgs, BadCountsShowTheUsage)
{
    for (const char *count :
         {"", "x", "2x", "0x2", "2147483648", "-2147483649"})
    {
        EXPECT_TRUE(says(runTool("tiffcmp", {"-z", count, "a.tif", "b.tif"}), 2,
                         "", usageText()))
            << "-z \"" << count << "\"";
    }
}

TEST(TiffcmpArgs, CountsLimitTheListing)
{
    Pair files;
    files.write({Image()}, {ones()});
    const struct
    {
        std::vector<std::string> options;
        unsigned listed;
    } cases[] = {
        {{}, 1},
        {{"-z", "1"}, 1},
        {{"-z", "+3"}, 3},
        {{"-z", " 2"}, 2},
        {{"-z", "2 "}, 2},
        {{"-z2"}, 2},
        {{"-z", "8"}, 8},
        {{"-z", "2147483647"}, 8},
        /* A count of 0 or less lists everything, as -l does. */
        {{"-z", "0"}, 8},
        {{"-z", "-1"}, 8},
        {{"-z", "-2147483648"}, 8},
        {{"-l"}, 8},
        /* The last of -l and -z counts. */
        {{"-l", "-z", "2"}, 2},
        {{"-z", "2", "-l"}, 8},
        {{"-lt"}, 8},
    };
    for (const auto &c : cases)
    {
        std::string text;
        for (const std::string &option : c.options)
        {
            text += option + " ";
        }
        EXPECT_TRUE(says(files.run(c.options), 1, differences(c.listed)))
            << text;
    }
}

TEST(TiffcmpArgs, FurtherOperandsAreIgnored)
{
    Pair files;
    files.write({Image()}, {Image()});
    EXPECT_TRUE(says(runTool("tiffcmp", {files.a, files.b, "no_such.tif"}), 0));
}

TEST(TiffcmpArgs, TwoHyphensEndTheOptions)
{
    Pair files;
    files.write({Image()}, {ones()});
    EXPECT_TRUE(
        says(runTool("tiffcmp", {"--", files.a, files.b}), 1, differences(1)));
}

/* A file which cannot be opened gives status 2 and only the library's
 * message, whichever of the two it is. */
TEST(TiffcmpArgs, FileWhichCannotBeOpened)
{
    Pair files;
    Image bad;
    bad.entries = {tiffcmptool::shortEntry(TIFFTAG_PLANARCONFIG, {3})};
    Image noLength;
    noLength.omit = {TIFFTAG_IMAGELENGTH};
    Image subsampling;
    subsampling.samples = 3;
    subsampling.photometric = PHOTOMETRIC_YCBCR;
    subsampling.entries = {
        tiffcmptool::shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {3, 3})};
    const struct
    {
        Image image;
        const char *message;
    } cases[] = {
        {bad, "Bad value 3 for \"PlanarConfiguration\" tag"},
        {noLength, "Cannot handle zero number of strips"},
        {subsampling, "Cannot handle zero scanline size"},
    };
    for (const auto &c : cases)
    {
        files.write({c.image}, {Image()});
        EXPECT_TRUE(reports(files.run(), 2, "", c.message));
        files.write({Image()}, {c.image});
        EXPECT_TRUE(reports(files.run(), 2, "", c.message));
    }
    files.write({Image()}, {Image()});
    EXPECT_TRUE(
        reports(runTool("tiffcmp", {files.a, "tool_tiffcmp_no_such_3.tif"}), 2,
                "", "tool_tiffcmp_no_such_3.tif"));
    ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiffcmp_junk_2.tif");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    EXPECT_TRUE(
        reports(runTool("tiffcmp", {files.a, junk}), 2, "", "Not a TIFF"));
}
