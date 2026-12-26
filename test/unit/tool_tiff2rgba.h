/*
 * Helpers shared by the files of the black-box tests of the tiff2rgba
 * command-line tool (test_tool_tiff2rgba_*.cpp).  The inputs which they
 * convert are built by tool_converter_inputs.h, and the outputs are read
 * with tool_converter_outputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFF2RGBA_H
#define TIFF_TEST_TOOL_TIFF2RGBA_H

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
#include "tool_sanitizers.h"

namespace tiff2rgbatool
{

using tifftest::ToolResult;

using namespace convertertool;

/* The files of one test of tiff2rgba. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("tiff2rgba") {}
};

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text = std::string(TIFFGetVersion()) +
                       "\n\n"
                       "Convert a TIFF image to RGBA color space\n\n"
                       "usage: tiff2rgba [options] input output\n"
                       "where options are:\n";
    const bool jpeg = TIFFIsCODECConfigured(COMPRESSION_JPEG) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
    if (jpeg)
    {
        text += " -c jpeg      JPEG encoding\n";
    }
    if (zip)
    {
        text += " -c zip       Zip/Deflate encoding\n";
    }
    if (lzw)
    {
        text += " -c lzw       Lempel-Ziv & Welch encoding\n";
    }
    if (packbits)
    {
        text += " -c packbits  PackBits encoding\n";
    }
    if (jpeg || zip || lzw || packbits)
    {
        text += " -c none      no compression\n";
    }
    text += "\n"
            " -r rows/strip\n"
            " -t rows/strip (same as -r)\n"
            " -b (progress by block rather than as a whole image)\n"
            " -n don't emit alpha component.\n"
            " -B use this value as the background when doing alpha "
            "compositing\n"
            " -8 write BigTIFF file instead of ClassicTIFF\n"
            " -M set the memory allocation limit in MiB. 0 to disable limit\n";
    return text;
}

/* The options which write the output uncompressed, so that a test reads
 * the samples whatever codecs the build has, followed by @p more. */
inline std::vector<std::string>
uncompressed(const std::vector<std::string> &more = {})
{
    std::vector<std::string> options(more.size() + 2);
    options[0] = "-c";
    options[1] = "none";
    std::copy(more.begin(), more.end(), options.begin() + 2);
    return options;
}

/* The interleaved RGB samples @p rgb with an opaque alpha sample after each
 * pixel. */
inline Bytes opaque(const Bytes &rgb)
{
    Bytes rgba(rgb.size() / 3 * 4);
    for (size_t i = 0; i < rgb.size() / 3; i++)
    {
        for (size_t s = 0; s < 3; s++)
        {
            rgba[4 * i + s] = rgb[3 * i + s];
        }
        rgba[4 * i + 3] = 255;
    }
    return rgba;
}

/* Eight RGB pixels for a 4 by 2 image, each sample different. */
inline Bytes eightRgb()
{
    return {10,  20,  30,  40,  50,  60,  70,  80,  90,  100, 110, 120,
            130, 140, 150, 160, 170, 180, 190, 200, 210, 220, 230, 240};
}

/* A 4 by 2 RGB image of eightRgb(). */
inline Image eight() { return rgbImage(4, 2, eightRgb()); }

/* A 32-bit tag of the directory @p directory of @p path, or 0 when the file
 * lacks it. */
inline uint32_t tag32(const std::string &path, uint32_t tag, int directory = 0)
{
    const Output output(path);
    uint32_t value = 0;
    if (output.tif != nullptr &&
        TIFFSetDirectory(output.tif, static_cast<tdir_t>(directory)) == 1)
    {
        TIFFGetField(output.tif, tag, &value);
    }
    return value;
}

/* Whether @p path is a BigTIFF file.  The bytes of its header depend on the
 * host's byte order, so the library reads them. */
inline bool isBigTiff(const std::string &path)
{
    const Output output(path);
    return output.tif != nullptr && TIFFIsBigTIFF(output.tif) != 0;
}

/* The number of directories of @p path. */
inline int directories(const std::string &path)
{
    const Output output(path);
    if (output.tif == nullptr)
    {
        return 0;
    }
    int count = 1;
    while (TIFFReadDirectory(output.tif))
    {
        count++;
    }
    return count;
}

} // namespace tiff2rgbatool

#endif /* TIFF_TEST_TOOL_TIFF2RGBA_H */
