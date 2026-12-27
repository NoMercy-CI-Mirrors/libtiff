/*
 * Helpers shared by the files of the tests of the tiffdither command-line tool
 * (test_tool_tiffdither_*.cpp).  The inputs which they convert are built by
 * tool_converter_inputs.h, and the outputs are read with
 * tool_converter_outputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFFDITHER_H
#define TIFF_TEST_TOOL_TIFFDITHER_H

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

namespace tiffdithertool
{

using tifftest::ToolResult;

using namespace convertertool;

/* The files of one test of tiffdither. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("tiffdither") {}
};

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text =
        std::string(TIFFGetVersion()) +
        "\n\n"
        "Convert a greyscale image to bilevel using dithering\n\n"
        "usage: tiffdither [options] input.tif output.tif\n"
        "where options are:\n"
        " -r #      make each strip have no more than # rows\n"
        " -t #      set the threshold value for dithering "
        "(default 128)\n"
        " -f lsb2msb    force lsb-to-msb FillOrder for output\n"
        " -f msb2lsb    force msb-to-lsb FillOrder for output\n"
        "\n";
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
    const bool ccitt = TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3) != 0;
    if (lzw)
    {
        text += " -c lzw[:opts] compress output with Lempel-Ziv & Welch "
                "encoding\n"
                "    #          set predictor value\n"
                "    For example, -c lzw:2 for LZW-encoded data with "
                "horizontal differencing\n";
    }
    if (zip)
    {
        text += " -c zip[:opts] compress output with deflate encoding\n"
                "    #          set predictor value\n";
    }
    if (packbits)
    {
        text += " -c packbits   compress output with packbits encoding\n";
    }
    if (ccitt)
    {
        text += " -c g3[:opts]  compress output with CCITT Group 3 encoding\n"
                "    Group 3 options:\n"
                "    1d         use default CCITT Group 3 1D-encoding\n"
                "    2d         use optional CCITT Group 3 2D-encoding\n"
                "    fill       byte-align EOL codes\n"
                "    For example, -c g3:2d:fill for G3-2D-encoded data with "
                "byte-aligned EOLs\n"
                " -c g4         compress output with CCITT Group 4 encoding\n";
    }
    if (lzw || zip || packbits || ccitt)
    {
        text += " -c none       use no compression algorithm on output\n";
    }
    text += '\n';
    return text;
}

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

/* The same for the directory @p directory of the file @p path. */
inline std::vector<std::string> bitRows(const std::string &path,
                                        int directory = 0)
{
    const Output output(path);
    if (output.tif == nullptr ||
        TIFFSetDirectory(output.tif, static_cast<tdir_t>(directory)) != 1)
    {
        return {};
    }
    return bitRows(output.tif);
}

/* The bytes of the first strip of @p path as they are in the file. */
inline Bytes rawStrip(const std::string &path)
{
    const Output output(path);
    if (output.tif == nullptr)
    {
        return {};
    }
    const auto size = TIFFRawStripSize(output.tif, 0);
    Bytes bytes(static_cast<size_t>(size > 0 ? size : 0));
    if (size <= 0 ||
        TIFFReadRawStrip(output.tif, 0, bytes.data(), size) != size)
    {
        return {};
    }
    return bytes;
}

} // namespace tiffdithertool

#endif /* TIFF_TEST_TOOL_TIFFDITHER_H */
