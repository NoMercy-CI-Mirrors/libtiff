/*
 * Black-box tests of the tiffcp command-line tool: its options other than
 * -c, and the image numbers which may follow an input file name.
 */

#include <bit>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"
#include "tool_tiffcp_image.h"

using tiffcptool::holdsImage;
using tiffcptool::Image;
using tiffcptool::openTiff;
using tiffcptool::readFile;
using tiffcptool::runTiffcp;
using tiffcptool::runTiffcpOk;
using tiffcptool::TiffPtr;
using tiffcptool::writeImage;
using tifftest::contains;
using tifftest::directoryCount;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ScratchFiles;
using tifftest::showsUsage;
using tifftest::ToolResult;

namespace
{

const char *const kUsage = "usage: tiffcp [options] input... output";

/* A file of three directories, whose widths are 40, 41 and 42. */
void writePages(const std::string &path)
{
    TiffPtr tif = openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    for (uint32_t page = 0; page < 3; page++)
    {
        Image img;
        img.width = 40 + page;
        tiffcptool::setImageTags(tif.get(), img);
        tiffcptool::writePixels(tif.get(), img);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
}

/* The widths of the directories of @p path. */
std::vector<uint32_t> widths(const std::string &path)
{
    TiffPtr tif = openTiff(path);
    if (tif == nullptr)
    {
        return {};
    }
    std::vector<uint32_t> result(TIFFNumberOfDirectories(tif.get()));
    for (uint32_t &width : result)
    {
        (void)TIFFGetField(tif.get(), TIFFTAG_IMAGEWIDTH, &width);
        (void)TIFFReadDirectory(tif.get());
    }
    return result;
}

uint32_t rowsPerStrip(const std::string &path)
{
    return tiffcptool::readTag32(path, TIFFTAG_ROWSPERSTRIP);
}

/* The test files of one test: an input and an output. */
struct Files
{
    ScratchFiles scratch;
    std::string in;
    std::string out;

    explicit Files(const std::string &name)
        : in(scratch.add("tool_tiffcp_" + name + "_in.tif")),
          out(scratch.add("tool_tiffcp_" + name + "_out.tif"))
    {
    }
};

/* ---------------------------- image numbers --------------------------- */

struct Selection
{
    const char *spec; /* after the file name */
    std::vector<uint32_t> expected;
};

TEST(TiffcpImageSpec, SelectsImagesByNumber)
{
    Files f("spec");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    const Selection selections[] = {
        {"", {40, 41, 42}},
        {",0", {40}},
        {",2", {42}},
        {",1,0", {41, 40}},
        {",0,0", {40, 40}},
        {",2,1,0", {42, 41, 40}},
        /* A trailing comma continues with the images which follow. */
        {",1,", {41, 42}},
        {",", {40, 41, 42}},
        /* See issue #1323.  An empty
         * number stands for the current image. */
        {",,", {40, 41, 42}},
        {",,1", {40, 41}},
        /* The number is read as in C: hexadecimal and octal. */
        {",0x1", {41}},
        {",02", {42}},
    };
    for (const Selection &s : selections)
    {
        SCOPED_TRACE(s.spec);
        runTiffcpOk({f.in + s.spec, f.out});
        EXPECT_EQ(widths(f.out), s.expected);
    }
}

TEST(TiffcpImageSpec, EachInputHasItsOwnNumbers)
{
    Files f("spec_each");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    runTiffcpOk({f.in + ",2", f.in + ",0", f.in, f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{42, 40, 40, 41, 42}));
}

TEST(TiffcpImageSpec, MissingFirstImageFails)
{
    Files f("spec_missing");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    EXPECT_TRUE(
        failsWith(runTiffcp({f.in + ",3", f.out}), 1, f.in + ",3 not found!"));
    EXPECT_FALSE(fileExists(f.out));
    /* -1 and 010 are read as numbers too. */
    EXPECT_TRUE(failsWith(runTiffcp({f.in + ",-1", f.out}), 1,
                          f.in + ",4294967295 not found!"));
    EXPECT_TRUE(failsWith(runTiffcp({f.in + ",010", f.out}), 1,
                          f.in + ",8 not found!"));
    EXPECT_FALSE(fileExists(f.out));
}

/* See issue #1323.  A later image which
 * does not exist ends the input, with a message but exit status 0, and the
 * numbers after it are ignored. */
TEST(TiffcpImageSpec, MissingLaterImageStillSucceeds)
{
    Files f("spec_later");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    const ToolResult r = runTiffcp({f.in + ",0,5,1", f.out});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(contains(r.errors, f.in + ",5 not found!")) << r.errors;
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40}));
}

/* See issue #1323.  A malformed list
 * calls exit() without closing the output, which is left behind. */
TEST(TiffcpImageSpec, MalformedListFailsAndLeavesTheOutput)
{
    Files f("spec_syntax");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    const std::string message =
        "Expected a , separated image # list after " + f.in;
    for (const char *spec : {",x", ",1x", ",0;1"})
    {
        SCOPED_TRACE(spec);
        std::remove(f.out.c_str());
        EXPECT_TRUE(failsWith(runTiffcp({f.in + spec, f.out}), 1, message));
        EXPECT_TRUE(fileExists(f.out));
        EXPECT_EQ(directoryCount(f.out), 0u);
    }
    /* After a copied input, its directories are kept. */
    std::remove(f.out.c_str());
    EXPECT_TRUE(failsWith(runTiffcp({f.in, f.in + ",x", f.out}), 1, message));
    EXPECT_EQ(directoryCount(f.out), 3u);
}

TEST(TiffcpImageSpec, SeparatorCanBeChanged)
{
    Files f("spec_comma");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    runTiffcpOk({"-,=%", f.in + "%2%0", f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{42, 40}));
    /* The comma is then part of the file name. */
    EXPECT_TRUE(
        failsWith(runTiffcp({"-,=%", f.in + ",1", f.out}), 1, f.in + ",1"));
    /* Only the first character after "=" is used. */
    runTiffcpOk({"-,=%:", f.in + "%1", f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{41}));
    /* The bias image specification uses the same separator. */
    runTiffcpOk({"-,=%", "-b", f.in + "%0", f.in + "%0", f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40}));
}

TEST(TiffcpImageSpec, SeparatorWithoutEqualsShowsUsage)
{
    Files f("spec_noequals");
    EXPECT_TRUE(showsUsage(runTiffcp({"-,%", f.in, f.out}), 1,
                           tifftest::Stream::Err, kUsage));
    EXPECT_FALSE(fileExists(f.out));
}

/* TODO(maintainer): cite the issue number once filed.  With "-,=" the
 * separator is NUL, so tiffcp takes the NUL which ends the input name for a
 * separator and reads the byte past it.  What follows in memory, here the
 * output name, is then parsed as an image number; after the last argument
 * comes the environment.  This reads out of bounds, within the process's own
 * argument and environment strings, and AddressSanitizer does not report
 * it.  Cygwin builds the argument strings itself, so there, as on Windows,
 * their layout is not known. */
TEST(TiffcpImageSpec, EmptySeparatorReadsBeyondTheFileName)
{
#if defined(_WIN32) || defined(__CYGWIN__)
    GTEST_SKIP() << "the layout of the argument strings is not known";
#else
    Files f("spec_empty_separator");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    EXPECT_TRUE(failsWith(runTiffcp({"-,=", f.in, f.out}), 1,
                          "separated image # list after " + f.in));
#endif
}

/* -------------------------------- -o ---------------------------------- */

TEST(TiffcpOptions, DirectoryOffsetStartsAtThatDirectory)
{
    Files f("offset");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    uint64_t second = 0;
    {
        TiffPtr tif = openTiff(f.in);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetDirectory(tif.get(), 1), 1);
        second = TIFFCurrentDirOffset(tif.get());
    }
    char hex[32];
    std::snprintf(hex, sizeof(hex), "0x%llx",
                  static_cast<unsigned long long>(second));
    for (const std::string &offset : {std::to_string(second), std::string(hex),
                                      " " + std::to_string(second)})
    {
        SCOPED_TRACE(offset);
        runTiffcpOk({"-o", offset, f.in, f.out});
        EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{41, 42}));
    }
    /* It applies to every input, and before the image numbers. */
    runTiffcpOk({"-o", hex, f.in, f.in, f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{41, 42, 41, 42}));
    runTiffcpOk({"-o", hex, f.in + ",0", f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{41}));
    /* Offset 0 means no offset. */
    runTiffcpOk({"-o", "0", f.in, f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40, 41, 42}));
    EXPECT_TRUE(failsWith(runTiffcp({"-o", "5", f.in, f.out}), 1,
                          "Error, setting subdirectory at 5"));
    EXPECT_FALSE(fileExists(f.out));
}

TEST(TiffcpOptions, MalformedDirectoryOffsetShowsUsage)
{
    Files f("offset_bad");
    for (const char *offset :
         {"", " ", "-1", "+8", "8 ", "0x", "18446744073709551616"})
    {
        SCOPED_TRACE(offset);
        EXPECT_TRUE(showsUsage(runTiffcp({"-o", offset, f.in, f.out}), 1,
                               tifftest::Stream::Err, kUsage));
    }
    EXPECT_FALSE(fileExists(f.out));
}

/* -------------------------------- -a ---------------------------------- */

TEST(TiffcpOptions, AppendAddsDirectories)
{
    Files f("append");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    /* The output need not exist. */
    runTiffcpOk({"-a", f.in + ",0", f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40}));
    runTiffcpOk({"-a", f.in + ",2,1", f.out});
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40, 42, 41}));
    /* The format of an existing output is kept.
     * See issue #1323.  With -8, an
     * image appended to a classic TIFF is written but not linked into the
     * file: it is lost, with exit status 0. */
    const std::string before = readFile(f.out);
    runTiffcpOk({"-a", "-8", f.in + ",0", f.out});
    EXPECT_EQ(readFile(f.out).substr(0, 4), before.substr(0, 4));
    EXPECT_GT(readFile(f.out).size(), before.size());
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40, 42, 41}));
    /* Without -8, a BigTIFF output is appended to as such. */
    const std::string big = f.scratch.add("tool_tiffcp_append_big_out.tif");
    runTiffcpOk({"-8", f.in + ",0", big});
    runTiffcpOk({"-a", f.in + ",1", big});
    EXPECT_EQ(widths(big), (std::vector<uint32_t>{40, 41}));
    /* See issue #1323.  Asking for the
     * byte order which is not the host's makes an existing file of the
     * host's order unreadable. */
    const bool hostBig = std::endian::native == std::endian::big;
    EXPECT_TRUE(
        failsWith(runTiffcp({"-a", hostBig ? "-L" : "-B", f.in + ",0", f.out}),
                  1, "bad version number"));
    EXPECT_EQ(directoryCount(f.out), 3u);
}

TEST(TiffcpOptions, AppendKeepsTheImagesCopiedBeforeAFailure)
{
    Files f("append_fail");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    runTiffcpOk({"-a", f.in + ",0", f.out});
    EXPECT_TRUE(failsWith(
        runTiffcp({"-a", f.in + ",1", "tool_tiffcp_no_such.tif", f.out}), 1,
        "tool_tiffcp_no_such.tif"));
    EXPECT_EQ(widths(f.out), (std::vector<uint32_t>{40, 41}));
}

TEST(TiffcpOptions, AppendToANonTiffFails)
{
    Files f("append_junk");
    ASSERT_NO_FATAL_FAILURE(writePages(f.in));
    ASSERT_TRUE(tifftest::writeTextFile(f.out, "not a TIFF file"));
    EXPECT_TRUE(failsWith(runTiffcp({"-a", f.in, f.out}), 1, f.out));
    EXPECT_EQ(readFile(f.out), "not a TIFF file");
}

/* --------------------------- output format ---------------------------- */

TEST(TiffcpOptions, ByteOrderAndBigTiff)
{
    Files f("format");
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, Image()));
    const bool hostBig = std::endian::native == std::endian::big;
    struct Format
    {
        std::vector<std::string> options;
        bool big; /* byte order */
        bool bigTiff;
    };
    const Format formats[] = {
        {{}, hostBig, false},
        {{"-B"}, true, false},
        {{"-L"}, false, false},
        {{"-8"}, hostBig, true},
        {{"-8", "-B"}, true, true},
        {{"-L", "-8"}, false, true},
        /* See issue #1323.  Of -B and
         * -L the last does not win: the one which asks for the order which
         * is not the host's does. */
        {{"-B", "-L"}, !hostBig, false},
        {{"-L", "-B"}, !hostBig, false},
        /* See issue #1323.  Only eight
         * such options are remembered; the rest are ignored. */
        {{"-L", "-L", "-L", "-L", "-L", "-L", "-L", "-L", "-8"}, false, false},
    };
    for (const Format &format : formats)
    {
        std::string text;
        for (const std::string &option : format.options)
        {
            text += option + " ";
        }
        SCOPED_TRACE(text);
        std::vector<std::string> args = format.options;
        args.insert(args.end(), {f.in, f.out});
        runTiffcpOk(args);
        const std::string header = readFile(f.out).substr(0, 4);
        const char version = format.bigTiff ? 43 : 42;
        const std::string expected = format.big
                                         ? std::string{'M', 'M', '\0', version}
                                         : std::string{'I', 'I', version, '\0'};
        EXPECT_EQ(header, expected);
        EXPECT_TRUE(holdsImage(f.out, Image()));
    }
}

TEST(TiffcpOptions, NoMemoryMappingGivesTheSameOutput)
{
    Files f("nommap");
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, Image()));
    runTiffcpOk({f.in, f.out});
    const std::string mapped = readFile(f.out);
    runTiffcpOk({"-M", f.in, f.out});
    EXPECT_EQ(readFile(f.out), mapped);
}

/* A single uncompressed strip is read in pieces.
 * See issue #1323.  -C, "disable strip
 * chopping", is applied to the output only, so it has no effect. */
TEST(TiffcpOptions, NoStripChoppingDoesNotChangeTheCopy)
{
    Files f("nochop");
    Image img;
    img.width = 256;
    img.length = 512;
    img.rowsPerStrip = 512;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    /* The library chops the strip when it reads it, unless it was built
     * not to. */
    const uint32_t read = rowsPerStrip(f.in);
    if (read == 512u)
    {
        GTEST_SKIP() << "strip chopping is not enabled";
    }
    runTiffcpOk({f.in, f.out});
    const std::string chopped = readFile(f.out);
    EXPECT_LT(read, 512u);
    EXPECT_EQ(rowsPerStrip(f.out), read);
    EXPECT_TRUE(holdsImage(f.out, img));
    runTiffcpOk({"-C", f.in, f.out});
    EXPECT_EQ(readFile(f.out), chopped);
}

/* ------------------------------- layout ------------------------------- */

TEST(TiffcpOptions, RowsPerStrip)
{
    Files f("rows");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    struct Rows
    {
        const char *option;
        uint32_t expected;
    };
    const Rows cases[] = {
        {"1", 1},
        {"36", 36},
        {"37", 37},
        /* A value beyond the image length is stored as given. */
        {"100", 100},
        /* -1, and its unsigned form, put the image in one strip. */
        {"-1", 37},
        {"4294967295", 37},
        /* 0 is the default: that of the input. */
        {"0", 8},
    };
    for (const Rows &c : cases)
    {
        SCOPED_TRACE(c.option);
        runTiffcpOk({"-r", c.option, f.in, f.out});
        EXPECT_EQ(rowsPerStrip(f.out), c.expected);
        EXPECT_TRUE(holdsImage(f.out, img));
    }
    for (const char *option : {"-2", "x", "", "4294967296", "8x"})
    {
        SCOPED_TRACE(option);
        EXPECT_TRUE(showsUsage(runTiffcp({"-r", option, f.in, f.out}), 1,
                               tifftest::Stream::Err, kUsage));
    }
}

/* RowsPerStrip of the input is limited to the image length. */
TEST(TiffcpOptions, RowsPerStripOfTheInputIsClipped)
{
    Files f("rows_clip");
    Image img;
    img.rowsPerStrip = 1000;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    runTiffcpOk({"-M", "-C", f.in, f.out});
    EXPECT_EQ(rowsPerStrip(f.out), 37u);
}

TEST(TiffcpOptions, TileSize)
{
    Files f("tilesize");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    struct Tiles
    {
        std::vector<std::string> options;
        uint32_t width;
        uint32_t length;
    };
    const Tiles cases[] = {
        /* The defaults come from the library. */
        {{"-t"}, 256, 256},
        {{"-w", "32"}, 32, 256},
        {{"-l", "32"}, 256, 32},
        {{"-w", "0", "-l", "0"}, 256, 256},
        /* 4294967295 is the value for "not given". */
        {{"-w", "4294967295"}, 256, 256},
        /* Sizes are rounded up to a multiple of 16. */
        {{"-w", "17", "-l", "1"}, 32, 16},
    };
    for (const Tiles &c : cases)
    {
        SCOPED_TRACE(c.options.back());
        std::vector<std::string> args = c.options;
        args.insert(args.end(), {f.in, f.out});
        runTiffcpOk(args);
        EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILEWIDTH), c.width);
        EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILELENGTH), c.length);
        EXPECT_TRUE(holdsImage(f.out, img));
    }
    for (const char *option : {"-w", "-l"})
    {
        for (const char *value : {"x", "-1", "4294967296", "16k", ""})
        {
            SCOPED_TRACE(std::string(option) + " " + value);
            EXPECT_TRUE(showsUsage(runTiffcp({option, value, f.in, f.out}), 1,
                                   tifftest::Stream::Err, kUsage));
        }
    }
}

/* Tiles and strips are kept from the input, unless -s or -t is given. */
TEST(TiffcpOptions, LayoutFollowsTheInput)
{
    Files f("layout");
    Image img;
    img.tiled = true;
    img.tileWidth = 32;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    runTiffcpOk({f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILEWIDTH), 32u);
    EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILELENGTH), 16u);
    EXPECT_TRUE(holdsImage(f.out, img));
    runTiffcpOk({"-s", f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILEWIDTH), 0u);
    EXPECT_TRUE(holdsImage(f.out, img));
    /* The last of -s and -t wins. */
    runTiffcpOk({"-s", "-t", f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILEWIDTH), 32u);
    runTiffcpOk({"-t", "-s", f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag32(f.out, TIFFTAG_TILEWIDTH), 0u);
}

/* See issue #1323.  Whether the output
 * is tiled is decided by the first image copied, and then applies to all. */
TEST(TiffcpOptions, TheFirstImageDecidesTheLayout)
{
    Files f("layout_first");
    const std::string tiled = f.scratch.add("tool_tiffcp_layout_first_t.tif");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    Image other = img;
    other.tiled = true;
    ASSERT_NO_FATAL_FAILURE(writeImage(tiled, other));
    runTiffcpOk({f.in, tiled, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetDirectory(tif.get(), 1), 1);
    EXPECT_FALSE(TIFFIsTiled(tif.get()));
    /* Closed first: Windows does not let the tool replace an open file. */
    tif.reset();
    runTiffcpOk({tiled, f.in, f.out});
    tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetDirectory(tif.get(), 1), 1);
    EXPECT_TRUE(TIFFIsTiled(tif.get()));
}

TEST(TiffcpOptions, PlanarConfigurationAndFillOrder)
{
    Files f("planar");
    Image img;
    img.spp = 3;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    runTiffcpOk({"-p", "separate", f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag16(f.out, TIFFTAG_PLANARCONFIG),
              PLANARCONFIG_SEPARATE);
    EXPECT_TRUE(holdsImage(f.out, img));
    runTiffcpOk({"-p", "contig", f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag16(f.out, TIFFTAG_PLANARCONFIG),
              PLANARCONFIG_CONTIG);
    for (const auto &[option, order] :
         {std::pair<const char *, uint16_t>{"lsb2msb", FILLORDER_LSB2MSB},
          {"msb2lsb", FILLORDER_MSB2LSB}})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({"-f", option, f.in, f.out});
        TiffPtr tif = openTiff(f.out);
        ASSERT_NE(tif, nullptr);
        uint16_t value = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_FILLORDER, &value), 1);
        EXPECT_EQ(value, order);
        EXPECT_TRUE(holdsImage(f.out, img));
    }
    for (const auto &[option, value] :
         {std::pair<const char *, const char *>{"-p", "Contig"},
          {"-p", "con"},
          {"-f", "lsb"},
          {"-f", "MSB2LSB"}})
    {
        SCOPED_TRACE(std::string(option) + " " + value);
        EXPECT_TRUE(showsUsage(runTiffcp({option, value, f.in, f.out}), 1,
                               tifftest::Stream::Err, kUsage));
    }
}

/* -------------------------------- -m ---------------------------------- */

TEST(TiffcpOptions, MemoryLimit)
{
    Files f("limit");
    Image img;
    img.width = 1024;
    img.length = 1100;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    /* 0 disables the limit. */
    for (const char *limit : {"0", "1", "2", "0x10", " 3 "})
    {
        SCOPED_TRACE(limit);
        runTiffcpOk({"-m", limit, f.in, f.out});
    }
    /* An image buffer of more than 1 MiB. */
    EXPECT_TRUE(failsWith(runTiffcp({"-m", "1", "-t", f.in, f.out}), 1,
                          "MemoryLimitError"));
    runTiffcpOk({"-m", "2", "-t", f.in, f.out});
    runTiffcpOk({"-m", "0", "-t", f.in, f.out});
    for (const char *limit : {"", "x", "-1", "1M", "99999999999999999999"})
    {
        SCOPED_TRACE(limit);
        EXPECT_TRUE(showsUsage(runTiffcp({"-m", limit, f.in, f.out}), 1,
                               tifftest::Stream::Err, kUsage));
    }
}

/* The limit also applies to the buffers of the library. */
TEST(TiffcpOptions, MemoryLimitAppliesToTheLibrary)
{
    Files f("limit_lib");
    Image img;
    img.width = 2048;
    img.length = 1024;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    EXPECT_TRUE(
        failsWith(runTiffcp({"-m", "1", "-r", "1024", f.in, f.out}), 1,
                  "beyond the 1048576 byte limit defined in open options"));
    EXPECT_FALSE(fileExists(f.out));
}

/* -------------------------------- -h ---------------------------------- */

TEST(TiffcpOptions, HelpWinsOverLaterArguments)
{
    Files f("help");
    EXPECT_TRUE(showsUsage(runTiffcp({"-h", "-c", "bogus"}), 0,
                           tifftest::Stream::Out, kUsage));
    EXPECT_TRUE(showsUsage(runTiffcp({"-c", "bogus", "-h"}), 1,
                           tifftest::Stream::Err, kUsage));
    EXPECT_TRUE(showsUsage(runTiffcp({"-s", "-?", f.in, f.out}), 1,
                           tifftest::Stream::Err, kUsage));
    EXPECT_FALSE(fileExists(f.out));
}

} // namespace
