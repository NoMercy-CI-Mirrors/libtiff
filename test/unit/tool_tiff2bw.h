/*
 * Helpers shared by the files of the black-box tests of the tiff2bw
 * command-line tool (test_tool_tiff2bw_*.cpp).  The inputs which they
 * convert are built by tool_converter_inputs.h, and the outputs are read
 * with tool_converter_outputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFF2BW_H
#define TIFF_TEST_TOOL_TIFF2BW_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace tiff2bwtool
{

using tifftest::ToolResult;

using tifftest::writeBytes;

using namespace convertertool;

/* The default weights, as percentages. */
struct Weights
{
    uint32_t red = 30;
    uint32_t green = 59;
    uint32_t blue = 11;
};

/* The tool's documented arithmetic: each percentage x is the weight
 * (x * 256 + 50) / 100 and a grey sample is the weighted sum / 256. */
inline uint8_t grey(uint32_t r, uint32_t g, uint32_t b, const Weights &w = {})
{
    const auto fixed = [](uint32_t percent)
    { return (percent * 256 + 50) / 100; };
    return static_cast<uint8_t>(
        (fixed(w.red) * r + fixed(w.green) * g + fixed(w.blue) * b) >> 8);
}

/* The grey samples of the interleaved RGB samples @p rgb. */
inline Bytes greys(const Bytes &rgb, const Weights &w = {})
{
    Bytes out(rgb.size() / 3);
    for (size_t i = 0; i < out.size(); i++)
    {
        out[i] = grey(rgb[3 * i], rgb[3 * i + 1], rgb[3 * i + 2], w);
    }
    return out;
}

/* Eight pixels, 4 by 2: the three primaries, white, black and three
 * mixtures. */
inline Bytes eightPixels()
{
    return {255, 0, 0, 0,  255, 0,  0,  0,  255, 255, 255, 255,
            0,   0, 0, 10, 200, 30, 99, 98, 97,  1,   2,   3};
}

/* The input and output files of one test, removed when it ends.  Their
 * names depend only on the test, so a test has one of these at a time. */
class Files
{
  public:
    Files() : in(names_.name("in.tif")), out(names_.name("out.tif")) {}

    /* Write @p images to in. */
    void write(const std::vector<Image> &images) const
    {
        writeBytes(in, fileBytes(images));
    }

    /* Run tiff2bw with @p options from in to out. */
    ToolResult run(const std::vector<std::string> &options = {}) const
    {
        std::vector<std::string> args(options.size() + 2);
        std::copy(options.begin(), options.end(), args.begin());
        args[options.size()] = in;
        args[options.size() + 1] = out;
        return tifftest::runTool("tiff2bw", args);
    }

    /* Write @p image and run tiff2bw on it. */
    ToolResult convert(const Image &image,
                       const std::vector<std::string> &options = {}) const
    {
        write({image});
        return run(options);
    }

  private:
    tifftest::ScratchNames names_{"tool_tiff2bw_"};

  public:
    const std::string in;
    const std::string out;
};

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text = std::string(TIFFGetVersion()) +
                       "\n\n"
                       "Convert a color TIFF image to greyscale\n\n"
                       "usage: tiff2bw [options] input.tif output.tif\n"
                       "where options are:\n"
                       " -R %\t\tuse #% from red channel\n"
                       " -G %\t\tuse #% from green channel\n"
                       " -B %\t\tuse #% from blue channel\n"
                       "\n"
                       " -r #\t\tmake each strip have no more than # rows\n"
                       "\n";
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
    const bool ccitt = TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3) != 0;
    if (lzw)
    {
        text += " -c lzw[:opts]\tcompress output with Lempel-Ziv & Welch "
                "encoding\n"
                "    #  set predictor value\n"
                "    For example, -c lzw:2 for LZW-encoded data with "
                "horizontal differencing\n";
    }
    if (zip)
    {
        text += " -c zip[:opts]\tcompress output with deflate encoding\n"
                "    #  set predictor value\n";
    }
    if (packbits)
    {
        text += " -c packbits\tcompress output with packbits encoding\n";
    }
    if (ccitt)
    {
        text += " -c g3[:opts]\tcompress output with CCITT Group 3 encoding\n"
                " -c g4\t\tcompress output with CCITT Group 4 encoding\n";
    }
    if (lzw || zip || packbits || ccitt)
    {
        text += " -c none\tuse no compression algorithm on output\n";
    }
    text += '\n';
    return text;
}

} // namespace tiff2bwtool

#endif /* TIFF_TEST_TOOL_TIFF2BW_H */
