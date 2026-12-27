/*
 * Helpers shared by the files of the tests of the rgb2ycbcr command-line tool
 * (test_tool_rgb2ycbcr_*.cpp): the files of a test and the reading of the
 * packed YCbCr data which the tool wrote.  The inputs and the documented
 * conversion worked out independently of the tool are in rgb2ycbcr_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_RGB2YCBCR_H
#define TIFF_TEST_TOOL_RGB2YCBCR_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "rgb2ycbcr_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace rgb2ycbcrtool
{

using tifftest::ToolResult;

using namespace convertertool;

/* The files of one test of rgb2ycbcr. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("rgb2ycbcr") {}
};

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text = std::string(TIFFGetVersion()) +
                       "\n\n"
                       "Convert RGB color, greyscale, or bi-level TIFF images "
                       "to YCbCr images\n\n"
                       "usage: rgb2ycbcr [options] input output\n"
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
        text += " -c packbits  PackBits encoding (default)\n";
    }
    if (jpeg || zip || lzw || packbits)
    {
        text += " -c none      no compression\n";
    }
    text += "\n"
            " -r   rows/strip\n"
            " -h   horizontal sampling factor (1,2,4)\n"
            " -v   vertical sampling factor (1,2,4)\n";
    return text;
}

/* The decoded strips of the directory @p directory of @p path, one after
 * another: for a subsampled image, the packed clumps.  Empty when a strip
 * cannot be read. */
inline Bytes clumps(const std::string &path, int directory = 0)
{
    const Output output(path);
    TIFF *const tif = output.tif;
    uint32_t length = 0;
    uint32_t rows = 0;
    if (tif == nullptr ||
        TIFFSetDirectory(tif, static_cast<tdir_t>(directory)) != 1 ||
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length) != 1 ||
        TIFFGetField(tif, TIFFTAG_ROWSPERSTRIP, &rows) != 1 || rows == 0)
    {
        return {};
    }
    const uint32_t strips = TIFFNumberOfStrips(tif);
    size_t total = 0;
    for (uint32_t strip = 0; strip < strips; strip++)
    {
        total += static_cast<size_t>(
            TIFFVStripSize(tif, std::min(rows, length - strip * rows)));
    }
    Bytes all(total);
    size_t at = 0;
    for (uint32_t strip = 0; strip < strips; strip++)
    {
        const tmsize_t size =
            TIFFVStripSize(tif, std::min(rows, length - strip * rows));
        if (TIFFReadEncodedStrip(tif, strip, all.data() + at, size) != size)
        {
            return {};
        }
        at += static_cast<size_t>(size);
    }
    return all;
}

/* The float array tag @p tag of @p count values of the directory
 * @p directory of @p path; empty when absent. */
inline std::vector<float> floatsTag(const std::string &path, uint32_t tag,
                                    size_t count, int directory = 0)
{
    const Output output(path);
    float *values = nullptr;
    if (output.tif == nullptr ||
        TIFFSetDirectory(output.tif, static_cast<tdir_t>(directory)) != 1 ||
        TIFFGetField(output.tif, tag, &values) != 1 || values == nullptr)
    {
        return {};
    }
    return std::vector<float>(values, values + count);
}

/* The text of the string tag @p tag of the directory @p directory of
 * @p path; empty when absent. */
inline std::string stringTag(const std::string &path, uint32_t tag,
                             int directory = 0)
{
    const Output output(path);
    char *value = nullptr;
    if (output.tif == nullptr ||
        TIFFSetDirectory(output.tif, static_cast<tdir_t>(directory)) != 1 ||
        TIFFGetField(output.tif, tag, &value) != 1)
    {
        return "";
    }
    return value;
}

} // namespace rgb2ycbcrtool

#endif /* TIFF_TEST_TOOL_RGB2YCBCR_H */
