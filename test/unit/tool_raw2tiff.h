/*
 * Helpers shared by the files of the tests of the raw2tiff command-line tool
 * (test_tool_raw2tiff_*.cpp): the files of a test, the reading of what the
 * tool wrote and the usage text.  The inputs are those of raw2tiff_inputs.h.
 *
 * The expected samples of every test are worked out from the bytes of the
 * input.  With "-M" the strips hold them as they are, so the tests use it
 * where they compare bytes of the file.
 */
#ifndef TIFF_TEST_TOOL_RAW2TIFF_H
#define TIFF_TEST_TOOL_RAW2TIFF_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw2tiff_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace raw2tifftool
{

using tifftest::contains;
using tifftest::fileExists;
using tifftest::readFile;
using tifftest::runTool;
using tifftest::ToolResult;

using convertertool::Output;
using convertertool::quiet;
using convertertool::rawStrip;
using convertertool::scanlines;
using convertertool::tag16;
using convertertool::tag32;

/* The options which write samples as the input holds them, without
 * compression. */
inline std::vector<std::string> plain(std::vector<std::string> more = {})
{
    std::vector<std::string> options(more.size() + 3);
    options[0] = "-c";
    options[1] = "none";
    options[2] = "-M";
    for (size_t i = 0; i < more.size(); i++)
    {
        options[i + 3] = more[i];
    }
    return options;
}

/* The input and output of one test, removed when it ends. */
class Files
{
  public:
    Files()
        : names_("tool_raw2tiff_"), in(names_.name("in.raw")),
          out(names_.name("out.tif"))
    {
    }

    /* Write @p bytes to in. */
    void write(const Bytes &bytes) const { tifftest::writeBytes(in, bytes); }

    /* Run the tool with @p options from in to out. */
    ToolResult run(const std::vector<std::string> &options = {}) const
    {
        std::vector<std::string> args(options.size() + 2);
        for (size_t i = 0; i < options.size(); i++)
        {
            args[i] = options[i];
        }
        args[options.size()] = in;
        args[options.size() + 1] = out;
        return tifftest::runTool("raw2tiff", args);
    }

    /* Write @p bytes and run the tool on them. */
    ToolResult convert(const Bytes &bytes,
                       const std::vector<std::string> &options) const
    {
        write(bytes);
        return run(options);
    }

    /* A further name of the test, of a file which does not exist. */
    std::string other(const std::string &suffix) { return names_.name(suffix); }

  private:
    tifftest::ScratchNames names_;

  public:
    const std::string in;
    const std::string out;
};

/* The decoded scanlines of the output @p path, as the library holds them:
 * numbers of the host, whatever the FillOrder. */
inline Bytes rows(const std::string &path)
{
    const Output output(path);
    return scanlines(output.tif);
}

/* Width, length and samples per pixel of @p path; {0, 0, 0} when it does not
 * open. */
inline std::vector<uint32_t> shape(const std::string &path)
{
    const Output output(path);
    if (output.tif == nullptr)
    {
        return {0, 0, 0};
    }
    uint16_t bands = 0;
    TIFFGetFieldDefaulted(output.tif, TIFFTAG_SAMPLESPERPIXEL, &bands);
    return {tag32(output.tif, TIFFTAG_IMAGEWIDTH),
            tag32(output.tif, TIFFTAG_IMAGELENGTH), bands};
}

/* The ExtraSamples count of @p path: 0 when the tag is absent. */
inline uint16_t extraSamples(const std::string &path)
{
    const Output output(path);
    uint16_t count = 0;
    uint16_t *values = nullptr;
    if (output.tif == nullptr ||
        TIFFGetField(output.tif, TIFFTAG_EXTRASAMPLES, &count, &values) != 1)
    {
        return 0;
    }
    return count;
}

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text =
        std::string(TIFFGetVersion()) +
        "\n\n"
        "Create a TIFF file from raw data\n\n"
        "usage: raw2tiff [options] input.raw output.tif\n"
        "where options are:\n"
        " -L\t\tinput data has LSB2MSB bit order (default)\n"
        " -M\t\tinput data has MSB2LSB bit order\n"
        " -r #\t\tmake each strip have no more than # rows\n"
        " -H #\t\tsize of input image file header in bytes (0 by default)\n"
        " -w #\t\twidth of input image in pixels\n"
        " -l #\t\tlength of input image in lines\n"
        " -b #\t\tnumber of bands in input image (1 by default)\n"
        "\n"
        " -d data_type\ttype of samples in input image\n"
        "where data_type may be:\n"
        " byte\t\t8-bit unsigned integer (default)\n"
        " short\t\t16-bit unsigned integer\n"
        " long\t\t32-bit unsigned integer\n"
        " sbyte\t\t8-bit signed integer\n"
        " sshort\t\t16-bit signed integer\n"
        " slong\t\t32-bit signed integer\n"
        " float\t\t32-bit IEEE floating point\n"
        " double\t\t64-bit IEEE floating point\n"
        "\n"
        " -p photo\tphotometric interpretation (color space) of the input "
        "image\n"
        "where photo may be:\n"
        " miniswhite\twhite color represented with 0 value\n"
        " minisblack\tblack color represented with 0 value (default)\n"
        " rgb\t\timage has RGB color model\n"
        " cmyk\t\timage has CMYK (separated) color model\n"
        " ycbcr\t\timage has YCbCr color model\n"
        " cielab\t\timage has CIE L*a*b color model\n"
        " icclab\t\timage has ICC L*a*b color model\n"
        " itulab\t\timage has ITU L*a*b color model\n"
        "\n"
        " -s\t\tswap bytes fetched from input file\n"
        "\n"
        " -i config\ttype of samples interleaving in input image\n"
        "where config may be:\n"
        " pixel\t\tpixel interleaved data (default)\n"
        " band\t\tband interleaved data\n"
        "\n";
    const bool jpeg = TIFFIsCODECConfigured(COMPRESSION_JPEG) != 0;
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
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
    if (jpeg)
    {
        text += " -c jpeg[:opts]\tcompress output with JPEG encoding\n"
                "    #  set compression quality level (0-100, default 75)\n"
                "    r  output color image as RGB rather than YCbCr\n"
                "    For example, -c jpeg:r:50 for JPEG-encoded RGB data with "
                "50% comp. quality\n";
    }
    if (packbits)
    {
        text += " -c packbits\tcompress output with packbits encoding\n";
    }
    if (jpeg || lzw || zip || packbits)
    {
        text += " -c none\tuse no compression algorithm on output\n";
    }
    text += "\n"
            " -o out.tif\twrite output to out.tif\n"
            " -h\t\tthis help message\n";
    return text;
}

} // namespace raw2tifftool

#endif /* TIFF_TEST_TOOL_RAW2TIFF_H */
