/*
 * The inputs of the tests of tiff2ps.  Both the child-process tests and the
 * in-process tests can include this header.
 *
 * Each image is a hand-built little-endian TIFF (tool_inputs.h) whose width,
 * length, resolution and resolution unit the test states, so that the size
 * of the page in PostScript points follows from them.
 */
#ifndef TIFF_TEST_TIFF2PS_INPUTS_H
#define TIFF_TEST_TIFF2PS_INPUTS_H

#include <cstdint>
#include <initializer_list>

#include "tiff.h"
#include "tool_inputs.h"

namespace tiff2psinputs
{

using toolinputs::Image;

/* A grey image of @p width by @p length of zeros, at @p perInch pixels per
 * inch in each direction, so that at 72 one pixel is one PostScript
 * point. */
inline Image greyAt(uint32_t width, uint32_t length, uint32_t perInch = 72)
{
    using namespace toolinputs;
    Image image;
    image.width = width;
    image.length = length;
    image.entries = {
        rationalEntry(TIFFTAG_XRESOLUTION, perInch),
        rationalEntry(TIFFTAG_YRESOLUTION, perInch),
        shortEntry(TIFFTAG_RESOLUTIONUNIT, {RESUNIT_INCH}),
    };
    return image;
}

/* @p image with the ResolutionUnit @p unit. */
inline Image withUnit(Image image, uint16_t unit)
{
    image.entries.push_back(
        toolinputs::shortEntry(TIFFTAG_RESOLUTIONUNIT, {unit}));
    return image;
}

/* @p image with the resolutions @p x and @p y, each a numerator over a
 * denominator. */
inline Image withResolution(Image image, uint32_t x, uint32_t xDenominator,
                            uint32_t y, uint32_t yDenominator)
{
    using namespace toolinputs;
    image.entries.push_back(
        rationalEntry(TIFFTAG_XRESOLUTION, x, xDenominator));
    image.entries.push_back(
        rationalEntry(TIFFTAG_YRESOLUTION, y, yDenominator));
    return image;
}

/* The image of most of the tests: 144 by 72 pixels at 72 per inch, a page of
 * 2 by 1 inches. */
inline Image wide() { return greyAt(144, 72); }

/* The same turned: 1 by 2 inches. */
inline Image tall() { return greyAt(72, 144); }

/* A CMYK image of @p width by @p length from the interleaved @p data. */
inline Image cmykImage(uint32_t width, uint32_t length,
                       const toolinputs::Bytes &data)
{
    Image image;
    image.width = width;
    image.length = length;
    image.samples = 4;
    image.photometric = PHOTOMETRIC_SEPARATED;
    image.data = data;
    return image;
}

/* @p image with @p samples to a pixel, the ExtraSamples @p meaning saying
 * what those beyond the colour samples are. */
inline Image withExtra(Image image, uint16_t samples,
                       std::initializer_list<uint16_t> meaning)
{
    image.samples = samples;
    image.entries.push_back(
        toolinputs::shortEntry(TIFFTAG_EXTRASAMPLES, meaning));
    return image;
}

} // namespace tiff2psinputs

#endif /* TIFF_TEST_TIFF2PS_INPUTS_H */
