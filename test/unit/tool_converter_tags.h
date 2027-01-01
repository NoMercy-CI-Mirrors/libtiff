/*
 * The inputs of the tests of the copying of tags by the tools which convert
 * one colour image into another: a small image, the tags of copyableTags() by
 * name, and tables of values.  The in-process tests of tiff2bw and pal2rgb and
 * the child-process tests of rgb2ycbcr and thumbnail include it.
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_TAGS_H
#define TIFF_TEST_TOOL_CONVERTER_TAGS_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_converter_inputs.h"

namespace convertertool
{

/* The count which a tool's table gives a tag of a variable number of
 * values. */
constexpr uint16_t kAsTheTable = static_cast<uint16_t>(-1);

/* A 4 by 2 RGB image. */
inline Image plain() { return rgbImage(4, 2, Bytes(24)); }

/* The tag of copyableTags() called @p name, for an image of @p perPixel
 * samples. */
inline TagValue named(const std::string &name, size_t perPixel = 3)
{
    for (const TagValue &what : copyableTags(perPixel))
    {
        if (name == what.name)
        {
            return what;
        }
    }
    ADD_FAILURE() << "no tag " << name;
    return copyableTags(perPixel).front();
}

/* plain() with the tag @p what. */
inline Image with(const TagValue &what)
{
    Image image = plain();
    image.entries = {what.entry};
    return image;
}

/* Three tables of 256 entries, one after another. */
inline std::vector<uint32_t> tables()
{
    std::vector<uint32_t> values(768);
    for (size_t i = 0; i < values.size(); i++)
    {
        values[i] = static_cast<uint32_t>(i * 80);
    }
    return values;
}

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_TAGS_H */
