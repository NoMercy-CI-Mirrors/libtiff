/*
 * Helpers shared by the files of the tests of the tiffmedian command-line tool
 * (test_tool_tiffmedian_*.cpp): the files of a test, the check of the
 * palette which the output holds and the usage text.  The inputs are those of
 * tiffmedian_inputs.h, and the outputs are read with
 * tool_converter_outputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFFMEDIAN_H
#define TIFF_TEST_TOOL_TIFFMEDIAN_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tiffmedian_inputs.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace tiffmediantool
{

using tifftest::ToolResult;

using namespace convertertool;

/* The files of one test of tiffmedian. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("tiffmedian") {}
};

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
