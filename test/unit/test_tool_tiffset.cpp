/*
 * Black-box tests of the tiffset command-line tool (tools/tiffset.c), run
 * as a child process through tool_runner.h.
 *
 * tiffset modifies its file in place, so every test works on a scratch
 * copy of a distributed image, made by the TiffSet fixture; nothing in
 * test/images is ever passed to the tool as the file to modify.
 *
 * tiffset parses its own command line rather than using getopt, and
 * opens the last argument for update before it processes the options in
 * order.  Every error exits 1 without writing any of the changes.
 */

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <system_error>

#include <gtest/gtest.h>
#include <vector>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

using tifftest::failsWith;
using tifftest::imagePath;
using tifftest::runTool;
using tifftest::ScratchFiles;
using tifftest::showsUsage;
using tifftest::Stream;
using tifftest::ToolResult;

namespace
{

const char *const kUsage = "usage: tiffset [options] filename";
const char *const kSource = "minisblack-1c-8b.tiff";

std::string readFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/* The ImageDescription of directory @p dir, or "<none>". */
std::string description(const std::string &path, tdir_t dir = 0)
{
    std::string value = "<none>";
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return "<cannot open>";
    }
    const char *text = nullptr;
    if (TIFFSetDirectory(tif, dir) &&
        TIFFGetField(tif, TIFFTAG_IMAGEDESCRIPTION, &text) && text != nullptr)
    {
        value = text;
    }
    TIFFClose(tif);
    return value;
}

/* The uint16_t value of @p tag in the first directory, or -1. */
int shortField(const std::string &path, ttag_t tag)
{
    int value = -1;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return value;
    }
    uint16_t v = 0;
    if (TIFFGetField(tif, tag, &v) == 1)
    {
        value = v;
    }
    TIFFClose(tif);
    return value;
}

/* The double value of @p tag in the first directory, or NaN. */
double doubleField(const std::string &path, ttag_t tag)
{
    double value = std::numeric_limits<double>::quiet_NaN();
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return value;
    }
    double v = 0.0;
    if (TIFFGetField(tif, tag, &v) == 1)
    {
        value = v;
    }
    TIFFClose(tif);
    return value;
}

/* The bytes of a TIFF_VARIABLE2 field with a 32-bit count, or "<none>". */
std::string bytesField32(const std::string &path, ttag_t tag)
{
    std::string value = "<none>";
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return "<cannot open>";
    }
    uint32_t count = 0;
    const uint8_t *data = nullptr;
    if (TIFFGetField(tif, tag, &count, &data) == 1 && data != nullptr)
    {
        value.assign(reinterpret_cast<const char *>(data), count);
    }
    TIFFClose(tif);
    return value;
}

/* The bytes of AsShotICCProfile (50831), or "<none>". */
std::string asShotProfile(const std::string &path)
{
    std::string value = "<none>";
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return "<cannot open>";
    }
    uint16_t count = 0;
    const uint8_t *data = nullptr;
    if (TIFFGetField(tif, TIFFTAG_ASSHOTICCPROFILE, &count, &data) == 1 &&
        data != nullptr)
    {
        value.assign(reinterpret_cast<const char *>(data), count);
    }
    TIFFClose(tif);
    return value;
}

/* Curve @p index (0 to 2) of the TransferFunction or ColorMap @p tag in the
 * first directory, with 2**BitsPerSample values, or empty if it is not set. */
std::vector<uint16_t> curve(const std::string &path, ttag_t tag, int index)
{
    std::vector<uint16_t> values;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return values;
    }
    uint16_t bps = 0;
    const uint16_t *curves[3] = {nullptr, nullptr, nullptr};
    if (TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps) == 1 &&
        bps <= 16 &&
        TIFFGetField(tif, tag, &curves[0], &curves[1], &curves[2]) == 1 &&
        curves[index] != nullptr)
    {
        values.assign(curves[index], curves[index] + (size_t{1} << bps));
    }
    TIFFClose(tif);
    return values;
}

/* The values i * @p step (modulo 65536) for i in [@p first, @p last). */
std::vector<uint16_t> ramp(unsigned first, unsigned last, unsigned step)
{
    std::vector<uint16_t> values;
    for (unsigned i = first; i < last; i++)
    {
        values.push_back(static_cast<uint16_t>(i * step % 65536U));
    }
    return values;
}

/* The arguments that set @p tag to @p count values ramp(0, count, step),
 * without the file name. */
std::vector<std::string> curveArgs(const char *tag, unsigned count,
                                   unsigned step)
{
    std::vector<std::string> args = {"-s", tag, std::to_string(count)};
    for (const uint16_t value : ramp(0, count, step))
    {
        args.push_back(std::to_string(value));
    }
    return args;
}

/* Run tiffset with @p args followed by the file @p path. */
ToolResult runOnFile(std::vector<std::string> args, const std::string &path)
{
    args.push_back(path);
    return runTool("tiffset", args);
}

class TiffSet : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        copy_ = copyImage(kSource);
        ASSERT_FALSE(HasFailure());
    }

    /* A scratch copy of the distributed image @p source, for tiffset to
     * modify. */
    std::string copyImage(const char *source)
    {
        const std::string name =
            ::testing::UnitTest::GetInstance()->current_test_info()->name();
        const std::string path =
            scratch_.add("tool_tiffset_" + name + "_" + source);
        std::error_code ec;
        EXPECT_TRUE(std::filesystem::copy_file(imagePath(source), path, ec))
            << ec.message();
        /* copy_file() keeps the source's permissions, and the distributed
         * images are read-only in some trees (make distcheck), but tiffset
         * opens the file for update. */
        std::filesystem::permissions(path,
                                     std::filesystem::perms::owner_read |
                                         std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::add, ec);
        EXPECT_FALSE(ec) << ec.message();
        return path;
    }

    ScratchFiles scratch_;
    std::string copy_;
};

} // namespace

/* ------------------------------ tiffset CLI ------------------------------ */

TEST_F(TiffSet, NoArgumentsShowsUsageAndFails)
{
    EXPECT_TRUE(showsUsage(runTool("tiffset", {}), 1, Stream::Err, kUsage));
}

TEST_F(TiffSet, HelpBeforeFilePrintsUsageOnStdoutAndSucceeds)
{
    EXPECT_TRUE(
        showsUsage(runTool("tiffset", {"-h", copy_}), 0, Stream::Out, kUsage));
    EXPECT_TRUE(showsUsage(runTool("tiffset", {"--help", copy_}), 0,
                           Stream::Out, kUsage));
}

TEST_F(TiffSet, HelpAloneShowsUsage)
{
    EXPECT_TRUE(showsUsage(runTool("tiffset", {"-h"}), 0, Stream::Out, kUsage));
    EXPECT_TRUE(
        showsUsage(runTool("tiffset", {"--help"}), 0, Stream::Out, kUsage));
}

TEST_F(TiffSet, UnknownOptionAloneShowsUsage)
{
    EXPECT_TRUE(showsUsage(runTool("tiffset", {"-Q"}), 1, Stream::Err, kUsage));
}

TEST_F(TiffSet, OptionWithoutFileShowsUsage)
{
    EXPECT_TRUE(showsUsage(runTool("tiffset", {"-m"}), 1, Stream::Err, kUsage));
}

TEST_F(TiffSet, UnknownOptionBeforeFileShowsUsageAndFails)
{
    const ToolResult result = runTool("tiffset", {"-Q", copy_});
    EXPECT_TRUE(showsUsage(result, 1, Stream::Err, kUsage));
    EXPECT_TRUE(tifftest::contains(result.errors, "Unrecognised option: -Q"));
}

TEST_F(TiffSet, SetWithTooFewValuesShowsUsageAndFails)
{
    const ToolResult result = runTool("tiffset", {"-s", "270", copy_});
    EXPECT_TRUE(showsUsage(result, 1, Stream::Err, kUsage));
    EXPECT_TRUE(tifftest::contains(result.errors, "Unrecognised option: -s"));
}

TEST_F(TiffSet, SetUnknownTagNameFails)
{
    EXPECT_TRUE(failsWith(runTool("tiffset", {"-s", "NoSuchTag", "x", copy_}),
                          1, "Field name \"NoSuchTag\" is not recognised."));
}

TEST_F(TiffSet, UnsetUnknownTagNameFails)
{
    EXPECT_TRUE(failsWith(runTool("tiffset", {"-u", "NoSuchTag", copy_}), 1,
                          "Field name \"NoSuchTag\" is not recognised."));
}

TEST_F(TiffSet, BadDirectoryFails)
{
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-d", "9", "-s", "270", "x", copy_}), 1,
                  "Failed to set directory=9"));
    EXPECT_EQ(description(copy_), "<none>");
}

TEST_F(TiffSet, BadSubDirectoryFails)
{
    EXPECT_TRUE(failsWith(runTool("tiffset", {"-sd", "0", copy_}), 1,
                          "Failed to set sub directory=0"));
}

TEST_F(TiffSet, BadMemoryLimitShowsUsageAndFails)
{
    EXPECT_TRUE(showsUsage(runTool("tiffset", {"-m", "junk", copy_}), 1,
                           Stream::Err, kUsage));
}

TEST_F(TiffSet, MissingFileFails)
{
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "270", "x", "tool_tiffset_no_such.tif"}), 1,
        "tool_tiffset_no_such.tif"));
}

TEST_F(TiffSet, SetFromUnreadableFileFails)
{
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-sf", "270", "tool_tiffset_no_such.txt", copy_}),
        1, "tool_tiffset_no_such.txt"));
    EXPECT_EQ(description(copy_), "<none>");
}

TEST_F(TiffSet, FailedOptionLeavesFileUnchanged)
{
    /* The -s before the failing -sf is not written either. */
    const std::string before = readFile(copy_);
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "ImageDescription", "ok", "-sf", "Artist",
                            "tool_tiffset_no_such.txt", copy_}),
        1, "tool_tiffset_no_such.txt"));
    EXPECT_EQ(readFile(copy_), before);
}

TEST_F(TiffSet, SetFromFileRejectsNonAsciiTag)
{
    ScratchFiles scratch;
    const std::string text = scratch.add("tool_tiffset_nonascii.txt");
    {
        std::ofstream out(text);
        out << "8";
    }
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-sf", "ImageWidth", text, copy_}), 1,
                  "Only ASCII tags can be set from file."));
}

TEST_F(TiffSet, DistributedImageIsUntouched)
{
    const std::string before = readFile(imagePath(kSource));
    ASSERT_FALSE(before.empty());
    const ToolResult result =
        runTool("tiffset", {"-s", "ImageDescription", "changed", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(copy_), "changed");
    EXPECT_EQ(readFile(imagePath(kSource)), before);
}

/* ------------------------------ tiffset set ------------------------------ */

TEST_F(TiffSet, SetAsciiTagByNumber)
{
    const ToolResult result = runTool("tiffset", {"-s", "270", "hello", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(copy_), "hello");
}

TEST_F(TiffSet, SetTagByName)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "ImageDescription", "by name", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(copy_), "by name");
}

TEST_F(TiffSet, SetTwoValueTag)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "PageNumber", "3", "7", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    TIFF *tif = TIFFOpen(copy_.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    uint16_t page = 0;
    uint16_t total = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_PAGENUMBER, &page, &total), 1);
    EXPECT_EQ(page, 3);
    EXPECT_EQ(total, 7);
    TIFFClose(tif);
}

TEST_F(TiffSet, SetFromFile)
{
    ScratchFiles scratch;
    const std::string text = scratch.add("tool_tiffset_text.txt");
    {
        std::ofstream out(text, std::ios::binary);
        out << "from a file";
    }
    const ToolResult result = runTool("tiffset", {"-sf", "270", text, copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(copy_), "from a file");
}

TEST_F(TiffSet, UnsetTag)
{
    ASSERT_EQ(runTool("tiffset", {"-s", "270", "doomed", copy_}).exitCode, 0);
    ASSERT_EQ(description(copy_), "doomed");
    const ToolResult result = runTool("tiffset", {"-u", "270", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(copy_), "<none>");
}

TEST_F(TiffSet, SetInSecondDirectory)
{
    ScratchFiles scratch;
    const std::string two = scratch.add("tool_tiffset_two_dirs.tif");
    {
        TIFF *tif = TIFFOpen(two.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        uint8_t pixel = 0x55;
        for (int page = 0; page < 2; page++)
        {
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 1), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                1);
            ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, &pixel, 1), 1);
            ASSERT_EQ(TIFFWriteDirectory(tif), 1);
        }
        TIFFClose(tif);
    }
    const ToolResult result =
        runTool("tiffset", {"-d", "1", "-s", "270", "second", two});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(two, 0), "<none>");
    EXPECT_EQ(description(two, 1), "second");
}

/* SampleFormat, MinSampleValue and MaxSampleValue have a variable count in
 * the file, but libtiff stores one value for all samples (#1076). */
TEST_F(TiffSet, SetSampleFormat)
{
    ASSERT_EQ(shortField(copy_, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_UINT);
    const ToolResult result =
        runTool("tiffset", {"-s", "SampleFormat", "1", "2", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(shortField(copy_, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_INT);
}

TEST_F(TiffSet, SetSampleFormatByNumberWithAValuePerSample)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "339", "2", "2", "2", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(shortField(copy_, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_INT);
}

TEST_F(TiffSet, SetSampleFormatRejectsDifferentValuesPerSample)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "SampleFormat", "2", "1", "2", copy_});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_NE(result.errors.find("Failed to set SampleFormat"),
              std::string::npos)
        << result.errors;
    EXPECT_EQ(shortField(copy_, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_UINT);
}

TEST_F(TiffSet, SetMinAndMaxSampleValue)
{
    ToolResult result =
        runTool("tiffset", {"-s", "MinSampleValue", "1", "5", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    result = runTool("tiffset", {"-s", "MaxSampleValue", "1", "200", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(shortField(copy_, TIFFTAG_MINSAMPLEVALUE), 5);
    EXPECT_EQ(shortField(copy_, TIFFTAG_MAXSAMPLEVALUE), 200);
}

/* SMinSampleValue and SMaxSampleValue take one double for all samples; the
 * value was ignored and 0 written (#879, #1150). */
TEST_F(TiffSet, SetSMinAndSMaxSampleValue)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "SMinSampleValue", "1", "10", "-s",
                            "SMaxSampleValue", "1", "200", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_DOUBLE_EQ(doubleField(copy_, TIFFTAG_SMINSAMPLEVALUE), 10.0);
    EXPECT_DOUBLE_EQ(doubleField(copy_, TIFFTAG_SMAXSAMPLEVALUE), 200.0);
}

TEST_F(TiffSet, SetSMaxSampleValueByNumber16Bit)
{
    const std::string file = copyImage("minisblack-1c-16b.tiff");
    const ToolResult result =
        runTool("tiffset", {"-s", "341", "1", "4095", file});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_DOUBLE_EQ(doubleField(file, TIFFTAG_SMAXSAMPLEVALUE), 4095.0);
}

TEST_F(TiffSet, SetSMaxSampleValueWithAValuePerSample)
{
    ToolResult result =
        runTool("tiffset", {"-s", "SMaxSampleValue", "1", "7", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_DOUBLE_EQ(doubleField(copy_, TIFFTAG_SMAXSAMPLEVALUE), 7.0);

    const std::string rgb = copyImage("rgb-3c-8b.tiff");
    result =
        runTool("tiffset", {"-s", "SMaxSampleValue", "3", "7", "7", "7", rgb});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_DOUBLE_EQ(doubleField(rgb, TIFFTAG_SMAXSAMPLEVALUE), 7.0);
}

TEST_F(TiffSet, SetSMaxSampleValueRejectsDifferentValuesPerSample)
{
    const std::string rgb = copyImage("rgb-3c-8b.tiff");
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "SMaxSampleValue", "3", "1", "2", "3", rgb}),
        1, "takes one value, the same for every sample"));
    EXPECT_TRUE(std::isnan(doubleField(rgb, TIFFTAG_SMAXSAMPLEVALUE)));
}

TEST_F(TiffSet, SetSMaxSampleValueInvalidValueFails)
{
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "SMaxSampleValue", "1", "abc", copy_}), 1,
        "Invalid value"));
    EXPECT_TRUE(std::isnan(doubleField(copy_, TIFFTAG_SMAXSAMPLEVALUE)));
}

/* tiffset does not check the range itself: libtiff limits the value to the
 * range of the sample type when it writes the tag. */
TEST_F(TiffSet, SetSMaxSampleValueClampedToSampleType)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "SMaxSampleValue", "1", "300", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_DOUBLE_EQ(doubleField(copy_, TIFFTAG_SMAXSAMPLEVALUE), 255.0);
}

/* Write a one-pixel image of 64-bit integer samples to path. */
static void writeWideImage(const std::string &path, uint16_t format,
                           uint64_t pixel = 0)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 64), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, format), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, &pixel, sizeof(pixel)),
              static_cast<tmsize_t>(sizeof(pixel)));
    TIFFClose(tif);
}

/* Values for integer samples wider than 32 bits are kept, as libtiff writes
 * them as DOUBLE; they were clamped to the 32-bit range (#1216). */
TEST_F(TiffSet, SetSampleValueRangeFor64BitSamplesIsKept)
{
    for (const uint16_t format : {SAMPLEFORMAT_UINT, SAMPLEFORMAT_INT})
    {
        SCOPED_TRACE(format);
        const std::string wide = scratch_.add("tool_tiffset_64bit_" +
                                              std::to_string(format) + ".tif");
        ASSERT_NO_FATAL_FAILURE(writeWideImage(wide, format));
        const char *min =
            format == SAMPLEFORMAT_INT ? "-5000000000" : "4294967296";
        const ToolResult result =
            runTool("tiffset", {"-s", "SMinSampleValue", "1", min, "-s",
                                "SMaxSampleValue", "1", "5000000000", wide});
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_EQ(doubleField(wide, TIFFTAG_SMINSAMPLEVALUE),
                  format == SAMPLEFORMAT_INT ? -5000000000.0 : 4294967296.0);
        EXPECT_EQ(doubleField(wide, TIFFTAG_SMAXSAMPLEVALUE), 5000000000.0);
    }
}

/* Values outside the range of 64-bit samples are still limited to it: to 0
 * and 2^64, the double that UINT64_MAX rounds to. */
TEST_F(TiffSet, SetSampleValueRangeFor64BitSamplesIsClamped)
{
    const std::string wide = scratch_.add("tool_tiffset_64bit_clamp.tif");
    ASSERT_NO_FATAL_FAILURE(writeWideImage(wide, SAMPLEFORMAT_UINT));
    const ToolResult result =
        runTool("tiffset", {"-s", "SMinSampleValue", "1", "-1", "-s",
                            "SMaxSampleValue", "1", "1e30", wide});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(doubleField(wide, TIFFTAG_SMINSAMPLEVALUE), 0.0);
    EXPECT_EQ(doubleField(wide, TIFFTAG_SMAXSAMPLEVALUE),
              18446744073709551616.0);
}

/* For a pixel of UINT64_MAX, both the value and the next integer become 2^64
 * as doubles, and SMaxSampleValue stays at or above the pixel: no double lies
 * between them. */
TEST_F(TiffSet, SetSMaxSampleValueAtUInt64MaxBoundsPixel)
{
    const std::string wide = scratch_.add("tool_tiffset_64bit_max.tif");
    for (const char *value : {"18446744073709551615", "18446744073709551616"})
    {
        SCOPED_TRACE(value);
        ASSERT_NO_FATAL_FAILURE(writeWideImage(
            wide, SAMPLEFORMAT_UINT, std::numeric_limits<uint64_t>::max()));
        const ToolResult result =
            runTool("tiffset", {"-s", "SMaxSampleValue", "1", value, wide});
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const double max = doubleField(wide, TIFFTAG_SMAXSAMPLEVALUE);
        EXPECT_EQ(max, 18446744073709551616.0);
        EXPECT_GE(max,
                  static_cast<double>(std::numeric_limits<uint64_t>::max()));
    }
}

/* The file name, which is always the last argument, is not a tag value. */
TEST_F(TiffSet, SetValuesMustNotConsumeFileName)
{
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "SMaxSampleValue", "2", "7", copy_}), 1,
        "Number of tag values is not enough"));
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-s", "SampleFormat", "2", "2", copy_}),
                  1, "Number of tag values is not enough"));
    EXPECT_EQ(shortField(copy_, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_UINT);
}

/* The options can be repeated: each -s consumes exactly its own values. */
TEST_F(TiffSet, SetSingleValueTagThenAnother)
{
    const ToolResult result = runTool(
        "tiffset", {"-s", "Orientation", "3", "-s", "270", "after", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(shortField(copy_, TIFFTAG_ORIENTATION), ORIENTATION_BOTRIGHT);
    EXPECT_EQ(description(copy_), "after");
}

TEST_F(TiffSet, SetTwoValueTagThenAnother)
{
    const ToolResult result = runTool(
        "tiffset", {"-s", "PageNumber", "3", "7", "-s", "270", "after", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(description(copy_), "after");
    TIFF *tif = TIFFOpen(copy_.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    uint16_t page = 0;
    uint16_t total = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_PAGENUMBER, &page, &total), 1);
    EXPECT_EQ(page, 3);
    EXPECT_EQ(total, 7);
    TIFFClose(tif);
}

TEST_F(TiffSet, SetVariableCountTagThenAnother)
{
    const ToolResult result =
        runTool("tiffset",
                {"-s", "SampleFormat", "1", "2", "-s", "270", "after", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(shortField(copy_, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_INT);
    EXPECT_EQ(description(copy_), "after");
}

/* Tag values must be numbers within the range of the tag's type; atoi()
 * took "abc" as 0 and wrapped values that did not fit. */
TEST_F(TiffSet, InvalidTagValuesFail)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-s", "ImageDescription", "x"}, /* ASCII: not parsed */
        {"-s", "274", "abc"},            /* SHORT */
        {"-s", "274", "65536"},          /* SHORT */
        {"-s", "274", "-1"},             /* SHORT */
        {"-s", "282", "72dpi"},          /* RATIONAL */
        {"-s", "BitsPerSample", "8x"},   /* SHORT */
    };
    for (const auto &args : cases)
    {
        std::vector<std::string> argv = args;
        argv.push_back(copy_);
        const ToolResult result = runTool("tiffset", argv);
        if (args[1] == "ImageDescription")
        {
            EXPECT_EQ(result.exitCode, 0) << result.errors;
            continue;
        }
        EXPECT_TRUE(failsWith(result, 1, "Invalid value"))
            << args[1] << " " << args.back();
    }
}

TEST_F(TiffSet, InvalidDirectoryNumbersFail)
{
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-d", "0x", "-s", "274", "1", copy_}), 1,
                  "Failed to set directory=0x"));
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-sd", "-8", "-s", "274", "1", copy_}), 1,
                  "Failed to set sub directory=-8"));
}

TEST_F(TiffSet, InvalidCountFails)
{
    /* SampleFormat takes a count, then that many values. */
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-s", "SampleFormat", "1x", "1", copy_}),
                  1, "Invalid count"));
}

/* ------------------------- TransferFunction, ColorMap -------------------- */

/* TransferFunction and ColorMap take 2**BitsPerSample values per curve,
 * passed to libtiff as one or three curves; a lone array pointer was read
 * as three curves of the full length (#1150). */
TEST_F(TiffSet, SetTransferFunctionGray)
{
    const ToolResult result =
        runOnFile(curveArgs("TransferFunction", 256, 3), copy_);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(curve(copy_, TIFFTAG_TRANSFERFUNCTION, 0), ramp(0, 256, 3));
}

TEST_F(TiffSet, SetTransferFunctionRgbThreeCurves)
{
    const std::string rgb = copyImage("rgb-3c-8b.tiff");
    const ToolResult result =
        runOnFile(curveArgs("TransferFunction", 768, 1), rgb);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(curve(rgb, TIFFTAG_TRANSFERFUNCTION, 0), ramp(0, 256, 1));
    EXPECT_EQ(curve(rgb, TIFFTAG_TRANSFERFUNCTION, 1), ramp(256, 512, 1));
    EXPECT_EQ(curve(rgb, TIFFTAG_TRANSFERFUNCTION, 2), ramp(512, 768, 1));
}

/* One curve given for a colour image applies to every channel, as libtiff
 * reads a file with one curve. */
TEST_F(TiffSet, SetTransferFunctionRgbOneCurveForAll)
{
    const std::string rgb = copyImage("rgb-3c-8b.tiff");
    const ToolResult result =
        runOnFile(curveArgs("TransferFunction", 256, 2), rgb);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    for (int i = 0; i < 3; i++)
    {
        EXPECT_EQ(curve(rgb, TIFFTAG_TRANSFERFUNCTION, i), ramp(0, 256, 2))
            << "curve " << i;
    }
}

/* Extra samples have no curve: grey with alpha takes one. */
TEST_F(TiffSet, SetTransferFunctionGrayAlphaOneCurve)
{
    const std::string gray = copyImage("minisblack-2c-8b-alpha.tiff");
    const ToolResult result =
        runOnFile(curveArgs("TransferFunction", 256, 1), gray);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(curve(gray, TIFFTAG_TRANSFERFUNCTION, 0), ramp(0, 256, 1));
    EXPECT_TRUE(
        failsWith(runOnFile(curveArgs("TransferFunction", 768, 1), gray), 1,
                  "Expected 256 values for TransferFunction tag, got 768"));
}

/* The #1150 reproducer, which read past the three values given. */
TEST_F(TiffSet, SetTransferFunctionWrongCountFails)
{
    EXPECT_TRUE(failsWith(runTool("tiffset", {"-s", "TransferFunction", "3",
                                              "0", "1", "2", copy_}),
                          1, "Expected 256 values"));
    EXPECT_TRUE(curve(copy_, TIFFTAG_TRANSFERFUNCTION, 0).empty());
}

TEST_F(TiffSet, SetTransferFunctionRgbWrongCountFails)
{
    const std::string rgb = copyImage("rgb-3c-8b.tiff");
    EXPECT_TRUE(failsWith(runOnFile(curveArgs("TransferFunction", 512, 1), rgb),
                          1, "Expected 768 or 256 values"));
    EXPECT_TRUE(curve(rgb, TIFFTAG_TRANSFERFUNCTION, 0).empty());
}

/* The count is refused before the values are read.  All 65536 are passed by
 * TiffsetCurves.SixteenBitImage, where the command line can hold them. */
TEST_F(TiffSet, SetTransferFunction16BitWrongCountFails)
{
    const std::string gray16 = copyImage("minisblack-1c-16b.tiff");
    EXPECT_TRUE(failsWith(runTool("tiffset", {"-s", "TransferFunction", "3",
                                              "0", "1", "2", gray16}),
                          1, "Expected 65536 values"));
}

/* libtiff cannot hold curves of 2**32 values. */
TEST_F(TiffSet, SetCurveOver16BitsFails)
{
    const std::string wide = scratch_.add("tool_tiffset_32bit.tif");
    {
        TIFF *tif = TIFFOpen(wide.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        uint32_t pixel = 0;
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 1), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 32), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, &pixel, sizeof(pixel)),
                  static_cast<tmsize_t>(sizeof(pixel)));
        TIFFClose(tif);
    }
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "TransferFunction", "1", "0", wide}), 1,
        "TransferFunction needs BitsPerSample of 16 or less"));
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-s", "ColorMap", "1", "0", wide}), 1,
                  "ColorMap needs BitsPerSample of 16 or less"));
}

TEST_F(TiffSet, SetColorMap)
{
    const std::string palette = copyImage("palette-1c-8b.tiff");
    const ToolResult result = runOnFile(curveArgs("ColorMap", 768, 5), palette);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(curve(palette, TIFFTAG_COLORMAP, 0), ramp(0, 256, 5));
    EXPECT_EQ(curve(palette, TIFFTAG_COLORMAP, 1), ramp(256, 512, 5));
    EXPECT_EQ(curve(palette, TIFFTAG_COLORMAP, 2), ramp(512, 768, 5));
}

TEST_F(TiffSet, SetColorMapWrongCountFails)
{
    const std::string palette = copyImage("palette-1c-8b.tiff");
    const std::vector<uint16_t> before = curve(palette, TIFFTAG_COLORMAP, 0);
    ASSERT_EQ(before.size(), 256U);
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "ColorMap", "3", "0", "1", "2", palette}), 1,
        "Expected 768 values for ColorMap tag, got 3"));
    /* One curve is not enough for a colour map. */
    EXPECT_TRUE(failsWith(runOnFile(curveArgs("ColorMap", 256, 1), palette), 1,
                          "Expected 768 values for ColorMap tag, got 256"));
    EXPECT_EQ(curve(palette, TIFFTAG_COLORMAP, 0), before);
}

TEST_F(TiffSet, SetCurveInvalidValueFails)
{
    std::vector<std::string> args = curveArgs("TransferFunction", 256, 1);
    args[3 + 100] = "65536";
    EXPECT_TRUE(failsWith(runOnFile(args, copy_), 1,
                          "Invalid value 65536 for TransferFunction tag"));
    args[3 + 100] = "x";
    EXPECT_TRUE(failsWith(runOnFile(args, copy_), 1,
                          "Invalid value x for TransferFunction tag"));
    EXPECT_TRUE(curve(copy_, TIFFTAG_TRANSFERFUNCTION, 0).empty());
}

TEST_F(TiffSet, SetCurveInvalidCountFails)
{
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "TransferFunction", "256x", "0", copy_}), 1,
        "Invalid count 256x for TransferFunction tag"));
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-s", "ColorMap", "196609", "0", copy_}),
                  1, "Invalid count 196609 for ColorMap tag"));
}

/* The count is right, but the values stop before it: the file name is not
 * one of them. */
TEST_F(TiffSet, SetCurveTooFewValuesFails)
{
    std::vector<std::string> args = curveArgs("TransferFunction", 256, 1);
    args.pop_back();
    EXPECT_TRUE(failsWith(runOnFile(args, copy_), 1,
                          "Number of tag values is not enough. Expected 256 "
                          "values for TransferFunction tag, got 255"));
    EXPECT_TRUE(curve(copy_, TIFFTAG_TRANSFERFUNCTION, 0).empty());
}

TEST_F(TiffSet, SetTransferFunctionThenAnother)
{
    std::vector<std::string> args = curveArgs("TransferFunction", 256, 1);
    args.insert(args.end(), {"-s", "270", "after"});
    const ToolResult result = runOnFile(args, copy_);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(curve(copy_, TIFFTAG_TRANSFERFUNCTION, 0), ramp(0, 256, 1));
    EXPECT_EQ(description(copy_), "after");
}

/* Other tags with a variable count and no count argument in TIFFSetField()
 * have no calling convention tiffset knows: they were passed a lone array
 * pointer, which libtiff may read as something else. */
TEST_F(TiffSet, SetUnsupportedVariableCountTagFails)
{
    EXPECT_TRUE(failsWith(
        runTool("tiffset", {"-s", "GrayResponseCurve", "2", "1", "2", copy_}),
        1, "tiffset cannot set GrayResponseCurve"));
}

/* ----------------------------- UNDEFINED tags ---------------------------- */

/* The values of UNDEFINED tags are bytes; they were not stored, and the
 * uninitialised array was written (#1151). */
TEST_F(TiffSet, SetUndefinedArrayTag)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "AsShotICCProfile", "8", "65", "66", "67",
                            "68", "69", "70", "71", "72", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(asShotProfile(copy_), "ABCDEFGH");
}

TEST_F(TiffSet, SetUndefinedArrayTagByNumber)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "50831", "2", "0", "255", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(asShotProfile(copy_), std::string("\0\xff", 2));
}

TEST_F(TiffSet, SetUndefinedValueOutOfRangeFails)
{
    for (const char *value : {"256", "-1", "x"})
    {
        EXPECT_TRUE(failsWith(
            runTool("tiffset", {"-s", "AsShotICCProfile", "1", value, copy_}),
            1, "Invalid value"))
            << value;
    }
    EXPECT_EQ(asShotProfile(copy_), "<none>");
}

/* Tags with a 32-bit count, UNDEFINED like "ICC Profile" or BYTE like
 * XMLPacket, were skipped: the values were read as options, and a count
 * alone set nothing and succeeded. */
TEST_F(TiffSet, SetCount32UndefinedTag)
{
    const ToolResult result = runTool(
        "tiffset", {"-s", "ICC Profile", "4", "65", "66", "67", "68", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(bytesField32(copy_, TIFFTAG_ICCPROFILE), "ABCD");
}

TEST_F(TiffSet, SetCount32UndefinedTagByNumber)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "34675", "1", "65", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(bytesField32(copy_, TIFFTAG_ICCPROFILE), "A");
}

TEST_F(TiffSet, SetCount32ByteTagThenAnother)
{
    const ToolResult result =
        runTool("tiffset", {"-s", "XMLPacket", "3", "60", "120", "62", "-s",
                            "270", "after", copy_});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(bytesField32(copy_, TIFFTAG_XMLPACKET), "<x>");
    EXPECT_EQ(description(copy_), "after");
}

/* The count of a tag with a 32-bit count may exceed the 16-bit limit, which
 * was applied to it: "Invalid count 40000".  Too few values still fail, before
 * anything is allocated. */
TEST_F(TiffSet, SetCount32TagCountAbove16Bits)
{
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-s", "XMLPacket", "40000", "65", copy_}),
                  1, "Expected 40000 values for XMLPacket tag, got 1"));
    EXPECT_EQ(bytesField32(copy_, TIFFTAG_XMLPACKET), "<none>");
}

/* A whole packet of more than 32767 bytes.  Its 32768 arguments take about
 * 100 KB, more than a Windows command line holds. */
TEST_F(TiffSet, SetCount32TagWithMoreThan32767Values)
{
#ifdef _WIN32
    GTEST_SKIP() << "the arguments exceed the Windows command line limit";
#else
    const std::string packet = "<x>" + std::string(32768 - 7, 'A') + "</x>";
    std::vector<std::string> args = {"-s", "XMLPacket",
                                     std::to_string(packet.size())};
    for (const char c : packet)
    {
        args.push_back(std::to_string(static_cast<unsigned char>(c)));
    }
    args.push_back(copy_);
    const ToolResult result = runTool("tiffset", args);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(bytesField32(copy_, TIFFTAG_XMLPACKET), packet);
#endif
}

TEST_F(TiffSet, SetCount32TagWithoutValuesFails)
{
    EXPECT_TRUE(failsWith(runTool("tiffset", {"-s", "34675", "1", copy_}), 1,
                          "Number of tag values is not enough"));
    EXPECT_TRUE(
        failsWith(runTool("tiffset", {"-s", "ICC Profile", "1", "256", copy_}),
                  1, "Invalid value"));
    EXPECT_EQ(bytesField32(copy_, TIFFTAG_ICCPROFILE), "<none>");
}
