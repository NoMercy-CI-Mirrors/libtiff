/*
 * Tests of the runs of tiff2ps (tools/tiff2ps.c) which cannot convert an
 * image: the layout which its arithmetic refuses, an image which it cannot
 * handle among others, and the DISABLED_ reproducers of the failures which
 * the sanitizers report.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using tiff2psinputs::greyAt;
using tiff2psinputs::wide;

/* An image which tiff2ps cannot handle. */
toolinputs::Image thirtyTwoBits()
{
    toolinputs::Image image = wide();
    image.bits = 32;
    return image;
}

/* The run fails to convert the image, says @p message and "Unable to
 * process", and succeeds.
 * TODO(maintainer): cite the issue number once filed. */
void expectFailedButSucceeded(const std::vector<std::string> &options,
                              const toolinputs::Image &image,
                              const std::string &message)
{
    Files files;
    const std::string input = files.write({image});
    const ToolResult result = tiff2ps(options, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, message)) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Unable to process " + input))
        << result.errors;
    EXPECT_TRUE(contains(result.output, "%%Trailer")) << result.output;
    EXPECT_FALSE(contains(result.output, "showpage")) << result.output;
}

TEST(Tiff2PsFailed, SizesOutOfRange)
{
    expectFailedButSucceeded({"-h", "1e9"}, wide(),
                             "page_height = 72000000000.000000, which is out "
                             "of int32_t range");
    expectFailedButSucceeded({"-w", "1e9"}, wide(),
                             "page_width = 72000000000.000000");
    expectFailedButSucceeded({"-H", "1e9"}, wide(),
                             "view_height = 72000000000.000000");
    expectFailedButSucceeded({"-W", "1e9"}, wide(),
                             "view_width = 72000000000.000000");
    expectFailedButSucceeded({"-p", "-3", "-H", "1e9", "-h", "1"}, wide(),
                             "new_height = 72000000000.000000");
    expectFailedButSucceeded({"-p", "-2", "-r", "90", "-H", "1e9", "-h", "1"},
                             wide(), "new_height = 72000000000.000000");
}

/* -H -1 is not refused by -r auto, which refuses it later. */
TEST(Tiff2PsFailed, AutoRotationWithANegativeViewport)
{
    expectFailedButSucceeded({"-H", "-1", "-r", "auto"}, wide(),
                             "Auto-rotate is incompatible with page splitting");
}

TEST(Tiff2PsFailed, SplittingAnImageOfLessThanAPoint)
{
    expectFailedButSucceeded({"-H", "1"}, greyAt(1, 1, 144),
                             "Invalid image width or height");
}

TEST(Tiff2PsFailed, OverlapLargerThanThePage)
{
    expectFailedButSucceeded({"-H", "0.5", "-L", "1"}, wide(),
                             "Invalid image count: 1 columns, -2 rows");
    expectFailedButSucceeded({"-W", "1", "-L", "2"}, wide(),
                             "Invalid image count: -2 columns, 1 rows");
}

/* Margins larger than the page make the scale negative, which a split page
 * refuses after it has written the start of the page; the run succeeds.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFailed, NegativeScaleOfASplitPage)
{
    Files files;
    const ToolResult result =
        tiff2ps({"-H", "0.5", "-h", "1", "-b", "2", "-L", "1"},
                {files.write({wide()})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "exportMaskedImage: Invalid image "
                                        "parameters"))
        << result.errors;
    EXPECT_EQ(value(result.output, "Page"), "1 1");
    EXPECT_FALSE(contains(result.output, "showpage"));
}

/* After a page, the failure of a later image gives a trailer which counts -1
 * pages.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFailed, TrailerAfterAFailureCountsMinusOnePages)
{
    Files files;
    const std::string good = files.write({wide()}, "good.tif");
    const std::string tiny = files.write({greyAt(1, 1, 144)}, "tiny.tif");
    const ToolResult result = tiff2ps({"-p", "-H", "1"}, {good, tiny});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(values(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "-1"}));
}

/* Only the first image is range checked before its page is started: a later
 * one is refused inside it, after its %%Page comment, in output which is not
 * EPS at level 2 or 3.  The run succeeds.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFailed, ALaterImageIsRefusedInsideItsPage)
{
    /* 30,000,000 pixels at just over 1 per inch: 2.16e9 points */
    toolinputs::Image huge = tiff2psinputs::withResolution(
        greyAt(30000000, 1), 1000001, 1000000, 1000001, 1000000);
    huge.bits = 1;
    Files files;
    const std::string good = files.write({wide()}, "good.tif");
    const std::string large = files.write({huge}, "huge.tif");
    const ToolResult result = tiff2ps({"-p", "-2"}, {good, large});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Error in psPageSize:  pswidth = "))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, "which is out of int32_t range"))
        << result.errors;
    EXPECT_EQ(values(result.output, "Page"),
              (std::vector<std::string>{"1 1", "2 2"}));
    EXPECT_EQ(tifftest::countOf(result.output, "showpage"), 1U);
    EXPECT_EQ(values(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "-1"}));
}

/* With -h the later image is refused at the width of the page asked for, the
 * same way.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFailed, ALaterImageWithAPageHeightIsRefusedInsideItsPage)
{
    toolinputs::Image huge = tiff2psinputs::withResolution(
        greyAt(30000000, 1), 1000001, 1000000, 1000001, 1000000);
    huge.bits = 1;
    Files files;
    const std::string good = files.write({wide()}, "good.tif");
    const std::string large = files.write({huge}, "huge.tif");
    const ToolResult result = tiff2ps({"-p", "-2", "-h", "1"}, {good, large});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Error in psPageSize:  reqwidth = "))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, "which is out of int32_t range"))
        << result.errors;
    EXPECT_EQ(values(result.output, "Page"),
              (std::vector<std::string>{"1 1", "2 2"}));
    EXPECT_EQ(tifftest::countOf(result.output, "showpage"), 1U);
    EXPECT_EQ(values(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "-1"}));
}

/* ------------------------- images not handled ------------------------- */

TEST(Tiff2PsFailed, AnUnhandledImageAloneLeavesAHeaderAndFails)
{
    Files files;
    const ToolResult result = tiff2ps({}, {files.write({thirtyTwoBits()})});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, "Can not handle 32-bit/sample image"))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, kUsageLine)) << result.errors;
    EXPECT_TRUE(contains(result.output, "%!PS-Adobe-3.0"));
    EXPECT_FALSE(contains(result.output, "%%Trailer"));
}

TEST(Tiff2PsFailed, AnUnhandledDirectoryIsLeftOutAndTheRunSucceeds)
{
    Files files;
    const ToolResult result = tiff2ps(
        {"-a"}, {files.write({wide(), thirtyTwoBits(), greyAt(36, 36)})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Can not handle 32-bit/sample image"))
        << result.errors;
    EXPECT_TRUE(placed(result.output, {{scale(144, 72)}, {scale(36, 36)}}));
    EXPECT_EQ(values(result.output, "Page"),
              (std::vector<std::string>{"1 1", "2 2"}));
}

/* An image refused first has had the header written for it, which the next
 * image writes again.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFailed, TheHeaderIsWrittenTwiceAfterARefusedFirstImage)
{
    Files files;
    const std::string bad = files.write({thirtyTwoBits()}, "bad.tif");
    const std::string good = files.write({wide()}, "good.tif");
    const std::string both = files.write({thirtyTwoBits(), wide()}, "both.tif");
    for (const std::vector<std::string> &inputs :
         {std::vector<std::string>{bad, good}, std::vector<std::string>{both}})
    {
        const ToolResult result = tiff2ps({"-a"}, inputs);
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_EQ(tifftest::countOf(result.output, "%!PS-Adobe-3.0"), 2U);
        EXPECT_EQ(values(result.output, "Title"),
                  (std::vector<std::string>{inputs[0], inputs.back()}));
    }
}

/* ------------------------------ DISABLED_ ----------------------------- */

/* A page count from a division by zero, or one which does not fit an int.
 * Each command line gives a margin larger than the page as well, which makes
 * the numerator negative: the count is then refused without a sanitizer too.
 * Without -h 1 -b 2 the numerator is positive, and what follows depends on the
 * conversion to int, which is undefined: on arm64 (where the conversion
 * saturates) the unfixed tool writes about 2^31 pages for all but the third
 * (which it refuses there); in an x86-64 build of the tool run under Rosetta
 * on macOS (not x86-64 hardware, not Linux), where it gives INT_MIN, every
 * count is refused.  Run them only with the output limited.  Each of these
 * fails under -fsanitize=float-divide-by-zero or float-cast-overflow. */
void expectCountRefusedWithoutReport(const std::vector<std::string> &options,
                                     const toolinputs::Image &image)
{
    Files files;
    const ToolResult result = tiff2ps(options, {files.write({image})});
    EXPECT_FALSE(result.signalled);
    EXPECT_FALSE(contains(result.errors, "runtime error")) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Invalid image count"))
        << result.errors;
}

/* tiff2ps -H 0.5 -L 0.5 -h 1 -b 2 in.tif (144 by 72 at 72 per inch):
 * "division by zero" in get_subimage_count().
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Tiff2PsSanitizer, DISABLED_OverlapOfTheSplitHeight)
{
    expectCountRefusedWithoutReport(
        {"-H", "0.5", "-L", "0.5", "-h", "1", "-b", "2"}, wide());
}

/* tiff2ps -W 1 -L 1 -h 1 -b 2 in.tif: the same for -W.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Tiff2PsSanitizer, DISABLED_OverlapOfTheSplitWidth)
{
    expectCountRefusedWithoutReport(
        {"-W", "1", "-L", "1", "-h", "1", "-b", "2"}, wide());
}

/* tiff2ps -H 0.5 -w 1 -L 1 -h 1 -b 2 in.tif: the overlap is the page width.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Tiff2PsSanitizer, DISABLED_OverlapOfThePageWidth)
{
    expectCountRefusedWithoutReport(
        {"-H", "0.5", "-w", "1", "-L", "1", "-h", "1", "-b", "2"}, wide());
}

/* tiff2ps -H 1e-12 -h 1 -b 2 in.tif: a count of -2e12, "outside the range of
 * representable values of type 'int'".
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Tiff2PsSanitizer, DISABLED_PageCountOutsideAnInt)
{
    expectCountRefusedWithoutReport({"-H", "1e-12", "-h", "1", "-b", "2"},
                                    wide());
}

} // namespace
