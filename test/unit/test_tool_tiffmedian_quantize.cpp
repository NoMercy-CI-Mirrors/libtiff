/*
 * Black-box tests of what tiffmedian computes: the colour map which its median
 * cut makes, the palette index of each pixel and the Floyd-Steinberg
 * dithering of -f.  Every expected value is worked out in the comments.
 *
 * The histogram which the tool cuts has 32 bins along each colour, a
 * component v being in bin v / 8, and a box of it stands for the colour
 * halfway between its lowest and its highest bin, (low + high) * 4.  A box is
 * split across its longest side (red before green before blue) at the bin
 * where the running count reaches half of the box's pixels, that bin going to
 * the upper part; the lower part takes the whole of the first bin if the half
 * is reached there.  Of the boxes wider than one bin the one with most pixels
 * is split, until there are -C boxes or none is wider than one bin.  The newer
 * box of a split, the lower part, is listed first, and the colour map is in
 * the order of that list.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffmedian.h"

using namespace tiffmediantool;

namespace
{

/* The indices of @p image converted with @p options; the output is in
 * @p files. */
Bytes indices(const Files &files, const Image &image,
              const std::vector<std::string> &options = {})
{
    EXPECT_TRUE(quiet(files.convert(image, options)));
    return samples(files.out);
}

struct CutCase
{
    const char *name;
    std::vector<Rgb> pixels;
    std::vector<std::string> options;
    std::vector<Rgb> map;
    Bytes indices;
};

/* GoogleTest prints a parameter with this. */
void PrintTo(const CutCase &what, std::ostream *out) { *out << what.name; }

std::vector<CutCase> cutCases()
{
    const Rgb a{255, 0, 0};
    const Rgb b{0, 255, 0};
    const Rgb c{0, 0, 255};
    return {
        /* Three colours in bins (31,0,0), (0,31,0) and (0,0,31), 3, 2 and 1
         * pixels.  All sides are 31, so red: the half, 3 pixels, is reached
         * at red bin 0, which is the lower part, B and C.  That box is the
         * only one wider than a bin; its green and blue sides are 31, so
         * green: half of 3 is 1, reached at bin 0 by C, and B is the upper
         * part.  The map is C, B, A, each a bin's lower bound: 255 becomes
         * 248. */
        {"fewerColoursThanEntries",
         {a, a, b, a, b, c},
         {},
         {{0, 0, 248}, {0, 248, 0}, {248, 0, 0}},
         {2, 2, 1, 2, 1, 0}},
        /* Red bins 0, 1, 2 and 31, one pixel each.  Half of 4 is reached at
         * bin 1, so the lower box is bin 0 and the upper one bins 1 to 31,
         * colour (1 + 31) * 4 = 128.  Red 8 and 16 are nearer to 0. */
        {"twoEntries",
         {{0, 0, 0}, {8, 0, 0}, {16, 0, 0}, {248, 0, 0}},
         {"-C", "2"},
         {{0, 0, 0}, {128, 0, 0}},
         {0, 0, 0, 1}},
        /* The same, then the upper box, of 3 pixels, splits: half is 1,
         * reached in its first bin, so bin 1 is the lower part (colour 8) and
         * bins 2 to 31 the upper one, (2 + 31) * 4 = 132.  The list is the
         * newer box, the box of bin 0 and the remainder. */
        {"threeEntries",
         {{0, 0, 0}, {8, 0, 0}, {16, 0, 0}, {248, 0, 0}},
         {"-C", "3"},
         {{8, 0, 0}, {0, 0, 0}, {132, 0, 0}},
         {1, 0, 0, 2}},
        /* Red bins 0, 1 and 2 with 1, 2 and 1 pixels: the half, 2, is
         * reached at bin 1, which goes to the upper box with bin 2, colour
         * (1 + 2) * 4 = 12. */
        {"medianBinGoesToTheUpperBox",
         {{0, 0, 0}, {8, 0, 0}, {8, 0, 0}, {16, 0, 0}},
         {"-C", "2"},
         {{0, 0, 0}, {12, 0, 0}},
         {0, 1, 1, 1}},
        /* A square in red and green: the sides are equal and red is split,
         * giving the columns. */
        {"redBeforeGreen",
         {{0, 0, 0}, {64, 0, 0}, {0, 64, 0}, {64, 64, 0}},
         {"-C", "2"},
         {{0, 32, 0}, {64, 32, 0}},
         {0, 1, 0, 1}},
        {"redBeforeBlue",
         {{0, 0, 0}, {64, 0, 0}, {0, 0, 64}, {64, 0, 64}},
         {"-C", "2"},
         {{0, 0, 32}, {64, 0, 32}},
         {0, 1, 0, 1}},
        {"greenBeforeBlue",
         {{0, 0, 0}, {0, 64, 0}, {0, 0, 64}, {0, 64, 64}},
         {"-C", "2"},
         {{0, 0, 32}, {0, 64, 32}},
         {0, 1, 0, 1}},
        {"longerGreenSide",
         {{0, 0, 0}, {32, 0, 0}, {0, 64, 0}, {32, 64, 0}},
         {"-C", "2"},
         {{16, 0, 0}, {16, 64, 0}},
         {0, 0, 1, 1}},
        {"longerBlueSide",
         {{0, 0, 0}, {32, 0, 0}, {0, 0, 64}, {32, 0, 64}},
         {"-C", "2"},
         {{16, 0, 0}, {16, 0, 64}},
         {0, 0, 1, 1}},
        /* Six pixels in bin 0 and one in each of bins 16 and 18.  The first
         * split leaves bin 0 alone, which cannot be split although it has
         * most pixels, so the box of the other two is. */
        {"aBoxOfOneBinIsNotSplit",
         {{0, 0, 0},
          {0, 0, 0},
          {0, 0, 0},
          {0, 0, 0},
          {0, 0, 0},
          {0, 0, 0},
          {128, 0, 0},
          {144, 0, 0}},
         {"-C", "3"},
         {{128, 0, 0}, {0, 0, 0}, {144, 0, 0}},
         {1, 1, 1, 1, 1, 1, 0, 2}},
    };
}

class TiffmedianCut : public testing::TestWithParam<CutCase>
{
};

TEST_P(TiffmedianCut, ColourMapAndIndices)
{
    const CutCase &what = GetParam();
    const Files files;
    EXPECT_EQ(indices(files, row(what.pixels), what.options), what.indices);
    EXPECT_TRUE(hasPalette(files.out, what.map));
}

INSTANTIATE_TEST_SUITE_P(Histograms, TiffmedianCut,
                         testing::ValuesIn(cutCases()),
                         [](const testing::TestParamInfo<CutCase> &info)
                         { return std::string(info.param.name); });

/* 32 reds, one to a bin, and one pixel to a red: with -C N the cut makes N
 * entries while N is at most 32, and 32 entries above that. */
TEST(TiffmedianQuantize, NumberOfEntries)
{
    std::vector<Rgb> pixels(32);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = {static_cast<uint8_t>(8 * i), 0, 0};
    }
    const struct
    {
        const char *text;
        int entries;
    } cases[] = {{"2", 2},    {"3", 3},  {"31", 31}, {"32", 32}, {"33", 32},
                 {"256", 32}, {"+5", 5}, {" 5", 5},  {"010", 10}};
    for (const auto &c : cases)
    {
        const Files files;
        const Bytes got = indices(files, row(pixels), {"-C", c.text});
        ASSERT_EQ(got.size(), pixels.size()) << c.text;
        EXPECT_EQ(*std::max_element(got.begin(), got.end()) + 1, c.entries)
            << c.text;
        const Output output(files.out);
        const ColourMap map = colourMap(output.tif);
        ASSERT_EQ(map.red.size(), 256U) << c.text;
        /* The entries in use are all different, and those after them are
         * black. */
        std::vector<uint32_t> used(map.red.begin(),
                                   map.red.begin() + c.entries);
        std::sort(used.begin(), used.end());
        EXPECT_TRUE(std::adjacent_find(used.begin(), used.end()) == used.end())
            << c.text;
        EXPECT_TRUE(std::all_of(map.red.begin() + c.entries, map.red.end(),
                                [](uint32_t value) { return value == 0; }))
            << c.text;
    }
}

/* The histogram holds the upper five bits of each component, so a colour of
 * the map never has more, and white comes out as (248, 248, 248).
 * See issue #1328. */
TEST(TiffmedianQuantize, ComponentsLoseTheirLowThreeBits)
{
    const Files files;
    EXPECT_EQ(indices(files, row({{255, 255, 255}, {203, 100, 7}})),
              (Bytes{1, 0}));
    EXPECT_TRUE(hasPalette(files.out, {{200, 96, 0}, {248, 248, 248}}));
}

/* A pixel is not always given the nearest entry.  The entries tried for the
 * pixels of one 64 wide cell of colour space are chosen around the first
 * colour of the cell in the histogram, here (88, 104, 208), and not around
 * the cell: (96, 0, 224), at a distance of 6464 (squared, on the bins' lower
 * bounds) from the last pixel, is left out, and the pixel gets (132, 132,
 * 180), at 6704.
 * See issue #1328. */
TEST(TiffmedianQuantize, APixelCanMissItsNearestEntry)
{
    const Files files;
    EXPECT_EQ(
        indices(
            files,
            row({{96, 0, 224}, {176, 184, 128}, {88, 104, 208}, {96, 80, 232}}),
            {"-C", "2"}),
        (Bytes{0, 1, 1, 1}));
    EXPECT_TRUE(hasPalette(files.out, {{96, 0, 224}, {132, 132, 180}}));
}

/* Without -f each row of the output is that row of the input. */
TEST(TiffmedianQuantize, RowsAreInTheirPlaces)
{
    const Files files;
    EXPECT_EQ(indices(files, greens(2, {0, 0, 64, 64, 0, 64})),
              (Bytes{0, 0, 1, 1, 0, 1}));
    EXPECT_TRUE(hasPalette(files.out, {{0, 0, 0}, {0, 64, 0}}));
}

/* Extra samples of a pixel are passed over. */
TEST(TiffmedianQuantize, ExtraSamplesArePassedOver)
{
    const Files files;
    Image image = colours(2, {{8, 16, 24}, {200, 0, 0}});
    image.samples = 5;
    image.data = {8, 16, 24, 1, 2, 200, 0, 0, 3, 4};
    image.entries = {
        shortEntry(TIFFTAG_EXTRASAMPLES, {EXTRASAMPLE_UNASSALPHA, 0})};
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{}, std::vector<std::string>{"-f"}})
    {
        ASSERT_TRUE(quiet(files.convert(image, options)));
        EXPECT_EQ(samples(files.out), (Bytes{0, 1}));
        EXPECT_TRUE(hasPalette(files.out, {{8, 16, 24}, {200, 0, 0}}));
    }
}

/* ---------------------------------- -f --------------------------------- */

/*
 * -f adds 7/16 of each pixel's error to the pixel on its right, and 3/16,
 * 5/16 and 1/16 to those below it, below and left and below and right, the
 * shares truncated towards zero.  As in tiffdither, from whose code it comes,
 * each row of the output but the first is the dithering of the row of the
 * input above it: the first row is dithered twice and the last one only
 * counts in the histogram.
 * See issue #1328.
 *
 * The colours of these images are all bins' lower bounds, so each has an
 * entry of its own, no pixel has an error, and only the rows move.  Black,
 * red, green and blue have 4, 4, 2 and 2 pixels.  Red is split first: half
 * of 12 is reached at bin 0, leaving red above.  The other three split across
 * green (half of 8 is reached by black and blue at bin 0, leaving green
 * above) and then across blue (half of 6 by black, leaving blue above).  The
 * newest box is listed first: black, blue, green, red.
 */
TEST(TiffmedianDither, RowsAreOneBelowTheInput)
{
    const Rgb a{0, 0, 0};
    const Rgb b{248, 0, 0};
    const Rgb c{0, 248, 0};
    const Rgb d{0, 0, 248};
    const Image image = colours(4, {a, b, c, d, b, b, a, a, d, c, b, a});
    const Files files;
    EXPECT_EQ(indices(files, image),
              (Bytes{0, 3, 2, 1, 3, 3, 0, 0, 1, 2, 3, 0}));
    EXPECT_TRUE(hasPalette(files.out, {a, d, c, b}));
    /* The first row twice, then the second; the third is not written. */
    EXPECT_EQ(indices(files, image, {"-f"}),
              (Bytes{0, 3, 2, 1, 0, 3, 2, 1, 3, 3, 0, 0}));
    EXPECT_TRUE(hasPalette(files.out, {a, d, c, b}));
}

/*
 * Colours which are bins' lower bounds again, so that no pixel has an error.
 * One green of 64 gets entry 0.  With black as well, half of 2 pixels is
 * reached at black's bin, which is the lower part: the newer box, so black is
 * entry 0 and the green entry 1.  The column is the same map (half of 3 is 1,
 * reached by the two blacks), and its rows come out as 64, 64, 0.
 */
TEST(TiffmedianDither, ImagesOfOneRowOrOneColumn)
{
    const Files files;
    EXPECT_EQ(indices(files, row({{0, 64, 0}}), {"-f"}), (Bytes{0}));
    EXPECT_EQ(indices(files, row({{0, 64, 0}, {0, 0, 0}}), {"-f"}),
              (Bytes{1, 0}));
    EXPECT_EQ(indices(files, greens(1, {64, 0, 0}), {"-f"}), (Bytes{1, 1, 0}));
}

struct DitherCase
{
    const char *name;
    uint32_t width;
    std::vector<uint8_t> values; /* the greens */
    std::vector<std::string> options;
    std::vector<Rgb> map;
    Bytes plain;
    Bytes dithered;
};

void PrintTo(const DitherCase &what, std::ostream *out) { *out << what.name; }

std::vector<DitherCase> ditherCases()
{
    const std::vector<Rgb> zeroAndEight = {{0, 0, 0}, {0, 8, 0}};
    return {
        /* Row 0 of the output is 3 (entry 0, error 3) and 6 + 3 * 7/16 = 7
         * (entry 0, error 7).  Row 1 dithers the same input with the errors
         * from above, 3 * 5/16 + 7 * 3/16 = 1 to the first pixel, which
         * stays in bin 0 (error 4), and 3 * 1/16 + 7 * 5/16 = 2 to the
         * second, which with 4 * 7/16 = 1 from the left becomes 9, entry
         * 1. */
        {"sevenSixteenthsToTheRight",
         2,
         {3, 6, 3, 8},
         {},
         zeroAndEight,
         {0, 0, 0, 1},
         {0, 0, 0, 1}},
        /* Row 0: 5 (error 5), 4 + 2 = 6 (error 6).  Row 1, first pixel:
         * 5 + 1 + 6 * 3/16 = 7, error 7; second: 4 + 0 + 1 + 7 * 7/16 = 8,
         * entry 1. */
        {"threeSixteenthsBelowAndLeft",
         2,
         {5, 4, 4, 8},
         {},
         zeroAndEight,
         {0, 0, 0, 1},
         {0, 0, 0, 1}},
        /* Row 0: 7, error 7.  Row 1: 7 + 7 * 5/16 = 9, entry 1. */
        {"fiveSixteenthsBelow", 1, {7, 8}, {}, zeroAndEight, {0, 1}, {0, 1}},
        /* The same with 6: 6 + 1 = 7, entry 0. */
        {"fiveSixteenthsAreTruncated",
         1,
         {6, 8},
         {},
         zeroAndEight,
         {0, 1},
         {0, 0}},
        /* Bins 5, 8 and 15: the boxes are bin 5 (colour 40) and bins 8 to 15
         * (92).  Row 0: 64 gets 40, error 24; 64 + 10 = 74 is in no bin of
         * the image and gets 92, error -18.  Row 1: 64 + 7 - 3 = 68, entry 0,
         * error 28; 64 + 1 (24 * 1/16) - 5 + 12 = 72, entry 1.  Without the
         * sixteenth it would be 71, entry 0. */
        {"oneSixteenthBelowAndRight",
         2,
         {64, 64, 40, 120},
         {"-C", "2"},
         {{0, 40, 0}, {0, 92, 0}},
         {0, 0, 0, 1},
         {0, 1, 0, 1}},
        /* Boxes of bin 0 and of bins 2 to 31 (132).  0; 64 gets 0, error 64;
         * 255 + 28 is taken as 255 and gets 132, error 123; 16 + 53 = 69 gets
         * 0.  With an error of 151 the last would be 82 and get 132. */
        {"valuesAbove255AreClamped",
         4,
         {0, 64, 255, 16},
         {"-C", "2"},
         {{0, 0, 0}, {0, 132, 0}},
         {0, 0, 1, 0},
         {0, 0, 1, 0}},
        /* Boxes of bin 0 and of bins 2 to 30 (128).  64 gets 128, error -64;
         * 0 - 28 is taken as 0, error 0; 240 gets 128, error 112;
         * 16 + 49 = 65 gets 128. */
        {"valuesBelow0AreClamped",
         4,
         {64, 0, 240, 16},
         {"-C", "2"},
         {{0, 0, 0}, {0, 128, 0}},
         {1, 0, 1, 0},
         {1, 0, 1, 1}},
    };
}

class TiffmedianDiffusion : public testing::TestWithParam<DitherCase>
{
};

TEST_P(TiffmedianDiffusion, ColourMapAndIndices)
{
    const DitherCase &what = GetParam();
    const Image image = greens(what.width, what.values);
    const Files files;
    EXPECT_EQ(indices(files, image, what.options), what.plain);
    EXPECT_TRUE(hasPalette(files.out, what.map));
    std::vector<std::string> dither(what.options.size() + 1);
    std::copy(what.options.begin(), what.options.end(), dither.begin());
    dither.back() = "-f";
    EXPECT_EQ(indices(files, image, dither), what.dithered);
    EXPECT_TRUE(hasPalette(files.out, what.map));
}

INSTANTIATE_TEST_SUITE_P(Greens, TiffmedianDiffusion,
                         testing::ValuesIn(ditherCases()),
                         [](const testing::TestParamInfo<DitherCase> &info)
                         { return std::string(info.param.name); });

/* The errors of red and of blue change places on their way to the next pixel.
 * (7, 0, 0) gets black, error 7 in red; 7 * 7/16 = 3 is added to the blue of
 * the next pixel, (0, 0, 6), which becomes (0, 0, 9) and gets the blue
 * entry.  Red + 3 would have left it black.
 * See issue #1328. */
TEST(TiffmedianDither, TheErrorOfRedGoesToBlue)
{
    const Files files;
    const Image image = row({{7, 0, 0}, {0, 0, 6}, {0, 0, 8}});
    EXPECT_EQ(indices(files, image), (Bytes{0, 0, 1}));
    EXPECT_EQ(indices(files, image, {"-f"}), (Bytes{0, 1, 1}));
    EXPECT_TRUE(hasPalette(files.out, {{0, 0, 0}, {0, 0, 8}}));
}

/* The same the other way round.
 * See issue #1328. */
TEST(TiffmedianDither, TheErrorOfBlueGoesToRed)
{
    const Files files;
    const Image image = row({{0, 0, 7}, {6, 0, 0}, {8, 0, 0}});
    EXPECT_EQ(indices(files, image), (Bytes{0, 0, 1}));
    EXPECT_EQ(indices(files, image, {"-f"}), (Bytes{0, 1, 1}));
    EXPECT_TRUE(hasPalette(files.out, {{0, 0, 0}, {8, 0, 0}}));
}

/* That of green stays.  The greens 7 and 6 are in bin 0 and 8 in bin 1: the
 * entries are 0 and 8.  (0, 7, 0) gets black, error 7; 7 * 7/16 = 3 makes the
 * next pixel 9, entry 1, error 1, of which 7/16 is 0, so the last stays 8,
 * entry 1. */
TEST(TiffmedianDither, TheErrorOfGreenStays)
{
    const Files files;
    const Image image = row({{0, 7, 0}, {0, 6, 0}, {0, 8, 0}});
    EXPECT_EQ(indices(files, image), (Bytes{0, 0, 1}));
    EXPECT_EQ(indices(files, image, {"-f"}), (Bytes{0, 1, 1}));
    EXPECT_TRUE(hasPalette(files.out, {{0, 0, 0}, {0, 8, 0}}));
}

/* A colour which dithering makes and the image does not have can miss its
 * nearest entry too: the search compares distances in bins with limits in
 * 8-bit values and stops early.  The third pixel becomes (80, 158, 103), bins
 * (10, 19, 12), and gets (144, 124, 132), at 96 (squared, in bins), although
 * (40, 184, 72) is at 50.
 * See issue #1328. */
TEST(TiffmedianDither, ADitheredColourCanMissItsNearestEntry)
{
    const Files files;
    const Image image = row({{76, 208, 64}, {220, 44, 200}, {44, 188, 72}});
    EXPECT_EQ(indices(files, image, {"-C", "2"}), (Bytes{0, 1, 0}));
    EXPECT_EQ(indices(files, image, {"-C", "2", "-f"}), (Bytes{0, 1, 1}));
    EXPECT_TRUE(hasPalette(files.out, {{40, 184, 72}, {144, 124, 132}}));
}

} // namespace
