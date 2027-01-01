/*
 * Black-box tests of runs of tiffcrop which fail after the image is read, or
 * which report a failure and go on: inversion of a photometric which has
 * none, selections and sections which do not fit a turned image, the memory
 * limit on a buffer after the read buffer, a padded size which overflows, and
 * writes to a dump file which fail.  Old-style JPEG input is here too.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_inputs.h"
#include "tool_runner.h"
#include "tool_sanitizers.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcropinputs::noise;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using tiffcroptool::sizes;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::ToolResult;
using toolsamples::Layout;
using toolsamples::Raster;

namespace
{

uint16_t shortTag(const std::string &path, uint32_t tag)
{
    const convertertool::Output file(path);
    return convertertool::tag16(file.tif, tag);
}

/* A run which fails with the messages @p lines among those on standard
 * error. */
testing::AssertionResult fails(const std::vector<std::string> &options,
                               const std::string &in, const std::string &out,
                               const std::string &lines)
{
    const ToolResult r = tiffcrop(options, {in, out});
    if (r.signalled || r.exitCode != 1 || !contains(r.errors, lines))
    {
        return testing::AssertionFailure()
               << "expected status 1 and " << lines << "\n"
               << tifftest::internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/* ---------------------------- inversion ---------------------------- */

/* -I data of a palette or RGB image is refused at each of the three places
 * which invert: the whole image, a composite of regions and a region
 * alone. */
TEST(TiffcropInversionFailures, OfAPhotometricWhichHasNone)
{
    Files files;
    const std::string out = files.other("out.tif");
    Layout palette;
    palette.photometric = PHOTOMETRIC_PALETTE;
    palette.entries = {toolinputs::arrayEntry(
        TIFFTAG_COLORMAP, TIFF_SHORT, std::vector<uint32_t>(768, 0x1234))};
    const std::string mapped = files.image(grid(16, 8), palette, "p.tif");
    const std::string colour = files.image(grid(16, 8, 3), {}, "c.tif");
    const std::string photometric =
        said("invertImage", "Only black and white and grayscale images can be "
                            "inverted");
    const std::string samples = said(
        "invertImage",
        "Image inversion not supported for more than one sample per pixel");
    struct Case
    {
        const std::string &in;
        const std::string &refusal;
    };
    for (const Case &c : {Case{mapped, photometric}, Case{colour, samples}})
    {
        EXPECT_TRUE(
            fails({"-I", "data"}, c.in, out,
                  c.refusal + said("createCroppedImage",
                                   "Failed to invert colorspace for image or "
                                   "cropped selection")));
        EXPECT_TRUE(
            fails({"-I", "data", "-z", "1,1,8,8"}, c.in, out,
                  c.refusal + said("processCropSelections",
                                   "Failed to invert colorspace for composite "
                                   "regions")));
        EXPECT_TRUE(
            fails({"-I", "data", "-z", "1,1,8,8", "-e", "divided"}, c.in, out,
                  c.refusal + said("processCropSelections",
                                   "Failed to invert colorspace for region")));
    }
}

/* -I both of a selection of a MinIsWhite image inverts the samples and makes
 * it MinIsBlack. */
TEST(TiffcropInversionFailures, BothOfAMinIsWhiteSelection)
{
    Files files;
    Layout layout;
    layout.photometric = PHOTOMETRIC_MINISWHITE;
    const Raster image = noise(16, 8, 1, 8);
    const std::string in = files.image(image, layout);
    const std::string out = files.other("out.tif");
    converted({"-I", "both", "-z", "3,2,10,7"}, in, out);
    EXPECT_EQ(rasterOf(out),
              toolsamples::invert(toolsamples::crop(image, 2, 1, 8, 6)));
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
}

/* ------------------------ turned selections ------------------------ */

/* Zones from the right or the bottom which a quarter turn would take past the
 * other side are refused.  The last zone from those edges wraps a count, which
 * test_tool_tiffcrop_wraps.cpp keeps. */
TEST(TiffcropTurnedZones, FromTheRightAndTheBottom)
{
    SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED();
    Files files;
    const std::string out = files.other("out.tif");
    const std::string tooBig =
        said("getCropOffsets",
             "The crop size exceeds the image boundary size") +
        said("main", "Unable to define crop regions");
    for (const uint32_t width : {30U, 20U})
    {
        const std::string in = files.image(grid(width, 50 - width), resolved());
        for (const char *edge : {"right", "bottom"})
        {
            SCOPED_TRACE(std::to_string(width) + " " + edge);
            EXPECT_TRUE(
                fails({"-E", edge, "-Z", "1:1", "-R", "90"}, in, out, tooBig));
        }
    }
}

/* A thin image of 1 bit is larger in bytes once turned than the read buffer,
 * which the cutting of sections takes for its limit: the run fails.  The
 * first message is on standard output.
 * See issue #1324. */
TEST(TiffcropTurnedZones, SectionsOfATurnedThinImage)
{
    Files files;
    const std::string out = files.other("out.tif");
    struct Case
    {
        uint32_t width;
        uint32_t length;
        const char *angle;
        const char *sections;
    };
    /* The last has sections which end within a byte. */
    for (const Case &c : {Case{200, 1, "90", "1:1"}, Case{200, 1, "270", "1:1"},
                          Case{99, 3, "90", "1:1"}, Case{9, 3, "90", "2:1"}})
    {
        SCOPED_TRACE(std::to_string(c.width) + " " + c.angle);
        const std::string in =
            files.image(noise(c.width, c.length, 1, 1), resolved(), "thin.tif");
        const ToolResult r =
            tiffcrop({"-R", c.angle, "-S", c.sections}, {in, out});
        EXPECT_EQ(r.exitCode, 1) << r.errors;
        EXPECT_EQ(r.output,
                  "Bad input. Preventing reading outside of input buffer.\n");
        EXPECT_TRUE(
            contains(r.errors, said("writeImageSections",
                                    "Unable to extract image sections")))
            << r.errors;
    }
}

/* --------------------------- thin zones --------------------------- */

/* The fifth of nine zones of three columns, or rows, is less than a pixel and
 * ends before it begins: one column, or row, is taken. */
TEST(TiffcropThinZones, ZoneWhichEndsBeforeItBegins)
{
    Files files;
    const Raster image = grid(3, 3);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");
    converted({"-E", "left", "-Z", "5:9"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 1, 0, 1, 3));
    converted({"-E", "top", "-Z", "5:9"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 0, 1, 3, 1));
}

/* ------------------------- planes of 11 to 15 ------------------------- */

/* One sample of 11, 13, 14 or 15 bits written as a separate plane. */
TEST(TiffcropSplit, OneSampleOfMoreThanEightBits)
{
    Files files;
    const std::string out = files.other("out.tif");
    for (const uint16_t bits :
         {uint16_t{11}, uint16_t{13}, uint16_t{14}, uint16_t{15}})
    {
        SCOPED_TRACE(bits);
        const Raster image = noise(13, 3, 1, bits);
        converted({"-p", "separate"}, files.image(image), out);
        EXPECT_EQ(rasterOf(out), image);
    }
}

/* --------------------------- memory limit --------------------------- */

/* Eight regions of the whole image make a composite of eight times the
 * image. */
TEST(TiffcropLimit, CompositeOfRegions)
{
    Files files;
    const std::string in = files.image(grid(1024, 700));
    std::string regions = "1,1,1024,700";
    for (int i = 1; i < 8; i++)
    {
        regions += ":1,1,1024,700";
    }
    EXPECT_TRUE(fails(
        {"-k", "1", "-z", regions}, in, files.other("out.tif"),
        "MemoryLimitError: allocation of 5734403 bytes is forbidden. Limit is "
        "1048576.\n                  use -k option to change limit.\n" +
            said("processCropSelections",
                 "Unable to allocate/reallocate crop buffer")));
}

/* A row of 4000000 pixels of 1 bit turned upright is a byte to a row. */
TEST(TiffcropLimit, RotationBuffer)
{
    Files files;
    const std::string in = files.image(toolsamples::blank(4000000, 1, 1, 1));
    EXPECT_TRUE(fails(
        {"-k", "1", "-R", "90"}, in, files.other("out.tif"),
        "MemoryLimitError: allocation of 8000003 bytes is forbidden. Limit is "
        "1048576.\n                  use -k option to change limit.\n" +
            said("rotateImage",
                 "Unable to allocate rotation buffer of 8000003 bytes ") +
            said("createCroppedImage",
                 "Failed to rotate image or cropped selection by 90 "
                 "degrees")));
}

/* The same for a turned composite and a turned region. */
TEST(TiffcropLimit, RotationBufferOfASelection)
{
    Files files;
    const std::string in = files.image(toolsamples::blank(4000000, 1, 1, 1));
    const std::string out = files.other("out.tif");
    const std::string refused = said(
        "rotateImage", "Unable to allocate rotation buffer of 8000003 bytes ");
    EXPECT_TRUE(fails(
        {"-k", "1", "-z", "1,1,4000000,1", "-R", "90"}, in, out,
        refused + said("processCropSelections",
                       "Failed to rotate composite regions by 90 degrees")));
    EXPECT_TRUE(
        fails({"-k", "1", "-z", "1,1,4000000,1", "-e", "divided", "-R", "90"},
              in, out,
              refused + said("processCropSelections",
                             "Failed to rotate crop region by 90 degrees")));
}

/* A strip of 2^63 - 2 bytes, of which the file holds 8: the size with its
 * padding overflows. */
TEST(TiffcropLimit, PaddedReadBufferOverflows)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the library refuses the file where sizes have 32 bits";
    }
    Files files;
    toolinputs::Image image;
    image.width = 2;
    image.length = 2;
    image.samples = 2;
    image.data = toolinputs::Bytes(8);
    image.entries = {
        toolinputs::longEntry(TIFFTAG_IMAGEWIDTH, {0x80000001U}),
        toolinputs::longEntry(TIFFTAG_IMAGELENGTH, {0x7FFFFFFFU}),
        toolinputs::longEntry(TIFFTAG_ROWSPERSTRIP, {0x7FFFFFFFU})};
    const std::string in = files.write(toolinputs::fileBytes({image}));
    const std::string out = files.other("out.tif");
    EXPECT_TRUE(fails(
        {}, in, out,
        said("loadImage",
             "Integer overflow detected while calculating padded buffer size") +
            said("main", "Unable to load source image")));
    EXPECT_FALSE(fileExists(out));
}

/* ------------------------------ dumps ------------------------------ */

/* A dump which cannot be written is reported, once for each write which the
 * library of the host refuses.  Where the C library holds the whole dump in
 * its buffer until the tool exits, as on FreeBSD, no write of the dump is
 * refused before then, and the run fails on the output instead. */
TEST(TiffcropDumpFailures, BinaryDumpPastTheFileSizeLimit)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    Files files;
    /* Named here so that it is removed with the other files. */
    files.other("dump-read-001.raw");
    const std::string in = files.image(grid(64, 80));
    const ToolResult r = tifftest::runToolWithFileSizeLimit(
        "tiffcrop",
        {"-D", "format:raw,level:2,input:" + files.other("dump"), in,
         files.other("out.tif")},
        3000);
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(
        contains(r.errors,
                 said("", "Unable to write binary data to dump file")) ||
        contains(r.errors, said("main", "Unable to write new image")))
        << r.errors;
}

/* The trace of level 3 does not check its writes of single bytes, and the run
 * goes on: the status is 0 with a dump cut short.  The writes of whole rows
 * are reported where the C library passes them on before the tool exits, and
 * nothing is said where it holds the whole dump in its buffer, as on FreeBSD.
 * See issue #1324. */
TEST(TiffcropDumpFailures, TraceCutShortLeavesStatusZero)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    Files files;
    /* Named here so that it is removed with the other files. */
    files.other("dump-read-001.raw");
    Layout layout;
    layout.planar = PLANARCONFIG_SEPARATE;
    const Raster image = noise(64, 20, 1, 4);
    const std::string in = files.image(image, layout);
    const std::string out = files.other("out.tif");
    const ToolResult r = tifftest::runToolWithFileSizeLimit(
        "tiffcrop",
        {"-D", "format:raw,level:3,input:" + files.other("dump"), in, out},
        2000);
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    if (!r.errors.empty())
    {
        EXPECT_TRUE(contains(
            r.errors, said("", "Unable to write binary data to dump file")))
            << r.errors;
    }
    EXPECT_EQ(rasterOf(out), image);
}

/* ------------------------------ OJPEG ------------------------------ */

/* The first strip of @p file, as stored. */
toolinputs::Bytes firstStrip(const toolinputs::Bytes &file)
{
    tifftest::MemoryTiff memory;
    memory.data() = file;
    TIFF *tif = memory.open("rc");
    if (tif == nullptr)
    {
        return {};
    }
    toolinputs::Bytes strip(
        static_cast<size_t>(TIFFGetStrileByteCount(tif, 0)));
    const auto size = static_cast<tmsize_t>(strip.size());
    const tmsize_t got = TIFFReadRawStrip(tif, 0, strip.data(), size);
    TIFFClose(tif);
    return got == size ? strip : toolinputs::Bytes();
}

/* An image of one JPEG stream under Compression 6 is read by the OJPEG codec
 * and written as JPEG, whole or as a section. */
TEST(TiffcropOjpeg, IsWrittenAsJpeg)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "the input and output");
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "the input");
    Files files;
    Layout jpeg;
    jpeg.compression = COMPRESSION_JPEG;
    const Raster image = noise(16, 16, 1, 8);
    toolinputs::Image old;
    old.width = 16;
    old.length = 16;
    old.data = firstStrip(toolsamples::tiffBytes(image, jpeg));
    ASSERT_FALSE(old.data.empty());
    old.entries = {
        toolinputs::shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_OJPEG}),
        toolinputs::shortEntry(TIFFTAG_JPEGPROC, {JPEGPROC_BASELINE})};
    const std::string in = files.write(toolinputs::fileBytes({old}));
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{},
          std::vector<std::string>{"-S", "1:1", "-H", "72", "-V", "72"}})
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        const ToolResult r = tiffcrop(options, {in, out});
        EXPECT_EQ(r.exitCode, 0) << r.errors;
        EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
        EXPECT_EQ(sizes(out), "16x16");
    }
}

} // namespace
