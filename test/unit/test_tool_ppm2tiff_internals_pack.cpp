/*
 * In-process tests of pack.c of ppm2tiff: each packer on a row of samples, one
 * to a byte below 9 bits and two bytes, the high one first, above 8.  The
 * packed bytes are written out, each row in the order of its bits.
 *
 * ppm2tiff_pack_words() keeps the bits of earlier samples in a uint32_t, and
 * shifts set ones out of it once a row holds more than 32 bits from its first
 * set bit; -fsanitize=unsigned-shift-base reports that.  The rows here hold no
 * more, but for leading samples of zero.
 * Ppm2TiffPack.DISABLED_LongRowsOfNineBits pins the longer row through the
 * program.
 */

#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "ppm2tiff_inputs.h"
#include "ppm2tiff_internals.h"

using namespace ppm2tiffinternals;

namespace
{

using ppm2tifftool::bigEndian16;
using ppm2tifftool::Bytes;

using Packer = void (*)(unsigned char *, unsigned int, uint16_t);

/* What follows the row in the buffer, and must be left alone. */
constexpr uint8_t kAfter = 0x5A;

/* Pack the @p samples samples which @p row holds with @p pack, and expect the
 * buffer to begin with @p packed and nothing past the row to change. */
void expectPacked(Packer pack, uint16_t bps, unsigned int samples,
                  const Bytes &row, const Bytes &packed)
{
    Bytes buffer(row.size() + 2, kAfter);
    for (size_t i = 0; i < row.size(); i++)
    {
        buffer[i] = row[i];
    }
    pack(buffer.data(), samples, bps);
    ASSERT_LE(packed.size(), row.size());
    EXPECT_EQ(
        Bytes(buffer.begin(),
              buffer.begin() + static_cast<std::ptrdiff_t>(packed.size())),
        packed);
    EXPECT_EQ(buffer[row.size()], kAfter);
    EXPECT_EQ(buffer[row.size() + 1], kAfter);
}

struct Row
{
    uint16_t bps;
    Bytes samples;
    Bytes packed;
};

struct WordRow
{
    uint16_t bps;
    std::vector<uint16_t> samples;
    Bytes packed;
};

void expectBytesPacked(const std::vector<Row> &rows)
{
    for (const Row &row : rows)
    {
        SCOPED_TRACE(row.bps);
        expectPacked(ppm2tiff_pack_bytes, row.bps,
                     static_cast<unsigned int>(row.samples.size()), row.samples,
                     row.packed);
    }
}

void expectWordsPacked(const std::vector<WordRow> &rows)
{
    for (const WordRow &row : rows)
    {
        SCOPED_TRACE(row.bps);
        expectPacked(ppm2tiff_pack_words, row.bps,
                     static_cast<unsigned int>(row.samples.size()),
                     bigEndian16(row.samples), row.packed);
    }
}

using Ppm2TiffInternalsPack = Ppm2tiffState;

TEST_F(Ppm2TiffInternalsPack, NoneLeavesTheRow)
{
    const Bytes row = {1, 2, 3, 4};
    expectPacked(ppm2tiff_pack_none, 1, 4, row, row);
    expectPacked(ppm2tiff_pack_none, 8, 4, row, row);
    expectPacked(ppm2tiff_pack_none, 16, 2, row, row);
}

TEST_F(Ppm2TiffInternalsPack, SwabExchangesTheBytesOfEachSample)
{
    expectPacked(ppm2tiff_pack_swab, 16, 3, {1, 2, 3, 4, 5, 6},
                 {2, 1, 4, 3, 6, 5});
    expectPacked(ppm2tiff_pack_swab, 16, 1, {1, 2, 3, 4}, {2, 1, 3, 4});
    expectPacked(ppm2tiff_pack_swab, 16, 0, {1, 2}, {1, 2});
}

/* Every depth below 8, the last byte padded with zero bits. */
TEST_F(Ppm2TiffInternalsPack, BytesPacksEachDepth)
{
    expectBytesPacked({
        {1, {1, 0, 1, 1, 0, 0, 1, 0, 1, 1}, {0xB2, 0xC0}},
        {2, {3, 0, 2, 1, 1, 2}, {0xC9, 0x60}},
        {3, {5, 2, 7, 0, 1, 6, 3, 4, 5}, {0xAB, 0x83, 0x9C, 0xA0}},
        {4, {10, 3, 15, 0, 7}, {0xA3, 0xF0, 0x70}},
        {5, {21, 10, 31, 1, 16}, {0xAA, 0xBE, 0x18, 0x00}},
        {6, {42, 21, 63, 1, 33}, {0xA9, 0x5F, 0xC1, 0x84}},
        {7, {85, 42, 127, 1, 64}, {0xAA, 0xAB, 0xF8, 0x18, 0x00}},
    });
}

/* Rows which end on a byte, and one of many bytes. */
TEST_F(Ppm2TiffInternalsPack, BytesPacksWholeBytesAndLongRows)
{
    expectBytesPacked({
        {1, {1, 1, 1, 1, 1, 1, 1, 1}, {0xFF}},
        {4, {1, 2, 3, 4}, {0x12, 0x34}},
        {3,
         {5, 2, 7, 0, 1, 6, 3, 4, 5, 2, 7, 0, 1, 6, 3, 4,
          5, 2, 7, 0, 1, 6, 3, 4, 5, 2, 7, 0, 1, 6, 3, 4},
         {0xAB, 0x83, 0x9C, 0xAB, 0x83, 0x9C, 0xAB, 0x83, 0x9C, 0xAB, 0x83,
          0x9C}},
    });
}

/* A sample which does not fit its depth is not masked, and spills into its
 * neighbours.
 *
 * See issue #1314. */
TEST_F(Ppm2TiffInternalsPack, BytesSpillsASampleWhichDoesNotFit)
{
    expectBytesPacked({{4, {1, 0xFF}, {0xFF}}});
}

TEST_F(Ppm2TiffInternalsPack, BytesOfNoSamplesWritesNothing)
{
    expectPacked(ppm2tiff_pack_bytes, 4, 0, {1, 2}, {1, 2});
}

/* Every depth from 9 to 15, padded with zero bits to a whole pair of bytes. */
TEST_F(Ppm2TiffInternalsPack, WordsPacksEachDepth)
{
    expectWordsPacked({
        {9, {0x1A5, 0x0C3, 0x15A}, {0xD2, 0xB0, 0xEB, 0x40}},
        {10, {0x2A5, 0x13C, 0x3FF}, {0xA9, 0x53, 0xCF, 0xFC}},
        {11, {0x5A5, 0x2C3}, {0xB4, 0xAB, 0x0C, 0x00}},
        {12, {0xABC, 0x123}, {0xAB, 0xC1, 0x23, 0x00}},
        {13, {0x1ABC, 0x0123}, {0xD5, 0xE0, 0x48, 0xC0}},
        {14, {0x2ABC, 0x1234}, {0xAA, 0xF1, 0x23, 0x40}},
        {15, {0x5ABC, 0x1234}, {0xB5, 0x78, 0x48, 0xD0}},
    });
}

TEST_F(Ppm2TiffInternalsPack, WordsPacksTheLargestValues)
{
    expectWordsPacked({
        {9, {511, 511, 511}, {0xFF, 0xFF, 0xFF, 0xE0}},
        {15, {32767, 32767}, {0xFF, 0xFF, 0xFF, 0xFC}},
    });
}

/* Longer rows whose leading samples are zero: one which ends on a pair of
 * bytes and one which does not. */
TEST_F(Ppm2TiffInternalsPack, WordsPacksLongRows)
{
    expectWordsPacked({
        {12,
         {0, 0, 0, 0, 0, 0, 0xABC, 0x123},
         {0, 0, 0, 0, 0, 0, 0, 0, 0, 0xAB, 0xC1, 0x23}},
        {9, {0, 0, 0, 0, 0, 0x1FF}, {0, 0, 0, 0, 0, 0x07, 0xFC, 0}},
    });
}

TEST_F(Ppm2TiffInternalsPack, WordsOfNoSamplesWritesNothing)
{
    expectPacked(ppm2tiff_pack_words, 12, 0, {1, 2}, {1, 2});
}

} // namespace
