/*
 * Helpers shared by the files of the black-box tests of the tiffcmp
 * command-line tool (test_tool_tiffcmp_*.cpp).  The inputs which they
 * compare are built by tiffcmp_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFFCMP_H
#define TIFF_TEST_TOOL_TIFFCMP_H

#include <algorithm>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffcmp_inputs.h"
#include "tool_cli.h"
#include "tool_runner.h"

namespace tiffcmptool
{

using tifftest::ToolResult;

inline void writeBytes(const std::string &path, const Bytes &bytes)
{
    ASSERT_TRUE(
        tifftest::writeTextFile(path, std::string(bytes.begin(), bytes.end())))
        << path;
}

/* The two files of one test, removed when it ends.  Their names carry the
 * suite and test name, so that no two tests share one. */
class Pair
{
  public:
    Pair() : a(scratch_.add(name("a"))), b(scratch_.add(name("b"))) {}

    /* Write @p first to a and @p second to b. */
    void write(const std::vector<Image> &first,
               const std::vector<Image> &second) const
    {
        writeBytes(a, fileBytes(first));
        writeBytes(b, fileBytes(second));
    }

    /* Run tiffcmp with @p options on the two files. */
    ToolResult run(const std::vector<std::string> &options = {}) const
    {
        std::vector<std::string> args(options.size() + 2);
        std::copy(options.begin(), options.end(), args.begin());
        args[options.size()] = a;
        args[options.size() + 1] = b;
        return tifftest::runTool("tiffcmp", args);
    }

    /* Write the two files and run tiffcmp on them. */
    ToolResult compare(const std::vector<Image> &first,
                       const std::vector<Image> &second,
                       const std::vector<std::string> &options = {}) const
    {
        write(first, second);
        return run(options);
    }

  private:
    static std::string name(const char *which)
    {
        const testing::TestInfo *info =
            testing::UnitTest::GetInstance()->current_test_info();
        std::string test =
            std::string(info->test_suite_name()) + "_" + info->name();
        /* A parameterized test's names hold slashes. */
        std::replace(test.begin(), test.end(), '/', '_');
        return "tool_tiffcmp_" + test + "_" + which + ".tif";
    }

    tifftest::ScratchFiles scratch_;

  public:
    const std::string a;
    const std::string b;
};

/* The whole of a run: the exit status and both streams. */
inline testing::AssertionResult says(const ToolResult &result, int exitCode,
                                     const std::string &output = "",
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

/* The exit status and the whole of standard output, and a part of standard
 * error: for a run in which the library reports, in text which is not the
 * tool's. */
inline testing::AssertionResult reports(const ToolResult &result, int exitCode,
                                        const std::string &output,
                                        const std::string &errorPart)
{
    if (result.signalled || result.exitCode != exitCode ||
        result.output != output ||
        !tifftest::contains(result.errors, errorPart))
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n--- stdout ---\n"
               << output << "\n--- stderr containing ---\n"
               << errorPart << "\n=== got "
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

} // namespace tiffcmptool

#endif /* TIFF_TEST_TOOL_TIFFCMP_H */
