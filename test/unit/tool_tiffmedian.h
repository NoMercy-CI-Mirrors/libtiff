/*
 * Helpers shared by the files of the tests of the tiffmedian command-line tool
 * (test_tool_tiffmedian_*.cpp): the files of a test, images written as lists
 * of colours, the palette which the output should hold and the usage text.
 * The inputs are those of tool_converter_inputs.h, and the outputs are read
 * with tool_converter_outputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFFMEDIAN_H
#define TIFF_TEST_TOOL_TIFFMEDIAN_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace tiffmediantool
{

using tifftest::ToolResult;

using namespace convertertool;

/* Red, green and blue. */
using Rgb = std::array<uint8_t, 3>;

/* The files of one test of tiffmedian. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("tiffmedian") {}
};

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

/* The file @p path holds the colour map palette(@p entries). */
inline testing::AssertionResult hasPalette(const std::string &path,
                                           const std::vector<Rgb> &entries)
{
    const Output output(path);
    const ColourMap got = colourMap(output.tif);
    const ColourMap want = palette(entries);
    if (got.red.size() != 256)
    {
        return testing::AssertionFailure() << path << " has no colour map";
    }
    for (size_t i = 0; i < 256; i++)
    {
        if (got.red[i] != want.red[i] || got.green[i] != want.green[i] ||
            got.blue[i] != want.blue[i])
        {
            return testing::AssertionFailure()
                   << "entry " << i << " is (" << got.red[i] / 257 << ", "
                   << got.green[i] / 257 << ", " << got.blue[i] / 257
                   << ") times 257, not (" << want.red[i] / 257 << ", "
                   << want.green[i] / 257 << ", " << want.blue[i] / 257 << ")";
        }
    }
    return testing::AssertionSuccess();
}

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text = std::string(TIFFGetVersion()) +
                       "\n\n"
                       "Apply the median cut algorithm to an RGB TIFF file\n\n"
                       "usage: tiffmedian [options] input.tif output.tif\n"
                       "where options are:\n"
                       " -r #  make each strip have no more than # rows\n"
                       " -C #  create a colormap with # entries\n"
                       " -f    use Floyd-Steinberg dithering\n"
                       "\n";
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
    if (lzw)
    {
        text += " -c lzw[:opts] compress output with Lempel-Ziv & Welch "
                "encoding\n"
                "    #  set predictor value\n"
                "    For example, -c lzw:2 to get LZW-encoded data with "
                "horizontal differencing\n";
    }
    if (zip)
    {
        text += " -c zip[:opts] compress output with deflate encoding\n"
                "    #  set predictor value\n";
    }
    if (packbits)
    {
        text += " -c packbits   compress output with packbits encoding\n";
    }
    if (lzw || zip || packbits)
    {
        text += " -c none       use no compression algorithm on output\n";
    }
    text += '\n';
    return text;
}

} // namespace tiffmediantool

#endif /* TIFF_TEST_TOOL_TIFFMEDIAN_H */
