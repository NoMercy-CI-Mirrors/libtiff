/*
 * What raw2tiff (tools/raw2tiff/) refuses, and what it does when a read
 * fails: the messages, the exit status and whether an output is left.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <sys/types.h>
#endif

#include "tiffio.h"
#include "tool_raw2tiff.h"
#include "tool_sanitizers.h"

namespace
{

using namespace raw2tifftool;

const char *const kTooSmall = "Input file too small.\n";

/* The run failed with exactly @p errors and left an existing output
 * alone. */
void expectRefused(const Files &files, const std::vector<std::string> &options,
                   const std::string &errors, int status = 1)
{
    ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept"));
    EXPECT_TRUE(tifftest::ranExactly(files.run(options), status, "", errors));
    EXPECT_EQ(readFile(files.out), "kept");
}

/* -b 0 is the only refusal which returns -1 from main().
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffRefused, NoBandsExitsWithStatusMinusOne)
{
    const Files files;
    files.write(counting(64));
#ifdef _WIN32
    constexpr int status = -1;
#else
    constexpr int status = 255;
#endif
    expectRefused(files, {"-b", "0", "-w", "4", "-l", "4"},
                  "The number of bands is illegal.\n", status);
}

TEST(Raw2TiffRefused, AHeaderPastTheEnd)
{
    const Files files;
    files.write(counting(64));
    for (const char *size : {"65", "2147483647"})
    {
        expectRefused(files, {"-H", size, "-w", "1", "-l", "1"},
                      "Too large header size specified.\n");
    }
    /* A header of the whole file leaves nothing. */
    expectRefused(files, {"-H", "64", "-w", "1", "-l", "1"}, kTooSmall);
}

struct SizeCase
{
    const char *name;
    std::vector<std::string> options;
    std::vector<uint32_t> shape;
    Bytes rows; /* what 24 bytes of counting() give */
};

class Raw2TiffTooSmall : public testing::TestWithParam<SizeCase>
{
};

/* Both dimensions: the file must hold them, the bands, the samples and the
 * header, to the byte. */
TEST_P(Raw2TiffTooSmall, OneByteShortIsRefused)
{
    const Files files;
    files.write(counting(23));
    expectRefused(files, GetParam().options, kTooSmall);
    files.write(counting(24));
    std::filesystem::remove(files.out);
    EXPECT_TRUE(quiet(files.run(plain(GetParam().options))));
    EXPECT_EQ(shape(files.out), GetParam().shape);
    EXPECT_EQ(rows(files.out), GetParam().rows);
}

INSTANTIATE_TEST_SUITE_P(
    Shapes, Raw2TiffTooSmall,
    testing::Values(
        SizeCase{"Bytes", {"-w", "6", "-l", "4"}, {6, 4, 1}, counting(24)},
        SizeCase{"Shorts",
                 {"-w", "3", "-l", "4", "-d", "short"},
                 {3, 4, 1},
                 counting(24)},
        SizeCase{"Bands",
                 {"-w", "2", "-l", "4", "-b", "3"},
                 {2, 4, 3},
                 counting(24)},
        SizeCase{"Header",
                 {"-H", "4", "-w", "5", "-l", "4"},
                 {5, 4, 1},
                 counting(20, 5)},
        SizeCase{"BandInterleaved",
                 {"-w", "2", "-l", "4", "-b", "3", "-i", "band"},
                 {2, 4, 3},
                 {1, 9,  17, 2, 10, 18, 3, 11, 19, 4, 12, 20,
                  5, 13, 21, 6, 14, 22, 7, 15, 23, 8, 16, 24}}),
    [](const testing::TestParamInfo<SizeCase> &info)
    { return info.param.name; });

TEST(Raw2TiffRefused, SizesBeyondTheFile)
{
    const Files files;
    files.write(counting(64));
    expectRefused(files, {"-w", "4294967295", "-l", "1"}, kTooSmall);
    expectRefused(files, {"-w", "1", "-l", "4294967295"}, kTooSmall);
    expectRefused(files, {"-w", "4294967295", "-l", "4294967295"}, kTooSmall);
    expectRefused(files, {"-b", "4294967295", "-w", "1", "-l", "1"}, kTooSmall);
}

/* The product of the dimensions, the bands and the samples does not fit in
 * 64 bits. */
TEST(Raw2TiffRefused, ASizeOfMoreThan64BitsIsReported)
{
    const Files files;
    files.write(counting(64));
    expectRefused(files, {"-w", "4294967295", "-l", "4294967295", "-b", "2"},
                  std::string("input image size: Integer overflow in input "
                              "image size.\n") +
                      kTooSmall);
}

/* A number of bands which leaves fewer samples than the smallest image. */
TEST(Raw2TiffRefused, ManyBandsLeaveNoSamples)
{
    const Files files;
    files.write(counting(64));
    expectRefused(files, {"-b", "4294967295"},
                  "Image width and height are not specified.\n"
                  "Too small image size.\n");
}

TEST(Raw2TiffRefused, AMissingInput)
{
    const Files files;
    const ToolResult result = files.run({"-w", "1", "-l", "1"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, files.in + ": Cannot open input file."))
        << result.errors;
    EXPECT_FALSE(fileExists(files.out));
}

#ifndef _WIN32
TEST(Raw2TiffRefused, AnInputWithoutReadPermission)
{
    const Files files;
    files.write(counting(4));
    ASSERT_EQ(::chmod(files.in.c_str(), 0), 0);
    if (tifftest::canBeRead(files.in))
    {
        GTEST_SKIP() << "the file can still be read";
    }
    const ToolResult result = files.run({"-w", "2", "-l", "2"});
    ASSERT_EQ(::chmod(files.in.c_str(), 0600), 0);
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, files.in + ": Cannot open input file."))
        << result.errors;
    EXPECT_FALSE(fileExists(files.out));
}

/* A directory, as an input which opens and cannot be read.  It holds files so
 * that its size is at least the 40 samples of the smallest image the size guess
 * accepts, also on filesystems whose directory size grows with the entries. */
class UnreadableInput
{
  public:
    explicit UnreadableInput(const std::string &path) : path_(path)
    {
        std::error_code ec;
        std::filesystem::create_directory(path_, ec);
        for (size_t i = 0; i < files_.size(); i++)
        {
            files_[i] = path_ / ("file" + std::to_string(i));
            (void)tifftest::writeTextFile(files_[i].string(), "x");
        }
    }
    UnreadableInput(const UnreadableInput &) = delete;
    UnreadableInput &operator=(const UnreadableInput &) = delete;
    ~UnreadableInput()
    {
        std::error_code ec;
        for (const std::filesystem::path &file : files_)
        {
            std::filesystem::remove(file, ec);
        }
        std::filesystem::remove(path_, ec);
    }

  private:
    const std::filesystem::path path_;
    std::array<std::filesystem::path, 40> files_;
};

/* A read error is reported for the row and the run goes on: it writes a row
 * buffer which was never filled, and succeeds.  Only MemorySanitizer is
 * expected to report that write; the test is skipped under every sanitizer
 * which tool_sanitizers.h knows, deliberately, as that header does not tell
 * them apart.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffRefused, AReadErrorIsReportedAndTheRunSucceeds)
{
    if (tifftest::kSanitizerAllocator)
    {
        GTEST_SKIP() << "the tool writes an unfilled buffer, which "
                        "MemorySanitizer reports";
    }
    Files files;
    const std::string directory = files.other("input");
    const UnreadableInput input(directory);
    const off_t size = tifftest::directorySize(directory);
    if (size < 2)
    {
        GTEST_SKIP() << "the size of the directory is " << size
                     << ", less than the 2 bytes asked for";
    }
    for (const char *interleaving : {"pixel", "band"})
    {
        const ToolResult result =
            runTool("raw2tiff", {"-c", "none", "-w", "1", "-l", "1", "-b", "2",
                                 "-i", interleaving, directory, files.out});
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_TRUE(
            contains(result.errors, directory + ": scanline 0: Read error.\n"))
            << result.errors;
        EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{1, 1, 2}))
            << interleaving;
    }
}

/* The guess reads the middle rows and fails for good, once for each width it
 * tries.  It reads only if the size of the directory has a divisor among the
 * widths it tries, as the composite sizes of the usual filesystems do. */
TEST(Raw2TiffRefused, AReadErrorInTheGuessFails)
{
    Files files;
    const std::string directory = files.other("input");
    const UnreadableInput input(directory);
    const off_t size = tifftest::directorySize(directory);
    if (size == 0)
    {
        GTEST_SKIP() << "the size of the directory is " << size;
    }
    const ToolResult result = runTool("raw2tiff", {directory, files.out});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, "read error.\n")) << result.errors;
    EXPECT_FALSE(contains(result.errors, "guessed")) << result.errors;
    EXPECT_FALSE(fileExists(files.out));
}
#endif /* !_WIN32 */

TEST(Raw2TiffRefused, AnOutputWhichIsADirectory)
{
    const Files files;
    files.write(counting(4));
    std::error_code ec;
    ASSERT_TRUE(std::filesystem::create_directory(files.out, ec));
    const ToolResult result = files.run({"-w", "2", "-l", "2"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(
        contains(result.errors, files.out + ": Cannot open file for output."))
        << result.errors;
    EXPECT_TRUE(std::filesystem::is_directory(files.out, ec));
}

#ifndef _WIN32
/* A file of @p size bytes which takes no space: false where the filesystem
 * or the build cannot do that.  A few MiB are tried first, so that a
 * filesystem without sparse files is not asked for the whole size. */
bool makeSparse(const std::string &path, uint64_t size)
{
    if (sizeof(off_t) < 8 || !tifftest::writeTextFile(path, ""))
    {
        return false;
    }
    const uint64_t probe = uint64_t{8} << 20;
    for (const uint64_t wanted : {probe, size})
    {
        std::error_code ec;
        std::filesystem::resize_file(path, wanted, ec);
        struct stat status = {};
        if (ec || ::stat(path.c_str(), &status) != 0 ||
            static_cast<uint64_t>(status.st_blocks) * 512 >= wanted / 2)
        {
            return false;
        }
    }
    return true;
}

/* More samples than 32 bits count, when a dimension is missing. */
TEST(Raw2TiffSparse, MoreSamplesThanUint32IsRefused)
{
    const Files files;
    if (!makeSparse(files.in, (uint64_t{1} << 32) + 16))
    {
        GTEST_SKIP() << "no sparse file of 4 GiB";
    }
    const std::string tooLarge = "Too large image size calculated.\n";
    expectRefused(files, {}, tooLarge);
    expectRefused(files, {"-w", "1"}, tooLarge);
    expectRefused(files, {"-l", "1"}, tooLarge);
    expectRefused(files, {"-w", "65536", "-l", "65536"}, tooLarge);
}

/* An image and header of 2^32 bytes, the first size refused: the image must
 * not exceed UINT_MAX bytes. */
TEST(Raw2TiffSparse, AnImageOfMoreThanUintMaxBytesIsRefused)
{
    const Files files;
    if (!makeSparse(files.in, (uint64_t{1} << 32) + 16))
    {
        GTEST_SKIP() << "no sparse file of 4 GiB";
    }
    const std::string tooLarge = "Too large image size specified.\n";
    expectRefused(files, {"-w", "65536", "-l", "32768", "-b", "2"}, tooLarge);
    expectRefused(files, {"-H", "1", "-w", "65536", "-l", "32768", "-b", "2"},
                  tooLarge);
}

/* The largest -H: the sample after it is copied. */
TEST(Raw2TiffSparse, TheLargestHeaderIsSkipped)
{
    const Files files;
    if (!makeSparse(files.in, uint64_t{1} << 31))
    {
        GTEST_SKIP() << "no sparse file of 2 GiB";
    }
    std::fstream sample(files.in,
                        std::ios::in | std::ios::out | std::ios::binary);
    sample.seekp(0x7FFFFFFF);
    sample.put('\x5A');
    sample.close();
    ASSERT_FALSE(sample.fail());
    EXPECT_TRUE(
        quiet(files.run(plain({"-H", "2147483647", "-w", "1", "-l", "1"}))));
    EXPECT_EQ(rows(files.out), (Bytes{0x5A}));
}
#endif /* !_WIN32 */

} // namespace
