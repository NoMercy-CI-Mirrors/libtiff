/*
 * In-process tests of tools/raw2tiff/swab.c.  See
 * test_tool_raw2tiff_internals.cpp.
 *
 * The bytes of each sample are reversed whatever the byte order of the host,
 * so the expected values are bytes.
 */

/* Before any system header: where it selects 64-bit file offsets, the type of
 * the header size which raw2tiff_guessSize() takes depends on it. */
#include "tif_config.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

#include "raw2tiff_internals.h"

using namespace raw2tiffinternals;

namespace
{

/* Three samples of 8 bytes, aligned for any sample type.  Byte i holds i. */
struct Row
{
    alignas(8) std::array<uint8_t, 24> bytes{};

    Row()
    {
        for (size_t i = 0; i < bytes.size(); i++)
        {
            bytes[i] = static_cast<uint8_t>(i);
        }
    }
};

/* The row after the call for @p width samples of @p dtype. */
std::array<uint8_t, 24> swapped(uint32_t width, TIFFDataType dtype)
{
    Row row;
    raw2tiff_swapBytesInScanline(row.bytes.data(), width, dtype);
    return row.bytes;
}

using Raw2TiffInternalsSwab = Raw2tiffState;

TEST_F(Raw2TiffInternalsSwab, ShortSamplesOfTwoBytes)
{
    const std::array<uint8_t, 24> two = {1,  0,  3,  2,  4,  5,  6,  7,
                                         8,  9,  10, 11, 12, 13, 14, 15,
                                         16, 17, 18, 19, 20, 21, 22, 23};
    for (const TIFFDataType dtype : {TIFF_SHORT, TIFF_SSHORT})
    {
        SCOPED_TRACE(static_cast<int>(dtype));
        EXPECT_EQ(swapped(2, dtype), two);
        EXPECT_EQ(swapped(0, dtype), Row().bytes);
    }
    Row one;
    raw2tiff_swapBytesInScanline(one.bytes.data(), 1, TIFF_SHORT);
    EXPECT_EQ(one.bytes[0], 1);
    EXPECT_EQ(one.bytes[1], 0);
    EXPECT_EQ(one.bytes[2], 2);
    EXPECT_EQ(one.bytes[3], 3);
}

TEST_F(Raw2TiffInternalsSwab, LongSamplesOfFourBytes)
{
    const std::array<uint8_t, 24> two = {3,  2,  1,  0,  7,  6,  5,  4,
                                         8,  9,  10, 11, 12, 13, 14, 15,
                                         16, 17, 18, 19, 20, 21, 22, 23};
    const std::array<uint8_t, 24> one = {3,  2,  1,  0,  4,  5,  6,  7,
                                         8,  9,  10, 11, 12, 13, 14, 15,
                                         16, 17, 18, 19, 20, 21, 22, 23};
    for (const TIFFDataType dtype : {TIFF_LONG, TIFF_SLONG})
    {
        SCOPED_TRACE(static_cast<int>(dtype));
        EXPECT_EQ(swapped(2, dtype), two);
        EXPECT_EQ(swapped(1, dtype), one);
        EXPECT_EQ(swapped(0, dtype), Row().bytes);
    }
}

TEST_F(Raw2TiffInternalsSwab, DoubleSamplesOfEightBytes)
{
    const std::array<uint8_t, 24> two = {7,  6,  5,  4,  3,  2,  1,  0,
                                         15, 14, 13, 12, 11, 10, 9,  8,
                                         16, 17, 18, 19, 20, 21, 22, 23};
    const std::array<uint8_t, 24> one = {7,  6,  5,  4,  3,  2,  1,  0,
                                         8,  9,  10, 11, 12, 13, 14, 15,
                                         16, 17, 18, 19, 20, 21, 22, 23};
    EXPECT_EQ(swapped(2, TIFF_DOUBLE), two);
    EXPECT_EQ(swapped(1, TIFF_DOUBLE), one);
    EXPECT_EQ(swapped(0, TIFF_DOUBLE), Row().bytes);
}

/* Float samples are left as they are, although they have 4 bytes.
 *
 * See issue #1315. */
TEST_F(Raw2TiffInternalsSwab, OtherTypesAreLeftAlone)
{
    for (const TIFFDataType dtype :
         {TIFF_NOTYPE, TIFF_BYTE, TIFF_ASCII, TIFF_SBYTE, TIFF_RATIONAL,
          TIFF_UNDEFINED, TIFF_SRATIONAL, TIFF_FLOAT, TIFF_IFD, TIFF_LONG8,
          TIFF_SLONG8, TIFF_IFD8})
    {
        SCOPED_TRACE(static_cast<int>(dtype));
        EXPECT_EQ(swapped(3, dtype), Row().bytes);
    }
}

} // namespace
