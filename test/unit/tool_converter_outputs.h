/*
 * What the child-process tests of the tools which convert one colour image
 * into another (tiff2bw, pal2rgb and tiff2rgba) use to check a run; they read
 * its output with tool_converter_readback.h.
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H
#define TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H

#include <algorithm>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_cli.h"
#include "tool_converter_readback.h"
#include "tool_runner.h"

namespace convertertool
{

using tifftest::ToolResult;

/* Skip the test when the codec is missing. */
#define SKIP_WITHOUT(compression)                                              \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << "codec " << (compression) << " is not configured"; \
    } while (0)

/* The input and output files of one test of @p tool, removed when it ends.
 * Their names depend only on the test, so a test has one of these at a
 * time. */
class ToolFiles
{
  public:
    explicit ToolFiles(const std::string &tool)
        : names_("tool_" + tool + "_"), tool_(tool), in(names_.name("in.tif")),
          out(names_.name("out.tif"))
    {
    }

    /* Write @p images to in. */
    void write(const std::vector<Image> &images) const
    {
        tifftest::writeBytes(in, fileBytes(images));
    }

    /* Run the tool with @p options from in to out. */
    ToolResult run(const std::vector<std::string> &options = {}) const
    {
        std::vector<std::string> args(options.size() + 2);
        std::copy(options.begin(), options.end(), args.begin());
        args[options.size()] = in;
        args[options.size() + 1] = out;
        return tifftest::runTool(tool_.c_str(), args);
    }

    /* Write @p image and run the tool on it. */
    ToolResult convert(const Image &image,
                       const std::vector<std::string> &options = {}) const
    {
        write({image});
        return run(options);
    }

  private:
    tifftest::ScratchNames names_;
    const std::string tool_;

  public:
    const std::string in;
    const std::string out;
};

/* The run succeeded and wrote nothing on either stream. */
inline testing::AssertionResult quiet(const ToolResult &result)
{
    return tifftest::ranExactly(result, 0, "", "");
}

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H */
