/*
 * A reproducer for each place in tools/tiffcrop/ where CI's sanitizer build
 * reports a command line of the selections.  Each is disabled, as that build
 * stops the tool there; they are kept so that a fixed tool can be checked
 * against them.  They assert what a build without the checks does.  Inputs
 * which reach the same place with other numbers are not repeated.
 *
 * All but the two sums of margins and the read outside the image wrap an
 * unsigned number in a way which is defined and harmless, and the behaviour
 * of those command lines is pinned by enabled tests too, which are skipped in
 * sanitizer builds (test_tool_tiffcrop_edges.cpp).
 *
 * The input is 11 by 7 pixels, whose values are all different, and no run
 * writes more than one image.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::kTooLong;
using tiffcroptool::kTooWide;
using tiffcroptool::rasterOf;
using tiffcroptool::refusedSelection;
using tiffcroptool::said;
using toolsamples::crop;
using toolsamples::Raster;

namespace
{

class TiffcropWraps : public testing::Test
{
  protected:
    Files files;
    const Raster image = grid(11, 7);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");

    Raster selected(const std::vector<std::string> &options)
    {
        converted(options, in, out);
        return rasterOf(out);
    }

    /* A selection refused with @p text of computeInputPixelOffsets(). */
    void refused(const std::vector<std::string> &options,
                 const std::string &text)
    {
        EXPECT_TRUE(
            tifftest::ranExactly(tiffcroptool::tiffcrop(options, {in, out}), 1,
                                 "", refusedSelection(text)));
    }
};

/* -m: the sum of the left and right margins wraps, so that a margin past the
 * image is taken; further wraps follow.
 *
 *   tiffcrop -m 0,4294967290,0,10 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 4294967290 + 10 cannot be represented in type
 * 'uint32_t'.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_SumOfLeftAndRightMargins)
{
    refused({"-m", "0,4294967290,0,10"}, kTooWide);
}

/* -m: the sum of the top and bottom margins wraps to 4, which is accepted and
 * writes the last row.
 *
 *   tiffcrop -m 4294967290,0,10,0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 4294967290 + 10 cannot be represented in type
 * 'uint32_t'.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_SumOfTopAndBottomMargins)
{
    EXPECT_EQ(selected({"-m", "4294967290,0,10,0"}), crop(image, 0, 6, 11, 1));
}

/* -E top and left, a margin as large as the image:
 *
 *   tiffcrop -m 0,0,0,11 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_RightMarginOfTheWholeWidth)
{
    refused({"-m", "0,0,0,11"}, kTooWide);
}

/*   tiffcrop -m 0,0,7,0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_BottomMarginOfTheWholeLength)
{
    refused({"-m", "0,0,7,0"}, kTooLong);
}

/* A width of 0 (also less than 0, or less than a pixel):
 *
 *   tiffcrop -X 0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_WidthOfNothing)
{
    refused({"-X", "0"}, kTooWide);
}

/*   tiffcrop -Y 0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_LengthOfNothing)
{
    refused({"-Y", "0"}, kTooLong);
}

/*   tiffcrop -E bottom -X 0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_WidthOfNothingFromTheBottom)
{
    refused({"-E", "bottom", "-X", "0"}, kTooWide);
}

/*   tiffcrop -E bottom -Y 3 -m 0,0,7,0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_BottomMarginFromTheBottom)
{
    refused({"-E", "bottom", "-Y", "3", "-m", "0,0,7,0"}, kTooLong);
}

/* From the bottom with no length given, or one of the rows there are, also
 * with -X alone; a greater one is refused after the same wrap:
 *
 *   tiffcrop -E bottom -X 3 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 6 - 7 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_WholeLengthFromTheBottom)
{
    EXPECT_EQ(selected({"-E", "bottom", "-X", "3"}), crop(image, 0, 0, 3, 7));
}

/*   tiffcrop -E right -X 3 -m 0,0,0,11 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_RightMarginFromTheRight)
{
    refused({"-E", "right", "-X", "3", "-m", "0,0,0,11"}, kTooWide);
}

/* From the right with no width given, or one of the columns there are, also
 * with -Y alone; a greater one is refused after the same wrap:
 *
 *   tiffcrop -E right -Y 3 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 10 - 11 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_WholeWidthFromTheRight)
{
    EXPECT_EQ(selected({"-E", "right", "-Y", "3"}), crop(image, 0, 0, 11, 3));
}

/* The last zone from the bottom, also the one zone of -Z 1:1:
 *
 *   tiffcrop -E bottom -Z 3:3 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, tiffcrop_getCropOffsets(): runtime error:
 * unsigned integer overflow: 6 - 7 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_LastZoneFromTheBottom)
{
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "3:3"}),
              crop(image, 0, 0, 11, 3));
}

/* A zone of less than a pixel from the bottom has no rows: the length wraps
 * twice and the composite is refused.
 *
 *   tiffcrop -E bottom -Z 1:20 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, tiffcrop_getCropOffsets(): runtime error:
 * unsigned integer overflow: 6 - 7 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_ZoneOfLessThanAPixelFromTheBottom)
{
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop({"-E", "bottom", "-Z", "1:20"}, {in, out}), 1,
        "",
        said("processCropSelections", "Composite buffer size overflow") +
            said("main", "Unable to process image selections")));
}

/* The last zone from the right, also the one zone of -Z 1:1:
 *
 *   tiffcrop -E right -Z 3:3 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, tiffcrop_getCropOffsets(): runtime error:
 * unsigned integer overflow: 10 - 11 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_LastZoneFromTheRight)
{
    EXPECT_EQ(selected({"-E", "right", "-Z", "3:3"}), crop(image, 0, 0, 4, 7));
}

/* From the bottom, a width which with the left margin is past 2^32:
 *
 *   tiffcrop -E bottom -m 0,1,0,0 -X 1e30 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 1 + 4294967295 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_WidthPast32BitsFromTheBottom)
{
    refused({"-E", "bottom", "-m", "0,1,0,0", "-X", "1e30"}, kTooWide);
}

/* From the bottom, a right margin of the whole width:
 *
 *   tiffcrop -E bottom -m 0,0,0,11 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_RightMarginOfTheWholeWidthFromTheBottom)
{
    refused({"-E", "bottom", "-m", "0,0,0,11"}, kTooWide);
}

/* From the right, a length which with the top margin is past 2^32:
 *
 *   tiffcrop -E right -m 1,0,0,0 -X 3 -Y 1e30 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 1 + 4294967295 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_LengthPast32BitsFromTheRight)
{
    refused({"-E", "right", "-m", "1,0,0,0", "-X", "3", "-Y", "1e30"},
            kTooLong);
}

/* From the right, a bottom margin of the whole length:
 *
 *   tiffcrop -E right -m 0,0,7,0 -X 3 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_BottomMarginFromTheRight)
{
    refused({"-E", "right", "-m", "0,0,7,0", "-X", "3"}, kTooLong);
}

/* From the right, a length of nothing:
 *
 *   tiffcrop -E right -X 3 -Y 0 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 0 - 1 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_LengthOfNothingFromTheRight)
{
    refused({"-E", "right", "-X", "3", "-Y", "0"}, kTooLong);
}

/* A width which with the left margin is past 2^32:
 *
 *   tiffcrop -m 0,1,0,0 -X 1e30 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 1 + 4294967295 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_WidthPast32Bits)
{
    refused({"-m", "0,1,0,0", "-X", "1e30"}, kTooWide);
}

/* A length which with the top margin is past 2^32:
 *
 *   tiffcrop -m 1,0,0,0 -Y 1e30 in.tif out.tif
 *
 * tools/tiffcrop/geometry.c, computeInputPixelOffsets(): runtime error:
 * unsigned integer overflow: 1 + 4294967295 ...
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropWraps, DISABLED_LengthPast32Bits)
{
    refused({"-m", "1,0,0,0", "-Y", "1e30"}, kTooLong);
}

/* -m: a margin near 2^32 makes the sum of the top and bottom margins wrap,
 * the wrapped value passes the bounds check, and the tool reads bytes outside
 * the image buffer.  A build without checks exits 0 and writes whatever it
 * read, so that no sample of the output is asserted.
 *
 *   tiffcrop -E left -m 8,0,4294967290,0 in.tif out.tif
 *
 * The sanitizer build stops in tools/tiffcrop/geometry.c,
 * computeInputPixelOffsets() (unsigned integer overflow); with
 * AddressSanitizer alone, ERROR: AddressSanitizer: heap-buffer-overflow ...
 * READ, in tools/tiffcrop/extract.c, tiffcrop_extractContigSamplesBytes().
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST_F(TiffcropWraps, DISABLED_ReadOutsideTheImage)
{
    converted({"-E", "left", "-m", "8,0,4294967290,0"}, in, out);
    EXPECT_EQ(tiffcroptool::sizes(out), "11x5");
}

} // namespace
