/*
 * The samples which raw2tiff (tools/raw2tiff/) writes for each -d type, with
 * -L, -M and -s, and for pixel and band interleaved input.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_raw2tiff.h"

namespace
{

using namespace raw2tifftool;

/* Whether the host writes TIFF files in little-endian order. */
bool hostIsLittleEndian()
{
    const uint16_t one = 1;
    unsigned char first = 0;
    std::memcpy(&first, &one, 1);
    return first == 1;
}

struct SampleCase
{
    const char *name;
    const char *type;
    size_t size;
    size_t swapped; /* the size of the samples which -s reverses */
    uint16_t format;
};

class Raw2TiffSamples : public testing::TestWithParam<SampleCase>
{
};

/* The tags and the strip of a 2 x 2 image of the type: @p strip is what
 * must be in the file, @p decoded what libtiff reads back. */
void expectImage(const std::string &path, const SampleCase &type,
                 uint16_t fillOrder, const Bytes &strip, const Bytes &decoded)
{
    ASSERT_TRUE(fileExists(path));
    EXPECT_EQ(readFile(path).substr(0, 2), hostIsLittleEndian() ? "II" : "MM");
    const Output output(path);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGEWIDTH), 2U);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), 8 * type.size);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLEFORMAT), type.format);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_FILLORDER), fillOrder);
    EXPECT_EQ(scanlines(output.tif), decoded);
    EXPECT_EQ(rawStrip(path), strip);
}

/* -M: the strip holds the input. */
TEST_P(Raw2TiffSamples, MsbToLsbStripHoldsTheInput)
{
    const SampleCase &type = GetParam();
    const Bytes input = counting(4 * type.size, 0x81);
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        input, {"-c", "none", "-M", "-w", "2", "-l", "2", "-d", type.type})));
    expectImage(files.out, type, FILLORDER_MSB2LSB, input, input);
}

/* -L, which is the default: the file has FillOrder 2 and the bits of each
 * byte of the strip are reversed, so that the samples are still those of the
 * input, whichever of the two is given.  The declared bit order of the input
 * changes only the file.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Raw2TiffSamples, LsbToMsbStripHoldsTheInputWithItsBitsReversed)
{
    const SampleCase &type = GetParam();
    const Bytes input = counting(4 * type.size, 0x81);
    for (const bool given : {true, false})
    {
        const Files files;
        std::vector<std::string> options = {"-c", "none", "-w", "2",
                                            "-l", "2",    "-d", type.type};
        if (given)
        {
            options.emplace_back("-L");
        }
        EXPECT_TRUE(quiet(files.convert(input, options)));
        expectImage(files.out, type, FILLORDER_LSB2MSB, reversedBits(input),
                    input);
    }
}

/* -s reverses the bytes of each sample before it is written, so the strip
 * holds the input with them reversed whatever the byte order of the host.
 * The bytes of a float are not reversed (the case is commented out in
 * raw2tiff_swapBytesInScanline()).
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Raw2TiffSamples, SwabReversesTheBytesOfEachSample)
{
    const SampleCase &type = GetParam();
    const Bytes input = counting(4 * type.size, 0x81);
    const Bytes expected = reversedSamples(input, type.swapped);
    const Files files;
    EXPECT_TRUE(quiet(files.convert(input, {"-c", "none", "-M", "-s", "-w", "2",
                                            "-l", "2", "-d", type.type})));
    expectImage(files.out, type, FILLORDER_MSB2LSB, expected, expected);
}

INSTANTIATE_TEST_SUITE_P(
    Types, Raw2TiffSamples,
    testing::Values(SampleCase{"Byte", "byte", 1, 1, SAMPLEFORMAT_UINT},
                    SampleCase{"Short", "short", 2, 2, SAMPLEFORMAT_UINT},
                    SampleCase{"Long", "long", 4, 4, SAMPLEFORMAT_UINT},
                    SampleCase{"SByte", "sbyte", 1, 1, SAMPLEFORMAT_INT},
                    SampleCase{"SShort", "sshort", 2, 2, SAMPLEFORMAT_INT},
                    SampleCase{"SLong", "slong", 4, 4, SAMPLEFORMAT_INT},
                    SampleCase{"Float", "float", 4, 1, SAMPLEFORMAT_IEEEFP},
                    SampleCase{"Double", "double", 8, 8, SAMPLEFORMAT_IEEEFP}),
    [](const testing::TestParamInfo<SampleCase> &info)
    { return info.param.name; });

/* The same stated byte by byte. */
TEST(Raw2TiffBytes, LsbToMsbReversesTheBitsOfEachByte)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert({0x01, 0x02, 0x03, 0x04},
                                    {"-c", "none", "-w", "4", "-l", "1"})));
    EXPECT_EQ(rawStrip(files.out), (Bytes{0x80, 0x40, 0xC0, 0x20}));
}

TEST(Raw2TiffBytes, SwabOfShortsAndDoubles)
{
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert({1, 2, 3, 4, 5, 6, 7, 8},
                      plain({"-s", "-w", "4", "-l", "1", "-d", "short"}))));
    EXPECT_EQ(rawStrip(files.out), (Bytes{2, 1, 4, 3, 6, 5, 8, 7}));
    EXPECT_TRUE(quiet(
        files.convert({1, 2, 3, 4, 5, 6, 7, 8},
                      plain({"-s", "-w", "1", "-l", "1", "-d", "double"}))));
    EXPECT_EQ(rawStrip(files.out), (Bytes{8, 7, 6, 5, 4, 3, 2, 1}));
}

struct BandCase
{
    const char *name;
    const char *type;
    size_t size;
    uint32_t bands;
};

class Raw2TiffBands : public testing::TestWithParam<BandCase>
{
};

/* A 2 x 3 image whose pixel interleaved form is counting(), and the same
 * image band sequential: every row of band 0, then every row of band 1, and
 * so on.  Both give the pixel interleaved image. */
TEST_P(Raw2TiffBands, PixelAndBandInterleavedInputsGiveOneImage)
{
    const BandCase &c = GetParam();
    constexpr size_t width = 2;
    constexpr size_t length = 3;
    const Bytes pixel = counting(width * length * c.bands * c.size);
    Bytes band(pixel.size());
    size_t at = 0;
    for (uint32_t b = 0; b < c.bands; b++)
    {
        for (size_t row = 0; row < length; row++)
        {
            for (size_t col = 0; col < width; col++)
            {
                const size_t from =
                    ((row * width + col) * c.bands + b) * c.size;
                for (size_t i = 0; i < c.size; i++)
                {
                    band[at++] = pixel[from + i];
                }
            }
        }
    }
    const Files files;
    for (const char *interleaving : {"pixel", "band"})
    {
        const bool isBand = std::string(interleaving) == "band";
        EXPECT_TRUE(quiet(files.convert(
            isBand ? band : pixel,
            plain({"-w", "2", "-l", "3", "-b", std::to_string(c.bands), "-d",
                   c.type, "-i", interleaving}))))
            << interleaving;
        EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{2, 3, c.bands}))
            << interleaving;
        EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
        EXPECT_EQ(rows(files.out), pixel) << interleaving;
    }
}

INSTANTIATE_TEST_SUITE_P(Shapes, Raw2TiffBands,
                         testing::Values(BandCase{"OneByte", "byte", 1, 1},
                                         BandCase{"ThreeBytes", "byte", 1, 3},
                                         BandCase{"FourBytes", "byte", 1, 4},
                                         BandCase{"ThreeShorts", "short", 2, 3},
                                         BandCase{"FourLongs", "long", 4, 4},
                                         BandCase{"ThreeDoubles", "double", 8,
                                                  3}),
                         [](const testing::TestParamInfo<BandCase> &info)
                         { return info.param.name; });

/* With -s and pixel interleaved input only the first "width" samples of each
 * row are reversed, not all width x bands of them.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffBytes, SwabOfPixelInterleavedBandsReversesOnlyTheFirstSamples)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(counting(24), plain({"-s", "-w", "2", "-l", "2",
                                                 "-b", "3", "-d", "short"}))));
    EXPECT_EQ(rows(files.out),
              (Bytes{2,  1,  4,  3,  5,  6,  7,  8,  9,  10, 11, 12,
                     14, 13, 16, 15, 17, 18, 19, 20, 21, 22, 23, 24}));
}

/* With band interleaved input every sample is reversed. */
TEST(Raw2TiffBytes, SwabOfBandInterleavedBandsReversesEverySample)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        counting(24), plain({"-s", "-w", "2", "-l", "2", "-b", "3", "-d",
                             "short", "-i", "band"}))));
    EXPECT_EQ(rows(files.out),
              (Bytes{2, 1, 10, 9,  18, 17, 4, 3, 12, 11, 20, 19,
                     6, 5, 14, 13, 22, 21, 8, 7, 16, 15, 24, 23}));
}

TEST(Raw2TiffBytes, TheHeaderIsSkippedForBandInput)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        {0xEE, 0xEE, 0xEE, 1, 3, 2, 4},
        plain({"-H", "3", "-w", "2", "-l", "1", "-b", "2", "-i", "band"}))));
    EXPECT_EQ(rows(files.out), (Bytes{1, 2, 3, 4}));
}

/* Bytes after the last row are not read. */
TEST(Raw2TiffBytes, ALongInputIsAccepted)
{
    const Files files;
    for (const char *interleaving : {"pixel", "band"})
    {
        EXPECT_TRUE(quiet(files.convert(
            counting(9), plain({"-w", "2", "-l", "2", "-i", interleaving}))));
        EXPECT_EQ(rows(files.out), (Bytes{1, 2, 3, 4})) << interleaving;
    }
}

} // namespace
