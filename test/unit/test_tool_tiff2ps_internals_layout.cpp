/*
 * In-process tests of the page layout of tiff2ps (tools/tiff2ps/layout.c): see
 * test_tool_tiff2ps_internals.cpp.  Each function is given stated values,
 * whose results are worked out here: 72 points are an inch, and -H, -W and -L
 * are in inches.  No overlap is equal to the size of a page, so every count of
 * pages is small.
 */

#include <array>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"

using namespace tiff2psinternals;
using tiff2pstool::rotate;
using tiff2pstool::scale;
using tiff2pstool::translate;

namespace
{

using Tiff2PsInternalsLayout = Tiff2psState;

/* The viewport of an image of 144 by 72 points. */
std::array<double, 2> viewport(double pageWidth, double pageHeight,
                               int rotation = 0)
{
    std::array<double, 2> view = {-1, -1};
    EXPECT_EQ(tiff2ps_get_viewport(pageWidth, pageHeight, 144, 72, view.data(),
                                   view.data() + 1, rotation),
              0);
    return view;
}

using Size = std::array<double, 2>;

TEST_F(Tiff2PsInternalsLayout, Viewport)
{
    /* The image, turned with it. */
    EXPECT_EQ(viewport(0, 0), (Size{144, 72}));
    EXPECT_EQ(viewport(0, 0, 180), (Size{144, 72}));
    EXPECT_EQ(viewport(0, 0, 90), (Size{72, 144}));
    EXPECT_EQ(viewport(0, 0, 270), (Size{72, 144}));
    /* The page of -w and -h. */
    EXPECT_EQ(viewport(3, 4, 90), (Size{216, 288}));
    /* The height of -H, unless -h is less. */
    tiff2ps_maxPageHeight = 2;
    EXPECT_EQ(viewport(0, 0), (Size{144, 144}));
    EXPECT_EQ(viewport(0, 1), (Size{144, 72}));
    EXPECT_EQ(viewport(0, 3), (Size{144, 144}));
    tiff2ps_maxPageHeight = 0;
    /* The width of -W, unless -w is less, which main() refuses. */
    tiff2ps_maxPageWidth = 2;
    EXPECT_EQ(viewport(0, 0), (Size{144, 72}));
    EXPECT_EQ(viewport(1, 0), (Size{72, 72}));
    EXPECT_EQ(viewport(3, 0), (Size{144, 72}));
}

/* The columns, rows and number of the pages of an image of @p width by
 * @p height points on a page of @p pageWidth by @p pageHeight inches. */
std::array<int, 3> pagesFor(double pageWidth, double pageHeight, double width,
                            double height, int rotation = 0)
{
    int across = -1;
    int down = -1;
    const int count = tiff2ps_get_subimage_count(
        pageWidth, pageHeight, width, height, &across, &down, rotation, 1.0);
    return {across, down, count};
}

using Count = std::array<int, 3>;

/* Each dimension is divided by the page less the overlap of 18 points, and
 * rounded up. */
TEST_F(Tiff2PsInternalsLayout, CountOfPages)
{
    EXPECT_EQ(pagesFor(1, 1, 144, 216), (Count{1, 1, 1}));
    tiff2ps_splitOverlap = 0.25;
    tiff2ps_maxPageHeight = 1;
    EXPECT_EQ(pagesFor(1, 0, 144, 216), (Count{3, 4, 12}));
    EXPECT_EQ(pagesFor(0, 0, 144, 216), (Count{1, 4, 4}));
    EXPECT_EQ(pagesFor(1, 0, 144, 50), (Count{3, 1, 3}));
    EXPECT_EQ(pagesFor(0, 0, 144, 50), (Count{1, 1, 1}));
    /* Turned, the width runs down the pages. */
    EXPECT_EQ(pagesFor(1, 0, 144, 216, 90), (Count{4, 3, 12}));
    EXPECT_EQ(pagesFor(1, 0, 50, 216, 270), (Count{4, 1, 4}));
    EXPECT_EQ(pagesFor(0, 0, 50, 216, 90), (Count{1, 1, 1}));
    tiff2ps_maxPageHeight = 0;
    tiff2ps_maxPageWidth = 1;
    EXPECT_EQ(pagesFor(0, 2, 144, 216), (Count{3, 2, 6}));
    EXPECT_EQ(pagesFor(0, 0, 50, 216), (Count{1, 1, 1}));
    EXPECT_EQ(pagesFor(0, 2, 50, 216), (Count{1, 2, 2}));
    EXPECT_EQ(pagesFor(0, 2, 144, 216, 90), (Count{4, 2, 8}));
    EXPECT_EQ(pagesFor(0, 2, 144, 50, 90), (Count{1, 2, 2}));
}

TEST_F(Tiff2PsInternalsLayout, CountsWhichAreRefused)
{
    int across = -1;
    int down = -1;
    EXPECT_EQ(tiff2ps_get_subimage_count(0, 0, 0.5, 72, &across, &down, 0, 1),
              0);
    EXPECT_EQ(tiff2ps_get_subimage_count(0, 0, 72, 0.5, &across, &down, 0, 1),
              0);
    EXPECT_TRUE(diagnostics_.errorsContain("Invalid image width or height"));
    /* 100,000 columns and as many rows are more than an int holds. */
    tiff2ps_maxPageHeight = 1;
    EXPECT_EQ(pagesFor(1, 0, 7200000, 7200000), (Count{100000, 100000, 0}));
    /* A rotation which main() refuses is one page. */
    EXPECT_EQ(pagesFor(1, 0, 144, 216, 45), (Count{1, 1, 1}));
}

std::string rotated(int rotation, double left, double bottom,
                    int expectedResult = 0)
{
    return writtenBy(
        [&](std::FILE *fd)
        {
            EXPECT_EQ(
                tiff2ps_psRotateImage(fd, rotation, 144, 72, left, bottom),
                expectedResult);
        });
}

TEST_F(Tiff2PsInternalsLayout, RotatedImage)
{
    EXPECT_TRUE(steps(rotated(0, 0, 0), {scale(144, 72)}));
    EXPECT_TRUE(steps(rotated(0, 10, 0), {translate(10, 0), scale(144, 72)}));
    EXPECT_TRUE(steps(rotated(90, 10, 20), {translate(10, 20), scale(72, 144),
                                            translate(1, 0), rotate(90)}));
    EXPECT_TRUE(steps(rotated(180, 0, 0),
                      {scale(144, 72), translate(1, 1), rotate(180)}));
    EXPECT_TRUE(steps(rotated(270, 0, 0),
                      {scale(72, 144), translate(0, 1), rotate(270)}));
}

/* An image of 144 by 72 points scaled by a half in an area of 200 by 300. */
std::string scaled(int rotation, bool centre, double left = 0,
                   double bottom = 0, int expectedResult = 0)
{
    return writtenBy(
        [&](std::FILE *fd)
        {
            EXPECT_EQ(tiff2ps_psScaleImage(fd, 0.5, rotation, centre ? 1 : 0,
                                           200, 300, 144, 72, left, bottom),
                      expectedResult);
        });
}

/* Centred, half of what is left over is on each side.  Otherwise the image is
 * at the top, unless an offset is given. */
TEST_F(Tiff2PsInternalsLayout, ScaledImage)
{
    EXPECT_TRUE(steps(scaled(0, false), {translate(0, 264), scale(72, 36)}));
    EXPECT_TRUE(
        steps(scaled(0, false, 10, 20), {translate(10, 20), scale(72, 36)}));
    EXPECT_TRUE(steps(scaled(90, false), {translate(0, 228), scale(36, 72),
                                          translate(1, 0), rotate(90)}));
    EXPECT_TRUE(steps(scaled(180, false), {translate(0, 264), scale(72, 36),
                                           translate(1, 1), rotate(180)}));
    EXPECT_TRUE(steps(scaled(270, false), {translate(0, 228), scale(36, 72),
                                           translate(0, 1), rotate(270)}));
    EXPECT_TRUE(steps(scaled(0, true), {translate(64, 132), scale(72, 36)}));
    EXPECT_TRUE(steps(scaled(90, true), {translate(82, 114), scale(36, 72),
                                         translate(1, 0), rotate(90)}));
    EXPECT_TRUE(steps(scaled(180, true), {translate(64, 132), scale(72, 36),
                                          translate(1, 1), rotate(180)}));
    EXPECT_TRUE(steps(scaled(270, true), {translate(82, 114), scale(36, 72),
                                          translate(0, 1), rotate(270)}));
}

/* A page size, its orientation and its bounding box. */
void expectPage(const std::string &text, const char *orientation, int width,
                int height)
{
    EXPECT_EQ(pstool::commentValues(text, "PageOrientation"),
              std::vector<std::string>{orientation})
        << text;
    EXPECT_EQ(pstool::commentValues(text, "PageBoundingBox"),
              std::vector<std::string>{"0 0 " + std::to_string(width) + ' ' +
                                       std::to_string(height)})
        << text;
    const auto sizes = tiff2pstool::pageSizes(text);
    ASSERT_EQ(sizes.size(), 1U) << text;
    EXPECT_NEAR(sizes[0][0], width, tiff2pstool::kPointTolerance);
    EXPECT_NEAR(sizes[0][1], height, tiff2pstool::kPointTolerance);
    EXPECT_NE(text.find("/PageSize 3"), std::string::npos) << text;
}

/* The page of an image of 144 by 72 points, in an area of @p reqwidth by
 * @p reqheight; @p page is the -w and -h in inches. */
std::string pageSize(int rotation, double page, double reqwidth = 144,
                     double reqheight = 72)
{
    return writtenBy(
        [&](std::FILE *fd)
        {
            EXPECT_EQ(tiff2ps_psPageSize(fd, rotation, page, page, reqwidth,
                                         reqheight, 144, 72),
                      0);
        });
}

TEST_F(Tiff2PsInternalsLayout, PageSizes)
{
    /* The image, turned with it. */
    expectPage(pageSize(0, 0), "Landscape", 144, 72);
    expectPage(pageSize(90, 0), "Portrait", 72, 144);
    /* The area, when -w or -h is given. */
    expectPage(pageSize(180, 1, 100, 200), "Portrait", 100, 200);
    expectPage(pageSize(270, 1, 200, 100), "Landscape", 200, 100);
    /* The split width and the image's height; turned, the image's width. */
    tiff2ps_maxPageWidth = 1;
    expectPage(pageSize(0, 0), "Portrait", 72, 72);
    expectPage(pageSize(90, 0), "Portrait", 72, 144);
    /* With -h as well, the other side is scaled to fit the area: by the
     * smaller of 144/72 and 144/72, then of 72/72 and 144/72. */
    expectPage(pageSize(0, 1, 144, 144), "Portrait", 72, 144);
    expectPage(pageSize(90, 1, 72, 144), "Portrait", 72, 144);
    /* The orientation of -P is written instead. */
    std::snprintf(tiff2ps_pageOrientation, sizeof(tiff2ps_pageOrientation),
                  "Landscape");
    expectPage(pageSize(0, 0), "Landscape", 72, 72);
    expectPage(pageSize(90, 0), "Landscape", 72, 144);
    tiff2ps_maxPageWidth = 0;
    expectPage(pageSize(90, 0), "Landscape", 72, 144);
    expectPage(pageSize(0, 1, 100, 200), "Landscape", 100, 200);
    expectPage(pageSize(90, 1, 100, 200), "Landscape", 100, 200);
}

/* main() refuses the angle; each function of the layout does too. */
TEST_F(Tiff2PsInternalsLayout, ARotationWhichIsNotAQuarterTurn)
{
    EXPECT_TRUE(steps(rotated(45, 0, 0, 1), {scale(144, 72)}));
    EXPECT_TRUE(steps(scaled(45, false, 0, 0, 1), {scale(72, 36)}));
    /* Centred, it is taken for none. */
    EXPECT_TRUE(steps(scaled(45, true), {translate(64, 132), scale(72, 36)}));
    EXPECT_EQ(writtenBy(
                  [](std::FILE *fd)
                  {
                      EXPECT_EQ(
                          tiff2ps_psPageSize(fd, 45, 0, 0, 144, 72, 144, 72),
                          1);
                  }),
              "");
    int rotation = 45;
    double factor = 1;
    EXPECT_EQ(writtenBy(
                  [&](std::FILE *fd)
                  {
                      EXPECT_EQ(tiff2ps_psStart(fd, 1, 0, &rotation, &factor, 0,
                                                0, 0, 0, 144, 72, 144, 72, 0,
                                                0),
                                1);
                  }),
              "");
    EXPECT_TRUE(diagnostics_.errorsContain("Invalid rotation 45"));
}

/* An image split by -H at an angle which main() refuses is one page, scaled
 * and neither moved nor turned. */
TEST_F(Tiff2PsInternalsLayout, ASplitImageAtAnotherAngle)
{
    const Image image = counted(4, 2);
    const toolinputs::MemoryInput input("in.tif", {image});
    ASSERT_NE(input.get(), nullptr);
    adopt(input.get(), image);
    tiff2ps_maxPageHeight = 1;
    int pages = 0;
    const std::string text = writtenBy(
        [&](std::FILE *fd)
        {
            EXPECT_EQ(tiff2ps_psMaskImage(fd, input.get(), 45, 0, &pages, 4, 2,
                                          0, 0, 0, 0, 144, 72, 1),
                      1);
        });
    EXPECT_EQ(pages, 1);
    EXPECT_TRUE(
        steps(text.substr(0, text.find("%ImageData:")), {scale(144, 72)}));
    EXPECT_TRUE(diagnostics_.errorsContain("Unsupported rotation angle 45"));
}

} // namespace
