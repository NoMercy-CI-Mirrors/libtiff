/*
 * What the tests of the tools which convert one colour image into another
 * (tiff2bw and pal2rgb) use to check a run and to read its output.  The
 * tags are those which tool_converter_inputs.h writes.
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H
#define TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_inputs.h"
#include "tool_runner.h"

namespace convertertool
{

using tifftest::ToolResult;

/* The run succeeded and wrote nothing on either stream. */
inline testing::AssertionResult quiet(const ToolResult &result)
{
    return tifftest::ranExactly(result, 0, "", "");
}

/* An open output, closed when it goes out of scope.  Strip chopping is
 * off, so that the strips read are those in the file. */
class Output
{
  public:
    explicit Output(const std::string &path) : tif(TIFFOpen(path.c_str(), "rc"))
    {
    }
    Output(const Output &) = delete;
    Output &operator=(const Output &) = delete;
    ~Output()
    {
        if (tif != nullptr)
        {
            TIFFClose(tif);
        }
    }

    TIFF *const tif;
};

/* The 8-bit samples of the current directory of @p path, row by row; empty
 * when a row cannot be read. */
inline Bytes samples(const std::string &path)
{
    const Output output(path);
    if (output.tif == nullptr)
    {
        return {};
    }
    uint32_t width = 0;
    uint32_t length = 0;
    TIFFGetField(output.tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(output.tif, TIFFTAG_IMAGELENGTH, &length);
    if (TIFFScanlineSize(output.tif) != static_cast<tmsize_t>(width))
    {
        return {};
    }
    Bytes all(static_cast<size_t>(width) * length);
    for (uint32_t row = 0; row < length; row++)
    {
        if (TIFFReadScanline(output.tif,
                             all.data() + static_cast<size_t>(row) * width, row,
                             0) != 1)
        {
            return {};
        }
    }
    return all;
}

/* A 16-bit tag of @p path, or 0xFFFF when the file lacks it. */
inline uint16_t tag16(const std::string &path, uint32_t tag)
{
    const Output output(path);
    uint16_t value = 0;
    if (output.tif == nullptr || TIFFGetField(output.tif, tag, &value) != 1)
    {
        return 0xFFFF;
    }
    return value;
}

/* The value of the tag @p what of the open file @p tif; empty when it
 * lacks the tag. */
inline std::string tagText(TIFF *tif, const TagValue &what)
{
    std::ostringstream text;
    switch (what.kind)
    {
        case Kind::u16:
        {
            uint16_t value = 0;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::u32:
        {
            uint32_t value = 0;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::u16Pair:
        {
            uint16_t first = 0;
            uint16_t second = 0;
            if (TIFFGetField(tif, what.tag, &first, &second) == 1)
            {
                text << first << ' ' << second;
            }
            break;
        }
        case Kind::extraSamples:
        {
            uint16_t count = 0;
            uint16_t *values = nullptr;
            if (TIFFGetField(tif, what.tag, &count, &values) == 1 && count != 0)
            {
                text << count << ':';
                for (uint16_t i = 0; i < count; i++)
                {
                    text << ' ' << values[i];
                }
            }
            break;
        }
        case Kind::real:
        {
            float value = 0.0F;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::realArray2:
        case Kind::realArray3:
        case Kind::realArray6:
        {
            const int count = what.kind == Kind::realArray2   ? 2
                              : what.kind == Kind::realArray3 ? 3
                                                              : 6;
            float *values = nullptr;
            if (TIFFGetField(tif, what.tag, &values) == 1)
            {
                for (int i = 0; i < count; i++)
                {
                    text << (i == 0 ? "" : " ") << values[i];
                }
            }
            break;
        }
        case Kind::ascii:
        {
            char *value = nullptr;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::doubleValue:
        {
            double value = 0.0;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
    }
    return text.str();
}

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_OUTPUTS_H */
