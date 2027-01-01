/*
 * Shared fixture for the in-process tests of the tiff2bw modules
 * (test_tool_tiff2bw_internals*.cpp), which link the tool_tiff2bw library.
 *
 * The tool keeps the channel weights and the compression options in
 * file-scope variables.  Every test uses a fixture derived from
 * Tiff2bwState, which gives them their start-up values before and after the
 * test.  The variables and their start-up values are listed once, in
 * TIFF2BW_STATE; Tiff2bwInternalsState (in test_tool_tiff2bw_internals.cpp)
 * checks the list against the tool.
 */

#ifndef TIFF2BW_INTERNALS_H
#define TIFF2BW_INTERNALS_H

#include <cstdint>

#include <gtest/gtest.h>

#include "tiff2bw.h"
#include "tiffio.h"

/* X(name, start-up value) for every variable which tiff2bw.h declares. */
#define TIFF2BW_STATE(X)                                                       \
    X(tiff2bw_RED, PCT(30))                                                    \
    X(tiff2bw_GREEN, PCT(59))                                                  \
    X(tiff2bw_BLUE, PCT(11))                                                   \
    X(tiff2bw_compression, static_cast<uint16_t>(-1))                          \
    X(tiff2bw_predictor, static_cast<uint16_t>(0))                             \
    X(tiff2bw_jpegcolormode, JPEGCOLORMODE_RGB)                                \
    X(tiff2bw_quality, 75)

namespace tiff2bwinternals
{

inline void resetState()
{
#define TIFF2BW_RESET(name, value) name = value;
    TIFF2BW_STATE(TIFF2BW_RESET)
#undef TIFF2BW_RESET
}

/* The tool's start-up state. */
class Tiff2bwState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

} // namespace tiff2bwinternals

#endif /* TIFF2BW_INTERNALS_H */
