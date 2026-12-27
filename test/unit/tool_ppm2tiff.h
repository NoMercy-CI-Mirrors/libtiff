/*
 * Helpers shared by the files of the tests of the ppm2tiff command-line tool
 * (test_tool_ppm2tiff_*.cpp): the files of a test, the reading of what the
 * tool wrote and the usage text.  The inputs are those of ppm2tiff_inputs.h.
 *
 * The expected samples of every test are written out from the bytes of the
 * input.  The samples of 16 bits are read back as numbers, so that the tests
 * do not depend on the byte order of the host or of the file.
 */
#ifndef TIFF_TEST_TOOL_PPM2TIFF_H
#define TIFF_TEST_TOOL_PPM2TIFF_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "ppm2tiff_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace ppm2tifftool
{

using tifftest::contains;
using tifftest::fileExists;
using tifftest::readFile;
using tifftest::runTool;
using tifftest::ToolResult;

using convertertool::Output;
using convertertool::quiet;
using convertertool::scanlines;
using convertertool::storedValue;
using convertertool::tag16;
using convertertool::tag32;

/* The line which begins the usage text proper. */
constexpr const char *kUsage = "usage: ppm2tiff [options] input.ppm output.tif";

/* The input and output of one test, removed when it ends. */
class Files
{
  public:
    Files()
        : names_("tool_ppm2tiff_"), in(names_.name("in.pnm")),
          out(names_.name("out.tif"))
    {
    }

    /* Write @p content to in. */
    void write(const std::string &content) const
    {
        ASSERT_TRUE(tifftest::writeTextFile(in, content)) << in;
    }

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
        return tifftest::runTool("ppm2tiff", args);
    }

    /* Write @p content and run the tool on it. */
    ToolResult convert(const std::string &content,
                       const std::vector<std::string> &options = {"-c",
                                                                  "none"}) const
    {
        write(content);
        return run(options);
    }

    /* Run the tool with @p options and the one operand out, in being its
     * standard input. */
    ToolResult runStdin(const std::vector<std::string> &options = {
                            "-c", "none"}) const
    {
        std::vector<std::string> args(options.size() + 1);
        for (size_t i = 0; i < options.size(); i++)
        {
            args[i] = options[i];
        }
        args[options.size()] = out;
        return tifftest::runToolWithStdin("ppm2tiff", args, in);
    }

  private:
    tifftest::ScratchNames names_;

  public:
    const std::string in;
    const std::string out;
};

/* The decoded scanlines of the output @p path, as the library holds them. */
inline Bytes rows(const std::string &path)
{
    const Output output(path);
    return scanlines(output.tif);
}

/* The 16-bit samples of the output @p path, as numbers. */
inline std::vector<uint16_t> values16(const std::string &path)
{
    const Bytes bytes = rows(path);
    std::vector<uint16_t> values(bytes.size() / 2);
    if (!values.empty())
    {
        std::memcpy(values.data(), bytes.data(), 2 * values.size());
    }
    return values;
}

/* Whether the tag @p tag of @p path is there: for the tags which hold one
 * value of no more than 32 bits. */
inline bool hasTag(const std::string &path, uint32_t tag)
{
    return storedValue(readFile(path), static_cast<uint16_t>(tag)) !=
           0xFFFFFFFFU;
}

/* The numerator and denominator of the RATIONAL tag @p tag of the ClassicTIFF
 * file @p path; {1, 1, 1} when the tag is not there. */
inline std::vector<uint32_t> storedRational(const std::string &path,
                                            uint16_t tag)
{
    const std::string bytes = readFile(path);
    const uint32_t at = storedValue(bytes, tag);
    if (at == 0xFFFFFFFFU || bytes.size() < size_t{at} + 8)
    {
        return {1, 1, 1};
    }
    const bool little = bytes[0] == 'I';
    std::vector<uint32_t> value(2);
    for (size_t part = 0; part < 2; part++)
    {
        for (size_t i = 0; i < 4; i++)
        {
            const size_t byte = little ? 3 - i : i;
            value[part] = (value[part] << 8) |
                          static_cast<uint8_t>(bytes[at + 4 * part + byte]);
        }
    }
    return value;
}

/* The message of a header which the tool does not read. */
inline std::string notPpm(const std::string &input)
{
    return input + ": Not a PPM file.\n";
}

/* The usage text, which lists the codecs of the build. */
inline std::string usageText()
{
    std::string text =
        std::string(TIFFGetVersion()) +
        "\n\n"
        "Create a TIFF file from PPM, PGM and PBM image files\n\n"
        "usage: ppm2tiff [options] input.ppm output.tif\n"
        "where options are:\n"
        " -r #\t\tmake each strip have no more than # rows\n"
        " -R #\t\tset x&y resolution (dpi)\n"
        "\n";
    const bool jpeg = TIFFIsCODECConfigured(COMPRESSION_JPEG) != 0;
    const bool lzw = TIFFIsCODECConfigured(COMPRESSION_LZW) != 0;
    const bool zip = TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0;
    const bool packbits = TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0;
    const bool ccitt = TIFFIsCODECConfigured(COMPRESSION_CCITTFAX4) != 0;
    if (jpeg)
    {
        text += " -c jpeg[:opts] compress output with JPEG encoding\n"
                "    #  set compression quality level (0-100, default 75)\n"
                "    r  output color image as RGB rather than YCbCr\n";
    }
    if (lzw)
    {
        text += " -c lzw[:opts]  compress output with Lempel-Ziv & Welch "
                "encoding\n"
                "    #  set predictor value\n"
                "    For example, -c lzw:2 for LZW-encoded data with "
                "horizontal differencing\n";
    }
    if (zip)
    {
        text += " -c zip[:opts]  compress output with deflate encoding\n"
                "    #  set predictor value\n";
    }
    if (packbits)
    {
        text += " -c packbits    compress output with packbits encoding (the "
                "default)\n";
    }
    if (ccitt)
    {
        text += " -c g3[:opts]   compress output with CCITT Group 3 encoding\n"
                " -c g4          compress output with CCITT Group 4 encoding\n";
    }
    if (jpeg || lzw || zip || packbits || ccitt)
    {
        text += " -c none        use no compression algorithm on output\n";
    }
    return text;
}

} // namespace ppm2tifftool

#endif /* TIFF_TEST_TOOL_PPM2TIFF_H */
