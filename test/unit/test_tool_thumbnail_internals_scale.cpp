/*
 * In-process tests of scale.c of thumbnail: the bit counts, the contrast
 * curves, the tables of the filter windows, the writing of a row, the scaling
 * of a raster and the exit when a table cannot be allocated.  The expected
 * thumbnails are worked out in thumbnail_inputs.h, as for the command-line
 * tests.
 */

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "thumbnail_internals.h"
#include "tool_allocation_refusal.h"

using namespace thumbnailinternals;

namespace
{

class ThumbnailInternalsScale : public ThumbnailState
{
  protected:
    /* A grey map in which each level is its own grey. */
    static void identityMap()
    {
        for (int i = 0; i < 256; i++)
        {
            thumbnail_cmap[i] = static_cast<uint8_t>(i);
        }
    }

    /* The values of a window's three parts for every column. */
    struct Window
    {
        uint32_t offset;
        uint32_t width;
        uint8_t first;
        uint16_t middle;
        uint8_t last;
    };

    static void expectWindows(const std::vector<Window> &windows)
    {
        for (size_t x = 0; x < windows.size(); x++)
        {
            SCOPED_TRACE(x);
            EXPECT_EQ(thumbnail_rowoff[x], windows[x].offset);
            EXPECT_EQ(thumbnail_winwidth[x], windows[x].width);
            EXPECT_EQ(thumbnail_src0[x], windows[x].first);
            EXPECT_EQ(thumbnail_src1[x], windows[x].middle);
            EXPECT_EQ(thumbnail_src2[x], windows[x].last);
        }
    }

    /* The packed rows of @p pixels with the three guard bytes which
     * generateThumbnail() adds. */
    static Bytes raster(const Pixels &pixels, uint32_t width)
    {
        const Bytes packed = convertertool::packSamples(pixels, width, 1);
        Bytes bytes(packed.size() + 3);
        std::copy(packed.begin(), packed.end(), bytes.begin());
        return bytes;
    }
};

TEST_F(ThumbnailInternalsScale, TheBitTableCountsTheBits)
{
    thumbnail_setupBitsTables();
    for (int i = 0; i < 256; i++)
    {
        int count = 0;
        for (int bit = 0; bit < 8; bit++)
        {
            count += (i >> bit) & 1;
        }
        EXPECT_EQ(thumbnail_bits[i], count) << i;
    }
}

/* The entries below the percentage of the table fall on the curve, the rest
 * are 0 and the first is left as it was. */
TEST_F(ThumbnailInternalsScale, ExpFillFillsTheFirstPartOfATable)
{
    for (const uint32_t percent : {50U, 60U, 70U, 80U, 90U, 100U})
    {
        SCOPED_TRACE(percent);
        std::array<float, 256> pct;
        pct.fill(7.0F);
        thumbnail_expFill(pct.data(), percent, 256);
        const uint32_t end = percent * 256 / 100;
        EXPECT_EQ(pct[0], 7.0F);
        for (uint32_t i = 1; i < 256; i++)
        {
            const float expected =
                i < end ? static_cast<float>(1 - std::exp(i / 255.0) /
                                                     2.7182818284590452354)
                        : 0.0F;
            EXPECT_EQ(pct[i], expected) << i;
        }
    }
    /* no entry of the curve when the percentage gives none */
    std::array<float, 4> small = {7.0F, 7.0F, 7.0F, 7.0F};
    thumbnail_expFill(small.data(), 0, 4);
    EXPECT_EQ(small, (std::array<float, 4>{7.0F, 0.0F, 0.0F, 0.0F}));
}

TEST_F(ThumbnailInternalsScale, TheMapIsTheCurveOfEachContrast)
{
    const struct
    {
        Contrast contrast;
        Curve curve;
    } curves[] = {{LINEAR, Curve::linear}, {EXP50, Curve::exp50},
                  {EXP60, Curve::exp60},   {EXP70, Curve::exp70},
                  {EXP80, Curve::exp80},   {EXP90, Curve::exp90},
                  {EXP, Curve::exp}};
    for (const auto &each : curves)
    {
        for (const uint16_t photometric : {uint16_t{PHOTOMETRIC_MINISWHITE},
                                           uint16_t{PHOTOMETRIC_MINISBLACK}})
        {
            SCOPED_TRACE(static_cast<int>(each.contrast));
            SCOPED_TRACE(photometric);
            thumbnail_contrast = each.contrast;
            thumbnail_photometric = photometric;
            thumbnail_setupCmap();
            for (uint32_t level = 0; level < 256; level++)
            {
                EXPECT_EQ(thumbnail_cmap[level],
                          shade(each.curve,
                                photometric == PHOTOMETRIC_MINISWHITE, level))
                    << level;
            }
        }
    }
}

/* Any other photometric leaves the map as it was.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailInternalsScale, AnotherPhotometricLeavesTheMap)
{
    for (const uint16_t photometric :
         {uint16_t{PHOTOMETRIC_PALETTE}, uint16_t{PHOTOMETRIC_MASK},
          uint16_t{PHOTOMETRIC_RGB}})
    {
        SCOPED_TRACE(photometric);
        identityMap();
        thumbnail_photometric = photometric;
        thumbnail_setupCmap();
        for (int i = 0; i < 256; i++)
        {
            EXPECT_EQ(thumbnail_cmap[i], i);
        }
    }
}

TEST_F(ThumbnailInternalsScale, TablesAreForTheWindowsOfTheSourceRow)
{
    allocate(2, 1);
    thumbnail_setupStepTables(16);
    EXPECT_EQ(thumbnail_stepSrcWidth, 16U);
    EXPECT_EQ(thumbnail_stepDstWidth, 2U);
    expectWindows({{0, 8, 0xFF, 0, 0x00}, {1, 8, 0xFF, 0, 0x00}});

    /* windows of 3, 3 and 4 pixels, which start inside bytes */
    allocate(3, 1);
    thumbnail_setupStepTables(10);
    expectWindows(
        {{0, 3, 0xE0, 0, 0x00}, {0, 3, 0x1C, 0, 0x00}, {0, 4, 0x03, 0, 0xC0}});

    /* whole bytes in the middle of a window */
    allocate(1, 1);
    thumbnail_setupStepTables(40);
    expectWindows({{0, 40, 0xFF, 4, 0x00}});
    allocate(1, 1);
    thumbnail_setupStepTables(44);
    expectWindows({{0, 44, 0xFF, 4, 0xF0}});

    /* enlarging: the windows which hold no pixel sample the one they start
     * in */
    allocate(4, 1);
    thumbnail_setupStepTables(2);
    expectWindows({{0, 1, 0x80, 0, 0x00},
                   {0, 1, 0x80, 0, 0x00},
                   {0, 1, 0x40, 0, 0x00},
                   {0, 1, 0x40, 0, 0x00}});
}

TEST_F(ThumbnailInternalsScale, TablesAreMadeAgainOnlyForOtherWidths)
{
    allocate(2, 1);
    thumbnail_setupStepTables(16);
    thumbnail_src0[0] = 0x11;
    thumbnail_setupStepTables(16);
    EXPECT_EQ(thumbnail_src0[0], 0x11);
    thumbnail_setupStepTables(8);
    EXPECT_EQ(thumbnail_src0[0], 0xF0);
    EXPECT_EQ(thumbnail_stepSrcWidth, 8U);
    /* for another thumbnail width too; the tables are still long enough */
    thumbnail_src0[0] = 0x11;
    thumbnail_tnw = 1;
    thumbnail_setupStepTables(8);
    EXPECT_EQ(thumbnail_src0[0], 0xFF);
    EXPECT_EQ(thumbnail_stepDstWidth, 1U);
}

/* The level of a window is 255 times its set bits over its pixels, and the
 * row holds the map's grey for it. */
TEST_F(ThumbnailInternalsScale, ARowIsTheLevelOfEachWindow)
{
    allocate(2, 1);
    identityMap();
    thumbnail_setupStepTables(16);
    const Bytes first = {0xFF, 0x0F, 0};
    const Bytes second = {0x00, 0x0F, 0};
    const uint8_t *rows[2] = {first.data(), second.data()};
    Bytes row(2);
    thumbnail_setrow(row.data(), 1, rows);
    EXPECT_EQ(row, (Bytes{255, 127}));
    thumbnail_setrow(row.data(), 2, rows);
    EXPECT_EQ(row, (Bytes{127, 127}));
}

/* Windows of every width up to 200 pixels take every case of the unrolled
 * loop which counts their whole bytes. */
TEST_F(ThumbnailInternalsScale, ARowCountsTheBitsOfAWindowOfAnyWidth)
{
    for (uint32_t width = 1; width <= 200; width++)
    {
        SCOPED_TRACE(width);
        const Pixels pixels = scatter(width, 1);
        uint32_t set = 0;
        for (const uint32_t pixel : pixels)
        {
            set += pixel;
        }
        allocate(1, 1);
        identityMap();
        thumbnail_setupStepTables(width);
        const Bytes bytes = raster(pixels, width);
        const uint8_t *rows[1] = {bytes.data()};
        Bytes row(1);
        thumbnail_setrow(row.data(), 1, rows);
        EXPECT_EQ(row[0], 255 * set / width);
    }
}

TEST_F(ThumbnailInternalsScale, ARasterIsBoxFilteredToTheThumbnail)
{
    const struct
    {
        uint32_t width;
        uint32_t height;
        uint32_t tnw;
        uint32_t tnh;
    } cases[] = {{40, 10, 7, 3},
                 {100, 60, 100, 60},
                 {9, 3, 20, 8},
                 {16, 600, 4, 2},
                 {200, 200, 1, 1}};
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.width);
        SCOPED_TRACE(c.tnw);
        const Pixels pixels = scatter(c.width, c.height);
        allocate(c.tnw, c.tnh);
        thumbnail_photometric = PHOTOMETRIC_MINISWHITE;
        thumbnail_setupCmap();
        const Bytes bytes = raster(pixels, c.width);
        thumbnail_setupStepTables(c.width);
        thumbnail_setImage1(bytes.data(), c.width, c.height);
        EXPECT_EQ(thumbnailPixels(),
                  thumbnailOf(pixels, c.width, c.height, c.tnw, c.tnh));
    }
}

TEST_F(ThumbnailInternalsScale, SetImageMakesTheTablesAndScales)
{
    const Pixels pixels = scatter(30, 20);
    allocate(4, 5);
    thumbnail_photometric = PHOTOMETRIC_MINISWHITE;
    thumbnail_setupCmap();
    const Bytes bytes = raster(pixels, 30);
    EXPECT_EQ(thumbnail_setImage(bytes.data(), 30, 20), 1);
    EXPECT_EQ(thumbnail_stepSrcWidth, 30U);
    EXPECT_EQ(thumbnailPixels(), thumbnailOf(pixels, 30, 20, 4, 5));
}

TEST_F(ThumbnailInternalsScale, SetImageRefusesWidthsItCannotScale)
{
    tifftest::GlobalDiagnostics diagnostics;
    /* no raster is read before the refusal */
    thumbnail_tnw = 0;
    EXPECT_EQ(thumbnail_setImage(nullptr, 8, 8), 0);
    EXPECT_TRUE(diagnostics.errorsContain("Invalid thumbnail width"));
    thumbnail_tnw = 2;
    for (const uint32_t width : {0U, 2U * UINT16_MAX + 1, UINT32_MAX})
    {
        SCOPED_TRACE(width);
        diagnostics.errors().clear();
        const uint8_t none = 0;
        /* the widest window holds more than 65535 pixels, or none */
        EXPECT_EQ(thumbnail_setImage(&none, width, 1), 0);
        EXPECT_TRUE(
            diagnostics.errorsContain("Image width exceeds the scaling limit"));
    }
    EXPECT_EQ(thumbnail_stepSrcWidth, 0U);
}

TEST_F(ThumbnailInternalsScale, InitScaleAllocatesTheTablesAndBitCounts)
{
    thumbnail_tnw = 3;
    thumbnail_stepSrcWidth = 5;
    thumbnail_stepDstWidth = 6;
    thumbnail_initScale();
    EXPECT_NE(thumbnail_src0, nullptr);
    EXPECT_NE(thumbnail_src1, nullptr);
    EXPECT_NE(thumbnail_src2, nullptr);
    EXPECT_NE(thumbnail_rowoff, nullptr);
    EXPECT_NE(thumbnail_winwidth, nullptr);
    EXPECT_EQ(thumbnail_stepSrcWidth, 0U);
    EXPECT_EQ(thumbnail_stepDstWidth, 0U);
    EXPECT_EQ(thumbnail_bits[255], 8);
}

#if defined(GTEST_HAS_DEATH_TEST) && defined(TIFFTEST_CAN_REFUSE_ALLOCATION)

using ThumbnailInternalsDeathTest = ThumbnailState;

/* Each of the five tables which cannot be allocated ends the run.  The
 * library's _TIFFCheckMalloc() does not return NULL for a handle of NULL,
 * which it reads to report the failure, so a definition of the test's own
 * stands in for it. */
TEST_F(ThumbnailInternalsDeathTest, ATableWhichCannotBeAllocatedExits)
{
    thumbnail_tnw = 7;
    toolalloc::count(7);
    thumbnail_initScale();
    const int tables = toolalloc::counted();
    toolalloc::allowAll();
    freeBuffers();
    if (tables != 5)
    {
        GTEST_SKIP() << "_TIFFCheckMalloc() cannot be interposed here";
    }
    for (const int refused : {1, 2, 3, 4, 5})
    {
        EXPECT_EXIT(
            {
                thumbnail_tnw = 7;
                toolalloc::refuse(7, refused);
                std::fputs("calling\n", stderr);
                thumbnail_initScale();
                std::exit(3);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nthumbnail: Can't allocate space for scale tables")
            << refused;
    }
}

#endif

} // namespace
