/*
 * The tags which raw2tiff (tools/raw2tiff.c) writes: the photometric
 * interpretation of -p, the number of samples of -b, and the images which
 * these describe wrongly.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_raw2tiff.h"

namespace
{

using namespace raw2tifftool;

TEST(Raw2TiffTags, EveryTagOfAPlainImage)
{
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert(greyRamp(), {"-c", "none", "-w", "16", "-l", "4"})));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGEWIDTH), 16U);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGELENGTH), 4U);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_UINT);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_ROWSPERSTRIP), 4U);
}

struct PhotometricCase
{
    const char *name;
    const char *value;
    uint16_t photometric;
    uint32_t bands;
};

class Raw2TiffPhotometric : public testing::TestWithParam<PhotometricCase>
{
};

/* The names of -p are matched as prefixes.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Raw2TiffPhotometric, IsSetFromTheName)
{
    const PhotometricCase &c = GetParam();
    const Bytes input = counting(size_t{2} * 2 * c.bands);
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert(input, plain({"-w", "2", "-l", "2", "-b",
                                    std::to_string(c.bands), "-p", c.value}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), c.photometric);
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{2, 2, c.bands}));
    EXPECT_EQ(rows(files.out), input);
}

INSTANTIATE_TEST_SUITE_P(
    Names, Raw2TiffPhotometric,
    testing::Values(
        PhotometricCase{"MinIsWhite", "miniswhite", PHOTOMETRIC_MINISWHITE, 1},
        PhotometricCase{"MinIsBlack", "minisblack", PHOTOMETRIC_MINISBLACK, 1},
        PhotometricCase{"MinIsWhiteLonger", "miniswhitest",
                        PHOTOMETRIC_MINISWHITE, 1},
        PhotometricCase{"Rgb", "rgb", PHOTOMETRIC_RGB, 3},
        PhotometricCase{"RgbLonger", "rgbx", PHOTOMETRIC_RGB, 3},
        PhotometricCase{"Cmyk", "cmyk", PHOTOMETRIC_SEPARATED, 4},
        PhotometricCase{"CieLab", "cielab", PHOTOMETRIC_CIELAB, 3},
        PhotometricCase{"IccLab", "icclab", PHOTOMETRIC_ICCLAB, 3},
        PhotometricCase{"ItuLab", "itulab", PHOTOMETRIC_ITULAB, 3}),
    [](const testing::TestParamInfo<PhotometricCase> &info)
    { return info.param.name; });

/* -p is not checked against -b.  A photometric interpretation of one sample
 * and three bands, or the reverse, is written as asked for, and no
 * ExtraSamples tag says what the other samples are.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffTags, PhotometricIsNotCheckedAgainstTheBands)
{
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert(counting(12), plain({"-w", "2", "-l", "2", "-b", "3"}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{2, 2, 3}));
    EXPECT_EQ(extraSamples(files.out), 0);
    EXPECT_TRUE(quiet(files.convert(
        counting(4), plain({"-w", "2", "-l", "2", "-p", "rgb"}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{2, 2, 1}));
}

TEST(Raw2TiffTags, TheLargestNumberOfBandsIsWritten)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        counting(65535), plain({"-w", "1", "-l", "1", "-b", "65535"}))));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{1, 1, 65535}));
    EXPECT_EQ(rows(files.out), counting(65535));
}

/* The number of bands is given to a tag of 16 bits.  65536 is refused by the
 * library, and the tool continues and succeeds with a file of one sample
 * which holds the first byte of the row only.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffTags, SixtyFiveThousandFiveHundredAndThirtySixBandsSucceed)
{
    const Files files;
    const ToolResult result = files.convert(
        counting(65536), plain({"-w", "1", "-l", "1", "-b", "65536"}));
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(
        contains(result.errors, "Bad value 0 for \"SamplesPerPixel\" tag."))
        << result.errors;
    ASSERT_TRUE(fileExists(files.out));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{1, 1, 1}));
    EXPECT_EQ(rows(files.out), (Bytes{1}));
}

/* 65537 wraps to 1 without any message.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffTags, SixtyFiveThousandFiveHundredAndThirtySevenBandsBecomeOne)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        counting(65537), plain({"-w", "1", "-l", "1", "-b", "65537"}))));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{1, 1, 1}));
    EXPECT_EQ(rows(files.out), (Bytes{1}));
}

/* Uncompressed YCbCr is written with the library's default subsampling of
 * 2 x 2, while the input holds every sample.  The library takes the first
 * half of each row, so the other half of the input is lost.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffTags, UncompressedYCbCrLosesHalfTheInput)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(counting(48), plain({"-w", "4", "-l", "4", "-b",
                                                 "3", "-p", "ycbcr"}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{4, 4, 3}));
    EXPECT_EQ(rawStrip(files.out),
              (Bytes{1,  2,  3,  4,  5,  6,  13, 14, 15, 16, 17, 18,
                     25, 26, 27, 28, 29, 30, 37, 38, 39, 40, 41, 42}));
}

} // namespace
