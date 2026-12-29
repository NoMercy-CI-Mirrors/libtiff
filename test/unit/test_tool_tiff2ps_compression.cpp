/*
 * Tests of the compression schemes of the inputs of tiff2ps
 * (tools/tiff2ps/).  Levels 2 and 3 pass the strips of some schemes through
 * to a PostScript filter, as they are in the file; the others, and every
 * scheme at level 1, are decoded by the library and written as samples.
 */

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <ostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiff_test_support.h"
#include "tool_bits.h"
#include "tool_codecs.h"
#include "tool_converter_inputs.h"
#include "tool_converter_readback.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using convertertool::greyImage;
using convertertool::rgbImage;
using tiff2psinputs::withExtra;
using toolbits::reverseEachByte;
using toolinputs::Image;
using toolinputs::longEntry;
using toolinputs::shortEntry;

/* @p image said to be compressed by @p compression, its strips being the
 * bytes of its data, which no codec made. */
Image compressedBy(Image image, uint16_t compression)
{
    image.entries.push_back(shortEntry(TIFFTAG_COMPRESSION, {compression}));
    return image;
}

Image withTag(Image image, const toolinputs::Entry &entry)
{
    image.entries.push_back(entry);
    return image;
}

/* The strips of @p path as TIFFReadRawStrip() gives them. */
std::vector<Bytes> stripsOf(const std::string &path)
{
    const convertertool::Output file(path);
    return convertertool::rawStrips(file.tif);
}

/* The output of level @p level ("-2" or "-3") in hexadecimal over @p image,
 * whose one image and the strips of the file are given. */
struct Written
{
    Level2Image image;
    std::vector<Bytes> strips;
    std::string source;
    std::string output;
};

Written passThroughFile(const std::string &path, const char *level = "-2")
{
    Written written;
    written.strips = stripsOf(path);
    written.output = outputOf(tiff2ps({level, "-8"}, {path}));
    written.image = level2Of(written.output, false);
    const size_t start = written.image.setup.find("{ % exec");
    const std::optional<Dictionary> entries = dictionaryOf(
        std::string_view(written.image.setup)
            .substr((std::min)(start, written.image.setup.size())));
    EXPECT_TRUE(entries) << written.image.setup;
    if (entries)
    {
        written.source = entries->at("/DataSource");
    }
    return written;
}

/* The same over a file of @p image. */
Written passThrough(const Image &image, const char *level = "-2")
{
    Files files;
    return passThroughFile(files.write({image}), level);
}

const char *const kHex = "currentfile /ASCIIHexDecode filter";

/* A grey image of 16 by 4 pixels of 1 bit whose strips are eight bytes of
 * ramp(). */
Image fax(uint16_t photometric = PHOTOMETRIC_MINISWHITE)
{
    return greyImage(16, 4, ramp(8), photometric, 1);
}

struct Passed
{
    const char *name;
    uint16_t compression;
    /* What follows the hexadecimal filter in /DataSource. */
    const char *filter;
};

inline void PrintTo(const Passed &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsPassedThrough : public testing::TestWithParam<Passed>
{
};

TEST_P(Tiff2PsPassedThrough, StripsAreTheFiles)
{
    const Passed &passed = GetParam();
    SKIP_WITHOUT_CODEC(passed.compression, passed.name);
    for (const char *level : {"-2", "-3"})
    {
        /* PostScript level 2 has no filter for Deflate; see
         * Tiff2PsDecoded. */
        if (std::string(level) == "-2" &&
            std::string(passed.filter).find("Flate") != std::string::npos)
        {
            continue;
        }
        const Written written = passThrough(
            compressedBy(greyImage(8, 2, ramp(16)), passed.compression), level);
        EXPECT_EQ(written.image.chunks, written.strips) << level;
        EXPECT_EQ(written.image.chunks, std::vector<Bytes>{ramp(16)});
        EXPECT_EQ(written.source, std::string(kHex) + passed.filter) << level;
    }
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2PsPassedThrough,
    testing::Values(
        Passed{"none", COMPRESSION_NONE, ""},
        Passed{"packbits", COMPRESSION_PACKBITS, " /RunLengthDecode filter"},
        Passed{"lzw", COMPRESSION_LZW, " /LZWDecode filter"},
        Passed{"adobe_deflate", COMPRESSION_ADOBE_DEFLATE,
               " /FlateDecode filter"},
        Passed{"deflate", COMPRESSION_DEFLATE, " /FlateDecode filter"}),
    [](const testing::TestParamInfo<Passed> &info)
    { return std::string(info.param.name); });

struct Fax
{
    const char *name;
    uint16_t compression;
    uint16_t optionsTag; /* 0 for none */
    uint32_t options;
    /* The parameters of the filter. */
    const char *parameters;
};

inline void PrintTo(const Fax &value, std::ostream *out) { *out << value.name; }

class Tiff2PsFax : public testing::TestWithParam<Fax>
{
};

/* CCITT strips are passed with the parameters of their scheme and options;
 * the Decode array of MinIsWhite is not reversed, 0 being black to the
 * filter. */
TEST_P(Tiff2PsFax, StripsArePassedWithTheirParameters)
{
    const Fax &scheme = GetParam();
    SKIP_WITHOUT_CODEC(scheme.compression, "CCITT");
    Image image = compressedBy(fax(), scheme.compression);
    if (scheme.optionsTag != 0)
    {
        image = withTag(image, longEntry(scheme.optionsTag, {scheme.options}));
    }
    const Written written = passThrough(image);
    EXPECT_EQ(written.image.chunks, written.strips);
    EXPECT_EQ(written.source, std::string(kHex) + " << " + scheme.parameters +
                                  " >> /CCITTFaxDecode filter");
    EXPECT_EQ(dictionaryOf(written.image.setup.substr(
                               written.image.setup.find("{ % exec")))
                  ->at("/Decode"),
              "[ 0 1 ]");
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2PsFax,
    testing::Values(
        Fax{"g3", COMPRESSION_CCITTFAX3, 0, 0,
            "/EndOfLine true /EndOfBlock false /Columns 16 /Rows 4"},
        Fax{"g3_2d", COMPRESSION_CCITTFAX3, TIFFTAG_GROUP3OPTIONS,
            GROUP3OPT_2DENCODING,
            "/EndOfLine true /EndOfBlock false /K 4 /Columns 16 /Rows 4"},
        Fax{"g3_all", COMPRESSION_CCITTFAX3, TIFFTAG_GROUP3OPTIONS,
            GROUP3OPT_2DENCODING | GROUP3OPT_UNCOMPRESSED | GROUP3OPT_FILLBITS,
            "/EndOfLine true /EndOfBlock false /K 4 /Uncompressed true "
            "/EncodedByteAlign true /Columns 16 /Rows 4"},
        Fax{"g4", COMPRESSION_CCITTFAX4, 0, 0, "/K -1 /Columns 16 /Rows 4"},
        Fax{"g4_uncompressed", COMPRESSION_CCITTFAX4, TIFFTAG_GROUP4OPTIONS,
            GROUP4OPT_UNCOMPRESSED,
            "/K -1 /Uncompressed true /Columns 16 /Rows 4"},
        Fax{"rle", COMPRESSION_CCITTRLE, 0, 0,
            "/Columns 16 /Rows 4 /EncodedByteAlign true /EndOfBlock false"},
        Fax{"rlew", COMPRESSION_CCITTRLEW, 0, 0,
            "/Columns 16 /Rows 4 /EncodedByteAlign true /EndOfBlock false"}),
    [](const testing::TestParamInfo<Fax> &info)
    { return std::string(info.param.name); });

TEST(Tiff2PsFaxParameters, MinIsBlackIsBlackIs1)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    const Written written = passThrough(
        compressedBy(fax(PHOTOMETRIC_MINISBLACK), COMPRESSION_CCITTFAX4));
    EXPECT_EQ(written.source, std::string(kHex) +
                                  " << /K -1 /Columns 16 /Rows 4 /BlackIs1 "
                                  "true >> /CCITTFaxDecode filter");
}

/* A width of 1728 is the filter's default and is left out. */
TEST(Tiff2PsFaxParameters, ColumnsOf1728AreLeftOut)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    const Written written = passThrough(
        compressedBy(greyImage(1728, 1, ramp(216), PHOTOMETRIC_MINISWHITE, 1),
                     COMPRESSION_CCITTFAX4));
    EXPECT_EQ(written.source,
              std::string(kHex) +
                  " << /K -1 /Rows 1 >> /CCITTFaxDecode filter");
}

/* With several strips /K and /Rows are the height of the strip. */
TEST(Tiff2PsFaxParameters, StripsUseTheStripsHeight)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT");
    Image image = compressedBy(fax(), COMPRESSION_CCITTFAX3);
    image.rowsPerStrip = 2;
    image = withTag(image,
                    longEntry(TIFFTAG_GROUP3OPTIONS, {GROUP3OPT_2DENCODING}));
    const Written written = passThrough(image);
    EXPECT_EQ(written.image.chunks, written.strips);
    EXPECT_EQ(written.image.chunks,
              (std::vector<Bytes>{part(ramp(8), 0, 4), part(ramp(8), 4, 4)}));
    EXPECT_EQ(written.source, std::string(kHex) +
                                  " << /EndOfLine true /EndOfBlock false /K "
                                  "im_h /Columns 16 /Rows im_h >> "
                                  "/CCITTFaxDecode filter");
}

/* The buffer is that of the longest strip of the file, which need not be the
 * first. */
TEST(Tiff2PsPassedStrips, ALaterStripMayBeLonger)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    Image image = compressedBy(greyImage(4, 2, {}), COMPRESSION_PACKBITS);
    image.data = ramp(10);
    image.rowsPerStrip = 1;
    image = withTag(image, longEntry(TIFFTAG_STRIPBYTECOUNTS, {2, 8}));
    Files files;
    const std::string path = files.write({image});
    const std::vector<Bytes> strips = stripsOf(path);
    ASSERT_EQ(strips.size(), 2u);
    ASSERT_EQ(strips[1].size(), 8u);
    const Level2Image written =
        level2Of(outputOf(tiff2ps({"-2", "-8"}, {path})), false);
    EXPECT_EQ(written.chunks, strips);
}

/* A tile is passed through with TIFFReadRawTile(), its parameters the tile's
 * size. */
TEST(Tiff2PsTiledPassThrough, TileBytesAreTheFiles)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    Image image =
        compressedBy(greyImage(16, 16, ramp(48)), COMPRESSION_PACKBITS);
    image.tiled = true;
    const Level2Image written = level2Of(converted({"-2", "-8"}, image), false);
    EXPECT_EQ(written.chunks, std::vector<Bytes>{ramp(48)});
    EXPECT_TRUE(contains(written.setup, "/RunLengthDecode filter"));
}

struct Predicted
{
    const char *name;
    uint16_t compression;
    const char *level;
    const char *filter;
};

inline void PrintTo(const Predicted &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsPredictor : public testing::TestWithParam<Predicted>
{
};

/* A horizontal predictor is a parameter of the filter. */
TEST_P(Tiff2PsPredictor, IsAParameterOfTheFilter)
{
    const Predicted &predicted = GetParam();
    SKIP_WITHOUT_CODEC(predicted.compression, predicted.name);
    const Image image =
        withTag(compressedBy(rgbImage(4, 2, ramp(24)), predicted.compression),
                shortEntry(TIFFTAG_PREDICTOR, {PREDICTOR_HORIZONTAL}));
    const Written written = passThrough(image, predicted.level);
    EXPECT_EQ(written.image.chunks, written.strips);
    EXPECT_EQ(written.source,
              std::string(kHex) +
                  " << /Predictor 2 /Columns 4 /Colors 3 /BitsPerComponent 8 "
                  ">> " +
                  predicted.filter + " filter");
    EXPECT_EQ(contains(written.image.setup, "% PostScript Level 3 only."),
              std::string(predicted.filter) == "/FlateDecode");
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2PsPredictor,
    testing::Values(Predicted{"lzw", COMPRESSION_LZW, "-2", "/LZWDecode"},
                    Predicted{"flate", COMPRESSION_ADOBE_DEFLATE, "-3",
                              "/FlateDecode"}),
    [](const testing::TestParamInfo<Predicted> &info)
    { return std::string(info.param.name); });

/* Strips of FillOrder 2 are passed with the bits of each byte reversed, and
 * decoded for level 1 the same way. */
TEST(Tiff2PsFillOrder, LeastSignificantBitFirstIsReversed)
{
    const Image image =
        withTag(greyImage(16, 1, {0x01, 0x23}, PHOTOMETRIC_MINISBLACK, 1),
                shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB}));
    const Written written = passThrough(image);
    EXPECT_EQ(written.image.chunks,
              std::vector<Bytes>{reverseEachByte(written.strips.at(0))});
    EXPECT_EQ(written.image.chunks, (std::vector<Bytes>{{0x80, 0xC4}}));
    EXPECT_EQ(dataOf(level1Of(converted({}, image))), (Bytes{0x80, 0xC4}));
}

TEST(Tiff2PsFillOrder, FaxStripsAreReversed)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    const Image image =
        withTag(compressedBy(fax(), COMPRESSION_CCITTFAX4),
                shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB}));
    const Written written = passThrough(image);
    EXPECT_EQ(written.image.chunks,
              std::vector<Bytes>{reverseEachByte(written.strips.at(0))});
}

struct Swapped
{
    const char *name;
    uint16_t compression;
    const char *level;
};

inline void PrintTo(const Swapped &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsSwappedStrips : public testing::TestWithParam<Swapped>
{
};

/* The strips of a 16-bit image of a little-endian file which are passed
 * through have their bytes swapped in pairs, an odd last one staying, so the
 * filter cannot read them; those of a big-endian file are not touched.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsSwappedStrips, AreSwappedForALittleEndianFile)
{
    const Swapped &swapped = GetParam();
    SKIP_WITHOUT_CODEC(swapped.compression, swapped.name);
    const Bytes strip = {1, 2, 3, 4, 5};
    for (const bool big : {false, true})
    {
        const std::string output = convertedFile(
            {swapped.level, "-8"},
            sixteenBitFile(big ? tifftest::RawTiff::ByteOrder::big
                               : tifftest::RawTiff::ByteOrder::little,
                           4, 1, PHOTOMETRIC_MINISBLACK, strip,
                           swapped.compression));
        EXPECT_EQ(level2Of(output, false).chunks,
                  (std::vector<Bytes>{big ? strip : Bytes{2, 1, 4, 3, 5}}))
            << big;
    }
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2PsSwappedStrips,
    testing::Values(Swapped{"lzw", COMPRESSION_LZW, "-2"},
                    Swapped{"packbits", COMPRESSION_PACKBITS, "-2"},
                    Swapped{"flate", COMPRESSION_ADOBE_DEFLATE, "-3"}),
    [](const testing::TestParamInfo<Swapped> &info)
    { return std::string(info.param.name); });

/* Associated alpha is matted into the compressed bytes of a strip passed
 * through.  Pairs (1, 255), (2, 255) and (3, 200) give 1, 2 and 58.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsAlphaPassThrough, TheCompressedBytesAreMatted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    Image image = greyImage(3, 1, {1, 255, 2, 255, 3, 200});
    image = compressedBy(withExtra(image, 2, {EXTRASAMPLE_ASSOCALPHA}),
                         COMPRESSION_PACKBITS);
    const Written written = passThrough(image);
    EXPECT_EQ(written.image.chunks, (std::vector<Bytes>{{1, 2, 58}}));
    EXPECT_EQ(written.source, std::string(kHex) + " /RunLengthDecode filter");
}

/* A file of one image of @p width by @p length of @p bits, compressed by
 * @p compression by the library, from the @p samples of the host.  The LONG
 * tag @p optionsTag, if not 0, is set to @p options. */
bool writeCompressed(const std::string &path, const char *mode,
                     uint16_t compression, uint32_t width, uint32_t length,
                     uint16_t bits, uint16_t photometric, const void *samples,
                     uint32_t optionsTag = 0, uint32_t options = 0)
{
    TIFF *tif = TIFFOpen(path.c_str(), mode);
    if (tif == nullptr)
    {
        return false;
    }
    const uint16_t perPixel = photometric == PHOTOMETRIC_RGB ? 3 : 1;
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, static_cast<int>(bits));
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<int>(perPixel));
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, static_cast<int>(photometric));
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, static_cast<int>(compression));
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length);
    if (optionsTag != 0)
    {
        TIFFSetField(tif, optionsTag, options);
    }
    const tmsize_t size = TIFFStripSize(tif);
    std::vector<uint8_t> copy(static_cast<size_t>(size));
    std::memcpy(copy.data(), samples, copy.size());
    const bool ok = TIFFWriteEncodedStrip(tif, 0, copy.data(), size) == size;
    TIFFClose(tif);
    return ok;
}

struct Decoded
{
    const char *name;
    uint16_t compression;
    uint16_t photometric;
    uint16_t bits;
};

inline void PrintTo(const Decoded &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsDecoded : public testing::TestWithParam<Decoded>
{
};

/* Level 1 writes the decoded samples of every scheme; levels 2 and 3 those
 * of the schemes which have no filter, without one in /DataSource. */
TEST_P(Tiff2PsDecoded, SamplesAreThoseOfTheInput)
{
    const Decoded &decoded = GetParam();
    SKIP_WITHOUT_CODEC(decoded.compression, decoded.name);
    const uint32_t width = 16;
    const uint32_t length = 4;
    const size_t perPixel = decoded.photometric == PHOTOMETRIC_RGB ? 3 : 1;
    const size_t size = (width * perPixel * decoded.bits + 7) / 8 * length;
    const Bytes samples = ramp(size);
    Files files;
    const std::string input = files.other("in.tif");
    ASSERT_TRUE(writeCompressed(input, "w", decoded.compression, width, length,
                                decoded.bits, decoded.photometric,
                                samples.data()));
    Bytes one = samples;
    if (decoded.photometric == PHOTOMETRIC_MINISWHITE)
    {
        for (uint8_t &byte : one)
        {
            byte = static_cast<uint8_t>(~byte);
        }
    }
    EXPECT_EQ(dataOf(level1Of(outputOf(tiff2ps({}, {input})))), one);
    /* Flate is passed through at level 3, and the schemes with filters at
     * both. */
    for (const char *level : {"-2", "-3"})
    {
        const bool passed = decoded.compression == COMPRESSION_LZW ||
                            decoded.compression == COMPRESSION_PACKBITS ||
                            decoded.compression == COMPRESSION_CCITTFAX4 ||
                            (decoded.compression == COMPRESSION_ADOBE_DEFLATE &&
                             std::string(level) == "-3");
        const Level2Image image =
            level2Of(outputOf(tiff2ps({level, "-8"}, {input})), false);
        if (passed)
        {
            EXPECT_EQ(image.chunks, stripsOf(input)) << level;
        }
        else
        {
            EXPECT_EQ(image.chunks, std::vector<Bytes>{samples}) << level;
            const std::optional<Dictionary> entries =
                dictionaryOf(image.setup.substr(image.setup.find("{ % exec")));
            ASSERT_TRUE(entries);
            EXPECT_EQ(entries->at("/DataSource"), kHex) << level;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2PsDecoded,
    testing::Values(
        Decoded{"lzw", COMPRESSION_LZW, PHOTOMETRIC_RGB, 8},
        Decoded{"packbits", COMPRESSION_PACKBITS, PHOTOMETRIC_MINISBLACK, 8},
        Decoded{"deflate", COMPRESSION_ADOBE_DEFLATE, PHOTOMETRIC_RGB, 8},
        Decoded{"g4", COMPRESSION_CCITTFAX4, PHOTOMETRIC_MINISWHITE, 1},
        Decoded{"zstd", COMPRESSION_ZSTD, PHOTOMETRIC_RGB, 8},
        Decoded{"lzma", COMPRESSION_LZMA, PHOTOMETRIC_MINISBLACK, 8}),
    [](const testing::TestParamInfo<Decoded> &info)
    { return std::string(info.param.name); });

/* A 16-bit strip which level 2 decodes is swapped by the order of the file,
 * not of the host: a big-endian file's samples are written in the host's
 * order, a little-endian file's in the order opposite to it.  So on a
 * little-endian host a big-endian file is wrong, and on a big-endian host a
 * little-endian one.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsDecodedSixteen, TheOrderDependsOnTheFileAndTheHost)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const std::vector<uint16_t> values = {0x1234, 0x5678};
    for (const char *mode : {"wl", "wb"})
    {
        Files files;
        const std::string input = files.other("in.tif");
        ASSERT_TRUE(writeCompressed(input, mode, COMPRESSION_ADOBE_DEFLATE, 2,
                                    1, 16, PHOTOMETRIC_MINISBLACK,
                                    values.data()));
        Bytes host(4);
        std::memcpy(host.data(), values.data(), host.size());
        if (std::string(mode) == "wl")
        {
            std::swap(host[0], host[1]);
            std::swap(host[2], host[3]);
        }
        const Level2Image image =
            level2Of(outputOf(tiff2ps({"-2", "-8"}, {input})), false);
        EXPECT_EQ(image.chunks, std::vector<Bytes>{host}) << mode;
        /* Level 1 is right for both. */
        EXPECT_EQ(dataOf(level1Of(outputOf(tiff2ps({}, {input})))),
                  (Bytes{0x12, 0x34, 0x56, 0x78}))
            << mode;
    }
}

/* ThunderScan is decoded: four pixels of 4 bits, two to a byte. */
TEST(Tiff2PsDecodedThunder, IsDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_THUNDERSCAN, "ThunderScan");
    /* 11xxxxxx gives a pixel of the value xxxx. */
    const Image image = compressedBy(
        greyImage(4, 2, {0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8},
                  PHOTOMETRIC_MINISBLACK, 4),
        COMPRESSION_THUNDERSCAN);
    const Bytes expected = {0x12, 0x34, 0x56, 0x78};
    EXPECT_EQ(dataOf(level1Of(converted({}, image))), expected);
    const Written written = passThrough(image);
    EXPECT_EQ(written.image.chunks, std::vector<Bytes>{expected});
    EXPECT_EQ(written.source, kHex);
}

struct Jpeg
{
    const char *name;
    uint16_t photometric;
};

inline void PrintTo(const Jpeg &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsJpeg : public testing::TestWithParam<Jpeg>
{
};

/* A JPEG image of one colour, written by the library; YCbCr is read as
 * RGB. */
bool writeJpeg(const std::string &path, uint16_t photometric,
               const Bytes &samples)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    const uint16_t perPixel = photometric == PHOTOMETRIC_MINISBLACK ? 1 : 3;
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 8);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<int>(perPixel));
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, static_cast<int>(photometric));
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8);
    TIFFSetField(tif, TIFFTAG_JPEGQUALITY, 100);
    if (photometric == PHOTOMETRIC_YCBCR)
    {
        TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    Bytes copy = samples;
    const bool ok =
        TIFFWriteEncodedStrip(tif, 0, copy.data(),
                              static_cast<tmsize_t>(copy.size())) >= 0;
    TIFFClose(tif);
    return ok;
}

/* Every byte of @p actual is within 2 of that of @p expected, which is as far
 * as a flat colour of JPEG of quality 100 is from the input. */
testing::AssertionResult near2(const Bytes &actual, const Bytes &expected)
{
    if (actual.size() != expected.size())
    {
        return testing::AssertionFailure()
               << actual.size() << " bytes, not " << expected.size();
    }
    for (size_t i = 0; i < actual.size(); i++)
    {
        if (actual[i] > expected[i] + 2 || expected[i] > actual[i] + 2)
        {
            return testing::AssertionFailure()
                   << "byte " << i << " is " << int{actual[i]} << ", not "
                   << int{expected[i]};
        }
    }
    return testing::AssertionSuccess();
}

/* JPEG is decoded, not passed to DCTDecode, at every level. */
TEST_P(Tiff2PsJpeg, IsDecodedToRgbOrGrey)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const uint16_t photometric = GetParam().photometric;
    const bool grey = photometric == PHOTOMETRIC_MINISBLACK;
    Bytes samples(size_t{16} * 8 * (grey ? 1 : 3));
    for (size_t i = 0; i < samples.size(); i++)
    {
        const uint8_t rgb[] = {100, 150, 200};
        samples[i] = grey ? uint8_t{128} : rgb[i % 3];
    }
    Files files;
    const std::string input = files.other("in.tif");
    ASSERT_TRUE(writeJpeg(input, photometric, samples));
    EXPECT_TRUE(
        near2(dataOf(level1Of(outputOf(tiff2ps({}, {input})))), samples));
    const std::string output = outputOf(tiff2ps({"-2", "-8"}, {input}));
    EXPECT_FALSE(contains(output, "DCTDecode"));
    const Level2Image image = level2Of(output, false);
    EXPECT_TRUE(contains(image.setup, grey ? "/DeviceGray setcolorspace\n"
                                           : "/DeviceRGB setcolorspace\n"));
    ASSERT_EQ(image.chunks.size(), 1u);
    EXPECT_TRUE(near2(image.chunks[0], samples));
}

INSTANTIATE_TEST_SUITE_P(Colours, Tiff2PsJpeg,
                         testing::Values(Jpeg{"grey", PHOTOMETRIC_MINISBLACK},
                                         Jpeg{"rgb", PHOTOMETRIC_RGB},
                                         Jpeg{"ycbcr", PHOTOMETRIC_YCBCR}),
                         [](const testing::TestParamInfo<Jpeg> &info)
                         { return std::string(info.param.name); });

/* The tiles of a JPEG YCbCr image of test/images are decoded to RGB, as the
 * library decodes them. */
TEST(Tiff2PsJpegReal, TilesAreDecodedToRgb)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const std::string input = tifftest::imagePath("quad-tile.jpg.tiff");
    TIFF *tif = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    std::vector<Bytes> tiles(TIFFNumberOfTiles(tif));
    for (uint32_t i = 0; i < tiles.size(); i++)
    {
        Bytes tile(static_cast<size_t>(TIFFTileSize(tif)));
        EXPECT_EQ(TIFFReadEncodedTile(tif, i, tile.data(),
                                      static_cast<tmsize_t>(tile.size())),
                  static_cast<tmsize_t>(tile.size()));
        tiles[i] = tile;
    }
    TIFFClose(tif);
    const Level2Image image =
        level2Of(outputOf(tiff2ps({"-2", "-8"}, {input})), false);
    EXPECT_EQ(image.chunks, tiles);
}

/* Old JPEG is decoded, but the library gives YCbCr as it is stored: the
 * strips are written as DeviceRGB, two bytes to a pixel for this image of
 * subsampling 2 by 1.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsOjpegReal, YcbcrSamplesAreWrittenAsRgb)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "Old JPEG");
    const std::string input =
        tifftest::imagePath("ojpeg_chewey_subsamp21_multi_strip.tiff");
    const convertertool::Output file(input);
    ASSERT_NE(file.tif, nullptr);
    const Bytes samples = convertertool::decodedStrips(file.tif);
    ASSERT_EQ(samples.size(), size_t{392} * 575 * 2);
    const ToolResult result = tiff2ps({"-2", "-8"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    const Level2Image image = level2Of(result.output, false);
    EXPECT_TRUE(contains(image.setup, "/DeviceRGB setcolorspace\n"));
    EXPECT_EQ(joined(image.chunks), samples);
}

/* At level 1 the scanlines of this image are read one by one, and the
 * library stops at the 48th of 575 (a program which uses the library alone
 * shows the same; see issue 337 in libtiff/tif_ojpeg.c).  What was read is
 * written, the YCbCr bytes as RGB, three of each 784 to a row; the page is
 * closed and the status 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsOjpegReal, LevelOneStopsWhereTheLibraryStops)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "Old JPEG");
    const std::string input =
        tifftest::imagePath("ojpeg_chewey_subsamp21_multi_strip.tiff");
    TIFF *tif = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    const auto size = static_cast<size_t>(TIFFScanlineSize(tif));
    ASSERT_EQ(size, size_t{392} * 2);
    /* The whole groups of three bytes of a row. */
    const size_t kept = size / 3 * 3;
    Bytes rows(kept * 575);
    Bytes line(size);
    uint32_t read = 0;
    while (read < 575 && TIFFReadScanline(tif, line.data(), read, 0) == 1)
    {
        std::copy(line.begin(),
                  line.begin() + static_cast<std::ptrdiff_t>(kept),
                  rows.begin() + static_cast<std::ptrdiff_t>(read * kept));
        read++;
    }
    TIFFClose(tif);
    ASSERT_GT(read, 0u);
    ASSERT_LT(read, 575u);
    const ToolResult result = tiff2ps({}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "libjpeg_session_active"))
        << result.errors;
    const Level1Image image = level1Of(result.output);
    EXPECT_EQ(image.banner,
              "%ImageData: 392 575 8 3 0 1 2 \"false 3 colorimage\"");
    EXPECT_EQ(dataOf(image), part(rows, 0, read * kept));
    EXPECT_TRUE(contains(result.output, "showpage\n"));
}

/*
 * The CCITT data which tiff2ps passes through is decoded here by the library,
 * with nothing but what the output says about it.  The meaning of the
 * parameters of the filter and their defaults are those of the
 * CCITTFaxDecode filter in Adobe's PostScript Language Reference, third
 * edition, and not of the code of tiff2ps:
 *
 *   /K (0)                    below 0 Group 4; 0 Group 3 one-dimensional;
 *                             above 0 Group 3 two-dimensional
 *   /EndOfLine (false)        TIFF's Group 3 has end-of-line codes and its
 *                             Group 4 has none; the helper's own rule is
 *                             that it is true for the first and false for
 *                             the second
 *   /EncodedByteAlign (false) rows start on byte boundaries: the fill bits
 *                             of Group3Options
 *   /Uncompressed (false)     the uncompressed mode bit of Group3Options or
 *                             Group4Options
 *   /Columns (1728)           ImageWidth
 *   /Rows (0)                 ImageLength
 *   /EndOfBlock (true)        TIFF's Group 3 strips do not end with a
 *                             return-to-control code, so it must be false
 *                             there
 *   /BlackIs1 (false)         the filter gives 0 for black and 1 for white,
 *                             and the reverse when true
 *
 * The filter reads the most significant bit of a byte first, FillOrder 1.
 *
 * The library decodes Group 3 data with or without fill bits, whatever
 * Group3Options says, so for Group 3 /EncodedByteAlign is compared with
 * where the end-of-line codes of the data end.  When it is false this needs
 * data in which some code does not end a byte.  For Group 4 it is refused
 * when true.  A wrong /Uncompressed is not detected: the library decodes
 * the data of these tests the same with the option or without it.  Nor is
 * a wrong /EndOfBlock detected for Group 4, for which the helper takes
 * either value and the library stops after the rows of the image.  The
 * helper does not read the colour space: it assumes DeviceGray.
 */

/* One byte for each pixel as it is painted in DeviceGray: 0 black, 1
 * white. */
using Pixels = Bytes;

/* The pixels of the packed rows @p samples of 1 bit, a sample of @p white
 * being white. */
Pixels pixelsOf(const Bytes &samples, uint32_t width, uint32_t length,
                unsigned white)
{
    const size_t stride = (size_t{width} + 7) / 8;
    Pixels pixels(size_t{width} * length);
    for (size_t y = 0; y < length; y++)
    {
        for (size_t x = 0; x < width; x++)
        {
            const unsigned bit =
                (samples[y * stride + x / 8] >> (7 - x % 8)) & 1U;
            pixels[y * width + x] = bit == white ? 1 : 0;
        }
    }
    return pixels;
}

testing::AssertionResult samePixels(const Pixels &actual,
                                    const Pixels &expected)
{
    if (actual.size() != expected.size())
    {
        return testing::AssertionFailure()
               << actual.size() << " pixels, not " << expected.size();
    }
    const auto at =
        std::mismatch(actual.begin(), actual.end(), expected.begin()).first;
    if (at == actual.end())
    {
        return testing::AssertionSuccess();
    }
    return testing::AssertionFailure()
           << "the pixels differ, first at " << (at - actual.begin());
}

/* The only strip of the file @p path, of 1 bit, decoded by the library; a
 * failure for any error or warning of it. */
testing::AssertionResult decodeStrip(const std::string &path, Bytes &decoded)
{
    tifftest::ErrorCapture diagnostics;
    TIFF *tif = TIFFOpenExt(path.c_str(), "r", diagnostics.options());
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    Bytes strip(static_cast<size_t>(TIFFStripSize(tif)));
    const tmsize_t read = TIFFReadEncodedStrip(
        tif, 0, strip.data(), static_cast<tmsize_t>(strip.size()));
    TIFFClose(tif);
    for (const auto *messages :
         {&diagnostics.errors(), &diagnostics.warnings()})
    {
        if (!messages->empty())
        {
            return testing::AssertionFailure() << messages->front();
        }
    }
    if (read != static_cast<tmsize_t>(strip.size()))
    {
        return testing::AssertionFailure() << "the strip was not decoded";
    }
    decoded = std::move(strip);
    return testing::AssertionSuccess();
}

/* Whether every end-of-line code of the Group 3 data @p data, at least 11
 * zero bits and a one, ends a byte when @p aligned, and not every one does
 * when not. */
testing::AssertionResult endOfLinesEndBytes(const Bytes &data, bool aligned)
{
    size_t zeros = 0;
    size_t codes = 0;
    size_t ending = 0;
    for (size_t i = 0; i < data.size() * 8; i++)
    {
        if (((data[i / 8] >> (7 - i % 8)) & 1U) == 0)
        {
            zeros++;
            continue;
        }
        if (zeros >= 11)
        {
            codes++;
            ending += i % 8 == 7 ? 1 : 0;
        }
        zeros = 0;
    }
    if (codes == 0 || (ending == codes) != aligned)
    {
        return testing::AssertionFailure()
               << ending << " of " << codes
               << " end-of-line codes end a byte, /EncodedByteAlign is "
               << (aligned ? "true" : "false");
    }
    return testing::AssertionSuccess();
}

/* The entry @p key of @p dictionary, or @p otherwise when it is left out. */
std::string entryOr(const Dictionary &dictionary, const char *key,
                    const char *otherwise)
{
    const auto found = dictionary.find(key);
    return found == dictionary.end() ? std::string(otherwise) : found->second;
}

/* The integer value of the entry @p key of @p dictionary, @p otherwise when
 * it is left out, which must be from @p lowest to @p highest.  The rule is
 * the helper's, not PostScript's: an optional sign and decimal digits only.
 * The language also has radix numbers, as 16#3D, but in the output of a
 * one-strip image, which is all the helper reads, tiff2ps writes these values
 * with PRIu32 (level2.c) or as the literal -1.  For several strips it writes
 * the name im_h for some of them; such output is refused before this. */
testing::AssertionResult integerEntry(const Dictionary &dictionary,
                                      const char *key, int64_t otherwise,
                                      int64_t lowest, int64_t highest,
                                      int64_t &value)
{
    const std::string text =
        entryOr(dictionary, key, std::to_string(otherwise).c_str());
    const char *first = text.c_str();
    const char *const end = first + text.size();
    /* std::from_chars() takes a '-' but no '+'. */
    if (text.size() > 1 && text[0] == '+' && text[1] != '-')
    {
        first++;
    }
    const auto [stop, error] = std::from_chars(first, end, value);
    if (error == std::errc::invalid_argument || stop != end)
    {
        return testing::AssertionFailure() << "parameter " << key << ' ' << text
                                           << " is no decimal integer";
    }
    if (error != std::errc() || value < lowest || value > highest)
    {
        return testing::AssertionFailure()
               << "parameter " << key << ' ' << text << " is not from "
               << lowest << " to " << highest;
    }
    return testing::AssertionSuccess();
}

/* The pixels which the one image of @p written paints, its data decoded as
 * the table above says. */
testing::AssertionResult paint(const Written &written, Pixels &pixels)
{
    const std::string head = std::string(kHex) + " << ";
    const std::string tail = " >> /CCITTFaxDecode filter";
    const std::string &source = written.source;
    if (source.size() < head.size() + tail.size() ||
        source.compare(0, head.size(), head) != 0 ||
        source.compare(source.size() - tail.size(), tail.size(), tail) != 0 ||
        written.image.chunks.size() != 1)
    {
        return testing::AssertionFailure()
               << "not one strip of CCITT data: " << source;
    }
    const std::optional<Dictionary> parameters = dictionaryOf(source);
    const size_t start = written.image.setup.find("{ % exec");
    const std::optional<Dictionary> image = dictionaryOf(
        std::string_view(written.image.setup)
            .substr((std::min)(start, written.image.setup.size())));
    if (!parameters || !image)
    {
        return testing::AssertionFailure() << "a dictionary cannot be read";
    }
    const std::array<std::string_view, 8> known = {
        "/K",       "/EndOfLine", "/EncodedByteAlign", "/Uncompressed",
        "/Columns", "/Rows",      "/EndOfBlock",       "/BlackIs1"};
    for (const auto &[key, value] : *parameters)
    {
        const bool boolean = key != "/K" && key != "/Columns" && key != "/Rows";
        const bool valid = !boolean || value == "true" || value == "false";
        if (std::find(known.begin(), known.end(), key) == known.end() || !valid)
        {
            return testing::AssertionFailure()
                   << "parameter " << key << ' ' << value;
        }
    }
    const auto flag = [&parameters](const char *key, const char *otherwise)
    { return entryOr(*parameters, key, otherwise) == "true"; };
    /* Of /K only the sign is used.  /Columns and /Rows become ImageWidth and
     * ImageLength, so they are checked before they are converted. */
    using Limits = std::numeric_limits<int64_t>;
    constexpr int64_t kLargest = std::numeric_limits<uint32_t>::max();
    int64_t k = 0;
    int64_t columnsRead = 0;
    int64_t rowsRead = 0;
    for (const testing::AssertionResult &entry :
         {integerEntry(*parameters, "/K", 0, Limits::min(), Limits::max(), k),
          integerEntry(*parameters, "/Columns", 1728, 1, kLargest, columnsRead),
          integerEntry(*parameters, "/Rows", 0, 1, kLargest, rowsRead)})
    {
        if (!entry)
        {
            return entry;
        }
    }
    const bool group4 = k < 0;
    const bool aligned = flag("/EncodedByteAlign", "false");
    const bool blackIs1 = flag("/BlackIs1", "false");
    const auto columns = static_cast<uint32_t>(columnsRead);
    const auto rows = static_cast<uint32_t>(rowsRead);
    if (flag("/EndOfLine", "false") == group4 ||
        (!group4 && flag("/EndOfBlock", "true")) || (group4 && aligned))
    {
        return testing::AssertionFailure()
               << "no TIFF strip has these parameters: " << source;
    }
    if (!group4)
    {
        const testing::AssertionResult codes =
            endOfLinesEndBytes(written.image.chunks[0], aligned);
        if (!codes)
        {
            return codes;
        }
    }
    /* The image takes the samples of the filter's rows as its own. */
    const std::string width = std::to_string(columns);
    const std::string height = std::to_string(rows);
    const std::string matrix =
        "[ " + width + " 0 0 -" + height + " 0 " + height + " ]";
    const std::string decode = entryOr(*image, "/Decode", "");
    if (entryOr(*image, "/Width", "") != width ||
        entryOr(*image, "/Height", "") != height ||
        entryOr(*image, "/ImageMatrix", "") != matrix ||
        entryOr(*image, "/BitsPerComponent", "") != "1" ||
        (decode != "[ 0 1 ]" && decode != "[ 1 0 ]"))
    {
        return testing::AssertionFailure()
               << "the image does not fit the filter: " << written.image.setup;
    }

    /* Group3Options and Group4Options have the same bit for it. */
    static_assert(GROUP3OPT_UNCOMPRESSED == GROUP4OPT_UNCOMPRESSED);
    uint32_t options = 0;
    if (flag("/Uncompressed", "false"))
    {
        options |= GROUP3OPT_UNCOMPRESSED;
    }
    if (k > 0)
    {
        options |= GROUP3OPT_2DENCODING;
    }
    if (aligned)
    {
        options |= GROUP3OPT_FILLBITS;
    }
    /* The library decodes the same bits whatever the photometric says. */
    Image strip = greyImage(
        columns, rows, written.image.chunks[0],
        blackIs1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_MINISWHITE, 1);
    strip = compressedBy(strip, group4 ? COMPRESSION_CCITTFAX4
                                       : COMPRESSION_CCITTFAX3);
    strip = withTag(strip, shortEntry(TIFFTAG_FILLORDER, {FILLORDER_MSB2LSB}));
    strip = withTag(
        strip, longEntry(group4 ? TIFFTAG_GROUP4OPTIONS : TIFFTAG_GROUP3OPTIONS,
                         {options}));
    Files files;
    Bytes decoded;
    const testing::AssertionResult result =
        decodeStrip(files.write({strip}), decoded);
    if (!result)
    {
        return result;
    }
    /* A bit of the library is 1 in a black run, which the filter gives as 0
     * unless BlackIs1; /Decode then makes the sample a grey level. */
    pixels = pixelsOf(decoded, columns, rows,
                      (decode == "[ 0 1 ]") == blackIs1 ? 1U : 0U);
    return testing::AssertionSuccess();
}

struct Encoded
{
    const char *name;
    uint16_t compression;
    uint32_t optionsTag; /* 0 for none */
    uint32_t options;
    uint32_t width;
};

inline void PrintTo(const Encoded &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsFaxDecoded : public testing::TestWithParam<Encoded>
{
};

/* Slanted bars, so that neighbouring rows differ by small shifts. */
Bytes bars(uint32_t width, uint32_t length)
{
    const size_t stride = (size_t{width} + 7) / 8;
    Bytes samples(stride * length);
    for (size_t y = 0; y < length; y++)
    {
        for (size_t x = 0; x < width; x++)
        {
            if ((x + 2 * y + x * y / 7) / 5 % 3 == 0)
            {
                samples[y * stride + x / 8] |=
                    static_cast<uint8_t>(0x80U >> (x % 8));
            }
        }
    }
    return samples;
}

/* The passed-through data, read with the parameters which tiff2ps wrote,
 * paints the input. */
TEST_P(Tiff2PsFaxDecoded, PaintsTheInput)
{
    const Encoded &encoded = GetParam();
    SKIP_WITHOUT_CODEC(encoded.compression, "CCITT");
    const uint32_t length = 12;
    const Bytes samples = bars(encoded.width, length);
    for (const uint16_t photometric :
         {uint16_t{PHOTOMETRIC_MINISWHITE}, uint16_t{PHOTOMETRIC_MINISBLACK}})
    {
        Files files;
        const std::string input = files.other("in.tif");
        ASSERT_TRUE(writeCompressed(
            input, "w", encoded.compression, encoded.width, length, 1,
            photometric, samples.data(), encoded.optionsTag, encoded.options));
        const Written written = passThroughFile(input);
        EXPECT_EQ(written.image.chunks, written.strips) << photometric;
        Pixels pixels;
        ASSERT_TRUE(paint(written, pixels)) << photometric;
        EXPECT_TRUE(samePixels(
            pixels, pixelsOf(samples, encoded.width, length,
                             photometric == PHOTOMETRIC_MINISBLACK ? 1U : 0U)))
            << photometric;
    }
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2PsFaxDecoded,
    testing::Values(
        Encoded{"g3_1d", COMPRESSION_CCITTFAX3, 0, 0, 61},
        Encoded{"g3_1d_aligned", COMPRESSION_CCITTFAX3, TIFFTAG_GROUP3OPTIONS,
                GROUP3OPT_FILLBITS, 61},
        Encoded{"g3_2d", COMPRESSION_CCITTFAX3, TIFFTAG_GROUP3OPTIONS,
                GROUP3OPT_2DENCODING, 61},
        Encoded{"g3_2d_aligned", COMPRESSION_CCITTFAX3, TIFFTAG_GROUP3OPTIONS,
                GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS, 61},
        Encoded{"g4", COMPRESSION_CCITTFAX4, 0, 0, 61},
        Encoded{"g4_default_columns", COMPRESSION_CCITTFAX4, 0, 0, 1728}),
    [](const testing::TestParamInfo<Encoded> &info)
    { return std::string(info.param.name); });

/* A parameter of the filter as tiff2ps writes it for a Group 4 image of 61
 * by 12 pixels, what it is replaced by, and the failure of paint() then;
 * empty when it still paints. */
struct Edited
{
    const char *name;
    const char *from;
    const char *to;
    const char *failure;
};

inline void PrintTo(const Edited &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsFaxHelper : public testing::TestWithParam<Edited>
{
};

TEST_P(Tiff2PsFaxHelper, ReadsDecimalIntegersOnly)
{
    const Edited &edited = GetParam();
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    const Bytes samples = bars(61, 12);
    Files files;
    const std::string input = files.other("in.tif");
    ASSERT_TRUE(writeCompressed(input, "w", COMPRESSION_CCITTFAX4, 61, 12, 1,
                                PHOTOMETRIC_MINISWHITE, samples.data(), 0, 0));
    Written written = passThroughFile(input);
    Pixels pixels;
    ASSERT_TRUE(paint(written, pixels));
    const size_t at = written.source.find(edited.from);
    ASSERT_NE(at, std::string::npos) << written.source;
    written.source.replace(at, std::strlen(edited.from), edited.to);
    const testing::AssertionResult result = paint(written, pixels);
    const std::string failure = edited.failure;
    if (failure.empty())
    {
        EXPECT_TRUE(result);
        return;
    }
    EXPECT_FALSE(result);
    EXPECT_TRUE(contains(result.message(), failure)) << result.message();
}

INSTANTIATE_TEST_SUITE_P(
    Forms, Tiff2PsFaxHelper,
    testing::Values(
        Edited{"signed_columns", "/Columns 61", "/Columns +61", ""},
        Edited{"fraction_columns", "/Columns 61", "/Columns 61.5",
               "/Columns 61.5 is no decimal integer"},
        Edited{"radix_columns", "/Columns 61", "/Columns 16#3D",
               "/Columns 16#3D is no decimal integer"},
        Edited{"exponent_rows", "/Rows 12", "/Rows 1e3",
               "/Rows 1e3 is no decimal integer"},
        Edited{"fraction_k", "/K -1", "/K 0.5", "/K 0.5 is no decimal integer"},
        Edited{"two_signs_k", "/K -1", "/K +-1",
               "/K +-1 is no decimal integer"},
        Edited{"negative_columns", "/Columns 61", "/Columns -1",
               "/Columns -1 is not from 1 to 4294967295"},
        Edited{"zero_columns", "/Columns 61", "/Columns 0",
               "/Columns 0 is not from 1 to 4294967295"},
        Edited{"wide_columns", "/Columns 61", "/Columns 4294967296",
               "/Columns 4294967296 is not from 1 to 4294967295"},
        Edited{"negative_rows", "/Rows 12", "/Rows -12",
               "/Rows -12 is not from 1 to 4294967295"},
        Edited{"large_k", "/K -1", "/K 9223372036854775808",
               "/K 9223372036854775808 is not from "},
        /* A width which a TIFF can have, but not that of the image. */
        Edited{"widest_columns", "/Columns 61", "/Columns 4294967295",
               "the image does not fit the filter"}),
    [](const testing::TestParamInfo<Edited> &info)
    { return std::string(info.param.name); });

/* The strip of test/images/testfax4.tiff, the file of issue 46 of data which
 * the library once could not decode, is passed through as it is, and the
 * library decodes it under the parameters of the output as it decodes the
 * file.  (Observed once, outside the tests: Ghostscript 10.08.1 cannot read
 * all of this strip.)
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFaxReal, TheStripOfTestfax4IsPassedAsItIs)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    const std::string input = tifftest::imagePath("testfax4.tiff");
    const Written written = passThroughFile(input);
    ASSERT_EQ(written.strips.size(), 1u);
    EXPECT_TRUE(written.image.chunks == written.strips);
    Bytes decoded;
    ASSERT_TRUE(decodeStrip(input, decoded));
    Pixels pixels;
    ASSERT_TRUE(paint(written, pixels));
    /* MinIsWhite */
    EXPECT_TRUE(samePixels(pixels, pixelsOf(decoded, 2453, 3369, 0)));
}

} // namespace
