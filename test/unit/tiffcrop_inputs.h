/*
 * The images which the tests of tiffcrop build: a grid of samples whose
 * values tell one pixel from another, the tags which give an image its
 * resolution, and files of several images.  Both the child-process tests and
 * the in-process tests can include this header.
 */
#ifndef TIFF_TEST_TIFFCROP_INPUTS_H
#define TIFF_TEST_TIFFCROP_INPUTS_H

#include <cstddef>
#include <cstdint>
#include <vector>

#include "tool_samples.h"

namespace tiffcropinputs
{

/* An image in which the sample @p s of the pixel in column x of row y is
 * the number of that sample, counted from the top left and from @p first,
 * modulo the range of the depth. */
inline toolsamples::Raster grid(uint32_t width, uint32_t length,
                                uint16_t samples = 1, uint16_t bits = 8,
                                uint32_t first = 0)
{
    toolsamples::Raster image =
        toolsamples::blank(width, length, samples, bits);
    const uint64_t range = uint64_t{toolsamples::maxValue(bits)} + 1;
    for (size_t i = 0; i < image.values.size(); i++)
    {
        image.values[i] = static_cast<uint32_t>((first + i) % range);
    }
    return image;
}

/* An image for inputs of more than 256 samples, where grid() repeats: each
 * value is the top byte of a mixing of the number of the sample, so that no
 * small block of the image occurs twice in it. */
inline toolsamples::Raster patterned(uint32_t width, uint32_t length,
                                     uint16_t samples = 1)
{
    toolsamples::Raster image = toolsamples::blank(width, length, samples, 8);
    for (size_t i = 0; i < image.values.size(); i++)
    {
        uint32_t mixed = static_cast<uint32_t>(i) * 2654435761U;
        mixed ^= mixed >> 15;
        mixed *= 2246822519U;
        mixed ^= mixed >> 13;
        image.values[i] = mixed >> 24;
    }
    return image;
}

/* An image of 1 to 32 bits a sample whose samples take values over the whole
 * range of the depth, the high bits among them: each is the top bits of a
 * mixing of the number of the sample. */
inline toolsamples::Raster noise(uint32_t width, uint32_t length,
                                 uint16_t samples, uint16_t bits)
{
    toolsamples::Raster image =
        toolsamples::blank(width, length, samples, bits);
    for (size_t i = 0; i < image.values.size(); i++)
    {
        uint32_t mixed = static_cast<uint32_t>(i + 1) * 2654435761U;
        mixed ^= mixed >> 15;
        mixed *= 2246822519U;
        mixed ^= mixed >> 13;
        image.values[i] = mixed >> (32 - bits);
    }
    return image;
}

/* @p layout with a resolution of @p x by @p y pixels to the unit @p unit. */
inline toolsamples::Layout resolved(toolsamples::Layout layout = {},
                                    uint32_t x = 72, uint32_t y = 72,
                                    uint16_t unit = RESUNIT_INCH)
{
    const toolsamples::RawTiff maker = toolsamples::maker(layout.order);
    layout.entries.push_back(maker.entryRational(TIFFTAG_XRESOLUTION, x, 1));
    layout.entries.push_back(maker.entryRational(TIFFTAG_YRESOLUTION, y, 1));
    layout.entries.push_back(maker.entryShort(TIFFTAG_RESOLUTIONUNIT, {unit}));
    return layout;
}

/* The bytes of a little-endian file of the images @p images, in order. */
inline toolsamples::Bytes
filePages(const std::vector<toolsamples::Raster> &images,
          const toolsamples::Layout &layout = {})
{
    toolsamples::RawTiff raw = toolsamples::maker(layout.order);
    for (const toolsamples::Raster &image : images)
    {
        toolsamples::addImage(raw, image, layout);
    }
    return raw.bytes();
}

/* An image and how the file holds it. */
struct Page
{
    toolsamples::Raster image;
    toolsamples::Layout layout;
};

/* The bytes of a little-endian file of @p pages, in order, each with its own
 * layout.  The byte order of every layout must be little-endian. */
inline toolsamples::Bytes filePages(const std::vector<Page> &pages)
{
    toolsamples::RawTiff raw =
        toolsamples::maker(toolsamples::ByteOrder::little);
    for (const Page &page : pages)
    {
        toolsamples::addImage(raw, page.image, page.layout);
    }
    return raw.bytes();
}

/* @p layout with the PageNumber tag @p page of @p total. */
inline toolsamples::Layout numberedPage(toolsamples::Layout layout,
                                        uint16_t page, uint16_t total)
{
    layout.entries.push_back(
        toolinputs::shortEntry(TIFFTAG_PAGENUMBER, {page, total}));
    return layout;
}

} // namespace tiffcropinputs

#endif /* TIFF_TEST_TIFFCROP_INPUTS_H */
