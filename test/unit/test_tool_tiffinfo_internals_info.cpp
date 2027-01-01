/*
 * In-process tests of tools/tiffinfo/info.c: tiffinfo_tiffinfo() on a handle
 * with each option variable; see test_tool_tiffinfo_internals.cpp.
 *
 * The listing is the library's: the tests compare with what
 * TIFFPrintDirectory() writes for the same handle, and state only what the
 * tool adds after it.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffinfo_internals.h"

using tinfotest::Bytes;
using tinfotest::capture;
using tinfotest::Layout;
using tinfotest::Output;
using tinfotest::stripChunks;
using tinfotest::stripLayout;
using tinfotest::TiffinfoState;

namespace
{

class TiffinfoInternalsInfo : public TiffinfoState
{
  protected:
    std::string listing(long flags)
    {
        return capture([this, flags]
                       { TIFFPrintDirectory(tif_, stdout, flags); })
            .out;
    }

    /* What tiffinfo_tiffinfo() prints after the listing. */
    std::string dump(uint16_t order, int is_image = 1, long flags = 0)
    {
        const std::string before = listing(flags);
        const Output output =
            capture([this, order, flags, is_image]
                    { tiffinfo_tiffinfo(tif_, order, flags, is_image); });
        EXPECT_EQ(output.err, "");
        EXPECT_EQ(output.out.compare(0, before.size(), before), 0)
            << output.out;
        return output.out.size() < before.size()
                   ? std::string()
                   : output.out.substr(before.size());
    }

    /* One row of four bytes. */
    void openRow(uint16_t fillOrder = 0)
    {
        Layout layout;
        layout.length = 1;
        layout.fillOrder = fillOrder;
        ASSERT_NE(openImage(layout, {{0x01, 0x80, 0xf0, 0x0f}}), nullptr);
    }
};

TEST_F(TiffinfoInternalsInfo, OnlyTheListingWithoutReading)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    tiffinfo_showdata = 1;
    const uint64_t before = file_.readCalls();
    EXPECT_EQ(dump(0), "");
    EXPECT_EQ(file_.readCalls(), before);
    EXPECT_EQ(tiffinfo_status, EXIT_SUCCESS);
}

TEST_F(TiffinfoInternalsInfo, ADirectoryWhichIsNotAnImageIsNotRead)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks()), nullptr);
    tiffinfo_readdata = 1;
    tiffinfo_showdata = 1;
    const uint64_t before = file_.readCalls();
    EXPECT_EQ(dump(0, 0), "");
    EXPECT_EQ(file_.readCalls(), before);
}

TEST_F(TiffinfoInternalsInfo, TheFlagsAreTheListings)
{
    ASSERT_NO_FATAL_FAILURE(openRow());
    EXPECT_NE(listing(TIFFPRINT_STRIPS), listing(0));
    EXPECT_EQ(dump(0, 1, TIFFPRINT_STRIPS), "");
}

TEST_F(TiffinfoInternalsInfo, DataIsReadAndPrintedOnlyIfShown)
{
    ASSERT_NO_FATAL_FAILURE(openRow());
    tiffinfo_readdata = 1;
    const uint64_t before = file_.readCalls();
    EXPECT_EQ(dump(0), "");
    EXPECT_EQ(file_.readCalls() - before, 1U);
    tiffinfo_showdata = 1;
    EXPECT_EQ(dump(0), "Strip 0:\n 01 80 f0 0f\n");
}

TEST_F(TiffinfoInternalsInfo, RawData)
{
    ASSERT_NO_FATAL_FAILURE(openRow());
    tiffinfo_readdata = 1;
    tiffinfo_showdata = 1;
    tiffinfo_rawdata = 1;
    EXPECT_EQ(dump(0), "Strip 0:\n  01 80 f0 0f\n");
}

/* A forced fill order which is not the file's reverses the raw data. */
TEST_F(TiffinfoInternalsInfo, RawDataWithAFillOrder)
{
    tiffinfo_readdata = 1;
    tiffinfo_showdata = 1;
    tiffinfo_rawdata = 1;
    for (const uint16_t stored :
         {uint16_t{FILLORDER_MSB2LSB}, uint16_t{FILLORDER_LSB2MSB}})
    {
        const uint16_t other = stored == FILLORDER_MSB2LSB
                                   ? uint16_t{FILLORDER_LSB2MSB}
                                   : uint16_t{FILLORDER_MSB2LSB};
        ASSERT_NO_FATAL_FAILURE(openRow(stored));
        EXPECT_EQ(dump(stored), "Strip 0:\n  01 80 f0 0f\n");
        EXPECT_EQ(dump(other), "Strip 0: (bit reversed)\n  80 01 0f f0\n");
    }
}

/* The forced fill order is set on the handle, and the data is decoded with
 * it. */
TEST_F(TiffinfoInternalsInfo, DecodedDataWithAFillOrder)
{
    ASSERT_NO_FATAL_FAILURE(openRow());
    tiffinfo_readdata = 1;
    tiffinfo_showdata = 1;
    EXPECT_EQ(dump(FILLORDER_LSB2MSB), "Strip 0:\n 80 01 0f f0\n");
    uint16_t order = 0;
    ASSERT_EQ(TIFFGetField(tif_, TIFFTAG_FILLORDER, &order), 1);
    EXPECT_EQ(order, FILLORDER_LSB2MSB);
}

/* A read error reaches the status through the tool's handler, and -i lets
 * the reading go on. */
TEST_F(TiffinfoInternalsInfo, ReadErrors)
{
    ASSERT_NE(openImage(stripLayout(), stripChunks(), {0}), nullptr);
    installHandler();
    tiffinfo_readdata = 1;
    tiffinfo_showdata = 1;
    EXPECT_EQ(dump(0), "");
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
    tiffinfo_status = EXIT_SUCCESS;
    tiffinfo_stoponerr = 0;
    EXPECT_EQ(dump(0), "Strip 1:\n 09 0a 0b 0c\n");
    EXPECT_EQ(tiffinfo_status, EXIT_FAILURE);
}

} // namespace
