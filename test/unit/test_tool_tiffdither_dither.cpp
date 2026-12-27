/*
 * Black-box tests of the Floyd-Steinberg dithering of tiffdither: the exact
 * output bits of small images, the threshold, the row padding and the error
 * carried from one row to the next.
 *
 * The arithmetic of fsdither() (tools/tiffdither.c), from which the expected
 * bits are derived: each sample, with the error carried into it, is limited
 * to 0..255; if it exceeds the threshold the output bit is set and 255 is
 * subtracted; the remainder e is carried as e*7/16 to the next sample of the
 * row and e*3/16, e*5/16 and e/16 to the three samples of the next row below
 * it, each quotient truncated towards zero.  Nothing is carried out of the
 * image.
 *
 * The rows which are dithered are not the input rows: output row 0 is made
 * from input row 0, and output row k > 0 from input row k-1.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdither.h"

using namespace tiffdithertool;

namespace
{

using Rows = std::vector<std::string>;

/* The output bits of a run of tiffdither with @p options on @p image. */
Rows dithered(const Image &image, const std::vector<std::string> &options = {})
{
    const Files files;
    const ToolResult result = files.convert(image, uncompressed(options));
    EXPECT_TRUE(quiet(result));
    return bitRows(files.out);
}

/* One row, so only the error to the right counts.  At threshold 128:
 *   sample   0  36  73 109 146 182 219 255
 *   carried  0   0  15  38 -47  43 -13 -21
 *   value    0  36  88 147  99 225 206 234
 *   bit      0   0   0   1   0   1   1   1
 *   error    0  36  88 -108 99 -30 -49 -21
 */
TEST(TiffditherDither, DefaultThresholdOnAGradient)
{
    EXPECT_EQ(dithered(gradient()), Rows{kGradientBits});
    EXPECT_EQ(dithered(gradient(), {"-t", "128"}), Rows{kGradientBits});
}

/* A sample is set only when its value exceeds the threshold. */
TEST(TiffditherDither, ASampleEqualToTheThresholdIsNotSet)
{
    EXPECT_EQ(dithered(grey(1, {128})), Rows{"0"});
    EXPECT_EQ(dithered(grey(1, {129})), Rows{"1"});
    EXPECT_EQ(dithered(grey(1, {128}), {"-t", "127"}), Rows{"1"});
}

/* At threshold 0 the gradient gives values
 *   0 36 -22(->0) 109 83 107 155 212
 * and errors
 *   0 -219 0 -146 -172 -148 -100 -43,
 * so bits 01011111; at threshold 1 they are the same, as no value is 1. */
TEST(TiffditherDither, ThresholdsZeroAndOne)
{
    EXPECT_EQ(dithered(gradient(), {"-t", "0"}), Rows{"01011111"});
    EXPECT_EQ(dithered(gradient(), {"-t", "1"}), Rows{"01011111"});
}

/* Four samples of 1.  At threshold 0 the first is set, leaving -254, which
 * carries -111 to make the second -110: it is limited to 0, not set, and
 * carries nothing, so the third is set again (without the limit the error
 * would carry on: 1000).  At threshold 1 no sample exceeds it, and 1*7/16 is
 * 0. */
TEST(TiffditherDither, NegativeValuesAreLimitedToZero)
{
    EXPECT_EQ(dithered(grey(4, {1, 1, 1, 1}), {"-t", "0"}), Rows{"1010"});
    EXPECT_EQ(dithered(grey(4, {1, 1, 1, 1}), {"-t", "1"}), Rows{"0000"});
}

/* At threshold 254 the gradient's values are 0 36 88 147 210 273 219 350:
 * 273 is limited to 255 and set, carrying nothing. */
TEST(TiffditherDither, Threshold254)
{
    EXPECT_EQ(dithered(gradient(), {"-t", "254"}), Rows{"00000101"});
}

/* 254, 254, 230 at threshold 254: the first is not set and carries 111, so
 * the second is 365, limited to 255, set and carries nothing; the third is
 * 230, not set.  Without the limit it would be 278 and set. */
TEST(TiffditherDither, ValuesAbove255AreLimited)
{
    EXPECT_EQ(dithered(grey(3, {254, 254, 230}), {"-t", "254"}), Rows{"010"});
}

/* No value exceeds 255, so nothing is set, not even white. */
TEST(TiffditherDither, Threshold255SetsNothing)
{
    EXPECT_EQ(dithered(gradient(), {"-t", "255"}), Rows{"00000000"});
    EXPECT_EQ(dithered(grey(2, {255, 255}), {"-t", "255"}), Rows{"00"});
}

/* -t is limited to 0..255: -1 gives the bits of 0, and 256 and the largest
 * int those of 255. */
TEST(TiffditherDither, ThresholdOutOfRangeIsClamped)
{
    for (const char *low : {"-1", "-2147483648"})
    {
        EXPECT_EQ(dithered(gradient(), {"-t", low}), Rows{"01011111"}) << low;
    }
    for (const char *high : {"256", "2147483647"})
    {
        EXPECT_EQ(dithered(gradient(), {"-t", high}), Rows{"00000000"}) << high;
    }
}

/* ----------------------------- row padding ---------------------------- */

/* A white image gives no error, so every sample is set; the bits which pad a
 * row to a whole byte are 0. */
TEST(TiffditherDither, RowsArePaddedWithZeroBits)
{
    const struct
    {
        uint32_t width;
        Bytes row;
    } cases[] = {
        {1, {0x80}}, {2, {0xC0}}, {7, {0xFE}}, {8, {0xFF}}, {9, {0xFF, 0x80}}};
    for (const auto &c : cases)
    {
        for (const uint32_t length : {1U, 2U})
        {
            const Files files;
            ASSERT_TRUE(quiet(files.convert(
                grey(c.width, Bytes(size_t{c.width} * length, 255)),
                uncompressed())));
            Bytes expected(c.row.size() * length);
            for (size_t i = 0; i < expected.size(); i++)
            {
                expected[i] = c.row[i % c.row.size()];
            }
            const Output output(files.out);
            EXPECT_EQ(scanlines(output.tif), expected)
                << c.width << " x " << length;
        }
    }
}

/* Two rows of 200.  Both output rows come from the first input row; the
 * second takes the error carried down.  For a width of 2: row 0 has values
 * 200 and 176, errors -55 and -79, which make the row below
 * 200-17-14 = 169 and 200-3-24 = 173; row 1 has values 169 and
 * 173-37 = 136, both set.  The other widths follow the same arithmetic. */
TEST(TiffditherDither, ErrorCarriedToTheSecondRowForEachWidth)
{
    const struct
    {
        uint32_t width;
        const char *second;
    } cases[] = {
        {1, "1"}, {2, "11"}, {7, "1010101"}, {8, "10101011"}, {9, "101010101"}};
    for (const auto &c : cases)
    {
        const Rows expected{std::string(c.width, '1'), c.second};
        EXPECT_EQ(dithered(grey(c.width, Bytes(size_t{c.width} * 2, 200))),
                  expected)
            << c.width;
    }
}

/* ------------------------- which row is dithered ----------------------- */

/* In an image of two or more rows the last input row is never used: a black
 * row above a white one gives two black rows, and a white row above a black one
 * two white rows.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherDither, TheLastInputRowIsIgnored)
{
    EXPECT_EQ(dithered(grey(2, {0, 0, 255, 255})), (Rows{"00", "00"}));
    EXPECT_EQ(dithered(grey(2, {255, 255, 0, 0})), (Rows{"11", "11"}));
}

/* Rows of {100,200,100,200}, 255 and 0: the output is made from the first
 * row twice and then the second, shifted down by one.
 * Output row 0: values 100 243 95 241, errors 100 -12 95 -14, which carry
 * down to make the copy of input row 0 into 129 220 127 201.
 * Output row 1: values 129 165 88 239, errors -126 -90 88 -16, which make
 * input row 1 into 200 236 274 255.
 * Output row 2: values 200, 236-24 = 212, 274-18 = 256 (limited to 255) and
 * 255, all set.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherDither, OutputRowsAreShiftedDownByOne)
{
    const Image image =
        grey(4, {100, 200, 100, 200, 255, 255, 255, 255, 0, 0, 0, 0});
    EXPECT_EQ(dithered(image), (Rows{"0101", "1101", "1111"}));
}

/* Three rows of 100, for the errors to the left, below and right of the next
 * row.  Row 0 has values 100 143 51 and leaves 110 80 108 below; row 1 has
 * values 110 128 164 and leaves 158 129 80; row 2 has values 158 87 118. */
TEST(TiffditherDither, ErrorCarriedOverThreeRows)
{
    EXPECT_EQ(dithered(grey(3, Bytes(9, 100))), (Rows{"010", "001", "100"}));
}

} // namespace
