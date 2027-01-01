/*
 * Black-box tests of the selection of a part of an image by margins (-m), by
 * width and length from an edge (-X, -Y, -E) and by regions (-z), at the
 * edges of the image, past them and where they are refused.  The selection of
 * zones is in test_tool_tiffcrop_zones.cpp, the sanitizer reports of these
 * options in test_tool_tiffcrop_wraps.cpp.  The expected images are made
 * from the input with tool_samples.h, from rectangles written out here.
 *
 * The inputs are 11 by 7 pixels, whose values are all different, and 8 by 6
 * where refusedWith() makes one.  Each run writes at most two images.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::imagesOf;
using tiffcroptool::kTooLong;
using tiffcroptool::kTooWide;
using tiffcroptool::rasterOf;
using tiffcroptool::refusedSelection;
using tiffcroptool::refusedWith;
using tiffcroptool::said;
using toolsamples::crop;
using toolsamples::Raster;

namespace
{

class TiffcropSelection : public testing::Test
{
  protected:
    Files files;
    const Raster image = grid(11, 7);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");

    /* What -m, -X, -Y and -z of @p options make of the input. */
    Raster selected(const std::vector<std::string> &options)
    {
        converted(options, in, out);
        return rasterOf(out);
    }
};

/* refusedWith() runs an input of 8 by 6 pixels. */
testing::AssertionResult
refusedSelectionWith(const std::vector<std::string> &options,
                     const std::string &text)
{
    return refusedWith(options, refusedSelection(text));
}

/* ------------------------------ -m ------------------------------ */

/* The margins are in pixels, and the fraction of one is cut off. */
TEST_F(TiffcropSelection, Margins)
{
    EXPECT_EQ(selected({"-m", "0,0,0,0"}), image);
    EXPECT_EQ(selected({"-m", "1,0,0,0"}), crop(image, 0, 1, 11, 6));
    EXPECT_EQ(selected({"-m", "0,1,0,0"}), crop(image, 1, 0, 10, 7));
    EXPECT_EQ(selected({"-m", "0,0,1,0"}), crop(image, 0, 0, 11, 6));
    EXPECT_EQ(selected({"-m", "0,0,0,1"}), crop(image, 0, 0, 10, 7));
    EXPECT_EQ(selected({"-m", "1.9,2.9,0.9,3.9"}), crop(image, 2, 1, 6, 6));
}

/* One pixel may be left between margins. */
TEST_F(TiffcropSelection, MarginsWhichLeaveOnePixel)
{
    EXPECT_EQ(selected({"-m", "0,10,0,0"}), crop(image, 10, 0, 1, 7));
    EXPECT_EQ(selected({"-m", "6,0,0,0"}), crop(image, 0, 6, 11, 1));
    EXPECT_EQ(selected({"-m", "3,5,3,5"}), crop(image, 5, 3, 1, 1));
}

TEST(TiffcropSelectionRefused, MarginsWhichMeetOrCross)
{
    /* The input is 8 by 6.  Margins which meet leave nothing, */
    EXPECT_TRUE(refusedSelectionWith({"-m", "0,4,0,4"}, kTooWide));
    EXPECT_TRUE(refusedSelectionWith({"-m", "3,0,3,0"}, kTooLong));
    EXPECT_TRUE(refusedSelectionWith({"-m", "0,8,0,0"}, kTooWide));
    EXPECT_TRUE(refusedSelectionWith({"-m", "6,0,0,0"}, kTooLong));
    /* and margins which cross are refused with another message. */
    const std::string columns =
        "Combined left and right margins exceed image width";
    const std::string rows =
        "Combined top and bottom margins exceed image length";
    EXPECT_TRUE(refusedSelectionWith({"-m", "0,5,0,4"}, columns));
    EXPECT_TRUE(refusedSelectionWith({"-m", "0,9,0,0"}, columns));
    EXPECT_TRUE(refusedSelectionWith({"-m", "4,0,3,0"}, rows));
    EXPECT_TRUE(refusedSelectionWith({"-m", "0,1e30,0,0"}, columns));
    EXPECT_TRUE(refusedSelectionWith({"-m", "4294967295,0,0,0"}, rows));
}

/* ------------------------------ -X -Y ------------------------------ */

/* The other dimension is the whole of the image. */
TEST_F(TiffcropSelection, WidthAloneAndLengthAlone)
{
    EXPECT_EQ(selected({"-X", "1"}), crop(image, 0, 0, 1, 7));
    EXPECT_EQ(selected({"-Y", "1"}), crop(image, 0, 0, 11, 1));
    EXPECT_EQ(selected({"-X", "10"}), crop(image, 0, 0, 10, 7));
    EXPECT_EQ(selected({"-X", "11"}), image);
    EXPECT_EQ(selected({"-X", "12"}), image);
    EXPECT_EQ(selected({"-Y", "7"}), image);
    EXPECT_EQ(selected({"-Y", "8"}), image);
    EXPECT_EQ(selected({"-E", "left", "-Y", "2"}), crop(image, 0, 0, 11, 2));
    EXPECT_EQ(selected({"-E", "right", "-X", "1"}), crop(image, 10, 0, 1, 7));
    EXPECT_EQ(selected({"-E", "bottom", "-Y", "1", "-X", "2"}),
              crop(image, 0, 6, 2, 1));
}

/* The width and length are measured inside the margins, from the edge given,
 * and are cut to what the margins leave. */
TEST_F(TiffcropSelection, WidthAndLengthInsideMargins)
{
    const std::vector<std::string> inside = {"-m", "1,2,2,3", "-X",
                                             "3",  "-Y",      "2"};
    struct Case
    {
        const char *edge;
        Raster expected;
    };
    for (const Case &c : {Case{"top", crop(image, 2, 1, 3, 2)},
                          Case{"left", crop(image, 2, 1, 3, 2)},
                          Case{"bottom", crop(image, 2, 3, 3, 2)},
                          Case{"right", crop(image, 5, 1, 3, 2)}})
    {
        std::vector<std::string> options = inside;
        options.insert(options.end(), {"-E", c.edge});
        EXPECT_EQ(selected(options), c.expected) << c.edge;
    }
    EXPECT_EQ(selected({"-m", "1,2,2,3", "-X", "20"}), crop(image, 2, 1, 6, 4));
}

/* Where a margin is at the edge a width or length is counted from, one pixel
 * less than what the margins leave is the whole of it.
 * See issue #1324. */
TEST_F(TiffcropSelection, WidthFromTheRightAndLengthFromTheBottomAreOffByOne)
{
    /* Ten columns are left of the eleven: nine are asked for and ten
     * written. */
    EXPECT_EQ(selected({"-E", "right", "-m", "0,1,0,0", "-X", "9"}),
              crop(image, 1, 0, 10, 7));
    EXPECT_EQ(selected({"-E", "right", "-m", "0,1,0,0", "-X", "8"}),
              crop(image, 3, 0, 8, 7));
    /* Six rows are left of the seven: five are asked for and six written. */
    EXPECT_EQ(selected({"-E", "bottom", "-m", "1,0,0,0", "-Y", "5"}),
              crop(image, 0, 1, 11, 6));
    EXPECT_EQ(selected({"-E", "bottom", "-m", "1,0,0,0", "-Y", "4"}),
              crop(image, 0, 3, 11, 4));
}

/* A width of nothing from the right leaves no columns. */
TEST(TiffcropSelectionRefused, WidthOfNothingFromTheRight)
{
    EXPECT_TRUE(refusedSelectionWith({"-E", "right", "-X", "0"}, kTooWide));
    EXPECT_TRUE(refusedSelectionWith({"-E", "right", "-X", "0.5"}, kTooWide));
}

/* ------------------------------ -z ------------------------------ */

/* Corners count from 1 and are both in the region; fractions of a pixel are
 * cut off. */
TEST_F(TiffcropSelection, Regions)
{
    EXPECT_EQ(selected({"-z", "1,1,11,7"}), image);
    EXPECT_EQ(selected({"-z", "2,2,4,5"}), crop(image, 1, 1, 3, 4));
    EXPECT_EQ(selected({"-z", "1,1,1,1"}), crop(image, 0, 0, 1, 1));
    EXPECT_EQ(selected({"-z", "11,7,11,7"}), crop(image, 10, 6, 1, 1));
    EXPECT_EQ(selected({"-z", "2.9,1.9,4.9,3.9"}), crop(image, 1, 0, 3, 3));
    /* A region has no edge which -E changes. */
    EXPECT_EQ(selected({"-E", "bottom", "-z", "2,2,4,5"}),
              crop(image, 1, 1, 3, 4));
    EXPECT_EQ(selected({"-E", "right", "-z", "2,2,4,5"}),
              crop(image, 1, 1, 3, 4));
}

/* The documentation does not say that corners may be given in either order
 * or that a corner past the image is moved to its edge; the tool does both. */
TEST_F(TiffcropSelection, RegionCornersInEitherOrderAndPastTheImage)
{
    EXPECT_EQ(selected({"-z", "6,5,2,2"}), crop(image, 1, 1, 5, 4));
    EXPECT_EQ(selected({"-z", "6,2,2,5"}), crop(image, 1, 1, 5, 4));
    EXPECT_EQ(selected({"-z", "9,5,20,20"}), crop(image, 8, 4, 3, 3));
    /* 4294967296 is taken as the largest number of pixels. */
    EXPECT_EQ(selected({"-z", "4294967296,1,5,2"}), crop(image, 4, 0, 7, 2));
}

/* A region wholly past the image is one pixel of it, without a message.
 * See issue #1324. */
TEST_F(TiffcropSelection, RegionPastTheImageIsOnePixelOfIt)
{
    EXPECT_EQ(selected({"-z", "12,8,13,9"}), crop(image, 10, 6, 1, 1));
    EXPECT_EQ(selected({"-z", "20,1,30,3"}), crop(image, 10, 0, 1, 3));
}

/* Regions may overlap, and are written in the order given. */
TEST_F(TiffcropSelection, OverlappingRegions)
{
    const Raster first = crop(image, 0, 0, 4, 3);
    const Raster second = crop(image, 1, 1, 4, 3);
    EXPECT_EQ(selected({"-z", "1,1,4,3:2,2,5,4"}),
              toolsamples::oneAboveAnother({first, second}));
    EXPECT_EQ(selected({"-z", "2,2,5,4:1,1,4,3"}),
              toolsamples::oneAboveAnother({second, first}));
    EXPECT_EQ(selected({"-E", "left", "-z", "1,1,4,3:2,2,5,4"}),
              toolsamples::sideBySide({first, second}));
}

/* A composite needs regions of one width from the top or bottom and of one
 * length from the left or right; written apart they may differ. */
TEST_F(TiffcropSelection, RegionsOfDifferentSizes)
{
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop({"-z", "1,1,3,2:1,1,4,2"}, {in, out}), 1, "",
        refusedSelection(
            "Only equal width regions can be combined for -E top or bottom")));
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop({"-E", "left", "-z", "1,1,3,2:1,1,4,3"},
                               {in, out}),
        1, "",
        refusedSelection("Only equal length regions can be combined for -E "
                         "left or right")));
    EXPECT_FALSE(tifftest::fileExists(out));
    converted({"-z", "1,1,3,2:1,1,4,3", "-e", "divided"}, in, out);
    const std::vector<Raster> pieces = {crop(image, 0, 0, 3, 2),
                                        crop(image, 0, 0, 4, 3)};
    EXPECT_EQ(imagesOf(out), pieces);
}

/* Margins are not used with -z, whose corners count from the edges of the
 * image. */
TEST_F(TiffcropSelection, RegionsIgnoreMargins)
{
    EXPECT_EQ(selected({"-m", "2,2,2,2", "-z", "1,1,3,3"}),
              crop(image, 0, 0, 3, 3));
}

/* -------------------------- rotation --------------------------- */

/* The check of the size of a turned selection compares its width with the
 * length of the image and its length with the width, so that a selection which
 * is not turned within the image's own shape is refused.
 * See issue #1324. */
TEST_F(TiffcropSelection, TurningASelectionWiderThanTheImageIsLongIsRefused)
{
    const std::string refusal =
        said("getCropOffsets",
             "The crop size exceeds the image boundary size") +
        said("main", "Unable to define crop regions");
    const std::vector<std::vector<std::string>> selections = {
        {"-m", "1,1,1,1"},
        {"-X", "8", "-Y", "3"},
        {"-Z", "1:2"},
        {"-Z", "1:1"}};
    for (const std::vector<std::string> &selection : selections)
    {
        for (const char *degrees : {"90", "270"})
        {
            std::vector<std::string> options = selection;
            options.insert(options.end(), {"-R", degrees, in, out});
            EXPECT_TRUE(tifftest::ranExactly(tiffcroptool::tiffcrop(options), 1,
                                             "", refusal))
                << selection[0] << " " << selection[1] << " " << degrees;
            EXPECT_FALSE(tifftest::fileExists(out));
        }
    }
    /* The same selection is turned where it is as narrow as the image is
     * long. */
    converted({"-X", "7", "-Y", "3", "-R", "90"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::rotate(crop(image, 0, 0, 7, 3), 90));
}

} // namespace
