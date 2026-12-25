/*
 * Black-box tests of tiffset: -u, -sf with its memory limit, and the
 * curves of TransferFunction and ColorMap.  See tool_tiffset.h.
 */

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#include "tool_tiffset.h"

namespace
{

using namespace tiffsettool;

/* The limit which -m 1 sets, and the two lines which report it. */
constexpr size_t kMiB = size_t{1} << 20;

std::string overLimit(size_t bytes)
{
    return "MemoryLimitError: allocation of " + std::to_string(bytes) +
           " bytes is forbidden. Limit is " + std::to_string(kMiB) +
           ".\n                  use -m option to change limit.\n"
           "Memory allocation error\n";
}

/* -s @p tag and @p count values, the i'th of them i modulo 65536. */
std::vector<std::string> curveArgs(const char *tag, size_t count)
{
    std::vector<std::string> args(3 + count);
    args[0] = "-s";
    args[1] = tag;
    args[2] = std::to_string(count);
    for (size_t i = 0; i < count; i++)
    {
        args[3 + i] = std::to_string(i % 65536);
    }
    return args;
}

/* The three curves of @p tag, one after the other, each of 2**bps values;
 * of a tag with one curve, that curve. */
std::vector<uint16_t> curves(const std::string &path, uint32_t tag,
                             uint16_t bps, int number)
{
    const TiffPtr tif = openRead(path);
    const uint16_t *curve[3] = {nullptr, nullptr, nullptr};
    if (tif == nullptr ||
        TIFFGetField(tif.get(), tag, &curve[0], &curve[1], &curve[2]) != 1)
    {
        return std::vector<uint16_t>();
    }
    const size_t n = size_t{1} << bps;
    std::vector<uint16_t> values(n * static_cast<size_t>(number));
    for (size_t i = 0; i < values.size(); i++)
    {
        values[i] = curve[i / n][i % n];
    }
    return values;
}

std::vector<uint16_t> counting(size_t count)
{
    std::vector<uint16_t> values(count);
    for (size_t i = 0; i < count; i++)
    {
        values[i] = static_cast<uint16_t>(i % 65536);
    }
    return values;
}

} // namespace

/* ----------------------------------- -u ---------------------------------- */

TEST(TiffsetUnset, ByNameAndByNumber)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    for (const char *tag : {"ImageDescription", "270"})
    {
        ASSERT_TRUE(ran(runOn({"-s", "270", "x"}, path), 0)) << tag;
        EXPECT_TRUE(ran(runOn({"-u", tag}, path), 0)) << tag;
        EXPECT_EQ(description(path), "<none>") << tag;
    }
}

/* A tag which is not set, and a pseudo-tag, are accepted. */
TEST(TiffsetUnset, TagWhichIsNotSet)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-s", "270", "kept"}, path), 0));
    EXPECT_TRUE(ran(runOn({"-u", "Artist"}, path), 0));
    EXPECT_TRUE(ran(runOn({"-u", "PerSample"}, path), 0));
    EXPECT_EQ(description(path), "kept");
    EXPECT_EQ(ascii(path, TIFFTAG_ARTIST), "<none>");
}

/* A tag which the image cannot do without is removed all the same, and
 * the file no longer opens.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffsetUnset, RequiredTag)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-u", "ImageWidth"}, path), 0));
    EXPECT_EQ(description(path), "<cannot open>");
}

/* ----------------------------------- -sf --------------------------------- */

TEST(TiffsetFromFile, TextOfSeveralLines)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string text = files.text("text.txt", "one\ntwo\n");
    EXPECT_TRUE(ran(runOn({"-sf", "ImageDescription", text}, path), 0));
    EXPECT_EQ(description(path), "one\ntwo\n");
}

TEST(TiffsetFromFile, EmptyAndBinaryFiles)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string binary =
        files.text("binary", std::string("ab\0cd\xff", 6));
    /* The value ends at the first NUL. */
    EXPECT_TRUE(ran(runOn({"-sf", "270", binary}, path), 0));
    EXPECT_EQ(description(path), "ab");
    const std::string empty = files.text("empty", "");
    EXPECT_TRUE(ran(runOn({"-sf", "270", empty}, path), 0));
    EXPECT_EQ(description(path), "");
}

/* For a tag with a count, the file's bytes are the value, with no NUL
 * added, where -s counts one. */
TEST(TiffsetFromFile, CountedAsciiTag)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_ASCII);
    const std::string text = files.text("text", "hi\n");
    EXPECT_TRUE(ran(runOn({"-sf", std::to_string(tag), text}, path), 0));
    uint64_t count = 0;
    EXPECT_EQ(storedBytes(path, tag, count), "hi\n");
    EXPECT_EQ(count, 3U);
}

/* The length of a tag with a count is cut to 16 bits, and the rest of the
 * file is lost without a word; -s refuses such a value.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffsetFromFile, CountedAsciiTagLongerThan16BitsIsTruncated)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_ASCII);
    const std::string text = files.text("text", std::string(65540, 'a'));
    EXPECT_TRUE(ran(runOn({"-sf", std::to_string(tag), text}, path), 0));
    uint64_t count = 0;
    EXPECT_EQ(storedBytes(path, tag, count), "aaaa");
    EXPECT_EQ(count, 4U);
}

TEST(TiffsetFromFile, InkNames)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string good = files.text("good", std::string("cyan\0", 5));
    EXPECT_TRUE(ran(runOn({"-sf", "InkNames", good}, path), 0));
    EXPECT_EQ(ascii(path, TIFFTAG_INKNAMES), "cyan");
    /* InkNames must end in a NUL, which -sf does not add. */
    const std::string before = readFile(path);
    const std::string bad = files.text("bad", "cyan");
    EXPECT_TRUE(endsWith(runOn({"-sf", "InkNames", bad}, path), 1,
                         "Failed to set InkNames from file " + bad + "\n"));
    EXPECT_EQ(readFile(path), before);
}

TEST(TiffsetFromFile, UnreadableFile)
{
#ifdef _WIN32
    GTEST_SKIP() << "the text of the diagnostic differs on Windows";
#else
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    const std::string missing = files.name("none.txt");
    EXPECT_TRUE(ran(runOn({"-sf", "270", missing}, path), 1,
                    missing + ": " + std::strerror(ENOENT) + "\n"));
    EXPECT_EQ(readFile(path), before);
#endif
}

TEST(TiffsetFromFile, TagWhichCannotBeSetFromAFile)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    const std::string text = files.text("text", "8");
    EXPECT_TRUE(ran(runOn({"-sf", "ImageWidth", text}, path), 1,
                    "Only ASCII tags can be set from file. ImageWidth is not "
                    "ASCII tag.\n"));
    /* Bytes are not ASCII either. */
    EXPECT_TRUE(ran(runOn({"-sf", "XMLPacket", text}, path), 1,
                    "Only ASCII tags can be set from file. XMLPacket is not "
                    "ASCII tag.\n"));
    EXPECT_TRUE(ran(runOn({"-sf", "NoSuchTag", text}, path), 1,
                    "Field name \"NoSuchTag\" is not recognised.\n"));
    EXPECT_EQ(readFile(path), before);
}

/* A pipe has no size; the message says that it is too large. */
TEST(TiffsetFromFile, PipeIsRefused)
{
#ifdef _WIN32
    GTEST_SKIP() << "there are no FIFOs";
#else
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    const std::string fifo = files.name("fifo");
    ASSERT_TRUE(tifftest::makeFifo(fifo));
    /* A writer must be open, or the tool waits for one. */
    const int writer = open(fifo.c_str(), O_RDWR);
    ASSERT_GE(writer, 0);
    const tifftest::ToolResult result = runOn({"-sf", "270", fifo}, path);
    close(writer);
    /* TODO(maintainer): cite the issue number once filed. */
    EXPECT_TRUE(ran(result, 1,
                    "Contents of " + fifo +
                        " is too large to store in an ASCII tag.\n"));
    EXPECT_EQ(readFile(path), before);
#endif
}

/* One byte more than the file is allocated, so that a file of 1 MiB is
 * over a limit of 1 MiB. */
TEST(TiffsetMemoryLimit, FileFromTheLimit)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string under = files.text("under", std::string(kMiB - 1, 'u'));
    const std::string over = files.text("over", std::string(kMiB, 'o'));
    EXPECT_TRUE(ran(runOn({"-m", "1", "-sf", "270", under}, path), 0));
    EXPECT_EQ(description(path), std::string(kMiB - 1, 'u'));
    const std::string before = readFile(path);
    EXPECT_TRUE(ran(runOn({"-m", "1", "-sf", "270", over}, path), 1,
                    overLimit(kMiB + 1)));
    EXPECT_EQ(readFile(path), before);
}

/* 0 removes the limit, the last -m holds, and it holds only for what
 * follows it, although the usage text says that it must come first. */
TEST(TiffsetMemoryLimit, PlaceAndRepeat)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string over = files.text("over", std::string(kMiB, 'o'));
    EXPECT_TRUE(
        ran(runOn({"-m", "1", "-m", "0", "-sf", "270", over}, path), 0));
    EXPECT_EQ(description(path), std::string(kMiB, 'o'));
    /* The argument after "-sf tag file" is skipped. */
    EXPECT_TRUE(
        ran(runOn({"-sf", "270", over, "skipped", "-m", "1"}, path), 0));
    EXPECT_TRUE(
        ran(runOn({"-s", "315", "me", "-m", "1", "-sf", "270", over}, path), 1,
            overLimit(kMiB + 1)));
}

/* -------------------------------- curves --------------------------------- */

TEST(TiffsetCurves, OneBitImage)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 1, 1));
    EXPECT_TRUE(ran(runOn(curveArgs("TransferFunction", 2), path), 0));
    EXPECT_EQ(curves(path, TIFFTAG_TRANSFERFUNCTION, 1, 1), counting(2));
    EXPECT_TRUE(ran(runOn(curveArgs("ColorMap", 6), path), 0));
    EXPECT_EQ(curves(path, TIFFTAG_COLORMAP, 1, 3), counting(6));
}

TEST(TiffsetCurves, RefusedCounts)
{
    Files files;
    const std::string gray = files.name("gray.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(gray));
    const std::string rgb = files.name("rgb.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(rgb, 1, 8, 3, PHOTOMETRIC_RGB));
    const std::string beforeGray = readFile(gray);
    const std::string beforeRgb = readFile(rgb);
    for (const char *count : {"0", "255", "257", "768", "196608"})
    {
        EXPECT_TRUE(ran(runOn({"-s", "TransferFunction", count, "0"}, gray), 1,
                        std::string("Expected 256 values for TransferFunction "
                                    "tag, got ") +
                            count + "\n"))
            << count;
    }
    EXPECT_TRUE(ran(runOn({"-s", "TransferFunction", "-1", "0"}, gray), 1,
                    "Invalid count -1 for TransferFunction tag\n"));
    EXPECT_TRUE(ran(runOn({"-s", "TransferFunction", "512", "0"}, rgb), 1,
                    "Expected 768 or 256 values for TransferFunction tag, got "
                    "512\n"));
    EXPECT_TRUE(ran(runOn({"-s", "ColorMap", "256", "0"}, gray), 1,
                    "Expected 768 values for ColorMap tag, got 256\n"));
    EXPECT_EQ(readFile(gray), beforeGray);
    EXPECT_EQ(readFile(rgb), beforeRgb);
}

/* All 65536 values of a curve of 16-bit samples. */
TEST(TiffsetCurves, SixteenBitImage)
{
#ifdef _WIN32
    GTEST_SKIP() << "the arguments exceed the Windows command line limit";
#else
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 1, 16));
    const std::vector<std::string> args = curveArgs("TransferFunction", 65536);
    /* The strings and their pointers, with 64 KiB to spare for the
     * environment and the program and file names. */
    size_t needed = size_t{64} * 1024;
    for (const std::string &arg : args)
    {
        needed += arg.size() + 1 + sizeof(char *);
    }
    const long limit = sysconf(_SC_ARG_MAX);
    if (limit >= 0 && static_cast<size_t>(limit) < needed)
    {
        GTEST_SKIP() << "the arguments need " << needed << " bytes; ARG_MAX is "
                     << limit;
    }
    EXPECT_TRUE(ran(runOn(args, path), 0));
    EXPECT_EQ(curves(path, TIFFTAG_TRANSFERFUNCTION, 16, 1), counting(65536));
#endif
}
