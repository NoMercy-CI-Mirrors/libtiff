/*
 * Black-box tests of the directory which tiffmedian writes: the tags of a
 * palette image, those copied from the input, and the input's compression,
 * which the output takes when -c is not given.
 */

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_converter_tags.h"
#include "tool_tiffmedian.h"

using namespace tiffmediantool;
using tifftest::directoryCount;
using tifftest::failsWith;
using tifftest::fileExists;

namespace
{

/* The names of the tags of copyableTags() which tiffmedian copies.  It also
 * copies PlanarConfig, ImageWidth and, without -c, Compression. */
const std::vector<std::string> &copied()
{
    static const std::vector<std::string> names = {
        "SubfileType",    "Orientation",    "MinSampleValue",
        "MaxSampleValue", "ResolutionUnit", "XResolution",
        "YResolution",    "XPosition",      "YPosition"};
    return names;
}

/* A 4 by 2 image of one colour, one bin's lower bound. */
Image plainRgb() { return colours(4, std::vector<Rgb>(8, Rgb{64, 128, 192})); }

/* plainRgb() with every tag of @p names. */
Image tagged(const std::vector<std::string> &names)
{
    Image image = plainRgb();
    image.entries.reserve(names.size());
    for (const std::string &name : names)
    {
        image.entries.emplace_back(named(name).entry);
    }
    return image;
}

/* The text of the tag @p name in @p path. */
std::string read(const std::string &path, const std::string &name)
{
    const Output output(path);
    return output.tif == nullptr ? "no file" : tagText(output.tif, named(name));
}

/* Write an 8 by 8 RGB image of the colour (64, 128, 192) to @p path with
 * libtiff, compressed with @p compression. */
bool writeCompressed(const std::string &path, uint16_t compression,
                     uint16_t predictor = 1)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    bool ok =
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 8U) == 1 &&
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 8U) == 1 &&
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3) == 1 &&
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) == 1 &&
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8U) == 1 &&
        TIFFSetField(tif, TIFFTAG_COMPRESSION, compression) == 1;
    if (predictor != 1)
    {
        ok = ok && TIFFSetField(tif, TIFFTAG_PREDICTOR, predictor) == 1;
    }
    std::vector<uint8_t> line(24);
    for (size_t i = 0; i < line.size(); i++)
    {
        line[i] = static_cast<uint8_t>(64 * (i % 3 + 1));
    }
    for (uint32_t y = 0; ok && y < 8; y++)
    {
        ok = TIFFWriteScanline(tif, line.data(), y, 0) == 1;
    }
    TIFFClose(tif);
    return ok;
}

/* The one colour of writeCompressed() and of plainRgb(). */
std::vector<Rgb> oneColour() { return {{64, 128, 192}}; }

} // namespace

TEST(TiffmedianTags, ThePaletteImageIsDescribed)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(plainRgb())));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGEWIDTH), 4U);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_PALETTE);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_ROWSPERSTRIP), 2048U);
    EXPECT_EQ(samples(output.tif), Bytes(8));
    EXPECT_TRUE(hasPalette(files.out, oneColour()));
    EXPECT_EQ(directoryCount(files.out), 1U);
}

TEST(TiffmedianTags, TagsWhichAreCopied)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged(copied()))));
    for (const std::string &name : copied())
    {
        EXPECT_EQ(read(files.out, name), named(name).text) << name;
    }
}

TEST(TiffmedianTags, AbsentTagsAreNotInvented)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(plainRgb())));
    for (const std::string &name : copied())
    {
        EXPECT_EQ(read(files.out, name), "") << name;
    }
}

TEST(TiffmedianTags, OtherTagsAreLeftOut)
{
    const std::vector<std::string> others = {
        "Threshholding", "DocumentName",  "ImageDescription", "Make",
        "Model",         "PageName",      "PageNumber",       "Software",
        "DateTime",      "Artist",        "HostComputer",     "WhitePoint",
        "HalftoneHints", "TargetPrinter", "StoNits"};
    const Files files;
    Image image = tagged(others);
    image.entries.emplace_back(asciiEntry(TIFFTAG_COPYRIGHT, "a holder"));
    ASSERT_TRUE(quiet(files.convert(image)));
    for (const std::string &name : others)
    {
        EXPECT_EQ(read(files.out, name), "") << name;
    }
    const Output output(files.out);
    char *text = nullptr;
    EXPECT_EQ(TIFFGetField(output.tif, TIFFTAG_COPYRIGHT, &text), 0);
}

/* MinSampleValue and MaxSampleValue of the RGB samples are written as those
 * of the palette indices.
 * See issue #1328. */
TEST(TiffmedianTags, SampleRangeOfTheColoursDescribesTheIndices)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(tagged({"MinSampleValue", "MaxSampleValue"}))));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_MINSAMPLEVALUE), 3);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_MAXSAMPLEVALUE), 200);
    EXPECT_EQ(samples(output.tif), Bytes(8));
}

namespace
{

struct InputCase
{
    const char *name;
    uint16_t compression;
};

void PrintTo(const InputCase &what, std::ostream *out) { *out << what.name; }

class TiffmedianInputScheme : public testing::TestWithParam<InputCase>
{
};

} // namespace

/* Without -c the output takes the compression of the input. */
TEST_P(TiffmedianInputScheme, IsCopied)
{
    const InputCase &what = GetParam();
    SKIP_WITHOUT_CODEC(what.compression, what.name);
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, what.compression));
    ASSERT_TRUE(quiet(files.run()));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), what.compression);
    EXPECT_EQ(samples(files.out), Bytes(64));
    EXPECT_TRUE(hasPalette(files.out, oneColour()));
}

/* -c none overrides it. */
TEST_P(TiffmedianInputScheme, IsReplacedByC)
{
    const InputCase &what = GetParam();
    SKIP_WITHOUT_CODEC(what.compression, what.name);
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, what.compression));
    ASSERT_TRUE(quiet(files.run({"-c", "none"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(samples(files.out), Bytes(64));
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, TiffmedianInputScheme,
    testing::Values(InputCase{"lzw", COMPRESSION_LZW},
                    InputCase{"packbits", COMPRESSION_PACKBITS},
                    InputCase{"lzma", COMPRESSION_LZMA},
                    InputCase{"zstd", COMPRESSION_ZSTD},
                    InputCase{"pixarlog", COMPRESSION_PIXARLOG}),
    [](const testing::TestParamInfo<InputCase> &info)
    { return std::string(info.param.name); });

/* The predictor of the input is not taken with its compression.
 * See issue #1328. */
TEST(TiffmedianTags, PredictorOfTheInputIsDropped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, COMPRESSION_LZW, 2));
    ASSERT_TRUE(quiet(files.run()));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_LZW);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PREDICTOR), 0xFFFF);
    EXPECT_EQ(samples(files.out), Bytes(64));
}

/* The input's compression is copied also where the codec cannot hold a
 * palette image: the run fails when the first row is written.
 * See issue #1328. */
TEST(TiffmedianTags, JpegInputCannotBeConvertedWithoutC)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, COMPRESSION_JPEG));
    EXPECT_TRUE(failsWith(files.run(), 1,
                          "PhotometricInterpretation 3 not allowed for JPEG"));
    EXPECT_FALSE(fileExists(files.out));
    EXPECT_TRUE(quiet(files.run({"-c", "none"})));
}

/* See issue #1328. */
TEST(TiffmedianTags, WebPInputCannotBeConvertedWithoutC)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_WEBP, "WebP");
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, COMPRESSION_WEBP));
    EXPECT_TRUE(
        failsWith(files.run(), 1, "WEBP driver doesn't support 1 bands"));
    EXPECT_FALSE(fileExists(files.out));
    EXPECT_TRUE(quiet(files.run({"-c", "none"})));
}

/* LERC fails on the palette image unless every strip has one row, as
 * Deflate does with libdeflate.
 * See issue #1328. */
TEST(TiffmedianTags, LercInputNeedsStripsOfOneRow)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LERC, "LERC");
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, COMPRESSION_LERC));
    EXPECT_TRUE(
        failsWith(files.run(), 1, "LERCEncode: Too many bytes written."));
    EXPECT_FALSE(fileExists(files.out));
    ASSERT_TRUE(quiet(files.run({"-r", "1"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_LERC);
    EXPECT_EQ(samples(files.out), Bytes(64));
}

/* Deflate, the same.
 * See issue #1328. */
TEST(TiffmedianTags, DeflateInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const Files files;
    ASSERT_TRUE(writeCompressed(files.in, COMPRESSION_ADOBE_DEFLATE));
#ifdef LIBDEFLATE_SUPPORT
    EXPECT_TRUE(tifftest::ranExactly(files.run(), 1, "", ""));
    EXPECT_FALSE(fileExists(files.out));
#else
    ASSERT_TRUE(quiet(files.run()));
    EXPECT_EQ(samples(files.out), Bytes(64));
#endif
    ASSERT_TRUE(quiet(files.run({"-r", "1"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_ADOBE_DEFLATE);
    EXPECT_EQ(samples(files.out), Bytes(64));
}
