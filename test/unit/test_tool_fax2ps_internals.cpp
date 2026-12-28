/*
 * In-process tests of the fax2ps modules (tools/fax2ps/), linked against the
 * tool_fax2ps library.  This file checks the reset of the tool's variables,
 * whose start-up values are those of options.c, runs.c and page.c.  runs.c is
 * tested in test_tool_fax2ps_internals_runs.cpp and select.c in
 * test_tool_fax2ps_internals_select.cpp.  The command-line behaviour, page.c
 * and the usage text of options.c are tested by test_tool_fax2ps*.cpp, which
 * run the program and reach every line of them.
 *
 * main() is not in the library: its option loop, its list of pages, its
 * copying of standard input, the trailer and the check of the writes are
 * tested only by running the program.
 */

#include <gtest/gtest.h>

#include "fax2ps_internals.h"

using namespace fax2psinternals;

namespace
{

TOOLSTATE_TESTS(Fax2PsInternalsState, FAX2PS_STATE, TIFFTEST_FAX2PS_SOURCE_DIR,
                "fax2ps.h");

} // namespace
