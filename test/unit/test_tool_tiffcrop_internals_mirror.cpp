/*
 * In-process tests of tools/tiffcrop/mirror.c: the routines which reverse the
 * pixels of a row, tiffcrop_mirrorImage() and tiffcrop_invertImage().  See
 * tiffcrop_internals.h.
 */

#include "tiffcrop_internals.h"

using namespace tiffcropinternals;

namespace
{

using Reverse = int (*)(uint16_t, uint16_t, uint32_t, uint8_t *, uint8_t *);

struct Reversal
{
    const char *routine;
    Reverse call;
    Depth depth;
    /* The width of a row, at which it ends within a byte.  The routine for 2
     * bytes writes only one byte at the end of a row, so it is given widths
     * which need no more. */
    uint32_t width;
};

void PrintTo(const Reversal &reversal, std::ostream *out)
{
    PrintTo(reversal.depth, out);
    *out << ", routine " << reversal.routine;
}

class TiffcropReverse : public TiffcropState,
                        public ::testing::WithParamInterface<Reversal>
{
};

TEST_P(TiffcropReverse, ReversesThePixelsOfARow)
{
    const Reversal reversal = GetParam();
    const Depth depth = reversal.depth;
    const Raster image = pattern(reversal.width, 1, depth.spp, depth.bits);
    Bytes in = padded(packedWithPadding(image));
    const Bytes expected = packed(toolsamples::mirrorHorizontally(image));
    Bytes out(expected.size(), kUnwritten);
    ASSERT_EQ(reversal.call(depth.spp, depth.bits, reversal.width, in.data(),
                            out.data()),
              0);
    EXPECT_EQ(out, expected);
    EXPECT_EQ(errorCount(), 0U);
}

#define REVERSE(size, bits, spp, width)                                        \
    Reversal { #size, &tiffcrop_reverseSamples##size, Depth{bits, spp}, width }

/* The tool gives the routine for 1 byte 1 bit only: the cases of 2 and 4 bits
 * a sample are beyond what it is given.  The other cases are of depths which
 * it gives the routine. */
INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropReverse,
    ::testing::Values(REVERSE(8bits, 1, 1, 35), REVERSE(8bits, 1, 8, 35),
                      REVERSE(8bits, 2, 3, 35), REVERSE(8bits, 4, 2, 35),
                      REVERSE(16bits, 1, 1, 35), REVERSE(16bits, 2, 3, 35),
                      REVERSE(16bits, 3, 2, 9), REVERSE(16bits, 5, 1, 9),
                      REVERSE(16bits, 7, 1, 9), REVERSE(24bits, 9, 1, 35),
                      REVERSE(24bits, 2, 5, 35), REVERSE(24bits, 4, 3, 35),
                      REVERSE(24bits, 15, 1, 35), REVERSE(32bits, 17, 1, 35),
                      REVERSE(32bits, 23, 3, 35), REVERSE(32bits, 25, 1, 35),
                      REVERSE(32bits, 31, 2, 35)),
    [](const ::testing::TestParamInfo<Reversal> &info)
    {
        return std::string("Routine") + info.param.routine + "Bits" +
               std::to_string(info.param.depth.bits) + "Samples" +
               std::to_string(info.param.depth.spp);
    });

/* tiffcrop_mirrorImage() on whole images: an odd number of rows, so that one
 * stays in the middle. */
class TiffcropMirror : public TiffcropState,
                       public ::testing::WithParamInterface<Depth>
{
};

TEST_P(TiffcropMirror, MirrorsAnImageInPlace)
{
    const Depth depth = GetParam();
    /* Rows which end within a byte where the depth allows, and need no more
     * than one byte at the end from the routine for 2 bytes. */
    const uint32_t width = depth.bits == 7 ? 9 : 11;
    const Raster image = pattern(width, 5, depth.spp, depth.bits);
    const struct
    {
        uint16_t axis;
        Raster expected;
    } cases[] = {
        {MIRROR_HORIZ, toolsamples::mirrorHorizontally(image)},
        {MIRROR_VERT, toolsamples::mirrorVertically(image)},
        {MIRROR_BOTH,
         toolsamples::mirrorHorizontally(toolsamples::mirrorVertically(image))},
    };
    for (const auto &one : cases)
    {
        /* Rows which are only exchanged keep their padding bits; reversed
         * rows have them cleared. */
        const Bytes expected = one.axis == MIRROR_VERT
                                   ? packedWithPadding(one.expected)
                                   : packed(one.expected);
        Bytes buffer = padded(packedWithPadding(image));
        ASSERT_EQ(tiffcrop_mirrorImage(depth.spp, depth.bits, one.axis, width,
                                       5, buffer.data()),
                  0);
        EXPECT_EQ(first(buffer, expected.size()), expected)
            << "axis " << one.axis;
    }
    EXPECT_EQ(errorCount(), 0U);
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropMirror,
                         ::testing::Values(
                             /* Through the routines for 2, 3 and 4 bytes. */
                             Depth{1, 1}, Depth{2, 3}, Depth{4, 1}, Depth{7, 1},
                             Depth{9, 1}, Depth{12, 3}, Depth{17, 1},
                             Depth{23, 3}, Depth{31, 1},
                             /* Whole bytes, a byte and more to a sample. */
                             Depth{8, 1}, Depth{8, 3}, Depth{16, 3},
                             Depth{24, 2}, Depth{32, 2}),
                         depthName);

using TiffcropMirrorImage = TiffcropState;

/* Samples of 8 bytes, three to a row. */
TEST_F(TiffcropMirrorImage, ExchangesSamplesOfSixtyFourBits)
{
    Bytes row(24);
    for (size_t i = 0; i < row.size(); i++)
    {
        row[i] = static_cast<uint8_t>(i);
    }
    Bytes buffer = padded(row);
    ASSERT_EQ(tiffcrop_mirrorImage(1, 64, MIRROR_HORIZ, 3, 1, buffer.data()),
              0);
    const Bytes expected = {16, 17, 18, 19, 20, 21, 22, 23, 8, 9, 10, 11,
                            12, 13, 14, 15, 0,  1,  2,  3,  4, 5, 6,  7};
    EXPECT_EQ(first(buffer, 24), expected);
}

TEST_F(TiffcropMirrorImage, RefusesAnUnknownAxisAndARowOfNoPixels)
{
    Bytes buffer(16);
    EXPECT_EQ(tiffcrop_mirrorImage(1, 8, 4, 4, 1, buffer.data()), -1);
    EXPECT_TRUE(reported("mirrorImage", "Invalid mirror axis 4"));
    EXPECT_EQ(tiffcrop_mirrorImage(1, 8, MIRROR_HORIZ, 0, 1, buffer.data()),
              -1);
    EXPECT_TRUE(reported("mirrorImage",
                         "Integer overflow detected while calculating row "
                         "size"));
}

/* The rows are exchanged through a line buffer, and so is a row of a depth
 * which is no multiple of 8. */
TEST_F(TiffcropMirrorImage, RefusesALineBufferOverTheLimit)
{
    Bytes buffer(16);
    tiffcrop_maxMalloc = 1;
    const tifftest::Output vertical = tifftest::capture(
        [&]
        {
            EXPECT_EQ(
                tiffcrop_mirrorImage(1, 8, MIRROR_VERT, 4, 2, buffer.data()),
                -1);
        });
    EXPECT_TRUE(reported("mirrorImage",
                         "Unable to allocate mirror line buffer of 7 bytes"));
    EXPECT_NE(vertical.err.find("allocation of 7 bytes is forbidden"),
              std::string::npos)
        << vertical.err;

    tifftest::GlobalDiagnostics::errors().clear();
    (void)tifftest::capture(
        [&]
        {
            EXPECT_EQ(
                tiffcrop_mirrorImage(1, 4, MIRROR_HORIZ, 4, 2, buffer.data()),
                -1);
        });
    EXPECT_TRUE(
        reported("mirrorImage", "Unable to allocate mirror line buffer"));

    /* Rows of whole bytes are reversed in place. */
    tifftest::GlobalDiagnostics::errors().clear();
    EXPECT_EQ(tiffcrop_mirrorImage(1, 8, MIRROR_HORIZ, 4, 2, buffer.data()), 0);
    EXPECT_EQ(errorCount(), 0U);
}

TEST_F(TiffcropMirrorImage, RefusesPixelsItCannotReverse)
{
    Bytes buffer(64);
    EXPECT_EQ(tiffcrop_mirrorImage(1, 40, MIRROR_HORIZ, 2, 1, buffer.data()),
              -1);
    EXPECT_TRUE(reported("reverseSamplesBytes", "Unsupported bit depth 40"));
    EXPECT_EQ(tiffcrop_mirrorImage(9, 32, MIRROR_HORIZ, 1, 1, buffer.data()),
              -1);
    EXPECT_TRUE(reported("reverseSamplesBytes", "bytes_per_pixel too large"));
    EXPECT_EQ(tiffcrop_mirrorImage(1, 41, MIRROR_HORIZ, 2, 1, buffer.data()),
              -1);
    EXPECT_TRUE(reported("mirrorImage", "Unsupported bit depth 41"));
}

TEST_F(TiffcropMirrorImage, TheRowRoutinesRefuseMissingBuffers)
{
    Bytes buffer(8);
    const struct
    {
        Reverse call;
        const char *module;
    } routines[] = {
        {&tiffcrop_reverseSamples8bits, "reverseSamples8bits"},
        /* As the tool writes it.
         * See issue #1324. */
        {&tiffcrop_reverseSamples16bits, "reverseSample16bits"},
        {&tiffcrop_reverseSamples24bits, "reverseSamples24bits"},
        {&tiffcrop_reverseSamples32bits, "reverseSamples32bits"},
    };
    for (const auto &routine : routines)
    {
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(routine.call(1, 1, 8, nullptr, buffer.data()), 1);
        EXPECT_EQ(routine.call(1, 1, 8, buffer.data(), nullptr), 1);
        EXPECT_TRUE(reported(routine.module, "Invalid image or work buffer"));
        EXPECT_EQ(errorCount(), 2U);
        /* The last pixel of 2^32 - 1 of 2 bits starts past bit 2^32:
         * nothing is read. */
        EXPECT_EQ(routine.call(1, 2, UINT32_MAX, buffer.data(), buffer.data()),
                  1);
    }
}

/* One row of 7 bits which ends with more than 8 bits at hand: the last byte
 * is not written by the routine for 2 bytes, so mirroring clears it.  Five
 * pixels are 35 bits.
 * See issue #1324. */
TEST_F(TiffcropMirrorImage, LosesTheLastByteOfARowOfSevenBits)
{
    Raster image = toolsamples::blank(5, 1, 1, 7);
    image.values = {127, 1, 2, 3, 127};
    const Bytes whole = packed(toolsamples::mirrorHorizontally(image));
    ASSERT_EQ(whole.size(), 5U);
    Bytes buffer = padded(packed(image));
    ASSERT_EQ(tiffcrop_mirrorImage(1, 7, MIRROR_HORIZ, 5, 1, buffer.data()), 0);
    EXPECT_EQ(first(buffer, 5),
              (Bytes{whole[0], whole[1], whole[2], whole[3], 0}));
    EXPECT_NE(whole[4], 0);
}

/* A row of 64 samples of 33 bits, of which only the first holds 1.  The
 * routine for 4 bytes loses it, so the mirrored row is zero; it shifts by
 * less than 64 bits, which a sanitizer does not report.
 * See issue #1324. */
TEST_F(TiffcropMirrorImage, ThirtyThreeBitsLoseASample)
{
    /* 64 samples of 33 bits are 264 bytes; the lowest bit of the first is
     * bit 32. */
    Bytes row(264);
    row[4] = 0x80;
    Bytes buffer = padded(row, 8);
    ASSERT_EQ(tiffcrop_mirrorImage(1, 33, MIRROR_HORIZ, 64, 1, buffer.data()),
              0);
    /* Mirrored, the last bit of the row would be 1. */
    EXPECT_EQ(first(buffer, 264), Bytes(264));
    EXPECT_EQ(errorCount(), 0U);
}

/* Rows of 64 samples of 34 bits, which the routine for 4 bytes shifts by 64
 * bits and more.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropMirrorImage, DISABLED_ThirtyFourBits)
{
    /* 64 samples of 34 bits are 272 bytes; the first sample holds 1 and the
     * others 0. */
    Bytes row(272);
    row[4] = 0x40;
    Bytes expected(272);
    /* The last bit of the last sample. */
    expected[271] = 0x01;
    Bytes buffer = padded(row, 8);
    ASSERT_EQ(tiffcrop_mirrorImage(1, 34, MIRROR_HORIZ, 64, 1, buffer.data()),
              0);
    EXPECT_EQ(first(buffer, 272), expected);
}

/*
 * tiffcrop_invertImage() replaces each sample by the largest value less it.
 */
class TiffcropInvert : public TiffcropState,
                       public ::testing::WithParamInterface<uint16_t>
{
};

TEST_P(TiffcropInvert, InvertsEverySample)
{
    const uint16_t bits = GetParam();
    const Raster image = pattern(13, 3, 1, bits);
    Bytes buffer = packed(image);
    ASSERT_EQ(tiffcrop_invertImage(PHOTOMETRIC_MINISBLACK, 1, bits, 13, 3,
                                   buffer.data()),
              0);
    EXPECT_EQ(
        toolsamples::unpack(buffer, 13, 3, 1, bits, toolsamples::hostOrder()),
        toolsamples::invert(image));
    /* The bits after the last sample of a row are inverted with it. */
    Bytes complement = packed(image);
    for (uint8_t &byte : complement)
    {
        byte = static_cast<uint8_t>(~byte);
    }
    EXPECT_EQ(buffer, complement);
    EXPECT_EQ(errorCount(), 0U);
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropInvert,
                         ::testing::Values<uint16_t>(1, 2, 4, 8, 16, 32));

using TiffcropInvertImage = TiffcropState;

TEST_F(TiffcropInvertImage, InvertsAWhiteIsZeroImage)
{
    Bytes buffer = {0x00, 0x7F, 0xFF};
    ASSERT_EQ(
        tiffcrop_invertImage(PHOTOMETRIC_MINISWHITE, 1, 8, 3, 1, buffer.data()),
        0);
    EXPECT_EQ(buffer, (Bytes{0xFF, 0x80, 0x00}));
}

TEST_F(TiffcropInvertImage, Refuses)
{
    Bytes buffer(8, 0x11);
    EXPECT_EQ(
        tiffcrop_invertImage(PHOTOMETRIC_MINISBLACK, 3, 8, 1, 1, buffer.data()),
        -1);
    EXPECT_TRUE(reported("invertImage", "more than one sample per pixel"));
    EXPECT_EQ(tiffcrop_invertImage(PHOTOMETRIC_RGB, 1, 8, 1, 1, buffer.data()),
              -1);
    EXPECT_TRUE(
        reported("invertImage", "Only black and white and grayscale images"));
    EXPECT_EQ(tiffcrop_invertImage(PHOTOMETRIC_MINISBLACK, 1, 8, 1, 1, nullptr),
              -1);
    EXPECT_TRUE(reported("invertImage", "Invalid crop buffer"));
    /* Grayscale of 12 bits is refused.
     * See issue #1324. */
    EXPECT_EQ(tiffcrop_invertImage(PHOTOMETRIC_MINISBLACK, 1, 12, 2, 1,
                                   buffer.data()),
              -1);
    EXPECT_TRUE(reported("invertImage", "Unsupported bit depth 12"));
    EXPECT_EQ(buffer, Bytes(8, 0x11));
}

} // namespace
