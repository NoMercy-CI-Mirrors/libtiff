/*
 * In-process tests of tools/tiffcmp/compare.c: the comparison of scanlines
 * and of the current directories of two files held in memory.
 */

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcmp_internals.h"

using tiffcmpinternals::capture;
using tiffcmpinternals::Image;
using tiffcmpinternals::Inputs;
using tiffcmpinternals::Output;
using tiffcmpinternals::TiffcmpState;
using tiffcmptool::Bytes;
using tiffcmptool::differs;
using tiffcmptool::shortEntry;

namespace
{

/* -------------------------------------------------------------------- */
/* The scanline comparisons                                              */

using TiffcmpInternalsScanline = TiffcmpState;

void geometry(uint32_t width, uint16_t bits, uint16_t samples,
              uint16_t format = SAMPLEFORMAT_UINT)
{
    tiffcmp_stopondiff = 0; /* list every difference */
    tiffcmp_imagewidth = width;
    tiffcmp_bitspersample = bits;
    tiffcmp_samplesperpixel = samples;
    tiffcmp_sampleformat = format;
}

/* ContigCompare() of row 0 on two buffers of any sample type. */
template <typename T>
Output contig(int sample, std::vector<T> first, std::vector<T> second,
              int expected = 0)
{
    int value = -2;
    const Output output = capture(
        [&]
        {
            value = tiffcmp_ContigCompare(
                sample, 0, reinterpret_cast<unsigned char *>(first.data()),
                reinterpret_cast<unsigned char *>(second.data()),
                static_cast<tsize_t>(first.size()) *
                    static_cast<tsize_t>(sizeof(T)));
        });
    EXPECT_EQ(value, expected);
    return output;
}

TEST_F(TiffcmpInternalsScanline, TheDepthsAndFormatsWhichAreCompared)
{
    for (const uint16_t format :
         {SAMPLEFORMAT_UINT, SAMPLEFORMAT_INT, SAMPLEFORMAT_IEEEFP,
          SAMPLEFORMAT_VOID, SAMPLEFORMAT_COMPLEXINT,
          SAMPLEFORMAT_COMPLEXIEEEFP})
    {
        tiffcmp_sampleformat = format;
        for (const uint16_t bits : {1, 2, 4, 8, 16})
        {
            tiffcmp_bitspersample = bits;
            EXPECT_TRUE(tiffcmp_ContigSupported()) << bits << " " << format;
        }
        for (const uint16_t bits : {0, 3, 12, 24, 64, 128})
        {
            tiffcmp_bitspersample = bits;
            EXPECT_FALSE(tiffcmp_ContigSupported()) << bits << " " << format;
        }
        tiffcmp_bitspersample = 32;
        EXPECT_EQ(tiffcmp_ContigSupported() != 0,
                  format == SAMPLEFORMAT_UINT || format == SAMPLEFORMAT_INT ||
                      format == SAMPLEFORMAT_IEEEFP)
            << format;
    }
}

TEST_F(TiffcmpInternalsScanline, EqualScanlinesPrintNothing)
{
    /* Even of a depth which cannot be compared. */
    geometry(4, 24, 1);
    const Output output = contig<uint8_t>(-1, Bytes(12, 7), Bytes(12, 7));
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffcmp_differences, 0);
}

TEST_F(TiffcmpInternalsScanline, EightBitSamples)
{
    geometry(2, 8, 3);
    const Output output =
        contig<uint8_t>(-1, {1, 2, 3, 4, 5, 6}, {1, 2, 9, 4, 8, 6});
    EXPECT_EQ(output.out,
              differs(0, 0, 2, "03", "09") + differs(0, 1, 1, "05", "08"));
    EXPECT_EQ(tiffcmp_differences, 1);
}

/* For one sample of a separate file, the line holds that sample only. */
TEST_F(TiffcmpInternalsScanline, TheSampleOfAPlaneIsNamed)
{
    geometry(2, 8, 3);
    EXPECT_EQ(contig<uint8_t>(2, {1, 2}, {1, 7}).out,
              differs(0, 1, 2, "02", "07"));
}

TEST_F(TiffcmpInternalsScanline, OneBitSamples)
{
    geometry(8, 1, 1);
    /* See issue #1322.  A byte which
     * differs is listed again from each of its pixels: only pixel 0 differs
     * here. */
    std::string expected;
    for (uint32_t pixel = 0; pixel < 8; pixel++)
    {
        expected += differs(0, pixel, 0, "1", "0");
    }
    EXPECT_EQ(contig<uint8_t>(-1, {0x80}, {0x00}).out, expected);
}

/* The wide samples are printed in the host's own values. */
TEST_F(TiffcmpInternalsScanline, SixteenBitSamples)
{
    geometry(2, 16, 2);
    /* See issue #1322.  With all the
     * samples of a pixel in the line, each is called sample 0. */
    EXPECT_EQ(contig<uint16_t>(-1, {1, 2, 3, 4}, {1, 0x1234, 3, 4}).out,
              differs(0, 0, 0, "0002", "1234"));
    EXPECT_EQ(contig<uint16_t>(1, {1, 2}, {1, 5}).out,
              differs(0, 1, 1, "0002", "0005"));
}

TEST_F(TiffcmpInternalsScanline, ThirtyTwoBitIntegers)
{
    for (const uint16_t format : {SAMPLEFORMAT_UINT, SAMPLEFORMAT_INT})
    {
        geometry(2, 32, 1, format);
        EXPECT_EQ(contig<uint32_t>(-1, {1, 2}, {1, 0xfffffffeU}).out,
                  differs(0, 1, 0, "00000002", "fffffffe"))
            << format;
    }
}

TEST_F(TiffcmpInternalsScanline, FloatingPointSamplesCompareByBits)
{
    geometry(3, 32, 1, SAMPLEFORMAT_IEEEFP);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<float> first = {nan, 0.0F, 1.5F};
    const std::vector<float> second = {nan, -0.0F, 2.5F};
    EXPECT_EQ(contig<float>(-1, first, second).out,
              differs(0, 1, 0, "0", "-0") + differs(0, 2, 0, "1.5", "2.5"));
}

TEST_F(TiffcmpInternalsScanline, AnUnsupportedSampleFormat)
{
    geometry(1, 32, 1, SAMPLEFORMAT_VOID);
    const Output output = contig<uint32_t>(-1, {1}, {2}, -1);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "Sample format 4 is not supported.\n");
}

TEST_F(TiffcmpInternalsScanline, AnUnsupportedDepth)
{
    geometry(1, 24, 1);
    const Output output = contig<uint8_t>(-1, Bytes(3, 1), Bytes(3, 2), -1);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "Bit depth 24 is not supported.\n");
}

/* A line which holds fewer bytes than its samples is not read. */
TEST_F(TiffcmpInternalsScanline, AShortLineIsNotRead)
{
    geometry(4, 8, 3);
    EXPECT_EQ(contig<uint8_t>(-1, Bytes(6, 1), Bytes(6, 2)).out,
              "Scanline 0: differs, samples not compared (6 bytes, 12 "
              "needed)\n");
    EXPECT_EQ(tiffcmp_differences, 1);
}

/* SeparateCompare() of the line of sample 1 of three against the contiguous
 * line of two pixels. */
Output separate(int reversed, Bytes contigLine, Bytes plane)
{
    geometry(2, 8, 3);
    int value = -2;
    const Output output = capture(
        [&]
        {
            value = tiffcmp_SeparateCompare(reversed, 1, 4, contigLine.data(),
                                            plane.data());
        });
    EXPECT_EQ(value, 0);
    return output;
}

TEST_F(TiffcmpInternalsScanline, AContiguousLineAgainstAPlane)
{
    const Bytes line = {1, 2, 3, 4, 5, 6};
    EXPECT_EQ(separate(0, line, {2, 5}).out, "");
    EXPECT_EQ(tiffcmp_differences, 0);
    EXPECT_EQ(separate(0, line, {2, 9}).out, differs(4, 1, 1, "05", "09"));
    /* The values are printed with the first file's first. */
    EXPECT_EQ(separate(1, line, {2, 9}).out, differs(4, 1, 1, "09", "05"));
    EXPECT_EQ(tiffcmp_differences, 1);
}

TEST_F(TiffcmpInternalsScanline, AFileWhichEndsEarly)
{
    EXPECT_EQ(capture([] { tiffcmp_leof("a.tif", 3, -1); }).out,
              "a.tif: EOF at scanline 3\n");
    EXPECT_EQ(tiffcmp_differences, 1);
    EXPECT_EQ(capture([] { tiffcmp_leof("b.tif", 0, 2); }).out,
              "b.tif: EOF at scanline 0, sample 2\n");
    EXPECT_EQ(tiffcmp_comparefailed, 0);
}

/* -------------------------------------------------------------------- */
/* The comparison of two directories                                     */

using TiffcmpInternalsDirectory = TiffcmpState;

/* Compare the current directories, listing every difference and going on
 * after differing tags. */
struct Compared
{
    int value;
    Output output;
};

Compared compare(const Inputs &files)
{
    tiffcmp_stopondiff = 0;
    int value = -1;
    const Output output =
        capture([&] { value = tiffcmp_tiffcmp(files.a.get(), files.b.get()); });
    return {value, output};
}

/* A 2 by 2 image of three 8-bit samples. */
Image rgb(uint16_t planar, const Bytes &data)
{
    Image image;
    image.width = 2;
    image.samples = 3;
    image.photometric = PHOTOMETRIC_RGB;
    image.planar = planar;
    image.data = data;
    return image;
}

/* The pixels as contiguous and as separate planes, with the last sample of
 * the last pixel given. */
Bytes contigPixels(uint8_t last = 11)
{
    return {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, last};
}
Bytes separatePixels(uint8_t last = 11)
{
    return {0, 3, 6, 9, 1, 4, 7, 10, 2, 5, 8, last};
}

void expectDirectory(const Image &first, const Image &second,
                     const std::string &out, int differences)
{
    const Inputs files({first}, {second});
    const Compared compared = compare(files);
    EXPECT_EQ(compared.value, 1);
    EXPECT_EQ(compared.output.out, out);
    EXPECT_EQ(compared.output.err, "");
    EXPECT_EQ(tiffcmp_differences, differences);
    EXPECT_EQ(tiffcmp_comparefailed, 0);
}

TEST_F(TiffcmpInternalsDirectory, EachPairOfPlanarConfigurations)
{
    tiffcmp_stoponfirsttag = 0;
    const Image contig = rgb(PLANARCONFIG_CONTIG, contigPixels());
    const Image contigChanged = rgb(PLANARCONFIG_CONTIG, contigPixels(99));
    const Image separate = rgb(PLANARCONFIG_SEPARATE, separatePixels());
    const Image separateChanged =
        rgb(PLANARCONFIG_SEPARATE, separatePixels(99));
    const std::string line = differs(1, 1, 2, "0b", "63");

    expectDirectory(contig, contig, "", 0);
    expectDirectory(contig, contigChanged, line, 1);
    tiffcmp_differences = 0;
    expectDirectory(separate, separate, "", 0);
    expectDirectory(separate, separateChanged, line, 1);
    tiffcmp_differences = 0;
    expectDirectory(contig, separateChanged,
                    "PlanarConfiguration: 1 2\n" + line, 1);
    tiffcmp_differences = 0;
    expectDirectory(separate, contigChanged,
                    "PlanarConfiguration: 2 1\n" + line, 1);
}

TEST_F(TiffcmpInternalsDirectory, TheGeometryIsThatOfTheFirstFile)
{
    /* The second file differs in ImageLength and SampleFormat, which only
     * with -t leave the comparison to go on to the data.  A different
     * BitsPerSample, SamplesPerPixel or ImageWidth ends it before the
     * geometry is read. */
    tiffcmp_stoponfirsttag = 0;
    Image image = rgb(PLANARCONFIG_CONTIG, contigPixels());
    image.format = SAMPLEFORMAT_INT;
    Image longer = image;
    longer.format = SAMPLEFORMAT_UINT;
    longer.length = 3;
    longer.data = Bytes(18, 0);
    std::copy(image.data.begin(), image.data.end(), longer.data.begin());
    const Inputs files({image}, {longer});
    EXPECT_EQ(compare(files).value, 1);
    EXPECT_EQ(tiffcmp_imagewidth, 2U);
    EXPECT_EQ(tiffcmp_imagelength, 2U);
    EXPECT_EQ(tiffcmp_bitspersample, 8);
    EXPECT_EQ(tiffcmp_samplesperpixel, 3);
    EXPECT_EQ(tiffcmp_sampleformat, SAMPLEFORMAT_INT);
}

/*
 * See issue #1322.  A difference of
 * BitsPerSample, SamplesPerPixel or ImageWidth ends the comparison, whatever
 * -t says, although the help says that -t lists every tag difference.
 */
TEST_F(TiffcmpInternalsDirectory, ADifferentGeometryEndsTheComparison)
{
    tiffcmp_stoponfirsttag = 0;
    Image wide;
    wide.width = 8;
    Image deep;
    deep.bits = 16;
    Image many;
    many.samples = 2;
    const std::pair<Image, std::string> cases[] = {
        {wide, "ImageWidth: 4 8\n"},
        {deep, "BitsPerSample: 8 16\n"},
        {many, "SamplesPerPixel: 1 2\n"}};
    for (const auto &[second, out] : cases)
    {
        const Inputs files({Image{}}, {second});
        const Compared compared = compare(files);
        EXPECT_EQ(compared.value, 0) << out;
        EXPECT_EQ(compared.output.out, out);
    }
    EXPECT_EQ(tiffcmp_comparefailed, 0);
}

/* Differing tags end the comparison of one directory, and not the walk. */
TEST_F(TiffcmpInternalsDirectory, ADifferentTagSkipsTheData)
{
    Image turned;
    turned.data = Bytes(8, 1);
    turned.entries = {shortEntry(TIFFTAG_ORIENTATION, {3})};
    Image upright;
    upright.entries = {shortEntry(TIFFTAG_ORIENTATION, {1})};
    const Inputs files({upright}, {turned});
    const Compared compared = compare(files);
    EXPECT_EQ(compared.value, 1);
    EXPECT_EQ(compared.output.out, "Orientation: 1 3\n");
}

void expectRefused(const Image &first, const Image &second,
                   const std::string &out, const std::string &err)
{
    tiffcmp_comparefailed = 0;
    const Inputs files({first}, {second});
    const Compared compared = compare(files);
    EXPECT_EQ(compared.value, 0);
    EXPECT_EQ(compared.output.out, out);
    EXPECT_EQ(compared.output.err, err);
    EXPECT_EQ(tiffcmp_comparefailed, 1);
}

TEST_F(TiffcmpInternalsDirectory, RefusedLayouts)
{
    tiffcmp_stoponfirsttag = 0;
    Image contig = rgb(PLANARCONFIG_CONTIG, {});
    contig.bits = 16;
    Image separate = rgb(PLANARCONFIG_SEPARATE, {});
    separate.bits = 16;
    expectRefused(contig, separate, "PlanarConfiguration: 1 2\n",
                  "Can't handle different planar configuration w/ different "
                  "bits/sample\n");
    Image bit;
    bit.width = 16;
    bit.bits = 1;
    Image bitSeparate = bit;
    bitSeparate.planar = PLANARCONFIG_SEPARATE;
    expectRefused(bit, bitSeparate, "PlanarConfiguration: 1 2\n",
                  "Inconsistent scanline size for mixed planar "
                  "configuration\n");
    /* Subsampled and not: the same configuration, other scanline sizes. */
    Image sampled = rgb(PLANARCONFIG_CONTIG, Bytes(12));
    sampled.photometric = PHOTOMETRIC_YCBCR;
    sampled.entries = {shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {2, 2})};
    Image full = rgb(PLANARCONFIG_CONTIG, {});
    full.photometric = PHOTOMETRIC_YCBCR;
    full.entries = {shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1})};
    expectRefused(sampled, full, "",
                  "Inconsistent scanline size for files with the same planar "
                  "configuration\n");
}

/*
 * See issue #1322.  A scanline which cannot
 * be read is reported as a difference (status 1), not as a failure of the
 * comparison (status 2).
 */
TEST_F(TiffcmpInternalsDirectory, AReadErrorInEachPlanarCombination)
{
    tiffcmp_stoponfirsttag = 0;
    const Image contig = rgb(PLANARCONFIG_CONTIG, contigPixels());
    const Image separate = rgb(PLANARCONFIG_SEPARATE, separatePixels());
    Image badContig = contig;
    badContig.badStrip = 0;
    Image badSeparate = separate;
    badSeparate.badStrip = 1;
    const auto expectEnd =
        [](const Image &first, const Image &second, const std::string &out)
    {
        tiffcmp_differences = 0;
        const Inputs files({first}, {second});
        const Compared compared = compare(files);
        EXPECT_EQ(compared.value, 0) << out;
        EXPECT_EQ(compared.output.out, out);
        EXPECT_EQ(tiffcmp_differences, 1) << out;
        EXPECT_EQ(tiffcmp_comparefailed, 0) << out;
    };
    expectEnd(badContig, contig, "a.tif: EOF at scanline 0\n");
    expectEnd(contig, badContig, "b.tif: EOF at scanline 0\n");
    expectEnd(badSeparate, separate, "a.tif: EOF at scanline 0, sample 1\n");
    expectEnd(separate, badSeparate, "b.tif: EOF at scanline 0, sample 1\n");
    const std::string mixed = "PlanarConfiguration: 1 2\n";
    expectEnd(badContig, separate, mixed + "a.tif: EOF at scanline 0\n");
    expectEnd(contig, badSeparate,
              mixed + "b.tif: EOF at scanline 0, sample 1\n");
    const std::string swapped = "PlanarConfiguration: 2 1\n";
    expectEnd(separate, badContig, swapped + "b.tif: EOF at scanline 0\n");
    expectEnd(badSeparate, contig,
              swapped + "a.tif: EOF at scanline 0, sample 1\n");
}

/* A sample format which ContigCompare() refuses fails the comparison. */
TEST_F(TiffcmpInternalsDirectory, AnUnsupportedFormatFailsTheComparison)
{
    Image image;
    image.bits = 32;
    image.format = SAMPLEFORMAT_VOID;
    Image changed = image;
    changed.data = Bytes(32, 1);
    expectRefused(image, changed, "", "Sample format 4 is not supported.\n");
}

/*
 * See issue #1322.  A directory which
 * lacks BitsPerSample, SamplesPerPixel or SampleFormat is compared with the
 * value of the directory before it.
 */
TEST_F(TiffcmpInternalsDirectory, SamplesPerPixelIsCarriedOver)
{
    Image one;
    one.planar = PLANARCONFIG_SEPARATE;
    one.omit = {TIFFTAG_SAMPLESPERPIXEL};
    {
        const Inputs files({one}, {one});
        EXPECT_EQ(compare(files).value, 1);
        EXPECT_EQ(tiffcmp_samplesperpixel, 1);
    }
    Image three = rgb(PLANARCONFIG_SEPARATE, {});
    {
        const Inputs files({three}, {three});
        EXPECT_EQ(compare(files).value, 1);
    }
    const Inputs files({one}, {one});
    const Compared compared = compare(files);
    EXPECT_EQ(tiffcmp_samplesperpixel, 3);
    EXPECT_EQ(compared.value, 0);
    EXPECT_EQ(compared.output.out, "a.tif: EOF at scanline 0, sample 1\n");
    EXPECT_TRUE(files.a.libraryReported("Sample out of range"));
}

/* See issue #1322.  A directory without
 * BitsPerSample or SampleFormat is compared with the depth and format of the
 * directory before it. */
TEST_F(TiffcmpInternalsDirectory, DepthAndFormatAreCarriedOver)
{
    Image floats;
    floats.bits = 32;
    floats.format = SAMPLEFORMAT_IEEEFP;
    {
        const Inputs files({floats}, {floats});
        EXPECT_EQ(compare(files).value, 1);
    }
    Image bit;
    bit.width = 16;
    bit.length = 1;
    bit.bits = 1;
    bit.data = {0, 0};
    bit.omit = {TIFFTAG_BITSPERSAMPLE};
    Image changed = bit;
    changed.data = {0x80, 0};
    const Inputs files({bit}, {changed});
    const Compared compared = compare(files);
    EXPECT_EQ(tiffcmp_bitspersample, 32);
    EXPECT_EQ(tiffcmp_sampleformat, SAMPLEFORMAT_IEEEFP);
    EXPECT_EQ(compared.output.out,
              "Scanline 0: differs, samples not compared (2 bytes, 64 "
              "needed)\n");
}

} // namespace
