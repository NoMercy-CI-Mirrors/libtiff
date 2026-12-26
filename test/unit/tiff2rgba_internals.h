/*
 * Shared fixture and files for the in-process tests of the tiff2rgba modules
 * (test_tool_tiff2rgba_internals*.cpp), which link the tool_tiff2rgba
 * library.
 *
 * The tool keeps its options in file-scope variables.  Every test uses a
 * fixture derived from Tiff2rgbaState, which gives them their start-up
 * values before and after the test.  The variables and their start-up values
 * are listed once, in TIFF2RGBA_STATE; Tiff2rgbaInternalsState (in
 * test_tool_tiff2rgba_internals.cpp) checks the list against the tool.
 */

#ifndef TIFF2RGBA_INTERNALS_H
#define TIFF2RGBA_INTERNALS_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include <gtest/gtest.h>

#include "tiff2rgba.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_converter_inputs.h"
#include "tool_converter_internals.h"
#include "tool_converter_readback.h"
#include "tool_sanitizers.h"

/* X(name, start-up value) for every variable which tiff2rgba.h declares. */
#define TIFF2RGBA_STATE(X)                                                     \
    X(tiff2rgba_compression, static_cast<uint16_t>(COMPRESSION_PACKBITS))      \
    X(tiff2rgba_rowsperstrip, static_cast<uint32_t>(-1))                       \
    X(tiff2rgba_process_by_block, 0)                                           \
    X(tiff2rgba_no_alpha, 0)                                                   \
    X(tiff2rgba_background, 0)                                                 \
    X(tiff2rgba_bigtiff_output, 0)                                             \
    X(tiff2rgba_maxMalloc, static_cast<tmsize_t>(256 * 1024 * 1024))

namespace tiff2rgbainternals
{

using namespace convertertool;

inline void resetState()
{
#define TIFF2RGBA_RESET(name, value) name = value;
    TIFF2RGBA_STATE(TIFF2RGBA_RESET)
#undef TIFF2RGBA_RESET
}

/* The tool's start-up state. */
class Tiff2rgbaState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

/* The file which a conversion writes to. */
class Written : public MemoryOutput
{
  public:
    /* With no tags set. */
    Written() = default;
    /* With the tags of an RGB image of @p samples samples to a pixel, which
     * tiffcvt() sets before it calls a conversion. */
    Written(uint32_t width, uint32_t length, uint16_t samples = 4)
        : MemoryOutput(samples, width, length, PHOTOMETRIC_RGB)
    {
    }

    TIFF *tif() const { return get(); }
};

/* The interleaved RGB samples of @p pixels pixels, different in each pixel
 * and each sample. */
inline Bytes rampRgb(size_t pixels)
{
    Bytes rgb(pixels * 3);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = static_cast<uint8_t>(i * 7 + i / 3);
    }
    return rgb;
}

/* A 4 by 5 RGB image of rampRgb(20) in strips of two rows, the last of one,
 * which the builder's strips of equal size cannot make: its data follows the
 * 8 bytes of the header. */
inline Image threeStrips()
{
    Image image = rgbImage(4, 5, rampRgb(20));
    image.rowsPerStrip = 2;
    image.entries = {
        tiffcmptool::arrayEntry(TIFFTAG_STRIPOFFSETS, TIFF_LONG, {8, 32, 56}),
        tiffcmptool::arrayEntry(TIFFTAG_STRIPBYTECOUNTS, TIFF_LONG,
                                {24, 24, 12})};
    return image;
}

#ifdef GTEST_HAS_DEATH_TEST
/* The death tests of the block conversion are not run under a sanitizer, as
 * the tool exits there without freeing what it holds.  This is caution: no
 * run of them with a leak detector has been tried. */
#ifdef TIFFTEST_SANITIZER_ALLOCATOR
#define TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER()                            \
    GTEST_SKIP() << "the tool exits without freeing what it holds"
#else
#define TIFF2RGBA_SKIP_DEATH_TEST_UNDER_SANITIZER() static_cast<void>(0)
#endif
#endif /* GTEST_HAS_DEATH_TEST */

} // namespace tiff2rgbainternals

#endif /* TIFF2RGBA_INTERNALS_H */
