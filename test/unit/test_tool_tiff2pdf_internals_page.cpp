/*
 * In-process tests of the page composition of tiff2pdf
 * (tools/tiff2pdf/page.c): see test_tool_tiff2pdf_internals.cpp.
 */

#include <array>
#include <climits>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2pdf_internals.h"

using namespace t2ptest;

namespace
{

/* The parts of a matrix which the page content stream writes. */
using Matrix = std::array<float, 6>;

Matrix matrixOf(const T2P_BOX &box)
{
    return {box.mat[0], box.mat[1], box.mat[3],
            box.mat[4], box.mat[6], box.mat[7]};
}

T2P_BOX reversedBox()
{
    T2P_BOX box = {};
    box.x1 = 40.0f;
    box.y1 = 60.0f;
    box.x2 = 10.0f;
    box.y2 = 20.0f;
    return box;
}

/* The two helpers on a 30 by 40 box at (10, 20), given with its corners the
 * wrong way round. */
TEST(Tiff2PdfPage, OrientationMatrices)
{
    const Matrix expected[] = {
        {30, 0, 0, 40, 10, 20},   /* 0 */
        {30, 0, 0, 40, 10, 20},   /* 1: top left */
        {-30, 0, 0, 40, 40, 20},  /* 2: top right */
        {-30, 0, 0, -40, 40, 60}, /* 3: bottom right */
        {30, 0, 0, -40, 10, 60},  /* 4: bottom left */
        {0, -30, -40, 0, 50, 50}, /* 5: left top */
        {0, -30, 40, 0, 10, 50},  /* 6: right top */
        {0, 30, 40, 0, 10, 20},   /* 7: right bottom */
        {0, 30, -40, 0, 50, 20},  /* 8: left bottom */
        {30, 0, 0, 40, 10, 20},   /* 9: unknown */
    };
    for (uint16_t o = 0; o < 10; o++)
    {
        T2P_BOX box = reversedBox();
        t2p_compose_pdf_page_orient(&box, o);
        EXPECT_EQ(matrixOf(box), expected[o]) << o;
        EXPECT_EQ(box.x1, 10.0f) << o;
        EXPECT_EQ(box.x2, 40.0f) << o;
        EXPECT_EQ(box.y1, 20.0f) << o;
        EXPECT_EQ(box.y2, 60.0f) << o;
        EXPECT_EQ(box.mat[8], 1.0f) << o;
    }
}

TEST(Tiff2PdfPage, TransposedOrientationMatrices)
{
    const Matrix expected[] = {
        {0, -40, -30, 0, 40, 60}, /* 5 */
        {0, -40, 30, 0, 10, 60},  /* 6 */
        {0, 40, 30, 0, 10, 20},   /* 7 */
        {0, 40, -30, 0, 40, 20},  /* 8 */
    };
    for (uint16_t o = 5; o <= 8; o++)
    {
        T2P_BOX box = reversedBox();
        t2p_compose_pdf_page_orient_flip(&box, o);
        EXPECT_EQ(matrixOf(box), expected[o - 5]) << o;
    }
    T2P_BOX box = reversedBox();
    t2p_compose_pdf_page_orient_flip(&box, 1);
    EXPECT_EQ(matrixOf(box), (Matrix{30, 0, 0, 40, 10, 20}));
}

class Tiff2PdfCompose : public Tiff2PdfContext
{
  protected:
    void SetUp() override
    {
        Tiff2PdfContext::SetUp();
        ASSERT_NO_FATAL_FAILURE(allocatePages(1));
    }

    /* A 200 by 100 image at 100 dots per inch. */
    void image(uint16_t orientation = 1)
    {
        t2p_->tiff_width = 200;
        t2p_->tiff_length = 100;
        t2p_->tiff_xres = 100.0f;
        t2p_->tiff_yres = 100.0f;
        t2p_->tiff_resunit = RESUNIT_INCH;
        t2p_->tiff_orientation = orientation;
    }

    void expectPage(float mediaWidth, float mediaLength, float imageWidth,
                    float imageLength)
    {
        EXPECT_EQ(t2p_->pdf_mediabox.x1, 0.0f);
        EXPECT_EQ(t2p_->pdf_mediabox.y1, 0.0f);
        EXPECT_FLOAT_EQ(t2p_->pdf_mediabox.x2, mediaWidth);
        EXPECT_FLOAT_EQ(t2p_->pdf_mediabox.y2, mediaLength);
        EXPECT_FLOAT_EQ(t2p_->pdf_imagewidth, imageWidth);
        EXPECT_FLOAT_EQ(t2p_->pdf_imagelength, imageLength);
    }
};

TEST_F(Tiff2PdfCompose, OneImageInEveryOrientation)
{
    /* 144 by 72 points */
    const Matrix expected[] = {
        {144, 0, 0, 72, 0, 0},    /* 0 */
        {144, 0, 0, 72, 0, 0},    /* 1 */
        {-144, 0, 0, 72, 144, 0}, /* 2 */
        {-144, 0, 0, -72, 144, 72}, {144, 0, 0, -72, 0, 72},
        {0, -144, -72, 0, 72, 144}, {0, -144, 72, 0, 0, 144},
        {0, 144, 72, 0, 0, 0},      {0, 144, -72, 0, 72, 0},
    };
    for (uint16_t o = 0; o <= 8; o++)
    {
        image(o);
        t2p_compose_pdf_page(t2p_);
        /* orientations 5 to 8 transpose the page */
        if (o > 4)
        {
            expectPage(72, 144, 144, 72);
        }
        else
        {
            expectPage(144, 72, 144, 72);
        }
        EXPECT_EQ(matrixOf(t2p_->pdf_imagebox), expected[o]) << o;
    }
}

TEST_F(Tiff2PdfCompose, FixedPageSizeCentresTheImage)
{
    image();
    t2p_->pdf_overridepagesize = 1;
    t2p_compose_pdf_page(t2p_);
    expectPage(612, 792, 144, 72);
    EXPECT_EQ(matrixOf(t2p_->pdf_imagebox), (Matrix{144, 0, 0, 72, 234, 360}));
}

/* With a fixed page size and orientation 5 to 8, the media box is
 * transposed, but the image is centred for the page before that, so it is
 * off centre: here it spans x 234 to 306 and y 360 to 504 on a 792 by 612
 * page, whose centre is (396, 306).
 * See issue #1319. */
TEST_F(Tiff2PdfCompose, FixedPageSizeWithATransposingOrientation)
{
    image(6);
    t2p_->pdf_overridepagesize = 1;
    t2p_compose_pdf_page(t2p_);
    expectPage(792, 612, 144, 72);
    EXPECT_EQ(matrixOf(t2p_->pdf_imagebox), (Matrix{0, -144, 72, 0, 234, 504}));
}

/* Every orientation centres the image where orientation 1 would, then
 * turns it about its corner. */
TEST_F(Tiff2PdfCompose, FixedPageSizeInEveryOrientation)
{
    for (uint16_t o = 0; o <= 8; o++)
    {
        image(o);
        t2p_->pdf_overridepagesize = 0;
        t2p_compose_pdf_page(t2p_);
        Matrix expected = matrixOf(t2p_->pdf_imagebox);
        /* (612 - 144) / 2 and (792 - 72) / 2 */
        expected[4] += 234.0f;
        expected[5] += 360.0f;
        image(o);
        t2p_->pdf_overridepagesize = 1;
        t2p_compose_pdf_page(t2p_);
        expectPage(o > 4 ? 792.0f : 612.0f, o > 4 ? 612.0f : 792.0f, 144, 72);
        EXPECT_EQ(matrixOf(t2p_->pdf_imagebox), expected) << o;
    }
}

TEST_F(Tiff2PdfCompose, FillPageKeepsTheShape)
{
    image();
    t2p_->pdf_image_fillpage = 1;
    t2p_->pdf_overridepagesize = 1;
    t2p_compose_pdf_page(t2p_);
    /* the width limits */
    expectPage(612, 792, 612, 306);
    EXPECT_EQ(matrixOf(t2p_->pdf_imagebox), (Matrix{612, 0, 0, 306, 0, 243}));
    t2p_->tiff_width = 100;
    t2p_->tiff_length = 1000;
    t2p_compose_pdf_page(t2p_);
    /* the length limits */
    expectPage(612, 792, 79.2f, 792);
    t2p_->pdf_overridepagesize = 0;
    t2p_compose_pdf_page(t2p_);
    expectPage(79.2f, 792, 79.2f, 792);
}

TEST_F(Tiff2PdfCompose, ResolutionDefaultsAndOverrides)
{
    /* a missing resolution is replaced by the default 300 per inch */
    image();
    t2p_->tiff_xres = 0.0f;
    t2p_->tiff_yres = 0.0f;
    t2p_compose_pdf_page(t2p_);
    expectPage(48, 24, 48, 24);
    EXPECT_EQ(t2p_->pdf_xres, 300.0f);
    EXPECT_EQ(t2p_->pdf_yres, 300.0f);
    /* -r o uses the default even when the image has a resolution */
    image();
    t2p_->pdf_overrideres = 1;
    t2p_->pdf_defaultxres = 50.0f;
    t2p_->pdf_defaultyres = 200.0f;
    t2p_compose_pdf_page(t2p_);
    expectPage(288, 36, 288, 36);
}

TEST_F(Tiff2PdfCompose, EachResolutionUnit)
{
    /* The conversion of centimetres to inches is in t2p_read_tiff_data(),
     * so this function treats them alike. */
    for (const uint16_t unit :
         {uint16_t{RESUNIT_INCH}, uint16_t{RESUNIT_CENTIMETER}})
    {
        image();
        t2p_->tiff_resunit = unit;
        t2p_compose_pdf_page(t2p_);
        expectPage(144, 72, 144, 72);
    }
    /* Without a unit the resolution is used as points per point. */
    for (const uint16_t unit : {uint16_t{RESUNIT_NONE}, uint16_t{7}})
    {
        image();
        t2p_->tiff_resunit = unit;
        t2p_compose_pdf_page(t2p_);
        expectPage(2, 1, 2, 1);
    }
    /* No resolution takes the default, per inch or per centimetre. */
    image();
    t2p_->tiff_resunit = RESUNIT_CENTIMETER;
    t2p_->tiff_xres = 0.0f;
    t2p_->tiff_yres = 0.0f;
    t2p_compose_pdf_page(t2p_);
    expectPage(48, 24, 48, 24);
    /* With neither, the default of 300 makes a page under a point wide.
     * See issue #1319. */
    image();
    t2p_->tiff_resunit = RESUNIT_NONE;
    t2p_->tiff_xres = 0.0f;
    t2p_->tiff_yres = 0.0f;
    t2p_compose_pdf_page(t2p_);
    expectPage(2.0f / 3.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f / 3.0f);
}

/* A 100 by 60 image in 40 by 40 tiles at 72 per inch: three by two, the
 * right column 20 wide and the bottom row 20 high. */
class Tiff2PdfComposeTiles : public Tiff2PdfCompose
{
  protected:
    void SetUp() override
    {
        Tiff2PdfCompose::SetUp();
        ASSERT_NO_FATAL_FAILURE(allocateTiles(6));
    }

    void tiles(uint16_t orientation)
    {
        image(orientation);
        t2p_->tiff_width = 100;
        t2p_->tiff_length = 60;
        t2p_->tiff_xres = 72.0f;
        t2p_->tiff_yres = 72.0f;
        t2p_->tiff_tiles[0].tiles_tilewidth = 40;
        t2p_->tiff_tiles[0].tiles_tilelength = 40;
    }

    const T2P_BOX &box(size_t i)
    {
        return t2p_->tiff_tiles[0].tiles_tiles[i].tile_box;
    }
};

struct Point
{
    float x;
    float y;
};

/* Where the point (x, y) of a 100 by 60 image, x to the right and y
 * upwards, is shown with the given orientation: the transforms which
 * OneImageInEveryOrientation pins for a whole image. */
Point oriented(Point p, uint16_t orientation)
{
    const float w = 100.0f;
    const float h = 60.0f;
    switch (orientation)
    {
        case 2:
            return {w - p.x, p.y};
        case 3:
            return {w - p.x, h - p.y};
        case 4:
            return {p.x, h - p.y};
        case 5:
            return {h - p.y, w - p.x};
        case 6:
            return {p.y, w - p.x};
        case 7:
            return {p.y, p.x};
        case 8:
            return {h - p.y, p.x};
        default:
            return p;
    }
}

/* The matrix which takes the unit square to the part of the image tile @p i
 * shows. */
Matrix tileMatrix(size_t i, uint16_t orientation)
{
    const float left = 40.0f * static_cast<float>(i % 3);
    const float right = std::min(left + 40.0f, 100.0f);
    const size_t row = i / 3;
    const float top = 60.0f - 40.0f * static_cast<float>(row);
    const float bottom = std::max(top - 40.0f, 0.0f);
    const Point origin = oriented({left, bottom}, orientation);
    const Point across = oriented({right, bottom}, orientation);
    const Point up = oriented({left, top}, orientation);
    return {across.x - origin.x,
            across.y - origin.y,
            up.x - origin.x,
            up.y - origin.y,
            origin.x,
            origin.y};
}

TEST_F(Tiff2PdfComposeTiles, TileGridInEveryOrientation)
{
    for (uint16_t o = 0; o <= 8; o++)
    {
        tiles(o);
        t2p_compose_pdf_page(t2p_);
        const T2P_TILES &t = t2p_->tiff_tiles[0];
        EXPECT_EQ(t.tiles_tilecountx, 3u) << o;
        EXPECT_EQ(t.tiles_tilecounty, 2u) << o;
        EXPECT_EQ(t.tiles_edgetilewidth, 20u) << o;
        EXPECT_EQ(t.tiles_edgetilelength, 20u) << o;
        if (o > 4)
        {
            expectPage(60, 100, 100, 60);
        }
        else
        {
            expectPage(100, 60, 100, 60);
        }
        for (size_t i = 0; i < 6; i++)
        {
            EXPECT_EQ(matrixOf(box(i)), tileMatrix(i, o))
                << "orientation " << o << " tile " << i;
        }
    }
}

TEST_F(Tiff2PdfComposeTiles, ExactMultiplesHaveNoEdgeTiles)
{
    tiles(1);
    t2p_->tiff_width = 120;
    t2p_->tiff_length = 80;
    t2p_compose_pdf_page(t2p_);
    const T2P_TILES &t = t2p_->tiff_tiles[0];
    EXPECT_EQ(t.tiles_tilecountx, 3u);
    EXPECT_EQ(t.tiles_tilecounty, 2u);
    EXPECT_EQ(t.tiles_edgetilewidth, 0u);
    EXPECT_EQ(t.tiles_edgetilelength, 0u);
    EXPECT_EQ(matrixOf(box(5)), (Matrix{40, 0, 0, 40, 80, 0}));
}

/* A fixed page offsets the tiles of orientations 0 and 1 to the centre. */
TEST_F(Tiff2PdfComposeTiles, FixedPageSizeCentresTheTiles)
{
    tiles(1);
    t2p_->pdf_overridepagesize = 1;
    t2p_compose_pdf_page(t2p_);
    /* (612 - 100) / 2 = 256, (792 - 60) / 2 = 366 */
    EXPECT_EQ(matrixOf(box(0)), (Matrix{40, 0, 0, 40, 256, 386}));
    EXPECT_EQ(matrixOf(box(5)), (Matrix{20, 0, 0, 20, 336, 366}));
}

/* The other orientations subtract the offset before turning the tiles and
 * never add it back, so the tiles are at the corner of the page, not at the
 * centre as a single image would be.
 * See issue #1319. */
TEST_F(Tiff2PdfComposeTiles, FixedPageSizeLosesTheOffsetInOtherOrientations)
{
    for (uint16_t o = 2; o <= 8; o++)
    {
        tiles(o);
        t2p_->pdf_overridepagesize = 1;
        t2p_compose_pdf_page(t2p_);
        for (size_t i = 0; i < 6; i++)
        {
            EXPECT_EQ(matrixOf(box(i)), tileMatrix(i, o))
                << "orientation " << o << " tile " << i;
        }
    }
}

TEST_F(Tiff2PdfComposeTiles, SizesWhichWouldOverflowAreRefused)
{
    const struct
    {
        uint32_t width;
        uint32_t length;
        uint32_t tileWidth;
        uint32_t tileLength;
    } cases[] = {
        {100, 60, static_cast<uint32_t>(INT_MAX) + 1u, 40},
        {100, 60, 40, static_cast<uint32_t>(INT_MAX) + 1u},
        {static_cast<uint32_t>(INT_MAX) - 39u, 60, 40, 40},
        {100, static_cast<uint32_t>(INT_MAX) - 39u, 40, 40},
    };
    for (const auto &c : cases)
    {
        tiles(1);
        t2p_->t2p_error = T2P_ERR_OK;
        t2p_->tiff_width = c.width;
        t2p_->tiff_length = c.length;
        t2p_->tiff_tiles[0].tiles_tilewidth = c.tileWidth;
        t2p_->tiff_tiles[0].tiles_tilelength = c.tileLength;
        t2p_compose_pdf_page(t2p_);
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    }
    EXPECT_TRUE(diag_.errorsContain("Integer overflow"));
}

/* -------------------------------------------------------------------- */
/* Tile edges                                                            */

TEST(Tiff2PdfPage, TileEdges)
{
    T2P_TILES tiles = {};
    tiles.tiles_tilecount = 6;
    tiles.tiles_tilecountx = 3;
    tiles.tiles_edgetilewidth = 20;
    tiles.tiles_edgetilelength = 20;
    for (ttile_t i = 0; i < 6; i++)
    {
        EXPECT_EQ(t2p_tile_is_right_edge(tiles, i), i % 3 == 2 ? 1 : 0) << i;
        EXPECT_EQ(t2p_tile_is_bottom_edge(tiles, i), i >= 3 ? 1 : 0) << i;
    }
    tiles.tiles_edgetilewidth = 0;
    tiles.tiles_edgetilelength = 0;
    EXPECT_EQ(t2p_tile_is_right_edge(tiles, 2), 0);
    EXPECT_EQ(t2p_tile_is_bottom_edge(tiles, 5), 0);
}

} // namespace
