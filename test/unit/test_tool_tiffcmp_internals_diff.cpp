/*
 * In-process tests of tools/tiffcmp/diff.c: the counting of data differences
 * and the printing of differing samples at every depth.
 */

#include <cstdint>
#include <string>

#include <gtest/gtest.h>

#include "tiffcmp_internals.h"

using tiffcmpinternals::capture;
using tiffcmpinternals::Output;
using tiffcmpinternals::TiffcmpState;

namespace
{

using TiffcmpInternalsDiff = TiffcmpState;

TEST_F(TiffcmpInternalsDiff, ListingEveryDifferenceNeverCounts)
{
    tiffcmp_stopondiff = 0; /* -l */
    tiffcmp_NoteDataDifference();
    EXPECT_EQ(tiffcmp_stopondiff, 0);
    EXPECT_EQ(tiffcmp_differences, 1);
}

TEST_F(TiffcmpInternalsDiff, ACountIsCountedDown)
{
    tiffcmp_stopondiff = 3;
    tiffcmp_NoteDataDifference();
    EXPECT_EQ(tiffcmp_stopondiff, 2);
    EXPECT_EQ(tiffcmp_differences, 1);
}

/* -z with a negative number lists everything. */
TEST_F(TiffcmpInternalsDiff, ANegativeCountNeverEnds)
{
    tiffcmp_stopondiff = -1;
    tiffcmp_NoteDataDifference();
    EXPECT_EQ(tiffcmp_stopondiff, -1);
    EXPECT_EQ(tiffcmp_differences, 1);
}

/* PrintIntDiff at one depth, listing every difference. */
std::string intDiff(uint16_t bits, int sample, uint32_t w1, uint32_t w2,
                    uint32_t width = 8, uint32_t pixel = 0)
{
    tiffcmp_stopondiff = 0;
    tiffcmp_bitspersample = bits;
    tiffcmp_imagewidth = width;
    tiffcmp_differences = 0;
    const Output output =
        capture([&] { tiffcmp_PrintIntDiff(2, sample, pixel, w1, w2); });
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffcmp_differences, output.out.empty() ? 0 : 1);
    return output.out;
}

std::string line(uint32_t pixel, int sample, const std::string &values)
{
    return "Scanline 2, pixel " + std::to_string(pixel) + ", sample " +
           std::to_string(sample) + ": " + values + "\n";
}

/* Below 8 bits, the values are the bytes, and each differing sample of the
 * byte is listed, from the pixel given. */
TEST_F(TiffcmpInternalsDiff, OneBitSamplesOfAByte)
{
    EXPECT_EQ(intDiff(1, 0, 0x81, 0x00), line(0, 0, "1 0") + line(7, 0, "1 0"));
    EXPECT_EQ(intDiff(1, 1, 0x40, 0x00, 16, 8), line(9, 1, "1 0"));
}

TEST_F(TiffcmpInternalsDiff, TwoBitSamplesOfAByte)
{
    EXPECT_EQ(intDiff(2, 0, 0x1b, 0x00),
              line(1, 0, "1 0") + line(2, 0, "2 0") + line(3, 0, "3 0"));
}

TEST_F(TiffcmpInternalsDiff, FourBitSamplesOfAByte)
{
    EXPECT_EQ(intDiff(4, 0, 0x12, 0x34), line(0, 0, "1 3") + line(1, 0, "2 4"));
}

TEST_F(TiffcmpInternalsDiff, SamplesPastTheWidthAreNotListed)
{
    EXPECT_EQ(intDiff(4, 0, 0x12, 0x34, 1), line(0, 0, "1 3"));
    EXPECT_EQ(intDiff(1, 0, 0xff, 0x00, 2),
              line(0, 0, "1 0") + line(1, 0, "1 0"));
    EXPECT_EQ(intDiff(2, 0, 0xff, 0x00, 4, 4), "");
}

TEST_F(TiffcmpInternalsDiff, WholeSamplesArePaddedToTheirWidth)
{
    EXPECT_EQ(intDiff(8, 2, 0x05, 0xab, 8, 3), line(3, 2, "05 ab"));
    EXPECT_EQ(intDiff(16, 0, 0x5, 0xabcd), line(0, 0, "0005 abcd"));
    EXPECT_EQ(intDiff(32, 0, 0x5, 0x89abcdef), line(0, 0, "00000005 89abcdef"));
}

/* A sample of -1, for all the samples of a pixel, is printed as 0. */
TEST_F(TiffcmpInternalsDiff, NoParticularSampleIsSampleZero)
{
    EXPECT_EQ(intDiff(8, -1, 1, 2), line(0, 0, "01 02"));
}

/* The callers give no other depth. */
TEST_F(TiffcmpInternalsDiff, OtherDepthsPrintNothing)
{
    for (const uint16_t bits : {0, 3, 12, 24, 64})
    {
        EXPECT_EQ(intDiff(bits, 0, 1, 2), "") << bits;
    }
}

TEST_F(TiffcmpInternalsDiff, FloatingPointSamples)
{
    tiffcmp_stopondiff = 0;
    tiffcmp_bitspersample = 32;
    const Output output =
        capture([] { tiffcmp_PrintFloatDiff(2, -1, 3, 1.5, -2e10); });
    EXPECT_EQ(output.out, line(3, 0, "1.5 -2e+10"));
    EXPECT_EQ(output.err, "");
    EXPECT_EQ(tiffcmp_differences, 1);
    const Output second =
        capture([] { tiffcmp_PrintFloatDiff(2, 4, 3, 0.0, 0.25); });
    EXPECT_EQ(second.out, line(3, 4, "0 0.25"));
}

TEST_F(TiffcmpInternalsDiff, FloatingPointOfAnotherDepthPrintsNothing)
{
    tiffcmp_stopondiff = 0;
    for (const uint16_t bits : {8, 16, 64})
    {
        tiffcmp_bitspersample = bits;
        const Output output =
            capture([] { tiffcmp_PrintFloatDiff(2, 0, 3, 1.0, 2.0); });
        EXPECT_EQ(output.out, "") << bits;
        EXPECT_EQ(tiffcmp_differences, 0) << bits;
    }
}

} // namespace
