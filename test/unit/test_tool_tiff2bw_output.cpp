/*
 * Black-box tests of the output which tiff2bw writes apart from its
 * samples: the tags it sets, the tags it copies from the input, the rows
 * per strip and the compression.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tool_tiff2bw.h"

using namespace tiff2bwtool;

namespace
{

/* A 16 by 24 RGB image of one colour, (10, 200, 30), in one strip. */
Image flat()
{
    Bytes rgb(size_t{16} * 24 * 3);
    for (size_t i = 0; i < rgb.size(); i += 3)
    {
        rgb[i] = 10;
        rgb[i + 1] = 200;
        rgb[i + 2] = 30;
    }
    return rgbImage(16, 24, rgb);
}

/* The samples of flat() converted. */
Bytes flatGrey() { return Bytes(size_t{16} * 24, grey(10, 200, 30)); }

/* The value of a tag of @p path, as tagText() gives it. */
std::string read(const std::string &path, const TagValue &what)
{
    const Output output(path);
    return output.tif == nullptr ? std::string("unreadable")
                                 : tagText(output.tif, what);
}

/* ---------------------------- tags set ------------------------------- */

TEST(Tiff2BwOutput, TagsWhichTheToolSets)
{
    const Files files;
    Image image = flat();
    ASSERT_TRUE(quiet(files.convert(image)));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    EXPECT_EQ(tag16(files.out, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    uint32_t width = 0;
    uint32_t length = 0;
    TIFFGetField(output.tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(output.tif, TIFFTAG_IMAGELENGTH, &length);
    EXPECT_EQ(width, 16U);
    EXPECT_EQ(length, 24U);
    char *text = nullptr;
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_IMAGEDESCRIPTION, &text), 1);
    EXPECT_EQ(std::string(text), "B&W version of " + files.in);
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_SOFTWARE, &text), 1);
    EXPECT_STREQ(text, "tiff2bw");
}

/* An input without the tags of the table gives an output without them. */
TEST(Tiff2BwOutput, TagsWhichTheInputLacksAreAbsent)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(rgbImage(4, 2, eightPixels()))));
    for (const TagValue &what : copyableTags())
    {
        if (what.tag == TIFFTAG_IMAGEDESCRIPTION ||
            what.tag == TIFFTAG_SOFTWARE)
        {
            continue;
        }
        EXPECT_EQ(read(files.out, what), "") << what.name;
    }
}

/* ---------------------------- tags copied ---------------------------- */

class Tiff2BwTagCopy : public testing::TestWithParam<TagValue>
{
};

/* What tiff2bw does with a tag of copyableTags(): the value of the output,
 * empty when it is not copied.  ImageDescription and Software are replaced
 * by the tool's own.  Neither Orientation nor PageNumber is in the tool's
 * table.  Without Orientation the output is shown the other way up; one
 * image of the input is converted, so its page number is not needed.
 * TODO(maintainer): cite the issue number once filed. */
std::string copied(const TagValue &what, const std::string &input)
{
    switch (what.tag)
    {
        case TIFFTAG_IMAGEDESCRIPTION:
            return "B&W version of " + input;
        case TIFFTAG_SOFTWARE:
            return "tiff2bw";
        case TIFFTAG_ORIENTATION:
        case TIFFTAG_PAGENUMBER:
            return "";
        default:
            return what.text;
    }
}

TEST_P(Tiff2BwTagCopy, TagAloneInTheInput)
{
    const TagValue &what = GetParam();
    const Files files;
    Image image = rgbImage(4, 2, eightPixels());
    image.entries = {what.entry};
    ASSERT_TRUE(quiet(files.convert(image)));
    /* The input holds the value, so that a tag not copied is seen. */
    EXPECT_EQ(read(files.in, what), what.text);
    EXPECT_EQ(read(files.out, what), copied(what, files.in));
    EXPECT_EQ(samples(files.out), greys(eightPixels()));
}

INSTANTIATE_TEST_SUITE_P(Table, Tiff2BwTagCopy,
                         testing::ValuesIn(copyableTags()),
                         [](const testing::TestParamInfo<TagValue> &info)
                         { return std::string(info.param.name); });

/* A palette input's tags are copied by the same table; its colour map is
 * not. */
TEST(Tiff2BwOutput, PaletteInputKeepsItsTagsButNotItsColourMap)
{
    const Files files;
    const TagValue artist = {"Artist", TIFFTAG_ARTIST, Kind::ascii,
                             asciiEntry(TIFFTAG_ARTIST, "an artist"),
                             "an artist"};
    const ColourMap map = rampMap(257, 257, 257, 65536);
    Image image = paletteImage(4, 2, map, Bytes(8));
    image.entries = {colourMapEntry(map), artist.entry};
    ASSERT_TRUE(quiet(files.convert(image)));
    EXPECT_EQ(read(files.out, artist), "an artist");
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    uint16_t *red = nullptr;
    uint16_t *green = nullptr;
    uint16_t *blue = nullptr;
    EXPECT_EQ(TIFFGetField(output.tif, TIFFTAG_COLORMAP, &red, &green, &blue),
              0);
}

/* The extra sample of an RGB input is declared on the single sample of the
 * output, which then has no colour channel.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwOutput, ExtraSampleIsDeclaredOnTheOnlySample)
{
    const Files files;
    Image image = rgbImage(4, 2, eightPixels());
    image.entries = {
        shortEntry(TIFFTAG_EXTRASAMPLES, {EXTRASAMPLE_ASSOCALPHA})};
    ASSERT_TRUE(quiet(files.convert(image)));
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 1);
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    uint16_t count = 0;
    uint16_t *values = nullptr;
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_EXTRASAMPLES, &count, &values),
              1);
    ASSERT_EQ(count, 1);
    EXPECT_EQ(values[0], EXTRASAMPLE_ASSOCALPHA);
}

/* Two extra samples cannot be declared on one; the library says so and the
 * run succeeds. */
TEST(Tiff2BwOutput, TwoExtraSamplesAreNotDeclared)
{
    const Files files;
    Image image = rgbImage(4, 2, eightPixels());
    image.entries = {
        shortEntry(TIFFTAG_EXTRASAMPLES,
                   {EXTRASAMPLE_UNSPECIFIED, EXTRASAMPLE_UNSPECIFIED})};
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(tifftest::failsWith(result, 0, "ExtraSamples"));
    EXPECT_EQ(samples(files.out), greys(eightPixels()));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    uint16_t count = 0;
    uint16_t *values = nullptr;
    EXPECT_EQ(TIFFGetField(output.tif, TIFFTAG_EXTRASAMPLES, &count, &values),
              0);
}

/* ------------------------------- -r ---------------------------------- */

/* RowsPerStrip of the output of flat() converted with @p options. */
uint32_t rowsPerStrip(const Files &files,
                      const std::vector<std::string> &options)
{
    EXPECT_TRUE(quiet(files.convert(flat(), options)));
    EXPECT_EQ(samples(files.out), flatGrey());
    const Output output(files.out);
    uint32_t rows = 0;
    if (output.tif != nullptr)
    {
        TIFFGetField(output.tif, TIFFTAG_ROWSPERSTRIP, &rows);
    }
    return rows;
}

/* The library's default for a greyscale image as wide as flat(). */
uint32_t defaultRows()
{
    tifftest::MemoryTiff memory;
    TIFF *tif = memory.open("w");
    if (tif == nullptr)
    {
        return 0;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16U);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 24U);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    const uint32_t rows = TIFFDefaultStripSize(tif, 0);
    TIFFClose(tif);
    return rows;
}

TEST(Tiff2BwOutput, RowsPerStripIsAsGiven)
{
    const Files files;
    for (const uint32_t rows : {1U, 7U, 24U, 100U, 2147483647U})
    {
        EXPECT_EQ(rowsPerStrip(files, {"-r", std::to_string(rows)}), rows);
    }
    /* A repeated -r: the last one. */
    EXPECT_EQ(rowsPerStrip(files, {"-r", "1", "-r", "5"}), 5U);
}

/* No -r, -r 0, -r -1 and values which are negative as 32-bit integers give
 * the library's default. */
TEST(Tiff2BwOutput, RowsPerStripOtherwiseIsTheDefault)
{
    const Files files;
    const uint32_t expected = defaultRows();
    ASSERT_NE(expected, 0U);
    EXPECT_EQ(rowsPerStrip(files, {}), expected);
    for (const char *value : {"0", "-1", "2147483648", "4294967295"})
    {
        EXPECT_EQ(rowsPerStrip(files, {"-r", value}), expected) << value;
    }
}

/* ------------------------------- -c ---------------------------------- */

/* Skip the test when the codec is missing. */
#define SKIP_WITHOUT(compression)                                              \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << "codec " << (compression) << " is not configured"; \
    } while (0)

/* Convert flat() with @p options and check its samples and Compression. */
testing::AssertionResult compresses(const Files &files,
                                    const std::vector<std::string> &options,
                                    uint16_t compression)
{
    const ToolResult result = files.convert(flat(), options);
    const testing::AssertionResult ran = quiet(result);
    if (!ran)
    {
        return ran;
    }
    if (tag16(files.out, TIFFTAG_COMPRESSION) != compression)
    {
        return testing::AssertionFailure()
               << "Compression " << tag16(files.out, TIFFTAG_COMPRESSION);
    }
    if (samples(files.out) != flatGrey())
    {
        return testing::AssertionFailure() << "samples differ";
    }
    return testing::AssertionSuccess();
}

TEST(Tiff2BwCompression, NoneIsUncompressed)
{
    const Files files;
    EXPECT_TRUE(compresses(files, {"-c", "none"}, COMPRESSION_NONE));
}

/* The input's compression is not carried over. */
TEST(Tiff2BwCompression, InputCompressionIsNotKept)
{
    SKIP_WITHOUT(COMPRESSION_LZW);
    const Files files;
    files.write({flat()});
    tifftest::ScratchNames names{"tool_tiff2bw_"};
    const std::string lzw = names.name("lzw.tif");
    ASSERT_TRUE(
        quiet(tifftest::runTool("tiffcp", {"-c", "lzw", files.in, lzw})));
    ASSERT_EQ(tag16(lzw, TIFFTAG_COMPRESSION), COMPRESSION_LZW);
    ASSERT_TRUE(quiet(tifftest::runTool("tiff2bw", {lzw, files.out})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(samples(files.out), flatGrey());
}

TEST(Tiff2BwCompression, PackBits)
{
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    EXPECT_TRUE(compresses(files, {"-c", "packbits"}, COMPRESSION_PACKBITS));
}

/* The Predictor of the output, or 0xFFFF when it has none. */
uint16_t predictorOf(const Files &files)
{
    return tag16(files.out, TIFFTAG_PREDICTOR);
}

/* lzw and zip, with the predictors the library takes for 8-bit samples,
 * and the forms of the option's value which are accepted: any text after the
 * name, and a second number after the first.  Text after the name, as in
 * "lzwfoo", is ignored, though "nonex" and "packbitsx" are refused.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwCompression, LzwAndZipWithAndWithoutPredictor)
{
    const struct
    {
        const char *name;
        uint16_t codec;
    } codecs[] = {{"lzw", COMPRESSION_LZW}, {"zip", COMPRESSION_ADOBE_DEFLATE}};
    const struct
    {
        const char *suffix;
        uint16_t predictor;
    } forms[] = {{"", 0xFFFF},    {":0", 0xFFFF}, {":1", 1},   {":2", 2},
                 {"foo", 0xFFFF}, {"foo:2", 2},   {":2:9", 2}, {": 2", 2}};
    for (const auto &codec : codecs)
    {
        if (!TIFFIsCODECConfigured(codec.codec))
        {
            continue;
        }
        const Files files;
        for (const auto &form : forms)
        {
            const std::string value = std::string(codec.name) + form.suffix;
            EXPECT_TRUE(compresses(files, {"-c", value}, codec.codec)) << value;
            EXPECT_EQ(predictorOf(files), form.predictor) << value;
        }
    }
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW) &&
        !TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        GTEST_SKIP() << "neither LZW nor Deflate is configured";
    }
}

/* A predictor which the library refuses for these samples: the run fails
 * when the first row is written and removes the output, for each of the
 * three conversion loops. */
TEST(Tiff2BwCompression, FailedRowWriteFailsForEveryKindOfInput)
{
    SKIP_WITHOUT(COMPRESSION_LZW);
    const std::vector<Image> inputs = {
        flat(), rgbImage(4, 2, eightPixels(), PLANARCONFIG_SEPARATE),
        paletteImage(4, 2, rampMap(257, 257, 257, 65536), Bytes(8))};
    for (const Image &input : inputs)
    {
        const Files files;
        const ToolResult result = files.convert(input, {"-c", "lzw:3"});
        EXPECT_TRUE(tifftest::failsWith(
            result, 1, "Floating point \"Predictor\" not supported"));
        EXPECT_FALSE(tifftest::fileExists(files.out));
    }
}

/* The last -c chooses the scheme; a predictor given earlier stays for a
 * later scheme which takes one, and is not written otherwise. */
TEST(Tiff2BwCompression, RepeatedOption)
{
    SKIP_WITHOUT(COMPRESSION_LZW);
    SKIP_WITHOUT(COMPRESSION_ADOBE_DEFLATE);
    const Files files;
    EXPECT_TRUE(compresses(files, {"-c", "lzw:2", "-c", "zip"},
                           COMPRESSION_ADOBE_DEFLATE));
    EXPECT_EQ(predictorOf(files), 2);
    EXPECT_TRUE(
        compresses(files, {"-c", "zip:2", "-c", "lzw:0"}, COMPRESSION_LZW));
    EXPECT_EQ(predictorOf(files), 0xFFFF);
    EXPECT_TRUE(
        compresses(files, {"-c", "lzw:2", "-c", "none"}, COMPRESSION_NONE));
    EXPECT_EQ(predictorOf(files), 0xFFFF);
}

/* --------------------------------- JPEG ------------------------------ */

/* Convert flat() with JPEG and check its tags and, within the codec's
 * error, its samples.  Set @p warns for a low quality, at which the library
 * warns that the tables are coarse.  Returns the file. */
std::string jpeg(const Files &files, const std::vector<std::string> &options,
                 int tolerance = 2, bool warns = false)
{
    const ToolResult result = files.convert(flat(), options);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    if (!warns)
    {
        EXPECT_TRUE(quiet(result));
    }
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    const Bytes written = samples(files.out);
    const Bytes expected = flatGrey();
    EXPECT_EQ(written.size(), expected.size());
    for (size_t i = 0; i < written.size() && i < expected.size(); i++)
    {
        if (std::abs(int{written[i]} - int{expected[i]}) > tolerance)
        {
            ADD_FAILURE() << "sample " << i << " is " << int{written[i]};
            break;
        }
    }
    return tifftest::readFile(files.out);
}

/* The JPEGTables of the output. */
std::string tables(const Files &files)
{
    const Output output(files.out);
    uint32_t count = 0;
    void *data = nullptr;
    if (output.tif == nullptr ||
        TIFFGetField(output.tif, TIFFTAG_JPEGTABLES, &count, &data) != 1)
    {
        return "";
    }
    return std::string(static_cast<const char *>(data), count);
}

/* The quality shows in the quantisation tables; the default is 75, and the
 * last number given is the one used. */
TEST(Tiff2BwCompression, JpegQuality)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    jpeg(files, {"-c", "jpeg"});
    const std::string standard = tables(files);
    ASSERT_FALSE(standard.empty());
    jpeg(files, {"-c", "jpeg:75"});
    EXPECT_EQ(tables(files), standard);
    jpeg(files, {"-c", "jpeg:10"}, 8, true);
    const std::string low = tables(files);
    EXPECT_NE(low, standard);
    jpeg(files, {"-c", "jpeg:50:10"}, 8, true);
    EXPECT_EQ(tables(files), low);
    jpeg(files, {"-c", "jpeg:10", "-c", "jpeg"}, 8, true);
    EXPECT_EQ(tables(files), low);
}

/* A quality over 100 is passed on to the library, which accepts it. */
TEST(Tiff2BwCompression, JpegQualityOverOneHundredIsAccepted)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    jpeg(files, {"-c", "jpeg:100"});
    const std::string best = tables(files);
    jpeg(files, {"-c", "jpeg:101"});
    EXPECT_EQ(tables(files), best);
}

/* r asks for raw colour conversion, which changes nothing for a greyscale
 * output; any text after the r, or after the name, is ignored.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2BwCompression, JpegRawAndTrailingText)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    const std::string standard = jpeg(files, {"-c", "jpeg"});
    for (const char *value : {"jpeg:r", "jpeg:raw", "jpeg:rgb", "jpegfoo",
                              "jpeg:75:r", "jpeg:r:75"})
    {
        EXPECT_EQ(jpeg(files, {"-c", value}), standard) << value;
    }
}

/* -r is rounded up by the library to a multiple of 16 rows when it is less
 * than the image's length. */
TEST(Tiff2BwCompression, JpegRoundsRowsPerStrip)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    const auto rows = [&files](const char *value)
    {
        jpeg(files, {"-c", "jpeg", "-r", value});
        const Output output(files.out);
        uint32_t read = 0;
        if (output.tif != nullptr)
        {
            TIFFGetField(output.tif, TIFFTAG_ROWSPERSTRIP, &read);
        }
        return read;
    };
    EXPECT_EQ(rows("1"), 16U);
    EXPECT_EQ(rows("17"), 32U);
    EXPECT_EQ(rows("24"), 24U);
}

} /* namespace */
