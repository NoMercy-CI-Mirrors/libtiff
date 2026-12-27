/*
 * In-process tests of quant.c of tiffmedian: the mapping of the pixels to the
 * colour map, with and without Floyd-Steinberg dithering, and their failures
 * to read, to write and to allocate.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffmedian_internals.h"
#include "tool_allocation_refusal.h"

using namespace tiffmedianinternals;

namespace
{

/* quant() or quant_fsdither(). */
using Quantize = int (*)(TIFF *, TIFF *);

const Rgb kBlack{0, 0, 0};
const Rgb kRed{248, 0, 0};
const Rgb kGreen{0, 248, 0};

class TiffmedianInternalsQuant : public TiffmedianState
{
  protected:
    void TearDown() override
    {
#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
        toolalloc::allowAll();
#endif
        TiffmedianState::TearDown();
    }

    /* The colour map @p map, with no bin of the histogram mapped yet: what
     * the dithering of an image starts from. */
    static void useColours(const std::vector<Rgb> &map)
    {
        setColours(map);
        allocateCells();
        mapNoBin();
    }

    /* The map of black, red and green, each mapped to its own bin. */
    static void useExactColours()
    {
        useColours({kBlack, kRed, kGreen});
        tiffmedian_histogram[0][0][0] = 0;
        tiffmedian_histogram[31][0][0] = 1;
        tiffmedian_histogram[0][31][0] = 2;
    }

    /* The tags which main() sets on the output, of @p width columns, with
     * strips of one row.  (main() writes a palette image; the colour map,
     * which it writes, is not needed to read the indices back.) */
    static void outputTags(TIFF *out, uint32_t width)
    {
        TIFFSetField(out, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 1);
        TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, 1);
    }

    /* Run @p quantize, expecting @p result and no output. */
    static void run(Quantize quantize, TIFF *in, TIFF *out, int result)
    {
        int value = -1;
        const tifftest::Output output =
            tifftest::capture([&] { value = quantize(in, out); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "");
    }

    /* The indices which @p quantize writes for @p image, whose rows are
     * expected to number @p rows. */
    static Bytes indices(Quantize quantize, const Image &image, uint32_t rows)
    {
        MemoryInput in("in.tif", {image});
        describe(image);
        MemoryOutput out;
        outputTags(out.get(), image.width);
        run(quantize, in.get(), out.get(), 1);
        EXPECT_TRUE(out.finish());
        EXPECT_EQ(convertertool::tag32(out.get(), TIFFTAG_IMAGELENGTH), rows);
        return samples(out.get());
    }

    /* A row of four pixels of the exact colours. */
    static Image exactRow() { return row({kRed, kBlack, kGreen, kRed}); }

    /* Four rows of one pixel: black, red, black and green. */
    static Image exactColumn()
    {
        return colours(1, {kBlack, kRed, kBlack, kGreen});
    }
};

/* The index of a pixel is what the histogram holds for its bin. */
TEST_F(TiffmedianInternalsQuant, APixelGetsTheEntryOfItsBin)
{
    tiffmedian_histogram[0][0][0] = 7;
    tiffmedian_histogram[31][0][0] = 250;
    tiffmedian_histogram[0][31][0] = 3;
    tiffmedian_histogram[1][1][1] = 4;
    EXPECT_EQ(indices(tiffmedian_quant,
                      colours(2, {kRed, {7, 7, 7}, kGreen, {8, 15, 12}}), 2),
              (Bytes{250, 7, 3, 4}));
}

TEST_F(TiffmedianInternalsQuant, ExtraSamplesArePassedOver)
{
    useExactColours();
    Image image = exactRow();
    image.samples = 4;
    image.data = {248, 0, 0, 9, 0, 0, 0, 9, 0, 248, 0, 9, 248, 0, 0, 9};
    EXPECT_EQ(indices(tiffmedian_quant, image, 1), (Bytes{1, 0, 2, 1}));
    EXPECT_EQ(indices(tiffmedian_quant_fsdither, image, 1),
              (Bytes{1, 0, 2, 1}));
}

/* The rows before one which cannot be read are written, and the call
 * succeeds; main() reaches this only where an input reads differently the
 * second time.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffmedianInternalsQuant, ARowWhichCannotBeReadEndsTheImage)
{
    useExactColours();
    EXPECT_EQ(indices(tiffmedian_quant, truncated(exactColumn(), 2), 2),
              (Bytes{0, 1}));
}

/*
 * The macro which reads a row for the dithering takes "break" as its failure
 * statement, which leaves the macro and not the loop: the rows go on being
 * written, from what the buffers held.
 *
 * TODO(maintainer): cite the issue number once filed.
 */
TEST_F(TiffmedianInternalsQuant, ARowWhichCannotBeReadDoesNotStopTheDithering)
{
    useExactColours();
    /* Black, red, green, red.  The output of the whole image is, a row
     * behind the input as always, the first row twice and then the second
     * and third. */
    const Image image = colours(1, {kBlack, kRed, kGreen, kRed});
    EXPECT_EQ(indices(tiffmedian_quant_fsdither, image, 4),
              (Bytes{0, 0, 1, 2}));
    /* Where the green row cannot be read the loop goes on: the last row of
     * the output is made from the buffer into which it would have been read,
     * which still holds the first row, black, instead of green. */
    EXPECT_EQ(indices(tiffmedian_quant_fsdither, truncated(image, 2), 4),
              (Bytes{0, 0, 1, 0}));
}

/* A first row which cannot be read writes nothing, and succeeds.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffmedianInternalsQuant, AFirstRowWhichCannotBeReadWritesNothing)
{
    useExactColours();
    const Image image = truncated(exactColumn(), 0);
    for (const Quantize quantize :
         {static_cast<Quantize>(tiffmedian_quant),
          static_cast<Quantize>(tiffmedian_quant_fsdither)})
    {
        MemoryInput in("in.tif", {image});
        describe(image);
        MemoryOutput out;
        outputTags(out.get(), 1);
        run(quantize, in.get(), out.get(), 1);
        EXPECT_EQ(convertertool::tag32(out.get(), TIFFTAG_IMAGELENGTH), 0U);
    }
}

TEST_F(TiffmedianInternalsQuant, ARowWhichCannotBeWrittenFails)
{
    useExactColours();
    for (const Quantize quantize :
         {static_cast<Quantize>(tiffmedian_quant),
          static_cast<Quantize>(tiffmedian_quant_fsdither)})
    {
        const Image image = exactColumn();
        MemoryInput in("in.tif", {image});
        describe(image);
        MemoryOutput out;
        outputTags(out.get(), 1);
        out.memory().failWritesAfter(0);
        run(quantize, in.get(), out.get(), 0);
        EXPECT_FALSE(out.library().errors().empty());
        out.memory().resetFaults();
    }
}

/* With colours which are entries of the map there is no error to spread, and
 * the dithered rows are the input's, one row behind: the first twice and the
 * last not at all.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffmedianInternalsQuant, DitheredRowsAreOneBelowTheInput)
{
    useExactColours();
    EXPECT_EQ(indices(tiffmedian_quant, exactColumn(), 4), (Bytes{0, 1, 0, 2}));
    EXPECT_EQ(indices(tiffmedian_quant_fsdither, exactColumn(), 4),
              (Bytes{0, 0, 1, 0}));
    EXPECT_EQ(indices(tiffmedian_quant_fsdither, exactRow(), 1),
              (Bytes{1, 0, 2, 1}));
}

/* A bin which the image does not have is looked up when the dithering makes
 * it, and kept.  Entries 0 and 8 of green: 7 gets 0 and leaves an error of
 * 7, of which 7 * 7 / 16 = 3 makes the next pixel, 6, into 9 (bin 1,
 * entry 1). */
TEST_F(TiffmedianInternalsQuant, ADitheredColourIsLookedUpOnce)
{
    useColours({kBlack, {0, 8, 0}});
    EXPECT_EQ(indices(tiffmedian_quant_fsdither, greens(3, {7, 6, 8}), 1),
              (Bytes{0, 1, 1}));
    EXPECT_EQ(tiffmedian_histogram[0][0][0], 0U);
    EXPECT_EQ(tiffmedian_histogram[0][1][0], 1U);
    EXPECT_EQ(tiffmedian_histogram[0][2][0], static_cast<uint32_t>(-1));
}

/* The error of red is added to blue on the way to the next pixel, and that of
 * blue to red.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffmedianInternalsQuant, TheErrorsOfRedAndBlueChangePlaces)
{
    useColours({kBlack, {0, 0, 8}});
    EXPECT_EQ(indices(tiffmedian_quant_fsdither,
                      row({{7, 0, 0}, {0, 0, 6}, {0, 0, 8}}), 1),
              (Bytes{0, 1, 1}));
    useColours({kBlack, {8, 0, 0}});
    EXPECT_EQ(indices(tiffmedian_quant_fsdither,
                      row({{0, 0, 7}, {6, 0, 0}, {8, 0, 0}}), 1),
              (Bytes{0, 1, 1}));
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* Skip unless the definitions of tool_allocation_refusal.h are those which
 * the tool calls: a run which works asks for @p size @p expected times.  (On
 * ELF, where they also see the library's own requests, a request of the same
 * size would skip too: expected, not observed.) */
#define SKIP_UNLESS_REFUSABLE(quantize, image, size, expected)                 \
    do                                                                         \
    {                                                                          \
        toolalloc::count(size);                                                \
        indices(quantize, image, (image).length);                              \
        const int requests = toolalloc::counted();                             \
        toolalloc::allowAll();                                                 \
        if (requests != (expected))                                            \
        {                                                                      \
            GTEST_SKIP() << "the allocation cannot be interposed here";        \
        }                                                                      \
    } while (0)

/* Refuse request @p which of those of @p size, expecting @p quantize to
 * fail and to write nothing. */
#define EXPECT_REFUSAL_FAILS(quantize, image, size, which)                     \
    do                                                                         \
    {                                                                          \
        MemoryInput in("in.tif", {image});                                     \
        describe(image);                                                       \
        MemoryOutput out;                                                      \
        outputTags(out.get(), (image).width);                                  \
        tifftest::GlobalDiagnostics diagnostics;                               \
        toolalloc::refuse(size, which);                                        \
        run(quantize, in.get(), out.get(), 0);                                 \
        EXPECT_EQ(toolalloc::counted(), which);                                \
        toolalloc::allowAll();                                                 \
        EXPECT_EQ(convertertool::tag32(out.get(), TIFFTAG_IMAGELENGTH), 0U);   \
    } while (0)

/* The row of the input, of 12 bytes, and that of the output, of 4. */
TEST_F(TiffmedianInternalsQuant, ABufferWhichCannotBeAllocatedFails)
{
    useExactColours();
    const Image image = exactRow();
    for (const tmsize_t size : {tmsize_t{12}, tmsize_t{4}})
    {
        SCOPED_TRACE(size);
        SKIP_UNLESS_REFUSABLE(tiffmedian_quant, image, size, 1);
        EXPECT_REFUSAL_FAILS(tiffmedian_quant, image, size, 1);
    }
}

/* For the dithering, the row of the input and the two rows of errors have 12
 * elements each, and the row of the output 4. */
TEST_F(TiffmedianInternalsQuant, ADitherBufferWhichCannotBeAllocatedFails)
{
    useExactColours();
    const Image image = exactRow();
    SKIP_UNLESS_REFUSABLE(tiffmedian_quant_fsdither, image, 12, 3);
    for (int which = 1; which <= 3; which++)
    {
        SCOPED_TRACE(which);
        /* the later requests are still made, and freed */
        MemoryInput in("in.tif", {image});
        describe(image);
        MemoryOutput out;
        outputTags(out.get(), 4);
        tifftest::GlobalDiagnostics diagnostics;
        toolalloc::refuse(12, which);
        run(tiffmedian_quant_fsdither, in.get(), out.get(), 0);
        toolalloc::allowAll();
        EXPECT_EQ(convertertool::tag32(out.get(), TIFFTAG_IMAGELENGTH), 0U);
    }
    SKIP_UNLESS_REFUSABLE(tiffmedian_quant_fsdither, image, 4, 1);
    EXPECT_REFUSAL_FAILS(tiffmedian_quant_fsdither, image, 4, 1);
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

} // namespace
