/*
 * Helpers shared by the files of the tests of the tiff2ps command-line tool
 * (test_tool_tiff2ps_*.cpp): the files of a test, the run of the tool, and
 * the reading of the parts of its PostScript which place a page (the
 * translate, scale and rotate operators and the page size dictionary) and
 * which draw its image (the banner and operator of level 1, the dictionary,
 * colour table and data of levels 2 and 3).  The inputs are those of
 * tiff2ps_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFF2PS_H
#define TIFF_TEST_TOOL_TIFF2PS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff2ps_inputs.h"
#include "tool_cli.h"
#include "tool_postscript.h"
#include "tool_runner.h"

namespace tiff2pstool
{

using tifftest::contains;
using tifftest::ToolResult;

/* The inputs of one test, removed when it ends. */
class Files
{
  public:
    Files() : names_("tool_tiff2ps_pin_") {}

    /* A file holding @p images, called @p name in the test. */
    std::string write(const std::vector<toolinputs::Image> &images,
                      const std::string &name = "in.tif")
    {
        const std::string path = names_.name(name);
        tifftest::writeBytes(path, toolinputs::fileBytes(images));
        return path;
    }

    /* A further name of the test, of a file which does not exist. */
    std::string other(const std::string &suffix) { return names_.name(suffix); }

  private:
    tifftest::ScratchNames names_;
};

/* Run tiff2ps with @p options and then @p inputs. */
inline ToolResult tiff2ps(const std::vector<std::string> &options,
                          const std::vector<std::string> &inputs = {})
{
    std::vector<std::string> args(options.size() + inputs.size());
    std::copy(inputs.begin(), inputs.end(),
              std::copy(options.begin(), options.end(), args.begin()));
    return tifftest::runTool("tiff2ps", args);
}

/* The output of a run which must succeed, with @p errors as its standard
 * error. */
inline std::string outputOf(const ToolResult &result,
                            const std::string &errors = std::string())
{
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, errors);
    return result.output;
}

/* The values of the comments of @p output called @p name, those of ASCII85
 * data being left out. */
inline std::vector<std::string> values(const std::string &output,
                                       const char *name)
{
    return pstool::commentValues(pstool::withoutAscii85Data(output), name);
}

/* The only value of the comment @p name; empty when there is not one. */
inline std::string value(const std::string &output, const char *name)
{
    const std::vector<std::string> found = values(output, name);
    return found.size() == 1 ? found[0] : std::string();
}

/* The pages of @p output. */
inline std::vector<pstool::Page> pagesOf(const std::string &output)
{
    return pstool::pages(pstool::withoutAscii85Data(output));
}

/* The part of the page @p body which places the image: up to the dictionary
 * or the procedures which hand the image data to the interpreter, so that no
 * line of data is read. */
inline std::string_view setupOf(std::string_view body)
{
    size_t end = body.size();
    for (const char *start :
         {"% PostScript Level 2 only.", "%ImageData:", "/bwproc {"})
    {
        end = (std::min)(end, body.find(start));
    }
    return body.substr(0, end);
}

/* The width and height of each "/PageSize [w h]" of @p text.  The
 * "/PageSize 3" of the page policies is not one. */
inline std::vector<std::array<double, 2>> pageSizes(std::string_view text)
{
    const std::vector<std::string> all = pstool::tokens(text);
    std::vector<std::array<double, 2>> found;
    for (size_t i = 0; i + 4 < all.size(); i++)
    {
        if (all[i] != "/PageSize" || all[i + 1] != "[" || all[i + 4] != "]")
        {
            continue;
        }
        const std::optional<double> width = pstool::number(all[i + 2]);
        const std::optional<double> height = pstool::number(all[i + 3]);
        if (width && height)
        {
            found.push_back({*width, *height});
        }
    }
    return found;
}

/* One of the operators which place an image, and its operands. */
struct Step
{
    std::string name;
    std::vector<double> operands;
};

inline std::ostream &operator<<(std::ostream &out, const Step &step)
{
    for (const double operand : step.operands)
    {
        out << operand << ' ';
    }
    return out << step.name;
}

/* The translate, scale and rotate operators of @p text, in order. */
inline std::vector<Step> stepsOf(std::string_view text)
{
    const std::vector<std::string> all = pstool::tokens(text);
    std::vector<Step> found;
    for (size_t i = 0; i < all.size(); i++)
    {
        if (all[i] != "translate" && all[i] != "scale" && all[i] != "rotate")
        {
            continue;
        }
        size_t first = i;
        while (first > 0 && pstool::number(all[first - 1]))
        {
            first--;
        }
        std::vector<double> operands(i - first);
        for (size_t j = first; j < i; j++)
        {
            operands[j - first] = *pstool::number(all[j]);
        }
        found.push_back({all[i], operands});
    }
    return found;
}

inline Step translate(double x, double y) { return {"translate", {x, y}}; }
inline Step scale(double x, double y) { return {"scale", {x, y}}; }
inline Step rotate(double degrees) { return {"rotate", {degrees}}; }

/* The tool prints six decimals of values which it computes in float and
 * double; no expected value of these tests is closer to another than this. */
inline constexpr double kPointTolerance = 1e-3;

inline bool sameSteps(const std::vector<Step> &a, const std::vector<Step> &b)
{
    return std::equal(
        a.begin(), a.end(), b.begin(), b.end(),
        [](const Step &x, const Step &y)
        {
            return x.name == y.name &&
                   std::equal(x.operands.begin(), x.operands.end(),
                              y.operands.begin(), y.operands.end(),
                              [](double p, double q)
                              { return std::fabs(p - q) <= kPointTolerance; });
        });
}

/* The placement of each page of @p output is that of @p expected, in
 * order. */
inline testing::AssertionResult
placed(const std::string &output,
       const std::vector<std::vector<Step>> &expected)
{
    const std::vector<pstool::Page> pages = pagesOf(output);
    bool same = pages.size() == expected.size();
    for (size_t i = 0; same && i < pages.size(); i++)
    {
        same = sameSteps(stepsOf(setupOf(pages[i].body)), expected[i]);
    }
    if (same)
    {
        return testing::AssertionSuccess();
    }
    testing::AssertionResult failure = testing::AssertionFailure();
    failure << pages.size() << " pages:";
    for (const pstool::Page &page : pages)
    {
        failure << "\n ";
        for (const Step &step : stepsOf(setupOf(page.body)))
        {
            failure << ' ' << step << ';';
        }
    }
    return failure;
}

/*
 * The image data.  It is read from the output as the tool wrote it, never
 * from a page body with the data taken out: hexadecimal lines and ASCII85
 * text hold tokens which are operator names.  Data is found by what
 * introduces it and ends at the filter's end mark.  Lines end with LF, the
 * run having folded the ends of a Windows child.
 */

using Bytes = std::vector<uint8_t>;

/* The line of @p text which starts at @p at, and the start of the next. */
inline std::string_view lineFrom(std::string_view text, size_t at, size_t &next)
{
    const size_t end = text.find('\n', at);
    next = end == std::string_view::npos ? text.size() : end + 1;
    return text.substr(at, (std::min)(end, text.size()) - at);
}

/* One image of level 2 or 3: the text from "% PostScript Level 2 only." to
 * the "exec" which reads the data, and the data of each strip or tile,
 * decoded. */
struct Level2Image
{
    std::string setup;
    std::vector<Bytes> chunks;
};

/* The images of level 2 and 3 output @p output, in order, whose data is
 * ASCII85 if @p ascii85 and hexadecimal if not.  Each chunk ends at "~>"
 * or ">", and the line "end" follows the last.  Empty optional when the data
 * does not have that form or does not decode. */
inline std::optional<std::vector<Level2Image>>
level2Images(std::string_view output, bool ascii85)
{
    const std::string_view mark = ascii85 ? "~>" : ">";
    std::vector<Level2Image> images;
    size_t from = 0;
    for (size_t at = 0; at < output.size();)
    {
        size_t next = 0;
        if (lineFrom(output, at, next) != "exec")
        {
            at = next;
            continue;
        }
        const std::string_view before = output.substr(from, at - from);
        const size_t setup = before.rfind("% PostScript Level 2 only.");
        if (setup == std::string_view::npos)
        {
            return std::nullopt;
        }
        Level2Image image{std::string(before.substr(setup)), {}};
        at = next;
        while (output.substr(at, 4) != "end\n")
        {
            const size_t found = output.find(mark, at);
            if (found == std::string_view::npos)
            {
                return std::nullopt;
            }
            const std::string_view text =
                output.substr(at, found + mark.size() - at);
            const std::optional<Bytes> bytes =
                ascii85 ? pstool::decodeAscii85(text) : pstool::decodeHex(text);
            if (!bytes)
            {
                return std::nullopt;
            }
            image.chunks.push_back(*bytes);
            at = found + mark.size();
            if (output.substr(at, 1) != "\n")
            {
                return std::nullopt;
            }
            at++;
        }
        from = at;
        images.push_back(std::move(image));
    }
    return images;
}

/* One image of level 1: the "%ImageData:" line, the lines from it to the
 * operator which draws the image, that operator's line, and the text of the
 * data up to the line "end". */
struct Level1Image
{
    std::string banner;
    std::string preamble;
    std::string op;
    std::string data;
};

/* The images of level 1 of @p output, in order.  The operator is the line
 * after those which start "{currentfile", which hold the procedures that
 * read the data.  Empty optional for a banner without one, or without an
 * "end" line after it. */
inline std::optional<std::vector<Level1Image>>
level1Images(std::string_view output)
{
    std::vector<Level1Image> images;
    for (size_t at = 0; at < output.size();)
    {
        size_t next = 0;
        const std::string_view line = lineFrom(output, at, next);
        at = next;
        if (line.substr(0, 12) != "%ImageData: ")
        {
            continue;
        }
        Level1Image image;
        image.banner = std::string(line);
        bool reading = false;
        for (;;)
        {
            if (at >= output.size())
            {
                return std::nullopt;
            }
            const std::string_view here = lineFrom(output, at, next);
            at = next;
            const bool proc = here.substr(0, 12) == "{currentfile";
            if (reading && !proc)
            {
                image.op = std::string(here);
                break;
            }
            reading = reading || proc;
            image.preamble += std::string(here) + '\n';
        }
        const size_t data = at;
        while (at < output.size() && lineFrom(output, at, next) != "end")
        {
            at = next;
        }
        if (at >= output.size())
        {
            return std::nullopt;
        }
        image.data = std::string(output.substr(data, at - data));
        images.push_back(std::move(image));
    }
    return images;
}

/* The tokens of @p text, one space apart, for the assertion of a sequence of
 * them.  For setup text only, never data. */
inline std::string squeezed(std::string_view text)
{
    std::string joined;
    for (const std::string &token : pstool::tokens(text))
    {
        joined += joined.empty() ? token : ' ' + token;
    }
    return joined;
}

/* The entries of a PostScript dictionary: the value of each key, its tokens
 * one space apart. */
using Dictionary = std::map<std::string, std::string>;

/* The first "<< ... >>" of @p text.  A value is one token, or an array, but
 * that of /DataSource is all which precedes the ">>" which ends the
 * dictionary, the parameter dictionary of a filter included.  Empty optional
 * without a dictionary, for a key which is not a name, or when the text ends
 * first. */
inline std::optional<Dictionary> dictionaryOf(std::string_view text)
{
    const std::vector<std::string> all = pstool::tokens(text);
    size_t i = static_cast<size_t>(std::find(all.begin(), all.end(), "<<") -
                                   all.begin());
    Dictionary entries;
    for (i++; i < all.size();)
    {
        if (all[i] == ">>")
        {
            return entries;
        }
        const std::string &key = all[i++];
        if (key.empty() || key[0] != '/' || i >= all.size())
        {
            return std::nullopt;
        }
        const bool source = key == "/DataSource";
        const bool array = all[i] == "[" && !source;
        std::string value;
        int depth = 0;
        while (i < all.size() && !(source && depth == 0 && all[i] == ">>"))
        {
            const std::string &token = all[i++];
            depth += token == "<<" ? 1 : token == ">>" ? -1 : 0;
            value += value.empty() ? token : ' ' + token;
            if (!source && (!array || token == "]"))
            {
                break;
            }
        }
        entries[key] = value;
    }
    return std::nullopt;
}

/* The operator which follows the dictionary of @p setup: "image" or
 * "imagemask". */
inline std::string operatorAfterDictionary(std::string_view setup)
{
    const std::vector<std::string> all = pstool::tokens(setup);
    int depth = 0;
    for (size_t i = 0; i + 1 < all.size(); i++)
    {
        depth += all[i] == "<<" ? 1 : all[i] == ">>" ? -1 : 0;
        if (all[i] == ">>" && depth == 0)
        {
            return all[i + 1];
        }
    }
    return std::string();
}

/* The colour table of the Indexed colour space of @p setup: the highest
 * index and the bytes of the string, which is ASCII85 if @p ascii85 and
 * hexadecimal if not. */
struct ColourTable
{
    int hival;
    Bytes bytes;
};

inline std::optional<ColourTable> colourTable(std::string_view setup,
                                              bool ascii85)
{
    const std::string_view head = "[ /Indexed /DeviceRGB ";
    const size_t start = setup.find(head);
    const size_t end = setup.find("] setcolorspace", start);
    if (start == std::string_view::npos || end == std::string_view::npos)
    {
        return std::nullopt;
    }
    std::string_view text =
        setup.substr(start + head.size(), end - start - head.size());
    const size_t digits = text.find_first_not_of("0123456789");
    if (digits == 0 || digits == std::string_view::npos)
    {
        return std::nullopt;
    }
    const std::optional<double> hival =
        pstool::number(std::string(text.substr(0, digits)));
    text.remove_prefix(digits);
    const size_t open = text.find('<');
    if (!hival || open == std::string_view::npos)
    {
        return std::nullopt;
    }
    const std::optional<Bytes> bytes =
        ascii85 ? pstool::decodeAscii85(text.substr(open))
                : pstool::decodeHex(text.substr(open + 1));
    if (!bytes)
    {
        return std::nullopt;
    }
    return ColourTable{static_cast<int>(*hival), *bytes};
}

/* @p count bytes in which no two neighbours are alike. */
inline Bytes ramp(size_t count)
{
    Bytes bytes(count);
    for (size_t i = 0; i < count; i++)
    {
        bytes[i] = static_cast<uint8_t>(i * 7 + 1);
    }
    return bytes;
}

/* The bytes from @p at, @p count of them, of @p bytes. */
inline Bytes part(const Bytes &bytes, size_t at, size_t count)
{
    return Bytes(bytes.begin() + static_cast<std::ptrdiff_t>(at),
                 bytes.begin() + static_cast<std::ptrdiff_t>(at + count));
}

/* The chunks one after another. */
inline Bytes joined(const std::vector<Bytes> &chunks)
{
    size_t total = 0;
    for (const Bytes &chunk : chunks)
    {
        total += chunk.size();
    }
    Bytes all(total);
    auto at = all.begin();
    for (const Bytes &chunk : chunks)
    {
        at = std::copy(chunk.begin(), chunk.end(), at);
    }
    return all;
}

/* The output of tiff2ps with @p options over a file of @p bytes; the run must
 * succeed, with @p errors as its standard error. */
inline std::string convertedFile(const std::vector<std::string> &options,
                                 const Bytes &bytes,
                                 const std::string &errors = std::string())
{
    Files files;
    const std::string path = files.other("in.tif");
    tifftest::writeBytes(path, bytes);
    return outputOf(tiff2ps(options, {path}), errors);
}

inline std::string converted(const std::vector<std::string> &options,
                             const toolinputs::Image &image,
                             const std::string &errors = std::string())
{
    return convertedFile(options, toolinputs::fileBytes({image}), errors);
}

/* The one image of level 1 of @p output; an empty one, and a failure, when
 * there is not one. */
inline Level1Image level1Of(const std::string &output)
{
    const std::optional<std::vector<Level1Image>> images = level1Images(output);
    if (!images || images->size() != 1)
    {
        ADD_FAILURE() << "not one image of level 1:\n" << output;
        return Level1Image();
    }
    return (*images)[0];
}

/* The bytes of the hexadecimal data of @p image; empty, and a failure, when
 * it does not decode. */
inline Bytes dataOf(const Level1Image &image)
{
    const std::optional<Bytes> bytes = pstool::decodeHex(image.data);
    EXPECT_TRUE(bytes) << image.data;
    return bytes.value_or(Bytes());
}

/* The one image of level 2 or 3 of @p output. */
inline Level2Image level2Of(const std::string &output, bool ascii85)
{
    const std::optional<std::vector<Level2Image>> images =
        level2Images(output, ascii85);
    if (!images || images->size() != 1)
    {
        ADD_FAILURE() << "not one image of level 2:\n" << output;
        return Level2Image();
    }
    return (*images)[0];
}

/* A file of one 16-bit image whose bytes are @p data, in the byte order
 * @p order. */
inline Bytes sixteenBitFile(tifftest::RawTiff::ByteOrder order, uint32_t width,
                            uint32_t length, uint16_t photometric,
                            const Bytes &data,
                            uint16_t compression = COMPRESSION_NONE)
{
    tifftest::RawTiff raw(order, tifftest::RawTiff::Variant::classic);
    const auto offset =
        static_cast<uint32_t>(raw.addData(data.data(), data.size()));
    raw.addIfd({raw.entryLong(TIFFTAG_IMAGEWIDTH, {width}),
                raw.entryLong(TIFFTAG_IMAGELENGTH, {length}),
                raw.entryShort(TIFFTAG_BITSPERSAMPLE, {16}),
                raw.entryShort(TIFFTAG_COMPRESSION, {compression}),
                raw.entryShort(TIFFTAG_PHOTOMETRIC, {photometric}),
                raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
                raw.entryShort(TIFFTAG_PLANARCONFIG, {PLANARCONFIG_CONTIG}),
                raw.entryLong(TIFFTAG_ROWSPERSTRIP, {length}),
                raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset}),
                raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                              {static_cast<uint32_t>(data.size())})});
    return raw.bytes();
}

/* A file of one 8-bit image of @p samples interleaved samples to a pixel,
 * in strips of @p rows rows, the last one holding what is left.
 * toolinputs::addImage() gives each strip the same number of bytes. */
inline Bytes stripFileBytes(uint32_t width, uint32_t length, uint16_t samples,
                            uint16_t photometric, uint32_t rows,
                            const Bytes &data)
{
    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::classic);
    const size_t rowSize = size_t{width} * samples;
    const uint32_t strips = (length + rows - 1) / rows;
    std::vector<uint32_t> offsets(strips);
    std::vector<uint32_t> counts(strips);
    for (uint32_t i = 0; i < strips; i++)
    {
        const size_t size = rowSize * (std::min)(rows, length - i * rows);
        offsets[i] = static_cast<uint32_t>(
            raw.addData(data.data() + size_t{i} * rows * rowSize, size));
        counts[i] = static_cast<uint32_t>(size);
    }
    raw.addIfd(
        {toolinputs::longEntry(TIFFTAG_IMAGEWIDTH, {width}),
         toolinputs::longEntry(TIFFTAG_IMAGELENGTH, {length}),
         toolinputs::arrayEntry(TIFFTAG_BITSPERSAMPLE, TIFF_SHORT,
                                std::vector<uint32_t>(samples, 8)),
         toolinputs::shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
         toolinputs::shortEntry(TIFFTAG_PHOTOMETRIC, {photometric}),
         toolinputs::shortEntry(TIFFTAG_SAMPLESPERPIXEL, {samples}),
         toolinputs::longEntry(TIFFTAG_ROWSPERSTRIP, {rows}),
         toolinputs::arrayEntry(TIFFTAG_STRIPOFFSETS, TIFF_LONG, offsets),
         toolinputs::arrayEntry(TIFFTAG_STRIPBYTECOUNTS, TIFF_LONG, counts)});
    return raw.bytes();
}

/* The command line usage, as far as its first line. */
inline constexpr const char *kUsageLine =
    "usage: tiff2ps [options] input.tif ...";

} // namespace tiff2pstool

#endif /* TIFF_TEST_TOOL_TIFF2PS_H */
