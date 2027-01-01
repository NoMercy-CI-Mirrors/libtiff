/*
 * In-process tests of runs.c of fax2ps: fax2ps_printruns() with stated run
 * arrays, which the decoder passes to it as the lengths of the white and black
 * runs of a row, the first white.  The alphabet of the data is that described
 * in tool_fax2ps_reader.h; the expected text is worked out by hand from it.
 */

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include <gtest/gtest.h>

#include "fax2ps_internals.h"
#include "tiff_test_support.h"
#include "tool_fax2ps_reader.h"

using namespace fax2psinternals;
using fax2pstool::pixelsOf;

namespace
{

using Fax2PsInternalsRuns = Fax2psState;

/* The text which fax2ps_printruns() writes for a row of @p width pixels with
 * the runs @p runs, which it may change. */
template <size_t N>
std::string rowText(std::array<uint32_t, N> &runs, uint32_t width)
{
    const tifftest::Output result = tifftest::capture(
        [&runs, width]
        {
            fax2ps_printruns(nullptr, runs.data(), runs.data() + runs.size(),
                             width);
            (void)std::fflush(stdout);
        });
    EXPECT_EQ(result.err, "");
    return result.out;
}

/* White 4, black 2 is the pattern '#', black 6 'c', and the white run at the
 * end of the row is not written.  Each call writes the next row number. */
TEST_F(Fax2PsInternalsRuns, ARowIsItsNumberAndThePatternsOfItsRuns)
{
    std::array<uint32_t, 3> runs{4, 8, 4};
    EXPECT_EQ(rowText(runs, 16), "0 m(#c)s\n");
    EXPECT_EQ(rowText(runs, 16), "1 m(#c)s\n");
    EXPECT_EQ(fax2ps_row, 2);
    EXPECT_EQ(runs, (std::array<uint32_t, 3>{4, 8, 4}));
}

TEST_F(Fax2PsInternalsRuns, ARowWithoutRunsHasNoData)
{
    fax2ps_row = 41;
    std::array<uint32_t, 1> runs{0};
    const tifftest::Output result = tifftest::capture(
        [&runs]
        {
            fax2ps_printruns(nullptr, runs.data(), runs.data(), 16);
            (void)std::fflush(stdout);
        });
    EXPECT_EQ(result.out, "41 m()s\n");
    EXPECT_EQ(fax2ps_row, 42);
}

/* 1016 pixels are one run of each width but the last three. */
TEST_F(Fax2PsInternalsRuns, ARunIsWrittenAsTheWidestLettersFirst)
{
    std::array<uint32_t, 2> runs{1016, 1016};
    EXPECT_EQ(rowText(runs, 2032), "0 m(defghijnopqrst)s\n");
}

/* The line length counts the characters of the data, letters and patterns
 * alike. */
TEST_F(Fax2PsInternalsRuns, TheDataBreaksAfterTheLineLength)
{
    fax2ps_maxline = 3;
    std::array<uint32_t, 2> black{0, 1728};
    EXPECT_EQ(rowText(black, 1728), "0 m(nnn\npq)s\n");
    fax2ps_maxline = 1;
    std::array<uint32_t, 3> patterns{4, 8, 4};
    EXPECT_EQ(rowText(patterns, 16), "1 m(#\nc)s\n");
}

/* A run which passes the width, read at the start of a letter, is cut to it
 * in the array too.  The decoder's runs add up to the width, so no input gives
 * fax2ps such a run. */
TEST_F(Fax2PsInternalsRuns, ARunPastTheWidthIsCutToIt)
{
    std::array<uint32_t, 2> black{0, 100};
    EXPECT_EQ(rowText(black, 16), "0 m(s)s\n");
    EXPECT_EQ(black[1], 16U);

    std::array<uint32_t, 1> white{100};
    EXPECT_EQ(rowText(white, 16), "1 m()s\n");
    EXPECT_EQ(white[0], 16U);
}

/* The same for a run read while a pattern is being filled: the black run of
 * 100 is cut to the 12 pixels which remain.  The empty run after it keeps the
 * loop over the runs going until they are all written (see the next test). */
TEST_F(Fax2PsInternalsRuns, ARunPastTheWidthIsCutWithinAPatternToo)
{
    std::array<uint32_t, 3> runs{4, 100, 0};
    EXPECT_EQ(rowText(runs, 16), "0 m(#tS)s\n");
    EXPECT_EQ(runs[1], 12U);
    EXPECT_EQ(pixelsOf("#tS"), "....############");
}

/* One white pixel and fifteen black: the first pattern takes five of the
 * black pixels, the loop over the runs then ends, and the other ten are not
 * written.
 * See issue #1311. */
TEST_F(Fax2PsInternalsRuns, ABlackRunAtTheEndOfARowIsCutShort)
{
    std::array<uint32_t, 2> runs{1, 15};
    EXPECT_EQ(rowText(runs, 16), "0 m(B)s\n");
    EXPECT_EQ(pixelsOf("B"), ".#####");
}

} // namespace
