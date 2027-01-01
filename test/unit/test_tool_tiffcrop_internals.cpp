/*
 * In-process tests of the tiffcrop modules (tools/tiffcrop/), linked against
 * the tool_tiffcrop library.  This file checks the reset of the tool's
 * variables and tests sizes.c, the bit offsets and sizes of rows and buffers.
 * The other modules are tested in
 * test_tool_tiffcrop_internals_extract.cpp, _combine.cpp, _rotate.cpp,
 * _mirror.cpp, _options.cpp (with init.c), _dump.cpp, _geometry.cpp,
 * _read.cpp, _regions.cpp and _write.cpp.  main.c is tested through the
 * command line.
 *
 * These tests are of the routines on buffers and structures, each with its
 * expected values, and of what the command line cannot reach.  The
 * command-line behaviour is tested by test_tool_tiffcrop*.cpp, which run the
 * program.
 */

#include "tiffcrop_internals.h"

using namespace tiffcropinternals;

namespace
{

TOOLSTATE_TESTS(TiffcropInternalsState, TIFFCROP_STATE,
                TIFFTEST_TIFFCROP_SOURCE_DIR, "tiffcrop.h", "prev_sectsize",
                "prev_cropsize", "findex");

using TiffcropSizes = TiffcropState;

/* The value of an output which a refused call leaves. */
constexpr uint32_t kLeft = 0x5A5A5A5AU;

TEST_F(TiffcropSizes, BitOffsetOfAColumn)
{
    uint32_t offset = kLeft;
    EXPECT_EQ(tiffcrop_computeBitOffset32(&offset, 10, 3, 5, "w"), 0);
    EXPECT_EQ(offset, 150U);
    EXPECT_EQ(tiffcrop_computeBitOffset32(&offset, 0, 3, 5, "w"), 0);
    EXPECT_EQ(offset, 0U);
    EXPECT_EQ(tiffcrop_computeBitOffset32(&offset, UINT32_MAX, 1, 1, "w"), 0);
    EXPECT_EQ(offset, UINT32_MAX);
    EXPECT_EQ(tiffcrop_computeBitOffset32(&offset, 0x1FFFFFFFU, 1, 8, "w"), 0);
    EXPECT_EQ(offset, 0xFFFFFFF8U);
    EXPECT_EQ(errorCount(), 0U);

    offset = kLeft;
    EXPECT_EQ(tiffcrop_computeBitOffset32(&offset, 0x20000000U, 1, 8, "w"), 1);
    EXPECT_EQ(offset, kLeft);
    EXPECT_TRUE(reported("w", "Integer overflow detected while calculating bit "
                              "offset"));
    EXPECT_EQ(tiffcrop_computeBitOffset32(&offset, UINT32_MAX, UINT16_MAX,
                                          UINT16_MAX, "w"),
              1);
    EXPECT_EQ(offset, kLeft);
}

TEST_F(TiffcropSizes, BitOffsetOfASample)
{
    uint32_t offset = kLeft;
    EXPECT_EQ(tiffcrop_computeSampleBitOffset32(&offset, 10, 2, 3, 5, "w"), 0);
    EXPECT_EQ(offset, 160U);
    EXPECT_EQ(tiffcrop_computeSampleBitOffset32(&offset, 0, 0, 3, 5, "w"), 0);
    EXPECT_EQ(offset, 0U);
    /* Column 715827882 of three samples of 2 bits starts at 2^32 - 4. */
    EXPECT_EQ(
        tiffcrop_computeSampleBitOffset32(&offset, 715827882U, 1, 3, 2, "w"),
        0);
    EXPECT_EQ(offset, 0xFFFFFFFEU);
    EXPECT_EQ(errorCount(), 0U);

    offset = kLeft;
    EXPECT_EQ(
        tiffcrop_computeSampleBitOffset32(&offset, 715827882U, 2, 3, 2, "w"),
        1);
    EXPECT_EQ(offset, kLeft);
    EXPECT_TRUE(reported("w", "Integer overflow detected while calculating "
                              "sample bit offset"));
}

TEST_F(TiffcropSizes, BytesOfARow)
{
    uint32_t size = kLeft;
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, 1000, 3, 12, "w"), 0);
    EXPECT_EQ(size, 4500U);
    /* 3 bits and 9 bits are rounded up. */
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, 3, 1, 1, "w"), 0);
    EXPECT_EQ(size, 1U);
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, 3, 1, 3, "w"), 0);
    EXPECT_EQ(size, 2U);
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, UINT32_MAX, 1, 8, "w"), 0);
    EXPECT_EQ(size, UINT32_MAX);
    EXPECT_EQ(errorCount(), 0U);

    size = kLeft;
    /* No pixels, and 2^32 bytes. */
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, 0, 1, 8, "w"), 1);
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, 0x80000000U, 1, 16, "w"), 1);
    EXPECT_EQ(tiffcrop_computeRowSize32(&size, UINT32_MAX, UINT16_MAX,
                                        UINT16_MAX, "w"),
              1);
    EXPECT_EQ(size, kLeft);
    EXPECT_TRUE(
        reported("w", "Integer overflow detected while calculating row size"));
}

TEST_F(TiffcropSizes, PaddedSize)
{
    tmsize_t size = -1;
    EXPECT_EQ(tiffcrop_computePaddedSize(&size, 0, "w"), 0);
    EXPECT_EQ(size, 3);
    EXPECT_EQ(tiffcrop_computePaddedSize(&size, TIFF_TMSIZE_T_MAX - 3, "w"), 0);
    EXPECT_EQ(size, TIFF_TMSIZE_T_MAX);
    EXPECT_EQ(errorCount(), 0U);

    size = -1;
    EXPECT_EQ(tiffcrop_computePaddedSize(&size, TIFF_TMSIZE_T_MAX - 2, "w"), 1);
    EXPECT_EQ(size, -1);
    EXPECT_TRUE(reported("w", "Integer overflow detected while calculating "
                              "padded buffer size"));
}

TEST_F(TiffcropSizes, CropBuffer)
{
    uint32_t size = kLeft;
    /* A row more than asked: 5 bytes times 4. */
    EXPECT_EQ(tiffcrop_computeCropBufferSize32(&size, 13, 3, 1, 3, "w"), 0);
    EXPECT_EQ(size, 20U);
    EXPECT_EQ(
        tiffcrop_computeCropBufferSize32(&size, 1, UINT32_MAX - 1, 1, 8, "w"),
        0);
    EXPECT_EQ(size, UINT32_MAX);
    EXPECT_EQ(errorCount(), 0U);

    size = kLeft;
    EXPECT_EQ(tiffcrop_computeCropBufferSize32(&size, 1, UINT32_MAX, 1, 8, "w"),
              1);
    EXPECT_EQ(tiffcrop_computeCropBufferSize32(&size, 0, 1, 1, 8, "w"), 1);
    EXPECT_EQ(tiffcrop_computeCropBufferSize32(&size, UINT32_MAX, UINT32_MAX,
                                               UINT16_MAX, UINT16_MAX, "w"),
              1);
    EXPECT_EQ(size, kLeft);
    EXPECT_TRUE(reported("w", "Integer overflow detected while calculating "
                              "crop buffer size"));
}

TEST_F(TiffcropSizes, AccumulatesUpTo32Bits)
{
    uint32_t total = 0;
    EXPECT_EQ(tiffcrop_safeAccumUInt32(&total, 5, "f", "zone width"), 0);
    EXPECT_EQ(total, 5U);
    EXPECT_EQ(
        tiffcrop_safeAccumUInt32(&total, UINT32_MAX - 5, "f", "zone width"), 0);
    EXPECT_EQ(total, UINT32_MAX);
    EXPECT_EQ(tiffcrop_safeAccumUInt32(&total, 0, "f", "zone width"), 0);
    EXPECT_EQ(errorCount(), 0U);
    EXPECT_EQ(tiffcrop_safeAccumUInt32(&total, 1, "f", "zone width"), -1);
    EXPECT_EQ(total, UINT32_MAX);
    EXPECT_TRUE(reported("f", "Combined zone width exceeds UINT32_MAX"));
}

} // namespace
