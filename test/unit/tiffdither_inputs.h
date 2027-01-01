/*
 * The inputs of the tests of tiffdither and the reading of the bits which it
 * writes, shared by the child-process tests (tool_tiffdither.h) and the
 * in-process tests (tiffdither_internals.h).
 */
#ifndef TIFF_TEST_TIFFDITHER_INPUTS_H
#define TIFF_TEST_TIFFDITHER_INPUTS_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "tiffio.h"
#include "tool_converter_inputs.h"
#include "tool_converter_readback.h"

namespace tiffdithertool
{

using namespace convertertool;

/* A grey image of @p width samples a row, of 8 bits, with the samples of
 * @p data row by row. */
inline Image grey(uint32_t width, const Bytes &data)
{
    return greyImage(width, static_cast<uint32_t>(data.size() / width), data);
}

/* A grey gradient of 8 samples from 0 to 255 in one row. */
inline Image gradient()
{
    return grey(8, {0, 36, 73, 109, 146, 182, 219, 255});
}

/* The bits of gradient() after dithering at the default threshold; the
 * derivation is at TiffditherDither.DefaultThresholdOnAGradient. */
inline const char *const kGradientBits = "00010111";

/* The rows of the current directory of the bilevel image @p tif, one string
 * of '0' and '1' a row; the padding bits are left out.  Empty when a row
 * cannot be read. */
inline std::vector<std::string> bitRows(TIFF *tif)
{
    const Bytes packed = scanlines(tif);
    if (packed.empty())
    {
        return {};
    }
    const uint32_t width = convertertool::tag32(tif, TIFFTAG_IMAGEWIDTH);
    const auto rowSize = static_cast<size_t>(TIFFScanlineSize(tif));
    std::vector<std::string> rows(packed.size() / rowSize);
    for (size_t y = 0; y < rows.size(); y++)
    {
        std::string bits(width, '0');
        for (size_t x = 0; x < width; x++)
        {
            if (packed[y * rowSize + x / 8] & (0x80U >> (x % 8)))
            {
                bits[x] = '1';
            }
        }
        rows[y] = bits;
    }
    return rows;
}

} // namespace tiffdithertool

#endif /* TIFF_TEST_TIFFDITHER_INPUTS_H */
