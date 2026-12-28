/*
 * Helpers shared by the files of the tests of the fax2ps command-line tool
 * (test_tool_fax2ps_*.cpp): the files of a test, the reading of the rows and
 * the placement of a page in the PostScript which the tool writes, and the
 * usage text.  The inputs are those of fax2ps_inputs.h.
 *
 * A row is written as "<number> m(<data>)s".  The data is a string for the
 * font which the prolog defines: 'd' to 'm' are white runs of 512, 256, ...,
 * 1 pixels and 'n' to 'w' black runs of the same, and each of 64 other
 * printable characters is six pixels, the most significant bit first and a
 * one black.  Those 64 are the characters from the space on, without '%',
 * '(', ')' and the backslash, in order, so that the value of one is its place
 * among them.  A line break inside the string draws nothing.  The white run
 * at the end of a row is not written.
 */
#ifndef TIFF_TEST_TOOL_FAX2PS_H
#define TIFF_TEST_TOOL_FAX2PS_H

#include <cstddef>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "fax2ps_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_postscript.h"
#include "tool_runner.h"

namespace fax2pstool
{

using tifftest::contains;
using tifftest::runTool;
using tifftest::ToolResult;

/* The rows of pixels, as fax2tiff_inputs.h writes them: '.' is white and '#'
 * black. */
using fax2psinputs::Rows;

/* The 64 characters of the six-pixel patterns, in the order of their
 * values. */
inline std::string patternCharacters()
{
    std::string characters(64, ' ');
    size_t count = 0;
    for (char c = ' '; count < characters.size(); c++)
    {
        if (c != '%' && c != '(' && c != ')' && c != '\\')
        {
            characters[count++] = c;
        }
    }
    return characters;
}

/* The pixels which the data @p data draws, with the last white pixels
 * removed; "?" when a character is none of the alphabet. */
inline std::string pixelsOf(const std::string &data)
{
    const std::string patterns = patternCharacters();
    std::string pixels;
    for (const char c : data)
    {
        if (c == '\n' || c == '\r')
        {
            continue;
        }
        if (c >= 'd' && c <= 'm')
        {
            pixels += std::string(static_cast<size_t>(512 >> (c - 'd')), '.');
        }
        else if (c >= 'n' && c <= 'w')
        {
            pixels += std::string(static_cast<size_t>(512 >> (c - 'n')), '#');
        }
        else
        {
            const size_t value = patterns.find(c);
            if (value == std::string::npos)
            {
                return "?";
            }
            for (int bit = 5; bit >= 0; bit--)
            {
                pixels += ((value >> bit) & 1) != 0 ? '#' : '.';
            }
        }
    }
    const size_t last = pixels.find_last_of('#');
    return pixels.substr(0, last == std::string::npos ? 0 : last + 1);
}

/* @p row without its last white pixels. */
inline std::string trimmedRow(const std::string &row)
{
    const size_t last = row.find_last_of('#');
    return row.substr(0, last == std::string::npos ? 0 : last + 1);
}

/* The data of the rows of @p body, the text of a page, in order.  A row whose
 * number is not the next one is given as "number?". */
inline std::vector<std::string> rowData(const std::string &body)
{
    std::vector<std::string> rows(tifftest::countOf(body, " m("));
    size_t at = 0;
    for (size_t i = 0; i < rows.size(); i++)
    {
        const size_t open = body.find(" m(", at);
        const size_t end = body.find(")s", open);
        const size_t line = body.rfind('\n', open);
        const size_t start = line == std::string::npos ? 0 : line + 1;
        if (end == std::string::npos)
        {
            break;
        }
        rows[i] = body.substr(start, open - start) == std::to_string(i)
                      ? body.substr(open + 3, end - open - 3)
                      : "number?";
        at = end + 2;
    }
    return rows;
}

/* The pixels of each row of @p body. */
inline std::vector<std::string> pagePixels(const std::string &body)
{
    const std::vector<std::string> data = rowData(body);
    std::vector<std::string> pixels(data.size());
    for (size_t i = 0; i < data.size(); i++)
    {
        pixels[i] = pixelsOf(data[i]);
    }
    return pixels;
}

/* @p rows without their last white pixels. */
inline std::vector<std::string> trimmedRows(const Rows &rows)
{
    std::vector<std::string> trimmed(rows.size());
    for (size_t i = 0; i < rows.size(); i++)
    {
        trimmed[i] = trimmedRow(rows[i]);
    }
    return trimmed;
}

/* Where a page is placed: the operands of its translate and scale. */
struct Placement
{
    double x = 0;
    double y = 0;
    double xScale = 0;
    double yScale = 0;
};

/* The placement of the page whose text is @p body; a test failure when it has
 * not one translate and one scale of two numbers each. */
inline Placement placement(const std::string &body)
{
    Placement result;
    const auto translate = pstool::operands(body, "translate");
    const auto scale = pstool::operands(body, "scale");
    if (translate.size() != 1 || scale.size() != 1 ||
        translate[0].size() != 2 || scale[0].size() != 2)
    {
        ADD_FAILURE() << "no translate and scale in " << body;
        return result;
    }
    result.x = translate[0][0];
    result.y = translate[0][1];
    result.xScale = scale[0][0];
    result.yScale = scale[0][1];
    return result;
}

/* The tool prints six significant digits of float values: the expected values
 * are given to the same, and compared to within this. */
inline constexpr double kTolerance = 1e-3;

inline testing::AssertionResult placedAt(const std::string &body, double x,
                                         double y, double xScale, double yScale)
{
    const Placement got = placement(body);
    const auto withinTolerance = [](double a, double b)
    { return a - b < kTolerance && b - a < kTolerance; };
    if (withinTolerance(got.x, x) && withinTolerance(got.y, y) &&
        withinTolerance(got.xScale, xScale) &&
        withinTolerance(got.yScale, yScale))
    {
        return testing::AssertionSuccess();
    }
    return testing::AssertionFailure()
           << "expected translate " << x << " " << y << " and scale " << xScale
           << " " << yScale << ", got translate " << got.x << " " << got.y
           << " and scale " << got.xScale << " " << got.yScale;
}

/* The value of the BoundingBox comment of @p output; empty when it has not
 * one.  The tool truncates the size in points to an int, and the tests compare
 * that text, which is the same with double and with x87 arithmetic: where the
 * exact size is a whole number (16 pixels at 72, 144 or 72 per inch, 3 rows at
 * 72 or 36) the quotient rounds up as a float, so that neither product falls
 * below it, and the other sizes are far from a whole number. */
inline std::string boundingBox(const std::string &output)
{
    const std::vector<std::string> values =
        pstool::commentValues(output, "BoundingBox");
    return values.size() == 1 ? values[0] : std::string();
}

/* The inputs of one test, removed when it ends. */
class Files
{
  public:
    Files() : names_("tool_fax2ps_") {}

    /* A file holding @p images, called @p name in the test. */
    std::string write(const std::vector<toolinputs::Image> &images,
                      const std::string &name = "in.tif")
    {
        return writeFile(toolinputs::fileBytes(images), name);
    }

    std::string writeFile(const toolinputs::Bytes &bytes,
                          const std::string &name)
    {
        const std::string path = names_.name(name);
        tifftest::writeBytes(path, bytes);
        return path;
    }

    /* A further name of the test, of a file which does not exist. */
    std::string other(const std::string &suffix) { return names_.name(suffix); }

  private:
    tifftest::ScratchNames names_;
};

/* Run fax2ps with @p options and then @p inputs. */
inline ToolResult fax2ps(const std::vector<std::string> &options,
                         const std::vector<std::string> &inputs = {})
{
    std::vector<std::string> args(options.size() + inputs.size());
    size_t at = 0;
    for (const std::string &option : options)
    {
        args[at++] = option;
    }
    for (const std::string &input : inputs)
    {
        args[at++] = input;
    }
    return runTool("fax2ps", args);
}

/* The only page of @p result, which succeeded with @p errors; its text, or
 * empty when there is not one page. */
inline std::string onlyPage(const ToolResult &result,
                            const std::string &errors = std::string())
{
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, errors);
    const std::vector<pstool::Page> pages = pstool::pages(result.output);
    if (pages.size() != 1)
    {
        ADD_FAILURE() << "not one page:\n" << result.output;
        return std::string();
    }
    return pages[0].body;
}

/* The pixels of each page of @p result, in order. */
inline std::vector<std::vector<std::string>>
documentPixels(const ToolResult &result)
{
    const std::vector<pstool::Page> pages = pstool::pages(result.output);
    std::vector<std::vector<std::string>> pixels(pages.size());
    for (size_t i = 0; i < pages.size(); i++)
    {
        pixels[i] = pagePixels(pages[i].body);
    }
    return pixels;
}

/* The pixels of handPage(), barPage() and blackPage(). */
inline std::vector<std::string> handPixels()
{
    return {"", "....########", "################"};
}
inline std::vector<std::string> barPixels()
{
    return {"....########", "....########", "....########"};
}
inline std::vector<std::string> blackPixels()
{
    return {"################", "################", "################"};
}

/* The usage text. */
inline std::string usageText()
{
    return std::string(TIFFGetVersion()) +
           "\n\n"
           "Convert a TIFF facsimile to compressed PostScript\n\n"
           "usage: fax2ps [options] [input.tif ...]\n"
           "where options are:\n"
           " -w            suppress warning messages\n"
           " -l chars      set maximum output line length for generated "
           "PostScript\n"
           " -p page#      select page to print (can use multiple times)\n"
           " -x xres       set default horizontal resolution of input data "
           "(dpi)\n"
           " -y yres       set default vertical resolution of input data "
           "(lpi)\n"
           " -S            scale output to page size\n"
           " -W width      set output page width (inches), default is 8.5\n"
           " -H height     set output page height (inches), default is 11\n";
}

} // namespace fax2pstool

#endif /* TIFF_TEST_TOOL_FAX2PS_H */
