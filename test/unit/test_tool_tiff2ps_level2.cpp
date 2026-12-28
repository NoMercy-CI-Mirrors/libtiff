/*
 * Tests of the images of PostScript levels 2 and 3 of tiff2ps
 * (tools/tiff2ps.c): the colour space, the image dictionary and the operator,
 * the procedures which read strips and tiles, and the data decoded from
 * ASCII85 or hexadecimal back to the samples of the input.  The compression
 * schemes are in test_tool_tiff2ps_compression.cpp and the palette images in
 * test_tool_tiff2ps_palette.cpp.
 */

#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tool_codecs.h"
#include "tool_converter_inputs.h"
#include "tool_converter_readback.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using convertertool::greyImage;
using convertertool::rgbImage;
using convertertool::tiledFileBytes;
using tiff2psinputs::cmykImage;
using tiff2psinputs::withExtra;
using toolinputs::Image;

struct Level
{
    const char *name;
    std::vector<std::string> options;
    bool ascii85;
    /* The /DataSource of an image without a filter of its own. */
    const char *source;
};

inline void PrintTo(const Level &value, std::ostream *out)
{
    *out << value.name;
}

std::vector<Level> levels()
{
    return {{"level2", {"-2"}, true, "im_stream"},
            {"level3", {"-3"}, true, "im_stream"},
            {"level2hex",
             {"-2", "-8"},
             false,
             "currentfile /ASCIIHexDecode filter"},
            {"level3hex",
             {"-3", "-8"},
             false,
             "currentfile /ASCIIHexDecode filter"}};
}

/* The setup of @p image from where its exec block starts, past the colour
 * space. */
std::string_view blockOf(const Level2Image &image)
{
    const size_t start = image.setup.find("{ % exec");
    return start == std::string::npos
               ? std::string_view()
               : std::string_view(image.setup).substr(start);
}

Dictionary dictionary(const Level2Image &image)
{
    const std::optional<Dictionary> entries = dictionaryOf(blockOf(image));
    EXPECT_TRUE(entries) << image.setup;
    return entries.value_or(Dictionary());
}

/* The lines before the exec block: the colour space and the procedures of
 * the position. */
std::string before(const Level2Image &image)
{
    return image.setup.substr(0, image.setup.find("{ % exec"));
}

/* The image of level 2 of @p image with "-2 -8" and @p options. */
Level2Image hexImage(const Image &image,
                     const std::vector<std::string> &options = {},
                     const std::string &errors = std::string())
{
    std::vector<std::string> all(options.size() + 2);
    all[0] = "-2";
    all[1] = "-8";
    std::copy(options.begin(), options.end(), all.begin() + 2);
    return level2Of(converted(all, image, errors), false);
}

class Tiff2PsLevel2 : public testing::TestWithParam<Level>
{
};

INSTANTIATE_TEST_SUITE_P(Levels, Tiff2PsLevel2, testing::ValuesIn(levels()),
                         [](const testing::TestParamInfo<Level> &info)
                         { return std::string(info.param.name); });

TEST_P(Tiff2PsLevel2, GreyImage)
{
    const Level &level = GetParam();
    const std::string output =
        converted(level.options, greyImage(4, 2, ramp(8)));
    const Level2Image image = level2Of(output, level.ascii85);
    EXPECT_EQ(before(image), "% PostScript Level 2 only.\n"
                             "/DeviceGray setcolorspace\n");
    EXPECT_EQ(dictionary(image), (Dictionary{
                                     {"/ImageType", "1"},
                                     {"/Width", "4"},
                                     {"/Height", "2"},
                                     {"/ImageMatrix", "[ 4 0 0 -2 0 2 ]"},
                                     {"/BitsPerComponent", "8"},
                                     {"/Interpolate", "true"},
                                     {"/Decode", "[ 0 1 ]"},
                                     {"/DataSource", level.source},
                                 }));
    EXPECT_EQ(operatorAfterDictionary(blockOf(image)), "image");
    EXPECT_EQ(contains(image.setup, "/ASCII85Decode"), level.ascii85);
    EXPECT_EQ(
        contains(image.setup, "im_stream status { im_stream flushfile } if"),
        level.ascii85);
    EXPECT_EQ(image.chunks, std::vector<Bytes>{ramp(8)});
    EXPECT_TRUE(contains(output, "showpage\n"));
}

/* The data of level 2 is written for each length which ends a group of
 * ASCII85 differently. */
TEST_P(Tiff2PsLevel2, DataOfEveryLengthPastAGroup)
{
    const Level &level = GetParam();
    for (const uint32_t width : {4U, 5U, 6U, 7U})
    {
        const Level2Image image =
            level2Of(converted(level.options, greyImage(width, 1, ramp(width))),
                     level.ascii85);
        EXPECT_EQ(image.chunks, std::vector<Bytes>{ramp(width)}) << width;
    }
}

/* ASCII85 writes a group of four zero bytes as "z", but not the last,
 * shorter group.  Hexadecimal lines hold 36 bytes. */
TEST(Tiff2PsLevel2Lines, ZerosAndLineLengths)
{
    const Level2Image zeros =
        level2Of(converted({"-2"}, greyImage(13, 1, Bytes(13))), true);
    EXPECT_EQ(zeros.chunks, std::vector<Bytes>{Bytes(13)});
    const std::string output = converted({"-2"}, greyImage(13, 1, Bytes(13)));
    EXPECT_TRUE(contains(output, "exec\nzzz!!~>\nend\n")) << output;

    const std::string long85 = converted({"-2"}, greyImage(64, 4, ramp(256)));
    const std::string_view data = *pstool::after(long85, "exec");
    EXPECT_EQ(data.find('\n'), 75u);
    EXPECT_EQ(data.find('\n', 76), 151u);
    const std::string hex =
        converted({"-2", "-8"}, greyImage(64, 4, ramp(256)));
    EXPECT_EQ(pstool::after(hex, "exec")->find('\n'), 72u);
}

struct Depth
{
    const char *name;
    uint16_t bits;
    uint32_t width;
    size_t rowBytes;
};

inline void PrintTo(const Depth &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel2Depth : public testing::TestWithParam<Depth>
{
};

/* The samples are passed as the file holds them, of any depth. */
TEST_P(Tiff2PsLevel2Depth, KeepsThePackedSamples)
{
    const Depth &depth = GetParam();
    const Bytes data = ramp(depth.rowBytes * 2);
    const Level2Image image = hexImage(
        greyImage(depth.width, 2, data, PHOTOMETRIC_MINISBLACK, depth.bits));
    const Dictionary entries = dictionary(image);
    EXPECT_EQ(entries.at("/BitsPerComponent"), std::to_string(depth.bits));
    EXPECT_EQ(entries.at("/Width"), std::to_string(depth.width));
    EXPECT_EQ(image.chunks, std::vector<Bytes>{data});
}

INSTANTIATE_TEST_SUITE_P(Depths, Tiff2PsLevel2Depth,
                         testing::Values(Depth{"one", 1, 9, 2},
                                         Depth{"two", 2, 5, 2},
                                         Depth{"four", 4, 3, 2}),
                         [](const testing::TestParamInfo<Depth> &info)
                         { return std::string(info.param.name); });

/* MinIsWhite samples are not inverted: the Decode array does it. */
TEST(Tiff2PsLevel2Grey, MinIsWhiteIsDecodedInReverse)
{
    const Level2Image image =
        hexImage(greyImage(4, 1, {0, 1, 254, 255}, PHOTOMETRIC_MINISWHITE));
    EXPECT_EQ(dictionary(image).at("/Decode"), "[ 1 0 ]");
    EXPECT_EQ(image.chunks, (std::vector<Bytes>{{0, 1, 254, 255}}));
}

/* 16-bit samples are written most significant byte first from the file's
 * bytes.  The dictionary says 16 bits a component, which PostScript does not
 * allow.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel2Grey, SixteenBitsAreWrittenMostSignificantByteFirst)
{
    /* The values 0x1234 and 0x5678. */
    const Bytes msb = {0x12, 0x34, 0x56, 0x78};
    const Bytes lsb = {0x34, 0x12, 0x78, 0x56};
    for (const bool big : {false, true})
    {
        const Level2Image image = level2Of(
            convertedFile(
                {"-2", "-8"},
                sixteenBitFile(big ? tifftest::RawTiff::ByteOrder::big
                                   : tifftest::RawTiff::ByteOrder::little,
                               2, 1, PHOTOMETRIC_MINISBLACK, big ? msb : lsb)),
            false);
        EXPECT_EQ(dictionary(image).at("/BitsPerComponent"), "16");
        EXPECT_EQ(image.chunks, std::vector<Bytes>{msb}) << big;
    }
}

TEST(Tiff2PsLevel2Colour, RgbAndCmyk)
{
    const Level2Image rgb = hexImage(rgbImage(4, 2, ramp(24)));
    EXPECT_TRUE(contains(rgb.setup, "/DeviceRGB setcolorspace\n"));
    EXPECT_EQ(dictionary(rgb).at("/Decode"), "[ 0 1 0 1 0 1 ]");
    EXPECT_EQ(rgb.chunks, std::vector<Bytes>{ramp(24)});

    const Image cmyk = cmykImage(2, 2, ramp(16));
    const Level2Image image = hexImage(cmyk);
    EXPECT_TRUE(contains(image.setup, "/DeviceCMYK setcolorspace\n"));
    EXPECT_EQ(dictionary(image).at("/Decode"), "[ 0 1 0 1 0 1 0 1 ]");
    EXPECT_EQ(image.chunks, std::vector<Bytes>{ramp(16)});
}

TEST(Tiff2PsLevel2Options, InterpolateAndImagemask)
{
    const Image bilevel = greyImage(8, 1, {0xA5}, PHOTOMETRIC_MINISWHITE, 1);
    const Level2Image plain = hexImage(bilevel, {"-i", "0"});
    EXPECT_EQ(dictionary(plain).at("/Interpolate"), "false");
    EXPECT_EQ(operatorAfterDictionary(blockOf(plain)), "image");
    const Level2Image mask = hexImage(bilevel, {"-m"});
    EXPECT_EQ(operatorAfterDictionary(blockOf(mask)), "imagemask");
    EXPECT_EQ(mask.chunks, std::vector<Bytes>{Bytes{0xA5}});
    /* -m changes only 1-bit images. */
    const Level2Image grey = hexImage(greyImage(2, 1, {1, 2}), {"-m"});
    EXPECT_EQ(operatorAfterDictionary(blockOf(grey)), "image");
}

/* Strips are read by one image each, from a procedure run once a strip which
 * moves the image down, and /Height is that of the strip. */
TEST_P(Tiff2PsLevel2, StripsAreOneImageEach)
{
    const Level &level = GetParam();
    const Level2Image image =
        level2Of(convertedFile(level.options,
                               stripFileBytes(4, 5, 1, PHOTOMETRIC_MINISBLACK,
                                              2, ramp(20))),
                 level.ascii85);
    EXPECT_EQ(squeezed(before(image)),
              "/DeviceGray setcolorspace /im_y 0 def /im_h 2 def");
    EXPECT_TRUE(contains(squeezed(blockOf(image)), "{ 3 { <<") ||
                contains(squeezed(blockOf(image)), "{ 3 { /im_stream"))
        << image.setup;
    const Dictionary entries = dictionary(image);
    EXPECT_EQ(entries.at("/Height"), "im_h");
    EXPECT_EQ(entries.at("/ImageMatrix"), "[ 4 0 0 -5 0 5 im_y sub ]");
    EXPECT_TRUE(contains(squeezed(blockOf(image)),
                         "/im_y im_y 2 add def /im_h 5 im_y sub dup 2 gt "
                         "{ pop 2 } if def } repeat }"))
        << image.setup;
    EXPECT_EQ(image.chunks,
              (std::vector<Bytes>{part(ramp(20), 0, 8), part(ramp(20), 8, 8),
                                  part(ramp(20), 16, 4)}));
}

/* One strip needs no repeat. */
TEST(Tiff2PsLevel2Strips, OneStripHasNoProcedure)
{
    const Level2Image image = hexImage(greyImage(4, 5, ramp(20)));
    EXPECT_FALSE(contains(image.setup, "repeat"));
    EXPECT_FALSE(contains(image.setup, "im_y"));
    EXPECT_EQ(dictionary(image).at("/Height"), "5");
}

/* The bytes of tile @p tile of a grey image of @p width by @p length whose
 * pixels are ramp(), in tiles of @p tileWidth by @p tileLength, padded with
 * zeros. */
Bytes tileOfRamp(size_t width, size_t length, size_t tileWidth,
                 size_t tileLength, size_t tile)
{
    const Bytes pixels = ramp(width * length);
    const size_t across = (width + tileWidth - 1) / tileWidth;
    const size_t left = (tile % across) * tileWidth;
    const size_t top = (tile / across) * tileLength;
    Bytes bytes(tileWidth * tileLength);
    for (size_t y = 0; y < tileLength && top + y < length; y++)
    {
        for (size_t x = 0; x < tileWidth && left + x < width; x++)
        {
            bytes[y * tileWidth + x] = pixels[(top + y) * width + left + x];
        }
    }
    return bytes;
}

struct Tiles
{
    const char *name;
    uint32_t width, length, tileWidth, tileLength;
    size_t count;
    /* The colour space and procedures of the position, squeezed. */
    const char *before;
    const char *matrix;
    /* The lines which move the position after an image, squeezed. */
    const char *moves;
};

inline void PrintTo(const Tiles &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel2Tiles : public testing::TestWithParam<Tiles>
{
};

/* Each tile is one image, of the size of the tile; a clip holds those which
 * reach past the image. */
TEST_P(Tiff2PsLevel2Tiles, AreOneImageEach)
{
    const Tiles &tiles = GetParam();
    const Image grey = greyImage(tiles.width, tiles.length,
                                 ramp(size_t{tiles.width} * tiles.length));
    const Level2Image image = level2Of(
        convertedFile({"-2", "-8"},
                      tiledFileBytes(grey, tiles.tileWidth, tiles.tileLength)),
        false);
    EXPECT_EQ(squeezed(before(image)), tiles.before);
    const Dictionary entries = dictionary(image);
    EXPECT_EQ(entries.at("/Width"), std::to_string(tiles.tileWidth));
    EXPECT_EQ(entries.at("/Height"), std::to_string(tiles.tileLength));
    EXPECT_EQ(entries.at("/ImageMatrix"), tiles.matrix);
    EXPECT_EQ(squeezed(blockOf(image))
                  .substr(squeezed(blockOf(image)).find(">> image ") + 9),
              tiles.moves)
        << image.setup;
    std::vector<Bytes> expected(tiles.count);
    for (size_t i = 0; i < expected.size(); i++)
    {
        expected[i] = tileOfRamp(tiles.width, tiles.length, tiles.tileWidth,
                                 tiles.tileLength, i);
    }
    EXPECT_EQ(image.chunks, expected);
}

INSTANTIATE_TEST_SUITE_P(
    Arrangements, Tiff2PsLevel2Tiles,
    testing::Values(
        Tiles{"both_ways_with_a_remainder", 40, 20, 16, 16, 6,
              "/DeviceGray setcolorspace 0 0 1 1 rectclip /im_x 0 def "
              "/im_y 0 def",
              "[ 40 0 0 -20 im_x neg 20 im_y sub ]",
              "/im_x im_x 16 add def im_x 40 ge { /im_x 0 def "
              "/im_y im_y 16 add def } if } repeat }"},
        Tiles{"two_across", 32, 16, 16, 16, 2,
              "/DeviceGray setcolorspace /im_x 0 def",
              "[ 32 0 0 -16 im_x neg 16 ]", "/im_x im_x 16 add def } repeat }"},
        Tiles{"two_down", 16, 32, 16, 16, 2,
              "/DeviceGray setcolorspace /im_y 0 def",
              "[ 16 0 0 -32 0 32 im_y sub ]",
              "/im_y im_y 16 add def } repeat }"},
        Tiles{"one_larger_than_the_image", 16, 16, 32, 32, 1,
              "/DeviceGray setcolorspace 0 0 1 1 rectclip",
              "[ 16 0 0 -16 0 16 ]", "}"}),
    [](const testing::TestParamInfo<Tiles> &info)
    { return std::string(info.param.name); });

/* Separate planes of RGB are written as three images, each of which the
 * dictionary says has three sources, the same filter thrice.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsLevel2, SeparatePlanesAreOneImageAPlane)
{
    const Level &level = GetParam();
    const Bytes interleaved = ramp(12);
    const Level2Image image =
        level2Of(converted(level.options,
                           rgbImage(2, 2, interleaved, PLANARCONFIG_SEPARATE)),
                 level.ascii85);
    const Dictionary entries = dictionary(image);
    EXPECT_EQ(entries.at("/MultipleDataSources"), "true");
    EXPECT_EQ(entries.at("/DataSource"),
              level.ascii85 ? std::string("[ im_stream dup dup ]")
                            : std::string("[ currentfile /ASCIIHexDecode "
                                          "filter dup dup ]"));
    EXPECT_EQ(entries.at("/Height"), "im_h");
    EXPECT_EQ(squeezed(before(image)),
              "/DeviceRGB setcolorspace /im_y 0 def /im_h 2 def");
    const Bytes planes = convertertool::toPlanes(interleaved, 3);
    EXPECT_EQ(image.chunks,
              (std::vector<Bytes>{part(planes, 0, 4), part(planes, 4, 4),
                                  part(planes, 8, 4)}));
}

/* A grey image with alpha in separate planes has two sources, and each plane
 * is matted as if it held grey and alpha in turn.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel2Planes, GreyAlphaPlanesAreMattedWithThemselves)
{
    Image image = withExtra(greyImage(4, 1, {100, 200, 40, 30, 255, 255, 0, 0}),
                            2, {EXTRASAMPLE_ASSOCALPHA});
    image.planar = PLANARCONFIG_SEPARATE;
    Files files;
    const ToolResult result = tiff2ps({"-2", "-8"}, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(contains(result.errors, "Ignoring extra samples"));
    const Level2Image written = level2Of(result.output, false);
    EXPECT_EQ(dictionary(written).at("/DataSource"),
              "[ currentfile /ASCIIHexDecode filter dup ]");
    EXPECT_EQ(written.chunks, (std::vector<Bytes>{{155, 9}, {255, 255}}));
}

/* Extra samples which are not alpha stay in the data, although the
 * dictionary has only the colour samples.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel2Extra, UnassociatedSamplesStayInTheData)
{
    const Image rgb =
        convertertool::rgbaImage(2, 1, ramp(8), EXTRASAMPLE_UNASSALPHA);
    const Level2Image written = hexImage(rgb);
    EXPECT_EQ(dictionary(written).at("/Decode"), "[ 0 1 0 1 0 1 ]");
    EXPECT_EQ(written.chunks, std::vector<Bytes>{ramp(8)});

    const Image grey = withExtra(greyImage(4, 1, ramp(8)), 2, {0});
    EXPECT_EQ(hexImage(grey).chunks, std::vector<Bytes>{ramp(8)});

    const Image cmyk = withExtra(cmykImage(1, 1, ramp(5)), 5, {0});
    const Level2Image separated = hexImage(cmyk);
    EXPECT_EQ(dictionary(separated).at("/Decode"), "[ 0 1 0 1 0 1 0 1 ]");
    EXPECT_EQ(separated.chunks, std::vector<Bytes>{ramp(5)});
}

/* CMYK with associated alpha is not matted, unlike at level 1, and all five
 * samples stay.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel2Extra, CmykAlphaIsNotMatted)
{
    const Image cmyk = withExtra(
        cmykImage(2, 1, {10, 20, 30, 40, 255, 100, 110, 120, 130, 200}), 5,
        {EXTRASAMPLE_ASSOCALPHA});
    EXPECT_EQ(hexImage(cmyk).chunks, std::vector<Bytes>{cmyk.data});
}

/* Associated alpha with grey is matted against white, as at level 1. */
TEST(Tiff2PsLevel2Extra, GreyAlphaIsMatted)
{
    const Image grey =
        withExtra(greyImage(4, 1, {10, 255, 100, 200, 5, 128, 0, 0}), 2,
                  {EXTRASAMPLE_ASSOCALPHA});
    EXPECT_EQ(hexImage(grey).chunks, (std::vector<Bytes>{{10, 155, 132, 255}}));
}

/* RGB with associated alpha is matted, but only as many bytes as there are
 * pixels are then written: a third of the image.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsLevel2, RgbAlphaIsCutToAThird)
{
    const Level &level = GetParam();
    const Image image = convertertool::rgbaImage(
        2, 2, {10, 20, 30, 255, 100, 110, 120, 200, 5, 5, 5, 128, 0, 0, 0, 0},
        EXTRASAMPLE_ASSOCALPHA);
    const Level2Image written =
        level2Of(converted(level.options, image), level.ascii85);
    EXPECT_EQ(dictionary(written).at("/Decode"), "[ 0 1 0 1 0 1 ]");
    /* the first 4 of the 12 matted bytes 10 20 30 155 165 175 ... */
    EXPECT_EQ(written.chunks, (std::vector<Bytes>{{10, 20, 30, 155}}));
}

/* Without a PhotometricInterpretation one sample is MinIsBlack, or
 * MinIsWhite when the data is fax compressed. */
TEST(Tiff2PsLevel2Grey, MissingPhotometric)
{
    Image grey = greyImage(2, 1, {1, 2});
    grey.omit = {TIFFTAG_PHOTOMETRIC};
    const Level2Image image = hexImage(grey);
    EXPECT_EQ(dictionary(image).at("/Decode"), "[ 0 1 ]");
    EXPECT_EQ(image.chunks, (std::vector<Bytes>{{1, 2}}));
}

TEST(Tiff2PsLevel2Grey, MissingPhotometricOfFaxDataIsMinIsWhite)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT");
    Image fax = greyImage(8, 1, {0x00, 0x11}, PHOTOMETRIC_MINISBLACK, 1);
    fax.omit = {TIFFTAG_PHOTOMETRIC};
    fax.entries = {
        toolinputs::shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_CCITTFAX3})};
    const Level2Image image = hexImage(fax);
    /* The fax filter paints 0 black, so the array does not reverse it, and
     * there is no BlackIs1, which MinIsBlack would have. */
    EXPECT_EQ(dictionary(image).at("/Decode"), "[ 0 1 ]");
    EXPECT_FALSE(contains(image.setup, "BlackIs1")) << image.setup;
}

/* Uncompressed YCbCr is written as a grey colour space with three
 * components of Decode.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLevel2Colour, YcbcrIsWrittenAsGrey)
{
    const Level2Image image =
        hexImage(convertertool::ycbcrImage(2, 2, ramp(12)));
    EXPECT_TRUE(contains(image.setup, "/DeviceGray setcolorspace\n"));
    EXPECT_EQ(dictionary(image).at("/Decode"), "[ 0 1 0 1 0 1 ]");
    EXPECT_EQ(image.chunks, std::vector<Bytes>{ramp(12)});
}

/* A LogL or LogLuv image of 2 by 1 pixels, a black one and a bright one,
 * written by the library. */
bool writeLog(const std::string &path, uint16_t photometric)
{
    const uint16_t samples = photometric == PHOTOMETRIC_LOGL ? 1 : 3;
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 2);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<int>(samples));
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, static_cast<int>(photometric));
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT);
    /* Luminance, or CIE XYZ with X = Y = Z. */
    float row[6] = {0.0F, 100.0F};
    if (samples == 3)
    {
        row[0] = row[1] = row[2] = 0.0F;
        row[3] = row[4] = row[5] = 100.0F;
    }
    const bool ok = TIFFWriteScanline(tif, row, 0, 0) == 1;
    TIFFClose(tif);
    return ok;
}

/* The library converts LogL and LogLuv to 8 bits: a black pixel is 0 and a
 * luminance of 100 is 255 in every channel.  The dictionary is that of grey
 * or RGB. */
TEST(Tiff2PsLevel2Colour, LogLuminanceAndLogLuv)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_SGILOG, "SGILog");
    for (const bool colour : {false, true})
    {
        const uint16_t photometric =
            colour ? PHOTOMETRIC_LOGLUV : PHOTOMETRIC_LOGL;
        const Bytes expected =
            colour ? Bytes{0, 0, 0, 255, 255, 255} : Bytes{0, 255};
        Files files;
        const std::string input = files.other("log.tif");
        ASSERT_TRUE(writeLog(input, photometric));
        const Level2Image two =
            level2Of(outputOf(tiff2ps({"-2", "-8"}, {input})), false);
        EXPECT_TRUE(contains(two.setup, colour
                                            ? "/DeviceRGB setcolorspace\n"
                                            : "/DeviceGray setcolorspace\n"));
        EXPECT_EQ(dictionary(two).at("/BitsPerComponent"), "8");
        EXPECT_EQ(two.chunks, std::vector<Bytes>{expected}) << colour;
        const Level1Image one = level1Of(outputOf(tiff2ps({}, {input})));
        EXPECT_EQ(dataOf(one), expected) << colour;
    }
}

/* Images of test/images of several strips or tiles: the chunks one after
 * another are the samples of the input. */
struct Real
{
    const char *name;
    const char *file;
};

inline void PrintTo(const Real &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel2Real : public testing::TestWithParam<Real>
{
};

TEST_P(Tiff2PsLevel2Real, DataIsThatOfTheInput)
{
    const std::string input = tifftest::imagePath(GetParam().file);
    const convertertool::Output file(input);
    ASSERT_NE(file.tif, nullptr);
    Bytes expected = convertertool::scanlines(file.tif);
    ASSERT_FALSE(expected.empty());
    if (convertertool::tag16(file.tif, TIFFTAG_BITSPERSAMPLE) == 16)
    {
        for (size_t i = 0; i + 1 < expected.size(); i += 2)
        {
            uint16_t value = 0;
            std::memcpy(&value, &expected[i], 2);
            expected[i] = static_cast<uint8_t>(value >> 8);
            expected[i + 1] = static_cast<uint8_t>(value);
        }
    }
    const Level2Image image =
        level2Of(outputOf(tiff2ps({"-2", "-8"}, {input})), false);
    EXPECT_EQ(joined(image.chunks), expected);
}

INSTANTIATE_TEST_SUITE_P(
    Images, Tiff2PsLevel2Real,
    testing::Values(Real{"grey8", "minisblack-1c-8b.tiff"},
                    Real{"grey16", "minisblack-1c-16b.tiff"},
                    Real{"bilevel", "miniswhite-1c-1b.tiff"},
                    Real{"rgb8", "rgb-3c-8b.tiff"},
                    Real{"rgb16", "rgb-3c-16b.tiff"}),
    [](const testing::TestParamInfo<Real> &info)
    { return std::string(info.param.name); });

} // namespace
