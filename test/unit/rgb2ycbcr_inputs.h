/*
 * The inputs of the tests of rgb2ycbcr and the documented conversion worked
 * out independently of the tool, shared by the child-process tests
 * (tool_rgb2ycbcr.h) and the in-process tests (rgb2ycbcr_internals.h).
 */
#ifndef TIFF_TEST_RGB2YCBCR_INPUTS_H
#define TIFF_TEST_RGB2YCBCR_INPUTS_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

#include "tool_converter_inputs.h"

namespace rgb2ycbcrtool
{

using namespace convertertool;

/* The ReferenceBlackWhite values which the tool uses without and with -z. */
struct Levels
{
    double yBlack;
    double yWhite;
    double cbBlack;
    double cbWhite;
    double crBlack;
    double crWhite;
};

constexpr Levels kFullRange = {0, 255, 128, 255, 128, 255};
constexpr Levels kHeadroom = {16, 235, 128, 240, 128, 240};

/* The code of the value @p value, scaled from a range of @p range to the
 * black and white levels, rounded and limited to 255.  The inputs of the
 * tests stay away from the points where the tool's single precision could
 * round differently; a value which does not is reported. */
inline uint8_t code(double value, double black, double white, int range)
{
    const double scaled = value * (white - black) / range + black + 0.5;
    if (scaled < 255.5 && std::abs(scaled - std::round(scaled)) < 1e-3)
    {
        ADD_FAILURE() << "the input value " << value << " is on a boundary";
    }
    return static_cast<uint8_t>(std::min(255.0, std::floor(scaled)));
}

/* How the RGB samples are sampled and laid out in strips. */
struct Sampling
{
    uint32_t horizontal = 2;
    uint32_t vertical = 2;
    /* Rows to a strip; at least the height for a single strip. */
    uint32_t rowsPerStrip = 0xFFFFFFFFU;
};

/*
 * The packed YCbCr data of the interleaved samples @p rgb of an image of
 * @p width by @p height, one strip after another, by the CCIR Rec 601-1
 * arithmetic: Y = 0.299 R + 0.587 G + 0.114 B, Cb = (B - Y) / 1.772 and
 * Cr = (R - Y) / 1.402.  A strip is a row of clumps after another; a clump
 * is its luminance samples, row by row, then one Cb and one Cr, the means of
 * those of the pixels of the clump.  A luminance sample which has no pixel
 * is the code of black.
 */
inline Bytes convert(const Bytes &rgb, uint32_t width, uint32_t height,
                     const Sampling &sampling,
                     const Levels &levels = kFullRange)
{
    const uint32_t hs = sampling.horizontal;
    const uint32_t vs = sampling.vertical;
    const uint32_t stripRows = std::min(sampling.rowsPerStrip, height);
    const size_t across = (width + hs - 1) / hs;
    const size_t clump = size_t{hs} * vs + 2;
    size_t clumpRows = 0;
    for (uint32_t top = 0; top < height; top += stripRows)
    {
        clumpRows += (std::min(stripRows, height - top) + vs - 1) / vs;
    }
    Bytes out(clumpRows * across * clump);
    const uint8_t black = code(0, levels.yBlack, levels.yWhite, 255);
    size_t at = 0;
    for (uint32_t top = 0; top < height; top += stripRows)
    {
        const uint32_t rows = std::min(stripRows, height - top);
        for (uint32_t first = 0; first < rows; first += vs)
        {
            for (uint32_t left = 0; left < width; left += hs)
            {
                const uint32_t ch = std::min(vs, rows - first);
                const uint32_t cw = std::min(hs, width - left);
                double cb = 0;
                double cr = 0;
                for (uint32_t k = 0; k < vs; k++)
                {
                    for (uint32_t j = 0; j < hs; j++)
                    {
                        if (k >= ch || j >= cw)
                        {
                            out[at++] = black;
                            continue;
                        }
                        const size_t pixel =
                            (size_t{top + first + k} * width + left + j) * 3;
                        const double red = rgb[pixel];
                        const double green = rgb[pixel + 1];
                        const double blue = rgb[pixel + 2];
                        const double y =
                            0.299 * red + 0.587 * green + 0.114 * blue;
                        cb += (blue - y) / 1.772;
                        cr += (red - y) / 1.402;
                        out[at++] = code(y, levels.yBlack, levels.yWhite, 255);
                    }
                }
                const double pixels = static_cast<double>(ch) * cw;
                out[at++] =
                    code(cb / pixels, levels.cbBlack, levels.cbWhite, 127);
                out[at++] =
                    code(cr / pixels, levels.crBlack, levels.crWhite, 127);
            }
        }
    }
    return out;
}

/* The interleaved RGB samples of a test image of @p width by @p height. */
inline Bytes pattern(uint32_t width, uint32_t height)
{
    Bytes rgb(size_t{width} * height * 3);
    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            const size_t at = (size_t{y} * width + x) * 3;
            rgb[at] = static_cast<uint8_t>((x * 37 + y * 51 + 86) % 256);
            rgb[at + 1] = static_cast<uint8_t>((x * 69 + y * 79 + 182) % 256);
            rgb[at + 2] = static_cast<uint8_t>((x * 65 + y * 115 + 251) % 256);
        }
    }
    return rgb;
}

} // namespace rgb2ycbcrtool

#endif /* TIFF_TEST_RGB2YCBCR_INPUTS_H */
