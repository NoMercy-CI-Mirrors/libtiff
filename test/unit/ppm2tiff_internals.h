/*
 * Shared fixture for the in-process tests of the ppm2tiff modules
 * (test_tool_ppm2tiff_internals*.cpp), which link the tool_ppm2tiff library.
 *
 * The tool keeps its options in file-scope variables.  Every test uses a
 * fixture derived from Ppm2tiffState, which gives every variable its start-up
 * value before and after the test.  The variables and their start-up values are
 * listed once, in PPM2TIFF_STATE; Ppm2TiffInternalsState (in
 * test_tool_ppm2tiff_internals.cpp) checks the list against the tool.  The
 * tool's library allocates nothing.
 */

#ifndef PPM2TIFF_INTERNALS_H
#define PPM2TIFF_INTERNALS_H

#include <cstdint>

#include <gtest/gtest.h>

#include "ppm2tiff.h"
#include "tiffio.h"
#include "tool_state_scan.h"

/* X(name, start-up value) for every variable which ppm2tiff.h declares. */
#define PPM2TIFF_STATE(X)                                                      \
    X(ppm2tiff_compression, static_cast<uint16_t>(COMPRESSION_PACKBITS))       \
    X(ppm2tiff_predictor, static_cast<uint16_t>(0))                            \
    X(ppm2tiff_quality, 75)                                                    \
    X(ppm2tiff_jpegcolormode, static_cast<int>(JPEGCOLORMODE_RGB))             \
    X(ppm2tiff_g3opts, 0U)

namespace ppm2tiffinternals
{

/* The tool's start-up state. */
class Ppm2tiffState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

  private:
    static void reset()
    {
#define PPM2TIFF_RESET(name, value) toolstate::restore(name, value);
        PPM2TIFF_STATE(PPM2TIFF_RESET)
#undef PPM2TIFF_RESET
    }
};

} // namespace ppm2tiffinternals

#endif /* PPM2TIFF_INTERNALS_H */
