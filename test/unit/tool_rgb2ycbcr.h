/*
 * Helpers shared by the files of the tests of the rgb2ycbcr command-line tool
 * (test_tool_rgb2ycbcr_*.cpp): the files of a test, the documented conversion
 * worked out independently of the tool, and the reading of the packed YCbCr
 * data which the tool wrote.  The inputs are built by tool_converter_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_RGB2YCBCR_H
#define TIFF_TEST_TOOL_RGB2YCBCR_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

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
