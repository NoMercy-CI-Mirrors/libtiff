/*
 * Black-box tests of tiffcrop with samples of more than 32 bits, which the
 * tool accepts: the refusals of the routines which have no case for the
 * depth, the samples which some of them garble, and a reproducer for each
 * further place at which CI's sanitizer flags stop the tool.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_inputs.h"
#include "tool_tiffcrop.h"

using tiffcroptool::Files;
using tiffcroptool::said;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::ToolResult;

namespace
{

/* An image of @p bits bits whose bytes, packed, differ from one another. */
toolinputs::Image deep(uint16_t bits, uint32_t width, uint32_t length,
                       uint16_t samples = 1,
                       uint16_t planar = PLANARCONFIG_CONTIG,
                       bool tiled = false)
{
    toolinputs::Image image;
    image.width = width;
    image.length = length;
    image.bits = bits;
    image.samples = samples;
    image.planar = planar;
    image.tiled = tiled;
    image.data = toolinputs::Bytes(toolinputs::imageBytes(image));
    for (size_t i = 0; i < image.data.size(); i++)
    {
        image.data[i] = static_cast<uint8_t>(i * 73 + 19);
    }
    return image;
}

std::string written(Files &files, const toolinputs::Image &image)
{
    return files.write(toolinputs::fileBytes({image}));
}

/* The decoded strips of the first directory of @p path, one after another. */
toolinputs::Bytes stored(const std::string &path)
{
    const convertertool::Output file(path);
    const std::vector<toolsamples::Bytes> strips =
        toolsamples::decodedChunks(file.tif);
    size_t size = 0;
    for (const toolsamples::Bytes &strip : strips)
    {
        size += strip.size();
    }
    toolinputs::Bytes all(size);
    size_t at = 0;
    for (const toolsamples::Bytes &strip : strips)
    {
        for (const uint8_t byte : strip)
        {
            all[at++] = byte;
        }
    }
    return all;
}

/* -------------------- routines without the depth -------------------- */

/* A run which fails with the messages @p lines among those on standard
 * error. */
testing::AssertionResult refuses(const std::vector<std::string> &options,
                                 const std::string &in, const std::string &out,
                                 const std::string &lines)
{
    const ToolResult r = tiffcrop(options, {in, out});
    if (r.signalled || r.exitCode != 1 || !contains(r.errors, lines))
    {
        return testing::AssertionFailure()
               << "expected status 1 and " << lines << "\n"
               << tifftest::internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/* Two samples of 57 bits together in strips are read, and then no routine
 * which moves them has a case. */
TEST(TiffcropDeepRefused, SelectionsAndRotations)
{
    Files files;
    const std::string in = written(files, deep(57, 16, 8, 2));
    const std::string out = files.other("out.tif");
    const std::string composite = "Unsupported bit depth 57";
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-z", "1,1,8,8"},
          std::vector<std::string>{"-E", "left", "-X", "8"}})
    {
        EXPECT_TRUE(refuses(options, in, out,
                            said("extractCompositeRegions", composite) +
                                said("main", "Unable to process image "
                                             "selections")));
    }
    EXPECT_TRUE(
        refuses({"-z", "1,1,8,8", "-e", "divided"}, in, out,
                said("extractSeparateRegion", composite) +
                    said("processCropSelections",
                         "Unable to extract cropped region 0 from image")));
    for (const char *angle : {"90", "180", "270"})
    {
        SCOPED_TRACE(angle);
        EXPECT_TRUE(refuses(
            {"-R", angle}, in, out,
            said("rotateImage", "Unsupported bit depth 57") +
                said("createCroppedImage",
                     std::string("Failed to rotate image or cropped selection "
                                 "by ") +
                         angle + " degrees")));
    }
}

/* A turn asked for by the Orientation tag is reported in the same way, and
 * the run goes on. */
TEST(TiffcropDeep, OrientationWhichCannotBeTurnedIsReported)
{
    Files files;
    toolinputs::Image image = deep(57, 16, 8, 2);
    image.entries = {
        toolinputs::shortEntry(TIFFTAG_ORIENTATION, {ORIENTATION_RIGHTTOP})};
    const ToolResult r =
        tiffcrop({}, {written(files, image), files.other("out.tif")});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(contains(
        r.errors, said("rotateImage", "Unsupported bit depth 57") +
                      said("correct_orientation", "Unable to rotate image") +
                      said("main", "Unable to correct image orientation")))
        << r.errors;
}

/* -F horiz is named "vertically" in the message about a selection.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropDeepRefused, Mirroring)
{
    Files files;
    const std::string out = files.other("out.tif");
    const std::string forty = written(files, deep(40, 16, 8));
    const std::string depth =
        said("reverseSamplesBytes", "Unsupported bit depth 40");
    EXPECT_TRUE(refuses({"-F", "horiz"}, forty, out,
                        depth + said("createCroppedImage",
                                     "Failed to mirror image or cropped "
                                     "selection vertically")));
    EXPECT_TRUE(
        refuses({"-F", "horiz", "-z", "1,1,8,8"}, forty, out,
                depth + said("processCropSelections",
                             "Failed to mirror composite regions vertically")));
    EXPECT_TRUE(
        refuses({"-F", "horiz", "-z", "1,1,8,8", "-e", "divided"}, forty, out,
                depth + said("processCropSelections",
                             "Failed to mirror crop region vertically")));
    EXPECT_TRUE(refuses({"-F", "horiz"}, written(files, deep(41, 16, 8)), out,
                        said("mirrorImage", "Unsupported bit depth 41")));
    /* A pixel of 5 samples of 64 bits has more bytes than the routine can
     * exchange. */
    EXPECT_TRUE(
        refuses({"-F", "horiz"}, written(files, deep(64, 16, 8, 5)), out,
                said("reverseSamplesBytes", "bytes_per_pixel too large")));
}

/* ------------------------- garbled samples ------------------------- */

/* Two rows of three samples of 33 bits are not the image after being split
 * into a plane, or read from one and written as a plane or contiguous, with
 * status 0 and no sanitizer report.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropDeep, SomeDepthsAboveThirtyTwoAreGarbled)
{
    /* Output observed from the tool, the same for each conversion of the 26
     * bytes: the eighth of the second row and the last differ. */
    const toolinputs::Bytes observed = {
        0x13, 0x5c, 0xa5, 0xee, 0x37, 0x80, 0xc9, 0x12, 0x5b,
        0xa4, 0xed, 0x36, 0x60, 0xc8, 0x11, 0x5a, 0xa3, 0xec,
        0x35, 0x7e, 0xc7, 0x10, 0x59, 0xa2, 0xeb, 0x20};
    struct Case
    {
        uint16_t planar;
        std::vector<std::string> options;
    };
    Files files;
    const std::string out = files.other("out.tif");
    for (const Case &c : {Case{PLANARCONFIG_CONTIG, {"-s", "-p", "separate"}},
                          Case{PLANARCONFIG_SEPARATE, {"-s"}},
                          Case{PLANARCONFIG_SEPARATE, {"-s", "-p", "contig"}}})
    {
        SCOPED_TRACE(c.planar);
        const toolinputs::Image image = deep(33, 3, 2, 1, c.planar);
        const ToolResult r = tiffcrop(c.options, {written(files, image), out});
        EXPECT_EQ(r.exitCode, 0) << r.errors;
        const toolinputs::Bytes got = stored(out);
        EXPECT_NE(got, image.data);
        EXPECT_EQ(got, observed);
    }
}

/* The same for contiguous tiles of 35 bits.  The first of the 16 rows of 70
 * bytes is output observed from the tool.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropDeep, ContiguousTilesOfThirtyFiveBitsAreGarbled)
{
    /* Output observed from the tool. */
    const toolinputs::Bytes observed = {
        0x13, 0x5c, 0xa5, 0xee, 0x37, 0x80, 0xc9, 0x12, 0x5b, 0xa4, 0xed, 0x36,
        0x7f, 0x48, 0x11, 0x5a, 0xa3, 0xec, 0x35, 0x7e, 0xc7, 0x10, 0x59, 0xa2,
        0xeb, 0x34, 0x3d, 0xc6, 0x0f, 0x58, 0xa1, 0xea, 0x33, 0x7c, 0xc5, 0x0e,
        0x57, 0xa0, 0xe9, 0x32, 0x7b, 0xc4, 0x0d, 0x56, 0x9f, 0xe8, 0x31, 0x7a,
        0x43, 0x0c, 0x55, 0x9e, 0x07, 0x30, 0x79, 0xc2, 0x01, 0x54, 0x9d, 0xe6,
        0x00, 0x38, 0xc1, 0x0a, 0x00, 0x04, 0xe5, 0x2e, 0x00, 0x00};
    Files files;
    const std::string out = files.other("out.tif");
    const toolinputs::Image image =
        deep(35, 16, 16, 1, PLANARCONFIG_CONTIG, true);
    const ToolResult r = tiffcrop({"-s"}, {written(files, image), out});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    const toolinputs::Bytes got = stored(out);
    ASSERT_EQ(got.size(), image.data.size());
    const toolinputs::Bytes row(got.begin(), got.begin() + 70);
    EXPECT_NE(row,
              toolinputs::Bytes(image.data.begin(), image.data.begin() + 70));
    EXPECT_EQ(row, observed);
}

/* ------------------- places the sanitizers report ------------------- */

/* Convert @p image with @p options and require no sanitizer report and the
 * samples which were read: what a fixed tool must write. */
void convertsDeep(const toolinputs::Image &image,
                  const std::vector<std::string> &options)
{
    Files files;
    const std::string out = files.other("out.tif");
    const ToolResult r = tiffcrop(options, {written(files, image), out});
    EXPECT_FALSE(contains(r.errors, "runtime error")) << r.errors;
    EXPECT_FALSE(contains(r.errors, "AddressSanitizer")) << r.errors;
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(stored(out), image.data);
}

/*   tiffcrop -s -p separate in.tif out.tif
 * 34 bits, one sample in strips, 64 by 2.  tiffcrop.c:4524:65: runtime error:
 * shift exponent too large, in extractContigSamples32bits().
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropDeep, DISABLED_ThirtyFourBitsSplitIntoPlanes)
{
    convertsDeep(deep(34, 64, 2), {"-s", "-p", "separate"});
}

/*   tiffcrop -s in.tif out.tif
 * 37 bits, one sample in a tile of 16 by 16.  tiffcrop.c:5037:65, in
 * extractContigSamplesShifted32bits().
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropDeep, DISABLED_ThirtySevenBitsInContiguousTiles)
{
    convertsDeep(deep(37, 16, 16, 1, PLANARCONFIG_CONTIG, true), {"-s"});
}

/*   tiffcrop -s in.tif out.tif
 * 34 bits, one separate plane in strips, 64 by 2.  tiffcrop.c:6014:65, in
 * combineSeparateSamples32bits().
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropDeep, DISABLED_ThirtyFourBitsOfAPlaneInStrips)
{
    convertsDeep(deep(34, 64, 2, 1, PLANARCONFIG_SEPARATE), {"-s"});
}

/*   tiffcrop -s in.tif out.tif
 * 37 bits, one separate plane in a tile.  tiffcrop.c:6724:65, in
 * combineSeparateTileSamples32bits().
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropDeep, DISABLED_ThirtySevenBitsOfAPlaneInTiles)
{
    convertsDeep(deep(37, 16, 16, 1, PLANARCONFIG_SEPARATE, true), {"-s"});
}

/* A plain build refuses to write the next two depths, so what a fixed tool
 * must do is what that build does, without a report: refuse the depth.  A
 * tool which comes to write them must change the test. */
void refusesDeep(const toolinputs::Image &image, const std::string &depth)
{
    Files files;
    const ToolResult r =
        tiffcrop({"-s"}, {written(files, image), files.other("out.tif")});
    EXPECT_FALSE(contains(r.errors, "runtime error")) << r.errors;
    EXPECT_FALSE(contains(r.errors, "AddressSanitizer")) << r.errors;
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(r.errors, "Unsupported bit depth: " + depth))
        << r.errors;
}

/*   tiffcrop -s in.tif out.tif
 * 59 bits, one separate plane in a tile.  tiffcrop.c:6682:51, a wrapped shift
 * count.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropDeep, DISABLED_FiftyNineBitsOfAPlaneInTiles)
{
    refusesDeep(deep(59, 16, 16, 1, PLANARCONFIG_SEPARATE, true), "59");
}

/*   tiffcrop -s in.tif out.tif
 * 63 bits, one separate plane in strips (59 and 61 to 63 bits).
 * tiffcrop.c:5972:51: runtime error: unsigned integer overflow: 57 - 63
 * cannot be represented in type 'uint32_t' (the count of a shift).
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropDeep, DISABLED_SixtyThreeBitsOfAPlaneInStrips)
{
    refusesDeep(deep(63, 16, 2, 1, PLANARCONFIG_SEPARATE), "63");
}

} // namespace
