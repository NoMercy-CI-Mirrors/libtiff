/*
 * Black-box tests of the selections of tiffcrop from the right and the bottom,
 * of the width and length of nothing and of margins of the whole size: the
 * command lines which make the tool wrap an unsigned number on the way to
 * what it does.  Each wrap is defined and harmless: the wrapped number is only
 * compared, or 1 is added to it and it wraps back, before it is used.  The
 * tests are skipped in sanitizer builds, which report the wraps; the
 * reproducers of the reports are in test_tool_tiffcrop_wraps.cpp.  The
 * expected images are made from the input with tool_samples.h, from
 * rectangles written out here.
 *
 * The input is 11 by 7 pixels, whose values are all different.  Each run
 * writes at most one image.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_sanitizers.h"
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

class TiffcropEdges : public testing::Test
{
  protected:
    void SetUp() override { SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED(); }

    Files files;
    const Raster image = grid(11, 7);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");

    Raster selected(const std::vector<std::string> &options)
    {
        (void)std::remove(out.c_str());
        converted(options, in, out);
        return rasterOf(out);
    }

    void refused(const std::vector<std::string> &options, const char *text)
    {
        (void)std::remove(out.c_str());
        EXPECT_TRUE(
            tifftest::ranExactly(tiffcroptool::tiffcrop(options, {in, out}), 1,
                                 "", refusedSelection(text)))
            << options[1] << " " << options.back();
        EXPECT_FALSE(tifftest::fileExists(out));
    }
};

/* A width from the right or a length from the bottom which is what there is,
 * given or not, is taken as from the left and the top. */
TEST_F(TiffcropEdges, WholeWidthAndLengthFromTheRightAndBottom)
{
    EXPECT_EQ(selected({"-E", "bottom", "-X", "3"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected({"-E", "bottom", "-X", "100"}), image);
    EXPECT_EQ(selected({"-E", "bottom", "-Y", "7"}), image);
    EXPECT_EQ(selected({"-E", "bottom", "-Y", "7", "-X", "3"}),
              crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected({"-E", "right", "-Y", "3"}), crop(image, 0, 0, 11, 3));
    EXPECT_EQ(selected({"-E", "right", "-X", "11"}), image);
    EXPECT_EQ(selected({"-E", "right", "-X", "11", "-Y", "3"}),
              crop(image, 0, 0, 11, 3));
}

/* The last zone from the bottom or right, one zone of one among them, with no
 * margin. */
TEST_F(TiffcropEdges, LastZonesFromTheRightAndBottom)
{
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "1:1"}), image);
    EXPECT_EQ(selected({"-E", "right", "-Z", "1:1"}), image);
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "3:3"}),
              crop(image, 0, 0, 11, 3));
    EXPECT_EQ(selected({"-E", "right", "-Z", "3:3"}), crop(image, 0, 0, 4, 7));
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "4:4"}),
              crop(image, 0, 0, 11, 2));
    EXPECT_EQ(selected({"-E", "right", "-Z", "4:4"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "3:3,1:3"}),
              toolsamples::oneAboveAnother(
                  {crop(image, 0, 0, 11, 3), crop(image, 0, 5, 11, 2)}));
    EXPECT_EQ(selected({"-E", "right", "-Z", "1:3,3:3"}),
              toolsamples::sideBySide(
                  {crop(image, 8, 0, 3, 7), crop(image, 0, 0, 4, 7)}));
}

/* With no margin, one less than what there is from the right or bottom is all
 * of it, as with one (test_tool_tiffcrop_selection.cpp).
 * See issue #1324. */
TEST_F(TiffcropEdges, OneLessThanTheWholeIsTheWhole)
{
    EXPECT_EQ(selected({"-E", "right", "-X", "10"}), image);
    EXPECT_EQ(selected({"-E", "bottom", "-Y", "6"}), image);
}

/* From the right and the bottom a width or length greater than the image less
 * the margin at that edge is refused, where from the left and the top it is
 * cut to what is left.  A smaller one which is greater than what both margins
 * leave is not refused.
 * See issue #1324. */
TEST_F(TiffcropEdges, MoreThanIsThereIsRefusedFromTheRightAndBottom)
{
    refused({"-E", "right", "-X", "12"}, kTooWide);
    refused({"-E", "right", "-X", "1e30"}, kTooWide);
    refused({"-E", "bottom", "-Y", "8"}, kTooLong);
    refused({"-E", "bottom", "-Y", "100"}, kTooLong);
    /* Eight columns and four rows are left of the margins. */
    refused({"-E", "right", "-m", "0,0,0,3", "-X", "9"}, kTooWide);
    refused({"-E", "bottom", "-m", "0,0,3,0", "-Y", "5"}, kTooLong);
    /* The same with the margin on the far side is cut. */
    EXPECT_EQ(selected({"-E", "right", "-m", "0,3,0,0", "-X", "9"}),
              crop(image, 3, 0, 8, 7));
    EXPECT_EQ(selected({"-E", "bottom", "-m", "3,0,0,0", "-Y", "5"}),
              crop(image, 0, 3, 11, 4));
}

/* A width or length which is the size of the image less the margin at the
 * reference edge ignores the other margin.
 * See issue #1324. */
TEST_F(TiffcropEdges, FarMarginIsIgnoredForTheSizeOfTheImage)
{
    EXPECT_EQ(selected({"-E", "right", "-m", "0,3,0,0", "-X", "11"}), image);
    EXPECT_EQ(selected({"-E", "bottom", "-m", "3,0,0,0", "-Y", "7"}), image);
}

/* A width or length of nothing, or a margin of the whole size, leaves nothing
 * and is refused. */
TEST_F(TiffcropEdges, NothingIsRefused)
{
    for (const char *width : {"0", "-3", "0.5"})
    {
        refused({"-X", width}, kTooWide);
    }
    refused({"-Y", "0"}, kTooLong);
    refused({"-E", "left", "-X", "0"}, kTooWide);
    refused({"-E", "bottom", "-X", "0"}, kTooWide);
    refused({"-E", "right", "-Y", "0"}, kTooLong);
    refused({"-E", "right", "-X", "3", "-Y", "0"}, kTooLong);
    refused({"-m", "0,0,0,11"}, kTooWide);
    refused({"-m", "0,0,7,0"}, kTooLong);
    refused({"-E", "bottom", "-m", "0,0,0,11"}, kTooWide);
    refused({"-E", "bottom", "-Y", "3", "-m", "0,0,7,0"}, kTooLong);
    refused({"-E", "right", "-X", "3", "-m", "0,0,0,11"}, kTooWide);
    refused({"-E", "right", "-X", "3", "-m", "0,0,7,0"}, kTooLong);
}

/* A width or length of 2^32 or more, which without a margin is the whole of
 * the image, is refused where there is a margin at the near side: the sum of
 * the two wraps.
 * See issue #1324. */
TEST_F(TiffcropEdges, HugeSizeWithAMarginIsRefused)
{
    refused({"-m", "0,1,0,0", "-X", "1e30"}, kTooWide);
    refused({"-m", "1,0,0,0", "-Y", "1e30"}, kTooLong);
    refused({"-E", "bottom", "-m", "0,1,0,0", "-X", "1e30"}, kTooWide);
    refused({"-E", "right", "-m", "1,0,0,0", "-X", "3", "-Y", "1e30"},
            kTooLong);
}

/* A zone of less than a pixel from the bottom has no rows.  Alone, or apart,
 * it is refused as a buffer of the wrong size; in a composite with another it
 * is left out without a message.  The last such zone is one row.
 * See issue #1324. */
TEST_F(TiffcropEdges, ZonesOfLessThanAPixelFromTheBottom)
{
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop({"-E", "bottom", "-Z", "1:20"}, {in, out}), 1,
        "",
        said("processCropSelections", "Composite buffer size overflow") +
            said("main", "Unable to process image selections")));
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop(
            {"-E", "bottom", "-Z", "1:20,3:20", "-e", "divided"}, {in, out}),
        1, "",
        said("processCropSelections", "Region buffer size overflow") +
            said("main", "Unable to process image selections")));
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "1:20,3:20"}),
              crop(image, 0, 6, 11, 1));
    EXPECT_EQ(selected({"-E", "bottom", "-Z", "20:20"}),
              crop(image, 0, 0, 11, 1));
}

} // namespace
