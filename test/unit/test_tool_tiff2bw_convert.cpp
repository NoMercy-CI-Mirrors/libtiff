/*
 * Black-box tests of the conversion which tiff2bw does: the samples which
 * it writes for each kind of input, the inputs which it refuses, and what
 * it leaves when the input cannot be read.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tool_tiff2bw.h"

using namespace tiff2bwtool;
using tifftest::fileExists;
using tifftest::ranExactly;

namespace
{

/* What tiff2bw says when it assumes an 8-bit colour map. */
std::string assumes8(const std::string &path)
{
    return path + ": Warning, Assuming 8-bit colormap.\n";
}

/* ------------------------------ weights ------------------------------ */

/* The samples written for the eight pixels, in full. */
TEST(Tiff2BwConvertRgb, DefaultWeightsGiveTheseSamples)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(rgbImage(4, 2, eightPixels()))));
    const Bytes expected = {76, 150, 27, 255, 0, 124, 98, 1};
    EXPECT_EQ(greys(eightPixels()), expected);
    EXPECT_EQ(samples(files.out), expected);
}

/* Weights including 0 and 100, contiguous and separate.  The fixed-point
 * weights of 33, 33 and 34 sum to 255 (white gives 254) and those of 1, 1
 * and 98 to 257. */
TEST(Tiff2BwConvertRgb, EveryWeightSettingWeighsEachPixel)
{
    const std::vector<Weights> settings = {
        {30, 59, 11}, {100, 0, 0}, {0, 100, 0},  {0, 0, 100},
        {50, 25, 25}, {0, 50, 50}, {33, 33, 34}, {1, 1, 98}};
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        const Files files;
        files.write({rgbImage(4, 2, eightPixels(), planar)});
        for (const Weights &w : settings)
        {
            ASSERT_TRUE(quiet(files.run({"-R", std::to_string(w.red), "-G",
                                         std::to_string(w.green), "-B",
                                         std::to_string(w.blue)})));
            EXPECT_EQ(samples(files.out), greys(eightPixels(), w))
                << "planar " << planar << ", weights " << w.red << ' '
                << w.green << ' ' << w.blue;
        }
    }
}

/* White does not stay white when the three weights are each rounded down.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwConvertRgb, ThirtyThreeThirtyThreeThirtyFourDarkensWhite)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(rgbImage(1, 1, {255, 255, 255}),
                                    {"-R", "33", "-G", "33", "-B", "34"})));
    EXPECT_EQ(samples(files.out), Bytes{254});
}

/* ------------------------------ layouts ------------------------------ */

/* Widths of one and of an odd number, each row read and written in turn. */
TEST(Tiff2BwConvertRgb, EveryRowIsConverted)
{
    Bytes rgb(size_t{5} * 6 * 3);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = static_cast<uint8_t>(i * 37 + 11);
    }
    for (const uint32_t width : {1U, 5U})
    {
        const uint32_t length = 30 / width;
        for (const uint16_t planar :
             {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
        {
            for (const uint32_t rows : {0U, 1U})
            {
                const Files files;
                Image image = rgbImage(width, length, rgb, planar);
                image.rowsPerStrip = rows;
                ASSERT_TRUE(quiet(files.convert(image)));
                EXPECT_EQ(samples(files.out), greys(rgb))
                    << "width " << width << ", planar " << planar
                    << ", rows per strip " << rows;
            }
        }
    }
}

TEST(Tiff2BwConvertRgb, OnlyTheFirstDirectoryIsConverted)
{
    const Files files;
    const Bytes second(24, 200);
    files.write({rgbImage(4, 2, eightPixels()), rgbImage(4, 2, second)});
    ASSERT_TRUE(quiet(files.run()));
    EXPECT_EQ(tifftest::directoryCount(files.out), 1U);
    EXPECT_EQ(samples(files.out), greys(eightPixels()));
}

/* The samples of a signed image are weighed as unsigned bytes, and the
 * output is said to be signed: the first pixel, (-1, 0, 0), stored as
 * (255, 0, 0), gives 76.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwConvertRgb, SignedSamplesAreWeighedAsUnsigned)
{
    const Files files;
    Image image = rgbImage(4, 2, eightPixels());
    image.format = SAMPLEFORMAT_INT;
    ASSERT_TRUE(quiet(files.convert(image)));
    const Bytes written = samples(files.out);
    EXPECT_EQ(written, greys(eightPixels()));
    ASSERT_FALSE(written.empty());
    EXPECT_EQ(written[0], 76);
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_INT);
}

/* A palette file without a colour map and with three samples is read by
 * the library as RGB. */
TEST(Tiff2BwConvertRgb, ThreeSamplePaletteWithoutColourMapIsConvertedAsRgb)
{
    const Files files;
    Image image = rgbImage(4, 2, eightPixels());
    image.photometric = PHOTOMETRIC_PALETTE;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(tifftest::failsWith(result, 0, "treating the image as RGB"));
    EXPECT_EQ(samples(files.out), greys(eightPixels()));
}

/* ------------------------------ palette ------------------------------ */

/* Eight indices into a map, 4 by 2. */
Bytes indices() { return {0, 1, 2, 3, 127, 128, 254, 255}; }

/* The grey samples of indices() through @p map, whose values are used as
 * they are (8-bit) or scaled from 16 bits as v * 255 / 65535. */
Bytes mapped(const ColourMap &map, bool sixteen, const Weights &w = {})
{
    const Bytes in = indices();
    const auto value = [sixteen](uint32_t v)
    { return sixteen ? v * 255 / 65535 : v; };
    Bytes out(in.size());
    for (size_t i = 0; i < out.size(); i++)
    {
        out[i] = grey(value(map.red[in[i]]), value(map.green[in[i]]),
                      value(map.blue[in[i]]), w);
    }
    return out;
}

TEST(Tiff2BwConvertPalette, EightBitColourMapIsUsedAsItIsAndReported)
{
    const ColourMap map = rampMap(1, 3, 7, 256);
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        const Files files;
        Image image = paletteImage(4, 2, map, indices());
        image.planar = planar;
        EXPECT_TRUE(
            ranExactly(files.convert(image), 0, "", assumes8(files.in)));
        EXPECT_EQ(samples(files.out), mapped(map, false));
    }
}

TEST(Tiff2BwConvertPalette, SixteenBitColourMapIsScaledToEightBits)
{
    /* Entry i is (i * 257, i * 300, i * 509), modulo 65536. */
    const ColourMap map = rampMap(257, 300, 509, 65536);
    const Files files;
    ASSERT_TRUE(quiet(files.convert(paletteImage(4, 2, map, indices()))));
    EXPECT_EQ(samples(files.out), mapped(map, true));
}

/* v * 255 / 65535, truncated: 256 gives 0, 257 gives 1, 65534 gives 254
 * and 65535 gives 255. */
TEST(Tiff2BwConvertPalette, ScalingTruncates)
{
    ColourMap map = rampMap(0, 0, 0, 1);
    map.red[0] = 256;
    map.red[1] = 257;
    map.red[2] = 65534;
    map.red[3] = 65535;
    const Files files;
    ASSERT_TRUE(quiet(files.convert(paletteImage(4, 1, map, {0, 1, 2, 3}),
                                    {"-R", "100", "-G", "0", "-B", "0"})));
    EXPECT_EQ(samples(files.out), (Bytes{0, 1, 254, 255}));
}

/* A single value of 256 or more, in any of the three tables and at an
 * index which no pixel uses, makes the whole map a 16-bit one; 255 does
 * not. */
TEST(Tiff2BwConvertPalette, OneLargeValueMakesTheMapSixteenBit)
{
    for (int table = 0; table < 3; table++)
    {
        for (const uint32_t large : {255U, 256U})
        {
            ColourMap map = rampMap(1, 1, 1, 256);
            std::vector<uint32_t> &values = table == 0   ? map.red
                                            : table == 1 ? map.green
                                                         : map.blue;
            values[200] = large;
            const Files files;
            const ToolResult result =
                files.convert(paletteImage(4, 2, map, indices()));
            const bool sixteen = large == 256;
            EXPECT_TRUE(
                ranExactly(result, 0, "", sixteen ? "" : assumes8(files.in)))
                << table << ' ' << large;
            EXPECT_EQ(samples(files.out), mapped(map, sixteen))
                << table << ' ' << large;
        }
    }
}

TEST(Tiff2BwConvertPalette, WeightsApplyToTheColourMap)
{
    const ColourMap map = rampMap(1, 3, 7, 256);
    const Files files;
    EXPECT_TRUE(ranExactly(files.convert(paletteImage(4, 2, map, indices()),
                                         {"-R", "0", "-G", "0", "-B", "100"}),
                           0, "", assumes8(files.in)));
    EXPECT_EQ(samples(files.out), mapped(map, false, {0, 0, 100}));
}

/* Three samples to a pixel, contiguous: the row's first width bytes are
 * taken as the indices, so the pixels after the first are not those of the
 * image.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwConvertPalette, ContiguousExtraSamplesAreReadAsPixels)
{
    const ColourMap map = rampMap(1, 1, 1, 256);
    const Files files;
    Image image = paletteImage(
        4, 1, map, {10, 91, 92, 20, 93, 94, 30, 95, 96, 40, 97, 98});
    image.samples = 3;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(tifftest::failsWith(result, 0, assumes8(files.in)));
    /* The map is grey, so each sample is (77 + 151 + 28) * index / 256. */
    EXPECT_EQ(samples(files.out), (Bytes{10, 91, 92, 20}));
}

TEST(Tiff2BwConvertPalette, SeparateExtraSamplesUseTheFirstPlane)
{
    const ColourMap map = rampMap(1, 1, 1, 256);
    const Files files;
    Image image = paletteImage(
        4, 1, map, {10, 20, 30, 40, 91, 93, 95, 97, 92, 94, 96, 98});
    image.samples = 3;
    image.planar = PLANARCONFIG_SEPARATE;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(tifftest::failsWith(result, 0, assumes8(files.in)));
    EXPECT_EQ(samples(files.out), (Bytes{10, 20, 30, 40}));
}

/* --------------------------- refused inputs -------------------------- */

/* Run tiff2bw on @p image and expect it to fail with exactly @p message
 * after the input's name, and to write no output. */
testing::AssertionResult refusedWith(const Image &image,
                                     const std::string &message,
                                     const std::string &before = "")
{
    const Files files;
    const ToolResult result = files.convert(image);
    if (fileExists(files.out))
    {
        return testing::AssertionFailure() << "an output was written";
    }
    return ranExactly(result, 1, "", before + files.in + message);
}

const char *const kBadPhotometric =
    ": Bad photometric; can only handle RGB and Palette images.\n";

TEST(Tiff2BwRefused, PhotometricOtherThanRgbAndPalette)
{
    Image grey8;
    EXPECT_TRUE(refusedWith(grey8, kBadPhotometric));
    Image bilevel;
    bilevel.bits = 1;
    bilevel.width = 8;
    bilevel.photometric = PHOTOMETRIC_MINISWHITE;
    EXPECT_TRUE(refusedWith(bilevel, kBadPhotometric));
    Image absent;
    absent.omit = {TIFFTAG_PHOTOMETRIC};
    EXPECT_TRUE(refusedWith(absent, kBadPhotometric));
}

TEST(Tiff2BwRefused, SamplesPerPixelOtherThanOneAndThree)
{
    for (const uint16_t count : {uint16_t{2}, uint16_t{4}})
    {
        Image image = rgbImage(4, 2, Bytes(24));
        image.samples = count;
        image.data = Bytes(size_t{8} * count);
        const Files files;
        const ToolResult result = files.convert(image);
        EXPECT_TRUE(tifftest::failsWith(result, 1,
                                        files.in + ": Bad samples/pixel " +
                                            std::to_string(count) + ".\n"));
        EXPECT_FALSE(fileExists(files.out));
    }
}

TEST(Tiff2BwRefused, RgbWithOneSample)
{
    Image image;
    image.photometric = PHOTOMETRIC_RGB;
    const Files files;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(tifftest::failsWith(
        result, 1, files.in + ": Bad samples/pixel 1 for PHOTOMETRIC_RGB.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* The message starts with a space. */
TEST(Tiff2BwRefused, SamplesOfOtherThanEightBits)
{
    for (const uint16_t bits : {uint16_t{4}, uint16_t{16}})
    {
        Image rgb = rgbImage(4, 2, Bytes(24));
        rgb.bits = bits;
        rgb.data = Bytes(size_t{4} * 3 * 2 * bits / 8);
        const Files files;
        EXPECT_TRUE(ranExactly(files.convert(rgb), 1, "",
                               " " + files.in +
                                   ": Sorry, only handle 8-bit samples.\n"));
        EXPECT_FALSE(fileExists(files.out));
    }
    Image palette = paletteImage(4, 2, rampMap(1, 1, 1, 256, 16), Bytes(4));
    palette.bits = 4;
    const Files files;
    EXPECT_TRUE(
        ranExactly(files.convert(palette), 1, "",
                   " " + files.in + ": Sorry, only handle 8-bit samples.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* A palette file without a colour map and with one sample is read by the
 * library as greyscale, which the tool refuses. */
TEST(Tiff2BwRefused, OneSamplePaletteWithoutColourMap)
{
    Image image;
    image.photometric = PHOTOMETRIC_PALETTE;
    const Files files;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(tifftest::failsWith(result, 1, files.in + kBadPhotometric));
    EXPECT_FALSE(fileExists(files.out));
}

/* ------------------------ uninitialised values ----------------------- */

/* The tool reads SamplesPerPixel and BitsPerSample with TIFFGetField()
 * into variables which it does not initialise, so for a file which lacks
 * the tag it uses an indeterminate value instead of the default of 1.  Seen
 * with tiff2bw built with -ftrivial-auto-var-init=pattern (Apple Clang):
 * "Bad samples/pixel 43690."; an ordinary Debug build said "Bad
 * samples/pixel 0.".  Disabled as the outcome depends on what the stack
 * held.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwRefused, DISABLED_PaletteWithoutSamplesPerPixelHasOne)
{
    const ColourMap map = rampMap(1, 1, 1, 256);
    Image image = paletteImage(4, 2, map, indices());
    image.omit = {TIFFTAG_SAMPLESPERPIXEL};
    const Files files;
    EXPECT_TRUE(ranExactly(files.convert(image), 0, "", assumes8(files.in)));
}

/* As above for BitsPerSample: in the pattern build a debugger shows 43690
 * in the variable where it is compared with 8.  The message is the one a
 * 1-bit file should get, so this passes unless the stack held 8; disabled
 * as it too reads an indeterminate value.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwRefused, DISABLED_RgbWithoutBitsPerSampleIsNotEightBit)
{
    Image image = rgbImage(4, 2, eightPixels());
    image.omit = {TIFFTAG_BITSPERSAMPLE};
    const Files files;
    EXPECT_TRUE(
        ranExactly(files.convert(image), 1, "",
                   " " + files.in + ": Sorry, only handle 8-bit samples.\n"));
}

/* ----------------------------- read errors --------------------------- */

/* A 4 by 4 image of white, one row to a strip, whose strip @p bad is past
 * the end of the file. */
Image truncated(const Image &from, int bad)
{
    Image image = from;
    image.rowsPerStrip = 1;
    image.badStrip = bad;
    return image;
}

/* The start of the library's message for a strip which it cannot read: it
 * goes on to name the strip when it maps the file, the row when it does not. */
const char *const kReadError = "TIFFFillStrip: Read error ";

/* Contiguous RGB and palette inputs: the run stops at the row which cannot
 * be read, keeps what it has written and reports success.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwTruncated, ContiguousReadErrorLeavesAPartialOutputAndSucceeds)
{
    const Bytes white(48, 255);
    const ColourMap map = rampMap(1, 1, 1, 256);
    const std::vector<Image> inputs = {rgbImage(4, 4, white),
                                       paletteImage(4, 4, map, Bytes(16, 255))};
    for (const Image &input : inputs)
    {
        const Files files;
        const ToolResult result =
            files.convert(truncated(input, 2), {"-r", "1"});
        EXPECT_TRUE(tifftest::failsWith(result, 0, kReadError));
        const Output output(files.out);
        ASSERT_NE(output.tif, nullptr);
        /* One strip for each row; those not reached are empty. */
        for (uint32_t strip = 0; strip < 4; strip++)
        {
            EXPECT_EQ(TIFFGetStrileByteCount(output.tif, strip),
                      strip < 2 ? 4U : 0U)
                << strip;
        }
        Bytes row(4);
        for (uint32_t i = 0; i < 2; i++)
        {
            ASSERT_EQ(TIFFReadScanline(output.tif, row.data(), i, 0), 1);
            EXPECT_EQ(row, Bytes(4, 255)) << i;
        }
    }
}

/* The value of the LONG or SHORT tag @p tag, of one value, in the first
 * directory of the ClassicTIFF file @p bytes, as the file holds it: the
 * library corrects a StripByteCounts which is too small when it reads it.
 * 0xFFFFFFFF when the tag is not there. */
uint32_t storedValue(const std::string &bytes, uint16_t tag)
{
    if (bytes.size() < 8)
    {
        return 0xFFFFFFFFU;
    }
    const bool little = bytes[0] == 'I';
    const auto value = [&bytes, little](size_t at, size_t width)
    {
        uint32_t result = 0;
        for (size_t i = 0; i < width; i++)
        {
            const size_t byte = little ? width - 1 - i : i;
            result = (result << 8) | static_cast<uint8_t>(bytes.at(at + byte));
        }
        return result;
    };
    const size_t directory = value(4, 4);
    const uint32_t entries = value(directory, 2);
    for (uint32_t i = 0; i < entries; i++)
    {
        const size_t entry = directory + 2 + size_t{12} * i;
        if (value(entry, 2) == tag)
        {
            return value(entry + 8, value(entry + 2, 2) == TIFF_SHORT ? 2 : 4);
        }
    }
    return 0xFFFFFFFFU;
}

/* With several rows in the strip which was being written, only the rows
 * before the error are written: the one strip is shorter than the image
 * needs, and the run reports success.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwTruncated, PartialStripHoldsOnlyTheRowsBeforeTheError)
{
    const Files files;
    const ToolResult result = files.convert(
        truncated(rgbImage(4, 4, Bytes(48, 255)), 2), {"-r", "4"});
    EXPECT_TRUE(tifftest::failsWith(result, 0, kReadError));
    const std::string bytes = tifftest::readFile(files.out);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_IMAGELENGTH), 4U);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_ROWSPERSTRIP), 4U);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_STRIPBYTECOUNTS), 8U);
    const uint32_t offset = storedValue(bytes, TIFFTAG_STRIPOFFSETS);
    ASSERT_LE(size_t{offset} + 8, bytes.size());
    EXPECT_EQ(bytes.substr(offset, 8), std::string(8, '\xff'));
}

/* A read error on the first row leaves an output without any strip, which
 * cannot be opened, and the run reports success.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwTruncated, ReadErrorOnTheFirstRowLeavesAnUnreadableOutput)
{
    const Files files;
    const ToolResult result =
        files.convert(truncated(rgbImage(4, 4, Bytes(48, 255)), 0));
    EXPECT_TRUE(tifftest::failsWith(result, 0, kReadError));
    EXPECT_TRUE(fileExists(files.out));
    EXPECT_EQ(Output(files.out).tif, nullptr);
}

/* Separate planes: the run fails and removes the output, whichever plane
 * the error is in. */
TEST(Tiff2BwTruncated, SeparateReadErrorFailsAndRemovesTheOutput)
{
    for (const int bad : {0, 2, 6, 11})
    {
        const Files files;
        const ToolResult result = files.convert(truncated(
            rgbImage(4, 4, Bytes(48, 255), PLANARCONFIG_SEPARATE), bad));
        EXPECT_TRUE(tifftest::failsWith(result, 1, kReadError)) << bad;
        EXPECT_FALSE(fileExists(files.out)) << bad;
    }
}

/* An existing file named as the output is removed too. */
TEST(Tiff2BwTruncated, SeparateReadErrorRemovesAnExistingOutput)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept?"));
    const ToolResult result = files.convert(
        truncated(rgbImage(4, 4, Bytes(48, 255), PLANARCONFIG_SEPARATE), 1));
    EXPECT_TRUE(tifftest::failsWith(result, 1, kReadError));
    EXPECT_FALSE(fileExists(files.out));
}

/* ------------------------------- tiles ------------------------------- */

/* A 16 by 16 tiled image made from @p image. */
Image tiled(Image image)
{
    image.tiled = true;
    return image;
}

const char *const kTiled = "Can not read scanlines from a tiled image.";

/* Tiled contiguous and palette inputs are not converted, yet the run
 * succeeds and leaves an output which cannot be opened.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwTiled, ContiguousInputSucceedsWithAnUnreadableOutput)
{
    const ColourMap map = rampMap(257, 257, 257, 65536);
    const std::vector<Image> inputs = {
        tiled(rgbImage(16, 16, Bytes(768, 9))),
        tiled(paletteImage(16, 16, map, Bytes(256, 9)))};
    for (const Image &input : inputs)
    {
        const Files files;
        const ToolResult result = files.convert(input);
        EXPECT_TRUE(tifftest::failsWith(result, 0, kTiled));
        EXPECT_TRUE(fileExists(files.out));
        EXPECT_EQ(Output(files.out).tif, nullptr);
    }
}

TEST(Tiff2BwTiled, SeparateInputFails)
{
    const Files files;
    const ToolResult result = files.convert(
        tiled(rgbImage(16, 16, Bytes(768, 9), PLANARCONFIG_SEPARATE)));
    EXPECT_TRUE(tifftest::failsWith(result, 1, kTiled));
    EXPECT_FALSE(fileExists(files.out));
}

} /* namespace */
