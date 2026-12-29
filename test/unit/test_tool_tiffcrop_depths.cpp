/*
 * Black-box tests of the sample data of the pieces which tiffcrop cuts out of
 * an image: for each depth, with 1, 3 and 4 samples a pixel, composites of
 * regions (-z) stacked and side by side, regions written as images of their
 * own (-e divided), and sections (-S).  Among the pieces are ones which start
 * on a byte boundary and ones which start within a byte.  The expected images
 * are cut from the input with tool_samples.h.
 *
 * The input is in strips with its samples together, or in tiles with separate
 * planes, and the output in the same form.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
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
using tiffcroptool::imagesOf;
using tiffcroptool::joined;
using tiffcroptool::layoutOf;
using tiffcroptool::optionsFor;
using toolsamples::ByteOrder;
using toolsamples::crop;
using toolsamples::Raster;

namespace
{

/* The section of @p image, @p width by @p length pixels from column @p left
 * and row @p top, as tiffcrop copies it when it starts within a byte and ends
 * on one: each row is written one byte further on than the one before it, and
 * the byte so left after a row is the next 8 bits of the source.  @p width
 * pixels must fill whole bytes.
 *
 * This is a model of the wrong behaviour observed, and follows the way the
 * tool copies: it is not independent evidence of what the output should be.
 * The crop of the image is that. */
Raster slipped(const Raster &image, uint32_t left, uint32_t top, uint32_t width,
               uint32_t length)
{
    toolsamples::Bytes source = toolsamples::pack(image, ByteOrder::little);
    const size_t stride =
        toolsamples::rowBytes(image.width, image.samples, image.bits);
    const size_t row = toolsamples::rowBytes(width, image.samples, image.bits);
    const size_t first = size_t{left} * image.samples * image.bits;
    const unsigned shift = static_cast<unsigned>(first % 8);
    toolsamples::Bytes padded(source.size() + 2);
    std::copy(source.begin(), source.end(), padded.begin());

    toolsamples::Bytes stream(length * (row + 1));
    for (size_t y = 0; y < length; y++)
    {
        const size_t start = (top + y) * stride + first / 8;
        for (size_t j = 0; j <= row; j++)
        {
            const unsigned two =
                (unsigned{padded[start + j]} << 8) | padded[start + j + 1];
            stream[y * (row + 1) + j] =
                static_cast<uint8_t>(two >> (8 - shift));
        }
    }
    return toolsamples::unpack(
        toolsamples::Bytes(stream.begin(),
                           stream.begin() +
                               static_cast<std::ptrdiff_t>(length * row)),
        width, length, image.samples, image.bits, ByteOrder::little);
}

class TiffcropDepths : public testing::TestWithParam<Depth>
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");

    /* The images which @p options make of @p image are @p expected, from
     * strips to strips and from separate tiles to separate tiles. */
    void cuts(const Raster &image, const std::vector<std::string> &options,
              const std::vector<Raster> &expected)
    {
        /* Planes which tiffcrop reads wrongly are kept together; see
         * TiffcropLayouts. */
        const uint16_t tilePlanes =
            tiffcroptool::readsPlanesWrong(GetParam(), true)
                ? PLANARCONFIG_CONTIG
                : PLANARCONFIG_SEPARATE;
        for (const Form &form :
             {Form{false, PLANARCONFIG_CONTIG}, Form{true, tilePlanes}})
        {
            for (const ByteOrder order : tiffcroptool::ordersFor(image.bits))
            {
                SCOPED_TRACE(options.back() + ", " + formName(form) +
                             (order == ByteOrder::big ? ", big-endian" : ""));
                /* -S needs a resolution. */
                const std::string in = files.image(
                    image, tiffcropinputs::resolved(layoutOf(form, order)));
                EXPECT_EQ(converted(joined(optionsFor(form), options), in, out),
                          "");
                EXPECT_EQ(formOf(out), formName(form));
                EXPECT_EQ(imagesOf(out), expected);
            }
        }
    }

    Raster source() const
    {
        return noise(35, 19, GetParam().samples, GetParam().bits);
    }
};

/* Two regions of one width, the first from column 3 and the second from
 * column 8, one above the other. */
TEST_P(TiffcropDepths, StacksRegions)
{
    const Raster image = source();
    cuts(image, {"-z", "4,2,16,8:9,9,21,12"},
         {toolsamples::oneAboveAnother(
             {crop(image, 3, 1, 13, 7), crop(image, 8, 8, 13, 4)})});
}

/* Three regions of one length, 5, 9 and 3 pixels wide: the bits of a region
 * which do not fill a byte are carried into the next. */
TEST_P(TiffcropDepths, SplicesRegions)
{
    const Raster image = source();
    cuts(image, {"-E", "left", "-z", "4,2,8,9:9,2,17,9:1,2,3,9"},
         {toolsamples::sideBySide({crop(image, 3, 1, 5, 8),
                                   crop(image, 8, 1, 9, 8),
                                   crop(image, 0, 1, 3, 8)})});
}

TEST_P(TiffcropDepths, DividesRegions)
{
    const Raster image = source();
    cuts(image, {"-e", "divided", "-z", "4,2,16,8:9,9,21,15"},
         {crop(image, 3, 1, 13, 7), crop(image, 8, 8, 13, 7)});
}

/* Four sections across, 9 pixels wide and the last 8, and two down. */
TEST_P(TiffcropDepths, CutsSections)
{
    const Raster image = source();
    std::vector<Raster> sections(8);
    for (size_t i = 0; i < sections.size(); i++)
    {
        const auto left = static_cast<uint32_t>(i % 4 * 9);
        const auto top = static_cast<uint32_t>(i / 4 * 10);
        sections[i] = crop(image, left, top, (std::min)(9U, 35 - left),
                           (std::min)(10U, 19 - top));
        /* The last column starts at column 27, within a byte where a pixel
         * has a number of bits which is no multiple of 8, and is 8 pixels
         * wide, so it ends on one.  Its rows are then not where they belong.
         * See issue #1324. */
        if (i % 4 == 3 && image.samples * image.bits % 8 != 0)
        {
            const Raster wanted = sections[i];
            sections[i] = slipped(image, left, top, 8, wanted.length);
            EXPECT_NE(sections[i], wanted);
        }
    }
    cuts(image, {"-S", "4:2"}, sections);
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropDepths,
                         testing::ValuesIn(tiffcroptool::allDepths()),
                         tiffcroptool::depthName);

} // namespace
