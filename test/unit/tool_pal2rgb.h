/*
 * Helpers shared by the files of the black-box tests of the pal2rgb
 * command-line tool (test_tool_pal2rgb_*.cpp).  The inputs which they
 * convert are built by tool_converter_inputs.h, and the outputs are read
 * with tool_converter_outputs.h.
 */
#ifndef TIFF_TEST_TOOL_PAL2RGB_H
#define TIFF_TEST_TOOL_PAL2RGB_H

#include <cstddef>
#include <cstdint>
#include <string>

#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace pal2rgbtool
{

using tifftest::ToolResult;

using namespace convertertool;

/* The files of one test of pal2rgb. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("pal2rgb") {}
};

/* What pal2rgb says when it takes a colour map to hold 8-bit values. */
inline const char *const kAssumes8 = "Warning, assuming 8-bit colormap.\n";

/* Eight indices into a map, for a 4 by 2 image. */
inline Bytes indices() { return {0, 1, 2, 3, 127, 128, 254, 255}; }

/* A 16-bit map: entry i is (i * 257, i * 300, i * 509), modulo 65536. */
inline ColourMap map16() { return rampMap(257, 300, 509, 65536); }

/* An old-style 8-bit map: entry i is (i, 3i, 7i), modulo 256. */
inline ColourMap map8() { return rampMap(1, 3, 7, 256); }

/* The interleaved RGB samples of @p in looked up in @p map.  With
 * @p sixteen the values are scaled from 16 bits as v * 255 / 65535,
 * truncated; otherwise the low eight bits of each value are taken. */
inline Bytes lookUp(const ColourMap &map, const Bytes &in, bool sixteen)
{
    const auto value = [sixteen](uint32_t v)
    { return static_cast<uint8_t>(sixteen ? v * 255 / 65535 : v); };
    Bytes out(in.size() * 3);
    for (size_t i = 0; i < in.size(); i++)
    {
        out[3 * i] = value(map.red[in[i]]);
        out[3 * i + 1] = value(map.green[in[i]]);
        out[3 * i + 2] = value(map.blue[in[i]]);
    }
    return out;
}

/* A 4 by 2 palette image of indices() through map16(). */
inline Image eight() { return paletteImage(4, 2, map16(), indices()); }

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text =
        std::string(TIFFGetVersion()) +
        "\n\n"
        "Convert a palette color TIFF image to a full color image\n\n"
        "usage: pal2rgb [options] input.tif output.tif\n"
        "where options are:\n"
        " -p contig\tpack samples contiguously (e.g. RGBRGB...)\n"
        " -p separate\tstore samples separately (e.g. RRR...GGG...BBB...)\n"
        " -r #\t\tmake each strip have no more than # rows\n"
        " -C 8\t\tassume 8-bit colormap values (instead of 16-bit)\n"
        " -C 16\t\tassume 16-bit colormap values\n"
        "\n";
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
    if (lzw)
    {
        text += " -c lzw[:opts]\tcompress output with Lempel-Ziv & Welch "
                "encoding\n"
                "    #  set predictor value\n"
                "    For example, -c lzw:2 to get LZW-encoded data with "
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
    if (lzw || zip || packbits)
    {
        text += " -c none\tuse no compression algorithm on output\n";
    }
    return text;
}

} // namespace pal2rgbtool

#endif /* TIFF_TEST_TOOL_PAL2RGB_H */
