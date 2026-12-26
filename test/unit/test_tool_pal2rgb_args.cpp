/*
 * Black-box tests of the command line of pal2rgb: the usage text, each
 * option letter with valid, invalid and repeated values, and the operands.
 * What -C, -p, -r and -c do to the output is tested by the convert and
 * output files of the suite.
 */

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tool_pal2rgb.h"

using namespace pal2rgbtool;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::readFile;
using tifftest::runTool;

namespace
{

/* The run showed the usage text on standard error and failed, and wrote no
 * output. */
testing::AssertionResult refused(const ToolResult &result, const Files &files)
{
    if (fileExists(files.out))
    {
        return testing::AssertionFailure() << files.out << " was written";
    }
    return ranExactly(result, 1, "", usageText());
}

/* -------------------------------- help ------------------------------- */

/* The usage text of a build with JPEG does not mention -c jpeg, which the
 * tool takes (see Pal2RgbJpeg).
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbArgs, HelpWritesTheUsageTextToStandardOutput)
{
    EXPECT_TRUE(ranExactly(runTool("pal2rgb", {"-h"}), 0, usageText(), ""));
    EXPECT_TRUE(
        ranExactly(runTool("pal2rgb", {"-h", "-h"}), 0, usageText(), ""));
    EXPECT_FALSE(tifftest::contains(usageText(), "jpeg"));
}

/* Options are handled in order, so -h ends the run before the operands are
 * looked at. */
TEST(Pal2RgbArgs, HelpWinsOverLaterChecks)
{
    EXPECT_TRUE(
        ranExactly(runTool("pal2rgb", {"-h", "no-such-input", "a", "b"}), 0,
                   usageText(), ""));
}

TEST(Pal2RgbArgs, BadValueBeforeHelpFails)
{
    EXPECT_TRUE(ranExactly(runTool("pal2rgb", {"-p", "bogus", "-h"}), 1, "",
                           usageText()));
}

/* ------------------------------ operands ----------------------------- */

TEST(Pal2RgbArgs, WrongNumberOfOperandsIsRefused)
{
    for (const std::vector<std::string> &args :
         {std::vector<std::string>{}, std::vector<std::string>{"a.tif"},
          std::vector<std::string>{"a.tif", "b.tif", "c.tif"},
          std::vector<std::string>{"-r", "1"},
          std::vector<std::string>{"-C", "8", "a.tif"}})
    {
        EXPECT_TRUE(ranExactly(runTool("pal2rgb", args), 1, "", usageText()))
            << args.size() << " arguments";
    }
}

/* Every option which takes a value, without one. */
TEST(Pal2RgbArgs, OptionWithoutItsValueIsRefused)
{
    for (const char letter : {'C', 'c', 'p', 'r'})
    {
        const ToolResult result =
            runTool("pal2rgb", {std::string("-") + letter});
        EXPECT_TRUE(tifftest::failsWith(result, 1, usageText())) << letter;
        EXPECT_TRUE(tifftest::getoptMentions(result.errors, letter))
            << letter << ": " << result.errors;
    }
}

TEST(Pal2RgbArgs, UnknownOptionIsRefused)
{
    const ToolResult result = runTool("pal2rgb", {"-z", "a", "b"});
    EXPECT_TRUE(tifftest::failsWith(result, 1, usageText()));
    EXPECT_TRUE(tifftest::getoptMentions(result.errors, 'z')) << result.errors;
}

/* ------------------------------- values ------------------------------ */

TEST(Pal2RgbArgs, ColourMapSizeWhichIsNotAnIntegerIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"", "abc", "8x", "8.0", "0x10", "2147483648", "-2147483649"})
    {
        EXPECT_TRUE(refused(files.run({"-C", value}), files))
            << "'" << value << "'";
    }
}

/* A later good value does not undo a bad one. */
TEST(Pal2RgbArgs, BadRepeatedValueIsRefused)
{
    const Files files;
    files.write({eight()});
    EXPECT_TRUE(refused(files.run({"-C", "x", "-C", "8"}), files));
    EXPECT_TRUE(refused(files.run({"-p", "x", "-p", "contig"}), files));
    EXPECT_TRUE(refused(files.run({"-r", "x", "-r", "1"}), files));
    EXPECT_TRUE(refused(files.run({"-c", "x", "-c", "none"}), files));
}

TEST(Pal2RgbArgs, PlanarConfigurationWhichIsNotKnownIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"", "Contig", "SEPARATE", "sep", "contig "})
    {
        EXPECT_TRUE(refused(files.run({"-p", value}), files))
            << "'" << value << "'";
    }
}

TEST(Pal2RgbArgs, RowsPerStripWhichIsNotANumberInRangeIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"abc", "", "1x", "1.0", "-2", "4294967296"})
    {
        EXPECT_TRUE(refused(files.run({"-r", value}), files))
            << "'" << value << "'";
    }
}

/* pal2rgb takes no CCITT scheme. */
TEST(Pal2RgbArgs, UnknownCompressionIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"", "bogus", "nonex", "packbitsx", "packbits:1", "LZW", "deflate",
          "g3", "g4", "lzma", "zstd", "webp"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

TEST(Pal2RgbArgs, JpegSuboptionWhichIsNeitherQualityNorRawIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"jpeg:", "jpeg:q", "jpeg: 5", "jpeg:-1", "jpeg:5x",
          "jpeg:75:", "jpeg:75:x", "jpeg:99999999999"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

TEST(Pal2RgbArgs, PredictorWhichIsNotANumberIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"lzw:", "lzw:x", "lzw:2x", "lzw:-1", "lzw:65536",
                              "zip:", "zip:x", "zip:2x"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

/* ------------------------------- files ------------------------------- */

TEST(Pal2RgbArgs, InputWhichIsNotATiffFileFails)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.in, "not a TIFF file"));
    EXPECT_TRUE(tifftest::failsWith(files.run(), 1, files.in));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Pal2RgbArgs, OutputWhichIsADirectoryFails)
{
    const Files files;
    files.write({eight()});
    std::error_code ec;
    ASSERT_TRUE(std::filesystem::create_directory(files.out, ec));
    EXPECT_TRUE(tifftest::failsWith(files.run(), 1, files.out));
    EXPECT_TRUE(std::filesystem::is_directory(files.out, ec));
}

TEST(Pal2RgbArgs, ExistingOutputIsReplaced)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, std::string(4096, 'x')));
    ASSERT_TRUE(quiet(files.convert(eight())));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
}

#ifndef _WIN32
/* Naming the input as the output, an invalid invocation, destroys the
 * input: it is truncated while it is being read.  Where libtiff maps the
 * input, the run reports success, and what the file then holds depends on the
 * host, so only that it is neither the input nor the converted image is
 * pinned; where it reads the file instead, the read fails and the file is
 * removed.  Not run on Windows, where a mapped file cannot be truncated.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbArgs, InputNamedAsOutputIsDestroyed)
{
    const Files files;
    files.write({eight()});
    const std::string before = readFile(files.in);
    const ToolResult result = runTool("pal2rgb", {files.in, files.in});
    ASSERT_FALSE(result.signalled) << result.errors;
    if (result.exitCode == 0)
    {
        EXPECT_NE(readFile(files.in), before);
        EXPECT_NE(samples(files.in), lookUp(map16(), indices(), true));
    }
    else
    {
        EXPECT_EQ(result.exitCode, 1) << result.errors;
        EXPECT_TRUE(tifftest::contains(result.errors, "Read error"))
            << result.errors;
        EXPECT_FALSE(fileExists(files.in));
    }
}

/* As above with a 512 by 512 input and separate output planes: on macOS
 * this invalid invocation ends with SIGBUS, leaving 8200 bytes in the file.
 * Disabled as the tool is killed; run with --gtest_also_run_disabled_tests,
 * or:
 *   pal2rgb -p separate big.tif big.tif   (big.tif: 512x512 8-bit palette,
 *                                          uncompressed)
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbArgs, DISABLED_LargeInputNamedAsSeparateOutputDoesNotCrash)
{
    const Files files;
    files.write({paletteImage(512, 512, map16(),
                              Bytes(size_t{512} * 512, uint8_t{100}))});
    const ToolResult result =
        runTool("pal2rgb", {"-p", "separate", files.in, files.in});
    EXPECT_FALSE(result.signalled) << result.errors;
}
#endif

} /* namespace */
