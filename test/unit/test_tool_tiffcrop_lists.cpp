/*
 * Black-box tests of the tiffcrop options which take a list: -m, -z, -Z and
 * -N.  What they refuse is in test_tool_tiffcrop_refused.cpp.
 *
 * The inputs are at most 1030 images of one pixel, and every run writes at
 * most 1024 images.
 *
 * After the last entry of a -N list, main() reads the next, which was never
 * stored.  A list of numbers in these tests therefore ends in 99999, which
 * no input has and which ends the run at a stored entry.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::filePages;
using tiffcropinputs::grid;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using tiffcroptool::sizes;
using toolsamples::Raster;

namespace
{

class TiffcropLists : public testing::Test
{
  protected:
    Files files;
    const Raster image = grid(8, 6);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");
};

/* ------------------------------ -m ------------------------------ */

TEST_F(TiffcropLists, MarginsInTheOrderTopLeftBottomRight)
{
    converted({"-m", "1,2,0,3"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 2, 1, 3, 5));
    /* ':' serves as ',' and margins not given are 0. */
    converted({"-m", "1:2"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 2, 1, 6, 5));
}

/* A fifth margin is not read, a negative margin is none, and an empty list is
 * four of none.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropLists, MarginsBeyondFourNegativeOrNoneAreAccepted)
{
    converted({"-m", "1,1,1,1,nosuch"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 1, 1, 6, 4));
    for (const char *margins : {"-1,-1,-1,-1", ""})
    {
        converted({"-m", margins}, in, out);
        EXPECT_EQ(rasterOf(out), image) << margins;
    }
}

/* ------------------------------ -z ------------------------------ */

/* The corners of a region are counted from 1. */
TEST_F(TiffcropLists, Regions)
{
    converted({"-z", "2,2,4,5"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 1, 1, 3, 4));
}

TEST_F(TiffcropLists, EightRegionsAreTheMost)
{
    std::string list = "1,1,4,4";
    for (int i = 1; i < 8; i++)
    {
        list += ":1,1,4,4";
    }
    converted({"-z", list}, in, out);
    EXPECT_EQ(sizes(out), "4x32");
}

/* A corner of 0 or less is taken as the first column or row, and an empty
 * list selects the whole image.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropLists, RegionsWithCornersBeforeTheImageOrNoneAreAccepted)
{
    converted({"-z", "-5,-5,4,4"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 0, 0, 4, 4));
    converted({"-z", "0,0,0,0"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 0, 0, 1, 1));
    converted({"-z", ""}, in, out);
    EXPECT_EQ(rasterOf(out), image);
}

/* ------------------------------ -Z ------------------------------ */

TEST_F(TiffcropLists, EightZonesAreTheMost)
{
    std::string list = "1:2";
    for (int i = 1; i < 8; i++)
    {
        list += ",1:2";
    }
    converted({"-Z", list}, in, out);
    EXPECT_EQ(sizes(out), "8x24");
}

/* A zone which is not one of its total is passed over with a message, and
 * the run succeeds; when none is left the whole image is written.  An empty
 * list selects the whole image.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropLists, ZonesOutOfRangeAreSkipped)
{
    const std::string outside =
        said("getCropOffsets", "Crop zone 3:2 is out of specification, thus "
                               "skipped.");
    EXPECT_EQ(converted({"-Z", "1:2,3:2"}, in, out), outside);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 0, 0, 8, 3));

    EXPECT_EQ(converted({"-Z", "3:2"}, in, out), outside);
    EXPECT_EQ(rasterOf(out), image);

    EXPECT_EQ(converted({"-Z", "0:1"}, in, out),
              said("getCropOffsets",
                   "Crop zone 0:1 is out of specification, thus skipped."));
    EXPECT_EQ(rasterOf(out), image);

    EXPECT_EQ(converted({"-Z", "-1:2"}, in, out),
              said("getCropOffsets",
                   "Negative crop zone values -1:2 are not allowed, thus "
                   "skipped."));
    EXPECT_EQ(rasterOf(out), image);

    EXPECT_EQ(converted({"-Z", ""}, in, out), "");
    EXPECT_EQ(rasterOf(out), image);
}

/* ------------------------------ -N ------------------------------ */

/* Three images, told apart by their widths. */
class TiffcropImageList : public testing::Test
{
  protected:
    Files files;
    const std::string in =
        files.write(filePages({grid(8, 6), grid(10, 6), grid(12, 6)}));
    const std::string out = files.other("out.tif");

    std::string selected(const std::string &list)
    {
        (void)std::remove(out.c_str());
        EXPECT_EQ(converted({"-N", list}, in, out), "") << list;
        return sizes(out);
    }
};

TEST_F(TiffcropImageList, NumbersRangesAndOrder)
{
    EXPECT_EQ(selected("2,99999"), "10x6");
    EXPECT_EQ(selected("3,1,99999"), "12x6 8x6");
    EXPECT_EQ(selected("1,1,99999"), "8x6 8x6");
    EXPECT_EQ(selected("2-3,99999"), "10x6 12x6");
    EXPECT_EQ(selected("2:3,99999"), "10x6 12x6");
    EXPECT_EQ(selected("1,2-3,99999"), "8x6 10x6 12x6");
}

TEST_F(TiffcropImageList, LastImageAndRangesToIt)
{
    EXPECT_EQ(selected("last,99999"), "12x6");
    EXPECT_EQ(selected("2-last,99999"), "10x6 12x6");
    /* 2048 is how "last" is stored, so that the number asks for the last
     * image.
     * TODO(maintainer): cite the issue number once filed. */
    EXPECT_EQ(selected("2048,99999"), "12x6");
}

/* "odd" and "even" fill the list up to 2048, so that no entry is read which
 * was not stored. */
TEST_F(TiffcropImageList, OddAndEvenImages)
{
    EXPECT_EQ(selected("odd"), "8x6 12x6");
    EXPECT_EQ(selected("even"), "10x6");
}

/* "odd" and "even" end the reading of the list.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropImageList, EntriesAfterOddOrEvenAreNotRead)
{
    EXPECT_EQ(selected("odd,2"), "8x6 12x6");
    EXPECT_EQ(selected("even,nosuch"), "10x6");
}

/* A range which runs backwards and an empty list name no image, and then
 * every image is copied.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropImageList, ListNamingNoImageCopiesAll)
{
    EXPECT_EQ(selected("3-1"), "8x6 10x6 12x6");
    EXPECT_EQ(selected(""), "8x6 10x6 12x6");
    EXPECT_EQ(selected(","), "8x6 10x6 12x6");
}

/* An entry after the first which the file does not have ends the run without
 * a message and with status 0, and the entries after it are dropped.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropImageList, AMissingImageLaterInTheListEndsTheRun)
{
    EXPECT_EQ(selected("1,5,2,99999"), "8x6");
}

/* A 0 later in the list ends the run in the same way, after main() has taken
 * 1 from it as an unsigned number:
 *
 *   tiffcrop -N 1,0,2 three.tif out.tif
 *
 * CI's sanitizer build stops there: tiffcrop.c:3533:57: runtime error:
 * unsigned integer overflow: 0 - 1 cannot be represented in type
 * 'unsigned int'.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST_F(TiffcropImageList, DISABLED_ZeroLaterInTheList)
{
    EXPECT_EQ(selected("1,0,2,99999"), "8x6");
}

/* A file of 1030 images of one pixel, the pixel of image n (from 1) being
 * n - 1 modulo 256. */
toolsamples::Bytes manyImages()
{
    toolsamples::RawTiff raw =
        toolsamples::maker(toolsamples::ByteOrder::little);
    for (uint32_t i = 0; i < 1030; i++)
    {
        toolsamples::addImage(raw, grid(1, 1, 1, 8, i));
    }
    return raw.bytes();
}

/* A range is stored until the number of the entry and the number of entries
 * stored add up to 2048, so that no more than 1024 of its images are: of
 * "1-1030" the images 1025 to 1030 are left out, without a message.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropLists, LongRangeKeepsItsFirst1024Images)
{
    const std::string many = files.write(manyImages(), "many.tif");
    for (const char *list : {"1-1030,99999", "1-last,99999"})
    {
        EXPECT_EQ(converted({"-N", list}, many, out), "") << list;
        ASSERT_EQ(tiffcroptool::images(out), 1024U) << list;
        EXPECT_EQ(rasterOf(out, 1023).values.at(0), 1023U % 256U) << list;
    }
}

/* Without an entry after the last stored one the next is read from memory
 * which was never written, and on macOS arm64 the run below wrote 1025
 * images, the last of them image 1025:
 *
 *   tiffcrop -N 1-1030 many.tif out.tif     (many.tif: 1030 images)
 *
 * What is read is not determined, so the number written can differ.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST_F(TiffcropLists, DISABLED_ListIsReadOnlyAsFarAsItWasStored)
{
    const std::string many = files.write(manyImages(), "many.tif");
    converted({"-N", "1-1030"}, many, out);
    EXPECT_EQ(tiffcroptool::images(out), 1024U);
}

} // namespace
