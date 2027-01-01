/*
 * In-process tests of tools/tiffinfo/rawdata.c, the readers of the data as
 * stored; see test_tool_tiffinfo_internals.cpp.
 *
 * The readers of strips and of tiles are static, and are reached through
 * tiffinfo_TIFFReadRawData(), which picks one by the handle's layout.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffinfo_internals.h"

using tinfotest::Bytes;
using tinfotest::capture;
using tinfotest::counting;
using tinfotest::kOpaque;
using tinfotest::Layout;
using tinfotest::Output;
using tinfotest::rawTile;
using tinfotest::repeated;
using tinfotest::stripChunks;
using tinfotest::stripLayout;
using tinfotest::TiffinfoState;
using tinfotest::tileChunks;
using tinfotest::tileLayout;

namespace
{

class TiffinfoInternalsRawData : public TiffinfoState
{
  protected:
    void SetUp() override
    {
        TiffinfoState::SetUp();
        tiffinfo_showdata = 1;
    }

    Output readRaw(int bitrev = 0)
    {
        return capture([this, bitrev]
                       { tiffinfo_TIFFReadRawData(tif_, bitrev); });
    }

    /* With every read of the file failing, the readers set the status
     * themselves, and stop unless -i was given. */
    void expectStops(const std::string &what, unsigned chunks)
    {
        file_.failReadsAfter(0);
        Output output = readRaw();
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "Error reading " + what + " 0\n");
        EXPECT_EQ(errors().size(), 1U);
        EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);

        errors().clear();
        tiffinfo_status = EXIT_SUCCESS;
        tiffinfo_stoponerr = 0;
        output = readRaw();
        EXPECT_EQ(output.out, "");
        std::string expected;
        for (unsigned i = 0; i < chunks; i++)
        {
            expected +=
                "Error reading " + what + " " + std::to_string(i) + "\n";
        }
        EXPECT_EQ(output.err, expected);
        EXPECT_EQ(errors().size(), chunks);
        EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
        file_.resetFaults();
    }

    /* A limit of @p limit bytes refuses a chunk of @p size bytes, after
     * @p before has been printed. */
    void expectRefused(tmsize_t limit, tmsize_t size, const std::string &before)
    {
        tiffinfo_maxMalloc = limit;
        const Output output = readRaw();
        EXPECT_EQ(output.out, before);
        EXPECT_EQ(output.err,
                  "Memory allocation attempt " + std::to_string(size) +
                      " over memory limit (" + std::to_string(limit) + ")\n");
        EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
    }
};

/* The words which -w prints for @p bytes, in the host's byte order. */
std::string words(const Bytes &bytes)
{
    std::string text;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2)
    {
        uint16_t word = 0;
        std::memcpy(&word, bytes.data() + i, sizeof(word));
        char buffer[8];
        std::snprintf(buffer, sizeof(buffer), " %04x",
                      static_cast<unsigned>(word));
        text += buffer;
    }
    return text;
}

Layout threeStrips()
{
    Layout layout;
    layout.length = 3;
    layout.rowsPerStrip = 1;
    layout.compression = kOpaque;
    return layout;
}

/* -------------------------------------------------------------------- */
/* Strips                                                                */

TEST_F(TiffinfoInternalsRawData, StripsOfGrowingAndShrinkingSizes)
{
    ASSERT_NE(openImage(threeStrips(),
                        {counting(1, 2), counting(0x20, 5), counting(0x40, 1)}),
              nullptr);
    const Output output = readRaw();
    EXPECT_EQ(output.out, "Strip 0:\n  01 02\n"
                          "Strip 1:\n  20 21 22 23 24\n"
                          "Strip 2:\n  40\n");
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

/* Without -d the data is read and nothing is printed. */
TEST_F(TiffinfoInternalsRawData, StripsNotShown)
{
    tiffinfo_showdata = 0;
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    const uint64_t before = file_.readCalls();
    EXPECT_EQ(readRaw().out, "");
    EXPECT_EQ(file_.readCalls() - before, 2U);
}

TEST_F(TiffinfoInternalsRawData, BytesWrapAfter24)
{
    Layout layout;
    layout.width = 24;
    layout.length = 1;
    ASSERT_NE(openImage(layout, {Bytes(24, 0x07)}), nullptr);
    /* See issue #1327. */
    EXPECT_EQ(readRaw().out, "Strip 0:\n " + repeated(" 07", 24) + "\n \n");
}

TEST_F(TiffinfoInternalsRawData, WordsWrapAfter15AndDropAnOddByte)
{
    tiffinfo_showwords = 1;
    Layout layout;
    layout.width = 33;
    layout.length = 1;
    const Bytes data = counting(1, 33);
    ASSERT_NE(openImage(layout, {data}), nullptr);
    /* See issue #1327. */
    EXPECT_EQ(readRaw().out,
              "Strip 0:\n " + words(Bytes(data.begin(), data.begin() + 30)) +
                  "\n " + words(Bytes(data.begin() + 30, data.begin() + 32)) +
                  "\n");
}

TEST_F(TiffinfoInternalsRawData, BitReversedStrips)
{
    Layout layout;
    layout.length = 1;
    ASSERT_NE(openImage(layout, {{0x01, 0x80, 0xf0, 0x0f}}), nullptr);
    EXPECT_EQ(readRaw(1).out, "Strip 0: (bit reversed)\n  80 01 0f f0\n");
}

TEST_F(TiffinfoInternalsRawData, AFailedReadOfAStrip)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    expectStops("strip", 2);
}

TEST_F(TiffinfoInternalsRawData, OneMissingStrip)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks(), {0}), nullptr);
    Output output = readRaw();
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "Error reading strip 0\n");
    tiffinfo_stoponerr = 0;
    output = readRaw();
    EXPECT_EQ(output.out, "Strip 1:\n  09 0a 0b 0c\n");
    EXPECT_EQ(output.err, "Error reading strip 0\n");
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

TEST_F(TiffinfoInternalsRawData, AStripOverTheLimit)
{
    ASSERT_NE(openImage(threeStrips(),
                        {counting(1, 2), counting(0x20, 5), counting(0x40, 1)}),
              nullptr);
    expectRefused(4, 5, "Strip 0:\n  01 02\n");
}

/* -------------------------------------------------------------------- */
/* Tiles                                                                 */

TEST_F(TiffinfoInternalsRawData, Tiles)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    const Output output = readRaw();
    EXPECT_EQ(output.out, rawTile(0, "10") + rawTile(1, "11") +
                              rawTile(2, "12") + rawTile(3, "13"));
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

TEST_F(TiffinfoInternalsRawData, WordsOfTiles)
{
    tiffinfo_showwords = 1;
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    std::string expected;
    for (unsigned i = 0; i < 4; i++)
    {
        const Bytes half(30, static_cast<uint8_t>(0x10 + i));
        expected += "Tile " + std::to_string(i) + ":\n " + words(half) + "\n " +
                    words(Bytes(2, static_cast<uint8_t>(0x10 + i))) + "\n";
    }
    EXPECT_EQ(readRaw().out, expected);
}

TEST_F(TiffinfoInternalsRawData, BitReversedTiles)
{
    Layout layout = tileLayout();
    layout.width = 16;
    layout.length = 16;
    ASSERT_NE(openImage(layout, tileChunks(1, 0x01)), nullptr);
    EXPECT_EQ(readRaw(1).out, "Tile 0: (bit reversed)\n " +
                                  repeated(" 80", 24) + "\n " +
                                  repeated(" 80", 8) + "\n");
}

TEST_F(TiffinfoInternalsRawData, TilesNotShown)
{
    tiffinfo_showdata = 0;
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    const uint64_t before = file_.readCalls();
    EXPECT_EQ(readRaw().out, "");
    EXPECT_EQ(file_.readCalls() - before, 4U);
}

TEST_F(TiffinfoInternalsRawData, AFailedReadOfATile)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    expectStops("tile", 4);
}

TEST_F(TiffinfoInternalsRawData, OneMissingTile)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10), {0}), nullptr);
    EXPECT_EQ(readRaw().out, "");
    tiffinfo_stoponerr = 0;
    EXPECT_EQ(readRaw().out,
              rawTile(1, "11") + rawTile(2, "12") + rawTile(3, "13"));
}

TEST_F(TiffinfoInternalsRawData, ATileOverTheLimit)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    expectRefused(31, 32, "");
}

} // namespace
