/*
 * The command line of ppm2tiff (tools/ppm2tiff.c): its usage text, the values
 * of -r and -R, the operands, and the input named as the output.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_ppm2tiff.h"

namespace
{

using namespace ppm2tifftool;

/* A 2 by 2 grey image with the samples 1 to 4. */
std::string grey2x2() { return pnm("P5\n2 2\n255\n", {1, 2, 3, 4}); }

TEST(Ppm2TiffArgs, HelpPrintsTheUsageText)
{
    EXPECT_TRUE(
        tifftest::ranExactly(runTool("ppm2tiff", {"-h"}), 0, usageText(), ""));
}

TEST(Ppm2TiffArgs, HelpIgnoresTheRestOfTheCommandLine)
{
    EXPECT_TRUE(tifftest::ranExactly(
        runTool("ppm2tiff", {"-h", "-r", "x", "a"}), 0, usageText(), ""));
}

TEST(Ppm2TiffArgs, UsageAfterAnErrorGoesToStderr)
{
    const ToolResult result = runTool("ppm2tiff", {"-c", "bogus", "a", "b"});
    EXPECT_TRUE(tifftest::ranExactly(result, 1, "", usageText()));
}

struct RowsCase
{
    const char *name;
    const char *value;
    uint32_t rowsPerStrip;
    uint32_t strips;
};

class Ppm2TiffRowsPerStrip : public testing::TestWithParam<RowsCase>
{
};

TEST_P(Ppm2TiffRowsPerStrip, IsTheValueGivenToTheStripSize)
{
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert(grey2x2(), {"-c", "none", "-r", GetParam().value})));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_ROWSPERSTRIP), GetParam().rowsPerStrip);
    EXPECT_EQ(TIFFNumberOfStrips(output.tif), GetParam().strips);
    EXPECT_EQ(scanlines(output.tif), (Bytes{1, 2, 3, 4}));
}

/* 0, and a value which does not fit in an int32_t, ask the library for its
 * default, which is 8192 bytes to a strip: 4096 rows of 2 bytes.  -1 and
 * 4294967295 are the tool's own "one strip". */
INSTANTIATE_TEST_SUITE_P(
    Values, Ppm2TiffRowsPerStrip,
    testing::Values(RowsCase{"One", "1", 1, 2}, RowsCase{"Two", "2", 2, 1},
                    RowsCase{"MoreThanTheImage", "100", 100, 1},
                    RowsCase{"MinusOne", "-1", 2, 1},
                    RowsCase{"Uint32Max", "4294967295", 2, 1},
                    RowsCase{"Zero", "0", 4096, 1},
                    RowsCase{"Int32MaxPlusOne", "2147483648", 4096, 1}),
    [](const testing::TestParamInfo<RowsCase> &info)
    { return info.param.name; });

TEST(Ppm2TiffArgs, TheLastRowsPerStripCounts)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(grey2x2(), {"-c", "none", "-r", "1", "-r", "-1"})));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 2U);
}

TEST(Ppm2TiffArgs, RowsPerStripRefused)
{
    for (const char *value : {"-2", "4294967296", "abc", "1x", ""})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("ppm2tiff", {"-r", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

struct ResolutionCase
{
    const char *name;
    const char *value;
    uint32_t numerator;
    uint32_t denominator;
};

class Ppm2TiffResolution : public testing::TestWithParam<ResolutionCase>
{
};

TEST_P(Ppm2TiffResolution, SetsBothResolutionsAndTheUnit)
{
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert(grey2x2(), {"-c", "none", "-R", GetParam().value})));
    const std::vector<uint32_t> expected{GetParam().numerator,
                                         GetParam().denominator};
    EXPECT_EQ(storedRational(files.out, TIFFTAG_XRESOLUTION), expected);
    EXPECT_EQ(storedRational(files.out, TIFFTAG_YRESOLUTION), expected);
    EXPECT_EQ(tag16(files.out, TIFFTAG_RESOLUTIONUNIT), RESUNIT_INCH);
    EXPECT_EQ(rows(files.out), (Bytes{1, 2, 3, 4}));
}

/* TODO(maintainer): cite the issue number once filed.  A value which a
 * RATIONAL cannot hold is written as 4294967295/0 or 0/1, and nothing is
 * said.  The library does this: see refactor-drafts of this change. */
INSTANTIATE_TEST_SUITE_P(
    Values, Ppm2TiffResolution,
    testing::Values(ResolutionCase{"SeventyTwo", "72", 72, 1},
                    ResolutionCase{"Fraction", "72.5", 145, 2},
                    ResolutionCase{"TooLarge", "1e300", 4294967295U, 0},
                    ResolutionCase{"TooSmall", "1e-300", 0, 1}),
    [](const testing::TestParamInfo<ResolutionCase> &info)
    { return info.param.name; });

/* TODO(maintainer): cite the issue number once filed.  A negative value is
 * accepted and silently ignored, as 0 is: the tool sets the tags only above
 * zero. */
TEST(Ppm2TiffArgs, AResolutionOfZeroOrLessIsNotWritten)
{
    for (const char *value : {"0", "-72"})
    {
        const Files files;
        EXPECT_TRUE(quiet(
            files.convert(grey2x2(), {"-c", "none", "-R", "72", "-R", value})))
            << value;
        EXPECT_EQ(rows(files.out), (Bytes{1, 2, 3, 4})) << value;
        EXPECT_FALSE(hasTag(files.out, TIFFTAG_XRESOLUTION)) << value;
        EXPECT_FALSE(hasTag(files.out, TIFFTAG_YRESOLUTION)) << value;
        EXPECT_FALSE(hasTag(files.out, TIFFTAG_RESOLUTIONUNIT)) << value;
    }
}

TEST(Ppm2TiffArgs, ResolutionRefused)
{
    for (const char *value : {"x", "", "inf", "nan", "1e400", "72dpi"})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("ppm2tiff", {"-R", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

/* Without an operand the input is standard input, and it is read before the
 * output is found to be missing. */
TEST(Ppm2TiffArgs, NoOperandReadsTheHeaderFirst)
{
    const ToolResult result = runTool("ppm2tiff", {"-c", "none"});
    EXPECT_TRUE(tifftest::ranExactly(result, 1, "", notPpm("<stdin>")));
}

TEST(Ppm2TiffArgs, NoOperandWithAnImageReportsTheMissingOutput)
{
    const Files files;
    files.write(grey2x2());
    EXPECT_TRUE(tifftest::ranExactly(
        tifftest::runToolWithStdin("ppm2tiff", {"-c", "none"}, files.in), 1, "",
        "TIFFOpen: Missing output path.\n"));
}

/* "-" is not a name for standard input. */
TEST(Ppm2TiffArgs, DashIsAFileName)
{
    const Files files;
    EXPECT_TRUE(
        tifftest::ranExactly(runTool("ppm2tiff", {"--", "-", files.out}), 1, "",
                             "-: Can not open.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* An invalid invocation: the output truncates the input after the header, and
 * the whole of a small input, has been read into the buffer of stdio.  The
 * run succeeds, and the file then holds the TIFF. */
TEST(Ppm2TiffArgs, InputNamedAsOutput)
{
    const Files files;
    files.write(grey2x2());
    const ToolResult result =
        runTool("ppm2tiff", {"-c", "none", files.in, files.in});
    EXPECT_TRUE(quiet(result));
    ASSERT_TRUE(fileExists(files.in));
    EXPECT_NE(readFile(files.in), grey2x2());
    EXPECT_EQ(rows(files.in), (Bytes{1, 2, 3, 4}));
}

} // namespace
