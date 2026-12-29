/*
 * Black-box tests of the zones (-Z) of tiffcrop from each edge (-E): where
 * each zone begins and ends, one zone of one and the last of several, the
 * order of the pieces of a composite, zones of less than a pixel and zones
 * inside margins.  The sanitizer reports of -Z are in
 * test_tool_tiffcrop_wraps.cpp.  The expected images are made from the input
 * with tool_samples.h, from rectangles written out here.
 *
 * The input is 11 by 7 pixels, whose values are all different.  Each run
 * writes one image, or two.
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
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using toolsamples::crop;
using toolsamples::Raster;

namespace
{

class TiffcropZones : public testing::Test
{
  protected:
    Files files;
    const Raster image = grid(11, 7);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");

    Raster zone(const std::vector<std::string> &options)
    {
        converted(options, in, out);
        return rasterOf(out);
    }
};

/* Where the rows of the image do not divide into the zones the remainder goes
 * to the zones further from the edge: seven rows in three are 2, 2 and 3 from
 * the top; eleven columns in three are 3, 4 and 4 from the left.  The
 * documentation says the zones are equal, and does not say where the
 * remainder goes. */
TEST_F(TiffcropZones, BoundariesFromEachEdge)
{
    struct Case
    {
        const char *edge;
        const char *zone;
        Raster expected;
    };
    for (const Case &c : {Case{"top", "1:3", crop(image, 0, 0, 11, 2)},
                          Case{"top", "2:3", crop(image, 0, 2, 11, 2)},
                          Case{"top", "3:3", crop(image, 0, 4, 11, 3)},
                          Case{"bottom", "1:3", crop(image, 0, 5, 11, 2)},
                          Case{"bottom", "2:3", crop(image, 0, 3, 11, 2)},
                          Case{"left", "1:3", crop(image, 0, 0, 3, 7)},
                          Case{"left", "2:3", crop(image, 3, 0, 4, 7)},
                          Case{"left", "3:3", crop(image, 7, 0, 4, 7)},
                          Case{"right", "1:3", crop(image, 8, 0, 3, 7)},
                          Case{"right", "2:3", crop(image, 4, 0, 4, 7)},
                          Case{"top", "1:4", crop(image, 0, 0, 11, 1)},
                          Case{"top", "4:4", crop(image, 0, 5, 11, 2)},
                          Case{"left", "1:4", crop(image, 0, 0, 2, 7)},
                          Case{"left", "4:4", crop(image, 8, 0, 3, 7)}})
    {
        EXPECT_EQ(zone({"-E", c.edge, "-Z", c.zone}), c.expected)
            << c.edge << " " << c.zone;
    }
    /* The default edge is the top. */
    EXPECT_EQ(zone({"-Z", "3:3"}), crop(image, 0, 4, 11, 3));
}

/* One zone of one is the image, from the top and from the left; from the
 * bottom and the right it is reported by the sanitizers
 * (test_tool_tiffcrop_wraps.cpp) but with margins it is what they leave. */
TEST_F(TiffcropZones, OneZoneOfOne)
{
    EXPECT_EQ(zone({"-Z", "1:1"}), image);
    EXPECT_EQ(zone({"-E", "left", "-Z", "1:1"}), image);
    EXPECT_EQ(zone({"-E", "bottom", "-m", "1,0,1,0", "-Z", "1:1"}),
              crop(image, 0, 1, 11, 5));
    EXPECT_EQ(zone({"-E", "right", "-m", "0,2,0,3", "-Z", "1:1"}),
              crop(image, 2, 0, 6, 7));
}

/* Zones are measured inside the margins, and the last zone from the bottom or
 * right reaches to the margin on the far side. */
TEST_F(TiffcropZones, ZonesInsideMargins)
{
    const std::vector<std::string> margins = {"-m", "1,2,2,3"};
    struct Case
    {
        const char *edge;
        const char *zone;
        Raster expected;
    };
    /* Six columns from 2 to 7 and four rows from 1 to 4 are left. */
    for (const Case &c : {Case{"top", "1:2", crop(image, 2, 1, 6, 2)},
                          Case{"top", "2:2", crop(image, 2, 3, 6, 2)},
                          Case{"bottom", "1:2", crop(image, 2, 3, 6, 2)},
                          Case{"bottom", "2:2", crop(image, 2, 1, 6, 2)},
                          Case{"left", "2:2", crop(image, 5, 1, 3, 4)},
                          Case{"right", "1:2", crop(image, 5, 1, 3, 4)},
                          Case{"right", "2:2", crop(image, 2, 1, 3, 4)}})
    {
        std::vector<std::string> options = margins;
        options.insert(options.end(), {"-E", c.edge, "-Z", c.zone});
        EXPECT_EQ(zone(options), c.expected) << c.edge << " " << c.zone;
    }
}

/* The pieces of a composite are in the order in which the zones are listed,
 * stacked from the top or bottom and side by side from the left or right.
 * From the bottom or right that is the reverse of their order in the image.
 * The documentation says only that the edge decides which way they are
 * joined. */
TEST_F(TiffcropZones, CompositeIsInTheOrderOfTheList)
{
    EXPECT_EQ(zone({"-Z", "3:3,1:3"}),
              toolsamples::oneAboveAnother(
                  {crop(image, 0, 4, 11, 3), crop(image, 0, 0, 11, 2)}));
    EXPECT_EQ(zone({"-E", "bottom", "-m", "1,0,0,0", "-Z", "2:2,1:2"}),
              toolsamples::oneAboveAnother(
                  {crop(image, 0, 1, 11, 3), crop(image, 0, 4, 11, 3)}));
    EXPECT_EQ(zone({"-E", "left", "-Z", "2:3,1:3"}),
              toolsamples::sideBySide(
                  {crop(image, 3, 0, 4, 7), crop(image, 0, 0, 3, 7)}));
    EXPECT_EQ(zone({"-E", "right", "-Z", "1:3,2:3"}),
              toolsamples::sideBySide(
                  {crop(image, 8, 0, 3, 7), crop(image, 4, 0, 4, 7)}));
    /* A zone given twice is written twice, and zones of different
     * subdivisions may be joined. */
    EXPECT_EQ(zone({"-E", "left", "-Z", "1:2,1:2,1:3"}),
              toolsamples::sideBySide({crop(image, 0, 0, 5, 7),
                                       crop(image, 0, 0, 5, 7),
                                       crop(image, 0, 0, 3, 7)}));
}

/* A zone narrower than a pixel is one row or column from the top or left.
 * See issue #1324. */
TEST_F(TiffcropZones, ZonesOfLessThanAPixel)
{
    EXPECT_EQ(zone({"-Z", "1:20"}), crop(image, 0, 0, 11, 1));
    EXPECT_EQ(zone({"-Z", "3:20"}), crop(image, 0, 0, 11, 1));
    EXPECT_EQ(zone({"-Z", "20:20"}), crop(image, 0, 6, 11, 1));
    EXPECT_EQ(zone({"-E", "left", "-Z", "1:20"}), crop(image, 0, 0, 1, 7));
    EXPECT_EQ(zone({"-E", "left", "-Z", "20:20"}), crop(image, 10, 0, 1, 7));
    EXPECT_EQ(zone({"-E", "bottom", "-Z", "3:20"}), crop(image, 0, 6, 11, 1));
}

/* From the right such a zone is refused (and from the bottom, where the
 * wraps test keeps it).
 * See issue #1324. */
TEST_F(TiffcropZones, ZoneOfLessThanAPixelFromTheRightIsRefused)
{
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop({"-E", "right", "-Z", "1:20"}, {in, out}), 1, "",
        said("getCropOffsets", "Invalid zone width") +
            said("main", "Unable to define crop regions")));
    EXPECT_FALSE(tifftest::fileExists(out));
}

/* A total far past the number of rows is one row, as above.  The largest
 * number which the option reads is taken. */
TEST_F(TiffcropZones, LargeNumbers)
{
    EXPECT_EQ(zone({"-Z", "1000000:1000000"}), crop(image, 0, 6, 11, 1));
    EXPECT_EQ(zone({"-Z", "1:2147483647"}), crop(image, 0, 0, 11, 1));
}

} // namespace
