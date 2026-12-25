/*
 * Black-box tests of how the tiffinfo command-line tool reads its
 * arguments; see test_tool_tiffinfo.cpp.
 */

#include <climits>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_tiffinfo.h"

using namespace tiffinfotool;
using tifftest::RawTiff;
using tifftest::ToolResult;

namespace
{

/* A two-directory file for the tests to list. */
void writeTwoDirFile(const std::string &path)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    addImage(raw, layout, {Bytes(8, 1)});
    layout.width = 5;
    addImage(raw, layout, {Bytes(10, 2)});
    writeBytes(path, raw.bytes());
}

/* Expect the usage text on standard error, after whatever getopt() said. */
void expectUsageFailure(const std::vector<std::string> &args)
{
    std::string line;
    for (const std::string &arg : args)
    {
        line += " '" + arg + "'";
    }
    const ToolResult result = runTiffinfo(args);
    EXPECT_EQ(result.exitCode, 1) << line;
    EXPECT_FALSE(result.signalled) << line;
    EXPECT_EQ(result.output, "") << line;
    const std::string usage = usageText();
    ASSERT_GE(result.errors.size(), usage.size()) << line << result.errors;
    EXPECT_EQ(result.errors.substr(result.errors.size() - usage.size()), usage)
        << line;
}

TEST(TiffinfoArguments, HelpIsTheExactUsageTextOnStandardOutput)
{
    /* -h ends the run at once: the file need not exist. */
    for (const std::vector<std::string> &args : {std::vector<std::string>{"-h"},
                                                 {"-hh"},
                                                 {"-h", "-Q"},
                                                 {"-s", "-h", "none"}})
    {
        const ToolResult result = runTiffinfo(args);
        EXPECT_EQ(result.exitCode, 0);
        EXPECT_EQ(result.output, usageText());
        EXPECT_EQ(result.errors, "");
    }
}

TEST(TiffinfoArguments, NoInputFailsWithUsage)
{
    const ToolResult bare = runTiffinfo({});
    EXPECT_EQ(bare.exitCode, 1);
    EXPECT_EQ(bare.output, "");
    EXPECT_EQ(bare.errors, usageText());

    expectUsageFailure({"-s"});
    expectUsageFailure({"--"});
    expectUsageFailure({"-12"});
}

TEST(TiffinfoArguments, UnknownOptionsAndMissingArgumentsFail)
{
    /* There is no long option: "--help" is the unknown letter '-'. */
    expectUsageFailure({"--help"});
    expectUsageFailure({"-?"});
    expectUsageFailure({"-x", "file.tif"});
    expectUsageFailure({"-Q", "-h"});
    expectUsageFailure({"-sQ", "file.tif"});
    for (const char *option : {"-f", "-o", "-A", "-M"})
    {
        expectUsageFailure({option});
    }
}

TEST(TiffinfoArguments, FillOrderNamesAreExact)
{
    for (const char *order :
         {"", "lsb", "LSB2MSB", "msb2lsb ", "lsb2msbx", "1", "2"})
    {
        expectUsageFailure({"-f", order, "file.tif"});
    }
}

TEST(TiffinfoArguments, MalformedMemoryLimitsFail)
{
    for (const char *limit : {"", " ", "1.5", "1x", "0x", " -1", "-0",
                              "17592186044416", "99999999999999999999"})
    {
        expectUsageFailure({"-M", limit, "file.tif"});
        expectUsageFailure({"-A", limit, "file.tif"});
    }
    /* A later good value does not excuse an earlier bad one. */
    expectUsageFailure({"-M", "x", "-M", "1", "file.tif"});
}

/* The refusal names the limit in bytes, which shows how -M was read.  The
 * image claims a 9 MiB tile, which is refused before it is read. */
TEST(TiffinfoArguments, MemoryLimitAcceptsTheFormsOfStrtoull)
{
    const TempFile file("tiffinfo-args-limit.tif");
    Layout layout;
    layout.width = 4096;
    layout.length = 2304;
    layout.tileWidth = 4096;
    layout.tileLength = 2304;
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout, {Bytes(4, 0)}));

    const std::vector<std::pair<std::string, std::string>> forms = {
        {"1", "1048576"},   {" 1 ", "1048576"}, {"+1", "1048576"},
        {"0x2", "2097152"}, {"010", "8388608"}, /* octal */
    };
    for (const auto &form : forms)
    {
        const ToolResult result =
            runTiffinfo({"-D", "-M", form.first, file.path()});
        EXPECT_EQ(result.exitCode, 1) << form.first;
        EXPECT_EQ(result.errors,
                  "Memory allocation attempt 9437184 over memory limit (" +
                      form.second + ")\n")
            << form.first;
    }

    /* The last -M wins. */
    const ToolResult last =
        runTiffinfo({"-D", "-M", "1", "-M", "3", file.path()});
    EXPECT_EQ(last.exitCode, 1);
    EXPECT_EQ(
        last.errors,
        "Memory allocation attempt 9437184 over memory limit (3145728)\n");
}

/* The last -A wins, as for -M.  The strip arrays of this image need more
 * than 1 MiB in all. */
TEST(TiffinfoArguments, TheLastCumulatedLimitWins)
{
    const TempFile file("tiffinfo-args-cumulated.tif");
    Layout layout;
    layout.width = 1;
    layout.length = 80000;
    layout.rowsPerStrip = 1;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        file.path(), layout, std::vector<Bytes>(layout.length, Bytes(1, 0))));

    const ToolResult limited =
        runTiffinfo({"-M", "1", "-A", "0", "-A", "1", file.path()});
    EXPECT_EQ(limited.exitCode, 1);
    EXPECT_NE(limited.errors.find("cumulated byte limit"), std::string::npos)
        << limited.errors;

    const ToolResult unlimited =
        runTiffinfo({"-M", "1", "-A", "1", "-A", "0", file.path()});
    EXPECT_EQ(unlimited.exitCode, 0) << unlimited.errors;
    EXPECT_EQ(unlimited.errors, "");
}

/* The listing of every directory, which -o 0 and values read as 0 give. */
TEST(TiffinfoArguments, OffsetZeroOrNotANumberIsIgnored)
{
    const TempFile file("tiffinfo-args-offset0.tif");
    ASSERT_NO_FATAL_FAILURE(writeTwoDirFile(file.path()));
    const ToolResult all = runTiffinfo({file.path()});
    ASSERT_EQ(all.exitCode, 0) << all.errors;
    ASSERT_NE(all.output.find("=== TIFF directory 1 ==="), std::string::npos);

    /* TODO(maintainer): cite the issue number once filed.  An offset which
     * is not a number is read as 0, which means "no -o". */
    for (const char *offset : {"0", "abc", "", "x8"})
    {
        const ToolResult result = runTiffinfo({"-o", offset, file.path()});
        EXPECT_EQ(result.exitCode, 0) << offset;
        EXPECT_EQ(result.output, all.output) << offset;
        EXPECT_EQ(result.errors, "") << offset;
    }

    /* The last -o wins. */
    EXPECT_EQ(runTiffinfo({"-o", "8", "-o", "0", file.path()}).output,
              all.output);
}

TEST(TiffinfoArguments, NegativeOffsetFailsWithUsage)
{
    expectUsageFailure({"-o", "-1", "file.tif"});
    expectUsageFailure({"-o", " -8", "file.tif"});
    expectUsageFailure({"-o", "-1", "-o", "8", "file.tif"});
}

TEST(TiffinfoArguments, OffsetAcceptsTheFormsOfStrtol)
{
    const TempFile file("tiffinfo-args-offset.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    addImage(raw, layout, {Bytes(8, 1)});
    layout.width = 5;
    const uint64_t second = addImage(raw, layout, {Bytes(10, 2)});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult decimal =
        runTiffinfo({"-o", std::to_string(second), file.path()});
    ASSERT_EQ(decimal.exitCode, 0) << decimal.errors;
    EXPECT_TRUE(hasLine(decimal.output, "  Image Width: 5 Image Length: 2"))
        << decimal.output;

    char hex[24];
    char octal[24];
    std::snprintf(hex, sizeof(hex), "0x%x", static_cast<unsigned>(second));
    std::snprintf(octal, sizeof(octal), "0%o", static_cast<unsigned>(second));
    /* TODO(maintainer): cite the issue number once filed.  Text after the
     * number is ignored. */
    const std::string trailing = std::to_string(second) + "junk";
    for (const std::string &offset : {std::string(hex), std::string(octal),
                                      trailing, " +" + std::to_string(second)})
    {
        const ToolResult result = runTiffinfo({"-o", offset, file.path()});
        EXPECT_EQ(result.exitCode, 0) << offset << result.errors;
        EXPECT_EQ(result.output, decimal.output) << offset;
    }

    /* An offset too large for long saturates; long is 32 bits on
     * Windows. */
    const ToolResult huge =
        runTiffinfo({"-o", "99999999999999999999", file.path()});
    EXPECT_EQ(huge.exitCode, 1);
    EXPECT_EQ(huge.output, "");
    EXPECT_TRUE(hasLine(huge.errors, "tiffinfo: " + file.path() +
                                         ": Cannot read directory at offset " +
                                         std::to_string(LONG_MAX) + "."))
        << huge.errors;
}

TEST(TiffinfoArguments, RepeatedAndGroupedOptionsChangeNothing)
{
    const TempFile file("tiffinfo-args-repeat.tif");
    ASSERT_NO_FATAL_FAILURE(writeTwoDirFile(file.path()));

    const ToolResult once =
        runTiffinfo({"-s", "-c", "-j", "-d", "-i", "-z", "-W", file.path()});
    ASSERT_EQ(once.exitCode, 0) << once.errors;
    ASSERT_NE(once.output.find("Strip 0:"), std::string::npos) << once.output;

    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-s", "-s", "-c", "-c", "-j", "-j", "-d",
                                   "-d", "-D", "-i", "-i", "-z", "-z", "-W",
                                   "-W"},
          {"-scjdDizW"}})
    {
        std::vector<std::string> args = options;
        args.push_back(file.path());
        const ToolResult result = runTiffinfo(args);
        EXPECT_EQ(result.exitCode, 0);
        EXPECT_EQ(result.output, once.output);
        EXPECT_EQ(result.errors, "");
    }

    const ToolResult raw = runTiffinfo({"-r", "-d", "-w", file.path()});
    const ToolResult rawTwice =
        runTiffinfo({"-r", "-r", "-d", "-w", "-w", file.path()});
    EXPECT_EQ(rawTwice.exitCode, 0);
    EXPECT_EQ(rawTwice.output, raw.output);
}

TEST(TiffinfoArguments, DoubleDashEndsTheOptions)
{
    const TempFile file("-tiffinfo-args-dash.tif");
    ASSERT_NO_FATAL_FAILURE(writeTwoDirFile(file.path()));

    const ToolResult result = runTiffinfo({"--", file.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(hasLine(result.output, "=== TIFF directory 1 ==="))
        << result.output;
}

TEST(TiffinfoArguments, StripsOptionNamesTilesForATiledImage)
{
    const TempFile file("tiffinfo-args-tiles.tif");
    Layout layout;
    layout.width = 32;
    layout.length = 16;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {Bytes(256, 0), Bytes(256, 0)}));

    const ToolResult result = runTiffinfo({"-s", file.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    expectLinesInOrder(result.output, {
                                          "  2 Tiles:",
                                          "      0: [       8,      256]",
                                          "      1: [     264,      256]",
                                      });
}

TEST(TiffinfoArguments, CurvesOptionPrintsTheTransferFunction)
{
    const TempFile file("tiffinfo-args-curve.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    layout.bps = 2;
    addImage(raw, layout, {Bytes(2, 0)}, {},
             {raw.entryShort(TIFFTAG_TRANSFERFUNCTION, {0, 100, 200, 65535})});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult plain = runTiffinfo({file.path()});
    EXPECT_EQ(plain.exitCode, 0) << plain.errors;
    EXPECT_TRUE(hasLine(plain.output, "  Transfer Function: (present)"))
        << plain.output;

    const ToolResult result = runTiffinfo({"-c", file.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    expectInOrder(result.output, {"  Transfer Function: \n"
                                  "     0:     0\n"
                                  "     1:   100\n"
                                  "     2:   200\n"
                                  "     3: 65535\n"});
}

/* TODO(maintainer): cite the issue number once filed.  -j ("show JPEG
 * tables") changes nothing: no codec's printing looks at the flags. */
TEST(TiffinfoArguments, JpegTablesOptionChangesNothingForOldStyleJpeg)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "old-style JPEG codec not configured";
    }
    const std::string path =
        tifftest::imagePath("ojpeg_zackthecat_subsamp22_single_strip.tiff");
    const ToolResult plain = runTiffinfo({path});
    const ToolResult tables = runTiffinfo({"-j", path});
    EXPECT_EQ(tables.exitCode, plain.exitCode);
    EXPECT_EQ(tables.output, plain.output);
    EXPECT_NE(plain.output.find("Compression Scheme: Old-style JPEG"),
              std::string::npos)
        << plain.output << plain.errors;
}

} // namespace
