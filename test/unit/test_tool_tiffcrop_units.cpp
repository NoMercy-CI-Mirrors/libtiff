/*
 * Black-box tests of the units (-U) of the lengths of a selection against the
 * resolution unit of the input, for margins (-m), width and length (-X, -Y)
 * and regions (-z).  The units of the output pages are in
 * test_tool_tiffcrop_sections.cpp.  The expected images are made from the
 * input with tool_samples.h, from rectangles written out here.
 *
 * The inputs are 11 by 7 pixels, whose values are all different, with a
 * resolution which differs in x and y so that a mistake of axis would show.
 * Every length in inches or centimetres used is at least 0.05 of a pixel
 * from a whole number, so that it is cut to the same number of pixels in any
 * floating-point precision.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using toolsamples::crop;
using toolsamples::Raster;

namespace
{

class TiffcropUnits : public testing::Test
{
  protected:
    Files files;
    const Raster image = grid(11, 7);
    const std::string out = files.other("out.tif");

    /* What -U @p unit and @p options make of the input held as @p layout. */
    Raster selected(const toolsamples::Layout &layout, const char *unit,
                    const std::vector<std::string> &options)
    {
        const std::string in = files.image(image, layout, "in.tif");
        std::vector<std::string> all = {"-U", unit};
        all.insert(all.end(), options.begin(), options.end());
        converted(all, in, out);
        return rasterOf(out);
    }
};

/* At 20 pixels to the inch across and 10 down: */
TEST_F(TiffcropUnits, InchesAndCentimetresOfAnImageInInches)
{
    const toolsamples::Layout inches = resolved({}, 20, 10, RESUNIT_INCH);
    /* 3.6 and 2.7 pixels. */
    EXPECT_EQ(selected(inches, "in", {"-X", "0.18"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected(inches, "in", {"-Y", "0.27"}), crop(image, 0, 0, 11, 2));
    /* Top 1.5, left 2.4, bottom 2.5 and right 4.2 pixels. */
    EXPECT_EQ(selected(inches, "in", {"-m", "0.15,0.12,0.25,0.21"}),
              crop(image, 2, 1, 5, 4));
    /* Corners at 2.4, 2.7, 9.6 and 5.6 pixels, counted from 1. */
    EXPECT_EQ(selected(inches, "in", {"-z", "0.12,0.27,0.48,0.56"}),
              crop(image, 1, 1, 8, 4));
    /* 7.87 pixels to the centimetre across and 3.94 down: 3.9 and 2.8. */
    EXPECT_EQ(selected(inches, "cm", {"-X", "0.5"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected(inches, "cm", {"-Y", "0.7"}), crop(image, 0, 0, 11, 2));
    /* 1.2, 1.6, 1.8 and 4.7 pixels. */
    EXPECT_EQ(selected(inches, "cm", {"-m", "0.3,0.2,0.45,0.6"}),
              crop(image, 1, 1, 6, 5));
    /* 1.6, 1.8, 9.4 and 5.9 pixels. */
    EXPECT_EQ(selected(inches, "cm", {"-z", "0.2,0.45,1.2,1.5"}),
              crop(image, 0, 0, 9, 5));
    /* Pixels are taken as they are, whatever the resolution. */
    EXPECT_EQ(selected(inches, "px", {"-X", "5"}), crop(image, 0, 0, 5, 7));
}

/* At 8 pixels to the centimetre across and 4 down: */
TEST_F(TiffcropUnits, InchesAndCentimetresOfAnImageInCentimetres)
{
    const toolsamples::Layout metric = resolved({}, 8, 4, RESUNIT_CENTIMETER);
    /* 3.6 and 2.8 pixels. */
    EXPECT_EQ(selected(metric, "cm", {"-X", "0.45"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected(metric, "cm", {"-Y", "0.7"}), crop(image, 0, 0, 11, 2));
    /* 20.32 pixels to the inch across and 10.16 down: 3.7 and 2.7. */
    EXPECT_EQ(selected(metric, "in", {"-X", "0.18"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected(metric, "in", {"-Y", "0.27"}), crop(image, 0, 0, 11, 2));
    /* 1.5, 2.4, 2.5 and 4.3 pixels. */
    EXPECT_EQ(selected(metric, "in", {"-m", "0.15,0.12,0.25,0.21"}),
              crop(image, 2, 1, 5, 4));
    /* -U px is the default. */
    EXPECT_EQ(selected(metric, "px", {"-X", "5"}), crop(image, 0, 0, 5, 7));
}

/* A ResolutionUnit which is not written is inches. */
TEST_F(TiffcropUnits, AbsentResolutionUnitIsInches)
{
    toolsamples::Layout layout;
    layout.entries.push_back(
        toolinputs::rationalEntry(TIFFTAG_XRESOLUTION, 20));
    layout.entries.push_back(
        toolinputs::rationalEntry(TIFFTAG_YRESOLUTION, 10));
    EXPECT_EQ(selected(layout, "in", {"-X", "0.18"}), crop(image, 0, 0, 3, 7));
    EXPECT_EQ(selected(layout, "cm", {"-X", "0.5"}), crop(image, 0, 0, 3, 7));
}

/* With the ResolutionUnit of no unit, margins and regions in inches or
 * centimetres are taken as pixels, but a width and a length are multiplied by
 * the resolutions.
 * See issue #1324. */
TEST_F(TiffcropUnits, NoResolutionUnit)
{
    const toolsamples::Layout none = resolved({}, 20, 10, RESUNIT_NONE);
    for (const char *unit : {"in", "cm"})
    {
        EXPECT_EQ(selected(none, unit, {"-m", "1,2,2,4"}),
                  crop(image, 2, 1, 5, 4))
            << unit;
        EXPECT_EQ(selected(none, unit, {"-z", "2,2,9,5"}),
                  crop(image, 1, 1, 8, 4))
            << unit;
        /* 3.6 and 2.7 pixels, not the number given. */
        EXPECT_EQ(selected(none, unit, {"-X", "0.18"}), crop(image, 0, 0, 3, 7))
            << unit;
        EXPECT_EQ(selected(none, unit, {"-Y", "0.27"}),
                  crop(image, 0, 0, 11, 2))
            << unit;
    }
}

/* Where the input has no resolution, or one of 0 in either direction,
 * lengths in inches and centimetres are refused, but pixels and zones are
 * taken.  The check is of both directions, whichever of them the option
 * needs. */
TEST(TiffcropUnitsRefused, MissingOrZeroResolution)
{
    Files files;
    const Raster image = grid(11, 7);
    const std::string bare = files.image(image, {}, "bare.tif");
    const std::string noY = files.image(image, resolved({}, 20, 0), "noy.tif");
    const std::string noX = files.image(image, resolved({}, 0, 10), "nox.tif");
    const std::string out = files.other("out.tif");
    const std::string refusal =
        said("computeInputPixelOffsets",
             "Cannot compute margins or fixed size sections without image "
             "resolution") +
        said("computeInputPixelOffsets",
             "Specify units in pixels and try again") +
        said("getCropOffsets", "Unable to compute crop margins") +
        said("main", "Unable to define crop regions");
    const std::vector<std::vector<std::string>> lengths = {
        {"-m", "1,1,1,1"}, {"-X", "3"}, {"-Y", "3"}, {"-z", "1,1,3,3"}};
    for (const std::string &in : {bare, noY, noX})
    {
        for (const std::vector<std::string> &length : lengths)
        {
            for (const char *unit : {"in", "cm"})
            {
                std::vector<std::string> options = {"-U", unit};
                options.insert(options.end(), length.begin(), length.end());
                options.insert(options.end(), {in, out});
                EXPECT_TRUE(tifftest::ranExactly(
                    tiffcroptool::tiffcrop(options), 1, "", refusal))
                    << unit << " " << length[0] << " " << in;
                EXPECT_FALSE(tifftest::fileExists(out));
            }
        }
        converted({"-U", "in", "-Z", "1:2"}, in, out);
        EXPECT_EQ(rasterOf(out), crop(image, 0, 0, 11, 3));
        (void)std::remove(out.c_str());
        converted({"-U", "px", "-X", "3"}, in, out);
        EXPECT_EQ(rasterOf(out), crop(image, 0, 0, 3, 7));
        (void)std::remove(out.c_str());
    }
}

} // namespace
