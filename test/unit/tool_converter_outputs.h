/*
 * What the child-process tests of the tools which convert one colour image
 * into another (tiff2bw and pal2rgb) use to check a run; they read its
 * output with tool_converter_readback.h.
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H
#define TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H

#include <gtest/gtest.h>

#include "tool_cli.h"
#include "tool_converter_readback.h"
#include "tool_runner.h"

namespace convertertool
{

using tifftest::ToolResult;

/* The run succeeded and wrote nothing on either stream. */
inline testing::AssertionResult quiet(const ToolResult &result)
{
    return tifftest::ranExactly(result, 0, "", "");
}

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H */
