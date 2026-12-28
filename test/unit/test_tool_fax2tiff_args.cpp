/*
 * The command line of fax2tiff (tools/fax2tiff.c): the usage text, the values
 * of -X, -R and -r, the output named by -o and the default name, and an input
 * named as the output.
 */

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_fax2tiff.h"

namespace
{

using namespace fax2tifftool;

TEST(Fax2TiffArgs, HelpIsTheWholeUsageTextOnStandardOutput)
{
    EXPECT_TRUE(
        tifftest::ranExactly(runTool("fax2tiff", {"-h"}), 0, usageText(), ""));
}

TEST(Fax2TiffArgs, HelpIgnoresWhatFollows)
{
    EXPECT_TRUE(tifftest::ranExactly(
        runTool("fax2tiff", {"-h", "-X", "nonsense"}), 0, usageText(), ""));
}

TEST(Fax2TiffArgs, AUsageErrorPrintsTheTextOnStandardError)
{
    EXPECT_TRUE(
        tifftest::ranExactly(runTool("fax2tiff", {}), 1, "", usageText()));
    /* Options but no input. */
    EXPECT_TRUE(tifftest::ranExactly(runTool("fax2tiff", {"-M", "-o", "x.tif"}),
                                     1, "", usageText()));
}

struct WidthCase
{
    const char *name;
    const char *value;
    uint32_t width; /* 0: refused */
};

class Fax2TiffWidth : public testing::TestWithParam<WidthCase>
{
};

TEST_P(Fax2TiffWidth, IsAcceptedOrRefused)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const WidthCase &c = GetParam();
    Files files;
    const ToolResult r = files.convert(handG3(), {"-M", "-X", c.value});
    if (c.width == 0)
    {
        EXPECT_EQ(r.exitCode, 1);
        EXPECT_EQ(r.output, "");
        /* The name of the program is its path, so only the end is stated. */
        EXPECT_TRUE(contains(r.errors, std::string(": The input width ") +
                                           c.value + " is not reasonable\n"))
            << r.errors;
        EXPECT_FALSE(fileExists(files.out));
    }
    else
    {
        EXPECT_TRUE(quiet(r));
        const Page out = page(files.out);
        ASSERT_TRUE(out.opened);
        EXPECT_EQ(out.width, c.width);
        EXPECT_EQ(out.length, 3U);
        /* At a width of 1 the runs of the second and third rows cross the
         * edge and are lost, so every row is white.  Above 16 the rows are
         * padded with white. */
        Rows rows(3, std::string(c.width, '.'));
        if (c.width >= 16)
        {
            for (size_t i = 0; i < rows.size(); i++)
            {
                rows[i].replace(0, 16, handRows()[i]);
            }
        }
        EXPECT_EQ(out.pixels, pixelBytes(rows));
    }
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Fax2TiffWidth,
    testing::Values(WidthCase{"Zero", "0", 0}, WidthCase{"One", "1", 1},
                    WidthCase{"Largest", "10000", 10000},
                    WidthCase{"OneAboveLargest", "10001", 0},
                    WidthCase{"Negative", "-1", 0},
                    WidthCase{"Plus", "+16", 16}, WidthCase{"Space", " 16", 16},
                    WidthCase{"Hexadecimal", "0x10", 0},
                    WidthCase{"AboveUInt32", "4294967296", 0},
                    WidthCase{"Empty", "", 0}, WidthCase{"Words", "wide", 0}),
    [](const testing::TestParamInfo<WidthCase> &param)
    { return param.param.name; });

struct ResolutionCase
{
    const char *name;
    const char *value;
    bool accepted;
    float stored;
};

class Fax2TiffResolution : public testing::TestWithParam<ResolutionCase>
{
};

TEST_P(Fax2TiffResolution, IsStoredOrRefused)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const ResolutionCase &c = GetParam();
    Files files;
    const ToolResult r = files.convert(handG3(), narrow({"-R", c.value}));
    if (c.accepted)
    {
        EXPECT_TRUE(quiet(r));
        const Page out = page(files.out);
        ASSERT_TRUE(out.opened);
        EXPECT_EQ(out.yResolution, c.stored);
        EXPECT_EQ(out.xResolution, 204.0F);
    }
    else
    {
        EXPECT_TRUE(tifftest::ranExactly(r, 1, "", usageText()));
        EXPECT_FALSE(fileExists(files.out));
    }
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Fax2TiffResolution,
    testing::Values(ResolutionCase{"Low", "98", true, 98.0F},
                    ResolutionCase{"Fraction", ".5", true, 0.5F},
                    ResolutionCase{"Hexadecimal", "0x10", true, 16.0F},
                    ResolutionCase{"SpaceAround", " 100 ", true, 100.0F},
                    ResolutionCase{"Zero", "0", true, 0.0F},
                    ResolutionCase{"Underflow", "1e-50", true, 0.0F},
                    ResolutionCase{"AboveFloat", "3.5e38", false, 0.0F},
                    ResolutionCase{"BelowNegativeFloat", "-3.5e38", false,
                                   0.0F},
                    ResolutionCase{"Infinity", "inf", false, 0.0F},
                    ResolutionCase{"NotANumber", "nan", false, 0.0F},
                    ResolutionCase{"Words", "fine", false, 0.0F},
                    ResolutionCase{"TrailingText", "98x", false, 0.0F}),
    [](const testing::TestParamInfo<ResolutionCase> &param)
    { return param.param.name; });

/* A negative resolution is accepted by the parser and refused by the
 * library, twice, once for the input handle and once for the output; the run
 * succeeds and the output says 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffArgs, ANegativeResolutionIsReportedAndStoredAsZero)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const ToolResult r = files.convert(handG3(), narrow({"-R", "-5"}));
    EXPECT_TRUE(tifftest::ranExactly(
        r, 0, "",
        "_TIFFVSetField: (FakeInput): Bad value -5.000000 for "
        "\"YResolution\" tag.\n_TIFFVSetField: " +
            files.out + ": Bad value -5.000000 for \"YResolution\" tag.\n"));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.yResolution, 0.0F);
    EXPECT_EQ(out.pixels, pixelBytes(handRows()));
}

/* A resolution which a RATIONAL cannot hold, up to FLT_MAX, is written as
 * 4294967295/0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffArgs, AHugeResolutionIsWrittenWithADenominatorOfZero)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    for (const char *value : {"4294967296", "3e38"})
    {
        SCOPED_TRACE(value);
        Files files;
        EXPECT_TRUE(quiet(files.convert(handG3(), narrow({"-R", value}))));
        ASSERT_TRUE(fileExists(files.out));
        const std::string bytes = readFile(files.out);
        /* The numerator and denominator are the same in either byte
         * order. */
        EXPECT_NE(bytes.find(std::string("\xff\xff\xff\xff\0\0\0\0", 8)),
                  std::string::npos);
    }
}

struct RowsPerStripCase
{
    const char *name;
    const char *value;
    uint32_t rowsPerStrip; /* 0: refused */
    uint32_t strips;
};

class Fax2TiffRowsPerStrip : public testing::TestWithParam<RowsPerStripCase>
{
};

TEST_P(Fax2TiffRowsPerStrip, SetsTheStripsOrIsRefused)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const RowsPerStripCase &c = GetParam();
    Files files;
    const ToolResult r = files.convert(handG3(), narrow({"-r", c.value}));
    if (c.rowsPerStrip != 0)
    {
        EXPECT_TRUE(quiet(r));
        const Page out = page(files.out);
        ASSERT_TRUE(out.opened);
        EXPECT_EQ(out.rowsPerStrip, c.rowsPerStrip);
        EXPECT_EQ(out.strips, c.strips);
        EXPECT_EQ(out.pixels, pixelBytes(handRows()));
    }
    else
    {
        EXPECT_TRUE(tifftest::ranExactly(r, 1, "", usageText()));
        EXPECT_FALSE(fileExists(files.out));
    }
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Fax2TiffRowsPerStrip,
    testing::Values(RowsPerStripCase{"One", "1", 1, 3},
                    RowsPerStripCase{"Two", "2", 2, 2},
                    RowsPerStripCase{"Three", "3", 3, 1},
                    /* 0 and -1 give one strip. */
                    RowsPerStripCase{"Zero", "0", 0xFFFFFFFFU, 1},
                    RowsPerStripCase{"MinusOne", "-1", 0xFFFFFFFFU, 1},
                    RowsPerStripCase{"Largest", "4294967295", 0xFFFFFFFFU, 1},
                    RowsPerStripCase{"Plus", "+2", 2, 2},
                    RowsPerStripCase{"MinusTwo", "-2", 0, 0},
                    RowsPerStripCase{"AboveUInt32", "4294967296", 0, 0},
                    RowsPerStripCase{"Empty", "", 0, 0},
                    RowsPerStripCase{"TrailingText", "2x", 0, 0}),
    [](const testing::TestParamInfo<RowsPerStripCase> &param)
    { return param.param.name; });

TEST(Fax2TiffArgs, TheLastOutputNameWins)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.other("first.tif");
    /* run() gives "-o" again after these options. */
    EXPECT_TRUE(quiet(files.convert(handG3(), narrow({"-o", first}))));
    EXPECT_FALSE(fileExists(first));
    EXPECT_TRUE(fileExists(files.out));
}

/* Makes @p directory the working directory until it is destroyed, and then
 * removes it. */
class WorkingDirectory
{
  public:
    explicit WorkingDirectory(const std::string &directory)
        : previous_(std::filesystem::current_path()), directory_(directory)
    {
        std::filesystem::remove_all(directory_);
        std::filesystem::create_directory(directory_);
        std::filesystem::current_path(directory_);
    }
    WorkingDirectory(const WorkingDirectory &) = delete;
    WorkingDirectory &operator=(const WorkingDirectory &) = delete;
    ~WorkingDirectory()
    {
        std::error_code ec;
        std::filesystem::current_path(previous_, ec);
        std::filesystem::remove_all(directory_, ec);
    }

  private:
    std::filesystem::path previous_;
    std::filesystem::path directory_;
};

TEST(Fax2TiffArgs, WithoutAnOutputNameTheFileIsFaxTif)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string input =
        std::filesystem::absolute(files.input(handG3())).string();
    const WorkingDirectory scratch(files.other("cwd"));
    const ToolResult r = runTool("fax2tiff", {"-M", "-X", "16", input});
    EXPECT_TRUE(quiet(r));
    const Page out = page("fax.tif");
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.pixels, pixelBytes(handRows()));
}

/* The output is opened, and so emptied, before the input: an input named as
 * the output is destroyed, and the run succeeds (exit status 0).
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffArgs, InputNamedAsOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string input = files.input(handG3());
    const std::string before = readFile(input);
    const ToolResult r =
        runTool("fax2tiff", {"-M", "-X", "16", "-o", input, input});
    EXPECT_FALSE(r.signalled);
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    ASSERT_TRUE(fileExists(input));
    EXPECT_NE(readFile(input), before);
}

} // namespace
