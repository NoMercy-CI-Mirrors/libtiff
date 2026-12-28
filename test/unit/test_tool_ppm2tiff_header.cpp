/*
 * The header and size checks of ppm2tiff (tools/ppm2tiff/), and what a run
 * which fails on them leaves behind.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_ppm2tiff.h"
#include "tool_sanitizers.h"

namespace
{

using namespace ppm2tifftool;
using namespace std::string_literals;

/* The samples of the 2 by 2 grey images of the header tests. */
Bytes greySamples() { return {1, 2, 3, 4}; }

struct HeaderCase
{
    const char *name;
    std::string header;
};

std::string headerName(const testing::TestParamInfo<HeaderCase> &info)
{
    return info.param.name;
}

class Ppm2TiffHeaderAccepted : public testing::TestWithParam<HeaderCase>
{
};

TEST_P(Ppm2TiffHeaderAccepted, GivesTheTwoByTwoImage)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(pnm(GetParam().header, greySamples()))));
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 2U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(rows(files.out), greySamples());
}

/* See issue #1314.  White space need not
 * follow the magic number, and a NUL counts as white space before the width.
 */
INSTANTIATE_TEST_SUITE_P(
    Forms, Ppm2TiffHeaderAccepted,
    testing::Values(
        HeaderCase{"Spaces", "P5 2 2 255\n"},
        HeaderCase{"Tabs", "P5\t2\t2\t255\n"},
        HeaderCase{"CarriageReturns", "P5\r\n2\r\n2\r\n255\n"},
        HeaderCase{"VerticalTabAndFormFeed", "P5\v2\f2\n255\n"},
        HeaderCase{"BlankLines", "P5\n\n2\n\n2\n\n255\n"},
        HeaderCase{"Comments", "P5\n# one\n# two\n2 2\n255\n"},
        HeaderCase{"CommentAfterTheMagic", "P5#c\n2 2 255\n"},
        HeaderCase{"CommentEndedByCarriageReturn", "P5\n#c\r2 2\n255\n"},
        HeaderCase{"LeadingZeros", "P5\n0000000000000000000002 02\n000255\n"},
        HeaderCase{"NoSpaceAfterTheMagic", "P52 2 255\n"},
        HeaderCase{"NulBeforeTheWidth", "P5\0 2 2 255\n"s}),
    headerName);

TEST(Ppm2TiffHeader, APbmHasNoMaxval)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(pnm("P4 2 2\n", {0x80, 0x40}))));
    EXPECT_EQ(rows(files.out), (Bytes{0x80, 0x40}));
}

class Ppm2TiffHeaderRefused : public testing::TestWithParam<HeaderCase>
{
};

/* The output is not yet open, so an output of the same name is kept. */
TEST_P(Ppm2TiffHeaderRefused, IsNotAPpmFileAndLeavesTheOutputAlone)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept"));
    EXPECT_TRUE(tifftest::ranExactly(files.convert(GetParam().header), 1, "",
                                     notPpm(files.in)));
    EXPECT_EQ(readFile(files.out), "kept");
}

/* See issue #1314.  A comment is refused
 * between the values, and only a line feed may follow the last of them, so a
 * header with CR LF line ends is refused. */
INSTANTIATE_TEST_SUITE_P(
    Forms, Ppm2TiffHeaderRefused,
    testing::Values(
        HeaderCase{"Empty", ""}, HeaderCase{"OnlyP", "P"},
        HeaderCase{"LowerCase", "p5\n2 2\n255\n"},
        HeaderCase{"OtherLetter", "Q5\n2 2\n255\n"},
        HeaderCase{"AsciiPbm", "P1\n2 2\n"},
        HeaderCase{"AsciiPgm", "P2\n2 2\n255\n"},
        HeaderCase{"AsciiPpm", "P3\n2 2\n255\n"}, HeaderCase{"Pam", "P7\n"},
        HeaderCase{"P0", "P0\n"}, HeaderCase{"EndAfterTheMagic", "P5"},
        HeaderCase{"EndInWhiteSpace", "P5\n\n"},
        HeaderCase{"EndInAComment", "P5\n# no end"},
        HeaderCase{"EndAfterTheWidth", "P5\n2\n"},
        HeaderCase{"EndAfterTheHeight", "P5\n2 2\n"},
        HeaderCase{"EndAfterTheMaxval", "P5\n2 2\n255"},
        HeaderCase{"EndAfterTheHeightOfAPbm", "P4\n2 2"},
        HeaderCase{"NoWidth", "P5\nx 2\n255\n"},
        HeaderCase{"NoHeight", "P5\n2 x\n255\n"},
        HeaderCase{"NoMaxval", "P5\n2 2\nx\n"},
        HeaderCase{"LetterAfterTheWidth", "P5\n2x 2\n255\n"},
        HeaderCase{"Fraction", "P5\n2.5 2\n255\n"},
        HeaderCase{"NegativeWidth", "P5\n-2 2\n255\n"},
        HeaderCase{"WidthAboveUint32", "P5\n4294967296 2\n255\n"},
        HeaderCase{"HeightAboveUint32", "P5\n2 4294967296\n255\n"},
        HeaderCase{"LongWidth", "P5\n99999999999999999999999 2\n255\n"},
        HeaderCase{"CommentBetweenTheValues", "P5\n2 # c\n2\n255\n"},
        HeaderCase{"CommentBeforeTheMaxval", "P5\n2 2\n# c\n255\n"},
        HeaderCase{"CommentAfterTheMaxval", "P5\n2 2\n255#c\n"},
        HeaderCase{"SpaceAfterTheMaxval", "P5\n2 2\n255 "},
        HeaderCase{"CrLfAfterTheMaxval", "P5\r\n2 2\r\n255\r\n"},
        HeaderCase{"SpaceAfterTheHeightOfAPbm", "P4\n2 2 \n"},
        HeaderCase{"CrLfAfterTheHeightOfAPbm", "P4\n2 2\r\n"},
        HeaderCase{"MaxvalZero", "P5\n2 2\n0\n"},
        HeaderCase{"MaxvalAboveSixteenBits", "P5\n2 2\n65536\n"},
        HeaderCase{"MaxvalAboveUint32", "P5\n2 2\n4294967296\n"}),
    headerName);

/* A maxval which is not 2^n - 1 is refused with its own message. */
TEST(Ppm2TiffHeader, AMaxvalWhichIsNotOneBelowAPowerOfTwo)
{
    for (const char *maxval : {"2", "100", "254", "256", "65534"})
    {
        const Files files;
        ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept"));
        EXPECT_TRUE(tifftest::ranExactly(
            files.convert(pnm(std::string("P6\n2 2\n") + maxval + "\n")), 1, "",
            files.in + ": unsupported maxval " + maxval + ".\n"))
            << maxval;
        EXPECT_EQ(readFile(files.out), "kept") << maxval;
    }
}

/* See issue #1314.  A width of zero is
 * reported as an overflow.  The output has been opened by then, and one which
 * was there before is removed with the new one. */
TEST(Ppm2TiffHeader, AWidthOfZeroIsReportedAsAnOverflow)
{
    for (const char *header :
         {"P4\n0 2\n", "P5\n0 2\n255\n", "P6\n0 2\n65535\n"})
    {
        const Files files;
        ASSERT_TRUE(tifftest::writeTextFile(files.out, "old"));
        EXPECT_TRUE(
            tifftest::ranExactly(files.convert(pnm(header)), 1, "",
                                 files.in + ": sample count overflow\n"))
            << header;
        EXPECT_FALSE(fileExists(files.out)) << header;
    }
}

/* See issue #1314.  A height of zero
 * succeeds; the library refuses the RowsPerStrip of 0 and the file has no
 * strips, so the library cannot open it. */
TEST(Ppm2TiffHeader, AHeightOfZeroSucceedsWithAnUnreadableFile)
{
    const Files files;
    EXPECT_TRUE(
        tifftest::ranExactly(files.convert(pnm("P5\n2 0\n255\n")), 0, "",
                             "_TIFFVSetField: " + files.out +
                                 ": Bad value 0 for \"RowsPerStrip\" tag.\n"));
    const std::string bytes = readFile(files.out);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_IMAGELENGTH), 0U);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_STRIPOFFSETS), 0xFFFFFFFFU);
}

/* The sizes from here on are those of a 64-bit tmsize_t. */
TEST(Ppm2TiffHeader, ASampleCountAboveUint32IsRefused)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes are those of a 64-bit tmsize_t";
    }
    /* 3 * 1431655766 is the first above 4294967295. */
    for (const char *header :
         {"P6\n1431655766 1\n255\n", "P6\n4294967295 1\n255\n",
          "P6\n4294967295 1\n65535\n"})
    {
        const Files files;
        EXPECT_TRUE(
            tifftest::ranExactly(files.convert(pnm(header)), 1, "",
                                 files.in + ": sample count overflow\n"))
            << header;
        EXPECT_FALSE(fileExists(files.out)) << header;
    }
}

/* The widest PBM needs a row of 536870912 bytes; the input has none.
 * See issue #1314.  The status 0 after a
 * read error is that of the short inputs below. */
TEST(Ppm2TiffHeader, TheWidestPbmIsAccepted)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes are those of a 64-bit tmsize_t";
    }
    if (tifftest::kSanitizerAllocator)
    {
        GTEST_SKIP() << "a sanitizer adds to the 512 MiB allocation";
    }
    const Files files;
    EXPECT_TRUE(tifftest::ranExactly(files.convert(pnm("P4\n4294967295 1\n")),
                                     0, "",
                                     files.in + ": scanline 0: Read error.\n"));
    EXPECT_EQ(storedValue(readFile(files.out), TIFFTAG_IMAGEWIDTH),
              4294967295U);
}

/* The first row makes the library ask for a strip buffer of 4.4 GiB, which
 * Windows commits when it is allocated, so the test is left out there.
 * See issue #1314.  The status 0 after a
 * read error is that of the short inputs below. */
#ifndef _WIN32
TEST(Ppm2TiffHeader, TheTallestImageIsAccepted)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes are those of a 64-bit tmsize_t";
    }
    const Files files;
    EXPECT_TRUE(
        tifftest::ranExactly(files.convert(pnm("P5\n1 4294967295\n255\n", {7})),
                             0, "", files.in + ": scanline 1: Read error.\n"));
    const std::string bytes = readFile(files.out);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_IMAGELENGTH), 4294967295U);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_ROWSPERSTRIP), 4294967295U);
}
#endif

/* See issue #1314.  A short input is
 * reported and the run succeeds, leaving a file which holds the rows read. */
TEST(Ppm2TiffHeader, AnInputWithNoRasterSucceedsWithoutStrips)
{
    const Files files;
    EXPECT_TRUE(tifftest::ranExactly(files.convert(pnm("P5\n2 2\n255\n")), 0,
                                     "",
                                     files.in + ": scanline 0: Read error.\n"));
    ASSERT_TRUE(fileExists(files.out));
    const std::string bytes = readFile(files.out);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_STRIPOFFSETS), 0xFFFFFFFFU);
}

TEST(Ppm2TiffHeader, ARasterOneByteShortSucceedsWithTheRowsRead)
{
    const Files files;
    EXPECT_TRUE(
        tifftest::ranExactly(files.convert(pnm("P5\n2 2\n255\n", {1, 2, 3})), 0,
                             "", files.in + ": scanline 1: Read error.\n"));
    const std::string bytes = readFile(files.out);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(storedValue(bytes, TIFFTAG_STRIPBYTECOUNTS), 2U);
}

TEST(Ppm2TiffHeader, BytesAfterTheRasterAreIgnored)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(pnm("P5\n2 2\n255\n", {1, 2, 3, 4, 5, 6}))));
    EXPECT_EQ(rows(files.out), greySamples());
}

/* A directory opens, and no byte can be read from it.  On Windows it does not
 * open. */
#ifndef _WIN32
TEST(Ppm2TiffHeader, ADirectoryAsInputIsNotAPpmFile)
{
    const Files files;
    EXPECT_TRUE(tifftest::ranExactly(runTool("ppm2tiff", {".", files.out}), 1,
                                     "", notPpm(".")));
    EXPECT_FALSE(fileExists(files.out));
}
#endif

} // namespace
