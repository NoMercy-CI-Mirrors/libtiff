/*
 * Helpers shared by the files of the black-box tests of the tiffdump
 * command-line tool (test_tool_tiffdump*.cpp).
 *
 * tiffdump parses the file itself, so each test chooses every byte of its
 * input (raw_tiff.h) and compares the whole of what the tool prints.
 */
#ifndef TIFF_TEST_TOOL_TIFFDUMP_H
#define TIFF_TEST_TOOL_TIFFDUMP_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiffdump_format.h"
#include "tool_cli.h"
#include "tool_runner.h"

namespace tiffdumptool
{

using tifftest::ToolResult;

inline ToolResult runTiffdump(const std::vector<std::string> &args)
{
    return tifftest::runTool("tiffdump", args);
}

/* The whole of a run: the exit status and both streams. */
inline testing::AssertionResult dumps(const ToolResult &result, int exitCode,
                                      const std::string &output,
                                      const std::string &errors = "")
{
    if (result.signalled || result.exitCode != exitCode ||
        result.output != output || result.errors != errors)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n--- stdout ---\n"
               << output << "\n--- stderr ---\n"
               << errors << "\n=== got "
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

/* The input files of one test, removed when it ends.  Their names carry
 * the suite and test name, so that no two tests share one. */
class Files
{
  public:
    /* Write @p bytes to a file and return its name; empty on failure. */
    std::string write(const std::string &name, const Bytes &bytes)
    {
        const testing::TestInfo *info =
            testing::UnitTest::GetInstance()->current_test_info();
        std::string path = scratch_.add(std::string("tool_tiffdump_") +
                                        info->test_suite_name() + "_" +
                                        info->name() + "_" + name + ".tif");
        if (!tifftest::writeTextFile(path,
                                     std::string(bytes.begin(), bytes.end())))
        {
            return std::string();
        }
        return path;
    }

  private:
    tifftest::ScratchFiles scratch_;
};

/* The standard output for one file holding one directory, with @p lines,
 * the text of its entries. */
inline std::string oneDirectoryText(const std::string &path, Order order,
                                    Variant variant, const std::string &lines)
{
    return path + ":\n" + headerText(order, variant) +
           directoryText(0, firstDirectory(variant)) + lines;
}

} // namespace tiffdumptool

#endif /* TIFF_TEST_TOOL_TIFFDUMP_H */
