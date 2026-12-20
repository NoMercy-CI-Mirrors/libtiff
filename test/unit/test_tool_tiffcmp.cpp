/*
 * Black-box tests of the tiffcmp command-line tool (tools/tiffcmp.c), run
 * as a child process through tool_runner.h.
 *
 * tiffcmp's exit status is 0 when the files are the same, 1 when any
 * difference is found (in the basic geometry, in a compared tag or in the
 * image data, whether or not -l, -z or -t is given) and 2 when the files
 * cannot be compared.  A tag difference skips the data comparison unless
 * -t is given.
 *
 * Input files are written with libtiff as "tool_tiffcmp_<test>_*" in the
 * working directory and removed before and after each test.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

using tifftest::contains;
using tifftest::failsWith;
using tifftest::imagePath;
using tifftest::runTool;
using tifftest::ScratchFiles;
using tifftest::showsUsage;
using tifftest::Stream;
using tifftest::ToolResult;

namespace
{

const char *const kUsage = "usage: tiffcmp [options] file1 file2";

constexpr uint32_t kWidth = 4;
constexpr uint32_t kLength = 2;

/* One single-strip greyscale page. */
struct Page
{
    uint16_t bitsPerSample = 8;
    uint16_t sampleFormat = SAMPLEFORMAT_UINT;
    std::vector<uint8_t> data; /* kWidth * kLength samples, raw bytes */
    std::string description;   /* ImageDescription; omitted when empty */
};

/* A 64-bit unsigned page whose samples are 1, 2, ...  tiffcmp cannot
 * compare 64-bit samples. */
Page longPage()
{
    Page page;
    page.bitsPerSample = 64;
    page.data.resize(static_cast<size_t>(kWidth) * kLength * sizeof(uint64_t));
    for (uint32_t i = 0; i < kWidth * kLength; i++)
    {
        const uint64_t value = i + 1;
        std::memcpy(page.data.data() + i * sizeof(uint64_t), &value,
                    sizeof(uint64_t));
    }
    return page;
}

/* An 8-bit page whose samples are 0x10, 0x11, ... */
Page bytePage()
{
    Page page;
    for (uint32_t i = 0; i < kWidth * kLength; i++)
    {
        page.data.push_back(static_cast<uint8_t>(0x10 + i));
    }
    return page;
}

/* A 32-bit IEEE float page whose samples are 1.0, 2.0, ... */
Page floatPage()
{
    Page page;
    page.bitsPerSample = 32;
    page.sampleFormat = SAMPLEFORMAT_IEEEFP;
    page.data.resize(static_cast<size_t>(kWidth) * kLength * sizeof(float));
    for (uint32_t i = 0; i < kWidth * kLength; i++)
    {
        const float value = static_cast<float>(i + 1);
        std::memcpy(page.data.data() + i * sizeof(float), &value,
                    sizeof(float));
    }
    return page;
}

void writePages(const std::string &path, const std::vector<Page> &pages)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr) << path;
    for (const Page &page : pages)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kLength), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, page.bitsPerSample),
                  1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, page.sampleFormat),
                  1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kLength), 1);
        if (!page.description.empty())
        {
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION,
                                   page.description.c_str()),
                      1);
        }
        const tmsize_t size = static_cast<tmsize_t>(page.data.size());
        ASSERT_EQ(TIFFWriteEncodedStrip(
                      tif, 0, const_cast<uint8_t *>(page.data.data()), size),
                  size);
        ASSERT_EQ(TIFFWriteDirectory(tif), 1);
    }
    TIFFClose(tif);
}

/* The number of lines of @p text that contain @p phrase. */
size_t countLines(const std::string &text, const std::string &phrase)
{
    size_t count = 0;
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        if (text.substr(start, end - start).find(phrase) != std::string::npos)
        {
            count++;
        }
        start = end + 1;
    }
    return count;
}

/* Write two one-page files, the second with the given sample bytes
 * changed, and return their names. */
struct FilePair
{
    std::string a;
    std::string b;
};

FilePair writePair(ScratchFiles &scratch, const std::string &stem,
                   const Page &first, const Page &second)
{
    FilePair pair{scratch.add("tool_tiffcmp_" + stem + "_a.tif"),
                  scratch.add("tool_tiffcmp_" + stem + "_b.tif")};
    writePages(pair.a, {first});
    writePages(pair.b, {second});
    return pair;
}

} // namespace

/* ------------------------------ tiffcmp CLI ------------------------------ */

TEST(TiffcmpCli, NoArgumentsShowsUsageAndExitsTwo)
{
    EXPECT_TRUE(showsUsage(runTool("tiffcmp", {}), 2, Stream::Err, kUsage));
}

TEST(TiffcmpCli, HelpPrintsUsageOnStdoutAndSucceeds)
{
    const ToolResult result = runTool("tiffcmp", {"-h"});
    EXPECT_TRUE(showsUsage(result, 0, Stream::Out, kUsage));
    /* -t lists every tag difference; it does not ignore them. */
    EXPECT_TRUE(contains(result.output, "-t\t\tlist every difference in the "
                                        "directory tags"))
        << result.output;
}

TEST(TiffcmpCli, UnknownOptionShowsUsageAndExitsTwo)
{
    EXPECT_TRUE(showsUsage(runTool("tiffcmp", {"-Q", "a.tif", "b.tif"}), 2,
                           Stream::Err, kUsage));
}

TEST(TiffcmpCli, MissingOptionValueShowsUsageAndExitsTwo)
{
    EXPECT_TRUE(showsUsage(runTool("tiffcmp", {"-z"}), 2, Stream::Err, kUsage));
}

TEST(TiffcmpCli, OneOperandShowsUsageAndExitsTwo)
{
    EXPECT_TRUE(
        showsUsage(runTool("tiffcmp", {"a.tif"}), 2, Stream::Err, kUsage));
}

TEST(TiffcmpCli, MissingFirstFileExitsTwo)
{
    EXPECT_TRUE(failsWith(runTool("tiffcmp", {"tool_tiffcmp_no_such_1.tif",
                                              imagePath("rgb-3c-8b.tiff")}),
                          2, "tool_tiffcmp_no_such_1.tif"));
}

TEST(TiffcmpCli, MissingSecondFileExitsTwo)
{
    EXPECT_TRUE(failsWith(runTool("tiffcmp", {imagePath("rgb-3c-8b.tiff"),
                                              "tool_tiffcmp_no_such_2.tif"}),
                          2, "tool_tiffcmp_no_such_2.tif"));
}

TEST(TiffcmpCli, NonTiffInputExitsTwo)
{
    ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiffcmp_junk.tif");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    EXPECT_TRUE(
        failsWith(runTool("tiffcmp", {junk, imagePath("rgb-3c-8b.tiff")}), 2,
                  "Not a TIFF"));
}

/* ---------------------------- tiffcmp compare ---------------------------- */

TEST(TiffcmpCompare, IdenticalFilesExitZeroWithNoOutput)
{
    ScratchFiles scratch;
    const FilePair files =
        writePair(scratch, "identical", bytePage(), bytePage());
    const ToolResult result = runTool("tiffcmp", {files.a, files.b});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << result.output;
    EXPECT_TRUE(result.errors.empty()) << result.errors;
}

TEST(TiffcmpCompare, PixelDifferenceExitsOneAtTheFirstDifference)
{
    ScratchFiles scratch;
    Page changed = bytePage();
    changed.data[1] = 0x99; /* row 0, pixel 1 */
    changed.data[6] = 0x98; /* row 1, pixel 2 */
    const FilePair files = writePair(scratch, "pixel", bytePage(), changed);
    const ToolResult result = runTool("tiffcmp", {files.a, files.b});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "Scanline 0, pixel 1, sample 0: 11 99"))
        << result.output;
    EXPECT_EQ(countLines(result.output, "Scanline"), 1u) << result.output;
}

TEST(TiffcmpCompare, ListAllDifferencesWithLExitsOne)
{
    ScratchFiles scratch;
    Page changed = bytePage();
    changed.data[1] = 0x99;
    changed.data[6] = 0x98;
    const FilePair files = writePair(scratch, "listall", bytePage(), changed);
    const ToolResult result = runTool("tiffcmp", {"-l", files.a, files.b});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "Scanline 0, pixel 1, sample 0: 11 99"))
        << result.output;
    EXPECT_TRUE(contains(result.output, "Scanline 1, pixel 2, sample 0: 16 98"))
        << result.output;
    EXPECT_EQ(countLines(result.output, "Scanline"), 2u) << result.output;
}

TEST(TiffcmpCompare, ZLimitsReportedDifferences)
{
    ScratchFiles scratch;
    Page changed = bytePage();
    changed.data[0] = 0x90;
    changed.data[3] = 0x93;
    changed.data[5] = 0x95;
    const FilePair files = writePair(scratch, "zlimit", bytePage(), changed);

    const ToolResult two = runTool("tiffcmp", {"-z", "2", files.a, files.b});
    EXPECT_EQ(two.exitCode, 1);
    EXPECT_FALSE(two.signalled);
    EXPECT_EQ(countLines(two.output, "Scanline"), 2u) << two.output;

    /* A limit above the number of differences lists them all. */
    const ToolResult five = runTool("tiffcmp", {"-z", "5", files.a, files.b});
    EXPECT_EQ(five.exitCode, 1);
    EXPECT_FALSE(five.signalled);
    EXPECT_EQ(countLines(five.output, "Scanline"), 3u) << five.output;
}

TEST(TiffcmpCompare, TagDifferenceExitsOne)
{
    /* Without -t the image data is not compared after a tag
     * difference. */
    ScratchFiles scratch;
    Page first = bytePage();
    first.description = "first";
    Page second = bytePage();
    second.description = "second";
    second.data[1] = 0x99;
    const FilePair files = writePair(scratch, "tag", first, second);
    const ToolResult result = runTool("tiffcmp", {files.a, files.b});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "ImageDescription")) << result.output;
    EXPECT_EQ(countLines(result.output, "Scanline"), 0u) << result.output;
}

TEST(TiffcmpCompare, TOptionComparesDataPastATagDifference)
{
    ScratchFiles scratch;
    Page first = bytePage();
    first.description = "first";
    Page second = bytePage();
    second.description = "second";
    second.data[1] = 0x99;
    const FilePair files = writePair(scratch, "topt", first, second);
    const ToolResult result = runTool("tiffcmp", {"-t", files.a, files.b});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "ImageDescription")) << result.output;
    EXPECT_TRUE(contains(result.output, "Scanline 0, pixel 1, sample 0: 11 99"))
        << result.output;
}

TEST(TiffcmpCompare, SamplesPerPixelMismatchExitsOne)
{
    const ToolResult result =
        runTool("tiffcmp", {imagePath("rgb-3c-8b.tiff"),
                            imagePath("minisblack-1c-8b.tiff")});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "SamplesPerPixel: 3 1"))
        << result.output;
}

TEST(TiffcmpCompare, ExtraDirectoryExitsOne)
{
    ScratchFiles scratch;
    const std::string one = scratch.add("tool_tiffcmp_extra_one.tif");
    const std::string two = scratch.add("tool_tiffcmp_extra_two.tif");
    writePages(one, {bytePage()});
    writePages(two, {bytePage(), bytePage()});
    const ToolResult result = runTool("tiffcmp", {one, two});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "No more directories for " + one))
        << result.output;
}

TEST(TiffcmpCompare, FloatComparisonReportsDifferingSamples)
{
    ScratchFiles scratch;
    Page changed = floatPage();
    const float different = 100.0f;
    std::memcpy(changed.data.data() + 2 * sizeof(float), &different,
                sizeof(float)); /* row 0, pixel 2 */
    const FilePair files = writePair(scratch, "float", floatPage(), changed);
    const ToolResult result = runTool("tiffcmp", {"-l", files.a, files.b});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.output, "Scanline 0, pixel 2, sample 0: 3 100"))
        << result.output;
    EXPECT_EQ(countLines(result.output, "Scanline"), 1u) << result.output;
}

TEST(TiffcmpCompare, IdenticalFloatFilesExitZero)
{
    ScratchFiles scratch;
    const FilePair files =
        writePair(scratch, "floatsame", floatPage(), floatPage());
    const ToolResult result = runTool("tiffcmp", {files.a, files.b});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << result.output;
}

TEST(TiffcmpCompare, UnsupportedBitDepthExitsTwo)
{
    ScratchFiles scratch;
    Page changed = longPage();
    changed.data[0] = 0x7f;
    const FilePair files = writePair(scratch, "long", longPage(), changed);
    for (const bool listAll : {false, true})
    {
        std::vector<std::string> args;
        if (listAll)
        {
            args.emplace_back("-l");
        }
        args.push_back(files.a);
        args.push_back(files.b);
        const ToolResult result = runTool("tiffcmp", args);
        EXPECT_EQ(result.exitCode, 2) << "-l: " << listAll;
        EXPECT_FALSE(result.signalled);
        EXPECT_TRUE(contains(result.errors, "Bit depth 64 is not supported"))
            << result.errors;
    }
}

/* A numeric option argument that is not a number, has trailing
 * characters, or does not fit its type, is rejected rather than taken as
 * a different value. */
TEST(TiffcmpCli, InvalidNumbersShowUsageAndFail)
{
    const std::vector<std::vector<std::string>> cases = {{"-z", "abc"},
                                                         {"-z", "99999999999"}};
    for (const auto &args : cases)
    {
        std::vector<std::string> argv = args;
        argv.emplace_back("in.tif");
        argv.emplace_back("out.tif");
        EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcmp", argv), 2,
                                         tifftest::Stream::Err, kUsage))
            << args[0] << " " << args[1];
    }
}

/* ------------------------- tiffcmp scanline layout ------------------------ */

namespace
{

/* Write one YCbCr page with the given YCbCrSubsampling as contiguous 8-bit
 * samples, every one of them equal to fill. */
void writeYcbcrPage(const std::string &path, uint16_t hsub, uint16_t vsub,
                    uint8_t fill = 0x40)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr) << path;
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kLength), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, hsub, vsub), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_YCBCRPOSITIONING, YCBCRPOSITION_CENTERED), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kLength), 1);
    std::vector<uint8_t> row(static_cast<size_t>(TIFFScanlineSize(tif)), fill);
    for (uint32_t y = 0; y < kLength; y++)
    {
        ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1);
    }
    TIFFClose(tif);
}

} // namespace

/* Contiguous files with the same layout compare as before. */
TEST(TiffcmpScanlineLayout, SameSubsamplingComparesNormally)
{
    ScratchFiles scratch;
    const std::string a = scratch.add("tool_tiffcmp_ycbcr_same_a.tif");
    const std::string b = scratch.add("tool_tiffcmp_ycbcr_same_b.tif");
    writeYcbcrPage(a, 2, 2);
    writeYcbcrPage(b, 2, 2);
    const ToolResult result = runTool("tiffcmp", {a, b});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << result.output;
    EXPECT_TRUE(result.errors.empty()) << result.errors;
}

/* Contiguous files whose subsampling differs can have different scanline
 * sizes.  Comparing a scanline of one against a buffer sized for the other
 * would read past that buffer, so tiffcmp refuses the comparison with an
 * error, with or without -l. */
TEST(TiffcmpScanlineLayout, DifferentSubsamplingIsRefused)
{
    ScratchFiles scratch;
    const std::string a = scratch.add("tool_tiffcmp_ycbcr_diff_a.tif");
    const std::string b = scratch.add("tool_tiffcmp_ycbcr_diff_b.tif");
    writeYcbcrPage(a, 1, 1);
    writeYcbcrPage(b, 2, 2);
    EXPECT_TRUE(
        failsWith(runTool("tiffcmp", {a, b}), 2,
                  "Inconsistent scanline size for files with the same planar "
                  "configuration"));
    EXPECT_TRUE(
        failsWith(runTool("tiffcmp", {"-l", a, b}), 2,
                  "Inconsistent scanline size for files with the same planar "
                  "configuration"));
}

/* Files with the same subsampling but different samples. Their packed
 * scanlines hold fewer bytes than the samples, so the samples are not compared.
 * Each such scanline is reported as different, with exit status 1 as for any
 * other difference, and nothing is read past it. */
TEST(TiffcmpScanlineLayout, SameSubsamplingDifferentDataIsReported)
{
    ScratchFiles scratch;
    const std::string a = scratch.add("tool_tiffcmp_ycbcr_data_a.tif");
    const std::string b = scratch.add("tool_tiffcmp_ycbcr_data_b.tif");
    writeYcbcrPage(a, 2, 2, 0x40);
    writeYcbcrPage(b, 2, 2, 0x41);
    const ToolResult plain = runTool("tiffcmp", {a, b});
    EXPECT_EQ(plain.exitCode, 1) << plain.errors;
    EXPECT_FALSE(plain.signalled);
    EXPECT_TRUE(plain.errors.empty()) << plain.errors;
    EXPECT_NE(plain.output.find("Scanline 0: differs"), std::string::npos)
        << plain.output;
    const ToolResult all = runTool("tiffcmp", {"-l", a, b});
    EXPECT_EQ(all.exitCode, 1) << all.errors;
    EXPECT_FALSE(all.signalled);
    EXPECT_TRUE(all.errors.empty()) << all.errors;
    EXPECT_NE(all.output.find("Scanline 1: differs"), std::string::npos)
        << all.output;
}
