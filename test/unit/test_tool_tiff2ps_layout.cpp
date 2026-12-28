/*
 * Tests of the page layout of tiff2ps (tools/tiff2ps.c) for one page: the
 * size of an image from its resolution, the page size and margins,
 * centring and rotation.  Sizes are read from the BoundingBox comment and
 * the placement from the translate, scale and rotate operators.  Images
 * split over pages are tested in test_tool_tiff2ps_pages.cpp.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using tiff2psinputs::greyAt;
using tiff2psinputs::tall;
using tiff2psinputs::wide;
using tiff2psinputs::withResolution;
using tiff2psinputs::withUnit;

/* The page of @p image converted with @p options, which must succeed, has
 * the BoundingBox @p box and the placement @p steps. */
testing::AssertionResult onePage(const toolinputs::Image &image,
                                 const std::vector<std::string> &options,
                                 const char *box,
                                 const std::vector<Step> &steps)
{
    Files files;
    const ToolResult result = tiff2ps(options, {files.write({image})});
    if (result.exitCode != 0)
    {
        return testing::AssertionFailure() << result.errors;
    }
    if (value(result.output, "BoundingBox") != box)
    {
        return testing::AssertionFailure()
               << "BoundingBox " << value(result.output, "BoundingBox")
               << ", expected " << box;
    }
    return placed(result.output, {steps});
}

/* A 144 by 72 image without resolution tags. */
toolinputs::Image bare()
{
    toolinputs::Image image;
    image.width = 144;
    image.length = 72;
    return image;
}

/* ------------------------------ resolution ---------------------------- */

TEST(Tiff2PsUnits, ResolutionSetsTheSizeInPoints)
{
    EXPECT_TRUE(onePage(wide(), {}, "0 0 144 72", {scale(144, 72)}));
    EXPECT_TRUE(
        onePage(greyAt(144, 72, 144), {}, "0 0 72 36", {scale(72, 36)}));
    EXPECT_TRUE(
        onePage(greyAt(144, 72, 36), {}, "0 0 288 144", {scale(288, 144)}));
    /* each direction has its own */
    EXPECT_TRUE(onePage(withResolution(bare(), 144, 1, 36, 1), {}, "0 0 72 144",
                        {scale(72, 144)}));
}

TEST(Tiff2PsUnits, CentimetresAreConverted)
{
    /* 144 pixels at 72 per cm are 2 cm, 56.69 points. */
    EXPECT_TRUE(onePage(withUnit(wide(), RESUNIT_CENTIMETER), {}, "0 0 57 29",
                        {scale(56.692913, 28.346457)}));
}

TEST(Tiff2PsUnits, NoUnitIsInches)
{
    EXPECT_TRUE(onePage(withUnit(greyAt(144, 72, 144), RESUNIT_NONE), {},
                        "0 0 72 36", {scale(72, 36)}));
}

TEST(Tiff2PsUnits, XAndYOverrideTheUnit)
{
    EXPECT_TRUE(
        onePage(wide(), {"-x"}, "0 0 57 29", {scale(56.692913, 28.346457)}));
    const toolinputs::Image centimetres = withUnit(wide(), RESUNIT_CENTIMETER);
    EXPECT_TRUE(onePage(centimetres, {"-y"}, "0 0 144 72", {scale(144, 72)}));
    EXPECT_TRUE(
        onePage(centimetres, {"-x", "-y"}, "0 0 144 72", {scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-y", "-x"}, "0 0 57 29",
                        {scale(56.692913, 28.346457)}));
}

TEST(Tiff2PsUnits, MissingOrZeroResolutionIs72PerInch)
{
    EXPECT_TRUE(onePage(bare(), {}, "0 0 144 72", {scale(144, 72)}));
    EXPECT_TRUE(onePage(withResolution(bare(), 0, 1, 0, 1), {}, "0 0 144 72",
                        {scale(144, 72)}));
    EXPECT_TRUE(onePage(withResolution(bare(), 0, 0, 0, 0), {}, "0 0 144 72",
                        {scale(144, 72)}));
}

/* A resolution of 1 or less is taken for no resolution; above 1 it counts,
 * however small. */
TEST(Tiff2PsUnits, ResolutionOfOneOrLessIsIgnored)
{
    EXPECT_TRUE(onePage(withResolution(bare(), 1, 1, 1, 1), {}, "0 0 144 72",
                        {scale(144, 72)}));
    EXPECT_TRUE(onePage(withResolution(bare(), 1, 2, 1, 2), {}, "0 0 144 72",
                        {scale(144, 72)}));
    EXPECT_TRUE(onePage(withResolution(bare(), 2, 1, 144, 1), {}, "0 0 5184 36",
                        {scale(5184, 36)}));
}

/* A resolution which is not given is 72 per unit of the file, so that with
 * centimetres, from the tag or from -x, the image is 2.54 times smaller than
 * the size which the manual promises for an image without resolution tags.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsUnits, MissingResolutionWithCentimetresShrinksTheImage)
{
    EXPECT_TRUE(onePage(withUnit(bare(), RESUNIT_CENTIMETER), {}, "0 0 57 29",
                        {scale(56.692913, 28.346457)}));
    EXPECT_TRUE(
        onePage(bare(), {"-x"}, "0 0 57 29", {scale(56.692913, 28.346457)}));
}

TEST(Tiff2PsUnits, ExtremeSizes)
{
    EXPECT_TRUE(onePage(greyAt(1, 1), {}, "0 0 1 1", {scale(1, 1)}));
    EXPECT_TRUE(onePage(greyAt(1, 72), {}, "0 0 1 72", {scale(1, 72)}));
    EXPECT_TRUE(onePage(greyAt(72, 1), {}, "0 0 72 1", {scale(72, 1)}));
    EXPECT_TRUE(
        onePage(greyAt(144, 72, 4294967295U), {}, "0 0 1 1", {scale(0, 0)}));
}

/* ------------------------------ page size ----------------------------- */

/* The image is placed at the top of the page. */
TEST(Tiff2PsPageSize, WAndHSetThePage)
{
    EXPECT_TRUE(onePage(wide(), {"-w", "3", "-h", "2"}, "0 0 216 144",
                        {translate(0, 72), scale(144, 72)}));
    /* The missing one is that of the image. */
    EXPECT_TRUE(onePage(wide(), {"-w", "1"}, "0 0 72 72",
                        {translate(0, 36), scale(72, 36)}));
    EXPECT_TRUE(onePage(wide(), {"-h", "0.5"}, "0 0 144 36",
                        {translate(0, 0), scale(72, 36)}));
}

/* An image is shrunk to fit the page, keeping its aspect, and never
 * enlarged. */
TEST(Tiff2PsPageSize, TheImageIsShrunkAndNotEnlarged)
{
    EXPECT_TRUE(onePage(wide(), {"-w", "1", "-h", "1"}, "0 0 72 72",
                        {translate(0, 36), scale(72, 36)}));
    EXPECT_TRUE(onePage(wide(), {"-w", "8", "-h", "4"}, "0 0 576 288",
                        {translate(0, 216), scale(144, 72)}));
}

TEST(Tiff2PsPageSize, ZeroWidthAndHeightAreAsNone)
{
    EXPECT_TRUE(onePage(wide(), {"-w", "0", "-h", "0"}, "0 0 144 72",
                        {scale(144, 72)}));
}

/* A negative height is taken, and gives an image of negative size on a page
 * of negative size.  A margin larger than the page does the same to the
 * image.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsPageSize, NegativeSizesAreNotRefused)
{
    EXPECT_TRUE(onePage(wide(), {"-h", "-1"}, "0 0 144 -72",
                        {translate(0, 0), scale(-144, -72)}));
    EXPECT_TRUE(onePage(wide(), {"-h", "1", "-b", "2"}, "0 0 144 72",
                        {translate(0, 144), scale(-144, -72)}));
}

/* ------------------------------- margins ------------------------------ */

/* With a page size the margins move the image and shrink it to the space
 * which is left. */
TEST(Tiff2PsMargins, MoveAndShrinkTheImageOnAPage)
{
    EXPECT_TRUE(onePage(wide(),
                        {"-w", "3", "-h", "2", "-l", "0.25", "-b", "0.25"},
                        "0 0 216 144", {translate(18, 18), scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-w", "3", "-h", "2", "-l", "1"},
                        "0 0 216 144", {translate(72, 72), scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-w", "2", "-h", "1", "-b", "0.5"},
                        "0 0 144 72", {translate(0, 36), scale(72, 36)}));
}

/* Without a page size the margins move the image out of the BoundingBox,
 * which does not change.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsMargins, MoveTheImageOutOfTheBoundingBox)
{
    EXPECT_TRUE(onePage(wide(), {"-l", "1"}, "0 0 144 72",
                        {translate(72, 0), scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-b", "1"}, "0 0 144 72",
                        {translate(0, 72), scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-l", "-0.5", "-b", "-0.5"}, "0 0 144 72",
                        {translate(-36, -36), scale(144, 72)}));
}

/* A margin which is huge in points is written as it is. */
TEST(Tiff2PsMargins, HugeMarginIsWrittenOut)
{
    Files files;
    const std::string output =
        outputOf(tiff2ps({"-l", "1e300"}, {files.write({wide()})}));
    const std::vector<pstool::Page> pages = pagesOf(output);
    ASSERT_EQ(pages.size(), 1U);
    const std::vector<Step> steps = stepsOf(setupOf(pages[0].body));
    ASSERT_EQ(steps.size(), 2U);
    ASSERT_EQ(steps[0].operands.size(), 2U);
    EXPECT_NEAR(steps[0].operands[0], 7.2e301, 1e290);
}

/* ------------------------------ centring ------------------------------ */

TEST(Tiff2PsCentre, CentresOnAPage)
{
    EXPECT_TRUE(onePage(wide(), {"-c", "-w", "3", "-h", "2"}, "0 0 216 144",
                        {translate(36, 36), scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-c", "-w", "1", "-h", "1"}, "0 0 72 72",
                        {translate(0, 18), scale(72, 36)}));
}

TEST(Tiff2PsCentre, HasNoEffectWithoutAPageSize)
{
    EXPECT_TRUE(onePage(wide(), {"-c"}, "0 0 144 72", {scale(144, 72)}));
}

/* -c leaves -l and -b out of the position, though the usage text says that
 * they add to it.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsCentre, IgnoresTheMargins)
{
    EXPECT_TRUE(onePage(
        wide(), {"-c", "-w", "3", "-h", "2", "-l", "0.25", "-b", "0.25"},
        "0 0 216 144", {translate(36, 36), scale(144, 72)}));
}

/* ------------------------------ rotation ------------------------------ */

TEST(Tiff2PsRotation, WithoutAPageSize)
{
    EXPECT_TRUE(onePage(wide(), {"-r", "0"}, "0 0 144 72", {scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "90"}, "0 0 72 144",
                        {scale(72, 144), translate(1, 0), rotate(90)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "180"}, "0 0 144 72",
                        {scale(144, 72), translate(1, 1), rotate(180)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "270"}, "0 0 72 144",
                        {scale(72, 144), translate(0, 1), rotate(270)}));
}

TEST(Tiff2PsRotation, WithMargins)
{
    EXPECT_TRUE(onePage(
        wide(), {"-r", "90", "-l", "1", "-b", "1"}, "0 0 72 144",
        {translate(72, 72), scale(72, 144), translate(1, 0), rotate(90)}));
}

TEST(Tiff2PsRotation, OnAPage)
{
    EXPECT_TRUE(onePage(
        wide(), {"-r", "90", "-w", "3", "-h", "2"}, "0 0 216 144",
        {translate(0, 0), scale(72, 144), translate(1, 0), rotate(90)}));
    EXPECT_TRUE(onePage(
        wide(), {"-r", "180", "-w", "3", "-h", "2"}, "0 0 216 144",
        {translate(0, 72), scale(144, 72), translate(1, 1), rotate(180)}));
    EXPECT_TRUE(onePage(
        wide(), {"-r", "270", "-w", "3", "-h", "2"}, "0 0 216 144",
        {translate(0, 0), scale(72, 144), translate(0, 1), rotate(270)}));
}

TEST(Tiff2PsRotation, OnAPageWithMargins)
{
    const std::vector<std::string> margins = {"-w", "3",   "-h", "3",
                                              "-b", "0.5", "-l", "0.25"};
    const auto with = [&margins](const char *angle)
    {
        std::vector<std::string> options(margins.size() + 2);
        options[0] = "-r";
        options[1] = angle;
        std::copy(margins.begin(), margins.end(), options.begin() + 2);
        return options;
    };
    EXPECT_TRUE(onePage(
        wide(), with("90"), "0 0 216 216",
        {translate(18, 36), scale(72, 144), translate(1, 0), rotate(90)}));
    EXPECT_TRUE(onePage(
        wide(), with("180"), "0 0 216 216",
        {translate(18, 36), scale(144, 72), translate(1, 1), rotate(180)}));
    EXPECT_TRUE(onePage(
        wide(), with("270"), "0 0 216 216",
        {translate(18, 36), scale(72, 144), translate(0, 1), rotate(270)}));
}

TEST(Tiff2PsRotation, CentredOnAPage)
{
    EXPECT_TRUE(onePage(
        wide(), {"-r", "90", "-c", "-w", "3", "-h", "2"}, "0 0 216 144",
        {translate(72, 0), scale(72, 144), translate(1, 0), rotate(90)}));
    EXPECT_TRUE(onePage(
        wide(), {"-r", "180", "-c", "-w", "3", "-h", "2"}, "0 0 216 144",
        {translate(36, 36), scale(144, 72), translate(1, 1), rotate(180)}));
    EXPECT_TRUE(onePage(
        wide(), {"-r", "270", "-c", "-w", "3", "-h", "2"}, "0 0 216 144",
        {translate(72, 0), scale(72, 144), translate(0, 1), rotate(270)}));
}

/* auto turns the image when its longer side and that of the page differ. */
TEST(Tiff2PsRotation, AutoTurnsTheImageToTheLongSideOfThePage)
{
    EXPECT_TRUE(onePage(
        wide(), {"-r", "auto", "-w", "1", "-h", "2"}, "0 0 72 144",
        {translate(0, 0), scale(72, 144), translate(1, 0), rotate(90)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "auto", "-w", "2", "-h", "1"},
                        "0 0 144 72", {translate(0, 0), scale(144, 72)}));
    EXPECT_TRUE(onePage(
        tall(), {"-r", "auto", "-w", "2", "-h", "1"}, "0 0 144 72",
        {translate(0, 0), scale(144, 72), translate(1, 0), rotate(90)}));
    /* The last of auto and an angle counts. */
    EXPECT_TRUE(onePage(wide(), {"-r", "90", "-r", "auto"}, "0 0 144 72",
                        {scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "auto", "-r", "90"}, "0 0 72 144",
                        {scale(72, 144), translate(1, 0), rotate(90)}));
}

TEST(Tiff2PsRotation, AutoWithoutAPageSizeDoesNothing)
{
    EXPECT_TRUE(
        onePage(tall(), {"-r", "auto"}, "0 0 72 144", {scale(72, 144)}));
}

TEST(Tiff2PsRotation, AutoShrinksToThePageAndMargins)
{
    EXPECT_TRUE(onePage(wide(), {"-r", "auto", "-w", "4", "-h", "2"},
                        "0 0 288 144", {translate(0, 72), scale(144, 72)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "auto", "-w", "1", "-h", "0.5"},
                        "0 0 72 36", {translate(0, 0), scale(72, 36)}));
    EXPECT_TRUE(onePage(wide(), {"-r", "auto", "-w", "2", "-h", "1", "-l", "1"},
                        "0 0 144 72", {translate(72, 36), scale(72, 36)}));
}

/* A square image is turned on any page which is not square, which gains no
 * room.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsRotation, AutoTurnsASquareImage)
{
    EXPECT_TRUE(onePage(
        greyAt(72, 72), {"-r", "auto", "-w", "2", "-h", "1"}, "0 0 144 72",
        {translate(0, 0), scale(72, 72), translate(1, 0), rotate(90)}));
    EXPECT_TRUE(onePage(
        greyAt(72, 72), {"-r", "auto", "-w", "1", "-h", "2"}, "0 0 72 144",
        {translate(0, 72), scale(72, 72), translate(1, 0), rotate(90)}));
}

} // namespace
