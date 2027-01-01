/*
 * Shared fixture for the in-process tests of the pal2rgb modules
 * (test_tool_pal2rgb_internals*.cpp), which link the tool_pal2rgb library.
 *
 * The tool keeps the compression options in file-scope variables.  Every test
 * uses a fixture derived from Pal2rgbState, which gives them their start-up
 * values before and after the test.  The variables and their start-up values
 * are listed once, in PAL2RGB_STATE; Pal2rgbInternalsState (in
 * test_tool_pal2rgb_internals.cpp) checks the list against the tool.
 */

#ifndef PAL2RGB_INTERNALS_H
#define PAL2RGB_INTERNALS_H

#include <cstdint>

#include <gtest/gtest.h>

#include "pal2rgb.h"
#include "tiffio.h"

/* X(name, start-up value) for every variable which pal2rgb.h declares. */
#define PAL2RGB_STATE(X)                                                       \
    X(pal2rgb_compression, static_cast<uint16_t>(-1))                          \
    X(pal2rgb_predictor, static_cast<uint16_t>(0))                             \
    X(pal2rgb_quality, 75)                                                     \
    X(pal2rgb_jpegcolormode, JPEGCOLORMODE_RGB)

namespace pal2rgbinternals
{

inline void resetState()
{
#define PAL2RGB_RESET(name, value) name = value;
    PAL2RGB_STATE(PAL2RGB_RESET)
#undef PAL2RGB_RESET
}

/* The tool's start-up state. */
class Pal2rgbState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

} // namespace pal2rgbinternals

#endif /* PAL2RGB_INTERNALS_H */
