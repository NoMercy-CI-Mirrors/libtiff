/*
 * Shared fixture and files for the in-process tests of the tiffdither modules
 * (test_tool_tiffdither_internals*.cpp), which link the tool_tiffdither
 * library.
 *
 * The tool keeps the size of the image, the threshold and its compression
 * options in file-scope variables.  Every test uses a fixture derived from
 * TiffditherState, which gives them their start-up values before and after the
 * test.  The variables and their start-up values are listed once, in
 * TIFFDITHER_STATE; TiffditherInternalsState (in
 * test_tool_tiffdither_internals.cpp) checks the list against the tool.
 */

#ifndef TIFFDITHER_INTERNALS_H
#define TIFFDITHER_INTERNALS_H

#include <cstdint>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffdither.h"
#include "tiffdither_inputs.h"
#include "tiffio.h"
#include "tool_converter_internals.h"

/* X(name, start-up value) for every variable which tiffdither.h declares. */
#define TIFFDITHER_STATE(X)                                                    \
    X(tiffdither_imagewidth, static_cast<uint32_t>(0))                         \
    X(tiffdither_imagelength, static_cast<uint32_t>(0))                        \
    X(tiffdither_threshold, 128)                                               \
    X(tiffdither_compression, static_cast<uint16_t>(COMPRESSION_PACKBITS))     \
    X(tiffdither_predictor, static_cast<uint16_t>(0))                          \
    X(tiffdither_group3options, static_cast<uint32_t>(0))

namespace tiffditherinternals
{

using namespace tiffdithertool;

inline void resetState()
{
#define TIFFDITHER_RESET(name, value) name = value;
    TIFFDITHER_STATE(TIFFDITHER_RESET)
#undef TIFFDITHER_RESET
}

/* The tool's start-up state. */
class TiffditherState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

} // namespace tiffditherinternals

#endif /* TIFFDITHER_INTERNALS_H */
