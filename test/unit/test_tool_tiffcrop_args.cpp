/*
 * Black-box tests of tiffcrop: help and version, the operands, the options
 * which change how files are opened and read, and naming an input as the
 * output.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::filePages;
using tiffcropinputs::grid;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::hint;
using tiffcroptool::images;
using tiffcroptool::longTag;
using tiffcroptool::rasterOf;
using tiffcroptool::refusedWith;
using tiffcroptool::said;
using tiffcroptool::sizes;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::readFile;
using tifftest::Stream;
using tifftest::ToolResult;

namespace
{

/* The first and the last lines of the usage text, after the library's
 * version. */
std::string usageStart()
{
    return std::string("\n") + TIFFGetVersion() +
           "\n\nCopy, crop, convert, extract, and/or process TIFF files\n\n"
           "usage: tiffcrop [options] source1 ... sourceN  destination\n"
           "where options are:\n"
           " -h       Print this syntax listing\n";
}

const char *const kUsageEnd =
    "             such as - H, -V, -P, -J or -K are not supported and may "
    "cause buffer overflows.\n\n";

bool isUsage(const std::string &text)
{
    const std::string end = kUsageEnd;
    return text.rfind(usageStart(), 0) == 0 && text.size() >= end.size() &&
           text.compare(text.size() - end.size(), end.size(), end) == 0;
}

TEST(TiffcropArgs, HelpWritesTheUsageTextOnStandardOutput)
{
    const ToolResult help = tiffcrop({"-h"});
    EXPECT_TRUE(tifftest::showsUsage(help, 0, Stream::Out, "usage: tiffcrop"));
    EXPECT_TRUE(isUsage(help.output)) << help.output;
    const ToolResult none = tiffcrop({});
    EXPECT_TRUE(tifftest::showsUsage(none, 1, Stream::Err, "usage: tiffcrop"));
    EXPECT_EQ(none.errors, help.output);
}

TEST(TiffcropArgs, HelpEndsTheRunBeforeLaterArguments)
{
    const ToolResult r = tiffcrop({"-h", "-e", "nosuchmode"});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(r.errors, "");
    EXPECT_TRUE(isUsage(r.output)) << r.output;
}

TEST(TiffcropArgs, VersionPrintsTheReleaseAndTheCopyrights)
{
    const std::string text =
        std::string("Library Release: ") + TIFFGetVersion() +
        "\nTiffcp code: Copyright (c) 1988-1997 Sam Leffler\n"
        "           : Copyright (c) 1991-1997 Silicon Graphics, Inc\n"
        "Tiffcrop additions: Copyright (c) 2007-2010 Richard Nolde\n";
    EXPECT_TRUE(tifftest::ranExactly(tiffcrop({"-v"}), 0, text, ""));
    /* The run ends at -v: what follows it is not read. */
    EXPECT_TRUE(tifftest::ranExactly(tiffcrop({"-v", "-e", "nosuchmode"}), 0,
                                     text, ""));
}

TEST(TiffcropArgs, FewerThanTwoOperandsShowTheUsageText)
{
    const ToolResult plain = tiffcrop({});
    ASSERT_TRUE(isUsage(plain.errors)) << plain.errors;
    Files files;
    const std::string in = files.image(grid(8, 6));
    EXPECT_TRUE(tifftest::ranExactly(tiffcrop({}, {in}), 1, "", plain.errors));
    EXPECT_TRUE(
        tifftest::ranExactly(tiffcrop({"-a"}, {in}), 1, "", plain.errors));
}

TEST(TiffcropArgs, UnknownOptionPointsToHelp)
{
    const ToolResult r = tiffcrop({"-q"}, {"a.tif", "b.tif"});
    EXPECT_EQ(r.exitCode, 1);
    EXPECT_TRUE(tifftest::getoptMentions(r.errors, 'q')) << r.errors;
    EXPECT_TRUE(contains(r.errors, hint())) << r.errors;
    EXPECT_EQ(r.output, "");
}

TEST(TiffcropArgs, EveryOptionWithAValueRefusesAMissingOne)
{
    for (const char letter : std::string("cdefklmprwzDEFHIJKNOPRSUVXYZ"))
    {
        const ToolResult r = tiffcrop({std::string("-") + letter});
        EXPECT_EQ(r.exitCode, 1) << letter;
        EXPECT_TRUE(tifftest::getoptMentions(r.errors, letter)) << r.errors;
        EXPECT_TRUE(contains(r.errors, hint())) << letter << ' ' << r.errors;
        EXPECT_EQ(r.output, "") << letter;
    }
}

/* ------------------------------ -a ------------------------------ */

TEST(TiffcropArgs, AppendAddsADirectoryToAnExistingOutput)
{
    Files files;
    const std::string in = files.image(grid(8, 6));
    const std::string other = files.image(grid(4, 3), {}, "other.tif");
    const std::string out = files.other("out.tif");
    converted({}, in, out);
    converted({"-a"}, other, out);
    EXPECT_EQ(sizes(out), "8x6 4x3");
    /* Without -a the output is replaced. */
    converted({}, other, out);
    EXPECT_EQ(sizes(out), "4x3");
}

TEST(TiffcropArgs, AppendCreatesAnOutputWhichDoesNotExist)
{
    Files files;
    const std::string in = files.image(grid(8, 6));
    const std::string out = files.other("out.tif");
    converted({"-a"}, in, out);
    EXPECT_EQ(sizes(out), "8x6");
}

/* --------------------------- -B -L -M -C --------------------------- */

TEST(TiffcropArgs, ByteOrderOfTheOutputIsThatAsked)
{
    Files files;
    toolsamples::Layout big;
    big.order = toolsamples::ByteOrder::big;
    const std::string little = files.image(grid(8, 6));
    const std::string large = files.image(grid(8, 6), big, "big.tif");
    const std::string out = files.other("out.tif");
    converted({"-B"}, little, out);
    EXPECT_EQ(readFile(out).substr(0, 2), "MM");
    EXPECT_EQ(rasterOf(out), grid(8, 6));
    converted({"-L"}, large, out);
    EXPECT_EQ(readFile(out).substr(0, 2), "II");
    EXPECT_EQ(rasterOf(out), grid(8, 6));
}

/* -M is documented to suppress memory mapping and -C strip chopping "when
 * reading"; tiffcrop opens its input without either letter.  An input of one
 * uncompressed strip of 12800 bytes is chopped on reading (where the build
 * chops), and -C leaves the number of rows of the output as it was without
 * it.
 * See issue #1324. */
TEST(TiffcropArgs, MapAndChopLettersDoNotChangeWhatIsRead)
{
    Files files;
    const toolsamples::Raster image = grid(64, 200);
    const std::string in = files.image(image);
    const std::string plain = files.other("plain.tif");
    converted({}, in, plain);
    const uint32_t rows = longTag(plain, TIFFTAG_ROWSPERSTRIP);
    ASSERT_NE(rows, 0U);
    for (const char *letter : {"-C", "-M"})
    {
        const std::string out = files.other("out.tif");
        converted({letter}, in, out);
        EXPECT_EQ(longTag(out, TIFFTAG_ROWSPERSTRIP), rows) << letter;
        EXPECT_EQ(rasterOf(out), image) << letter;
    }
}

TEST(TiffcropArgs, EightOpenModeLettersAreAcceptedAndANinthIsRefused)
{
    for (const char *letter : {"-B", "-L", "-M", "-C"})
    {
        Files files;
        const std::string in = files.image(grid(8, 6));
        const std::string out = files.other("out.tif");
        converted(std::vector<std::string>(8, letter), in, out);
        EXPECT_EQ(sizes(out), "8x6") << letter;
        EXPECT_TRUE(refusedWith(
            std::vector<std::string>(9, letter),
            said("To many options for output file open modes. Maximum "
                 "allowed ",
                 "9") +
                hint()))
            << letter;
    }
}

/* ------------------------------ -d ------------------------------ */

/* The option is documented to set the first image processed; main() takes the
 * first image from the -N list or from the start of the file and never reads
 * what -d stored.
 * See issue #1324. */
TEST(TiffcropArgs, DirectoryOffsetIsIgnored)
{
    Files files;
    const std::string in =
        files.write(filePages({grid(8, 6), grid(10, 6), grid(12, 6)}));
    const std::string out = files.other("out.tif");
    converted({"-d", "3"}, in, out);
    EXPECT_EQ(sizes(out), "8x6 10x6 12x6");
}

/* The number is read with strtol(), and what follows it is not looked at.
 * See issue #1324. */
TEST(TiffcropArgs, DirectoryOffsetWithTrailingTextIsAccepted)
{
    Files files;
    const std::string in = files.image(grid(8, 6));
    const std::string out = files.other("out.tif");
    converted({"-d", "1x"}, in, out);
    EXPECT_EQ(sizes(out), "8x6");
}

/* ------------------------------ -i ------------------------------ */

TEST(TiffcropArgs, IgnoreLetsARunPassAStripWhichCannotBeRead)
{
    Files files;
    toolsamples::Layout layout;
    layout.rowsPerStrip = 2;
    layout.badStrip = 1;
    const std::string in = files.image(grid(8, 6), layout);
    const std::string out = files.other("out.tif");

    const ToolResult stopped = tiffcrop({}, {in, out});
    EXPECT_EQ(stopped.exitCode, 1) << stopped.errors;
    EXPECT_TRUE(
        contains(stopped.errors, said("main", "Unable to load source image")))
        << stopped.errors;
    EXPECT_FALSE(fileExists(out));

    const std::string warnings = converted({"-i"}, in, out);
    EXPECT_TRUE(contains(warnings, "Read error")) << warnings;
    EXPECT_EQ(sizes(out), "8x6");
}

/* ------------------------------ -k ------------------------------ */

/* The image of 2048 by 1024 bytes needs a read buffer of 2 MiB and 3 bytes,
 * the largest allocation of these tests. */
TEST(TiffcropArgs, MemoryLimitRefusesAnImageWhichDoesNotFit)
{
    Files files;
    const toolsamples::Raster image = grid(2048, 1024);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");
    const std::string refusal =
        "MemoryLimitError: allocation of 2097155 bytes is forbidden. Limit is "
        "1048576.\n"
        "                  use -k option to change limit.\n" +
        said("loadImage", "Unable to allocate read buffer") +
        said("main", "Unable to load source image");
    EXPECT_TRUE(
        tifftest::ranExactly(tiffcrop({"-k", "1"}, {in, out}), 1, "", refusal));
    EXPECT_FALSE(fileExists(out));
    /* The limit is in MiB, and 2 MiB is 3 bytes too few. */
    const ToolResult two = tiffcrop({"-k", "2"}, {in, out});
    EXPECT_EQ(two.exitCode, 1) << two.errors;
    EXPECT_TRUE(contains(two.errors, "Limit is 2097152.")) << two.errors;
    for (const char *limit : {"3", "0x3", "0"})
    {
        converted({"-k", limit}, in, out);
        EXPECT_EQ(longTag(out, TIFFTAG_IMAGEWIDTH), 2048U) << limit;
    }
}

/* ------------------- an input named as the output ------------------- */

/* tiffcrop reads the whole image from its input, which it holds open and
 * mapped, and then opens the output of the same name, which truncates it.
 * What is the same with and without mmap is that the file is still there and
 * opens as the image.  Windows does not truncate a mapped file. */
#ifndef _WIN32
TEST(TiffcropArgs, InputNamedAsOutput)
{
    Files files;
    const toolsamples::Raster image = grid(8, 6);
    const std::string path = files.image(image);
    const ToolResult r = tiffcrop({}, {path, path});
    EXPECT_FALSE(r.signalled) << r.errors;
    ASSERT_TRUE(fileExists(path));
    EXPECT_EQ(images(path), 1U);
    EXPECT_EQ(rasterOf(path), image);
}

/* With an image too large to have been copied before the file was truncated,
 * the tool is killed by SIGBUS when it goes back to the mapping (macOS,
 * arm64), and the input is left as a file without a directory:
 *
 *   tiffcrop -z 1,1,4,4 in.tif in.tif      (in.tif: 600 by 600, one strip)
 *
 * The output is bounded by the input's size.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST(TiffcropArgs, DISABLED_LargeInputNamedAsOutput)
{
    Files files;
    const std::string path = files.image(grid(600, 600));
    const ToolResult r = tiffcrop({"-z", "1,1,4,4"}, {path, path});
    EXPECT_FALSE(r.signalled) << r.errors;
    EXPECT_GE(images(path), 1U);
}
#endif

} // namespace
