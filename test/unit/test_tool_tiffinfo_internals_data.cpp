/*
 * In-process tests of tools/tiffinfo/data.c, the readers of decoded strips
 * and tiles; see test_tool_tiffinfo_internals.cpp.
 *
 * The readers are static, and are reached through tiffinfo_TIFFReadData(),
 * which picks one by the handle's layout.  They report a failed read only
 * through the library's error handler: the exit status changes only where
 * the tool's handler is installed.
 */

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffinfo_internals.h"

using tinfotest::Bytes;
using tinfotest::capture;
using tinfotest::decodedTile;
using tinfotest::Layout;
using tinfotest::Output;
using tinfotest::repeated;
using tinfotest::separateChunks;
using tinfotest::separateLayout;
using tinfotest::stripChunks;
using tinfotest::stripLayout;
using tinfotest::TiffinfoState;
using tinfotest::tileChunks;
using tinfotest::tileLayout;

namespace
{

class TiffinfoInternalsData : public TiffinfoState
{
  protected:
    void SetUp() override
    {
        TiffinfoState::SetUp();
        tiffinfo_showdata = 1;
    }

    Output readData()
    {
        return capture([this] { tiffinfo_TIFFReadData(tif_); });
    }

    /* Read with every read of the file failing, and count the reads tried. */
    uint64_t readsWhenAllFail()
    {
        file_.failReadsAfter(0);
        const uint64_t before = file_.readCalls();
        const Output output = readData();
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "");
        const uint64_t calls = file_.readCalls() - before;
        file_.resetFaults();
        return calls;
    }

    /* As readsWhenAllFail(), with the tool's error handler installed, -i off
     * and then on; returns the reads tried each time. */
    void expectStops(uint64_t stopping, uint64_t ignoring)
    {
        installHandler();
        EXPECT_EQ(readsWhenAllFail(), stopping);
        EXPECT_EQ(errors().size(), stopping);
        EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);

        errors().clear();
        tiffinfo_status = EXIT_SUCCESS;
        tiffinfo_stoponerr = 0;
        EXPECT_EQ(readsWhenAllFail(), ignoring);
        EXPECT_EQ(errors().size(), ignoring);
        EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
    }

    void expectOverTheLimit(tmsize_t size)
    {
        tiffinfo_maxMalloc = size - 1;
        const Output output = readData();
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "Memory allocation attempt " +
                                  std::to_string(size) +
                                  " over memory limit (" +
                                  std::to_string(size - 1) + ")\n");
        EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);

        /* The limit itself is allowed, and so is no limit. */
        tiffinfo_status = EXIT_SUCCESS;
        for (const tmsize_t limit : {size, tmsize_t{0}})
        {
            tiffinfo_maxMalloc = limit;
            const Output read = readData();
            EXPECT_NE(read.out, "");
            EXPECT_EQ(read.err, "");
        }
        EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
    }
};

/* -------------------------------------------------------------------- */
/* Contiguous strips                                                     */

TEST_F(TiffinfoInternalsData, ContiguousStripsAndAShortLastOne)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    const Output output = readData();
    EXPECT_EQ(output.out, "Strip 0:\n 01 02 03 04\n 05 06 07 08\n"
                          "Strip 1:\n 09 0a 0b 0c\n");
    EXPECT_EQ(output.err, "");
    EXPECT_TRUE(errors().empty());
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

/* -D reads the data and prints nothing. */
TEST_F(TiffinfoInternalsData, DataNotShownIsStillRead)
{
    tiffinfo_showdata = 0;
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    const uint64_t before = file_.readCalls();
    const Output output = readData();
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(file_.readCalls() - before, 2U);
}

TEST_F(TiffinfoInternalsData, ARowOf24BytesEndsWithAnEmptyLine)
{
    Layout layout;
    layout.width = 24;
    layout.length = 1;
    ASSERT_NE(openImage(layout, {Bytes(24, 0x07)}), nullptr);
    /* See issue #1327. */
    EXPECT_EQ(readData().out, "Strip 0:\n" + repeated(" 07", 24) + "\n\n");
}

TEST_F(TiffinfoInternalsData, AFailedReadOfAContiguousStrip)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    expectStops(1, 2);
}

/* Without the tool's handler nothing records that the read failed. */
TEST_F(TiffinfoInternalsData, AFailedReadWithoutTheHandlerKeepsTheStatus)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    EXPECT_EQ(readsWhenAllFail(), 1U);
    EXPECT_EQ(errors().size(), 1U);
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

TEST_F(TiffinfoInternalsData, OneMissingContiguousStrip)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks(), {0}), nullptr);
    EXPECT_EQ(readData().out, "");
    tiffinfo_stoponerr = 0;
    EXPECT_EQ(readData().out, "Strip 1:\n 09 0a 0b 0c\n");
}

TEST_F(TiffinfoInternalsData, AContiguousStripOverTheLimit)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    expectOverTheLimit(8);
}

/* -------------------------------------------------------------------- */
/* Separate strips                                                       */

TEST_F(TiffinfoInternalsData, SeparateStripsAreReadRowByRow)
{
    ASSERT_NE(openImage(separateLayout(), separateChunks()), nullptr);
    const Output output = readData();
    EXPECT_EQ(output.out, "Strip 0:\n 01 02\nStrip 2:\n 05 06\n"
                          "Strip 1:\n 03 04\nStrip 3:\n 07 08\n");
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

/* The planes of a row are given up, and the next row is read. */
TEST_F(TiffinfoInternalsData, AFailedReadOfASeparateStrip)
{
    ASSERT_NE(openImage(separateLayout(), separateChunks()), nullptr);
    expectStops(2, 4);
}

TEST_F(TiffinfoInternalsData, OneMissingSeparateStrip)
{
    ASSERT_NE(openImage(separateLayout(), separateChunks(), {0}), nullptr);
    /* See issue #1327. */
    EXPECT_EQ(readData().out, "Strip 1:\n 03 04\nStrip 3:\n 07 08\n");
    tiffinfo_stoponerr = 0;
    EXPECT_EQ(readData().out, "Strip 2:\n 05 06\n"
                              "Strip 1:\n 03 04\nStrip 3:\n 07 08\n");
}

TEST_F(TiffinfoInternalsData, ASeparateStripOverTheLimit)
{
    ASSERT_NE(openImage(separateLayout(), separateChunks()), nullptr);
    expectOverTheLimit(2);
}

/* -------------------------------------------------------------------- */
/* Contiguous tiles                                                      */

TEST_F(TiffinfoInternalsData, ContiguousTiles)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    const Output output = readData();
    EXPECT_EQ(output.out, decodedTile("0,0", "10") + decodedTile("0,16", "11") +
                              decodedTile("16,0", "12") +
                              decodedTile("16,16", "13"));
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

/* The row of tiles is given up, and the next row is read. */
TEST_F(TiffinfoInternalsData, AFailedReadOfAContiguousTile)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    expectStops(2, 4);
}

TEST_F(TiffinfoInternalsData, OneMissingContiguousTile)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10), {0}), nullptr);
    /* See issue #1327. */
    EXPECT_EQ(readData().out,
              decodedTile("16,0", "12") + decodedTile("16,16", "13"));
    tiffinfo_stoponerr = 0;
    EXPECT_EQ(readData().out, decodedTile("0,16", "11") +
                                  decodedTile("16,0", "12") +
                                  decodedTile("16,16", "13"));
}

TEST_F(TiffinfoInternalsData, AContiguousTileOverTheLimit)
{
    ASSERT_NE(openImage(tileLayout(), tileChunks(4, 0x10)), nullptr);
    expectOverTheLimit(32);
}

/* A tile one bit wide of 1x4 subsampled YCbCr has a row size of 0. */
TEST_F(TiffinfoInternalsData, AContiguousTileWithARowSizeOfZero)
{
    Layout layout;
    layout.width = 64;
    layout.length = 16;
    layout.bps = 1;
    layout.spp = 3;
    layout.photometric = PHOTOMETRIC_YCBCR;
    layout.tileWidth = 1;
    layout.tileLength = 16;
    tinfotest::RawTiff raw(tinfotest::RawTiff::ByteOrder::little,
                           tinfotest::RawTiff::Variant::classic);
    tinfotest::addImage(raw, layout, std::vector<Bytes>(64, Bytes(4, 0)), {},
                        {raw.entryShort(TIFFTAG_YCBCRSUBSAMPLING, {1, 4})});
    file_.data() = raw.bytes();
    tif_ = file_.open("rc");
    ASSERT_NE(tif_, nullptr);
    const Output output = readData();
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "Cannot display data: th * rowsize > tilesize\n");
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

/* -------------------------------------------------------------------- */
/* Separate tiles                                                        */

/* Two planes of four tiles each. */
Layout separateTileLayout()
{
    Layout layout = tileLayout();
    layout.spp = 2;
    layout.planar = PLANARCONFIG_SEPARATE;
    return layout;
}

TEST_F(TiffinfoInternalsData, SeparateTilesAreReadPositionByPosition)
{
    ASSERT_NE(openImage(separateTileLayout(), tileChunks(8, 0x10)), nullptr);
    const Output output = readData();
    EXPECT_EQ(output.out,
              decodedTile("0,0,0", "10") + decodedTile("0,0,1", "14") +
                  decodedTile("0,16,0", "11") + decodedTile("0,16,1", "15") +
                  decodedTile("16,0,0", "12") + decodedTile("16,0,1", "16") +
                  decodedTile("16,16,0", "13") + decodedTile("16,16,1", "17"));
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

/* The planes of a position are given up, and the next position is read. */
TEST_F(TiffinfoInternalsData, AFailedReadOfASeparateTile)
{
    ASSERT_NE(openImage(separateTileLayout(), tileChunks(8, 0x10)), nullptr);
    expectStops(4, 8);
}

TEST_F(TiffinfoInternalsData, OneMissingSeparateTile)
{
    ASSERT_NE(openImage(separateTileLayout(), tileChunks(8, 0x10), {0}),
              nullptr);
    const std::string later =
        decodedTile("0,16,0", "11") + decodedTile("0,16,1", "15") +
        decodedTile("16,0,0", "12") + decodedTile("16,0,1", "16") +
        decodedTile("16,16,0", "13") + decodedTile("16,16,1", "17");
    /* See issue #1327. */
    EXPECT_EQ(readData().out, later);
    tiffinfo_stoponerr = 0;
    EXPECT_EQ(readData().out, decodedTile("0,0,1", "14") + later);
}

TEST_F(TiffinfoInternalsData, ASeparateTileOverTheLimit)
{
    ASSERT_NE(openImage(separateTileLayout(), tileChunks(8, 0x10)), nullptr);
    expectOverTheLimit(32);
}

} // namespace
