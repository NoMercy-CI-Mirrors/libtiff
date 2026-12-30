/*
 * Black-box tests of the limits of tiffcrop which only a large image or a
 * large number of images reaches: more directories than it takes, sums of
 * selections past 32 bits, and rows of 2^32 bits or more.  The large images
 * are of zeros in PackBits, so their files are small, and their tests run only
 * when TIFFTEST_LARGE_MEMORY is set.  Most of them make the tool hold about
 * 600 MiB; those which need more than 1 GiB say so, and mirroring a row takes
 * about 2.5 GB.
 */

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_inputs.h"
#include "tool_sanitizers.h"
#include "tool_tiffcrop.h"

using tiffcroptool::Files;
using tiffcroptool::said;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::RawTiff;
using tifftest::ToolResult;

namespace
{

/* A run which fails with the messages @p lines among those on standard
 * error, the first of them at the start of a line, so that a module name is
 * matched whole. */
testing::AssertionResult fails(const std::vector<std::string> &options,
                               const std::string &in, const std::string &out,
                               const std::string &lines)
{
    const ToolResult r = tiffcrop(options, {in, out});
    if (r.signalled || r.exitCode != 1 ||
        !contains("\n" + r.errors, "\n" + lines))
    {
        return testing::AssertionFailure()
               << "expected status 1 and " << lines << "\n"
               << tifftest::internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/* -------------------------- directories -------------------------- */

/* 65535 images of one pixel, one more than TIFF_DIR_MAX: a file of under
 * 7 MB. */
TEST(TiffcropLarge, MoreDirectoriesThanTheToolTakes)
{
    Files files;
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t pixel = 0;
    const auto offset = static_cast<uint32_t>(raw.addData(&pixel, 1));
    const std::vector<toolsamples::Entry> entries = {
        toolinputs::shortEntry(TIFFTAG_IMAGEWIDTH, {1}),
        toolinputs::shortEntry(TIFFTAG_IMAGELENGTH, {1}),
        toolinputs::shortEntry(TIFFTAG_BITSPERSAMPLE, {8}),
        toolinputs::shortEntry(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        toolinputs::longEntry(TIFFTAG_STRIPOFFSETS, {offset}),
        toolinputs::longEntry(TIFFTAG_STRIPBYTECOUNTS, {1})};
    for (int i = 0; i < 65535; i++)
    {
        raw.addIfd(entries);
    }
    const std::string in = files.write(raw.bytes());
    const std::string out = files.other("out.tif");
    EXPECT_TRUE(
        fails({}, in, out, said(in, "File contains too many directories")));
    EXPECT_FALSE(fileExists(out));
}

/* -------------------------- large images -------------------------- */

/* The large images are made only when TIFFTEST_LARGE_MEMORY asks for them.
 * They need a tmsize_t of 64 bits, and are left out on Windows, where the
 * memory may not be there to commit. */
bool onWindows()
{
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

#define SKIP_UNLESS_A_LARGE_IMAGE_FITS()                                       \
    do                                                                         \
    {                                                                          \
        SKIP_UNLESS_LARGE_MEMORY_TESTS();                                      \
        if (onWindows())                                                       \
            GTEST_SKIP() << "large images are not tested on Windows";          \
        if (sizeof(tmsize_t) < 8)                                              \
            GTEST_SKIP() << "the image needs a tmsize_t of 64 bits";           \
        SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "the input");                 \
    } while (0)

/* @p size bytes of zero in PackBits. */
toolinputs::Bytes packedZeros(uint64_t size)
{
    /* A run of 128 is the two bytes 0x81 0. */
    const uint64_t runs = size / 128;
    const uint64_t rest = size % 128;
    toolinputs::Bytes data(static_cast<size_t>(2 * runs + (rest != 0 ? 2 : 0)));
    for (size_t i = 0; i < runs; i++)
    {
        data[2 * i] = 0x81;
    }
    if (rest == 1)
    {
        data[data.size() - 2] = 0;
    }
    else if (rest != 0)
    {
        data[data.size() - 2] = static_cast<uint8_t>(257 - rest);
    }
    return data;
}

/* A file of one strip of zeros. */
std::string large(Files &files, uint32_t width, uint32_t length,
                  uint16_t bits = 8, uint16_t samples = 1)
{
    toolinputs::Image image;
    image.width = width;
    image.length = length;
    image.bits = bits;
    image.samples = samples;
    image.data = packedZeros(toolinputs::rowBytes(image) * uint64_t{length});
    image.entries = {
        toolinputs::shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
    return files.write(toolinputs::fileBytes({image}));
}

/* Eight zones, each the whole image. */
const char *const kWholeEightTimes = "1:1,1:1,1:1,1:1,1:1,1:1,1:1,1:1";

/* The widths or lengths of eight zones of 600000000 pixels do not fit 32
 * bits.  A bilevel row of that width is 75 MB, a column of that length
 * 600 MB. */
TEST(TiffcropLarge, ZonesWhoseWidthsSumPast32Bits)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    Files files;
    const std::string in = large(files, 600000000, 1, 1);
    EXPECT_TRUE(
        fails({"-k", "0", "-E", "left", "-Z", kWholeEightTimes}, in,
              files.other("out.tif"),
              said("getCropOffsets", "Combined zone width exceeds UINT32_MAX") +
                  said("main", "Unable to define crop regions")));
}

TEST(TiffcropLarge, ZonesWhoseLengthsSumPast32Bits)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    Files files;
    const std::string in = large(files, 1, 600000000, 1);
    EXPECT_TRUE(fails(
        {"-k", "0", "-E", "top", "-Z", kWholeEightTimes}, in,
        files.other("out.tif"),
        said("getCropOffsets", "Combined zone length exceeds UINT32_MAX") +
            said("main", "Unable to define crop regions")));
}

/* The same from the right and the bottom, where the only zone, being the last,
 * also wraps a count (kept by test_tool_tiffcrop_wraps.cpp). */
TEST(TiffcropLarge, ZonesFromTheFarEdgesWhichSumPast32Bits)
{
    SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED();
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    Files files;
    const std::string out = files.other("out.tif");
    EXPECT_TRUE(fails(
        {"-k", "0", "-E", "right", "-Z", kWholeEightTimes},
        large(files, 600000000, 1, 1), out,
        said("getCropOffsets", "Combined zone width exceeds UINT32_MAX")));
    EXPECT_TRUE(fails(
        {"-k", "0", "-E", "bottom", "-Z", kWholeEightTimes},
        large(files, 1, 600000000, 1), out,
        said("getCropOffsets", "Combined zone length exceeds UINT32_MAX")));
}

/* Eight regions, or zones, of an image of 600 MiB make buffers which sum past
 * 32 bits. */
TEST(TiffcropLarge, SelectionsWhoseBuffersSumPast32Bits)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    Files files;
    const std::string in = large(files, 1U << 20, 600);
    const std::string out = files.other("out.tif");
    std::string regions = "1,1,1048576,600";
    for (int i = 1; i < 8; i++)
    {
        regions += ":1,1,1048576,600";
    }
    EXPECT_TRUE(fails(
        {"-k", "0", "-z", regions}, in, out,
        said("computeInputPixelOffsets",
             "Integer overflow detected while accumulating crop buffer size") +
            said("getCropOffsets", "Unable to compute crop margins")));
    EXPECT_TRUE(
        fails({"-k", "0", "-Z", kWholeEightTimes}, in, out,
              said("getCropOffsets",
                   "Integer overflow detected while accumulating crop buffer "
                   "size")));
}

/* The widths of eight bilevel regions sum past 32 bits where their buffers do
 * not.  The count of computeInputPixelOffsets() wraps on the way, and
 * tiffcrop_processCropSelections() then refuses the composite. */
TEST(TiffcropLarge, RegionsWhoseWidthsSumPast32Bits)
{
    SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED();
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    Files files;
    std::string regions = "1,1,600000000,1";
    for (int i = 1; i < 8; i++)
    {
        regions += ":1,1,600000000,1";
    }
    EXPECT_TRUE(
        fails({"-k", "0", "-E", "left", "-z", regions},
              large(files, 600000000, 1, 1), files.other("out.tif"),
              said("processCropSelections", "Composite width overflow")));
}

/* ----------------------- rows of 2^32 bits ----------------------- */

/* A depth, the samples a pixel and the routines which take them. */
struct Long
{
    uint16_t bits;
    uint16_t samples;
    const char *routine;
};

void PrintTo(const Long &row, std::ostream *out)
{
    *out << row.bits << " bits, " << row.samples << " samples";
}

/* A width whose row has more than 2^32 bits: 512 MiB. */
uint32_t longWidth(const Long &row)
{
    return static_cast<uint32_t>((uint64_t{1} << 32) /
                                 (uint64_t{row.bits} * row.samples)) +
           64;
}

class TiffcropLongRow : public testing::TestWithParam<Long>
{
};

/* A region at the far end of the row starts past the last bit offset of 32
 * bits. */
TEST_P(TiffcropLongRow, RegionAtTheFarEndIsRefused)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    const Long row = GetParam();
    Files files;
    const uint32_t width = longWidth(row);
    const std::string in = large(files, width, 1, row.bits, row.samples);
    const std::string out = files.other("out.tif");
    const std::string region =
        std::to_string(width - 7) + ",1," + std::to_string(width) + ",1";
    const std::string offset = said(
        row.routine, "Integer overflow detected while calculating bit offset");
    for (const char *edge : {"top", "left"})
    {
        SCOPED_TRACE(edge);
        EXPECT_TRUE(fails({"-k", "0", "-E", edge, "-z", region}, in, out,
                          offset + said("extractCompositeRegions",
                                        "Unable to extract row 0")));
    }
    EXPECT_TRUE(fails(
        {"-k", "0", "-z", region, "-e", "divided"}, in, out,
        offset + said("extractSeparateRegion", "Unable to extract row 0")));
}

std::string longName(const testing::TestParamInfo<Long> &info)
{
    return "b" + std::to_string(info.param.bits) + "s" +
           std::to_string(info.param.samples);
}

INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropLongRow,
    testing::Values(Long{1, 8, "extractContigSamplesShifted8bits"},
                    Long{4, 1, "extractContigSamplesShifted16bits"},
                    Long{8, 1, "extractContigSamplesBytes"},
                    Long{12, 1, "extractContigSamplesShifted24bits"},
                    Long{20, 1, "extractContigSamplesShifted32bits"}),
    longName);

/* Three samples a pixel, whose bits do not divide 2^32: in the last pixel
 * which starts within 32 bits of offset, a later sample does not. */
class TiffcropStraddlingPixel : public testing::TestWithParam<Long>
{
};

TEST_P(TiffcropStraddlingPixel, IsRefusedAtTheSample)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    const Long row = GetParam();
    Files files;
    const uint32_t width = longWidth(row);
    const std::string in = large(files, width, 1, row.bits, row.samples);
    const std::string out = files.other("out.tif");
    const std::string region =
        std::to_string(width - 100) + ",1," + std::to_string(width) + ",1";
    const std::string offset =
        said(row.routine,
             "Integer overflow detected while calculating sample bit offset");
    EXPECT_TRUE(fails(
        {"-k", "0", "-z", region}, in, out,
        offset + said("extractCompositeRegions", "Unable to extract row 0")));
    EXPECT_TRUE(fails(
        {"-k", "0", "-z", region, "-e", "divided"}, in, out,
        offset + said("extractSeparateRegion", "Unable to extract row 0")));
}

INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropStraddlingPixel,
    testing::Values(Long{1, 3, "extractContigSamplesShifted8bits"},
                    Long{2, 3, "extractContigSamplesShifted16bits"},
                    Long{4, 3, "extractContigSamplesShifted24bits"},
                    Long{20, 3, "extractContigSamplesShifted32bits"}),
    longName);

/* ------------------- many samples in a long row ------------------- */

/* The routines which take one sample of a row walk it from its first column.
 * With 1000 samples or more the row passes 2^32 bits within about a million
 * columns. */
struct Many
{
    uint16_t bits;
    uint16_t samples;
    const char *routine;
    /* Whether the refusal is of a later sample of the last pixel, whose own
     * offset is within 32 bits. */
    bool straddles;
};

void PrintTo(const Many &row, std::ostream *out)
{
    *out << row.bits << " bits, " << row.samples << " samples";
}

uint32_t manyWidth(const Many &row)
{
    const auto columns = static_cast<uint32_t>(
        (uint64_t{1} << 32) / (uint64_t{row.bits} * row.samples));
    return columns + (row.straddles ? 1 : 64);
}

/* The message of @p row. */
std::string offsetRefused(const Many &row)
{
    /* The routine for whole bytes has only the offset of a sample. */
    const bool sample = row.straddles || row.bits % 8 == 0;
    return said(row.routine,
                std::string("Integer overflow detected while calculating ") +
                    (sample ? "sample " : "") + "bit offset");
}

std::string manyName(const testing::TestParamInfo<Many> &info)
{
    return "b" + std::to_string(info.param.bits) + "s" +
           std::to_string(info.param.samples);
}

class TiffcropManySamples : public testing::TestWithParam<Many>
{
};

TEST_P(TiffcropManySamples, WritingPlanesIsRefused)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "-c zip");
    const Many row = GetParam();
    Files files;
    const std::string in =
        large(files, manyWidth(row), 1, row.bits, row.samples);
    EXPECT_TRUE(fails(
        {"-k", "0", "-p", "separate", "-c", "zip"}, in, files.other("out.tif"),
        offsetRefused(row) +
            said("", "Unable to write separate strip data for page 0") +
            said("main", "Unable to write new image")));
}

INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropManySamples,
    testing::Values(Many{8, 1000, "extractContigSamplesBytes", false},
                    Many{4, 4000, "extractContigSamples24bits", false},
                    Many{28, 1000, "extractContigSamples32bits", false},
                    Many{7, 1023, "extractContigSamples24bits", true},
                    Many{28, 1023, "extractContigSamples32bits", true}),
    manyName);

/* The same into tiles of the width of the image, a multiple of 16. */
class TiffcropManySampleTiles : public testing::TestWithParam<Many>
{
};

TEST_P(TiffcropManySampleTiles, WritingPlanesIsRefused)
{
    SKIP_UNLESS_A_LARGE_IMAGE_FITS();
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "-c zip");
    const Many row = GetParam();
    Files files;
    const uint32_t width = (manyWidth(row) + 15) / 16 * 16;
    const std::string in = large(files, width, 1, row.bits, row.samples);
    EXPECT_TRUE(fails({"-k", "0", "-p", "separate", "-t", "-w",
                       std::to_string(width), "-l", "16", "-c", "zip"},
                      in, files.other("out.tif"),
                      offsetRefused(row) +
                          said("writeBufferToSeparateTiles",
                               "Unable to extract data to tile for row 0, "
                               "col 0 sample 0")));
}

INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropManySampleTiles,
    testing::Values(Many{8, 1000, "extractContigSamplesBytes", false},
                    Many{4, 4000, "extractContigSamples24bits", false},
                    Many{28, 1000, "extractContigSamples32bits", false}),
    manyName);

/* The tool holds the image and a second row or image here: more than
 * 1 GiB. */
#define SKIP_WHERE_1_GIB_MAY_NOT_BE_ALLOCATED()                                \
    do                                                                         \
    {                                                                          \
        SKIP_UNLESS_ALLOCATION_CAN_FAIL();                                     \
        SKIP_UNLESS_A_LARGE_IMAGE_FITS();                                      \
    } while (0)

/* The routines which reverse a row start from its last sample.  The message
 * for -F horiz says "vertically".
 * See issue #1324. */
TEST(TiffcropLongRows, MirroringAndTurningAreRefused)
{
    SKIP_WHERE_1_GIB_MAY_NOT_BE_ALLOCATED();
    Files files;
    const std::string out = files.other("out.tif");
    for (const Long &row : {Long{1, 8, "reverseSamples16bits"},
                            Long{4, 1, "reverseSamples16bits"},
                            Long{12, 1, "reverseSamples24bits"},
                            Long{20, 1, "reverseSamples32bits"}})
    {
        SCOPED_TRACE(row.bits);
        const std::string in =
            large(files, longWidth(row), 1, row.bits, row.samples);
        EXPECT_TRUE(fails(
            {"-k", "0", "-F", "horiz"}, in, out,
            said(row.routine, "Integer overflow detected while calculating "
                              "sample bit offset") +
                said("createCroppedImage",
                     "Failed to mirror image or cropped selection "
                     "vertically")));
        /* A half turn takes the routine for 8 bits for the first of these. */
        EXPECT_TRUE(
            fails({"-k", "0", "-R", "180"}, in, out,
                  said(row.samples == 8 ? "reverseSamples8bits" : row.routine,
                       "Integer overflow detected while calculating sample bit "
                       "offset") +
                      said("createCroppedImage",
                           "Failed to rotate image or cropped selection by 180 "
                           "degrees")));
    }
}

TEST(TiffcropLongRows, SectionIsRefused)
{
    SKIP_WHERE_1_GIB_MAY_NOT_BE_ALLOCATED();
    Files files;
    const std::string in = large(files, (1U << 29) + 64, 1);
    EXPECT_TRUE(fails(
        {"-k", "0", "-S", "1:1", "-H", "72", "-V", "72"}, in,
        files.other("out.tif"),
        said("extractImageSection", "Integer overflow computing section size") +
            said("writeImageSections", "Unable to extract image sections")));
}

} // namespace
