/*
 * The inputs of the tests of thumbnail and what its documentation says it
 * makes of them, worked out independently of the tool: the box filter and
 * the contrast curves.  The child-process tests include it through
 * tool_thumbnail.h; in-process tests can include it too.
 */
#ifndef TIFF_TEST_THUMBNAIL_INPUTS_H
#define TIFF_TEST_THUMBNAIL_INPUTS_H

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "tool_converter_inputs.h"

namespace thumbnailtool
{

using namespace convertertool;

/* One value, 0 or 1, for each pixel of a bilevel image, row by row. */
using Pixels = std::vector<uint32_t>;

/* A pattern without the period of a byte or of a small window. */
inline Pixels scatter(uint32_t width, uint32_t height)
{
    Pixels pixels(size_t{width} * height);
    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            pixels[size_t{y} * width + x] =
                (x * 7 + y * 3 + x * x / 5 + y * x / 3) % 5 < 2 ? 1 : 0;
        }
    }
    return pixels;
}

/* A bilevel image of @p pixels in one strip, min-is-white (1 is black) unless
 * @p photometric says otherwise. */
inline Image bilevel(uint32_t width, uint32_t height, const Pixels &pixels,
                     uint16_t photometric = PHOTOMETRIC_MINISWHITE)
{
    return greyImage(width, height, packSamples(pixels, width, 1), photometric,
                     1);
}

/* The contrast curves, by the names which -c takes. */
enum class Curve
{
    linear,
    exp50,
    exp60,
    exp70,
    exp80,
    exp90,
    exp
};

/*
 * The grey which the min-is-white thumbnail holds for a window of which the
 * fraction @p level / 255 of the pixels is set, in an image whose set pixels
 * are black (@p minIsWhite) or white.  A curve gives a value from 1 to 0 to
 * each of 256 positions, the first being 1: linear falls evenly, and an
 * exponential curve is 1 - exp(position / 255) / e over its first P percent
 * of positions and 0 over the rest.  A min-is-white image reads the curve from
 * its far end.  The arithmetic is in single precision, and the result is
 * truncated.
 */
inline uint8_t shade(Curve curve, bool minIsWhite, uint32_t level)
{
    const uint32_t position = minIsWhite ? 255 - level : level;
    float value = 1.0F;
    if (position != 0 && curve == Curve::linear)
    {
        value = 1 - static_cast<float>(position) / 255;
    }
    else if (position != 0)
    {
        const uint32_t percent =
            curve == Curve::exp
                ? 100
                : 50 + 10 * (static_cast<uint32_t>(curve) -
                             static_cast<uint32_t>(Curve::exp50));
        value = position < percent * 256 / 100
                    ? static_cast<float>(1 - std::exp(position / 255.0) /
                                                 2.7182818284590452354)
                    : 0.0F;
    }
    const float grey = 255 * value;
    return static_cast<uint8_t>(grey);
}

/*
 * The thumbnail of @p width by @p height of the image @p pixels.  Each pixel
 * of the thumbnail covers a window of the image: the columns from
 * floor(x * W / width) to before floor((x + 1) * W / width), and the rows
 * likewise, a window of no columns or rows having one.  A window of more than
 * 256 rows has only its first 256 sampled.  The level of a window is the
 * truncated 255 * set pixels / pixels.
 */
inline Bytes thumbnailOf(const Pixels &pixels, uint32_t imageWidth,
                         uint32_t imageHeight, uint32_t width, uint32_t height,
                         Curve curve = Curve::linear, bool minIsWhite = true)
{
    Bytes out(size_t{width} * height);
    for (uint64_t y = 0; y < height; y++)
    {
        const uint64_t top = y * imageHeight / height;
        const uint64_t rows = std::min<uint64_t>(
            256, std::max<uint64_t>(1, (y + 1) * imageHeight / height - top));
        for (uint64_t x = 0; x < width; x++)
        {
            const uint64_t left = x * imageWidth / width;
            const uint64_t columns =
                std::max<uint64_t>(1, (x + 1) * imageWidth / width - left);
            uint64_t set = 0;
            for (uint64_t r = top; r < top + rows; r++)
            {
                for (uint64_t c = left; c < left + columns; c++)
                {
                    set += pixels[r * imageWidth + c];
                }
            }
            out[y * width + x] =
                shade(curve, minIsWhite,
                      static_cast<uint32_t>(255 * set / (rows * columns)));
        }
    }
    return out;
}

/* The tags of copyableTags() which thumbnail lists in its table. */
inline const std::vector<std::string> &copiedTags()
{
    static const std::vector<std::string> names = {"SubfileType",
                                                   "Threshholding",
                                                   "DocumentName",
                                                   "ImageDescription",
                                                   "Make",
                                                   "Model",
                                                   "Orientation",
                                                   "MinSampleValue",
                                                   "MaxSampleValue",
                                                   "XResolution",
                                                   "YResolution",
                                                   "PageName",
                                                   "XPosition",
                                                   "YPosition",
                                                   "ResolutionUnit",
                                                   "PageNumber",
                                                   "Software",
                                                   "DateTime",
                                                   "Artist",
                                                   "HostComputer",
                                                   "WhitePoint",
                                                   "PrimaryChromaticities",
                                                   "HalftoneHints",
                                                   "InkSet",
                                                   "DotRange",
                                                   "TargetPrinter",
                                                   "SampleFormat",
                                                   "YCbCrCoefficients",
                                                   "YCbCrSubsampling",
                                                   "YCbCrPositioning",
                                                   "ReferenceBlackWhite",
                                                   "ExtraSamples"};
    return names;
}

} // namespace thumbnailtool

/* The curves and the box filter are worked out in float.  Where float
 * expressions are evaluated in a wider type (FLT_EVAL_METHOD other than 0, as
 * with the x87 instructions of 32-bit x86), the tool's greys can differ by one
 * level from those which the tests work out, by how the compiler has kept each
 * value.  The tests which compare greys are left out there. */
#if FLT_EVAL_METHOD != 0
#define SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER()                                  \
    GTEST_SKIP() << "float expressions are evaluated in a wider type"
#else
#define SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER() (void)0
#endif

#endif /* TIFF_TEST_THUMBNAIL_INPUTS_H */
