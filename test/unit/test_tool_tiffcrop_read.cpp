/*
 * Black-box tests of how tiffcrop reads an image: the photometric
 * interpretations it takes, strips and tiles which cannot be read with and
 * without -i, sizes which overflow, depths and numbers of samples it cannot
 * handle, and compressed, LogL and FillOrder inputs.  The orientations are in
 * test_tool_tiffcrop_orientations.cpp.
 */

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_inputs.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcropinputs::noise;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::Form;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using tiffcroptool::sizes;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::imagePath;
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

/* The decoded strips or tiles of the first directory of @p path. */
std::vector<toolsamples::Bytes> stored(const std::string &path)
{
    const convertertool::Output file(path);
    return toolsamples::decodedChunks(file.tif);
}

/* A file of the one image of tool_inputs.h @p image. */
std::string written(Files &files, const toolinputs::Image &image)
{
    return files.write(toolinputs::fileBytes({image}));
}

/* A run which fails to load its image: status 1, the messages @p lines on
 * standard error among others, and no output. */
testing::AssertionResult failsToLoad(const std::vector<std::string> &options,
                                     const std::string &in,
                                     const std::string &out,
                                     const std::string &lines)
{
    const ToolResult r = tiffcrop(options, {in, out});
    if (r.signalled || r.exitCode != 1 || !contains(r.errors, lines) ||
        fileExists(out))
    {
        return testing::AssertionFailure()
               << "expected status 1, no output and " << lines << "\n"
               << tifftest::internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/* ------------------------- photometric -------------------------- */

TEST(TiffcropRead, ImageWithoutPhotometricIsReportedAndCopied)
{
    Files files;
    toolinputs::Image image;
    image.width = 8;
    image.length = 6;
    image.data = toolsamples::pack(grid(8, 6), toolsamples::ByteOrder::little);
    image.omit = {TIFFTAG_PHOTOMETRIC};
    const std::string in = written(files, image);
    const std::string out = files.other("out.tif");
    const std::string errors = converted({}, in, out);
    EXPECT_TRUE(
        contains(errors, said("loadImage",
                              "Image lacks Photometric interpretation tag")))
        << errors;
    EXPECT_EQ(rasterOf(out), grid(8, 6));
}

TEST(TiffcropRead, SubsampledYCbCrIsRefused)
{
    Files files;
    Layout layout;
    layout.photometric = PHOTOMETRIC_YCBCR;
    const std::string out = files.other("out.tif");
    /* 2 by 2 is what a file without the tag has. */
    const std::string absent = files.image(grid(8, 6, 3), layout, "a.tif");
    layout.entries = {toolinputs::shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {2, 1})};
    const std::string across = files.image(grid(8, 6, 3), layout, "b.tif");
    const std::string tail = said("main", "Unable to load source image");
    EXPECT_TRUE(failsToLoad({}, absent, out,
                            said("loadImage",
                                 "Can't copy/convert subsampled image with "
                                 "subsampling 2 horiz 2 vert") +
                                tail));
    EXPECT_TRUE(failsToLoad({}, across, out,
                            said("loadImage",
                                 "Can't copy/convert subsampled image with "
                                 "subsampling 2 horiz 1 vert") +
                                tail));
}

TEST(TiffcropRead, YCbCrWithoutSubsamplingIsCopied)
{
    Files files;
    Layout layout;
    layout.photometric = PHOTOMETRIC_YCBCR;
    layout.entries = {toolinputs::shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1})};
    const Raster image = noise(8, 6, 3, 8);
    const std::string in = files.image(image, layout);
    const std::string out = files.other("out.tif");
    EXPECT_EQ(converted({}, in, out), "");
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    /* readImage() refuses YCbCr, even without subsampling. */
    EXPECT_EQ(stored(out), std::vector<toolsamples::Bytes>{toolsamples::pack(
                               image, toolsamples::hostOrder())});
}

/* ------------------------ unreadable data ------------------------ */

/* One strip or tile of an image of 40 by 20 pixels of two samples: the form
 * of the file, and which of the strips or tiles of a plane (of the image,
 * when contiguous) and of which plane. */
struct Bad
{
    Form form;
    uint32_t chunk;
    uint16_t plane;
};

void PrintTo(const Bad &bad, std::ostream *out)
{
    *out << tiffcroptool::formName(bad.form) << ", number " << bad.chunk
         << " of plane " << bad.plane;
}

/* Strips of 5 rows, 4 to a plane, or tiles of 16 by 16 pixels, 3 across and 2
 * down. */
uint32_t perPlane(const Form &form) { return form.tiled ? 6 : 4; }

/* The first, a middle and the last of each plane of each form. */
std::vector<Bad> badChunks()
{
    /* Two contiguous forms of one plane and two separate forms of two. */
    std::vector<Bad> all((2 * 1 + 2 * 2) * 3);
    size_t i = 0;
    for (const bool tiled : {false, true})
    {
        for (const uint16_t planar :
             {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
        {
            const Form form{tiled, planar};
            const uint16_t planes = planar == PLANARCONFIG_SEPARATE ? 2 : 1;
            for (uint16_t plane = 0; plane < planes; plane++)
            {
                for (const uint32_t chunk : {0U, 2U, perPlane(form) - 1})
                {
                    all.at(i++) = {form, chunk, plane};
                }
            }
        }
    }
    return all;
}

std::string badName(const testing::TestParamInfo<Bad> &info)
{
    return std::string(info.param.form.tiled ? "tiles" : "strips") +
           (info.param.form.planar == PLANARCONFIG_SEPARATE ? "Separate"
                                                            : "Contig") +
           std::to_string(info.param.chunk) + "of" +
           std::to_string(info.param.plane);
}

/* The rectangle of the strip or tile @p chunk of a plane. */
struct Area
{
    uint32_t left;
    uint32_t top;
    uint32_t width;
    uint32_t length;
};

Area areaOf(const Form &form, uint32_t chunk)
{
    if (!form.tiled)
    {
        return {0, chunk * 5, 40, 5};
    }
    const uint32_t left = (chunk % 3) * 16;
    const uint32_t top = (chunk / 3) * 16;
    return {left, top, left + 16 > 40 ? 40 - left : 16U,
            top + 16 > 20 ? 20 - top : 16U};
}

/* @p image with the samples of @p area set to 0: of the sample @p plane
 * alone, or of every sample when @p plane is below 0. */
Raster cleared(Raster image, const Area &area, int plane)
{
    for (uint32_t y = area.top; y < area.top + area.length; y++)
    {
        for (uint32_t x = area.left; x < area.left + area.width; x++)
        {
            for (uint16_t s = 0; s < image.samples; s++)
            {
                if (plane < 0 || plane == s)
                {
                    image.at(x, y, s) = 0;
                }
            }
        }
    }
    return image;
}

class TiffcropBadData : public testing::TestWithParam<Bad>
{
  protected:
    std::string input()
    {
        const Bad bad = GetParam();
        Layout layout =
            tiffcroptool::layoutOf(bad.form, toolsamples::ByteOrder::little);
        layout.badStrip =
            static_cast<int>(bad.plane * perPlane(bad.form) + bad.chunk);
        return files.image(image, layout);
    }

    Files files;
    const Raster image = noise(40, 20, 2, 8);
    const std::string out = files.other("out.tif");
};

TEST_P(TiffcropBadData, EndsTheRun)
{
    const Bad bad = GetParam();
    const Area area = areaOf(bad.form, bad.chunk);
    const bool separate = bad.form.planar == PLANARCONFIG_SEPARATE;
    const std::string in = input();
    const uint32_t number = bad.plane * perPlane(bad.form) + bad.chunk;
    std::string lines;
    std::string reader;
    if (!bad.form.tiled && !separate)
    {
        lines = said("", "Error reading strip " + std::to_string(number) +
                             " after 0 rows");
        reader = "contiguous strips";
    }
    else if (!bad.form.tiled)
    {
        lines = said(in, "Error, can't read strip " + std::to_string(number) +
                             " for sample " + std::to_string(bad.plane + 1));
        reader = "separate strips";
    }
    else if (!separate)
    {
        /* The column is given as the row, and the row as the column.
         * TODO(maintainer): cite the issue number once filed. */
        lines = in + ": Error, can't read tile at row " +
                std::to_string(area.left) + " col " + std::to_string(area.top) +
                ", Read -1 bytes of 512.\n";
        reader = "contiguous tiles";
    }
    else
    {
        lines = said(in, "Error, can't read tile for row " +
                             std::to_string(area.left) + " col " +
                             std::to_string(area.top) + ", sample " +
                             std::to_string(bad.plane));
        reader = "separate tiles";
    }
    lines += said("loadImage", "Unable to read " + reader + " into buffer") +
             said("main", "Unable to load source image");
    EXPECT_TRUE(failsToLoad({}, in, out, lines));
}

/* The strip or tile which cannot be read is left zero, except in the last
 * plane of separate strips: there the rows from that strip on are zero in
 * every plane.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(TiffcropBadData, IsPassedOverWithIgnore)
{
    const Bad bad = GetParam();
    const bool separate = bad.form.planar == PLANARCONFIG_SEPARATE;
    Area area = areaOf(bad.form, bad.chunk);
    int plane = separate ? bad.plane : -1;
    if (separate && !bad.form.tiled && bad.plane == 1)
    {
        area.length = 20 - area.top;
        plane = -1;
    }
    const std::string errors = converted({"-i", "-s"}, input(), out);
    EXPECT_TRUE(contains(errors, "Read error")) << errors;
    EXPECT_EQ(rasterOf(out), cleared(image, area, plane));
}

INSTANTIATE_TEST_SUITE_P(Forms, TiffcropBadData, testing::ValuesIn(badChunks()),
                         badName);

/* The strips of a contiguous image are reported twice over, the second time
 * with -1 as an unsigned number of bytes.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRead, IgnoredStripIsReportedWithAnUnsignedByteCount)
{
    Files files;
    Layout layout;
    layout.rowsPerStrip = 2;
    layout.badStrip = 1;
    const std::string in = files.image(grid(8, 6), layout);
    const std::string errors = converted({"-i"}, in, files.other("out.tif"));
    EXPECT_TRUE(contains(errors, ": Strip 2: read 18446744073709551615 bytes, "
                                 "strip size 16.\n"))
        << errors;
}

/* ------------------------------ sizes ----------------------------- */

/* A header alone: the sizes are those of its tags, and nothing of that size
 * is read or allocated. */
TEST(TiffcropRead, StripsWhoseSizesOverflowAreRefused)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the library refuses the file where sizes have 32 bits";
    }
    Files files;
    toolinputs::Image image;
    image.width = 4;
    image.length = 4;
    image.samples = 65535;
    image.bits = 64;
    image.rowsPerStrip = 1;
    image.data = toolinputs::Bytes(4);
    /* 4 strips of 4096 rows of 2^31 pixels. */
    image.entries = {
        toolinputs::longEntry(TIFFTAG_IMAGEWIDTH, {0x80000000U}),
        toolinputs::longEntry(TIFFTAG_IMAGELENGTH, {1U << 14}),
        toolinputs::longEntry(TIFFTAG_ROWSPERSTRIP, {1U << 12}),
        toolinputs::longEntry(TIFFTAG_STRIPOFFSETS, {8, 8, 8, 8}),
        toolinputs::longEntry(TIFFTAG_STRIPBYTECOUNTS, {4, 4, 4, 4})};
    const std::string in = written(files, image);
    const std::string out = files.other("out.tif");
    const ToolResult r = tiffcrop({}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said("loadImage", "Integer overflow when calculating buffer size")))
        << r.errors;
    EXPECT_FALSE(fileExists(out));
}

TEST(TiffcropRead, TilesWhoseSizesOverflowAreRefused)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the library refuses the file where sizes have 32 bits";
    }
    Files files;
    toolinputs::Image image;
    image.width = 16;
    image.length = 16;
    image.samples = 4;
    image.bits = 32;
    image.photometric = PHOTOMETRIC_RGB;
    image.tiled = true;
    image.data = toolinputs::Bytes(16);
    /* 16 tiles of 2^28 by 2^28 pixels of 16 bytes: 2^64 bytes. */
    const std::vector<uint32_t> offsets(16, 8);
    image.entries = {
        toolinputs::longEntry(TIFFTAG_IMAGEWIDTH, {1U << 30}),
        toolinputs::longEntry(TIFFTAG_IMAGELENGTH, {1U << 30}),
        toolinputs::longEntry(TIFFTAG_TILEWIDTH, {1U << 28}),
        toolinputs::longEntry(TIFFTAG_TILELENGTH, {1U << 28}),
        toolinputs::arrayEntry(TIFFTAG_TILEOFFSETS, TIFF_LONG, offsets),
        toolinputs::arrayEntry(TIFFTAG_TILEBYTECOUNTS, TIFF_LONG, offsets)};
    const std::string in = written(files, image);
    const std::string out = files.other("out.tif");
    const ToolResult r = tiffcrop({}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said("loadImage", "Integer overflow when calculating buffer size")))
        << r.errors;
    EXPECT_FALSE(fileExists(out));
}

/* The tiles of 2048 by 1024 pixels need a buffer of 2 MiB and 3 bytes. */
TEST(TiffcropRead, MemoryLimitRefusesATiledImage)
{
    Files files;
    Layout layout;
    layout.tileWidth = 1024;
    layout.tileLength = 1024;
    const std::string in = files.image(grid(2048, 1024), layout);
    const std::string out = files.other("out.tif");
    EXPECT_TRUE(failsToLoad(
        {"-k", "1"}, in, out,
        "MemoryLimitError: allocation of 2097155 bytes is forbidden. Limit is "
        "1048576.\n                  use -k option to change limit.\n" +
            said("loadImage", "Unable to allocate read buffer") +
            said("main", "Unable to load source image")));
}

/* ------------------------ depths and samples ------------------------ */

/* An image of 16 by 16 pixels of two samples of @p bits bits, in one strip
 * or tile to a plane. */
toolinputs::Image deep(uint16_t bits, bool tiled, uint16_t planar,
                       uint16_t samples = 2)
{
    toolinputs::Image image;
    image.width = 16;
    image.length = 16;
    image.bits = bits;
    image.samples = samples;
    image.planar = planar;
    image.tiled = tiled;
    image.data = toolinputs::Bytes(toolinputs::imageBytes(image), 0xA5);
    return image;
}

TEST(TiffcropDeepRefused, SeparatePlanesOfMoreThan56Bits)
{
    Files files;
    const std::string out = files.other("out.tif");
    for (const uint16_t bits : {uint16_t{57}, uint16_t{65}})
    {
        for (const bool tiled : {false, true})
        {
            SCOPED_TRACE(std::to_string(bits) + (tiled ? " tiles" : " strips"));
            const std::string reader = tiled ? "readSeparateTilesIntoBuffer"
                                             : "readSeparateStripsIntoBuffer";
            const std::string in =
                written(files, deep(bits, tiled, PLANARCONFIG_SEPARATE));
            EXPECT_TRUE(failsToLoad(
                {}, in, out,
                said(reader, "Unsupported bit depth: " + std::to_string(bits)) +
                    said("loadImage", std::string("Unable to read separate ") +
                                          (tiled ? "tiles" : "strips") +
                                          " into buffer") +
                    said("main", "Unable to load source image")));
        }
    }
}

/* Contiguous tiles of some depths are reported, and the run goes on: the
 * output is all zero.  Those run are 41 to 47, 49 to 55, 57 to 63 and 65 bits
 * with one sample (and 33 to 39 too with two); 40, 48, 56 and 64 bits are
 * copied.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropDeep, ContiguousTilesOfSomeDepthsAreWrittenAsZeros)
{
    Files files;
    const std::string out = files.other("out.tif");
    for (const uint16_t bits : {uint16_t{41}, uint16_t{57}, uint16_t{65}})
    {
        SCOPED_TRACE(bits);
        const toolinputs::Image image =
            deep(bits, true, PLANARCONFIG_CONTIG, 1);
        const std::string in = written(files, image);
        const std::string errors = converted({"-s"}, in, out);
        EXPECT_TRUE(contains(
            errors, said("readContigTilesIntoBuffer",
                         "Unsupported bit depth " + std::to_string(bits))))
            << errors;
        const std::vector<toolsamples::Bytes> strips = stored(out);
        ASSERT_EQ(strips.size(), 1U);
        /* Output observed from the tool: 16 rows of 16 samples of zero. */
        EXPECT_EQ(strips[0], toolsamples::Bytes(32 * size_t{bits}));
        EXPECT_NE(strips[0], image.data);
    }
}

TEST(TiffcropDeep, ContiguousTilesOfSixtyFourBitsAreCopied)
{
    Files files;
    const std::string out = files.other("out.tif");
    const toolinputs::Image image = deep(64, true, PLANARCONFIG_CONTIG, 1);
    EXPECT_EQ(converted({"-s"}, written(files, image), out), "");
    EXPECT_EQ(stored(out), std::vector<toolsamples::Bytes>{image.data});
}

/* Only the first 8 of the planes are read.  In each row of a strip or tile the
 * 8 samples of its pixels follow one another, so that the samples move and
 * zeros are left after them.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRead, NinthSeparatePlaneIsLeftOutAndTheRowsMove)
{
    Files files;
    const Raster image = noise(20, 5, 9, 8);
    for (const bool tiled : {false, true})
    {
        SCOPED_TRACE(tiled ? "tiles" : "strips");
        const std::string in = files.image(
            image, tiffcroptool::layoutOf({tiled, PLANARCONFIG_SEPARATE},
                                          toolsamples::ByteOrder::little));
        const std::string out = files.other("out.tif");
        converted({"-s", "-p", "contig"}, in, out);
        Raster expected = toolsamples::blank(20, 5, 9, 8);
        const uint32_t across = tiled ? 16 : 20;
        for (uint32_t y = 0; y < 5; y++)
        {
            for (uint32_t left = 0; left < 20; left += across)
            {
                size_t at = expected.index(left, y, 0);
                for (uint32_t x = left; x < 20 && x < left + across; x++)
                {
                    for (uint16_t s = 0; s < 8; s++)
                    {
                        expected.values.at(at++) = image.at(x, y, s);
                    }
                }
            }
        }
        EXPECT_EQ(rasterOf(out), expected);
    }
}

/* ------------------------ kinds of input ------------------------ */

TEST(TiffcropRead, FillOrderTwoIsReadAndKept)
{
    Files files;
    const Raster image = noise(20, 6, 1, 8);
    const std::string out = files.other("out.tif");
    for (const uint16_t compression :
         {uint16_t{COMPRESSION_NONE}, uint16_t{COMPRESSION_PACKBITS}})
    {
        if (!TIFFIsCODECConfigured(compression))
        {
            continue;
        }
        SCOPED_TRACE(compression);
        Layout layout;
        layout.compression = compression;
        layout.fillOrder = FILLORDER_LSB2MSB;
        const std::string in = files.image(image, layout);
        EXPECT_EQ(converted({}, in, out), "");
        EXPECT_EQ(shortTag(out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
        EXPECT_EQ(rasterOf(out), image);
        EXPECT_EQ(converted({"-f", "msb2lsb"}, in, out), "");
        EXPECT_EQ(shortTag(out, TIFFTAG_FILLORDER), FILLORDER_MSB2LSB);
        EXPECT_EQ(rasterOf(out), image);
    }
}

/* A JPEG input is decoded by the codec: what the output holds is what the
 * library decodes from the input. */
TEST(TiffcropRead, JpegStripsAndTilesAreDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "a JPEG input");
    Files files;
    const std::string out = files.other("out.tif");
    for (const uint16_t samples : {uint16_t{1}, uint16_t{3}})
    {
        for (const bool tiled : {false, true})
        {
            SCOPED_TRACE(std::to_string(samples) +
                         (tiled ? " tiles" : " strips"));
            Layout layout;
            layout.compression = COMPRESSION_JPEG;
            layout.rowsPerStrip = tiled ? 0 : 8;
            layout.tileWidth = tiled ? 16 : 0;
            layout.tileLength = tiled ? 16 : 0;
            const std::string in =
                files.image(noise(24, 20, samples, 8), layout);
            EXPECT_EQ(converted({"-c", "none", "-s"}, in, out), "");
            EXPECT_EQ(rasterOf(out), rasterOf(in));
        }
    }
}

/* The corpus image is one LogL pixel: the output holds the same samples,
 * compressed as the input. */
TEST(TiffcropRead, LogLuvImageKeepsItsCompression)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_SGILOG, "a LogLuv input");
    Files files;
    const std::string in = imagePath("logluv-3c-16b.tiff");
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{}, std::vector<std::string>{"-s"}})
    {
        converted(options, in, out);
        EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_SGILOG);
        EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_LOGLUV);
        EXPECT_EQ(sizes(out), "1x1");
        EXPECT_EQ(stored(out), stored(in));
    }
}

/* So does a section of it. */
TEST(TiffcropRead, LogLuvSectionKeepsItsCompression)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_SGILOG, "a LogLuv input");
    Files files;
    const std::string in = imagePath("logluv-3c-16b.tiff");
    const std::string out = files.other("out.tif");
    converted({"-S", "1:1", "-H", "72", "-V", "72"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_SGILOG);
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_LOGLUV);
    EXPECT_EQ(stored(out), stored(in));
}

/* Sections are refused with the same words as a whole image. */
TEST(TiffcropRead, LogLuvImageCannotBeRecompressed)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_SGILOG, "a LogLuv input");
    Files files;
    const std::string in = imagePath("logluv-3c-16b.tiff");
    const std::string out = files.other("out.tif");
    const std::string needs = "LogL and LogLuv source data require SGI_LOG or "
                              "SGI_LOG24 compression";
    const ToolResult whole = tiffcrop({"-c", "none"}, {in, out});
    EXPECT_EQ(whole.exitCode, 1) << whole.errors;
    EXPECT_TRUE(
        contains(whole.errors, said("writeCroppedImage", needs) +
                                   said("main", "Unable to write new image")))
        << whole.errors;
    const ToolResult sections = tiffcrop(
        {"-c", "none", "-S", "1:1", "-H", "72", "-V", "72"}, {in, out});
    EXPECT_EQ(sections.exitCode, 1) << sections.errors;
    EXPECT_TRUE(
        contains(sections.errors, said("writeSingleSection", needs) +
                                      said("writeImageSections",
                                           "Unable to write image section")))
        << sections.errors;
}

/* ------------------- places the sanitizers report ------------------- */

/* Convert one separate plane of @p bits bits in strips or tiles and require
 * the image which was read: what a fixed tool must write. */
void readsAPlane(uint16_t bits, bool tiled)
{
    Files files;
    const std::string out = files.other("out.tif");
    const Raster image = noise(35, 19, 1, bits);
    const std::string in = files.image(
        image, tiffcroptool::layoutOf({tiled, PLANARCONFIG_SEPARATE},
                                      toolsamples::ByteOrder::little));
    EXPECT_EQ(converted({"-s", "-p", "contig"}, in, out), "");
    EXPECT_EQ(rasterOf(out), image);
}

/*   tiffcrop -s -p contig in.tif out.tif
 * 14 bits (also 11, 13 and 15), strips.  tiffcrop.c:5662:62: runtime error:
 * unsigned integer overflow: 10 - 14 cannot be represented in type 'uint32_t'
 * (the count of a shift).
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropPlanes, DISABLED_FourteenBitsInStrips) { readsAPlane(14, false); }

/* The same in tiles: tiffcrop.c:6371:62.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropPlanes, DISABLED_FourteenBitsInTiles) { readsAPlane(14, true); }

/* 20 bits (also 19 and 21 to 23), tiles.  tiffcrop.c:6548:65: runtime error:
 * shift exponent 32 is too large for 32-bit type 'uint32_t'.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropPlanes, DISABLED_TwentyBitsInTiles) { readsAPlane(20, true); }

} // namespace
