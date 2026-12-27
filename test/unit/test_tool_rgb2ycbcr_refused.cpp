/*
 * Tests of the inputs which rgb2ycbcr refuses or cannot read, and of what is
 * left in the output when it fails part way.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_rgb2ycbcr.h"

using namespace rgb2ycbcrtool;
using tifftest::directoryCount;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::runTool;

namespace
{

/* The function which reports a read error, and the position it gives, depend
 * on whether libtiff maps the input. */
const char *const kReadError = "Read error ";

/* A 2 by 2 image of 32-bit samples, which the RGBA reader refuses. */
Image wideSamples()
{
    Image image = rgbImage(2, 2, Bytes{});
    image.bits = 32;
    return image;
}

/* A 4 by 4 image of rows of different greys, one row to a strip, the strip
 * @p bad of which cannot be read. */
Image damaged(int bad)
{
    Bytes rgb(48);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = static_cast<uint8_t>((i / 12) * 60 + 10);
    }
    return truncated(rgbImage(4, 4, rgb), bad);
}

/* The data of damaged() converted without subsampling, the row @p black of
 * it black. */
Bytes damagedData(uint32_t black)
{
    Bytes rgb(48);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        const size_t row = i / 12;
        rgb[i] = static_cast<uint8_t>(row == black ? 0 : row * 60 + 10);
    }
    return convert(rgb, 4, 4, {1, 1, 1});
}

} // namespace

TEST(Rgb2YCbCrRefused, SamplesOfThirtyTwoBits)
{
    const Files files;
    EXPECT_TRUE(failsWith(files.convert(wideSamples()), 1,
                          "can not handle images with 32-bit samples"));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Rgb2YCbCrRefused, RgbWithTwoSamples)
{
    const Files files;
    Image image = greyImage(2, 2, Bytes{}, PHOTOMETRIC_RGB);
    image.samples = 2;
    EXPECT_TRUE(failsWith(files.convert(image), 1,
                          "Sorry, can not handle RGB image with "
                          "Color channels=2"));
    EXPECT_FALSE(fileExists(files.out));
}

/* Too many pixels for the raster which is needed. */
TEST(Rgb2YCbCrRefused, ImplausiblyLargeImage)
{
    const Files files;
    Image image = rgbImage(65536, 65536, Bytes(16));
    EXPECT_TRUE(failsWith(files.convert(image), 1,
                          "can't allocate buffer for raster of "
                          "65536x65536 size"));
    EXPECT_FALSE(fileExists(files.out));
}

/* An image of no rows is refused by libtiff when it is opened. */
TEST(Rgb2YCbCrRefused, ImageOfNoRows)
{
    const Files files;
    Image image = rgbImage(4, 4, Bytes(48));
    image.entries = {longEntry(TIFFTAG_IMAGELENGTH, {0})};
    EXPECT_TRUE(
        failsWith(files.convert(image), 1, "Cannot handle zero number of"));
    EXPECT_FALSE(fileExists(files.out));
}

/* A file with a header and no directory fails the run without a message:
 * TIFFOpen() reports nothing.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Rgb2YCbCrRefused, FileWithoutADirectoryFailsSilently)
{
    const Files files;
    tifftest::writeBytes(files.in, {'I', 'I', 42, 0, 0, 0, 0, 0});
    EXPECT_TRUE(ranExactly(files.run(), 1, "", ""));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Rgb2YCbCrRefused, SecondDirectoryWhichCannotBeConverted)
{
    const Files files;
    files.write({rgbImage(4, 2, pattern(4, 2)), wideSamples()});
    EXPECT_TRUE(failsWith(files.run(uncompressed()), 1, "32-bit samples"));
    EXPECT_FALSE(fileExists(files.out));
}

/* The output, although it existed before the run, is removed when a later
 * input fails. */
TEST(Rgb2YCbCrRefused, FailingSecondInputRemovesAnExistingOutput)
{
    tifftest::ScratchNames names("tool_rgb2ycbcr_");
    const std::string good = names.name("good.tif");
    const std::string bad = names.name("bad.tif");
    const std::string out = names.name("out.tif");
    tifftest::writeBytes(good, fileBytes({rgbImage(4, 2, pattern(4, 2))}));
    tifftest::writeBytes(bad, fileBytes({wideSamples()}));
    ASSERT_TRUE(tifftest::writeTextFile(out, "not a TIFF file"));
    EXPECT_TRUE(failsWith(runTool("rgb2ycbcr", {"-c", "none", good, bad, out}),
                          1, "32-bit samples"));
    EXPECT_FALSE(fileExists(out));
}

/* A second directory which cannot be read ends the input, and the run
 * succeeds with the directories before it.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Rgb2YCbCrRefused, UnreadableSecondDirectoryIsDropped)
{
    const Files files;
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    toolinputs::addImage(raw, rgbImage(4, 2, pattern(4, 2)));
    /* The offset of the one directory, from the header. */
    uint32_t first = 0;
    for (int i = 0; i < 4; i++)
    {
        first |= uint32_t{raw.bytes()[4 + static_cast<size_t>(i)]} << (8 * i);
    }
    raw.setNextIfd(first, 0x7FFFFFF0U);
    tifftest::writeBytes(files.in, raw.bytes());
    EXPECT_TRUE(
        failsWith(files.run(uncompressed()), 0, "Failed to read directory"));
    EXPECT_EQ(directoryCount(files.out), 1U);
    EXPECT_EQ(clumps(files.out), convert(pattern(4, 2), 4, 2, {}));
}

/* The first strip of an image which cannot be read fails the run. */
TEST(Rgb2YCbCrRefused, FirstRowWhichCannotBeRead)
{
    const Files files;
    EXPECT_TRUE(failsWith(
        files.convert(damaged(0), uncompressed({"-h", "1", "-v", "1"})), 1,
        kReadError));
    EXPECT_FALSE(fileExists(files.out));
}

/* A later strip which cannot be read is reported, but the run succeeds, with
 * that row black.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Rgb2YCbCrRefused, LaterRowsWhichCannotBeReadAreBlack)
{
    const Files files;
    for (const int bad : {1, 3})
    {
        const ToolResult result = files.convert(
            damaged(bad), uncompressed({"-h", "1", "-v", "1", "-r", "1"}));
        EXPECT_TRUE(failsWith(result, 0, kReadError)) << bad;
        EXPECT_EQ(clumps(files.out), damagedData(static_cast<uint32_t>(bad)))
            << bad;
    }
}
