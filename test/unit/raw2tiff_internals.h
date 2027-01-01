/*
 * Shared fixture for the in-process tests of the raw2tiff modules
 * (test_tool_raw2tiff_internals*.cpp), which link the tool_raw2tiff library.
 *
 * The tool keeps its options in file-scope variables.  Every test uses a
 * fixture derived from Raw2tiffState, which gives every variable its start-up
 * value before and after the test.  The variables and their start-up values are
 * listed once, in RAW2TIFF_STATE; Raw2TiffInternalsState (in
 * test_tool_raw2tiff_internals.cpp) checks the list against the tool.  The
 * tool's library keeps no allocation.
 */

#ifndef RAW2TIFF_INTERNALS_H
#define RAW2TIFF_INTERNALS_H

#include <cstdint>

#include <gtest/gtest.h>

#include "raw2tiff.h"
#include "tiffio.h"
#include "tool_state_scan.h"

/* X(name, start-up value) for every variable which raw2tiff.h declares. */
#define RAW2TIFF_STATE(X)                                                      \
    X(raw2tiff_compression, static_cast<uint16_t>(-1))                         \
    X(raw2tiff_jpegcolormode, static_cast<int>(JPEGCOLORMODE_RGB))             \
    X(raw2tiff_quality, 75)                                                    \
    X(raw2tiff_predictor, static_cast<uint16_t>(0))

namespace raw2tiffinternals
{

/* The tool's start-up state. */
class Raw2tiffState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

    static void reset()
    {
#define RAW2TIFF_RESET(name, value) toolstate::restore(name, value);
        RAW2TIFF_STATE(RAW2TIFF_RESET)
#undef RAW2TIFF_RESET
    }
};

} // namespace raw2tiffinternals

#endif /* RAW2TIFF_INTERNALS_H */
