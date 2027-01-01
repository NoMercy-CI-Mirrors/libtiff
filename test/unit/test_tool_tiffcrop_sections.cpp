/*
 * Black-box tests of the output pages of tiffcrop: sections by columns and
 * rows (-S), pages of a paper size (-P) in each orientation (-O), their
 * margins (-J, -K), the output resolutions (-H, -V) and the units of all of
 * these.  The expected images are made from the input with tool_samples.h,
 * from rectangles written out here or from a grid of pieces of a stated size.
 *
 * No section holds more than 100 by 100 pixels and no run writes more than
 * 32 images, the most the tool allows, from inputs of at most 60 by 40
 * pixels, or of 10 by 330.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::patterned;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::ExportDir;
using tiffcroptool::exportModes;
using tiffcroptool::Files;
using tiffcroptool::imagesOf;
using tiffcroptool::realTag;
using tiffcroptool::said;
using tiffcroptool::sizes;
using tiffcroptool::tiffcrop;
using tifftest::fileExists;
using toolsamples::Raster;

namespace
{

/* The pieces of @p image, each @p width by @p length and less at the right
 * and at the bottom, row by row. */
std::vector<Raster> gridOf(const Raster &image, uint32_t width, uint32_t length)
{
    const size_t across = (size_t{image.width} + width - 1) / width;
    const size_t down = (size_t{image.length} + length - 1) / length;
    std::vector<Raster> pieces(across * down);
    for (size_t i = 0; i < pieces.size(); i++)
    {
        const auto left = static_cast<uint32_t>((i % across) * width);
        const auto top = static_cast<uint32_t>((i / across) * length);
        pieces[i] = toolsamples::crop(image, left, top,
                                      (std::min)(width, image.width - left),
                                      (std::min)(length, image.length - top));
    }
    return pieces;
}

/* The message about a number of sections which tiffcrop changed. */
std::string changed(const char *what, uint32_t from, uint32_t to)
{
    return said("computeOutputPixelOffsets",
                std::string("Number of user input section ") + what + " (" +
                    std::to_string(from) + ") was changed to (" +
                    std::to_string(to) + ")");
}

std::string refusedPages(const std::string &text)
{
    return said("computeOutputPixelOffsets", text) +
           said("main", "Unable to compute output section data");
}

const char *const tooManySections =
    "Rows and Columns exceed maximum sections\nIncrease resolution or reduce "
    "sections";

/* A page which holds no pixel stops the tool. */
std::string noPixels()
{
    return said("computeOutputPixelOffsets",
                "Integer overflow when calculating the number of pages");
}

class TiffcropSections : public testing::Test
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");

    /* A file of an image of @p width by @p length at @p xres by @p yres to
     * @p unit. */
    std::string input(uint32_t width, uint32_t length, uint32_t xres = 10,
                      uint32_t yres = 10, uint16_t unit = RESUNIT_INCH,
                      uint16_t samples = 1)
    {
        return files.image(patterned(width, length, samples),
                           resolved({}, xres, yres, unit), "in.tif");
    }

    /* The sizes of the images which @p options make of @p in. */
    std::string pages(const std::vector<std::string> &options,
                      const std::string &in)
    {
        (void)converted(options, in, out);
        return sizes(out);
    }
};

/* ------------------------------ -S ------------------------------ */

/* Each section but the last of a row or column is the image divided by the
 * number, rounded up.  The documentation says equal sections; it does not say
 * where the remainder goes. */
TEST_F(TiffcropSections, ColumnsAndRowsCutTheImageInSections)
{
    for (const uint16_t samples : {uint16_t{1}, uint16_t{3}})
    {
        const Raster image = patterned(11, 7, samples);
        const std::string in = input(11, 7, 10, 10, RESUNIT_INCH, samples);
        EXPECT_EQ(converted({"-S", "3:2"}, in, out), "");
        EXPECT_EQ(imagesOf(out), gridOf(image, 4, 4)) << samples;
        EXPECT_EQ(converted({"-S", "2:2"}, in, out), "");
        EXPECT_EQ(imagesOf(out), gridOf(image, 6, 4)) << samples;
        EXPECT_EQ(converted({"-S", "1"}, in, out), "");
        EXPECT_EQ(imagesOf(out), std::vector<Raster>{image}) << samples;
        EXPECT_EQ(converted({"-S", "11:1"}, in, out), "");
        EXPECT_EQ(imagesOf(out), gridOf(image, 1, 7)) << samples;
    }
}

/* A number of sections which does not come out is changed, with a message;
 * one section of one pixel is the image. */
TEST_F(TiffcropSections, MoreSectionsThanPixels)
{
    const std::string tiny = input(3, 2);
    EXPECT_EQ(converted({"-S", "8:4"}, tiny, out),
              changed("rows down", 4, 2) + changed("cols across", 8, 3));
    EXPECT_EQ(imagesOf(out), gridOf(patterned(3, 2), 1, 1));
    const std::string one = input(1, 1);
    EXPECT_EQ(converted({"-S", "1:1"}, one, out), "");
    EXPECT_EQ(imagesOf(out), std::vector<Raster>{patterned(1, 1)});
    EXPECT_EQ(converted({"-S", "32:1"}, input(10, 2), out),
              changed("cols across", 32, 10));
    EXPECT_EQ(imagesOf(out), gridOf(patterned(10, 2), 1, 2));
}

/* The orientation, which the documentation says only -P uses, turns the size
 * of the sections of -S too.
 * See issue #1324. */
TEST_F(TiffcropSections, OrientationTurnsTheSectionsOfColumnsAndRows)
{
    const std::string in = input(10, 7);
    EXPECT_EQ(converted({"-S", "2:1", "-O", "landscape"}, in, out),
              changed("rows down", 1, 2));
    EXPECT_EQ(imagesOf(out), gridOf(patterned(10, 7), 7, 5));
    EXPECT_EQ(converted({"-S", "2:1", "-O", "portrait"}, in, out), "");
    EXPECT_EQ(imagesOf(out), gridOf(patterned(10, 7), 5, 7));
}

/* -S takes the place of a page size, which is not used and not refused.
 * See issue #1324. */
TEST_F(TiffcropSections, ColumnsAndRowsTakeThePlaceOfAPageSize)
{
    const std::string in = input(20, 14);
    EXPECT_EQ(pages({"-P", "1x1"}, in), "10x10 10x10 10x4 10x4");
    EXPECT_EQ(pages({"-S", "2:1", "-P", "1x1"}, in), "10x14 10x14");
}

/* Output margins with columns and rows are reported and then ignored, though
 * the documentation gives -J and -K for the sections of -S.
 * See issue #1324. */
TEST_F(TiffcropSections, MarginsOfColumnsAndRowsAreReported)
{
    EXPECT_EQ(converted({"-S", "2", "-J", "1"}, input(60, 40), out),
              said("computeOutputPixelOffsets",
                   "Output margins cannot be specified with rows and "
                   "columns"));
    EXPECT_EQ(sizes(out), "30x20 30x20 30x20 30x20");
}

/* The sections of an image are images of one file, in the export modes which
 * number their files too: -e separate does not separate sections.
 * See issue #1324. */
TEST_F(TiffcropSections, ExportModesKeepTheSectionsInOneFile)
{
    const std::string in = input(10, 7);
    const std::vector<Raster> quarters = gridOf(patterned(10, 7), 5, 4);
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        converted({"-S", "2", "-e", mode}, in, dir.path("out.tif"));
        const char *name = mode == "combined" ? "out.tif" : "out-001.tif";
        EXPECT_EQ(dir.names(), name);
        EXPECT_EQ(imagesOf(dir.path(name)), quarters);
    }
}

/* ------------------------------ -P ------------------------------ */

/* Pages of the given size in inches, times the resolutions of the image. */
TEST_F(TiffcropSections, PageSizeInPixels)
{
    const Raster image = patterned(60, 40);
    const std::string in = input(60, 40);
    EXPECT_EQ(converted({"-P", "3x2"}, in, out), "");
    EXPECT_EQ(imagesOf(out), gridOf(image, 30, 20));
    EXPECT_EQ(pages({"-P", "3x2"}, input(60, 40, 10, 20)), "30x40 30x40");
    /* A page at least as large as the image is one section of it, also past
     * 2^32 pixels. */
    for (const char *size : {"100x100", "1e30x1e30"})
    {
        (void)converted({"-P", size}, in, out);
        EXPECT_EQ(imagesOf(out), std::vector<Raster>{image}) << size;
    }
}

/* A page is measured in pixels with the image's resolution as it is, whatever
 * the unit of the resolution or of -U: pages given in inches are taken as
 * pages in centimetres where the image has centimetres, and a size given with
 * -U cm as one in inches.
 * See issue #1324. */
TEST_F(TiffcropSections, PageSizeIsNotConvertedBetweenUnits)
{
    const std::string inches = input(60, 40);
    const std::string metric = input(60, 40, 10, 10, RESUNIT_CENTIMETER);
    for (const std::string &in : {inches, metric})
    {
        for (const char *unit : {"px", "in", "cm"})
        {
            EXPECT_EQ(pages({"-U", unit, "-P", "3x2"}, in),
                      "30x20 30x20 30x20 30x20")
                << unit;
        }
    }
    /* A paper name, too: a10 is 1.024 by 1.457 in, 10 by 14 pixels at 10 to
     * the unit. */
    (void)converted({"-U", "cm", "-P", "a10"}, metric, out);
    EXPECT_EQ(imagesOf(out), gridOf(patterned(60, 40), 10, 14));
}

/* A page too small for a pixel stops the tool with a message about a number,
 * and more than 32 sections are refused: 33 rows of 10 are, 32 are not.
 * See issue #1324. */
TEST_F(TiffcropSections, TooSmallAPageAndTooManySections)
{
    const std::string in = input(60, 40);
    for (const char *size : {"0.01x1", "1x0.01"})
    {
        EXPECT_TRUE(tifftest::ranExactly(tiffcrop({"-P", size}, {in, out}), 1,
                                         "", noPixels()))
            << size;
    }
    for (const char *size : {"0.2x1", "0.1x4", "0.5x0.5"})
    {
        EXPECT_TRUE(tifftest::ranExactly(tiffcrop({"-P", size}, {in, out}), 1,
                                         "", refusedPages(tooManySections)))
            << size;
    }
    EXPECT_FALSE(fileExists(out));
    (void)converted({"-P", "1x1"}, input(10, 320), out);
    EXPECT_EQ(tiffcroptool::images(out), 32U);
    (void)std::remove(out.c_str());
    EXPECT_TRUE(
        tifftest::ranExactly(tiffcrop({"-P", "1x1"}, {input(10, 330), out}), 1,
                             "", refusedPages(tooManySections)));
    EXPECT_FALSE(fileExists(out));
}

/* A page size needs a resolution of the image or of -H and -V. */
TEST_F(TiffcropSections, PageSizeNeedsAResolution)
{
    const Raster image = patterned(20, 14);
    const std::string bare = files.image(image, {}, "bare.tif");
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-P", "1x1"}, {bare, out}), 1, "",
        refusedPages("Invalid horizontal or vertical resolution specified or "
                     "read from input image")));
    (void)converted({"-P", "1x1", "-H", "10", "-V", "10"}, bare, out);
    EXPECT_EQ(imagesOf(out), gridOf(image, 10, 10));
}

/* ------------------------------ -O ------------------------------ */

/* A page of 8 by 4 inches, turned, is 4 by 8. */
TEST_F(TiffcropSections, Orientation)
{
    const Raster image = patterned(60, 40);
    const std::string in = input(60, 40);
    (void)converted({"-P", "8x4", "-O", "portrait"}, in, out);
    EXPECT_EQ(imagesOf(out), std::vector<Raster>{image});
    (void)converted({"-P", "8x4", "-O", "landscape"}, in, out);
    EXPECT_EQ(imagesOf(out), gridOf(image, 40, 40));
    /* Auto takes the way with the fewer pages, and the turned page when the
     * two take the same number, which the documentation does not say. */
    (void)converted({"-P", "8x4", "-O", "auto"}, in, out);
    EXPECT_EQ(imagesOf(out), std::vector<Raster>{image});
    (void)converted({"-P", "1x1", "-O", "auto"}, input(30, 20), out);
    EXPECT_EQ(imagesOf(out), gridOf(patterned(30, 20), 10, 10));
}

/* A page wider than the image is cut to it before it is turned, so that the
 * turned page is not the page given turned: 2 by 1 inches turned on an image
 * of 15 by 20 pixels should be 10 by 20.
 * See issue #1324. */
TEST_F(TiffcropSections, LandscapeIsCutToTheImageBeforeItIsTurned)
{
    const std::string in = input(15, 20);
    EXPECT_EQ(pages({"-P", "2x1"}, in), "15x10 15x10");
    EXPECT_EQ(pages({"-P", "2x1", "-O", "landscape"}, in),
              "10x15 5x15 10x5 5x5");
}

/* ---------------------------- -J -K ---------------------------- */

/* A margin is taken from both sides of a page, in the unit of the image. */
TEST_F(TiffcropSections, MarginsOfAPage)
{
    const std::string in = input(60, 40);
    /* A page of 30 by 20 pixels less a margin of 2 on each side. */
    (void)converted({"-P", "3x2", "-J", "0.2"}, in, out);
    EXPECT_EQ(imagesOf(out), gridOf(patterned(60, 40), 26, 20));
    (void)converted({"-P", "3x2", "-K", "0.5"}, in, out);
    EXPECT_EQ(imagesOf(out), gridOf(patterned(60, 40), 30, 10));
    const std::string metric = input(60, 40, 10, 10, RESUNIT_CENTIMETER);
    EXPECT_EQ(pages({"-U", "cm", "-P", "3x2", "-J", "0.2"}, metric),
              "26x20 26x20 8x20 26x20 26x20 8x20");
}

/* With the ResolutionUnit of no unit a margin is pixels. */
TEST_F(TiffcropSections, MarginsOfAPageOfAnImageWithoutUnit)
{
    const std::string in = input(60, 40, 10, 10, RESUNIT_NONE);
    EXPECT_EQ(pages({"-P", "3x2", "-J", "2"}, in),
              "26x20 26x20 8x20 26x20 26x20 8x20");
}

/* A margin is converted between inches and centimetres the wrong way: in
 * inches on an image in centimetres it is divided by 2.54 instead of being
 * multiplied, and the other way round.
 * See issue #1324. */
TEST_F(TiffcropSections, MarginUnitsAreInverted)
{
    const std::string metric = input(60, 40, 10, 10, RESUNIT_CENTIMETER);
    /* 0.2 in is 5.08 pixels at 10 to the centimetre; 0.79 is taken as 0. */
    EXPECT_EQ(pages({"-U", "in", "-P", "3x2", "-J", "0.2"}, metric),
              "30x20 30x20 30x20 30x20");
    const std::string inches = input(60, 40);
    /* 1 cm is 3.94 pixels at 10 to the inch; 25 a side leave no width. */
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-U", "cm", "-P", "3x2", "-J", "1"}, {inches, out}), 1, "",
        refusedPages("Combined left and right margins exceed page width")));
}

/* Margins with -U px, and without -U, are multiplied by the resolution as
 * inches are.
 * See issue #1324. */
TEST_F(TiffcropSections, MarginsInPixelsAreTakenAsInches)
{
    const std::string in = input(60, 40);
    for (const char *unit : {"px", "in"})
    {
        EXPECT_EQ(pages({"-U", unit, "-P", "3x2", "-J", "1"}, in),
                  "10x20 10x20 10x20 10x20 10x20 10x20 10x20 10x20 10x20 10x20 "
                  "10x20 10x20")
            << unit;
    }
}

/* Margins which meet on a page stop the tool with a message about a number,
 * and margins which cross are refused.
 * See issue #1324. */
TEST_F(TiffcropSections, MarginsWhichMeetOrCross)
{
    const std::string in = input(60, 40);
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-P", "3x2", "-J", "1.5"}, {in, out}), 1, "", noPixels()));
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-P", "3x2", "-J", "1.6"}, {in, out}), 1, "",
        refusedPages("Combined left and right margins exceed page width")));
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-P", "3x2", "-K", "1.1"}, {in, out}), 1, "",
        refusedPages("Combined top and bottom margins exceed page length")));
    /* A margin past 2^32 pixels is refused in the same way. */
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-P", "3x2", "-J", "1e30"}, {in, out}), 1, "",
        refusedPages("Combined left and right margins exceed page width")));
    EXPECT_FALSE(fileExists(out));
}

/* Without a page size the margin is multiplied by the resolution twice: a
 * margin of 0.1 in at 10 to the inch takes 20 pixels from the width, and one
 * of 1 in takes more than there are.
 * See issue #1324. */
TEST_F(TiffcropSections, MarginWithoutAPageSizeIsScaledTwice)
{
    const std::string in = input(60, 40);
    EXPECT_EQ(pages({"-J", "0.1"}, in), "40x40 20x40");
    EXPECT_EQ(pages({"-K", "0.1"}, in), "60x20 60x20");
    (void)std::remove(out.c_str());
    /* 0.3 times 10 is 3 in double and just under 3 in extended precision, so
     * that the margin of -K is 3 or 2 pixels, 30 or 20 from each side of 40
     * rows: no row is left either way. */
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-J", "1"},
          std::vector<std::string>{"-J", "0.2", "-K", "0.3"}})
    {
        EXPECT_TRUE(tifftest::ranExactly(tiffcrop(options, {in, out}), 1, "",
                                         noPixels()))
            << options[1];
    }
    EXPECT_FALSE(fileExists(out));
}

/* ---------------------------- -H -V ---------------------------- */

/* The output resolutions are used for the pages too: at 5 to the inch a page
 * of an inch is 5 pixels, so that there are more than 32. */
TEST_F(TiffcropSections, OutputResolutionSetsThePageSize)
{
    const std::string in = input(60, 40);
    (void)converted({"-P", "3x2", "-H", "20", "-V", "20"}, in, out);
    EXPECT_EQ(imagesOf(out), std::vector<Raster>{patterned(60, 40)});
    EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 20.0F);
    (void)std::remove(out.c_str());
    EXPECT_TRUE(
        tifftest::ranExactly(tiffcrop({"-P", "1x1", "-H", "5"}, {in, out}), 1,
                             "", refusedPages(tooManySections)));
}

/* A resolution of 1 or less is not used; one above it is.
 * See issue #1324. */
TEST_F(TiffcropSections, ResolutionOfOneOrLessIsIgnored)
{
    const std::string in = input(6, 4);
    for (const char *value : {"1", "0.5", "0"})
    {
        (void)converted({"-H", value, "-V", "5"}, in, out);
        EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 10.0F) << value;
        EXPECT_EQ(realTag(out, TIFFTAG_YRESOLUTION), 5.0F) << value;
    }
    (void)converted({"-H", "1.5"}, in, out);
    EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 1.5F);
}

/* -U does not convert an output resolution, which keeps the input's unit.
 * See issue #1324. */
TEST_F(TiffcropSections, OutputResolutionIsNotConvertedByUnit)
{
    const std::string in = input(6, 4);
    (void)converted({"-U", "cm", "-H", "5"}, in, out);
    EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 5.0F);
    EXPECT_EQ(convertertool::tag16(out, TIFFTAG_RESOLUTIONUNIT), RESUNIT_INCH);
}

} // namespace
