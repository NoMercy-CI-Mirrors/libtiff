/*
 * In-process tests of dither.c of tiffdither: the bits which
 * tiffdither_fsdither() writes for small images, what it takes from the
 * tool's variables rather than from the files, and its failures.
 *
 * The arithmetic from which the expected bits are derived is given at the top
 * of test_tool_tiffdither_dither.cpp, which checks the same images through
 * the command line.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffdither_internals.h"

using namespace tiffditherinternals;
using tifftest::capture;

namespace
{

using Rows = std::vector<std::string>;

/* The bilevel file which the dithering writes, with the tags which main()
 * sets for an image of @p width by @p length, which is at least 1. */
class BilevelOutput : public MemoryOutput
{
  public:
    /* With no tags set. */
    BilevelOutput() = default;
    BilevelOutput(uint32_t width, uint32_t length, uint32_t rowsPerStrip = 8)
        : MemoryOutput(1, width, length - 1, PHOTOMETRIC_MINISBLACK)
    {
        TIFFSetField(get(), TIFFTAG_BITSPERSAMPLE, 1);
        TIFFSetField(get(), TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        TIFFSetField(get(), TIFFTAG_ROWSPERSTRIP, rowsPerStrip);
    }
};

class TiffditherInternalsDither : public TiffditherState
{
  protected:
    /* Run tiffdither_fsdither() from @p in to @p out, expecting @p result and
     * @p errors on standard error. */
    static void fsdither(TIFF *in, MemoryOutput &out, int result = 0,
                         const std::string &errors = {})
    {
        int value = -1;
        const tifftest::Output output =
            capture([&] { value = tiffdither_fsdither(in, out.get()); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, errors);
    }

    /* The bits of @p image dithered, with the size which main() would take
     * from it and the threshold @p threshold. */
    static Rows dithered(const Image &image, int threshold = 128)
    {
        tiffdither_imagewidth = image.width;
        tiffdither_imagelength = image.length;
        tiffdither_threshold = threshold;
        MemoryInput in("in.tif", {image});
        BilevelOutput out(image.width, image.length);
        fsdither(in.get(), out);
        EXPECT_TRUE(out.finish());
        return bitRows(out.get());
    }
};

/* The derivations of these are those of the command-line tests of the same
 * images. */
TEST_F(TiffditherInternalsDither, TheGradientAtEachThreshold)
{
    EXPECT_EQ(dithered(gradient()), Rows{kGradientBits});
    EXPECT_EQ(dithered(gradient(), 0), Rows{"01011111"});
    EXPECT_EQ(dithered(gradient(), 1), Rows{"01011111"});
    EXPECT_EQ(dithered(gradient(), 254), Rows{"00000101"});
    EXPECT_EQ(dithered(gradient(), 255), Rows{"00000000"});
}

/* fsdither() does not limit the threshold, which main() does: below 0 every
 * value exceeds it, above 255 none. */
TEST_F(TiffditherInternalsDither, AThresholdOutOfRangeIsTakenAsItIs)
{
    EXPECT_EQ(dithered(grey(4, {0, 0, 0, 0}), -1), Rows{"1111"});
    EXPECT_EQ(dithered(grey(2, {255, 255}), 1000), Rows{"00"});
}

TEST_F(TiffditherInternalsDither, ASampleEqualToTheThresholdIsNotSet)
{
    EXPECT_EQ(dithered(grey(1, {128})), Rows{"0"});
    EXPECT_EQ(dithered(grey(1, {129})), Rows{"1"});
    EXPECT_EQ(dithered(grey(1, {128}), 127), Rows{"1"});
}

TEST_F(TiffditherInternalsDither, ValuesAreLimitedTo0And255)
{
    EXPECT_EQ(dithered(grey(4, {1, 1, 1, 1}), 0), Rows{"1010"});
    EXPECT_EQ(dithered(grey(3, {254, 254, 230}), 254), Rows{"010"});
}

/* A white image gives no error, so every sample is set; the bits which pad a
 * row to a whole byte are 0. */
TEST_F(TiffditherInternalsDither, RowsArePaddedWithZeroBits)
{
    const struct
    {
        uint32_t width;
        Bytes row;
    } cases[] = {
        {1, {0x80}}, {2, {0xC0}}, {7, {0xFE}}, {8, {0xFF}}, {9, {0xFF, 0x80}}};
    for (const auto &c : cases)
    {
        for (const uint32_t length : {1U, 2U, 3U})
        {
            const Image image =
                grey(c.width, Bytes(size_t{c.width} * length, 255));
            tiffdither_imagewidth = image.width;
            tiffdither_imagelength = image.length;
            MemoryInput in("in.tif", {image});
            BilevelOutput out(image.width, image.length);
            fsdither(in.get(), out);
            ASSERT_TRUE(out.finish());
            Bytes expected(c.row.size() * length);
            for (size_t i = 0; i < expected.size(); i++)
            {
                expected[i] = c.row[i % c.row.size()];
            }
            EXPECT_EQ(scanlines(out.get()), expected)
                << c.width << " x " << length;
        }
    }
}

TEST_F(TiffditherInternalsDither, ErrorCarriedToTheSecondRowForEachWidth)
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

TEST_F(TiffditherInternalsDither, ErrorCarriedOverThreeRows)
{
    EXPECT_EQ(dithered(grey(3, Bytes(9, 100))), (Rows{"010", "001", "100"}));
}

/* In an image of two or more rows the last input row is never used.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffditherInternalsDither, TheLastInputRowIsIgnored)
{
    EXPECT_EQ(dithered(grey(2, {0, 0, 255, 255})), (Rows{"00", "00"}));
    EXPECT_EQ(dithered(grey(2, {255, 255, 0, 0})), (Rows{"11", "11"}));
}

/* Output row k > 0 is made from input row k-1.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffditherInternalsDither, OutputRowsAreShiftedDownByOne)
{
    const Image image =
        grey(4, {100, 200, 100, 200, 255, 255, 255, 255, 0, 0, 0, 0});
    EXPECT_EQ(dithered(image), (Rows{"0101", "1101", "1111"}));
}

/* -------------------- the size of the image -------------------------- */

/* The size dithered is that of the variables, which main() sets for each
 * directory, not that of the input; fsdither() leaves them as they were.  Here
 * the first two samples of the first two rows of a 4 by 3 image. */
TEST_F(TiffditherInternalsDither, TheSizeIsThatOfTheVariables)
{
    const Image image = grey(4, {255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    tiffdither_imagewidth = 2;
    tiffdither_imagelength = 2;
    MemoryInput in("in.tif", {image});
    BilevelOutput out(2, 2);
    fsdither(in.get(), out);
    EXPECT_EQ(tiffdither_imagewidth, 2U);
    EXPECT_EQ(tiffdither_imagelength, 2U);
    EXPECT_EQ(tiffdither_threshold, 128);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(bitRows(out.get()), (Rows{"10", "10"}));
}

/* ---------------------------- failures ------------------------------- */

TEST_F(TiffditherInternalsDither, AWidthBeyondTheScanlineIsRefused)
{
    tiffdither_imagewidth = 9;
    tiffdither_imagelength = 1;
    MemoryInput in("in.tif", {gradient()});
    BilevelOutput out(9, 1);
    fsdither(in.get(), out, 1, "Image width exceeds scanline size.\n");
}

/* The row of output of a file whose tags are not set has no size, so is not
 * allocated. */
TEST_F(TiffditherInternalsDither, ABufferOfNoSizeIsReportedAsOutOfMemory)
{
    tiffdither_imagewidth = 8;
    tiffdither_imagelength = 1;
    MemoryInput in("in.tif", {gradient()});
    BilevelOutput untagged;
    fsdither(in.get(), untagged, 1, "Out of memory.\n");
    EXPECT_TRUE(untagged.library().errorsContain("scanline size is zero"));
}

/* With a width or length of 0, fsdither() wraps the unsigned subtraction of 1
 * from it.  Only a direct call reaches this: the library refuses a file of no
 * width or length (TiffditherInput.ImagesOfNoWidthOrLengthAreRefused), so
 * main() does not set either variable to 0.  Disabled, as CI's
 * -fsanitize=unsigned-integer-overflow stops at it.  Reproducer, built with
 * that flag:
 *   unit_tool_tiffdither_internals --gtest_also_run_disabled_tests
 *     --gtest_filter=*DISABLED_ASizeOfZeroDoesNotWrap
 * The sanitizer reports the length, which is tried first:
 *   dither.c:55:35: runtime error: unsigned integer overflow: 0 - 1 cannot be
 *   represented in type 'uint32_t' (aka 'unsigned int')
 * and, with the length's half removed, the width at dither.c:56:34. */
TEST_F(TiffditherInternalsDither, DISABLED_ASizeOfZeroDoesNotWrap)
{
    MemoryInput in("in.tif", {gradient()});
    tiffdither_imagewidth = 8;
    tiffdither_imagelength = 0;
    BilevelOutput noRows(8, 1);
    fsdither(in.get(), noRows);
    tiffdither_imagewidth = 0;
    tiffdither_imagelength = 1;
    BilevelOutput noColumns(8, 1);
    fsdither(in.get(), noColumns, 1, "Out of memory.\n");
}

/* A read which fails, of each of the three strips of one row: as many output
 * rows have been written as strips were read before it, and the tool itself
 * says nothing. */
TEST_F(TiffditherInternalsDither, AFailedReadFails)
{
    Image image = grey(4, Bytes(12, 0));
    image.rowsPerStrip = 1;
    for (const uint32_t good : {0U, 1U, 2U})
    {
        resetState();
        tiffdither_imagewidth = 4;
        tiffdither_imagelength = 3;
        MemoryInput in("in.tif", tiffcmptool::fileBytes({image}), "rc");
        BilevelOutput out(4, 3);
        /* With deferred strile loading the arrays of the strips are read at
         * their first use: read them now, so that only the reads of the
         * strips are counted. */
        ASSERT_NE(TIFFGetStrileByteCount(in.get(), 0), 0U);
        in.memory().failReadsAfter(good);
        fsdither(in.get(), out, 1);
        EXPECT_TRUE(in.library().errorsContain("Read error")) << good;
        /* the row of a handle to which nothing was written is -1 */
        const uint32_t row = good == 0 ? static_cast<uint32_t>(-1) : good;
        EXPECT_EQ(TIFFCurrentRow(out.get()), row) << good;
    }
}

/* The strip of the first row is written when the second row is, so a failing
 * write fails the dithering of an image of two rows or more. */
TEST_F(TiffditherInternalsDither, AFailedWriteFails)
{
    tiffdither_imagewidth = 8;
    tiffdither_imagelength = 3;
    MemoryInput in("in.tif", {grey(8, Bytes(24, 255))});
    BilevelOutput out(8, 3, 1);
    out.memory().failWritesAfter(0);
    fsdither(in.get(), out, 1);
    EXPECT_TRUE(out.library().errorsContain("Write error"));
}

/* The last strip is written by TIFFWriteDirectory(), so fsdither() succeeds
 * when only that write fails. */
TEST_F(TiffditherInternalsDither, AFailedLastWriteIsLeftToTheDirectory)
{
    tiffdither_imagewidth = 8;
    tiffdither_imagelength = 1;
    MemoryInput in("in.tif", {gradient()});
    BilevelOutput out(8, 1);
    out.memory().failWritesAfter(0);
    fsdither(in.get(), out);
    EXPECT_FALSE(out.finish());
}

/* A tiled input cannot be read by scanline. */
TEST_F(TiffditherInternalsDither, ATiledInputFails)
{
    tiffdither_imagewidth = 8;
    tiffdither_imagelength = 1;
    MemoryInput in("in.tif", {tiled(gradient())});
    BilevelOutput out(8, 1);
    fsdither(in.get(), out, 1);
    EXPECT_TRUE(in.library().errorsContain(
        "Can not read scanlines from a tiled image"));
}

} // namespace
