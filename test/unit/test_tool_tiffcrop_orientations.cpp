/*
 * Black-box tests of the Orientation tag of an input: tiffcrop brings the
 * image to the top left before it does anything else with it.  The
 * expectations follow the definition of the tag (where the first row and the
 * first column of the stored image are), with the references of
 * tool_samples.h.
 */

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_inputs.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::noise;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::rasterOf;
using tiffcroptool::realTag;
using tiffcroptool::said;
using tifftest::contains;
using toolsamples::ByteOrder;
using toolsamples::Layout;
using toolsamples::Raster;

namespace
{

uint16_t shortTag(const std::string &path, uint32_t tag)
{
    const convertertool::Output file(path);
    return convertertool::tag16(file.tif, tag);
}

/* @p stored as it is seen: the image whose first row and first column are
 * where @p orientation says. */
Raster seen(const Raster &stored, uint16_t orientation)
{
    switch (orientation)
    {
        case ORIENTATION_TOPRIGHT:
            return toolsamples::mirrorHorizontally(stored);
        case ORIENTATION_BOTRIGHT:
            return toolsamples::rotate(stored, 180);
        case ORIENTATION_BOTLEFT:
            return toolsamples::mirrorVertically(stored);
        case ORIENTATION_LEFTTOP:
            /* The first row is the left side and the first column the top:
             * rows and columns exchanged. */
            return toolsamples::mirrorHorizontally(
                toolsamples::rotate(stored, 90));
        case ORIENTATION_RIGHTTOP:
            return toolsamples::rotate(stored, 90);
        case ORIENTATION_RIGHTBOT:
            return toolsamples::mirrorHorizontally(
                toolsamples::rotate(stored, 270));
        case ORIENTATION_LEFTBOT:
            return toolsamples::rotate(stored, 270);
        default:
            return stored;
    }
}

struct Stored
{
    uint16_t orientation;
    uint16_t bits;
};

void PrintTo(const Stored &stored, std::ostream *out)
{
    *out << "orientation " << stored.orientation << ", " << stored.bits
         << " bits";
}

std::vector<Stored> allStored()
{
    std::vector<Stored> all(8 * 4);
    size_t i = 0;
    for (const uint16_t bits :
         {uint16_t{1}, uint16_t{8}, uint16_t{16}, uint16_t{32}})
    {
        for (uint16_t orientation = 1; orientation <= 8; orientation++)
        {
            all.at(i++) = {orientation, bits};
        }
    }
    return all;
}

class TiffcropOrientation : public testing::TestWithParam<Stored>
{
};

/* The samples are those seen.  A rotation also resets the tag to the top
 * left, but the two mirrored orientations keep theirs, so that a reader which
 * honours the tag mirrors the image back.  The resolutions are not exchanged
 * where width and length are.
 * See issue #1324. */
TEST_P(TiffcropOrientation, IsBroughtToTheTopLeft)
{
    const Stored want = GetParam();
    Files files;
    const Raster image = noise(35, 7, 1, want.bits);
    for (const ByteOrder order : tiffcroptool::ordersFor(want.bits))
    {
        Layout layout;
        layout.order = order;
        layout = resolved(layout, 300, 100);
        layout.entries.push_back(toolsamples::maker(order).entryShort(
            TIFFTAG_ORIENTATION, {want.orientation}));
        const std::string in = files.image(image, layout);
        const std::string out = files.other("out.tif");
        EXPECT_EQ(converted({"-s"}, in, out), "");
        EXPECT_EQ(rasterOf(out), seen(image, want.orientation));
        const bool mirrored = want.orientation == ORIENTATION_TOPRIGHT ||
                              want.orientation == ORIENTATION_BOTLEFT;
        EXPECT_EQ(shortTag(out, TIFFTAG_ORIENTATION),
                  mirrored ? want.orientation : uint16_t{ORIENTATION_TOPLEFT});
        EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 300.0F);
        EXPECT_EQ(realTag(out, TIFFTAG_YRESOLUTION), 100.0F);
    }
}

std::string storedName(const testing::TestParamInfo<Stored> &info)
{
    return "o" + std::to_string(info.param.orientation) + "b" +
           std::to_string(info.param.bits);
}

INSTANTIATE_TEST_SUITE_P(Every, TiffcropOrientation,
                         testing::ValuesIn(allStored()), storedName);

/* Tiles, and separate planes of three samples. */
TEST(TiffcropOrientations, OfTilesAndPlanes)
{
    Files files;
    const Raster image = noise(20, 18, 3, 8);
    const std::string out = files.other("out.tif");
    for (const tiffcroptool::Form &form :
         {tiffcroptool::Form{false, PLANARCONFIG_SEPARATE},
          tiffcroptool::Form{true, PLANARCONFIG_CONTIG},
          tiffcroptool::Form{true, PLANARCONFIG_SEPARATE}})
    {
        SCOPED_TRACE(tiffcroptool::formName(form));
        Layout layout = tiffcroptool::layoutOf(form, ByteOrder::little);
        layout.entries = {toolinputs::shortEntry(TIFFTAG_ORIENTATION,
                                                 {ORIENTATION_RIGHTTOP})};
        converted({"-s", "-p", "contig"}, files.image(image, layout), out);
        EXPECT_EQ(rasterOf(out), seen(image, ORIENTATION_RIGHTTOP));
    }
}

/* A selection is made of the image as seen. */
TEST(TiffcropOrientations, ComesBeforeASelection)
{
    Files files;
    const Raster image = noise(12, 7, 1, 8);
    Layout layout;
    layout.entries = {
        toolinputs::shortEntry(TIFFTAG_ORIENTATION, {ORIENTATION_LEFTBOT})};
    const std::string out = files.other("out.tif");
    converted({"-z", "2,3,5,9"}, files.image(image, layout), out);
    EXPECT_EQ(rasterOf(out),
              toolsamples::crop(seen(image, ORIENTATION_LEFTBOT), 1, 2, 4, 7));
}

/* The library refuses a value the tag does not have, so the image is taken as
 * it is stored. */
TEST(TiffcropOrientations, UnknownValueIsIgnored)
{
    Files files;
    const Raster image = noise(6, 4, 1, 8);
    Layout layout;
    layout.entries = {toolinputs::shortEntry(TIFFTAG_ORIENTATION, {9})};
    const std::string out = files.other("out.tif");
    const std::string errors = converted({}, files.image(image, layout), out);
    EXPECT_TRUE(contains(errors, "Bad value 9 for \"Orientation\" tag"))
        << errors;
    EXPECT_EQ(rasterOf(out), image);
    EXPECT_EQ(shortTag(out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
}

/* An image of a depth the mirroring does not have is reported and written as
 * it was stored, with its tag. */
TEST(TiffcropOrientations, DepthWhichCannotBeMirroredIsReported)
{
    Files files;
    toolinputs::Image image;
    image.width = 4;
    image.length = 2;
    image.bits = 40;
    image.data = toolinputs::Bytes(40);
    for (size_t i = 0; i < image.data.size(); i++)
    {
        image.data[i] = static_cast<uint8_t>(i);
    }
    image.entries = {
        toolinputs::shortEntry(TIFFTAG_ORIENTATION, {ORIENTATION_TOPRIGHT})};
    const std::string in = files.write(toolinputs::fileBytes({image}));
    const std::string out = files.other("out.tif");
    const std::string errors = converted({}, in, out);
    EXPECT_TRUE(contains(
        errors, said("reverseSamplesBytes", "Unsupported bit depth 40") +
                    said("correct_orientation", "Unable to mirror image") +
                    said("main", "Unable to correct image orientation")))
        << errors;
    const convertertool::Output written(out);
    EXPECT_EQ(toolsamples::decodedChunks(written.tif),
              std::vector<toolsamples::Bytes>{image.data});
    EXPECT_EQ(shortTag(out, TIFFTAG_ORIENTATION), ORIENTATION_TOPRIGHT);
}

} // namespace
