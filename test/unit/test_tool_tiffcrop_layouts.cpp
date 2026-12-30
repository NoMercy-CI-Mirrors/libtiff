/*
 * Black-box tests of the sample data which tiffcrop reads and writes: for each
 * depth, with 1, 3 and 4 samples a pixel, a whole image in a file of either
 * byte order, in strips or tiles with its samples together or in separate
 * planes, is written in each of these forms.  The samples of the output are
 * those of the input, read back with tool_samples.h.
 *
 * Each form of input is written in strips with the samples together, and an
 * input of that form in each form of output: the readers hand one buffer of
 * samples together to the writers, whatever the form of either file.
 */

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::noise;
using tiffcroptool::converted;
using tiffcroptool::Depth;
using tiffcroptool::Files;
using tiffcroptool::Form;
using tiffcroptool::formName;
using tiffcroptool::formOf;
using tiffcroptool::layoutOf;
using tiffcroptool::optionsFor;
using tiffcroptool::rasterOf;
using toolsamples::ByteOrder;
using toolsamples::Raster;

namespace
{

const Form kForms[] = {{false, PLANARCONFIG_CONTIG},
                       {false, PLANARCONFIG_SEPARATE},
                       {true, PLANARCONFIG_CONTIG},
                       {true, PLANARCONFIG_SEPARATE}};

class TiffcropLayouts : public testing::TestWithParam<Depth>
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");

    /* Write @p image in the form @p from and convert it to the form @p to.
     * The planes which tiffcrop garbles are not read here: at this width that
     * shifts by more than a type has bits (TiffcropPlanes below). */
    void copies(const Raster &image, ByteOrder order, const Form &from,
                const Form &to)
    {
        const Depth depth = GetParam();
        const bool joinsPlanes = from.planar == PLANARCONFIG_SEPARATE;
        if (joinsPlanes && tiffcroptool::garblesPlanes(depth, from.tiled))
        {
            return;
        }
        SCOPED_TRACE(formName(from) + " to " + formName(to) +
                     (order == ByteOrder::big ? ", big-endian" : ""));
        const std::string in = files.image(image, layoutOf(from, order));
        EXPECT_EQ(converted(optionsFor(to), in, out), "");
        EXPECT_EQ(formOf(out), formName(to));
        if (joinsPlanes && depth.bits == 7 && depth.samples == 4)
        {
            /* The 140 samples of a row, and the 12 of the last tile across,
             * end with more than 8 bits at hand.
             * See issue #1324. */
            EXPECT_EQ(rasterOf(out), tiffcroptool::lastByteLost(image));
        }
        else
        {
            EXPECT_EQ(rasterOf(out), image);
        }
    }
};

/* 35 by 19 pixels make two whole tiles and part of a third across, one whole
 * tile and part of a second down, and three whole strips and a part. */
TEST_P(TiffcropLayouts, KeepsEverySample)
{
    const Depth depth = GetParam();
    const Raster image = noise(35, 19, depth.samples, depth.bits);
    for (const ByteOrder order : {ByteOrder::little, ByteOrder::big})
    {
        for (const Form &form : kForms)
        {
            copies(image, order, form, kForms[0]);
        }
        for (size_t i = 1; i < std::size(kForms); i++)
        {
            copies(image, order, kForms[0], kForms[i]);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropLayouts,
                         testing::ValuesIn(tiffcroptool::allDepths()),
                         tiffcroptool::depthName);

/* What tiffcrop writes for a row of samples, all their bits set, read from one
 * separate plane in strips or in tiles of 16 pixels, at widths at which it
 * shifts nothing further than C defines. */
struct Garbled
{
    uint16_t bits;
    uint32_t width;
    bool tiled;
    const char *observed;
};

/* Each string is output observed from the tool, not a reference: nothing
 * defines what is garbled.  They are kept so that any change of it is seen.
 * A row of one plane is the same stream of bits as a row of the image, so the
 * output of a correct tool is the input's packed row. */
const Garbled kGarbled[] = {
    /* Observed from the tool. */
    {9, 20, false, "ffffffffffffffffffff7f3f1f0f070301000000000000"},
    /* Observed from the tool. */
    {9, 20, true, "ffffffffffffffffffff7f3f1f0f07030000ffffffff00"},
    /* Observed from the tool. */
    {12, 7, false, "ffffffff0f000000000000"},
    /* Observed from the tool. */
    {12, 7, true, "ffffffff0f000000000000"},
    /* Observed from the tool. */
    {17, 20, false,
     "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
     "7fff3fff1fff00"}};

std::string hex(const toolsamples::Bytes &bytes)
{
    static const char digits[] = "0123456789abcdef";
    std::string text(bytes.size() * 2, '0');
    for (size_t i = 0; i < bytes.size(); i++)
    {
        text[2 * i] = digits[bytes[i] >> 4];
        text[2 * i + 1] = digits[bytes[i] & 0x0FU];
    }
    return text;
}

/* See issue #1324. */
TEST(TiffcropPlanes, OneSampleOfSomeDepthsIsGarbled)
{
    for (const Garbled &want : kGarbled)
    {
        Files files;
        const std::string out = files.other("out.tif");
        Raster image = toolsamples::blank(want.width, 1, 1, want.bits);
        for (uint32_t &value : image.values)
        {
            value = toolsamples::maxValue(want.bits);
        }
        const Form from = kForms[want.tiled ? 3 : 1];
        SCOPED_TRACE(std::to_string(want.bits) + " bits, " + formName(from));
        /* What is observed is not what a correct tool writes. */
        EXPECT_NE(hex(toolsamples::pack(image, ByteOrder::little)),
                  want.observed);
        const std::string in =
            files.image(image, layoutOf(from, ByteOrder::little));
        EXPECT_EQ(converted(optionsFor(kForms[0]), in, out), "");
        EXPECT_EQ(hex(toolsamples::pack(rasterOf(out), ByteOrder::little)),
                  want.observed);
    }
}

/* Convert an image of 35 by 19 pixels of one sample of @p bits bits from a
 * separate plane in strips, or in tiles, and require the image which was
 * read: what a fixed tool must write. */
void readsAWidePlane(uint16_t bits, bool tiled)
{
    Files files;
    const std::string out = files.other("out.tif");
    const Raster image = noise(35, 19, 1, bits);
    const std::string in =
        files.image(image, layoutOf(kForms[tiled ? 3 : 1], ByteOrder::little));
    EXPECT_EQ(converted(optionsFor(kForms[0]), in, out), "");
    EXPECT_EQ(rasterOf(out), image);
}

/* The places at which CI's sanitizer build stops the tool when it joins a
 * plane, one test for each.  Each is disabled: the shifts are undefined, and
 * a build without the checks writes samples which are not those read.  Each
 * asserts the correct image, so fails until the tool is fixed.
 *
 *   tiffcrop -s -p contig in.tif out.tif
 *
 * 7 bits, strips.  tools/tiffcrop/combine.c,
 * tiffcrop_combineSeparateSamples8bits(): runtime error: unsigned integer
 * overflow: 1 - 7 cannot be represented in type 'uint32_t' (the count of a
 * shift).
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST(TiffcropPlanes, DISABLED_SevenBitsInStrips) { readsAWidePlane(7, false); }

/* 9 bits (also 12), strips.  tools/tiffcrop/combine.c,
 * tiffcrop_combineSeparateSamples16bits(): runtime error: shift exponent 32
 * is too large for 32-bit type 'int'.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST(TiffcropPlanes, DISABLED_NineBitsInStrips) { readsAWidePlane(9, false); }

/* 17 bits, strips.  tools/tiffcrop/combine.c,
 * tiffcrop_combineSeparateSamples24bits(): runtime error: shift exponent 32
 * is too large for 32-bit type 'uint32_t'.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST(TiffcropPlanes, DISABLED_SeventeenBitsInStrips)
{
    readsAWidePlane(17, false);
}

/* 7 bits, tiles.  tools/tiffcrop/combine.c,
 * tiffcrop_combineSeparateTileSamples8bits(): runtime error: unsigned
 * integer overflow: 1 - 7 cannot be represented in type 'uint32_t'.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST(TiffcropPlanes, DISABLED_SevenBitsInTiles) { readsAWidePlane(7, true); }

/* 12 bits, tiles.  tools/tiffcrop/combine.c,
 * tiffcrop_combineSeparateTileSamples16bits(): runtime error: shift exponent
 * 32 is too large for 32-bit type 'int'.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST(TiffcropPlanes, DISABLED_TwelveBitsInTiles) { readsAWidePlane(12, true); }

} // namespace
