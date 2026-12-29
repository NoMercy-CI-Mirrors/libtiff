/*
 * Shared fixture for the in-process tests of the fax2ps modules
 * (test_tool_fax2ps_internals*.cpp), which link the tool_fax2ps library.
 *
 * The tool keeps its options, the row counter, the page count and the exit
 * status in file-scope variables.  Every test uses a fixture derived from
 * Fax2psState, which gives every variable its start-up value before and after
 * the test.  The variables and their start-up values are listed once, in
 * FAX2PS_STATE; Fax2PsInternalsState (in test_tool_fax2ps_internals.cpp)
 * checks the list against the tool.
 *
 * The tool writes its PostScript to standard output, through the buffer of
 * stdout: a test captures it with tifftest::capture() (tiff_test_support.h)
 * and flushes stdout within the call.
 */

#ifndef FAX2PS_INTERNALS_H
#define FAX2PS_INTERNALS_H

#ifdef _WIN32
/* tif_config.h lets tiffio.h include windows.h, which is to define no min or
 * max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "tif_config.h"

#include <cstdlib>

#include <gtest/gtest.h>

#include "fax2ps.h"
#include "tool_state_scan.h"

/* X(name, start-up value) for every variable which fax2ps.h declares. */
#define FAX2PS_STATE(X)                                                        \
    X(fax2ps_defxres, 204.0f)                                                  \
    X(fax2ps_defyres, 98.0f)                                                   \
    X(fax2ps_pageWidth, 0.0f)                                                  \
    X(fax2ps_pageHeight, 0.0f)                                                 \
    X(fax2ps_scaleToPage, 0)                                                   \
    X(fax2ps_maxline, 512)                                                     \
    X(fax2ps_row, 0)                                                           \
    X(fax2ps_totalPages, 0)                                                    \
    X(fax2ps_headerDone, 0)                                                    \
    X(fax2ps_status, EXIT_SUCCESS)

namespace fax2psinternals
{

/* The tool's start-up state. */
class Fax2psState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

    static void reset()
    {
#define FAX2PS_RESET(name, value) toolstate::restore(name, value);
        FAX2PS_STATE(FAX2PS_RESET)
#undef FAX2PS_RESET
    }
};

} // namespace fax2psinternals

#endif /* FAX2PS_INTERNALS_H */
