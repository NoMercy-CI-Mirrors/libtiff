/*
 * The inputs of the tests of tiffmedian, images written as lists of colours,
 * and the colour map which the tool makes of a list of colours.  The
 * child-process tests include it through tool_tiffmedian.h; the in-process
 * tests include it too.
 */
#ifndef TIFF_TEST_TIFFMEDIAN_INPUTS_H
#define TIFF_TEST_TIFFMEDIAN_INPUTS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "tool_converter_inputs.h"

namespace tiffmediantool
{

using namespace convertertool;

/* Red, green and blue. */
using Rgb = std::array<uint8_t, 3>;

/* The contiguous samples of @p pixels. */
inline Bytes interleaved(const std::vector<Rgb> &pixels)
{
    Bytes bytes(pixels.size() * 3);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        for (size_t s = 0; s < 3; s++)
        {
            bytes[3 * i + s] = pixels[i][s];
        }
    }
    return bytes;
}

/* An RGB image of @p width columns holding @p pixels, row by row. */
inline Image colours(uint32_t width, const std::vector<Rgb> &pixels)
{
    return rgbImage(width, static_cast<uint32_t>(pixels.size() / width),
                    interleaved(pixels));
}

/* An image of one row holding @p pixels. */
inline Image row(const std::vector<Rgb> &pixels)
{
    return colours(static_cast<uint32_t>(pixels.size()), pixels);
}

/* An image of @p width columns of greens: every pixel has no red and no
 * blue. */
inline Image greens(uint32_t width, const std::vector<uint8_t> &values)
{
    std::vector<Rgb> pixels(values.size());
    for (size_t i = 0; i < values.size(); i++)
    {
        pixels[i] = {0, values[i], 0};
    }
    return colours(width, pixels);
}

/* The colour map of 256 entries whose first are @p entries, the rest black:
 * an 8-bit value v is the 16-bit value v * 65535 / 255, which is v * 257. */
inline ColourMap palette(const std::vector<Rgb> &entries)
{
    ColourMap map{std::vector<uint32_t>(256), std::vector<uint32_t>(256),
                  std::vector<uint32_t>(256)};
    for (size_t i = 0; i < entries.size(); i++)
    {
        map.red[i] = entries[i][0] * 257U;
        map.green[i] = entries[i][1] * 257U;
        map.blue[i] = entries[i][2] * 257U;
    }
    return map;
}

} // namespace tiffmediantool

#endif /* TIFF_TEST_TIFFMEDIAN_INPUTS_H */
