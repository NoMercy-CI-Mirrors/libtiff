/*
 * The reading of the rows and of the placement of a page in the PostScript
 * which fax2ps writes, for both the child-process tests (tool_fax2ps.h) and
 * the in-process tests.  It runs no tool.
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
#ifndef TIFF_TEST_TOOL_FAX2PS_READER_H
#define TIFF_TEST_TOOL_FAX2PS_READER_H

#include <cstddef>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_postscript.h"

namespace fax2pstool
{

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
    size_t count = 0;
    for (size_t at = body.find(" m("); at != std::string::npos;
         at = body.find(" m(", at + 3))
    {
        count++;
    }
    std::vector<std::string> rows(count);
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

} // namespace fax2pstool

#endif /* TIFF_TEST_TOOL_FAX2PS_READER_H */
