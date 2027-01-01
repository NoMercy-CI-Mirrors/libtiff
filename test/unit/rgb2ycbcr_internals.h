/*
 * Shared fixture and files for the in-process tests of the rgb2ycbcr modules
 * (test_tool_rgb2ycbcr_internals*.cpp), which link the tool_rgb2ycbcr
 * library.
 *
 * The tool keeps its options and its luma tables in file-scope variables.
 * Every test uses a fixture derived from Rgb2YCbCrState, which frees the
 * tables and gives every variable its start-up value before and after the
 * test.  The variables and their start-up values are listed once, in
 * RGB2YCBCR_STATE; Rgb2YCbCrInternalsState (in
 * test_tool_rgb2ycbcr_internals.cpp) checks the list against the tool.
 */

#ifndef RGB2YCBCR_INTERNALS_H
#define RGB2YCBCR_INTERNALS_H

#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "rgb2ycbcr.h"
#include "rgb2ycbcr_inputs.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_converter_internals.h"
#include "tool_converter_readback.h"
#include "tool_state_scan.h"

namespace rgb2ycbcrinternals
{

using namespace rgb2ycbcrtool;

/* The luma coefficients of CCIR Rec 601-1, and the ReferenceBlackWhite without
 * headroom or footroom. */
constexpr std::array<float, 3> kStartCoefficients = {.299f, .587f, .114f};
constexpr std::array<float, 6> kStartReferenceBlackWhite = {
    0.f, 255.f, 128.f, 255.f, 128.f, 255.f};

} // namespace rgb2ycbcrinternals

/* X(name, start-up value) for every variable which rgb2ycbcr.h declares. */
#define RGB2YCBCR_STATE(X)                                                     \
    X(rgb2ycbcr_compression, static_cast<uint16_t>(COMPRESSION_PACKBITS))      \
    X(rgb2ycbcr_rowsperstrip, static_cast<uint32_t>(-1))                       \
    X(rgb2ycbcr_horizSubSampling, static_cast<uint16_t>(2))                    \
    X(rgb2ycbcr_vertSubSampling, static_cast<uint16_t>(2))                     \
    X(rgb2ycbcr_ycbcrCoeffs, rgb2ycbcrinternals::kStartCoefficients)           \
    X(rgb2ycbcr_refBlackWhite, rgb2ycbcrinternals::kStartReferenceBlackWhite)  \
    X(rgb2ycbcr_lumaRed, static_cast<float *>(nullptr))                        \
    X(rgb2ycbcr_lumaGreen, static_cast<float *>(nullptr))                      \
    X(rgb2ycbcr_lumaBlue, static_cast<float *>(nullptr))                       \
    X(rgb2ycbcr_D1, 0.f)                                                       \
    X(rgb2ycbcr_D2, 0.f)                                                       \
    X(rgb2ycbcr_Yzero, 0)

namespace rgb2ycbcrinternals
{

/* Free the luma tables, which rgb2ycbcr_setupLumaTables() replaces without
 * freeing. */
inline void freeLumaTables()
{
    _TIFFfree(rgb2ycbcr_lumaRed);
    _TIFFfree(rgb2ycbcr_lumaGreen);
    _TIFFfree(rgb2ycbcr_lumaBlue);
    rgb2ycbcr_lumaRed = nullptr;
    rgb2ycbcr_lumaGreen = nullptr;
    rgb2ycbcr_lumaBlue = nullptr;
}

/* Free the luma tables and give every variable its start-up value. */
inline void resetState()
{
    freeLumaTables();
#define RGB2YCBCR_RESET(name, value) toolstate::restore(name, value);
    RGB2YCBCR_STATE(RGB2YCBCR_RESET)
#undef RGB2YCBCR_RESET
}

/* The tool's start-up state. */
class Rgb2YCbCrState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

/* The raster which TIFFReadRGBAImage() makes of the interleaved samples
 * @p rgb of an image of @p width by @p height: the rows from the bottom one
 * up, each pixel opaque. */
inline std::vector<uint32_t> rasterOf(const Bytes &rgb, uint32_t width,
                                      uint32_t height)
{
    std::vector<uint32_t> raster(size_t{width} * height);
    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            const size_t at = (size_t{y} * width + x) * 3;
            raster[size_t{height - 1 - y} * width + x] =
                uint32_t{rgb[at]} | (uint32_t{rgb[at + 1]} << 8) |
                (uint32_t{rgb[at + 2]} << 16) | 0xFF000000U;
        }
    }
    return raster;
}

/* A file in memory which the library may give no allocation of more than
 * @p limit bytes, open with @p mode. */
class LimitedTiff
{
  public:
    LimitedTiff(const char *mode, tmsize_t limit, const Bytes &file = {})
    {
        memory_.data() = file;
        TIFFOpenOptionsSetMaxSingleMemAlloc(library_.options(), limit);
        tif_ = memory_.open(mode, library_.options());
        if (tif_ == nullptr)
        {
            ADD_FAILURE() << "cannot open the file";
        }
    }
    ~LimitedTiff()
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
        }
    }
    LimitedTiff(const LimitedTiff &) = delete;
    LimitedTiff &operator=(const LimitedTiff &) = delete;

    TIFF *get() const { return tif_; }
    tifftest::ErrorCapture &library() { return library_; }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

} // namespace rgb2ycbcrinternals

#endif /* RGB2YCBCR_INTERNALS_H */
