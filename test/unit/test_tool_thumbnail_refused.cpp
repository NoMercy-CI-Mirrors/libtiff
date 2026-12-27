/*
 * Tests of the inputs which thumbnail refuses or cannot read, and of what is
 * left in the output when it fails.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_thumbnail.h"

using namespace thumbnailtool;
using tifftest::directoryCount;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ranExactly;

namespace
{

/* The function which reports a read error, and the position it gives, depend
 * on whether libtiff maps the input. */
const char *const kReadError = "Read error ";

class ThumbnailRefused : public NeedsPackBits
{
};

/* An 8 by 2 bilevel image. */
Image small() { return bilevel(8, 2, scatter(8, 2)); }

std::string notBilevel(const std::string &path, int samples, int bits)
{
    return path + ": Not a bilevel image (" + std::to_string(samples) +
           " samples of " + std::to_string(bits) +
           " bits): only 1-bit images with one sample are supported.\n";
}

} // namespace

TEST_F(ThumbnailRefused, ImagesWhichAreNotBilevel)
{
    const std::vector<std::tuple<Image, int, int>> cases = {
        {greyImage(2, 2, Bytes{}), 1, 8},
        {greyImage(2, 2, Bytes{}, PHOTOMETRIC_MINISBLACK, 16), 1, 16},
        {greyImage(2, 2, Bytes{}, PHOTOMETRIC_MINISBLACK, 4), 1, 4},
        {rgbImage(2, 2, Bytes(12)), 3, 8}};
    const Files files;
    for (const auto &[image, samplesPerPixel, bits] : cases)
    {
        EXPECT_TRUE(ranExactly(files.convert(image), 1, "",
                               notBilevel(files.in, samplesPerPixel, bits)))
            << samplesPerPixel << " x " << bits;
        EXPECT_FALSE(fileExists(files.out));
    }
}

TEST_F(ThumbnailRefused, TwoSamplesOfOneBit)
{
    const Files files;
    Image image = small();
    image.samples = 2;
    image.data = Bytes(4);
    /* The library warns that the second sample has no meaning. */
    EXPECT_TRUE(failsWith(files.convert(image), 1, notBilevel(files.in, 2, 1)));
    EXPECT_FALSE(fileExists(files.out));
}

/* Although thumbnail can copy tiles, it reads the image by strips to make the
 * thumbnail, so a tiled image is refused.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailRefused, TiledImage)
{
    const Files files;
    Image image = tiled(bilevel(16, 16, scatter(16, 16)));
    EXPECT_TRUE(failsWith(files.convert(image), 1,
                          "Can not read scanlines from a tiled image."));
    EXPECT_FALSE(fileExists(files.out));
}

/* The widest window of a thumbnail pixel is 65535 columns. */
TEST_F(ThumbnailRefused, WidthBeyondTheScalingLimit)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(bilevel(65535, 1, Pixels(65535)), sized(1, 1))));
    EXPECT_EQ(greys(files.out), (Bytes{0}));
    EXPECT_TRUE(ranExactly(
        files.convert(bilevel(65536, 1, Pixels(65536)), sized(1, 1)), 1, "",
        "thumbnail: Image width exceeds the scaling limit.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

TEST_F(ThumbnailRefused, ImageTooLargeToHold)
{
    const Files files;
    Image image = bilevel(8, 2, scatter(8, 2));
    image.entries = {longEntry(TIFFTAG_IMAGELENGTH, {0x7FFFFFFF}),
                     longEntry(TIFFTAG_ROWSPERSTRIP, {0x7FFFFFFF})};
    EXPECT_TRUE(failsWith(files.convert(image), 1,
                          "Image is too large to fit in memory."));
    EXPECT_FALSE(fileExists(files.out));
}

/* The first, a middle and the last strip which cannot be read. */
TEST_F(ThumbnailRefused, StripWhichCannotBeRead)
{
    const Files files;
    for (const int bad : {0, 2, 3})
    {
        Image image = bilevel(8, 4, scatter(8, 4));
        image.rowsPerStrip = 1;
        image.badStrip = bad;
        EXPECT_TRUE(failsWith(files.convert(image), 1, kReadError)) << bad;
        EXPECT_FALSE(fileExists(files.out)) << bad;
    }
}

/* A directory which fails after a good one removes the whole output. */
TEST_F(ThumbnailRefused, SecondDirectoryWhichCannotBeConverted)
{
    const Files files;
    files.write({small(), greyImage(2, 2, Bytes{})});
    EXPECT_TRUE(failsWith(files.run(), 1, "Not a bilevel image"));
    EXPECT_FALSE(fileExists(files.out));
}

/* A second directory which cannot be read ends the input, and the run
 * succeeds with the directories before it.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailRefused, UnreadableSecondDirectoryIsDropped)
{
    const Files files;
    tifftest::writeBytes(files.in, unreadableSecondDirectory(small()));
    EXPECT_TRUE(
        failsWith(files.run(sized(2, 2)), 0, "Failed to read directory"));
    EXPECT_EQ(directoryCount(files.out), 1U);
    EXPECT_EQ(copiedRows(files.out), small().data);
}

/* A file with a header and no directory fails the run without a message.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailRefused, FileWithoutADirectoryFailsSilently)
{
    const Files files;
    tifftest::writeBytes(files.in, {'I', 'I', 42, 0, 0, 0, 0, 0});
    EXPECT_TRUE(ranExactly(files.run(), 1, "", ""));
    EXPECT_FALSE(fileExists(files.out));
}

/* An output which is not a regular file is not removed. */
TEST_F(ThumbnailRefused, FifoOutputIsKept)
{
    const Files files;
    if (!tifftest::makeFifo(files.out))
    {
        GTEST_SKIP() << "cannot create a FIFO";
    }
    EXPECT_TRUE(failsWith(files.convert(greyImage(2, 2, Bytes{})), 1,
                          "Not a bilevel image"));
    EXPECT_TRUE(tifftest::isFifo(files.out));
}
