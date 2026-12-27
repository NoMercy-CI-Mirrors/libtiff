/*
 * In-process tests of boxes.c of tiffmedian: the histogram of an image, the
 * choice of the box to split, the split at the median of its longest side and
 * the shrinking of a box to its pixels.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffmedian_internals.h"
#include "tool_allocation_refusal.h"

using namespace tiffmedianinternals;

namespace
{

/* The bounds of a box, red, green and blue, and its pixels. */
using Bounds = std::array<int, 7>;

Bounds boundsOf(const Colorbox &box)
{
    return {box.rmin,
            box.rmax,
            box.gmin,
            box.gmax,
            box.bmin,
            box.bmax,
            static_cast<int>(box.total)};
}

void setBounds(Colorbox &box, const Bounds &bounds)
{
    box.rmin = bounds[0];
    box.rmax = bounds[1];
    box.gmin = bounds[2];
    box.gmax = bounds[3];
    box.bmin = bounds[4];
    box.bmax = bounds[5];
    box.total = static_cast<uint32_t>(bounds[6]);
}

/* A bin and its number of pixels. */
struct Bin
{
    int red, green, blue;
    uint32_t pixels;
};

void fill(const std::vector<Bin> &bins)
{
    for (const Bin &bin : bins)
    {
        tiffmedian_histogram[bin.red][bin.green][bin.blue] = bin.pixels;
    }
}

/* The number of bins which hold pixels. */
size_t binsInUse()
{
    size_t used = 0;
    for (const auto &plane : tiffmedian_histogram)
    {
        for (const auto &line : plane)
        {
            for (const uint32_t bin : line)
            {
                used += bin != 0 ? 1 : 0;
            }
        }
    }
    return used;
}

class TiffmedianInternalsBoxes : public TiffmedianState
{
  protected:
    void TearDown() override
    {
#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
        toolalloc::allowAll();
#endif
        TiffmedianState::TearDown();
    }

    /* The histogram and the bounds of @p image, in a new box. */
    Colorbox histogramOf(const Image &image)
    {
        MemoryInput in("in.tif", {image});
        describe(image);
        Colorbox box{};
        const tifftest::Output output = tifftest::capture(
            [&] { tiffmedian_get_histogram(in.get(), &box); });
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "");
        return box;
    }

    /* Split @p bounds, holding @p bins, and check the box which keeps the
     * upper part and the new one. */
    void split(const std::vector<Bin> &bins, const Bounds &bounds,
               const Bounds &upper, const Bounds &lower)
    {
        fill(bins);
        makeBoxes(2);
        Colorbox *box = useBox();
        setBounds(*box, bounds);
        Colorbox *const spare = tiffmedian_freeboxes;
        tiffmedian_splitbox(box);
        /* the new box is at the front of the used ones, and none is free */
        EXPECT_EQ(tiffmedian_freeboxes, nullptr);
        ASSERT_EQ(tiffmedian_usedboxes, spare);
        EXPECT_EQ(spare->next, box);
        EXPECT_EQ(box->prev, spare);
        EXPECT_EQ(box->next, nullptr);
        EXPECT_EQ(boundsOf(*box), upper);
        EXPECT_EQ(boundsOf(*spare), lower);
    }
};

TEST_F(TiffmedianInternalsBoxes, TheHistogramCountsTheBinsOfThePixels)
{
    /* The low three bits of each component are dropped. */
    const Image image =
        colours(2, {{0, 0, 0}, {7, 7, 7}, {8, 16, 24}, {255, 248, 0}});
    /* bins left from an earlier image are zeroed first */
    tiffmedian_histogram[5][5][5] = 99;
    const Colorbox box = histogramOf(image);
    EXPECT_EQ(boundsOf(box), (Bounds{0, 31, 0, 31, 0, 3, 4}));
    EXPECT_EQ(tiffmedian_histogram[0][0][0], 2U);
    EXPECT_EQ(tiffmedian_histogram[1][2][3], 1U);
    EXPECT_EQ(tiffmedian_histogram[31][31][0], 1U);
    EXPECT_EQ(binsInUse(), 3U);
}

TEST_F(TiffmedianInternalsBoxes, ExtraSamplesAreNotCounted)
{
    Image image = rgbImage(2, 1, {8, 8, 8, 16, 16, 16});
    image.samples = 4;
    image.data = {8, 8, 8, 248, 16, 16, 16, 248};
    const Colorbox box = histogramOf(image);
    EXPECT_EQ(boundsOf(box), (Bounds{1, 2, 1, 2, 1, 2, 2}));
    EXPECT_EQ(tiffmedian_histogram[1][1][1], 1U);
    EXPECT_EQ(tiffmedian_histogram[2][2][2], 1U);
    EXPECT_EQ(binsInUse(), 2U);
}

TEST_F(TiffmedianInternalsBoxes, TheLargestBoxWithMoreThanOneBinIsChosen)
{
    makeBoxes(4);
    EXPECT_EQ(tiffmedian_largest_box(), nullptr) << "no box is used";
    Colorbox *const widest = useBox();
    setBounds(*widest, {0, 0, 0, 0, 0, 1, 5});
    Colorbox *const oneBin = useBox();
    setBounds(*oneBin, {3, 3, 3, 3, 3, 3, 100});
    EXPECT_EQ(tiffmedian_largest_box(), widest) << "one bin is not split";
    Colorbox *const green = useBox();
    setBounds(*green, {0, 0, 0, 1, 0, 0, 7});
    EXPECT_EQ(tiffmedian_largest_box(), green);
    /* of two boxes of the same size, the first of the list */
    Colorbox *const red = useBox();
    setBounds(*red, {0, 1, 0, 0, 0, 0, 7});
    EXPECT_EQ(tiffmedian_largest_box(), red);
}

TEST_F(TiffmedianInternalsBoxes, ABoxWithoutPixelsIsNotChosen)
{
    makeBoxes(1);
    setBounds(*useBox(), {0, 1, 0, 1, 0, 1, 0});
    EXPECT_EQ(tiffmedian_largest_box(), nullptr);
}

/* Half of 4 pixels is reached at red bin 1, which goes to the upper part. */
TEST_F(TiffmedianInternalsBoxes, ABoxIsSplitAlongRed)
{
    split({{0, 0, 0, 1}, {1, 1, 0, 1}, {2, 0, 0, 1}, {9, 1, 1, 1}},
          {0, 9, 0, 1, 0, 1, 4}, {1, 9, 0, 1, 0, 1, 3}, {0, 0, 0, 0, 0, 0, 1});
}

TEST_F(TiffmedianInternalsBoxes, ABoxIsSplitAlongGreen)
{
    split({{0, 0, 0, 1}, {1, 1, 0, 1}, {0, 2, 0, 1}, {1, 9, 1, 1}},
          {0, 1, 0, 9, 0, 1, 4}, {0, 1, 1, 9, 0, 1, 3}, {0, 0, 0, 0, 0, 0, 1});
}

TEST_F(TiffmedianInternalsBoxes, ABoxIsSplitAlongBlue)
{
    split({{0, 0, 0, 1}, {1, 0, 1, 1}, {0, 0, 2, 1}, {1, 1, 9, 1}},
          {0, 1, 0, 1, 0, 9, 4}, {0, 1, 0, 1, 1, 9, 3}, {0, 0, 0, 0, 0, 0, 1});
}

/* Sides of the same length: red is split before green, green before blue. */
TEST_F(TiffmedianInternalsBoxes, TiesOfTheSidesAreBrokenInOrder)
{
    split({{0, 1, 0, 1}, {1, 0, 0, 1}}, {0, 1, 0, 1, 0, 0, 2},
          {1, 1, 0, 0, 0, 0, 1}, {0, 0, 1, 1, 0, 0, 1});
    toolstate::restore(tiffmedian_histogram, kNoPixels);
    split({{0, 0, 1, 1}, {0, 1, 0, 1}}, {0, 0, 0, 1, 0, 1, 2},
          {0, 0, 1, 1, 0, 0, 1}, {0, 0, 0, 0, 1, 1, 1});
}

/* The median is in the first bin, which alone becomes the lower part. */
TEST_F(TiffmedianInternalsBoxes, TheLowerPartHoldsAtLeastTheFirstBin)
{
    split({{0, 0, 0, 5}, {1, 0, 0, 1}}, {0, 1, 0, 0, 0, 0, 6},
          {1, 1, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0, 5});
}

/* The first split leaves bin 0 to the new box and bins 1 and 2 to the old
 * one, which a second split divides.  Each new box goes to the front of the
 * used ones. */
TEST_F(TiffmedianInternalsBoxes, ASplitKeepsTheOtherBoxesLinked)
{
    fill({{0, 0, 0, 1}, {1, 0, 0, 1}, {2, 0, 0, 2}});
    makeBoxes(3);
    Colorbox *const box = useBox();
    setBounds(*box, {0, 2, 0, 0, 0, 0, 4});
    tiffmedian_splitbox(box);
    Colorbox *const second = tiffmedian_usedboxes;
    EXPECT_EQ(boundsOf(*second), (Bounds{0, 0, 0, 0, 0, 0, 1}));
    EXPECT_EQ(boundsOf(*box), (Bounds{1, 2, 0, 0, 0, 0, 3}));
    ASSERT_NE(tiffmedian_freeboxes, nullptr);
    EXPECT_EQ(tiffmedian_freeboxes->prev, nullptr);
    tiffmedian_splitbox(box);
    Colorbox *const third = tiffmedian_usedboxes;
    EXPECT_EQ(third->next, second);
    EXPECT_EQ(second->next, box);
    EXPECT_EQ(second->prev, third);
    EXPECT_EQ(box->next, nullptr);
    EXPECT_EQ(boundsOf(*third), (Bounds{1, 1, 0, 0, 0, 0, 1}));
    EXPECT_EQ(boundsOf(*box), (Bounds{2, 2, 0, 0, 0, 0, 2}));
    EXPECT_EQ(tiffmedian_freeboxes, nullptr);
}

/* Each side is brought in to the first and last plane which holds a pixel. */
TEST_F(TiffmedianInternalsBoxes, ABoxShrinksToItsPixels)
{
    fill({{2, 3, 4, 1}, {5, 9, 6, 1}});
    Colorbox box{};
    setBounds(box, {0, 31, 0, 31, 0, 31, 2});
    tiffmedian_shrinkbox(&box);
    EXPECT_EQ(boundsOf(box), (Bounds{2, 5, 3, 9, 4, 6, 2}));
}

TEST_F(TiffmedianInternalsBoxes, ABoxOfOnePixelShrinksToOneBin)
{
    fill({{7, 8, 9, 1}});
    Colorbox box{};
    setBounds(box, {0, 31, 0, 31, 0, 31, 1});
    tiffmedian_shrinkbox(&box);
    EXPECT_EQ(boundsOf(box), (Bounds{7, 7, 8, 8, 9, 9, 1}));
}

#ifdef GTEST_HAS_DEATH_TEST

class TiffmedianInternalsBoxesDeathTest : public TiffmedianInternalsBoxes
{
};

TEST_F(TiffmedianInternalsBoxesDeathTest, ARowWhichCannotBeReadExits)
{
    const Image image = truncated(colours(1, {{0, 0, 0}, {8, 8, 8}}), 1);
    MemoryInput in("in.tif", {image});
    describe(image);
    Colorbox box{};
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffmedian_get_histogram(in.get(), &box);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nError reading scanline");
}

/* 65536 by 65536 pixels do not fit in the 32 bits of a box's count. */
TEST_F(TiffmedianInternalsBoxesDeathTest, TooManyPixelsExit)
{
    Image image;
    image.width = 65536;
    image.length = 65536;
    image.samples = 3;
    image.photometric = PHOTOMETRIC_RGB;
    image.data = Bytes(3);
    MemoryInput in("in.tif", {image});
    describe(image);
    Colorbox box{};
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffmedian_get_histogram(in.get(), &box);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nImage is too large to quantize");
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

TEST_F(TiffmedianInternalsBoxesDeathTest, ARowBufferWhichCannotBeMadeExits)
{
    const Image image = colours(2, {{0, 0, 0}, {8, 8, 8}});
    MemoryInput in("in.tif", {image});
    describe(image);
    const tmsize_t size = TIFFScanlineSize(in.get());
    Colorbox box{};
    toolalloc::count(size);
    tiffmedian_get_histogram(in.get(), &box);
    const int requests = toolalloc::counted();
    toolalloc::allowAll();
    if (requests != 1)
    {
        /* a static libtiff; and on ELF, where the stand-ins also see the
         * library's own requests, one of the same size (expected, not
         * observed) */
        GTEST_SKIP() << "the allocation cannot be interposed here";
    }
    EXPECT_EXIT(
        {
            toolalloc::refuse(size);
            std::fputs("calling\n", stderr);
            tiffmedian_get_histogram(in.get(), &box);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nNo space for scanline buffer");
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
