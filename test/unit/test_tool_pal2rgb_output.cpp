/*
 * Black-box tests of the output which pal2rgb writes apart from its
 * samples: the tags it sets, the tags it copies from the input, the rows
 * per strip and the compression.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiff_test_support.h"
#include "tool_pal2rgb.h"

using namespace pal2rgbtool;
using tifftest::failsWith;
using tifftest::fileExists;

using tifftest::ranExactly;

namespace
{

/* The colour of flat(). */
constexpr uint8_t kColour[3] = {10, 200, 30};

/* A map whose entry 5 is kColour and whose others are black. */
ColourMap oneColour()
{
    ColourMap map = rampMap(0, 0, 0, 1);
    map.red[5] = 257U * kColour[0];
    map.green[5] = 257U * kColour[1];
    map.blue[5] = 257U * kColour[2];
    return map;
}

/* A 16 by 24 palette image of one colour in one strip. */
Image flat()
{
    return paletteImage(16, 24, oneColour(), Bytes(size_t{16} * 24, 5));
}

/* The interleaved samples of flat() converted. */
Bytes flatRgb()
{
    Bytes rgb(size_t{16} * 24 * 3);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = kColour[i % 3];
    }
    return rgb;
}

/* The value of a tag of @p path, as tagText() gives it. */
std::string read(const std::string &path, const TagValue &what)
{
    const Output output(path);
    return output.tif == nullptr ? std::string("unreadable")
                                 : tagText(output.tif, what);
}

/* A 32-bit tag of @p path, or 0 when the file lacks it. */
uint32_t tag32(const std::string &path, uint32_t tag)
{
    const Output output(path);
    uint32_t value = 0;
    if (output.tif != nullptr)
    {
        TIFFGetField(output.tif, tag, &value);
    }
    return value;
}

/* The library's default rows per strip for an RGB image as wide as
 * flat(), for the planar configuration @p planar. */
uint32_t defaultRows(uint16_t planar = PLANARCONFIG_CONTIG)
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
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, planar);
    const uint32_t rows = TIFFDefaultStripSize(tif, 0);
    TIFFClose(tif);
    return rows;
}

/* ---------------------------- tags set ------------------------------- */

TEST(Pal2RgbOutput, TagsWhichTheToolSets)
{
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        const Files files;
        ASSERT_TRUE(quiet(files.convert(
            flat(),
            {"-p", planar == PLANARCONFIG_CONTIG ? "contig" : "separate"})));
        EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
        EXPECT_EQ(tag16(files.out, TIFFTAG_BITSPERSAMPLE), 8);
        EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
        EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), planar);
        EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
        EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 16U);
        EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 24U);
        EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), defaultRows(planar));
        const Output output(files.out);
        ASSERT_NE(output.tif, nullptr);
        uint16_t *red = nullptr;
        uint16_t *green = nullptr;
        uint16_t *blue = nullptr;
        EXPECT_EQ(
            TIFFGetField(output.tif, TIFFTAG_COLORMAP, &red, &green, &blue), 0);
    }
}

/* An input without the tags of the table gives an output without them. */
TEST(Pal2RgbOutput, TagsWhichTheInputLacksAreAbsent)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(eight())));
    for (const TagValue &what : copyableTags(1))
    {
        EXPECT_EQ(read(files.out, what), "") << what.name;
    }
}

/* ---------------------------- tags copied ---------------------------- */

class Pal2RgbTagCopy : public testing::TestWithParam<TagValue>
{
};

/* What pal2rgb does with a tag of copyableTags(): the value of the output,
 * empty when the tool's table does not list the tag. */
std::string copied(const TagValue &what)
{
    switch (what.tag)
    {
        case TIFFTAG_EXTRASAMPLES:
        case TIFFTAG_SMINSAMPLEVALUE:
        case TIFFTAG_SMAXSAMPLEVALUE:
        case TIFFTAG_STONITS:
            return "";
        default:
            return what.text;
    }
}

TEST_P(Pal2RgbTagCopy, TagAloneInTheInput)
{
    const TagValue &what = GetParam();
    const Files files;
    Image image = eight();
    image.entries = {colourMapEntry(map16()), what.entry};
    const ToolResult result = files.convert(image);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    /* The input holds the value, so that a tag not copied is seen. */
    EXPECT_EQ(read(files.in, what), what.text);
    EXPECT_EQ(read(files.out, what), copied(what));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
}

INSTANTIATE_TEST_SUITE_P(Table, Pal2RgbTagCopy,
                         testing::ValuesIn(copyableTags(1)),
                         [](const testing::TestParamInfo<TagValue> &info)
                         { return std::string(info.param.name); });

/* MinSampleValue, MaxSampleValue and SampleFormat of the indices are copied
 * to the RGB output, whose samples are not indices: here they are said to
 * be signed and to lie between 0 and 7, but some are over 7.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbOutput, TagsWhichDescribeTheIndicesAreCopied)
{
    const Bytes in = {0, 1, 2, 3, 4, 5, 6, 7};
    Image image = paletteImage(4, 2, map16(), in);
    image.entries = {
        colourMapEntry(map16()),
        shortEntry(TIFFTAG_MINSAMPLEVALUE, {0}),
        shortEntry(TIFFTAG_MAXSAMPLEVALUE, {7}),
        shortEntry(TIFFTAG_SAMPLEFORMAT, {SAMPLEFORMAT_INT}),
    };
    const Files files;
    ASSERT_TRUE(quiet(files.convert(image)));
    const Bytes rgb = lookUp(map16(), in, true);
    EXPECT_EQ(samples(files.out), rgb);
    EXPECT_EQ(rgb[3 * 7 + 2], 13);
    EXPECT_EQ(tag16(files.out, TIFFTAG_MINSAMPLEVALUE), 0);
    EXPECT_EQ(tag16(files.out, TIFFTAG_MAXSAMPLEVALUE), 7);
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_INT);
}

/* The fax tags of the table are unknown to the reader of an uncompressed
 * input, so are not copied. */
TEST(Pal2RgbOutput, FaxTagsOfAnUncompressedInputAreNotCopied)
{
    Image image = eight();
    image.entries = {
        colourMapEntry(map16()),
        longEntry(TIFFTAG_GROUP3OPTIONS, {GROUP3OPT_2DENCODING}),
        longEntry(TIFFTAG_GROUP4OPTIONS, {0}),
        longEntry(TIFFTAG_BADFAXLINES, {1}),
        shortEntry(TIFFTAG_CLEANFAXDATA, {CLEANFAXDATA_REGENERATED}),
        longEntry(TIFFTAG_CONSECUTIVEBADFAXLINES, {1})};
    const Files files;
    const ToolResult result = files.convert(image);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
    const std::string input = tifftest::readFile(files.in);
    const std::string output = tifftest::readFile(files.out);
    for (const uint16_t tag :
         {uint16_t{TIFFTAG_GROUP3OPTIONS}, uint16_t{TIFFTAG_GROUP4OPTIONS},
          uint16_t{TIFFTAG_BADFAXLINES}, uint16_t{TIFFTAG_CLEANFAXDATA},
          uint16_t{TIFFTAG_CONSECUTIVEBADFAXLINES}})
    {
        EXPECT_NE(storedValue(input, tag), 0xFFFFFFFFU) << tag;
        EXPECT_EQ(storedValue(output, tag), 0xFFFFFFFFU) << tag;
    }
}

/* ------------------------------- -r ---------------------------------- */

/* RowsPerStrip of the output of flat() converted with @p options. */
uint32_t rowsPerStrip(const Files &files,
                      const std::vector<std::string> &options)
{
    EXPECT_TRUE(quiet(files.convert(flat(), options)));
    EXPECT_EQ(samples(files.out), flatRgb());
    return tag32(files.out, TIFFTAG_ROWSPERSTRIP);
}

TEST(Pal2RgbOutput, RowsPerStripIsAsGiven)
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
 * the library's default.  The input's rows per strip are not used. */
TEST(Pal2RgbOutput, RowsPerStripOtherwiseIsTheDefault)
{
    const Files files;
    const uint32_t expected = defaultRows();
    ASSERT_NE(expected, 0U);
    Image image = flat();
    image.rowsPerStrip = 3;
    ASSERT_TRUE(quiet(files.convert(image)));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), expected);
    for (const char *value : {"0", "-1", "2147483648", "4294967295"})
    {
        EXPECT_EQ(rowsPerStrip(files, {"-r", value}), expected) << value;
    }
}

/* ------------------------------- -c ---------------------------------- */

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
    if (samples(files.out) != flatRgb())
    {
        return testing::AssertionFailure() << "samples differ";
    }
    return testing::AssertionSuccess();
}

TEST(Pal2RgbCompression, NoneIsUncompressed)
{
    const Files files;
    EXPECT_TRUE(compresses(files, {"-c", "none"}, COMPRESSION_NONE));
}

TEST(Pal2RgbCompression, PackBits)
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

/* Without -c the output has the input's compression, but not its predictor;
 * -c none drops the compression. */
TEST(Pal2RgbCompression, InputCompressionIsKept)
{
    const struct
    {
        const char *option;
        uint16_t codec;
    } codecs[] = {{"lzw", COMPRESSION_LZW},
                  {"lzw:2", COMPRESSION_LZW},
                  {"zip", COMPRESSION_ADOBE_DEFLATE},
                  {"packbits", COMPRESSION_PACKBITS}};
    bool tried = false;
    for (const auto &codec : codecs)
    {
        if (!TIFFIsCODECConfigured(codec.codec))
        {
            continue;
        }
        tried = true;
        const Files files;
        files.write({flat()});
        tifftest::ScratchNames names{"tool_pal2rgb_"};
        const std::string packed = names.name("packed.tif");
        ASSERT_TRUE(quiet(tifftest::runTool(
            "tiffcp", {"-c", codec.option, files.in, packed})));
        ASSERT_EQ(tag16(packed, TIFFTAG_COMPRESSION), codec.codec);
        ASSERT_TRUE(quiet(tifftest::runTool("pal2rgb", {packed, files.out})))
            << codec.option;
        EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), codec.codec)
            << codec.option;
        EXPECT_EQ(predictorOf(files), 0xFFFF) << codec.option;
        EXPECT_EQ(samples(files.out), flatRgb()) << codec.option;
        ASSERT_TRUE(quiet(
            tifftest::runTool("pal2rgb", {"-c", "none", packed, files.out})));
        EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
        EXPECT_EQ(samples(files.out), flatRgb()) << codec.option;
    }
    if (!tried)
    {
        GTEST_SKIP() << "no codec is configured";
    }
}

/* An input with the older Deflate code, 32946, keeps it.  The tool cannot
 * be asked for that code, so only such an input reaches it. */
TEST(Pal2RgbCompression, InputWithTheOldDeflateCodeKeepsIt)
{
    SKIP_WITHOUT(COMPRESSION_DEFLATE);
    const Files files;
    const ColourMap map = map16();
    const std::vector<uint16_t> red(map.red.begin(), map.red.end());
    const std::vector<uint16_t> green(map.green.begin(), map.green.end());
    const std::vector<uint16_t> blue(map.blue.begin(), map.blue.end());
    Bytes data = indices();
    TIFF *tif = TIFFOpen(files.in.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 4);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_PALETTE);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_DEFLATE);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 2);
    TIFFSetField(tif, TIFFTAG_COLORMAP, red.data(), green.data(), blue.data());
    const tmsize_t written = TIFFWriteEncodedStrip(
        tif, 0, data.data(), static_cast<tmsize_t>(data.size()));
    TIFFClose(tif);
    ASSERT_EQ(written, 8);
    ASSERT_EQ(tag16(files.in, TIFFTAG_COMPRESSION), COMPRESSION_DEFLATE);

    /* The library warns as it writes the output. */
    EXPECT_TRUE(ranExactly(
        files.run(), 0, "",
        "TIFFWriteDirectorySec: Warning, Creating TIFF with legacy Deflate "
        "codec identifier, COMPRESSION_ADOBE_DEFLATE is more widely "
        "supported.\n"));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_DEFLATE);
    EXPECT_EQ(predictorOf(files), 0xFFFF);
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
}

/* lzw and zip, with the predictors the library takes for 8-bit samples,
 * and the forms of the option's value which are accepted: any text after the
 * name, and a second number after the first.  Text after the name, as in
 * "lzwfoo", is ignored, though "nonex" and "packbitsx" are refused.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbCompression, LzwAndZipWithAndWithoutPredictor)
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
 * when the first row is written and removes the output, in both planar
 * configurations. */
TEST(Pal2RgbCompression, FailedRowWriteFailsAndRemovesTheOutput)
{
    SKIP_WITHOUT(COMPRESSION_LZW);
    for (const char *planar : {"contig", "separate"})
    {
        for (const char *value : {"lzw:3", "lzw:4"})
        {
            const Files files;
            const ToolResult result =
                files.convert(flat(), {"-p", planar, "-c", value});
            EXPECT_TRUE(failsWith(result, 1, "\"Predictor\""))
                << planar << ' ' << value;
            EXPECT_FALSE(fileExists(files.out)) << planar << ' ' << value;
        }
    }
}

/* The last -c chooses the scheme; a predictor given earlier stays for a
 * later scheme which takes one, and is not written otherwise. */
TEST(Pal2RgbCompression, RepeatedOption)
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

/* A scheme whose codec the build lacks is refused when the output is
 * written; nothing is left behind.  Runs only in a build without one of
 * them. */
TEST(Pal2RgbCompression, SchemeWhoseCodecIsMissingFails)
{
    const struct
    {
        const char *option;
        uint16_t codec;
        const char *message;
    } schemes[] = {
        {"lzw", COMPRESSION_LZW, "LZW compression support is not configured"},
        {"zip", COMPRESSION_ADOBE_DEFLATE,
         "AdobeDeflate compression support is not configured"},
        {"packbits", COMPRESSION_PACKBITS,
         "PackBits compression support is not configured"},
        {"jpeg:r", COMPRESSION_JPEG,
         "JPEG compression support is not configured"}};
    bool tried = false;
    for (const auto &scheme : schemes)
    {
        if (TIFFIsCODECConfigured(scheme.codec))
        {
            continue;
        }
        tried = true;
        const Files files;
        EXPECT_TRUE(failsWith(files.convert(flat(), {"-c", scheme.option}), 1,
                              scheme.message))
            << scheme.option;
        EXPECT_FALSE(fileExists(files.out)) << scheme.option;
    }
    if (!tried)
    {
        GTEST_SKIP() << "every codec is configured";
    }
}

/* Without the JPEG codec -c jpeg fails with a message about the image size,
 * not about the codec.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbCompression, JpegWithoutItsCodecReportsTheImageSize)
{
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is configured";
    }
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept?"));
    const ToolResult result = files.convert(flat(), {"-c", "jpeg"});
    EXPECT_TRUE(failsWith(result, 1,
                          "Could not determine correct image size for output. "
                          "Exiting.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* --------------------------------- JPEG ------------------------------ */

/* Convert flat() with @p options, which select JPEG, and check the tags
 * and that the output shows flat()'s colour within @p tolerance.  Set
 * @p warns for a low quality, at which the library warns that the tables
 * are coarse.  Returns the file. */
std::string jpeg(const Files &files, const std::vector<std::string> &options,
                 uint16_t photometric, int tolerance = 3, bool warns = false)
{
    const ToolResult result = files.convert(flat(), options);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    if (!warns)
    {
        EXPECT_TRUE(quiet(result));
    }
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), photometric);
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
    std::string error;
    const auto decoded = tifftest::decodeRGBA(files.out, 0, &error);
    EXPECT_TRUE(decoded.has_value()) << error;
    if (decoded.has_value())
    {
        EXPECT_EQ(decoded->width, 16U);
        EXPECT_EQ(decoded->height, 24U);
        for (const uint32_t pixel : decoded->pixels)
        {
            if (std::abs(static_cast<int>(TIFFGetR(pixel)) - kColour[0]) >
                    tolerance ||
                std::abs(static_cast<int>(TIFFGetG(pixel)) - kColour[1]) >
                    tolerance ||
                std::abs(static_cast<int>(TIFFGetB(pixel)) - kColour[2]) >
                    tolerance)
            {
                ADD_FAILURE() << "pixel " << TIFFGetR(pixel) << ' '
                              << TIFFGetG(pixel) << ' ' << TIFFGetB(pixel);
                break;
            }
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

/* The output is YCbCr, or with "r" RGB. */
TEST(Pal2RgbJpeg, YCbCrUnlessRaw)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    jpeg(files, {"-c", "jpeg"}, PHOTOMETRIC_YCBCR);
    jpeg(files, {"-c", "jpeg:r"}, PHOTOMETRIC_RGB);
    jpeg(files, {"-c", "jpeg:75:r"}, PHOTOMETRIC_RGB);
    jpeg(files, {"-c", "jpeg:r:75"}, PHOTOMETRIC_RGB);
    /* A later -c jpeg does not clear the earlier "r". */
    jpeg(files, {"-c", "jpeg:r", "-c", "jpeg"}, PHOTOMETRIC_RGB);
}

/* The quality shows in the quantisation tables; the default is 75, and the
 * last number given is the one used. */
TEST(Pal2RgbJpeg, Quality)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    const auto run =
        [&files](const std::vector<std::string> &options, int limit, bool warns)
    { jpeg(files, options, PHOTOMETRIC_YCBCR, limit, warns); };
    run({"-c", "jpeg"}, 3, false);
    const std::string standard = tables(files);
    ASSERT_FALSE(standard.empty());
    run({"-c", "jpeg:75"}, 3, false);
    EXPECT_EQ(tables(files), standard);
    run({"-c", "jpeg:10"}, 12, true);
    const std::string low = tables(files);
    EXPECT_NE(low, standard);
    run({"-c", "jpeg:50:10"}, 12, true);
    EXPECT_EQ(tables(files), low);
    run({"-c", "jpeg:10", "-c", "jpeg"}, 12, true);
    EXPECT_EQ(tables(files), low);
}

/* A quality over 100 is passed on to the library, which accepts it.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbJpeg, QualityOverOneHundredIsAccepted)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    jpeg(files, {"-c", "jpeg:100"}, PHOTOMETRIC_YCBCR);
    const std::string best = tables(files);
    jpeg(files, {"-c", "jpeg:101"}, PHOTOMETRIC_YCBCR);
    EXPECT_EQ(tables(files), best);
}

/* Any text after the name, or after the "r", is ignored.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbJpeg, TrailingText)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    const std::string standard = jpeg(files, {"-c", "jpeg"}, PHOTOMETRIC_YCBCR);
    EXPECT_EQ(jpeg(files, {"-c", "jpegfoo"}, PHOTOMETRIC_YCBCR), standard);
    const std::string raw = jpeg(files, {"-c", "jpeg:r"}, PHOTOMETRIC_RGB);
    for (const char *value : {"jpeg:raw", "jpeg:rgb"})
    {
        EXPECT_EQ(jpeg(files, {"-c", value}, PHOTOMETRIC_RGB), raw) << value;
    }
}

/* -r is rounded up by the library to a multiple of 16 rows when it is less
 * than the image's length. */
TEST(Pal2RgbJpeg, RowsPerStripIsRounded)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    for (const char *value : {"jpeg", "jpeg:r"})
    {
        const uint16_t photometric =
            std::string(value) == "jpeg" ? PHOTOMETRIC_YCBCR : PHOTOMETRIC_RGB;
        const auto rows = [&](const char *given)
        {
            jpeg(files, {"-c", value, "-r", given}, photometric);
            return tag32(files.out, TIFFTAG_ROWSPERSTRIP);
        };
        EXPECT_EQ(rows("1"), 16U) << value;
        EXPECT_EQ(rows("17"), 32U) << value;
        EXPECT_EQ(rows("24"), 24U) << value;
    }
}

/* Raw JPEG with separate planes writes each plane as a grey image. */
TEST(Pal2RgbJpeg, RawWithSeparatePlanes)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    jpeg(files, {"-c", "jpeg:r", "-p", "separate"}, PHOTOMETRIC_RGB);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_SEPARATE);
}

/* -p separate with the default YCbCr JPEG fails for a 16 by 24 image,
 * with the codec's message.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbJpeg, SeparatePlanesFail)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    const ToolResult result =
        files.convert(flat(), {"-c", "jpeg", "-p", "separate"});
    EXPECT_TRUE(failsWith(result, 1, "too many scanlines"));
    EXPECT_FALSE(fileExists(files.out));
}

/* A write which fails part way, as with a full disk, fails the run and
 * removes the output, with separate planes as with contiguous ones. */
TEST(Pal2RgbFailedWrite, SeparatePlanes)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const Files files;
    files.write({flat()});
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "pal2rgb", {"-p", "separate", files.in, files.out}, files.out));
}

} /* namespace */
