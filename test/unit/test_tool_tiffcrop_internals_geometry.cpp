/*
 * In-process tests of tools/tiffcrop/geometry.c on stated structures: the
 * regions which tiffcrop_getCropOffsets() gives for margins, widths and
 * lengths, zones and regions, and the sections which
 * tiffcrop_computeOutputPixelOffsets() gives for pages and for rows and
 * columns, with the sizes which pass 32 bits.
 *
 * The expected values are worked out from what the manual page says of the
 * options.  Every value in inches is a multiple of 1/8, at 8 pixels to the
 * inch, so that the pixels are exact; those of other units are far from a
 * whole number.
 */

#include "tiffcrop_internals.h"

#include <array>

#include "tool_sanitizers.h"

using namespace tiffcropinternals;

namespace
{

/* x1, x2, y1 and y2 of a region or a section, the last pixels included. */
using Box = std::array<uint32_t, 4>;

/* An image of @p width by @p length pixels, 8 to the inch. */
struct image_data gridImage(uint32_t width = 10, uint32_t length = 8,
                            uint16_t spp = 1, uint16_t bps = 8)
{
    struct image_data image = imageData(width, length, spp, bps);
    image.xres = 8.0F;
    image.yres = 8.0F;
    return image;
}

class TiffcropCropOffsets : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        tiffcrop_initCropMasks(&crop_);
        tiffcrop_initDumpOptions(&dump_);
        image_ = gridImage();
    }

    int offsets() { return tiffcrop_getCropOffsets(&image_, &crop_, &dump_); }

    Box box(int i) const
    {
        const struct region &region = crop_.regionlist[i];
        return Box{region.x1, region.x2, region.y1, region.y2};
    }

    void zone(int position, int total)
    {
        crop_.zonelist[crop_.zones].position = position;
        crop_.zonelist[crop_.zones].total = total;
        crop_.zones++;
        crop_.crop_mode = static_cast<uint16_t>(crop_.crop_mode | CROP_ZONES);
    }

    struct image_data image_ = {};
    struct crop_mask crop_ = {};
    struct dump_opts dump_ = {};
};

TEST_F(TiffcropCropOffsets, NothingAskedSelectsTheImage)
{
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(crop_.selections, 0);
    EXPECT_EQ(crop_.combined_width, 10U);
    EXPECT_EQ(crop_.combined_length, 8U);
    EXPECT_EQ(crop_.bufftotal, 0U);
}

/* The margins are top, left, bottom and right.  A region takes its rows and
 * one more, each rounded up to whole bytes. */
TEST_F(TiffcropCropOffsets, MarginsInInchesAreTakenInPixels)
{
    crop_.crop_mode = CROP_MARGINS;
    crop_.res_unit = RESUNIT_INCH;
    crop_.margins[0] = 0.125;
    crop_.margins[1] = 0.25;
    crop_.margins[2] = 0.375;
    crop_.margins[3] = 0.5;
    ASSERT_EQ(offsets(), 0);
    ASSERT_EQ(crop_.selections, 1);
    EXPECT_EQ(box(0), (Box{2, 5, 1, 4}));
    EXPECT_EQ(crop_.combined_width, 4U);
    EXPECT_EQ(crop_.combined_length, 4U);
    EXPECT_EQ(crop_.bufftotal, 4U * 5U);
}

/* 1 cm is 39.37 pixels at 100 to the inch, and 1 inch is 25.4 pixels at 10 to
 * the centimetre. */
TEST_F(TiffcropCropOffsets, TheUnitsOfTheOptionsAreConvertedToThoseOfTheImage)
{
    image_ = gridImage(200, 200);
    image_.xres = 100.0F;
    image_.yres = 100.0F;
    crop_.crop_mode = CROP_WIDTH | CROP_LENGTH;
    crop_.res_unit = RESUNIT_CENTIMETER;
    crop_.width = 1.0;
    crop_.length = 1.0;
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(box(0), (Box{0, 38, 0, 38}));

    image_.res_unit = RESUNIT_CENTIMETER;
    image_.xres = 10.0F;
    image_.yres = 10.0F;
    crop_.res_unit = RESUNIT_INCH;
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(box(0), (Box{0, 24, 0, 24}));
}

TEST_F(TiffcropCropOffsets, AWidthAndALengthAreTakenFromTheReferenceEdge)
{
    const struct
    {
        uint16_t edge;
        Box expected;
    } cases[] = {{EDGE_TOP, {0, 3, 0, 2}},
                 {EDGE_LEFT, {0, 3, 0, 2}},
                 {EDGE_BOTTOM, {0, 3, 5, 7}},
                 {EDGE_RIGHT, {6, 9, 0, 2}}};
    crop_.crop_mode = CROP_WIDTH | CROP_LENGTH;
    crop_.width = 4.0;
    crop_.length = 3.0;
    for (const auto &c : cases)
    {
        crop_.edge_ref = c.edge;
        ASSERT_EQ(offsets(), 0) << c.edge;
        EXPECT_EQ(box(0), c.expected) << c.edge;
        EXPECT_EQ(crop_.combined_width, 4U) << c.edge;
        EXPECT_EQ(crop_.combined_length, 3U) << c.edge;
    }
}

/* Zones 1 and 2 of 3, counted from the reference edge: a third of 10 columns
 * or of 8 rows, the ends rounded down.  Zones 1 and 2 are rows 0 to 1 and 2
 * to 4 from the top, columns 0 to 2 and 3 to 5 from the left.  The last zone
 * from the bottom or the right is left to TheLastZoneFromTheFarEdge. */
TEST_F(TiffcropCropOffsets, ZonesDivideTheImageFromTheReferenceEdge)
{
    const struct
    {
        uint16_t edge;
        Box first, second;
        uint32_t width, length;
    } cases[] = {
        {EDGE_TOP, {0, 9, 0, 1}, {0, 9, 2, 4}, 10, 5},
        {EDGE_BOTTOM, {0, 9, 6, 7}, {0, 9, 3, 5}, 10, 5},
        {EDGE_LEFT, {0, 2, 0, 7}, {3, 5, 0, 7}, 6, 8},
        {EDGE_RIGHT, {7, 9, 0, 7}, {4, 6, 0, 7}, 6, 8},
    };
    zone(1, 3);
    zone(2, 3);
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.edge);
        crop_.edge_ref = c.edge;
        ASSERT_EQ(offsets(), 0);
        ASSERT_EQ(crop_.selections, 2);
        EXPECT_EQ(box(0), c.first);
        EXPECT_EQ(box(1), c.second);
        /* Combined into one image. */
        EXPECT_EQ(crop_.combined_width, c.width);
        EXPECT_EQ(crop_.combined_length, c.length);
        /* Each region is its rows and one more. */
        const uint32_t expected = c.edge == EDGE_TOP || c.edge == EDGE_BOTTOM
                                      ? 10U * 3U + 10U * 4U
                                      : 3U * 9U + 3U * 9U;
        EXPECT_EQ(crop_.bufftotal, expected);
    }

    /* Written apart, the size given is that of the last zone. */
    crop_.exp_mode = ONE_FILE_SEPARATED;
    crop_.edge_ref = EDGE_TOP;
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(crop_.combined_length, 3U);
}

/* The offset of the far edge is computed with a wrapped unsigned number.
 * See issue #1324. */
TEST_F(TiffcropCropOffsets, TheLastZoneFromTheFarEdge)
{
    SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED();
    zone(3, 3);
    crop_.edge_ref = EDGE_BOTTOM;
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(box(0), (Box{0, 9, 0, 2}));
    crop_.edge_ref = EDGE_RIGHT;
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(box(0), (Box{0, 3, 0, 7}));
}

TEST_F(TiffcropCropOffsets, ZonesWhichAreNoneAreSkipped)
{
    zone(-1, 3);
    zone(0, 3);
    zone(4, 3);
    zone(2, 0);
    zone(2, 2);
    ASSERT_EQ(offsets(), 0);
    ASSERT_EQ(crop_.selections, 1);
    EXPECT_EQ(box(0), (Box{0, 9, 4, 7}));
    EXPECT_TRUE(reported("getCropOffsets",
                         "Negative crop zone values -1:3 are not allowed"));
    EXPECT_TRUE(
        reported("getCropOffsets", "Crop zone 4:3 is out of specification"));
    EXPECT_EQ(errorCount(), 4U);
}

/* The corners count from 1, in either order; in inches they are multiplied by
 * the resolution. */
TEST_F(TiffcropCropOffsets, RegionsAreGivenByTheirCorners)
{
    crop_.crop_mode = CROP_REGIONS;
    crop_.regions = 2;
    crop_.corners[0] = {2.0, 6.0, 3.0, 7.0};
    crop_.corners[1] = {6.0, 2.0, 7.0, 3.0};
    ASSERT_EQ(offsets(), 0);
    ASSERT_EQ(crop_.selections, 2);
    EXPECT_EQ(box(0), (Box{1, 5, 2, 6}));
    EXPECT_EQ(box(1), (Box{1, 5, 2, 6}));
    EXPECT_EQ(crop_.combined_width, 5U);
    EXPECT_EQ(crop_.combined_length, 10U);

    crop_.res_unit = RESUNIT_INCH;
    crop_.regions = 1;
    crop_.corners[0] = {0.25, 0.75, 0.375, 0.875};
    ASSERT_EQ(offsets(), 0);
    EXPECT_EQ(box(0), (Box{1, 5, 2, 6}));
}

/* 2^31 by 2^31 pixels of eight samples of 32 bits: the size of the region
 * passes 64 bits. */
TEST_F(TiffcropCropOffsets, RegionsTooLargeForABufferAreRefused)
{
    image_ = gridImage(1U << 31, 1U << 31, 8, 32);
    crop_.crop_mode = CROP_REGIONS;
    crop_.regions = 1;
    crop_.corners[0] = {0.0, 1e12, 0.0, 1e12};
    EXPECT_EQ(offsets(), -1);
    EXPECT_TRUE(reported("computeInputPixelOffsets",
                         "Integer overflow detected while calculating crop "
                         "buffer size"));
    EXPECT_TRUE(reported("getCropOffsets", "Unable to compute crop margins"));

    crop_.crop_mode = CROP_NONE;
    tifftest::GlobalDiagnostics::errors().clear();
    zone(1, 1);
    EXPECT_EQ(offsets(), -1);
    EXPECT_TRUE(reported("getCropOffsets",
                         "Integer overflow detected while calculating crop "
                         "buffer size"));
}

/* Two regions of 2^16 by 40000 pixels: each fits in 32 bits and both do
 * not. */
TEST_F(TiffcropCropOffsets, RegionsWhoseSizesTogetherPass32BitsAreRefused)
{
    image_ = gridImage(1U << 16, 40000);
    zone(1, 1);
    zone(1, 1);
    EXPECT_EQ(offsets(), -1);
    EXPECT_TRUE(reported("getCropOffsets",
                         "Integer overflow detected while accumulating crop "
                         "buffer size"));

    tifftest::GlobalDiagnostics::errors().clear();
    crop_.crop_mode = CROP_REGIONS;
    crop_.img_mode = SEPARATED_IMAGES;
    crop_.regions = 2;
    crop_.corners[0] = {0.0, 65536.0, 0.0, 40000.0};
    crop_.corners[1] = crop_.corners[0];
    EXPECT_EQ(offsets(), -1);
    EXPECT_TRUE(reported("computeInputPixelOffsets",
                         "Integer overflow detected while accumulating crop "
                         "buffer size"));
}

/* Four halves of an image of 2^31 columns, or of 2^31 rows, are 2^32 of
 * them, which the combined size cannot hold.  The first half is taken, so
 * that no offset from the far edge wraps. */
TEST_F(TiffcropCropOffsets, ZonesWhoseCombinedSizePasses32BitsAreRefused)
{
    const struct
    {
        uint16_t edge;
        uint32_t width, length;
        const char *text;
    } cases[] = {
        {EDGE_LEFT, 1U << 31, 1, "Combined zone width exceeds UINT32_MAX"},
        {EDGE_RIGHT, 1U << 31, 1, "Combined zone width exceeds UINT32_MAX"},
        {EDGE_TOP, 8, 1U << 31, "Combined zone length exceeds UINT32_MAX"},
        {EDGE_BOTTOM, 8, 1U << 31, "Combined zone length exceeds UINT32_MAX"},
    };
    for (int i = 0; i < 4; i++)
    {
        zone(1, 2);
    }
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.edge);
        image_ = gridImage(c.width, c.length, 1, 1);
        crop_.edge_ref = c.edge;
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(offsets(), -1);
        EXPECT_TRUE(reported("getCropOffsets", c.text));
    }
}

/* --------------------- computeOutputPixelOffsets ---------------------- */

class TiffcropPages : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        tiffcrop_initCropMasks(&crop_);
        tiffcrop_initDumpOptions(&dump_);
        struct buffinfo buffers[MAX_OUTBUFFS];
        tiffcrop_initPageSetup(&page_, sections_, buffers);
        image_ = gridImage();
    }

    int layOut()
    {
        return tiffcrop_computeOutputPixelOffsets(&crop_, &image_, &page_,
                                                  sections_, &dump_);
    }

    /* A page of @p width by @p length inches. */
    void paper(double width, double length, unsigned int orient)
    {
        struct buffinfo buffers[MAX_OUTBUFFS];
        tiffcrop_initPageSetup(&page_, sections_, buffers);
        page_.mode = PAGE_MODE_PAPERSIZE;
        page_.res_unit = RESUNIT_INCH;
        page_.width = width;
        page_.length = length;
        page_.orient = orient;
    }

    void grid(unsigned int cols, unsigned int rows)
    {
        page_.mode = PAGE_MODE_ROWSCOLS;
        page_.cols = cols;
        page_.rows = rows;
    }

    Box box(int i) const
    {
        const struct pageseg &section = sections_[i];
        return Box{section.x1, section.x2, section.y1, section.y2};
    }

    struct image_data image_ = {};
    struct crop_mask crop_ = {};
    struct dump_opts dump_ = {};
    struct pagedef page_ = {};
    struct pageseg sections_[MAX_SECTIONS] = {};
};

/* Without a selection the image is divided; its resolution is that of the
 * output. */
TEST_F(TiffcropPages, RowsAndColumnsDivideTheImage)
{
    grid(2, 2);
    ASSERT_EQ(layOut(), 0);
    EXPECT_EQ(page_.total_sections, 4U);
    EXPECT_EQ(page_.hres, 8.0);
    EXPECT_EQ(page_.vres, 8.0);
    EXPECT_EQ(page_.res_unit, RESUNIT_INCH);
    EXPECT_EQ(box(0), (Box{0, 4, 0, 3}));
    EXPECT_EQ(box(1), (Box{5, 9, 0, 3}));
    EXPECT_EQ(box(2), (Box{0, 4, 4, 7}));
    EXPECT_EQ(box(3), (Box{5, 9, 4, 7}));
    for (int i = 0; i < 4; i++)
    {
        EXPECT_EQ(sections_[i].buffsize, 5U * 4U) << i;
        EXPECT_EQ(sections_[i].position, i + 1);
        EXPECT_EQ(sections_[i].total, 4);
    }
    EXPECT_EQ(errorCount(), 0U);
}

/* The combined size of the selections is divided, when there is one. */
TEST_F(TiffcropPages, ASelectionIsDividedInPlaceOfTheImage)
{
    grid(2, 1);
    crop_.combined_width = 6;
    crop_.combined_length = 4;
    ASSERT_EQ(layOut(), 0);
    EXPECT_EQ(box(0), (Box{0, 2, 0, 3}));
    EXPECT_EQ(box(1), (Box{3, 5, 0, 3}));
}

/* A page of 4 by 2 pixels.  Portrait takes 3 pages across and 4 down, 12;
 * turned it takes 5 by 2, 10, which the automatic choice prefers.  A page of 2
 * by 4 pixels takes 10 upright and 12 turned. */
TEST_F(TiffcropPages, PagesAreUprightTurnedOrChosen)
{
    const struct
    {
        double width, length;
        unsigned int orient, cols, rows;
        Box last;
    } cases[] = {
        {0.5, 0.25, ORIENTATION_PORTRAIT, 3, 4, {8, 9, 6, 7}},
        {0.5, 0.25, ORIENTATION_NONE, 3, 4, {8, 9, 6, 7}},
        {0.5, 0.25, ORIENTATION_LANDSCAPE, 5, 2, {8, 9, 4, 7}},
        {0.5, 0.25, ORIENTATION_AUTO, 5, 2, {8, 9, 4, 7}},
        {0.25, 0.5, ORIENTATION_AUTO, 5, 2, {8, 9, 4, 7}},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.orient);
        paper(c.width, c.length, c.orient);
        ASSERT_EQ(layOut(), 0);
        EXPECT_EQ(page_.cols, c.cols);
        EXPECT_EQ(page_.rows, c.rows);
        ASSERT_EQ(page_.total_sections, c.cols * c.rows);
        EXPECT_EQ(box(static_cast<int>(c.cols * c.rows) - 1), c.last);
    }
}

TEST_F(TiffcropPages, SizesWhichDoNotFitAreRefused)
{
    grid(1, 1);
    image_.spp = 0;
    EXPECT_EQ(layOut(), -1);
    EXPECT_TRUE(reported("computeOutputPixelOffsets",
                         "Integer overflow detected while calculating row "
                         "size"));

    /* A row of 2^35 bytes. */
    grid(1, 1);
    image_ = gridImage(1U << 31, 8, 8, 16);
    EXPECT_EQ(layOut(), -1);
    EXPECT_TRUE(reported("computeOutputPixelOffsets",
                         "Section row size exceeds UINT32_MAX"));

    /* 8192 rows of 2^20 bytes. */
    grid(1, 1);
    image_ = gridImage(1U << 20, 1U << 13);
    EXPECT_EQ(layOut(), -1);
    EXPECT_TRUE(reported("computeOutputPixelOffsets",
                         "Section buffer size exceeds UINT32_MAX"));
}

} // namespace
