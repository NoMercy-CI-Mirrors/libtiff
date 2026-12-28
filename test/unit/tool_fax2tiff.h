/*
 * Helpers shared by the files of the tests of the fax2tiff command-line tool
 * (test_tool_fax2tiff_*.cpp): the files of a test, the reading of the pages
 * which the tool wrote and the usage text.  The inputs are those of
 * fax2tiff_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_FAX2TIFF_H
#define TIFF_TEST_TOOL_FAX2TIFF_H

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "fax2tiff_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace fax2tifftool
{

using tifftest::contains;
using tifftest::fileExists;
using tifftest::readFile;
using tifftest::runTool;
using tifftest::ToolResult;

using convertertool::Output;
using convertertool::quiet;
using convertertool::tag16;
using convertertool::tag32;

/* @p first followed by @p more. */
inline std::vector<std::string> joined(const std::vector<std::string> &first,
                                       const std::vector<std::string> &more)
{
    std::vector<std::string> all(first.size() + more.size());
    size_t at = 0;
    for (const std::string &item : first)
    {
        all[at++] = item;
    }
    for (const std::string &item : more)
    {
        all[at++] = item;
    }
    return all;
}

/* The options which read a 16-pixel wide stream with the first bit of each
 * byte in its most significant bit, followed by @p more. */
inline std::vector<std::string>
narrow(const std::vector<std::string> &more = {})
{
    return joined({"-M", "-X", "16"}, more);
}

/* The inputs and output of one test, removed when it ends. */
class Files
{
  public:
    Files() : names_("tool_fax2tiff_"), out(names_.name("out.tif")) {}

    /* Write @p bytes to the input file @p name of the test, and give its
     * path. */
    std::string input(const Bytes &bytes, const std::string &name = "in.fax")
    {
        const std::string path = names_.name(name);
        tifftest::writeBytes(path, bytes);
        return path;
    }

    /* A further name of the test, of a file which does not exist. */
    std::string other(const std::string &suffix) { return names_.name(suffix); }

    /* Run the tool with @p options, "-o" out and then @p inputs. */
    ToolResult run(const std::vector<std::string> &options,
                   const std::vector<std::string> &inputs) const
    {
        std::vector<std::string> args(options.size() + 2 + inputs.size());
        size_t at = 0;
        for (const std::string &option : options)
        {
            args[at++] = option;
        }
        args[at++] = "-o";
        args[at++] = out;
        for (const std::string &name : inputs)
        {
            args[at++] = name;
        }
        return tifftest::runTool("fax2tiff", args);
    }

    /* Write @p bytes and convert them with @p options. */
    ToolResult convert(const Bytes &bytes,
                       const std::vector<std::string> &options)
    {
        return run(options, {input(bytes)});
    }

  private:
    tifftest::ScratchNames names_;

  public:
    const std::string out;
};

/* One directory of an output. */
struct Page
{
    bool opened = false;
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t compression = 0;
    uint16_t photometric = 0;
    uint16_t fillOrder = 0;
    uint32_t rowsPerStrip = 0;
    uint32_t strips = 0;
    std::optional<uint32_t> group3Options;
    std::optional<uint32_t> group4Options;
    std::optional<uint32_t> badFaxLines;
    std::optional<uint16_t> cleanFaxData;
    std::optional<uint32_t> badFaxRun;
    std::pair<uint16_t, uint16_t> pageNumber{0xFFFF, 0xFFFF};
    float xResolution = -1.0F;
    float yResolution = -1.0F;
    /* The decoded scanlines; empty when a row cannot be read. */
    Bytes pixels;
};

inline std::optional<uint32_t> optional32(TIFF *tif, uint32_t tag)
{
    uint32_t value = 0;
    if (TIFFGetField(tif, tag, &value) != 1)
    {
        return std::nullopt;
    }
    return value;
}

/* The directory @p directory of @p path; .opened is false when there is
 * none. */
inline Page page(const std::string &path, int directory = 0)
{
    Page result;
    const Output output(path);
    TIFF *tif = output.tif;
    if (tif == nullptr ||
        TIFFSetDirectory(tif, static_cast<tdir_t>(directory)) != 1)
    {
        return result;
    }
    result.opened = true;
    result.width = tag32(tif, TIFFTAG_IMAGEWIDTH);
    result.length = tag32(tif, TIFFTAG_IMAGELENGTH);
    result.compression = tag16(tif, TIFFTAG_COMPRESSION);
    result.photometric = tag16(tif, TIFFTAG_PHOTOMETRIC);
    result.fillOrder = tag16(tif, TIFFTAG_FILLORDER);
    result.rowsPerStrip = tag32(tif, TIFFTAG_ROWSPERSTRIP);
    /* A page without rows has neither StripOffsets nor StripByteCounts. */
    result.strips = result.length == 0 ? 0 : TIFFNumberOfStrips(tif);
    if (result.compression == COMPRESSION_CCITTFAX3)
    {
        result.group3Options = optional32(tif, TIFFTAG_GROUP3OPTIONS);
        result.badFaxLines = optional32(tif, TIFFTAG_BADFAXLINES);
        result.badFaxRun = optional32(tif, TIFFTAG_CONSECUTIVEBADFAXLINES);
        uint16_t clean = 0;
        if (TIFFGetField(tif, TIFFTAG_CLEANFAXDATA, &clean) == 1)
        {
            result.cleanFaxData = clean;
        }
    }
    else if (result.compression == COMPRESSION_CCITTFAX4)
    {
        result.group4Options = optional32(tif, TIFFTAG_GROUP4OPTIONS);
    }
    TIFFGetField(tif, TIFFTAG_PAGENUMBER, &result.pageNumber.first,
                 &result.pageNumber.second);
    TIFFGetField(tif, TIFFTAG_XRESOLUTION, &result.xResolution);
    TIFFGetField(tif, TIFFTAG_YRESOLUTION, &result.yResolution);
    if (result.length != 0)
    {
        result.pixels = convertertool::scanlines(tif);
    }
    return result;
}

/* The tags of the directory @p directory of the ClassicTIFF file @p bytes,
 * each with its first value, for a SHORT or LONG which the entry holds
 * itself.  Empty when there is no such directory.  For a page without rows,
 * which the library will not read. */
inline std::map<uint16_t, uint32_t> storedTags(const std::string &bytes,
                                               int directory)
{
    if (bytes.size() < 8)
    {
        return {};
    }
    const bool little = bytes[0] == 'I';
    const auto value = [&bytes, little](size_t at, size_t width)
    {
        uint32_t result = 0;
        for (size_t i = 0; i < width; i++)
        {
            const size_t byte = little ? width - 1 - i : i;
            result = (result << 8) | static_cast<uint8_t>(bytes.at(at + byte));
        }
        return result;
    };
    size_t offset = value(4, 4);
    for (int i = 0; offset != 0; i++)
    {
        const uint32_t count = value(offset, 2);
        if (i == directory)
        {
            std::map<uint16_t, uint32_t> tags;
            for (uint32_t entry = 0; entry < count; entry++)
            {
                const size_t at = offset + 2 + size_t{12} * entry;
                const size_t width = value(at + 2, 2) == TIFF_SHORT ? 2 : 4;
                tags[static_cast<uint16_t>(value(at, 2))] =
                    value(at + 8, width);
            }
            return tags;
        }
        offset = value(offset + 2 + size_t{12} * count, 4);
    }
    return {};
}

/* Whether the library opens @p path, keeping its messages to itself. */
inline bool opens(const std::string &path)
{
    tifftest::ErrorCapture messages;
    TIFF *tif = TIFFOpenExt(path.c_str(), "r", messages.options());
    if (tif == nullptr)
    {
        return false;
    }
    TIFFClose(tif);
    return true;
}

/* The number of directories of @p path, 0 when it does not open. */
inline int pages(const std::string &path)
{
    const Output output(path);
    return output.tif == nullptr
               ? 0
               : static_cast<int>(TIFFNumberOfDirectories(output.tif));
}

/* The strips of the first directory of @p path as the file holds them. */
inline std::vector<Bytes> strips(const std::string &path)
{
    const Output output(path);
    return convertertool::rawStrips(output.tif);
}

/* The only strip of the first directory of @p path; empty when the number of
 * strips is not one. */
inline Bytes strip(const std::string &path)
{
    const std::vector<Bytes> all = strips(path);
    return all.size() == 1 ? all.front() : Bytes();
}

/* What "-v" writes after converting @p name. */
inline std::string verboseReport(const std::string &name, int rows, int bad,
                                 int run)
{
    return name + ":\n" + std::to_string(rows) + " rows in input\n" +
           std::to_string(bad) + " total bad rows\n" + std::to_string(run) +
           " max consecutive bad rows\n";
}

/* The usage text of a build with the CCITT codecs. */
inline std::string usageText()
{
    std::string text =
        std::string(TIFFGetVersion()) +
        "\n\n"
        "Create a TIFF Class F fax file from raw fax data\n\n"
        "usage: fax2tiff [options] input.raw...\n"
        "where options are:\n"
        " -3\t\tinput data is G3-encoded\t\t[default]\n"
        " -4\t\tinput data is G4-encoded\n"
        " -U\t\tinput data is uncompressed (G3 or G4)\n"
        " -1\t\tinput data is 1D-encoded (G3 only)\t[default]\n"
        " -2\t\tinput data is 2D-encoded (G3 only)\n"
        " -P\t\tinput is not EOL-aligned (G3 only)\t[default]\n"
        " -A\t\tinput is EOL-aligned (G3 only)\n"
        " -M\t\tinput data has MSB2LSB bit order\n"
        " -L\t\tinput data has LSB2MSB bit order\t[default]\n"
        " -B\t\tinput data has min 0 means black\n"
        " -b\t\tinput data has min 0 means black (same as -B)\n"
        " -W\t\tinput data has min 0 means white\t[default]\n"
        " -w\t\tinput data has min 0 means white (same as -W)\n"
        " -R #\t\tinput data has # resolution (lines/inch) [default is 196]\n"
        " -X #\t\tinput data has # width\t\t\t[default is 1728]\n"
        "\n"
        " -o out.tif\twrite output to out.tif\n";
    if (TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
    {
        text += " -7\t\tgenerate G3-encoded output\t\t[default]\n"
                " -8\t\tgenerate G4-encoded output\n"
                " -u\t\tgenerate uncompressed output (G3 or G4)\n"
                " -5\t\tgenerate 1D-encoded output (G3 only)\n"
                " -6\t\tgenerate 2D-encoded output (G3 only)\t[default]\n"
                " -p\t\tgenerate not EOL-aligned output (G3 only)\n"
                " -a\t\tgenerate EOL-aligned output (G3 only)\t[default]\n";
    }
    text += " -c\t\tgenerate \"classic\" TIFF format\n"
            " -f\t\tgenerate TIFF Class F (TIFF/F) format\t[default]\n"
            " -m\t\toutput fill order is MSB2LSB\n"
            " -l\t\toutput fill order is LSB2MSB\t\t[default]\n"
            " -r #\t\tmake each strip have no more than # rows\n"
            " -s\t\tstretch image by duplicating scanlines\n"
            " -v\t\tprint information about conversion work\n";
    if (TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        text += " -z\t\tgenerate LZW compressed output\n";
    }
    return text;
}

} // namespace fax2tifftool

#endif /* TIFF_TEST_TOOL_FAX2TIFF_H */
