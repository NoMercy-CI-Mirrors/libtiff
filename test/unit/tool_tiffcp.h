/*
 * Helpers shared by the files of the black-box tests of the tiffcp
 * command-line tool (test_tool_tiffcp*.cpp).
 */
#ifndef TIFF_TEST_TOOL_TIFFCP_H
#define TIFF_TEST_TOOL_TIFFCP_H

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_runner.h"

namespace tiffcptool
{

using tifftest::runTool;
using tifftest::ToolResult;

/* Read a single uint16 tag; 0 when absent. */
inline uint16_t readTag16(const std::string &path, uint32_t tag)
{
    uint16_t value = 0;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif != nullptr)
    {
        (void)TIFFGetFieldDefaulted(tif, tag, &value);
        TIFFClose(tif);
    }
    return value;
}

/* Read a single uint32 tag; 0 when absent. */
inline uint32_t readTag32(const std::string &path, uint32_t tag)
{
    uint32_t value = 0;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif != nullptr)
    {
        (void)TIFFGetField(tif, tag, &value);
        TIFFClose(tif);
    }
    return value;
}

/* Accumulate every scanline of every directory, for files that cannot be
 * decoded to RGBA (e.g. 64-bit floating point samples).  Returns false on
 * any read failure. */
inline bool readScanlines(const std::string &path, std::vector<uint8_t> &data,
                          uint32_t &width, uint32_t &length)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return false;
    }
    width = 0;
    length = 0;
    (void)TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    (void)TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    tmsize_t scanline = TIFFScanlineSize(tif);
    if (scanline <= 0)
    {
        TIFFClose(tif);
        return false;
    }
    data.assign(static_cast<size_t>(scanline) * length, 0);
    for (uint32_t row = 0; row < length; row++)
    {
        if (TIFFReadScanline(tif,
                             data.data() + static_cast<size_t>(scanline) * row,
                             row) < 0)
        {
            TIFFClose(tif);
            return false;
        }
    }
    TIFFClose(tif);
    return true;
}

/* GTEST_SKIP() only returns from the function it appears in, so the
 * guard must be a macro used directly in the test body. */
#define SKIP_WITHOUT_CODEC(compression, name)                                  \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << (name) << " support is not configured";            \
    } while (0)

inline ToolResult runTiffcp(const std::vector<std::string> &args)
{
    return runTool("tiffcp", args);
}

/* Run tiffcp and require success; on failure the captured stderr is shown. */
inline void runTiffcpOk(const std::vector<std::string> &args)
{
    ToolResult result = runTiffcp(args);
    ASSERT_EQ(result.exitCode, 0) << "tiffcp failed; stderr:\n"
                                  << result.errors << "\nstdout:\n"
                                  << result.output;
}

} // namespace tiffcptool

#endif /* TIFF_TEST_TOOL_TIFFCP_H */
