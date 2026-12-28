/*
 * Helpers shared by the files of the tests of the fax2ps command-line tool
 * (test_tool_fax2ps_*.cpp): the files of a test, the comments of the
 * PostScript which the tool writes, and the usage text.  The inputs are those
 * of fax2ps_inputs.h.
 *
 * A row of the PostScript is read by tool_fax2ps_reader.h.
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
#include "tool_fax2ps_reader.h"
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

/* The value of the BoundingBox comment of @p output; empty when it has not
 * one.  The tool truncates the size in points to an int, and the tests compare
 * that text, which is the same with double and with x87 arithmetic: where the
 * exact size is a whole number (16 pixels at 72 or 144 per inch, 3 rows at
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
