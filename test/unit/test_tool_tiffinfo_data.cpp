/*
 * Black-box tests of the image data which the tiffinfo command-line tool
 * reads and prints (-D, -d, -r, -w and -f); see test_tool_tiffinfo.cpp.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffinfo.h"

using namespace tiffinfotool;
using tifftest::ToolResult;

namespace
{

/* A compression scheme which no build decodes, so that only the raw data
 * can be read and the bytes of a strip or tile may be anything. */
constexpr uint16_t kOpaque = 60000;

/* `count` copies of `piece`. */
std::string repeated(const std::string &piece, size_t count)
{
    std::string text;
    for (size_t i = 0; i < count; i++)
    {
        text += piece;
    }
    return text;
}

Bytes counting(uint8_t first, size_t count)
{
    Bytes bytes(count);
    for (size_t i = 0; i < count; i++)
    {
        bytes[i] = static_cast<uint8_t>(first + i);
    }
    return bytes;
}

/* The two bytes of a 16-bit value as this host stores them, in hex. */
std::string hostBytes(uint16_t value)
{
    uint8_t bytes[2];
    std::memcpy(bytes, &value, sizeof(bytes));
    char text[8];
    std::snprintf(text, sizeof(text), " %02x %02x", bytes[0], bytes[1]);
    return text;
}

/* The 16-bit value which this host reads from two bytes, in hex. */
std::string hostWord(uint8_t first, uint8_t second)
{
    const uint8_t bytes[2] = {first, second};
    uint16_t value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    char text[8];
    std::snprintf(text, sizeof(text), " %04x", static_cast<unsigned>(value));
    return text;
}

/* Expect a run with `options` to succeed quietly and add `dump` to the
 * listing. */
void expectDump(const std::vector<std::string> &options,
                const std::string &path, const std::string &dump)
{
    ToolResult result;
    EXPECT_EQ(dumpOf(options, path, &result), dump);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
}

TEST(TiffinfoData, ContiguousStripsIncludingAShortLastOne)
{
    const TempFile file("tiffinfo-data-strips.tif");
    Layout layout;
    layout.width = 3;
    layout.length = 5;
    layout.rowsPerStrip = 2;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout,
                   {counting(0x10, 6), counting(0x20, 6), counting(0x30, 3)}));

    const std::string dump = "Strip 0:\n 10 11 12\n 13 14 15\n"
                             "Strip 1:\n 20 21 22\n 23 24 25\n"
                             "Strip 2:\n 30 31 32\n";
    expectDump({"-d"}, file.path(), dump);
    /* -D before or after -d makes no difference; -w affects only raw
     * data. */
    expectDump({"-D", "-d"}, file.path(), dump);
    expectDump({"-d", "-w"}, file.path(), dump);
    expectDump({"-D"}, file.path(), "");
    /* -r and -w alone read nothing; with -D the raw data is read, and
     * nothing printed. */
    /* TODO(maintainer): cite the issue number once filed.  The usage text
     * says that -r reads the raw data. */
    expectDump({"-r"}, file.path(), "");
    expectDump({"-r", "-w"}, file.path(), "");
    expectDump({"-r", "-D"}, file.path(), "");
}

TEST(TiffinfoData, ContiguousSamplesArePrintedInterleaved)
{
    const TempFile file("tiffinfo-data-rgb.tif");
    Layout layout;
    layout.width = 2;
    layout.spp = 3;
    layout.photometric = PHOTOMETRIC_RGB;
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout, {counting(0, 12)}));

    expectDump({"-d"}, file.path(),
               "Strip 0:\n 00 01 02 03 04 05\n 06 07 08 09 0a 0b\n");
}

/* Each row's strips are read plane by plane, so the strip numbers are not
 * printed in order. */
TEST(TiffinfoData, SeparateStripsArePrintedRowByRow)
{
    const TempFile file("tiffinfo-data-separate.tif");
    Layout layout;
    layout.width = 2;
    layout.length = 3;
    layout.spp = 2;
    layout.planar = PLANARCONFIG_SEPARATE;
    layout.rowsPerStrip = 2;
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout,
                                       {counting(0x00, 4), counting(0x10, 2),
                                        counting(0x20, 4), counting(0x30, 2)}));

    expectDump({"-d"}, file.path(),
               "Strip 0:\n 00 01\n 02 03\n"
               "Strip 2:\n 20 21\n 22 23\n"
               "Strip 1:\n 10 11\n"
               "Strip 3:\n 30 31\n");
    expectDump({"-D"}, file.path(), "");
    /* Raw strips are printed in their own order. */
    expectDump({"-r", "-d"}, file.path(),
               "Strip 0:\n  00 01 02 03\n"
               "Strip 1:\n  10 11\n"
               "Strip 2:\n  20 21 22 23\n"
               "Strip 3:\n  30 31\n");
}

TEST(TiffinfoData, OneBitStripsArePrintedAsBytes)
{
    const TempFile file("tiffinfo-data-1bit.tif");
    Layout layout;
    layout.width = 10;
    layout.bps = 1;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {{0xff, 0xc0, 0xaa, 0x80}}));

    expectDump({"-d"}, file.path(), "Strip 0:\n ff c0\n aa 80\n");
}

/* Decoded samples are in the host's byte order, raw data in the file's. */
TEST(TiffinfoData, SixteenBitStripsAndTilesAreInHostByteOrder)
{
    const TempFile file("tiffinfo-data-16bit.tif");
    Layout layout;
    layout.width = 2;
    layout.length = 1;
    layout.bps = 16;
    /* 0x0102 and 0x0304 in this little-endian file. */
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {{0x02, 0x01, 0x04, 0x03}}));

    expectDump({"-d"}, file.path(),
               "Strip 0:\n" + hostBytes(0x0102) + hostBytes(0x0304) + "\n");
    expectDump({"-r", "-d"}, file.path(), "Strip 0:\n  02 01 04 03\n");
    expectDump({"-r", "-d", "-w"}, file.path(),
               "Strip 0:\n " + hostWord(0x02, 0x01) + hostWord(0x04, 0x03) +
                   "\n");

    const TempFile tiled("tiffinfo-data-16bit-tile.tif");
    layout.width = 16;
    layout.length = 16;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    Bytes tile(512);
    for (size_t i = 0; i < tile.size(); i += 2)
    {
        tile[i] = 0x02;
        tile[i + 1] = 0x01;
    }
    ASSERT_NO_FATAL_FAILURE(writeImage(tiled.path(), layout, {tile}));

    /* A row of 32 bytes wraps after 24. */
    const std::string row = repeated(hostBytes(0x0102), 12) + "\n" +
                            repeated(hostBytes(0x0102), 4) + "\n";
    expectDump({"-d"}, tiled.path(), "Tile (0,0):\n" + repeated(row, 16));
}

/* The whole of each tile is printed, its padding beyond the image
 * included. */
TEST(TiffinfoData, ContiguousTiles)
{
    const TempFile file("tiffinfo-data-tiles.tif");
    Layout layout;
    layout.width = 20;
    layout.length = 3;
    layout.bps = 1;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {Bytes(32, 0xaa), Bytes(32, 0x55)}));

    expectDump({"-d"}, file.path(),
               "Tile (0,0):\n" + repeated(" aa aa\n", 16) + "Tile (0,16):\n" +
                   repeated(" 55 55\n", 16));
    expectDump({"-D"}, file.path(), "");
    expectDump({"-r", "-d"}, file.path(),
               "Tile 0:\n " + repeated(" aa", 24) + "\n " + repeated(" aa", 8) +
                   "\nTile 1:\n " + repeated(" 55", 24) + "\n " +
                   repeated(" 55", 8) + "\n");
}

TEST(TiffinfoData, SeparateTilesArePrintedPositionByPosition)
{
    const TempFile file("tiffinfo-data-septiles.tif");
    Layout layout;
    layout.width = 32;
    layout.length = 32;
    layout.bps = 1;
    layout.spp = 2;
    layout.planar = PLANARCONFIG_SEPARATE;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    std::vector<Bytes> tiles(8);
    for (size_t i = 0; i < tiles.size(); i++)
    {
        tiles[i] = Bytes(32, static_cast<uint8_t>(0x10 + i));
    }
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout, tiles));

    const auto tile = [](const char *position, const char *byte)
    {
        return std::string("Tile (") + position + "):\n" +
               repeated(std::string(" ") + byte + " " + byte + "\n", 16);
    };
    expectDump({"-d"}, file.path(),
               tile("0,0,0", "10") + tile("0,0,1", "14") +
                   tile("0,16,0", "11") + tile("0,16,1", "15") +
                   tile("16,0,0", "12") + tile("16,0,1", "16") +
                   tile("16,16,0", "13") + tile("16,16,1", "17"));
    expectDump({"-D"}, file.path(), "");

    ToolResult result;
    const std::string raw = dumpOf({"-r", "-d"}, file.path(), &result);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    expectInOrder(raw, {"Tile 0:\n  10 10", "Tile 3:\n  13 13",
                        "Tile 4:\n  14 14", "Tile 7:\n  17 17"});
}

/* A decoded row of exactly 24 bytes, or a multiple, ends with an empty
 * line; a longer one does not. */
TEST(TiffinfoData, DecodedRowsWrapAfter24Bytes)
{
    const TempFile exact("tiffinfo-data-wrap24.tif");
    Layout layout;
    layout.width = 24;
    layout.length = 2;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(exact.path(), layout, {Bytes(48, 0x07)}));
    /* TODO(maintainer): cite the issue number once filed. */
    const std::string row = repeated(" 07", 24) + "\n\n";
    expectDump({"-d"}, exact.path(), "Strip 0:\n" + row + row);

    const TempFile longer("tiffinfo-data-wrap30.tif");
    layout.width = 30;
    layout.length = 1;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(longer.path(), layout, {Bytes(30, 0x07)}));
    expectDump({"-d"}, longer.path(),
               "Strip 0:\n" + repeated(" 07", 24) + "\n" + repeated(" 07", 6) +
                   "\n");
}

TEST(TiffinfoData, RawStripsOfGrowingAndShrinkingSizes)
{
    const TempFile file("tiffinfo-data-rawsizes.tif");
    Layout layout;
    layout.length = 3;
    layout.rowsPerStrip = 1;
    layout.compression = kOpaque;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout,
                   {counting(1, 2), counting(0x20, 5), counting(0x40, 1)}));

    expectDump({"-r", "-d"}, file.path(),
               "Strip 0:\n  01 02\n"
               "Strip 1:\n  20 21 22 23 24\n"
               "Strip 2:\n  40\n");
}

TEST(TiffinfoData, RawBytesWrapAfter24)
{
    const TempFile exact("tiffinfo-data-raw24.tif");
    Layout layout;
    layout.compression = kOpaque;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(exact.path(), layout, {Bytes(24, 0x07)}));
    /* The wrap leaves a line holding only the indent. */
    /* TODO(maintainer): cite the issue number once filed. */
    expectDump({"-r", "-d"}, exact.path(),
               "Strip 0:\n " + repeated(" 07", 24) + "\n \n");

    const TempFile longer("tiffinfo-data-raw30.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeImage(longer.path(), layout, {Bytes(30, 0x07)}));
    expectDump({"-r", "-d"}, longer.path(),
               "Strip 0:\n " + repeated(" 07", 24) + "\n " +
                   repeated(" 07", 6) + "\n");
}

/* Pairs of equal bytes make the words independent of the host's order. */
TEST(TiffinfoData, RawWordsWrapAfter15)
{
    const TempFile file("tiffinfo-data-words.tif");
    Layout layout;
    layout.compression = kOpaque;
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout, {Bytes(34, 0x11)}));

    expectDump({"-r", "-d", "-w"}, file.path(),
               "Strip 0:\n " + repeated(" 1111", 15) + "\n " +
                   repeated(" 1111", 2) + "\n");
}

/* TODO(maintainer): cite the issue number once filed.  With -w, the last
 * byte of a strip or tile of odd length is not printed. */
TEST(TiffinfoData, RawWordsDropAnOddLastByte)
{
    const TempFile file("tiffinfo-data-odd.tif");
    Layout layout;
    layout.length = 2;
    layout.rowsPerStrip = 1;
    layout.compression = kOpaque;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {{0x22, 0x22, 0x33}, {0x44}}));

    expectDump({"-r", "-d", "-w"}, file.path(),
               "Strip 0:\n  2222\nStrip 1:\n \n");

    const TempFile tiled("tiffinfo-data-oddtile.tif");
    layout.width = 16;
    layout.length = 16;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(tiled.path(), layout, {{0x22, 0x22, 0x33}}));
    expectDump({"-r", "-d", "-w"}, tiled.path(), "Tile 0:\n  2222\n");
}

/* -f forces the fill order the file is read with.  Decoded data is then
 * bit-reversed with nothing to say so. */
TEST(TiffinfoData, FillOrderOverrideReversesDecodedData)
{
    const TempFile msb("tiffinfo-data-msb.tif");
    const TempFile lsb("tiffinfo-data-lsb.tif");
    Layout layout;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(msb.path(), layout, {{1, 2, 3, 4, 0x80, 0x40, 0xf0, 0x0f}}));
    layout.fillOrder = FILLORDER_LSB2MSB;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(lsb.path(), layout, {{1, 2, 3, 4, 0x80, 0x40, 0xf0, 0x0f}}));

    const std::string stored = "Strip 0:\n 01 02 03 04\n 80 40 f0 0f\n";
    const std::string reversed = "Strip 0:\n 80 40 c0 20\n 01 02 0f f0\n";

    expectDump({"-d"}, msb.path(), stored);
    expectDump({"-d", "-f", "msb2lsb"}, msb.path(), stored);
    expectDump({"-d", "-f", "lsb2msb"}, msb.path(), reversed);
    /* A file of the other order is reversed as it is read. */
    expectDump({"-d"}, lsb.path(), reversed);
    expectDump({"-d", "-f", "lsb2msb"}, lsb.path(), reversed);
    expectDump({"-d", "-f", "msb2lsb"}, lsb.path(), stored);
    /* The last -f wins. */
    expectDump({"-d", "-f", "lsb2msb", "-f", "msb2lsb"}, msb.path(), stored);

    /* The listing still gives the file's own order. */
    const ToolResult listing = runTiffinfo({"-f", "lsb2msb", msb.path()});
    EXPECT_EQ(listing.output, runTiffinfo({msb.path()}).output);
}

TEST(TiffinfoData, FillOrderOverrideOnTiles)
{
    const TempFile file("tiffinfo-data-filltile.tif");
    Layout layout;
    layout.width = 16;
    layout.length = 16;
    layout.bps = 1;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout, {Bytes(32, 0x01)}));

    expectDump({"-d", "-f", "lsb2msb"}, file.path(),
               "Tile (0,0):\n" + repeated(" 80 80\n", 16));
    expectDump({"-r", "-d", "-f", "lsb2msb"}, file.path(),
               "Tile 0: (bit reversed)\n " + repeated(" 80", 24) + "\n " +
                   repeated(" 80", 8) + "\n");
    expectDump({"-r", "-d", "-f", "msb2lsb"}, file.path(),
               "Tile 0:\n " + repeated(" 01", 24) + "\n " + repeated(" 01", 8) +
                   "\n");
}

/* Raw data is reversed only when -f names an order the file does not
 * have. */
TEST(TiffinfoData, RawDataOfALsbToMsbFile)
{
    const TempFile file("tiffinfo-data-rawlsb.tif");
    Layout layout;
    layout.compression = kOpaque;
    layout.fillOrder = FILLORDER_LSB2MSB;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {{0x01, 0x80, 0xf0}}));

    expectDump({"-r", "-d"}, file.path(), "Strip 0:\n  01 80 f0\n");
    expectDump({"-r", "-d", "-f", "lsb2msb"}, file.path(),
               "Strip 0:\n  01 80 f0\n");
    expectDump({"-r", "-d", "-f", "msb2lsb"}, file.path(),
               "Strip 0: (bit reversed)\n  80 01 0f\n");
    /* -f without -d reads nothing. */
    expectDump({"-r", "-f", "msb2lsb"}, file.path(), "");
}

/* Every combination of strips or tiles, contiguous or separate planes and
 * 1, 8 or 16 bits.  Each strip or tile is filled with one byte, so the
 * dump does not depend on the host's byte order. */
TEST(TiffinfoData, EveryLayoutAndDepth)
{
    const TempFile file("tiffinfo-data-matrix.tif");
    for (const bool tiled : {false, true})
    {
        for (const uint16_t planes : {uint16_t{1}, uint16_t{2}})
        {
            for (const uint16_t bps : {uint16_t{1}, uint16_t{8}, uint16_t{16}})
            {
                SCOPED_TRACE(std::string(tiled ? "tiles, " : "strips, ") +
                             std::to_string(planes) + " planes, " +
                             std::to_string(bps) + " bits");
                Layout layout;
                layout.width = 16;
                layout.length = 16;
                layout.bps = bps;
                layout.spp = planes;
                layout.planar =
                    planes > 1 ? PLANARCONFIG_SEPARATE : PLANARCONFIG_CONTIG;
                layout.tileWidth = tiled ? 16 : 0;
                layout.tileLength = tiled ? 16 : 0;
                const size_t row = size_t{2} * bps;
                std::vector<Bytes> chunks(planes > 1 ? 2 : 1,
                                          Bytes(16 * row, 0x21));
                if (planes > 1)
                {
                    chunks[1] = Bytes(16 * row, 0x43);
                }
                ASSERT_NO_FATAL_FAILURE(
                    writeImage(file.path(), layout, chunks));

                /* A decoded row wraps after 24 bytes, a raw one too. */
                std::string decoded;
                std::string raw;
                std::string words;
                for (uint16_t plane = 0; plane < planes; plane++)
                {
                    const std::string byte = plane == 0 ? " 21" : " 43";
                    const std::string number = std::to_string(plane);
                    decoded += tiled ? "Tile (0,0" +
                                           (planes > 1 ? "," + number : "") +
                                           "):\n"
                                     : "Strip " + number + ":\n";
                    for (int y = 0; y < 16; y++)
                    {
                        for (size_t i = 0; i < row; i++)
                        {
                            decoded += byte;
                            if (i % 24 == 23)
                            {
                                decoded += '\n';
                            }
                        }
                        decoded += '\n';
                    }
                    const std::string heading =
                        (tiled ? "Tile " : "Strip ") + number + ":\n ";
                    raw += heading;
                    for (size_t i = 0; i < 16 * row; i++)
                    {
                        raw += byte;
                        if (i % 24 == 23)
                        {
                            raw += "\n ";
                        }
                    }
                    raw += '\n';
                    words += heading;
                    for (size_t i = 0; i < 8 * row; i++)
                    {
                        words += byte;
                        words.append(byte, 1);
                        if (i % 15 == 14)
                        {
                            words += "\n ";
                        }
                    }
                    words += '\n';
                }
                expectDump({"-d"}, file.path(), decoded);
                expectDump({"-r", "-d"}, file.path(), raw);
                expectDump({"-r", "-d", "-w"}, file.path(), words);
                expectDump({"-D"}, file.path(), "");
            }
        }
    }
}

} // namespace
