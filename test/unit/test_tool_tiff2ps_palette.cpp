/*
 * Tests of the palette images of tiff2ps (tools/tiff2ps.c).  Level 1 writes
 * each index as the red, green and blue of its entry of the colour map;
 * levels 2 and 3 write the map as the string of an Indexed colour space and
 * the indices as they are.
 */

#include <array>
#include <cstdint>
#include <ostream>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tool_converter_inputs.h"
#include "tool_converter_readback.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using convertertool::ColourMap;
using convertertool::paletteImage;
using toolinputs::Image;

/* The 8-bit colour of the entry @p i of the maps of these tests. */
std::array<uint8_t, 3> colour(uint32_t i)
{
    return {static_cast<uint8_t>(i), static_cast<uint8_t>(255 - i),
            static_cast<uint8_t>(i * 3)};
}

/* A map of 2^@p bits entries whose 16-bit values are 257 times colour(), so
 * that the 8 bits of each are exactly colour(). */
ColourMap sixteenBitMap(uint16_t bits)
{
    const size_t entries = size_t{1} << bits;
    ColourMap map{std::vector<uint32_t>(entries),
                  std::vector<uint32_t>(entries),
                  std::vector<uint32_t>(entries)};
    for (size_t i = 0; i < entries; i++)
    {
        const std::array<uint8_t, 3> entry = colour(static_cast<uint32_t>(i));
        map.red[i] = entry[0] * 257U;
        map.green[i] = entry[1] * 257U;
        map.blue[i] = entry[2] * 257U;
    }
    return map;
}

Image indexed(uint32_t width, uint32_t length, uint16_t bits,
              const Bytes &indices, const ColourMap &map)
{
    Image image = paletteImage(width, length, map, indices);
    image.bits = bits;
    return image;
}

/* The red, green and blue of each of @p indices. */
Bytes coloursOf(const std::vector<uint32_t> &indices)
{
    Bytes bytes(indices.size() * 3);
    for (size_t i = 0; i < indices.size(); i++)
    {
        const std::array<uint8_t, 3> entry = colour(indices[i]);
        for (size_t c = 0; c < 3; c++)
        {
            bytes[3 * i + c] = entry[c];
        }
    }
    return bytes;
}

/* The bytes of the colours of the entries 0 to 2^@p bits - 1. */
Bytes wholeMap(uint16_t bits)
{
    std::vector<uint32_t> all(size_t{1} << bits);
    for (size_t i = 0; i < all.size(); i++)
    {
        all[i] = static_cast<uint32_t>(i);
    }
    return coloursOf(all);
}

struct Packed
{
    const char *name;
    uint16_t bits;
    uint32_t width;
    Bytes row;
    /* The indices which level 1 writes for one row, in order. */
    std::vector<uint32_t> written;
};

inline void PrintTo(const Packed &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsLevel1Palette : public testing::TestWithParam<Packed>
{
};

/* Level 1 expands each byte into its colours, the index in the low bits
 * first and the padding of the row included, so the pixels of a byte come out
 * reversed and a row holds more than the width of pixels.  The banner keeps
 * the depth of the input but the image has 8 bits a sample.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsLevel1Palette, ExpandsEachByteLowBitsFirst)
{
    const Packed &packed = GetParam();
    Bytes data(packed.row.size() * 2);
    std::copy(packed.row.begin(), packed.row.end(), data.begin());
    std::copy(packed.row.begin(), packed.row.end(),
              data.begin() + static_cast<std::ptrdiff_t>(packed.row.size()));
    const std::string output =
        converted({}, indexed(packed.width, 2, packed.bits, data,
                              sixteenBitMap(packed.bits)));
    const Level1Image image = level1Of(output);
    const std::string width = std::to_string(packed.width);
    EXPECT_EQ(image.banner, "%ImageData: " + width + " 2 " +
                                std::to_string(packed.bits) +
                                " 3 0 1 2 \"false 3 colorimage\"");
    EXPECT_EQ(image.preamble,
              "/scanLine " + std::to_string(packed.row.size() * 3) +
                  " string def\n" + width + " 2 8\n[" + width +
                  " 0 0 -2 0 2]\n"
                  "{currentfile scanLine readhexstring pop} bind\n");
    EXPECT_EQ(image.op, "false 3 colorimage");
    std::vector<uint32_t> twice(packed.written.size() * 2);
    std::copy(packed.written.begin(), packed.written.end(), twice.begin());
    std::copy(packed.written.begin(), packed.written.end(),
              twice.begin() +
                  static_cast<std::ptrdiff_t>(packed.written.size()));
    EXPECT_EQ(dataOf(image), coloursOf(twice));
    EXPECT_TRUE(contains(output, "/bwproc {\n"));
}

INSTANTIATE_TEST_SUITE_P(
    Depths, Tiff2PsLevel1Palette,
    testing::Values(Packed{"eight", 8, 4, {0, 1, 2, 3}, {0, 1, 2, 3}},
                    /* pixels 1, 2, 3 and a padding nibble of 0 */
                    Packed{"four", 4, 3, {0x12, 0x30}, {2, 1, 0, 3}},
                    /* pixels 1, 2, 3 and 4 */
                    Packed{"four_even", 4, 4, {0x12, 0x34}, {2, 1, 4, 3}},
                    /* pixels 0, 1, 2, 3 */
                    Packed{"two", 2, 4, {0x1B}, {3, 2, 1, 0}},
                    /* pixels 1, 0, 1, 1, 0, 0, 0, 1 */
                    Packed{"one", 1, 8, {0xB1}, {1, 0, 0, 0, 1, 1, 0, 1}}),
    [](const testing::TestParamInfo<Packed> &info)
    { return std::string(info.param.name); });

/* A line of level 1 is ended before the index which brings it to 36 bytes:
 * 11 colours of an 8-bit image. */
TEST(Tiff2PsLevel1Palette, LineLengths)
{
    const std::string output =
        converted({}, indexed(20, 1, 8, ramp(20), sixteenBitMap(8)));
    EXPECT_EQ(level1Of(output).data.find('\n'), 66u);
}

/* A colour map with no value of 256 or more is taken as one of 8 bits, with a
 * warning. */
TEST(Tiff2PsPalette, EightBitMapIsUsedAsItIs)
{
    const ColourMap map{{0, 10, 20, 255}, {1, 11, 21, 254}, {2, 12, 22, 253}};
    Files files;
    const ToolResult result =
        tiff2ps({}, {files.write({indexed(4, 1, 2, {0x1B}, map)})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(contains(result.errors, "Assuming 8-bit colormap"))
        << result.errors;
    /* The pixels 0, 1, 2, 3 written as 3, 2, 1, 0. */
    EXPECT_EQ(dataOf(level1Of(result.output)),
              (Bytes{255, 254, 253, 20, 21, 22, 10, 11, 12, 0, 1, 2}));
}

/* Otherwise every value is brought to 8 bits as value * 255 / 65535, cut off:
 * 511 gives 1 (1.99), 256 gives 0 (0.996), 65535 gives 255. */
TEST(Tiff2PsPalette, SixteenBitValuesAreTruncatedToEight)
{
    const ColourMap map{{511, 256}, {65535, 0}, {255, 65534}};
    const std::string output =
        converted({"-2", "-8"}, indexed(2, 1, 1, {0x40}, map));
    const std::optional<ColourTable> table =
        colourTable(level2Of(output, false).setup, false);
    ASSERT_TRUE(table);
    EXPECT_EQ(table->bytes, (Bytes{1, 255, 0, 0, 0, 254}));
}

struct Level
{
    const char *name;
    std::vector<std::string> options;
    bool ascii85;
};

inline void PrintTo(const Level &value, std::ostream *out)
{
    *out << value.name;
}

std::vector<Level> levels()
{
    return {{"level2", {"-2"}, true},
            {"level3", {"-3"}, true},
            {"level2hex", {"-2", "-8"}, false},
            {"level3hex", {"-3", "-8"}, false}};
}

class Tiff2PsLevel2Palette
    : public testing::TestWithParam<std::tuple<Level, uint16_t>>
{
};

/* Levels 2 and 3 keep the indices and give the map as the string of an
 * Indexed colour space, whose dictionary is that of the file. */
TEST_P(Tiff2PsLevel2Palette, KeepsTheIndices)
{
    const Level &level = std::get<0>(GetParam());
    const uint16_t bits = std::get<1>(GetParam());
    const uint32_t width = 5;
    const size_t rowSize = (size_t{width} * bits + 7) / 8;
    const Bytes data = ramp(rowSize * 2);
    const std::string output = converted(
        level.options, indexed(width, 2, bits, data, sixteenBitMap(bits)));
    const Level2Image image = level2Of(output, level.ascii85);
    EXPECT_EQ(image.chunks, std::vector<Bytes>{data});

    const std::optional<ColourTable> table =
        colourTable(image.setup, level.ascii85);
    ASSERT_TRUE(table) << image.setup;
    EXPECT_EQ(table->hival, (1 << bits) - 1);
    EXPECT_EQ(table->bytes, wholeMap(bits));

    const std::optional<Dictionary> entries = dictionaryOf(
        std::string_view(image.setup).substr(image.setup.find("{ % exec")));
    ASSERT_TRUE(entries);
    EXPECT_EQ(entries->at("/BitsPerComponent"), std::to_string(bits));
    EXPECT_EQ(entries->at("/Width"), "5");
    EXPECT_EQ(entries->at("/Height"), "2");
    EXPECT_EQ(entries->at("/Decode"),
              "[ 0 " + std::to_string((1 << bits) - 1) + " ]");
    EXPECT_EQ(operatorAfterDictionary(
                  image.setup.substr(image.setup.find("{ % exec"))),
              "image");
}

INSTANTIATE_TEST_SUITE_P(
    Levels, Tiff2PsLevel2Palette,
    testing::Combine(testing::ValuesIn(levels()),
                     testing::Values(uint16_t{1}, uint16_t{2}, uint16_t{4},
                                     uint16_t{8})),
    [](const testing::TestParamInfo<std::tuple<Level, uint16_t>> &info)
    {
        return std::string(std::get<0>(info.param).name) + "_" +
               std::to_string(std::get<1>(info.param));
    });

/* MinSampleValue and MaxSampleValue, where the file has them, are the
 * Decode array. */
TEST(Tiff2PsPalette, DecodeIsTheSampleValueTags)
{
    Image image = indexed(2, 1, 8, {3, 4}, sixteenBitMap(8));
    image.entries.push_back(
        toolinputs::shortEntry(TIFFTAG_MINSAMPLEVALUE, {3}));
    image.entries.push_back(
        toolinputs::shortEntry(TIFFTAG_MAXSAMPLEVALUE, {7}));
    const Level2Image written = level2Of(converted({"-2", "-8"}, image), false);
    EXPECT_TRUE(contains(written.setup, "/Decode [3 7]\n")) << written.setup;
}

/* The ASCII85 form of a map whose bytes are not a multiple of four: the last
 * group is shorter, and one of zeros is written as "!!!" and not "z". */
TEST(Tiff2PsPalette, ShortLastGroupOfTheAscii85Map)
{
    const ColourMap map{{0x0100, 0}, {0, 0}, {0, 0}};
    const std::string output = converted({"-2"}, indexed(2, 1, 1, {0x40}, map));
    const Level2Image image = level2Of(output, true);
    const std::optional<ColourTable> table = colourTable(image.setup, true);
    ASSERT_TRUE(table);
    /* 0x0100 * 255 / 65535 is 0.996: every byte of the map is zero */
    EXPECT_EQ(table->bytes, Bytes(6, 0));
    EXPECT_TRUE(contains(image.setup, "<~z!!!~>\n")) << image.setup;
}

/* -m makes a bilevel palette image an imagemask, which paints with the
 * current colour and not with the map.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsPalette, ImagemaskOfAOneBitPalette)
{
    const std::string output = converted(
        {"-2", "-8", "-m"}, indexed(8, 1, 1, {0xA5}, sixteenBitMap(1)));
    const Level2Image image = level2Of(output, false);
    EXPECT_EQ(operatorAfterDictionary(
                  image.setup.substr(image.setup.find("{ % exec"))),
              "imagemask");
    EXPECT_EQ(image.chunks, std::vector<Bytes>{Bytes{0xA5}});
}

/* A 16-bit palette image has its banner and procedures and no data at level
 * 1, the status being 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsPalette, SixteenBitsHaveNoDataAtLevel1)
{
    Image image = indexed(2, 1, 16, {1, 0, 2, 0}, sixteenBitMap(16));
    Files files;
    const ToolResult result = tiff2ps({}, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(contains(result.errors, "Depth 16 not supported"))
        << result.errors;
    const Level1Image written = level1Of(result.output);
    EXPECT_EQ(written.banner,
              "%ImageData: 2 1 16 3 0 1 2 \"false 3 colorimage\"");
    EXPECT_EQ(dataOf(written), Bytes());
    EXPECT_TRUE(contains(result.output, "showpage\n"));
}

/* Levels 2 and 3 write a 16-bit map of 65536 entries, which is beyond the
 * highest index PostScript allows, 4095.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsPalette, SixteenBitMapIsWrittenAtLevel2)
{
    const std::string output =
        converted({"-2", "-8"}, indexed(1, 1, 16, {1, 0}, sixteenBitMap(16)));
    const Level2Image image = level2Of(output, false);
    const std::optional<ColourTable> table = colourTable(image.setup, false);
    ASSERT_TRUE(table);
    EXPECT_EQ(table->hival, 65535);
    EXPECT_EQ(table->bytes, wholeMap(16));
    /* The index 1, of the little-endian file, most significant byte
     * first. */
    EXPECT_EQ(image.chunks, (std::vector<Bytes>{{0, 1}}));
}

/* The extra sample of a palette image is not skipped by level 1: every byte
 * is an index.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsPalette, ExtraSamplesAreTakenForIndices)
{
    const Image image = tiff2psinputs::withExtra(
        indexed(2, 1, 8, {1, 200, 2, 201}, sixteenBitMap(8)), 2, {0});
    const Level1Image written = level1Of(converted({}, image));
    EXPECT_EQ(dataOf(written), coloursOf({1, 200, 2, 201}));
}

/* A palette image of test/images, against its colour map and indices. */
struct Real
{
    const char *name;
    const char *file;
};

inline void PrintTo(const Real &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsPaletteReal : public testing::TestWithParam<Real>
{
};

TEST_P(Tiff2PsPaletteReal, MapAndIndicesAreThoseOfTheInput)
{
    const std::string input = tifftest::imagePath(GetParam().file);
    const convertertool::Output file(input);
    ASSERT_NE(file.tif, nullptr);
    const Bytes indices = convertertool::scanlines(file.tif);
    ASSERT_FALSE(indices.empty());
    const ColourMap map = convertertool::colourMap(file.tif);
    /* 16 bits scaled to 8 and cut off: value * 255 / 65535 is value / 257,
     * since 65535 is 255 * 257. */
    Bytes table(map.red.size() * 3);
    for (size_t i = 0; i < map.red.size(); i++)
    {
        table[3 * i] = static_cast<uint8_t>(map.red[i] / 257);
        table[3 * i + 1] = static_cast<uint8_t>(map.green[i] / 257);
        table[3 * i + 2] = static_cast<uint8_t>(map.blue[i] / 257);
    }
    const Level2Image image =
        level2Of(outputOf(tiff2ps({"-2", "-8"}, {input})), false);
    const std::optional<ColourTable> written = colourTable(image.setup, false);
    ASSERT_TRUE(written);
    EXPECT_EQ(written->bytes, table);
    EXPECT_EQ(joined(image.chunks), indices);
}

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PsPaletteReal,
                         testing::Values(Real{"eight", "palette-1c-8b.tiff"},
                                         Real{"four", "palette-1c-4b.tiff"},
                                         Real{"one", "palette-1c-1b.tiff"}),
                         [](const testing::TestParamInfo<Real> &info)
                         { return std::string(info.param.name); });

} // namespace
