/*
 * Black-box tests of the command line of tiff2rgba: the usage text, each
 * option letter with valid, invalid and repeated values, and the operands.
 * What the options do to the output is tested by the paths, layout, output
 * and errors files of the suite.
 */

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2rgba.h"

using namespace tiff2rgbatool;
using tifftest::fileExists;
using tifftest::ranExactly;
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

/* The run succeeded quietly and wrote the samples @p expected. */
testing::AssertionResult wrote(const ToolResult &result, const Files &files,
                               const Bytes &expected)
{
    if (testing::AssertionResult ok = quiet(result); !ok)
    {
        return ok;
    }
    if (samples(files.out) != expected)
    {
        return testing::AssertionFailure() << "unexpected samples";
    }
    return testing::AssertionSuccess();
}

/* -------------------------------- help ------------------------------- */

TEST(Tiff2RgbaArgs, HelpWritesTheUsageTextToStandardOutput)
{
    EXPECT_TRUE(ranExactly(runTool("tiff2rgba", {"-h"}), 0, usageText(), ""));
    EXPECT_TRUE(
        ranExactly(runTool("tiff2rgba", {"-h", "-h"}), 0, usageText(), ""));
    EXPECT_TRUE(ranExactly(runTool("tiff2rgba", {"-b", "-n", "-h", "x"}), 0,
                           usageText(), ""));
}

/* Options are handled in order. */
TEST(Tiff2RgbaArgs, BadValueBeforeHelpFails)
{
    EXPECT_TRUE(ranExactly(runTool("tiff2rgba", {"-c", "bogus", "-h"}), 1, "",
                           usageText()));
}

/* ------------------------------ operands ----------------------------- */

TEST(Tiff2RgbaArgs, FewerThanTwoOperandsAreRefused)
{
    for (const std::vector<std::string> &args :
         {std::vector<std::string>{}, std::vector<std::string>{"a.tif"},
          std::vector<std::string>{"-b", "a.tif"},
          std::vector<std::string>{"-r", "1"},
          std::vector<std::string>{"-8", "-n", "a.tif"}})
    {
        EXPECT_TRUE(ranExactly(runTool("tiff2rgba", args), 1, "", usageText()))
            << args.size() << " arguments";
    }
}

/* Every option which takes a value, without one. */
TEST(Tiff2RgbaArgs, OptionWithoutItsValueIsRefused)
{
    for (const char letter : {'c', 'r', 't', 'B', 'M'})
    {
        const ToolResult result =
            runTool("tiff2rgba", {std::string("-") + letter});
        EXPECT_TRUE(tifftest::failsWith(result, 1, usageText())) << letter;
        EXPECT_TRUE(tifftest::getoptMentions(result.errors, letter))
            << letter << ": " << result.errors;
    }
}

TEST(Tiff2RgbaArgs, UnknownOptionIsRefused)
{
    const ToolResult result = runTool("tiff2rgba", {"-z", "a", "b"});
    EXPECT_TRUE(tifftest::failsWith(result, 1, usageText()));
    EXPECT_TRUE(tifftest::getoptMentions(result.errors, 'z')) << result.errors;
}

/* ------------------------------- values ------------------------------ */

TEST(Tiff2RgbaArgs, CompressionWhichIsNotKnownIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"", "bogus", "nonex", "LZW", "deflate", "packbits:1", "lzw:2",
          "zip:9", "jpeg:75", "g3", "g4", "lzma", "zstd", "webp"})
    {
        EXPECT_TRUE(refused(files.run({"-c", value}), files))
            << "'" << value << "'";
    }
}

/* -t is the same option as -r: rows per strip, not a tile width. */
TEST(Tiff2RgbaArgs, RowsPerStripWhichIsNotANumberInRangeIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *option : {"-r", "-t"})
    {
        for (const char *value : {"abc", "", "1x", "1.0", "-2", "4294967296"})
        {
            EXPECT_TRUE(refused(files.run({option, value}), files))
                << option << " '" << value << "'";
        }
    }
}

TEST(Tiff2RgbaArgs, BackgroundWhichIsNotAnIntegerIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"", "abc", "5x", "5.0", "0x10", "2147483648", "-2147483649"})
    {
        EXPECT_TRUE(refused(files.run({"-B", value}), files))
            << "'" << value << "'";
    }
}

TEST(Tiff2RgbaArgs, MemoryLimitWhichIsNotANumberIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"", "abc", "-1", "1x", "1.5", "99999999999999999999"})
    {
        EXPECT_TRUE(refused(files.run({"-M", value}), files))
            << "'" << value << "'";
    }
}

/* -M takes any base which strtoull() takes, with a sign or spaces; -B only
 * decimal. */
TEST(Tiff2RgbaArgs, MemoryLimitForms)
{
    const Files files;
    files.write({eight()});
    for (const char *value : {"0", "1", "0x1", "010", "+1", " 2 "})
    {
        EXPECT_TRUE(wrote(files.run(uncompressed({"-M", value})), files,
                          opaque(eightRgb())))
            << "'" << value << "'";
    }
}

/* A later good value does not undo a bad one. */
TEST(Tiff2RgbaArgs, BadRepeatedValueIsRefused)
{
    const Files files;
    files.write({eight()});
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-c", "x", "-c", "none"},
          std::vector<std::string>{"-r", "x", "-r", "1"},
          std::vector<std::string>{"-t", "x", "-t", "1"},
          std::vector<std::string>{"-B", "x", "-B", "1"},
          std::vector<std::string>{"-M", "x", "-M", "1"}})
    {
        EXPECT_TRUE(refused(files.run(options), files))
            << options[0] << " " << options[1];
    }
}

/* The last value of a repeated option is used; -r and -t set the same. */
TEST(Tiff2RgbaArgs, LaterValueWins)
{
    const Files files;
    files.write({eight()});
    ASSERT_TRUE(quiet(files.run(uncompressed({"-r", "2", "-t", "1"}))));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 1U);
    ASSERT_TRUE(quiet(files.run(uncompressed({"-t", "2", "-r", "1"}))));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 1U);
    /* a raster of more than 1 MiB: only the last limit counts */
    files.write({rgbImage(512, 513, Bytes(size_t{512} * 513 * 3, 1))});
    EXPECT_TRUE(quiet(files.run(uncompressed({"-M", "1", "-M", "0"}))));
    EXPECT_TRUE(
        tifftest::failsWith(files.run(uncompressed({"-M", "0", "-M", "1"})), 1,
                            "over memory limit"));
    files.write({eight()});
    ASSERT_TRUE(quiet(files.run({"-c", "packbits", "-c", "none"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    /* -n composites (c * a + background * (255 - a)) / 255, truncated, of
     * the pixel 100, 50, 25 with alpha 128 */
    files.write({rgbaImage(1, 1, {100, 50, 25, 128}, EXTRASAMPLE_ASSOCALPHA)});
    EXPECT_TRUE(wrote(files.run(uncompressed({"-n", "-B", "1", "-B", "7"})),
                      files, {53, 28, 16}));
    EXPECT_TRUE(wrote(files.run(uncompressed({"-n", "-B", "7", "-B", "1"})),
                      files, {50, 25, 13}));
}

TEST(Tiff2RgbaArgs, FlagsMayBeRepeated)
{
    const Files files;
    files.write({eight()});
    EXPECT_TRUE(
        wrote(files.run(uncompressed({"-n", "-n"})), files, eightRgb()));
    EXPECT_TRUE(wrote(files.run(uncompressed({"-b", "-b"})), files,
                      opaque(eightRgb())));
    ASSERT_TRUE(quiet(files.run(uncompressed({"-8", "-8"}))));
    EXPECT_TRUE(isBigTiff(files.out));
}

/* ------------------------------- files ------------------------------- */

TEST(Tiff2RgbaArgs, OutputWhichIsADirectoryFails)
{
    const Files files;
    files.write({eight()});
    std::error_code ec;
    ASSERT_TRUE(std::filesystem::create_directory(files.out, ec));
    EXPECT_TRUE(tifftest::failsWith(files.run(), 1, files.out));
    EXPECT_TRUE(std::filesystem::is_directory(files.out, ec));
}

TEST(Tiff2RgbaArgs, ExistingOutputIsReplaced)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, std::string(4096, 'x')));
    files.write({eight()});
    EXPECT_TRUE(wrote(files.run(uncompressed()), files, opaque(eightRgb())));
}

/* Every operand before the last is an input; their images follow one
 * another in the output. */
TEST(Tiff2RgbaArgs, SeveralInputsAreConcatenated)
{
    const Files files;
    files.write({eight()});
    ASSERT_TRUE(quiet(
        runTool("tiff2rgba", {"-c", "none", files.in, files.in, files.out})));
    EXPECT_EQ(directories(files.out), 2);
}

TEST(Tiff2RgbaArgs, MissingLaterInputRemovesTheOutput)
{
    const Files files;
    files.write({eight()});
    tifftest::ScratchNames names("tool_tiff2rgba_");
    const std::string missing = names.name("missing.tif");
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2rgba", {"-c", "none", files.in, missing, files.out}), 1,
        missing));
    EXPECT_FALSE(fileExists(files.out));
}

#ifndef _WIN32
/* Only an output which the run created, or a regular file, is removed. */
TEST(Tiff2RgbaArgs, SymbolicLinkOutputIsLeftAfterAFailure)
{
    const Files files;
    tifftest::ScratchNames names("tool_tiff2rgba_");
    const std::string target = names.name("target.tif");
    ASSERT_TRUE(tifftest::writeTextFile(target, "old"));
    std::error_code ec;
    std::filesystem::create_symlink(target, files.out, ec);
    if (ec)
    {
        GTEST_SKIP() << "cannot make a symbolic link: " << ec.message();
    }
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2rgba", {names.name("missing.tif"), files.out}), 1,
        "missing.tif"));
    EXPECT_TRUE(std::filesystem::is_symlink(files.out, ec));
}

/* Naming the input as the output, an invalid invocation: the output is
 * opened first, which empties the input, and the failure to read it then
 * removes the file.  Nothing is written on either stream.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaArgs, InputNamedAsOutputIsDeletedSilently)
{
    const Files files;
    files.write({eight()});
    EXPECT_TRUE(
        ranExactly(runTool("tiff2rgba", {files.in, files.in}), 1, "", ""));
    EXPECT_FALSE(fileExists(files.in));
}
#endif

} /* namespace */
