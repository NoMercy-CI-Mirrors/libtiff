// Unit tests for the internal arithmetic of tif_thunder.c, linked from the
// tiff_unit archive.
//
// ThunderScan counts the pixels of a row in tmsize_t.  With a 32-bit
// tmsize_t a row can be up to INT32_MAX pixels wide, and the run check, the
// packed row size and the width check must not overflow there (#1214).  A
// raster that wide cannot be allocated for a black-box test, so the
// arithmetic is tested here with scalar inputs, at the limit of whatever
// tmsize_t the build has: the i386 CI job runs the 32-bit case.

#include <gtest/gtest.h>

#include <cstdint>

#include "tiffio.h"
#include "tiffiop.h"

#ifdef THUNDER_SUPPORT

namespace
{

constexpr tmsize_t kMax = TIFF_TMSIZE_T_MAX;

} // namespace

/* A run fits exactly the pixels left in the row, and one more does not. */
TEST(ThunderRunFits, RunUpToTheEndOfTheRowFits)
{
    EXPECT_EQ(_TIFFThunderRunFits(0, 4, 4), 1);
    EXPECT_EQ(_TIFFThunderRunFits(0, 4, 5), 0);
    EXPECT_EQ(_TIFFThunderRunFits(1, 4, 3), 1);
    EXPECT_EQ(_TIFFThunderRunFits(1, 4, 4), 0);
    EXPECT_EQ(_TIFFThunderRunFits(4, 4, 0), 1);
    EXPECT_EQ(_TIFFThunderRunFits(4, 4, 1), 0);
    EXPECT_EQ(_TIFFThunderRunFits(0, 0, 0), 1);
    EXPECT_EQ(_TIFFThunderRunFits(0, 0, 1), 0);
}

/* At the largest row, adding the run to the count would overflow. */
TEST(ThunderRunFits, RunAtTheLargestRowDoesNotOverflow)
{
    EXPECT_EQ(_TIFFThunderRunFits(kMax - 63, kMax, 63), 1);
    EXPECT_EQ(_TIFFThunderRunFits(kMax - 62, kMax, 63), 0);
    EXPECT_EQ(_TIFFThunderRunFits(kMax - 1, kMax, 1), 1);
    EXPECT_EQ(_TIFFThunderRunFits(kMax - 1, kMax, 2), 0);
    EXPECT_EQ(_TIFFThunderRunFits(kMax, kMax, 0), 1);
    EXPECT_EQ(_TIFFThunderRunFits(kMax, kMax, 1), 0);
    EXPECT_EQ(_TIFFThunderRunFits(kMax, kMax, 63), 0);
}

/* Two four-bit pixels to a byte, rounded up. */
TEST(ThunderPackedRowSize, RoundsUpToWholeBytes)
{
    EXPECT_EQ(_TIFFThunderPackedRowSize(0), 0);
    EXPECT_EQ(_TIFFThunderPackedRowSize(1), 1);
    EXPECT_EQ(_TIFFThunderPackedRowSize(2), 1);
    EXPECT_EQ(_TIFFThunderPackedRowSize(3), 2);
    EXPECT_EQ(_TIFFThunderPackedRowSize(4), 2);
}

/* The largest row is odd; rounding it up must not compute kMax + 1. */
TEST(ThunderPackedRowSize, LargestRowDoesNotOverflow)
{
    static_assert(kMax % 2 == 1, "TIFF_TMSIZE_T_MAX is odd");
    EXPECT_EQ(_TIFFThunderPackedRowSize(kMax), kMax / 2 + 1);
    EXPECT_EQ(_TIFFThunderPackedRowSize(kMax - 1), (kMax - 1) / 2);
}

/* A width is accepted up to TIFF_TMSIZE_T_MAX and refused above it.  With a
 * 32-bit tmsize_t, that refuses the ImageWidth values above INT32_MAX. */
TEST(ThunderWidthFits, WidthsUpToTheLimitFit)
{
    const uint64_t limit = static_cast<uint64_t>(kMax);
    EXPECT_EQ(_TIFFThunderWidthFits(0), 1);
    EXPECT_EQ(_TIFFThunderWidthFits(1), 1);
    EXPECT_EQ(_TIFFThunderWidthFits(limit), 1);
    EXPECT_EQ(_TIFFThunderWidthFits(limit + 1), 0);
    EXPECT_EQ(_TIFFThunderWidthFits(UINT64_MAX), 0);
    if (sizeof(tmsize_t) == 4)
    {
        EXPECT_EQ(_TIFFThunderWidthFits(INT32_MAX), 1);
        EXPECT_EQ(_TIFFThunderWidthFits(UINT64_C(0x80000000)), 0);
        EXPECT_EQ(_TIFFThunderWidthFits(UINT32_MAX), 0);
    }
    else
    {
        EXPECT_EQ(_TIFFThunderWidthFits(UINT32_MAX), 1);
    }
}

#else

TEST(ThunderInternals, NotConfigured)
{
    GTEST_SKIP() << "ThunderScan support is not configured";
}

#endif
