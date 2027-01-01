/*
 * Shared fixture and files for the in-process tests of the thumbnail modules
 * (test_tool_thumbnail_internals*.cpp), which link the tool_thumbnail
 * library.
 *
 * The tool keeps its options, the tables of its scaling and the pixels of its
 * thumbnail in file-scope variables.  Every test uses a fixture derived from
 * ThumbnailState, which frees what was allocated and gives every variable its
 * start-up value before and after the test.  The variables and their start-up
 * values are listed once, in THUMBNAIL_STATE; ThumbnailInternalsState (in
 * test_tool_thumbnail_internals.cpp) checks the list against the tool.
 */

#ifndef THUMBNAIL_INTERNALS_H
#define THUMBNAIL_INTERNALS_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "thumbnail.h"
#include "thumbnail_inputs.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_converter_internals.h"
#include "tool_converter_readback.h"
#include "tool_state_scan.h"

namespace thumbnailinternals
{

using namespace thumbnailtool;

/* The bit count and grey tables before anything has been built. */
constexpr std::array<uint8_t, 256> kZeros = {};

} // namespace thumbnailinternals

/* X(name, start-up value) for every variable which thumbnail.h declares. */
#define THUMBNAIL_STATE(X)                                                     \
    X(thumbnail_tnw, 216U)                                                     \
    X(thumbnail_tnh, 274U)                                                     \
    X(thumbnail_contrast, LINEAR)                                              \
    X(thumbnail_thumbnail, static_cast<uint8_t *>(nullptr))                    \
    X(thumbnail_photometric, static_cast<uint16_t>(0))                         \
    X(thumbnail_stepSrcWidth, 0U)                                              \
    X(thumbnail_stepDstWidth, 0U)                                              \
    X(thumbnail_src0, static_cast<uint8_t *>(nullptr))                         \
    X(thumbnail_src1, static_cast<uint16_t *>(nullptr))                        \
    X(thumbnail_src2, static_cast<uint8_t *>(nullptr))                         \
    X(thumbnail_rowoff, static_cast<uint32_t *>(nullptr))                      \
    X(thumbnail_winwidth, static_cast<uint32_t *>(nullptr))                    \
    X(thumbnail_cmap, thumbnailinternals::kZeros)                              \
    X(thumbnail_bits, thumbnailinternals::kZeros)

namespace thumbnailinternals
{

/* Free the scale tables, which thumbnail_initScale() allocates, and the
 * pixels of the thumbnail. */
inline void freeBuffers()
{
    _TIFFfree(thumbnail_src0);
    _TIFFfree(thumbnail_src1);
    _TIFFfree(thumbnail_src2);
    _TIFFfree(thumbnail_rowoff);
    _TIFFfree(thumbnail_winwidth);
    _TIFFfree(thumbnail_thumbnail);
    thumbnail_src0 = nullptr;
    thumbnail_src1 = nullptr;
    thumbnail_src2 = nullptr;
    thumbnail_rowoff = nullptr;
    thumbnail_winwidth = nullptr;
    thumbnail_thumbnail = nullptr;
}

/* Free what was allocated and give every variable its start-up value. */
inline void resetState()
{
    freeBuffers();
#define THUMBNAIL_RESET(name, value) toolstate::restore(name, value);
    THUMBNAIL_STATE(THUMBNAIL_RESET)
#undef THUMBNAIL_RESET
}

/* What main() does before the first directory, for a thumbnail of @p width
 * by @p height: the scale tables and the pixels of the thumbnail. */
inline void allocate(uint32_t width, uint32_t height)
{
    freeBuffers();
    thumbnail_tnw = width;
    thumbnail_tnh = height;
    thumbnail_initScale();
    thumbnail_thumbnail = static_cast<uint8_t *>(
        _TIFFmalloc(static_cast<tmsize_t>(width) * height));
    if (thumbnail_thumbnail == nullptr)
    {
        ADD_FAILURE() << "cannot allocate the thumbnail";
    }
}

/* The pixels of the thumbnail. */
inline Bytes thumbnailPixels()
{
    return thumbnail_thumbnail == nullptr
               ? Bytes{}
               : Bytes(thumbnail_thumbnail,
                       thumbnail_thumbnail +
                           size_t{thumbnail_tnw} * thumbnail_tnh);
}

/* The tool's start-up state. */
class ThumbnailState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

} // namespace thumbnailinternals

#endif /* THUMBNAIL_INTERNALS_H */
