/*
 * Black-box tests of what tiffdither writes besides the dithered samples:
 * tags, FillOrder, rows per strip and compression.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdither.h"

using namespace tiffdithertool;
using tifftest::fileExists;

namespace
{

using Rows = std::vector<std::string>;

/* ---------------------------------- tags -------------------------------- */

TEST(TiffditherOutput, TagsOfTheImage)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(grey(3, Bytes(6, 0)), uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 3U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(tag16(files.out, TIFFTAG_BITSPERSAMPLE), 1);
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    const Output output(files.out);
    char *description = nullptr;
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_IMAGEDESCRIPTION, &description),
              1);
    EXPECT_EQ(std::string(description), "Dithered B&W version of " + files.in);
}

/* The photometric interpretation is copied, and the bits are made from the
 * sample values whatever it is. */
TEST(TiffditherOutput, PhotometricIsCopiedAndBitsDoNotDependOnIt)
{
    for (const uint16_t photometric :
         {uint16_t{PHOTOMETRIC_MINISWHITE}, uint16_t{PHOTOMETRIC_MINISBLACK}})
    {
        const Files files;
        Image image = gradient();
        image.photometric = photometric;
        ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
        EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), photometric);
        EXPECT_EQ(bitRows(files.out), Rows{kGradientBits}) << photometric;
    }
}

/* Orientation and resolution are copied; other descriptive tags are not, and
 * ImageDescription is replaced. */
TEST(TiffditherOutput, CopiedAndDroppedTags)
{
    const std::vector<std::string> copied = {"Orientation", "XResolution",
                                             "YResolution", "ResolutionUnit"};
    const std::vector<std::string> dropped = {
        "DocumentName", "Make",     "Model",    "PageName", "XPosition",
        "PageNumber",   "Software", "DateTime", "Artist",   "HostComputer"};
    const auto among =
        [](const std::vector<std::string> &names, const TagValue &what)
    { return std::find(names.begin(), names.end(), what.name) != names.end(); };
    const std::vector<TagValue> all = copyableTags(1);
    const std::vector<std::string> replaced = {"ImageDescription"};
    const auto wanted = [&](const TagValue &what)
    {
        return among(copied, what) || among(dropped, what) ||
               among(replaced, what);
    };
    const auto count =
        static_cast<size_t>(std::count_if(all.begin(), all.end(), wanted));
    ASSERT_EQ(count, copied.size() + dropped.size() + replaced.size());
    std::vector<TagValue> tags(count);
    std::copy_if(all.begin(), all.end(), tags.begin(), wanted);
    Image image = gradient();
    image.entries = std::vector<Entry>(count);
    std::transform(tags.begin(), tags.end(), image.entries.begin(),
                   [](const TagValue &what) { return what.entry; });
    const Files files;
    ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
    const Output output(files.out);
    for (const TagValue &what : tags)
    {
        std::string expected;
        if (among(copied, what))
        {
            expected = what.text;
        }
        else if (among(replaced, what))
        {
            expected = "Dithered B&W version of " + files.in;
        }
        EXPECT_EQ(tagText(output.tif, what), expected) << what.name;
    }
}

/* ------------------------------- FillOrder ------------------------------ */

/* 01000000 (the second of 8 samples set) is 0x40, or 0x02 with the bits
 * reversed in the file. */
Image secondSet() { return grey(8, {0, 255, 0, 0, 0, 0, 0, 0}); }

TEST(TiffditherOutput, FillOrderOption)
{
    const struct
    {
        std::vector<std::string> options;
        uint16_t tag;
        uint8_t raw;
    } cases[] = {{{"-f", "lsb2msb"}, FILLORDER_LSB2MSB, 0x02},
                 {{"-f", "msb2lsb"}, FILLORDER_MSB2LSB, 0x40},
                 {{"-f", "lsb2msb", "-f", "msb2lsb"}, FILLORDER_MSB2LSB, 0x40},
                 {{"-f", "msb2lsb", "-f", "lsb2msb"}, FILLORDER_LSB2MSB, 0x02}};
    for (const auto &c : cases)
    {
        const Files files;
        ASSERT_TRUE(quiet(files.convert(secondSet(), uncompressed(c.options))));
        EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), c.tag);
        EXPECT_EQ(rawStrip(files.out), Bytes{c.raw});
        EXPECT_EQ(bitRows(files.out), Rows{"01000000"});
    }
}

/* Without -f the FillOrder of the input is copied, or left out. */
TEST(TiffditherOutput, FillOrderOfTheInputIsCopied)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(secondSet(), uncompressed())));
    EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), 0xFFFF);
    EXPECT_EQ(rawStrip(files.out), Bytes{0x40});

    Image image = secondSet();
    image.entries = {shortEntry(TIFFTAG_FILLORDER, {FILLORDER_MSB2LSB})};
    ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
    EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), FILLORDER_MSB2LSB);
    EXPECT_EQ(rawStrip(files.out), Bytes{0x40});
}

/* An input with FillOrder 2 has its sample bytes reversed: the byte 0x01 is
 * the sample 128. */
TEST(TiffditherOutput, FillOrderOfTheInputIsHonoured)
{
    const Files files;
    Image image = grey(1, {0x01});
    image.entries = {shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB})};
    ASSERT_TRUE(quiet(files.convert(image, uncompressed({"-t", "127"}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(bitRows(files.out), Rows{"1"});
    EXPECT_EQ(rawStrip(files.out), Bytes{0x01});
}

/* ----------------------------- rows per strip --------------------------- */

TEST(TiffditherOutput, RowsPerStrip)
{
    const struct
    {
        std::vector<std::string> options;
        uint32_t rows;
        uint32_t strips;
    } cases[] = {/* the library's default: 8192 bytes of rows of one byte */
                 {{}, 8192, 1},           {{"-r", "0"}, 8192, 1},
                 {{"-r", "-1"}, 8192, 1}, {{"-r", "4294967295"}, 8192, 1},
                 {{"-r", "1"}, 1, 5},     {{"-r", "2"}, 2, 3},
                 {{"-r", "100"}, 100, 1}, {{"-r", "1", "-r", "2"}, 2, 3}};
    for (const auto &c : cases)
    {
        const Files files;
        ASSERT_TRUE(quiet(
            files.convert(grey(8, Bytes(40, 255)), uncompressed(c.options))));
        const Output output(files.out);
        EXPECT_EQ(convertertool::tag32(output.tif, TIFFTAG_ROWSPERSTRIP),
                  c.rows);
        EXPECT_EQ(TIFFNumberOfStrips(output.tif), c.strips);
        EXPECT_EQ(bitRows(output.tif), Rows(5, "11111111"));
    }
}

/* The default chosen for the first directory is used for the later ones: the
 * second image, twice as wide, would have 4096 rows of its own.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherOutput, DefaultRowsPerStripIsCarriedToLaterDirectories)
{
    const Files files;
    files.write({grey(8, Bytes(8, 0)), grey(16, Bytes(16, 0))});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 0), 8192U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP, 1), 8192U);
}

/* ------------------------------ compression ----------------------------- */

/* Run tiffdither with @p options on the gradient; the output has the
 * compression @p compression and the dithered bits. */
void checkCompression(const std::vector<std::string> &options,
                      uint16_t compression, const Files &files)
{
    ASSERT_TRUE(quiet(files.convert(gradient(), options)));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), compression);
    EXPECT_EQ(bitRows(files.out), Rows{kGradientBits});
}

/* The input here is uncompressed, but the output is PackBits: the manual page
 * says the input's Compression is used by default.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherOutput, DefaultCompressionIsPackBits)
{
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    checkCompression({}, COMPRESSION_PACKBITS, files);
}

TEST(TiffditherOutput, NoneAndPackBits)
{
    const Files files;
    checkCompression({"-c", "none"}, COMPRESSION_NONE, files);
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    checkCompression({"-c", "packbits"}, COMPRESSION_PACKBITS, files);
    checkCompression({"-c", "none", "-c", "packbits"}, COMPRESSION_PACKBITS,
                     files);
}

/* Every form of -c g3 and the Group3Options which it gives.  Only the start
 * of the name and of each option is compared, so trailing characters are
 * taken.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherOutput, Group3Options)
{
    SKIP_WITHOUT(COMPRESSION_CCITTFAX3);
    const uint32_t twoD = GROUP3OPT_2DENCODING;
    const uint32_t fill = GROUP3OPT_FILLBITS;
    const struct
    {
        std::vector<std::string> options;
        uint32_t expected;
    } cases[] = {{{"-c", "g3"}, 0},
                 {{"-c", "g3:1d"}, 0},
                 {{"-c", "g3:2d"}, twoD},
                 {{"-c", "g3:fill"}, fill},
                 {{"-c", "g3:2d:fill"}, twoD | fill},
                 {{"-c", "g3:fill:1d"}, fill},
                 {{"-c", "g3:2d:1d"}, 0},
                 /* trailing characters */
                 {{"-c", "g3junk"}, 0},
                 {{"-c", "g3x:fill"}, fill},
                 {{"-c", "g3:2dxx"}, twoD},
                 /* options of an earlier -c are kept */
                 {{"-c", "g3:2d", "-c", "g3"}, twoD},
                 {{"-c", "g3:2d", "-c", "g3:fill"}, twoD | fill},
                 {{"-c", "g3:2d", "-c", "g3:1d"}, 0},
                 {{"-c", "g3:fill", "-c", "none", "-c", "g3"}, fill}};
    for (const auto &c : cases)
    {
        const Files files;
        checkCompression(c.options, COMPRESSION_CCITTFAX3, files);
        EXPECT_EQ(tag32(files.out, TIFFTAG_GROUP3OPTIONS), c.expected)
            << c.options.back();
    }
}

TEST(TiffditherOutput, Group4)
{
    SKIP_WITHOUT(COMPRESSION_CCITTFAX4);
    const Files files;
    checkCompression({"-c", "g4"}, COMPRESSION_CCITTFAX4, files);
    checkCompression({"-c", "g3:2d", "-c", "g4"}, COMPRESSION_CCITTFAX4, files);
}

/* Predictor 0 writes no tag, 1 does.  Trailing characters after the name are
 * taken.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherOutput, LzwAndZip)
{
    const struct
    {
        const char *value;
        uint16_t compression;
        uint16_t predictor; /* 0xFFFF for no tag */
    } cases[] = {{"lzw", COMPRESSION_LZW, 0xFFFF},
                 {"lzw:0", COMPRESSION_LZW, 0xFFFF},
                 {"lzw:1", COMPRESSION_LZW, 1},
                 {"lzwjunk", COMPRESSION_LZW, 0xFFFF},
                 {"zip", COMPRESSION_ADOBE_DEFLATE, 0xFFFF},
                 {"zip:1", COMPRESSION_ADOBE_DEFLATE, 1},
                 {"zipper", COMPRESSION_ADOBE_DEFLATE, 0xFFFF}};
    for (const auto &c : cases)
    {
        if (!TIFFIsCODECConfigured(c.compression))
        {
            continue;
        }
        const Files files;
        checkCompression({"-c", c.value}, c.compression, files);
        EXPECT_EQ(tag16(files.out, TIFFTAG_PREDICTOR), c.predictor) << c.value;
    }
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW) &&
        !TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        GTEST_SKIP() << "neither LZW nor Deflate is configured";
    }
}

/* The run failed with @p message and left no output. */
void checkRefusedByCodec(const std::vector<std::string> &options,
                         const std::string &message)
{
    const Files files;
    EXPECT_TRUE(
        tifftest::failsWith(files.convert(gradient(), options), 1, message));
    EXPECT_FALSE(fileExists(files.out));
}

/* Horizontal differencing, which the usage text gives as its example of -c
 * lzw:2, is not possible with 1-bit samples.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherOutput, PredictorTwoAlwaysFails)
{
    SKIP_WITHOUT(COMPRESSION_LZW);
    checkRefusedByCodec({"-c", "lzw:2"}, "not supported with 1-bit samples");
    /* the predictor is kept for a later -c zip */
    if (TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        checkRefusedByCodec({"-c", "lzw:2", "-c", "zip"},
                            "not supported with 1-bit samples");
    }
}

TEST(TiffditherOutput, ZipPredictorIsRefusedByTheCodec)
{
    SKIP_WITHOUT(COMPRESSION_ADOBE_DEFLATE);
    checkRefusedByCodec({"-c", "zip:9"}, "\"Predictor\" value 9 not supported");
}

/* A predictor given for another compression is ignored. */
TEST(TiffditherOutput, PredictorIsIgnoredWithoutLzwOrZip)
{
    SKIP_WITHOUT(COMPRESSION_LZW);
    const Files files;
    checkCompression({"-c", "lzw:2", "-c", "none"}, COMPRESSION_NONE, files);
}

} // namespace
