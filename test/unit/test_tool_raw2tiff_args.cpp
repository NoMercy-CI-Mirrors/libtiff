/*
 * The command line of raw2tiff (tools/raw2tiff.c): its usage text, the values
 * of the numeric options and of -d, -p and -i, the operands and -o, and the
 * input named as the output.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_raw2tiff.h"

namespace
{

using namespace raw2tifftool;

/* 64 samples of one byte: 16 x 4 with -w 16 -l 4. */
std::vector<std::string> ramp16x4(std::vector<std::string> more = {})
{
    std::vector<std::string> options(more.size() + 4);
    options[0] = "-w";
    options[1] = "16";
    options[2] = "-l";
    options[3] = "4";
    for (size_t i = 0; i < more.size(); i++)
    {
        options[i + 4] = more[i];
    }
    return plain(options);
}

TEST(Raw2TiffArgs, HelpPrintsTheUsageText)
{
    EXPECT_TRUE(
        tifftest::ranExactly(runTool("raw2tiff", {"-h"}), 0, usageText(), ""));
}

TEST(Raw2TiffArgs, HelpIgnoresTheRestOfTheCommandLine)
{
    EXPECT_TRUE(tifftest::ranExactly(
        runTool("raw2tiff", {"-h", "-w", "x", "a"}), 0, usageText(), ""));
}

TEST(Raw2TiffArgs, UsageAfterAnErrorGoesToStderr)
{
    EXPECT_TRUE(tifftest::ranExactly(runTool("raw2tiff", {"-d", "x", "a", "b"}),
                                     1, "", usageText()));
}

/* -o names the output, but two operands are still required, and the second
 * is not used.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffArgs, OutputOptionStillNeedsASecondOperand)
{
    Files files;
    files.write(greyRamp());
    EXPECT_TRUE(tifftest::ranExactly(
        runTool("raw2tiff", {"-w", "16", "-l", "4", "-o", files.out, files.in}),
        1, "", usageText()));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Raw2TiffArgs, OutputOptionOverridesTheSecondOperand)
{
    Files files;
    files.write(greyRamp());
    const std::string unused = files.other("unused.tif");
    std::vector<std::string> args = ramp16x4({"-o", files.out});
    args.emplace_back(files.in);
    args.emplace_back(unused);
    EXPECT_TRUE(quiet(runTool("raw2tiff", args)));
    EXPECT_EQ(rows(files.out), greyRamp());
    EXPECT_FALSE(fileExists(unused));
}

struct RowsCase
{
    const char *name;
    const char *value;
    uint32_t rowsPerStrip;
    uint32_t strips;
};

class Raw2TiffRowsPerStrip : public testing::TestWithParam<RowsCase>
{
};

/* 100 x 200 samples of one byte: the library's default strip holds 81 rows.
 * -1, which TIFFToolsParseRowsPerStrip() documents as one strip, gives the
 * default, as 0 and a value above INT32_MAX do.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Raw2TiffRowsPerStrip, IsTheValueGivenToTheStripSize)
{
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(counting(20000), plain({"-w", "100", "-l", "200",
                                                    "-r", GetParam().value}))));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_ROWSPERSTRIP), GetParam().rowsPerStrip);
    EXPECT_EQ(TIFFNumberOfStrips(output.tif), GetParam().strips);
    EXPECT_EQ(scanlines(output.tif), counting(20000));
}

INSTANTIATE_TEST_SUITE_P(
    Values, Raw2TiffRowsPerStrip,
    testing::Values(RowsCase{"One", "1", 1, 200},
                    RowsCase{"TwoHundred", "200", 200, 1},
                    RowsCase{"MoreThanTheImage", "1000", 200, 1},
                    RowsCase{"Zero", "0", 81, 3},
                    RowsCase{"MinusOne", "-1", 81, 3},
                    RowsCase{"Uint32Max", "4294967295", 81, 3},
                    RowsCase{"Int32MaxPlusOne", "2147483648", 81, 3}),
    [](const testing::TestParamInfo<RowsCase> &info)
    { return info.param.name; });

TEST(Raw2TiffArgs, RowsPerStripRefused)
{
    for (const char *value : {"-2", "4294967296", "abc", "1x", ""})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("raw2tiff", {"-r", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

/* The values of -H, -w, -l and -b are refused: -H takes 0 to INT_MAX, the
 * others 0 to UINT32_MAX. */
TEST(Raw2TiffArgs, NumbersOutOfRangeAreRefused)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-H", "2147483648"}, {"-H", "-1"},         {"-H", ""},
        {"-w", "-1"},         {"-w", "4294967296"}, {"-w", "16 x"},
        {"-l", "-1"},         {"-l", "4294967296"}, {"-b", "-1"},
        {"-b", "4294967296"}, {"-b", "one"}};
    for (const auto &option : cases)
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("raw2tiff", {option[0], option[1], "a", "b"}), 1, "",
            usageText()))
            << option[0] << " " << option[1];
    }
}

TEST(Raw2TiffArgs, NumbersMayHaveASignAndSpaces)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        greyRamp(), plain({"-w", " +16", "-l", "4 ", "-H", "+0"}))));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{16, 4, 1}));
}

struct TypeCase
{
    const char *name;
    const char *value;
    uint16_t bits;
    uint16_t format;
};

class Raw2TiffDataTypeName : public testing::TestWithParam<TypeCase>
{
};

/* The names of -d are matched as prefixes.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Raw2TiffDataTypeName, IsMatchedByItsFirstLetters)
{
    const Files files;
    EXPECT_TRUE(quiet(files.convert(
        counting(64), plain({"-w", "4", "-l", "2", "-d", GetParam().value}))));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), GetParam().bits);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLEFORMAT), GetParam().format);
}

INSTANTIATE_TEST_SUITE_P(
    Names, Raw2TiffDataTypeName,
    testing::Values(TypeCase{"Byte", "byteX", 8, SAMPLEFORMAT_UINT},
                    TypeCase{"Short", "shorts", 16, SAMPLEFORMAT_UINT},
                    TypeCase{"Long", "longer", 32, SAMPLEFORMAT_UINT},
                    TypeCase{"SByte", "sbytes", 8, SAMPLEFORMAT_INT},
                    TypeCase{"SShort", "sshorts", 16, SAMPLEFORMAT_INT},
                    TypeCase{"SLong", "slongs", 32, SAMPLEFORMAT_INT},
                    TypeCase{"Float", "floats", 32, SAMPLEFORMAT_IEEEFP},
                    TypeCase{"Double", "doubles", 64, SAMPLEFORMAT_IEEEFP}),
    [](const testing::TestParamInfo<TypeCase> &info)
    { return info.param.name; });

TEST(Raw2TiffArgs, DataTypeRefused)
{
    for (const char *value : {"", "byt", "shor", "sbyt", "flo", "doubl", "int"})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("raw2tiff", {"-d", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

TEST(Raw2TiffArgs, PhotometricRefused)
{
    for (const char *value : {"", "rg", "miniswhit", "gray", "cmy", "lab"})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("raw2tiff", {"-p", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

/* "pixel" is matched by its first four letters, "band" only whole.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffArgs, InterleavingNames)
{
    const Bytes input = counting(12);
    const Files files;
    for (const char *value : {"pixel", "pixe", "pixelated"})
    {
        EXPECT_TRUE(quiet(files.convert(
            input, plain({"-w", "2", "-l", "2", "-b", "3", "-i", value}))))
            << value;
        EXPECT_EQ(rows(files.out), input) << value;
    }
    EXPECT_TRUE(quiet(files.convert(
        input, plain({"-w", "2", "-l", "2", "-b", "3", "-i", "band"}))));
    EXPECT_EQ(rows(files.out), (Bytes{1, 5, 9, 2, 6, 10, 3, 7, 11, 4, 8, 12}));
    for (const char *value : {"bandx", "ban", "pix", ""})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("raw2tiff", {"-i", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

/* The input is also the output: the tool truncates it when it opens the
 * output and then reads what it has written there itself.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffArgs, InputNamedAsOutput)
{
    const Files files;
    files.write({1, 2, 3, 4});
    const ToolResult result = runTool(
        "raw2tiff", {"-w", "2", "-l", "2", "-c", "none", files.in, files.in});
    EXPECT_TRUE(tifftest::ranExactly(result, 0, "", ""));
    ASSERT_TRUE(fileExists(files.in));
    EXPECT_NE(readFile(files.in), std::string("\1\2\3\4", 4));
}

} // namespace
