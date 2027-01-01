/*
 * Black-box tests of how tiffcrop writes an image: strips and tiles,
 * contiguous and separate, sections, the compression of the input and that
 * asked for, the refusals of the codecs, and writes which fail.
 */

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_inputs.h"
#include "tool_runner.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcropinputs::noise;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::ExportDir;
using tiffcroptool::Files;
using tiffcroptool::longTag;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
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

/* -------------------------- writes which fail -------------------------- */

/* A run whose writes stop at @p limit bytes, which the output passes: status
 * 1 and the messages @p lines among those on standard error. */
testing::AssertionResult writeFails(const std::vector<std::string> &args,
                                    size_t limit, const std::string &lines)
{
    const ToolResult r =
        tifftest::runToolWithFileSizeLimit("tiffcrop", args, limit);
    if (r.signalled || r.exitCode != 1 || !contains(r.errors, lines))
    {
        return testing::AssertionFailure()
               << "expected status 1 and " << lines << "\n"
               << tifftest::internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

#define SKIP_UNLESS_WRITES_CAN_FAIL()                                          \
    do                                                                         \
    {                                                                          \
        if (!tifftest::canLimitFileSize())                                     \
            GTEST_SKIP() << "file sizes cannot be limited";                    \
    } while (0)

/* An image of 64 by 64 pixels of 3 samples in strips of 16 rows: 12288 bytes,
 * 3072 a strip and 1024 a strip of one plane. */
class TiffcropFailedWrite : public testing::Test
{
  protected:
    std::string input()
    {
        Layout layout;
        layout.rowsPerStrip = 16;
        return files.image(resolvedImage, resolved(layout));
    }

    Files files;
    const Raster resolvedImage = grid(64, 64, 3);
    const std::string out = files.other("out.tif");
};

/* The partial output is left behind. */
TEST_F(TiffcropFailedWrite, OfAStripOrTile)
{
    SKIP_UNLESS_WRITES_CAN_FAIL();
    struct Case
    {
        std::vector<std::string> options;
        std::string lines;
    };
    const std::string tail = said("main", "Unable to write new image");
    const std::string strip = said(out, "Error, can't write strip 0");
    const Case cases[] = {
        {{"-s"},
         strip + said("", "Unable to write contiguous strip data for page 0") +
             tail},
        {{"-p", "separate"},
         said(out, "Error, can't write strip 2") +
             said("", "Unable to write separate strip data for page 0") + tail},
        {{"-t", "-w", "32", "-l", "32"},
         said("writeBufferToContigTiles", "Cannot write tile at 0 0") +
             said("", "Unable to write contiguous tile data for page 0") +
             tail},
        {{"-t", "-w", "32", "-l", "32", "-p", "separate"},
         said("writeBufferToseparateTiles",
              "Cannot write tile at 0 0 sample 2") +
             said("", "Unable to write separate tile data for page 0") + tail},
    };
    const std::string in = input();
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.options.front() + " " + c.options.back());
        EXPECT_TRUE(writeFails(tiffcroptool::joined(c.options, {in, out}), 2500,
                               c.lines));
        EXPECT_TRUE(fileExists(out));
    }
}

/* The strips are written and the directory after them is not. */
TEST_F(TiffcropFailedWrite, OfTheDirectory)
{
    SKIP_UNLESS_WRITES_CAN_FAIL();
    const std::string in = files.image(grid(64, 64), {}, "grey.tif");
    EXPECT_TRUE(writeFails({in, out}, 8 + 4096,
                           said("", "Failed to write IFD for page number 0") +
                               said("main", "Unable to write new image")));
}

/* A section ends the run at once, with exit(). */
TEST_F(TiffcropFailedWrite, OfASection)
{
    SKIP_UNLESS_WRITES_CAN_FAIL();
    const std::string in = input();
    EXPECT_TRUE(writeFails(
        {"-S", "1:1", in, out}, 2500,
        said("writeSingleSection", "Unable to write image data") +
            said("writeImageSections", "Unable to write image section")));
}

/* The failed directory of a section is reported by the library alone. */
TEST_F(TiffcropFailedWrite, OfTheDirectoryOfASection)
{
    SKIP_UNLESS_WRITES_CAN_FAIL();
    const std::string in = files.image(grid(64, 64), resolved(), "grey.tif");
    EXPECT_TRUE(writeFails(
        {"-S", "1:1", in, out}, 8 + 4096,
        said("writeImageSections", "Unable to write image section")));
}

/* The selections of each export mode. */
TEST_F(TiffcropFailedWrite, OfSelections)
{
    SKIP_UNLESS_WRITES_CAN_FAIL();
    const std::string in = input();
    for (const std::string &mode : tiffcroptool::exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        EXPECT_TRUE(writeFails(
            {"-e", mode, "-z", "1,1,64,64:1,1,64,64", in, dir.path("o.tif")},
            2500,
            said("writeRegions", "Unable to write new image") +
                said("main", "Unable to write new image selections")));
    }
}

/* --------------------------- tile sizes --------------------------- */

/* A tile size which is no multiple of 16 is refused by the library when the
 * tool sets it, which the tool does not notice until it writes.
 * See issue #1324. */
TEST(TiffcropWriters, TileWidthWhichTheLibraryRefuses)
{
    Files files;
    const std::string in = files.image(grid(32, 32));
    const std::string out = files.other("out.tif");
    const std::string refused = "Bad value 17 for \"TileWidth\" tag";

    ToolResult r = tiffcrop({"-t", "-w", "17", "-l", "16"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(r.errors, refused)) << r.errors;
    EXPECT_TRUE(contains(
        r.errors, said("writeBufferToContigTiles",
                       "Tile size, tile row size, tile width, or tile length "
                       "is zero")))
        << r.errors;

    r = tiffcrop({"-t", "-w", "17", "-l", "16", "-p", "separate"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(r.errors, refused)) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said("writeBufferToSeparateTiles",
             "Unable to extract data to tile for row 0, col 0 sample 0") +
            said("", "Unable to write separate tile data for page 0")))
        << r.errors;

    r = tiffcrop({"-t", "-w", "16", "-l", "17"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(r.errors, "Bad value 17 for \"TileLength\" tag"))
        << r.errors;
    EXPECT_TRUE(contains(
        r.errors, said("writeBufferToContigTiles",
                       "Tile size, tile row size, tile width, or tile length "
                       "is zero")))
        << r.errors;

    r = tiffcrop({"-t", "-w", "16", "-l", "17", "-p", "separate"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(r.errors, said("writeBufferToseparateTiles",
                                        "Cannot write tile at 0 0 sample 0")))
        << r.errors;

    /* Neither size set: the writers return rather than exit. */
    r = tiffcrop({"-t", "-w", "17", "-l", "17"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors, said("", "Unable to write contiguous tile data for page 0")))
        << r.errors;
    r = tiffcrop({"-t", "-w", "17", "-l", "17", "-p", "separate"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors, said("", "Unable to write separate tile data for page 0")))
        << r.errors;
}

/* Rows per strip which a separate strip cannot be sized for.  -r is taken for
 * a tiled input. */
TEST(TiffcropWriters, RowsPerStripTooManyForASeparateStrip)
{
    Files files;
    Layout layout;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    const std::string in = files.image(grid(32, 32), layout);
    const std::string out = files.other("out.tif");
    const ToolResult r =
        tiffcrop({"-s", "-r", "4294967294", "-p", "separate"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said(out, "Error, uint32_t overflow when computing rowsperstrip * "
                  "bytes_per_sample * (width + 1)")))
        << r.errors;
}

/* A tile of 1024 by 1024 bytes and 3 more is past the limit of 1 MiB. */
TEST(TiffcropWriters, MemoryLimitRefusesASeparateTile)
{
    Files files;
    const std::string in = files.image(grid(8, 8));
    const ToolResult r = tiffcrop(
        {"-t", "-w", "1024", "-l", "1024", "-p", "separate", "-k", "1"},
        {in, files.other("out.tif")});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        "MemoryLimitError: allocation of 1048579 bytes is forbidden. Limit is "
        "1048576.\n                  use -k option to change limit.\n" +
            said("", "Unable to write separate tile data for page 0")))
        << r.errors;
}

/* A separate strip is assembled in a buffer of rows * (width + 1) bytes:
 * here twice the image.  The input is compressed so that it stays one strip,
 * and to a small part of its size, which the library reads into a buffer of
 * its own where it does not map the file. */
TEST(TiffcropWriters, MemoryLimitRefusesASeparateStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "the input");
    Files files;
    Layout layout;
    layout.compression = COMPRESSION_ADOBE_DEFLATE;
    const std::string in =
        files.image(toolsamples::blank(1, 700000, 1, 8), layout);
    const ToolResult r = tiffcrop({"-c", "none", "-p", "separate", "-k", "1"},
                                  {in, files.other("out.tif")});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        "MemoryLimitError: allocation of 1400003 bytes is forbidden. Limit is "
        "1048576.\n                  use -k option to change limit.\n" +
            said("", "Unable to write separate strip data for page 0")))
        << r.errors;
}

/* Samples of more than 56 bits are copied whole, and not split into planes or
 * tiles. */
TEST(TiffcropWriters, DepthWhichCannotBeSplit)
{
    Files files;
    toolinputs::Image image;
    image.width = 16;
    image.length = 16;
    image.bits = 63;
    image.data = toolinputs::Bytes(toolinputs::imageBytes(image), 0xA5);
    const std::string in = files.write(toolinputs::fileBytes({image}));
    const std::string out = files.other("out.tif");
    const std::string depth = "Unsupported bit depth: 63";
    ToolResult r = tiffcrop({"-s", "-p", "separate"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said("extractContigSamplesToBuffer", depth) +
            said("", "Unable to write separate strip data for page 0")))
        << r.errors;
    r = tiffcrop({"-t", "-w", "16", "-l", "16"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors, said("extractContigSamplesToTileBuffer", depth) +
                      said("writeBufferToContigTiles",
                           "Unable to extract data to tile for row 0, col 0")))
        << r.errors;
    r = tiffcrop({"-t", "-w", "16", "-l", "16", "-p", "separate"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said("writeBufferToSeparateTiles",
             "Unable to extract data to tile for row 0, col 0 sample 0")))
        << r.errors;
}

/* -------------------------- codec refusals -------------------------- */

/* A command which writes nothing but a partial file, with the messages
 * @p lines among those on standard error. */
testing::AssertionResult codecRefuses(const std::vector<std::string> &options,
                                      const std::string &in,
                                      const std::string &out,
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

TEST(TiffcropWriters, JpegRefusesDepthsAndColourMaps)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "the output");
    Files files;
    const std::string out = files.other("out.tif");
    const std::string bilevel =
        files.image(noise(16, 16, 1, 1), resolved(), "bilevel.tif");
    Layout palette;
    palette.photometric = PHOTOMETRIC_PALETTE;
    palette.entries = {toolinputs::arrayEntry(
        TIFFTAG_COLORMAP, TIFF_SHORT, std::vector<uint32_t>(768, 0x1234))};
    const std::string mapped =
        files.image(grid(16, 16), resolved(palette), "palette.tif");
    Layout mask;
    mask.photometric = PHOTOMETRIC_MASK;
    const std::string holdout =
        files.image(noise(16, 16, 1, 1), resolved(mask), "mask.tif");

    struct Case
    {
        const std::string &in;
        const char *text;
    };
    const Case cases[] = {
        {bilevel, "JPEG compression requires 8 or 12 bits per sample"},
        {mapped, "JPEG compression cannot be used with palette image data"},
        {holdout, "JPEG compression cannot be used with mask image data"},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.text);
        EXPECT_TRUE(codecRefuses({"-c", "jpeg"}, c.in, out,
                                 said("writeCroppedImage", c.text) +
                                     said("main", "Unable to write new "
                                                  "image")));
        EXPECT_TRUE(codecRefuses(
            {"-c", "jpeg", "-S", "1:1"}, c.in, out,
            said("writeSingleSection", c.text) +
                said("writeImageSections", "Unable to write image section")));
    }
}

/* The message about sections names writeCroppedImage too. */
TEST(TiffcropWriters, FaxRefusesMoreThanOneBit)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "the output");
    Files files;
    const std::string out = files.other("out.tif");
    const std::string in = files.image(grid(16, 16), resolved());
    const std::string refusal =
        said("writeCroppedImage",
             "Group 3/4 compression is not usable with bps > 1");
    for (const char *scheme : {"g3", "g4"})
    {
        SCOPED_TRACE(scheme);
        EXPECT_TRUE(
            codecRefuses({"-c", scheme}, in, out,
                         refusal + said("main", "Unable to write new image")));
        EXPECT_TRUE(
            codecRefuses({"-c", scheme, "-S", "1:1"}, in, out,
                         refusal + said("writeImageSections",
                                        "Unable to write image section")));
    }
}

/* The strips keep the rows of those of the input, which the codec does not
 * take when they are not a multiple of 8.
 * See issue #1324. */
TEST(TiffcropWriters, JpegKeepsStripRowsWhichItCannotWrite)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "the output");
    Files files;
    Layout layout;
    layout.rowsPerStrip = 5;
    const std::string in = files.image(grid(16, 16), layout);
    const std::string out = files.other("out.tif");
    EXPECT_TRUE(codecRefuses(
        {"-c", "jpeg"}, in, out,
        said("JPEGSetupEncode", "RowsPerStrip must be multiple of 8 for JPEG") +
            said(out, "Error, can't write strip 0")));
}

/* ------------------------ compression in and out ------------------------ */

struct Scheme
{
    uint16_t compression;
    const char *name;
    bool tiled;
    uint16_t bits;
};

void PrintTo(const Scheme &scheme, std::ostream *out)
{
    *out << scheme.name << (scheme.tiled ? " tiles" : " strips");
}

std::vector<Scheme> schemes()
{
    static const Scheme all[] = {
        {COMPRESSION_PACKBITS, "PackBits", false, 8},
        {COMPRESSION_LZW, "Lzw", false, 8},
        {COMPRESSION_ADOBE_DEFLATE, "Deflate", false, 8},
        {COMPRESSION_LZMA, "Lzma", false, 8},
        {COMPRESSION_ZSTD, "Zstd", false, 8},
        {COMPRESSION_CCITTFAX3, "Fax3", false, 1},
        {COMPRESSION_CCITTFAX4, "Fax4", false, 1},
    };
    std::vector<Scheme> both(2 * std::size(all));
    for (size_t i = 0; i < both.size(); i++)
    {
        both[i] = all[i / 2];
        both[i].tiled = i % 2 != 0;
    }
    return both;
}

class TiffcropInputScheme : public testing::TestWithParam<Scheme>
{
};

/* With no -c the output takes the scheme of the input. */
TEST_P(TiffcropInputScheme, IsKept)
{
    const Scheme scheme = GetParam();
    SKIP_WITHOUT_CODEC(scheme.compression, scheme.name);
    Files files;
    Layout layout;
    layout.compression = scheme.compression;
    layout.rowsPerStrip = scheme.tiled ? 0 : 16;
    layout.tileWidth = scheme.tiled ? 32 : 0;
    layout.tileLength = scheme.tiled ? 32 : 0;
    const Raster image = noise(40, 40, 1, scheme.bits);
    const std::string out = files.other("out.tif");
    EXPECT_EQ(converted({}, files.image(image, layout), out), "");
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), scheme.compression);
    EXPECT_EQ(rasterOf(out), image);
}

std::string schemeName(const testing::TestParamInfo<Scheme> &info)
{
    return std::string(info.param.name) +
           (info.param.tiled ? "Tiles" : "Strips");
}

INSTANTIATE_TEST_SUITE_P(Schemes, TiffcropInputScheme,
                         testing::ValuesIn(schemes()), schemeName);

/* The predictor of the input is kept, and so it is under -c lzw and zip. */
TEST(TiffcropWriters, PredictorOfTheInputIsKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "the input");
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "the input");
    Files files;
    const Raster image = noise(20, 12, 3, 8);
    const std::string out = files.other("out.tif");
    for (const uint16_t compression :
         {uint16_t{COMPRESSION_LZW}, uint16_t{COMPRESSION_ADOBE_DEFLATE}})
    {
        SCOPED_TRACE(compression);
        Layout layout;
        layout.compression = compression;
        layout.predictor = PREDICTOR_HORIZONTAL;
        const std::string in = files.image(image, resolved(layout));
        const std::string scheme =
            compression == COMPRESSION_LZW ? "lzw" : "zip";
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{},
              std::vector<std::string>{"-c", scheme},
              std::vector<std::string>{"-S", "1:1"}})
        {
            EXPECT_EQ(converted(options, in, out), "");
            EXPECT_EQ(shortTag(out, TIFFTAG_PREDICTOR), PREDICTOR_HORIZONTAL);
            EXPECT_EQ(rasterOf(out), image);
        }
    }
}

/* So are the options of Group 3, unless -c gives its own. */
TEST(TiffcropWriters, Group3OptionsOfTheInputAreKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "the input");
    Files files;
    const Raster image = noise(32, 16, 1, 1);
    Layout layout;
    layout.compression = COMPRESSION_CCITTFAX3;
    layout.group3Options = GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS;
    const std::string in = files.image(image, resolved(layout));
    const std::string out = files.other("out.tif");
    struct Case
    {
        std::vector<std::string> options;
        uint32_t expected;
    };
    for (const Case &c :
         {Case{{}, 5}, Case{{"-S", "1:1"}, 5}, Case{{"-c", "g3:1d"}, 0},
          Case{{"-c", "g3:1d", "-S", "1:1"}, 0}})
    {
        EXPECT_EQ(converted(c.options, in, out), "");
        EXPECT_EQ(longTag(out, TIFFTAG_GROUP3OPTIONS), c.expected);
        EXPECT_EQ(rasterOf(out), image);
    }
}

/* ------------------------------ sections ------------------------------ */

struct Written
{
    const char *name;
    std::vector<std::string> options;
    const char *form;
    uint16_t compression;
};

void PrintTo(const Written &written, std::ostream *out)
{
    *out << written.name;
}

std::vector<Written> sectionForms()
{
    return {
        {"Strips", {"-s"}, "strips contig", COMPRESSION_NONE},
        {"SeparateStrips",
         {"-s", "-p", "separate"},
         "strips separate",
         COMPRESSION_NONE},
        {"Tiles",
         {"-t", "-w", "16", "-l", "16"},
         "tiles contig",
         COMPRESSION_NONE},
        {"TilesOfTheLibrary", {"-t"}, "tiles contig", COMPRESSION_NONE},
        {"SeparateTiles",
         {"-t", "-w", "16", "-l", "16", "-p", "separate"},
         "tiles separate",
         COMPRESSION_NONE},
        {"Lzw", {"-c", "lzw:2"}, "strips contig", COMPRESSION_LZW},
        {"Deflate", {"-c", "zip"}, "strips contig", COMPRESSION_ADOBE_DEFLATE},
        {"PackBits", {"-c", "packbits"}, "strips contig", COMPRESSION_PACKBITS},
        {"Jpeg", {"-c", "jpeg:rgb"}, "strips contig", COMPRESSION_JPEG},
        {"JpegInYCbCr", {"-c", "jpeg"}, "strips contig", COMPRESSION_JPEG},
        {"FillOrder", {"-f", "lsb2msb"}, "strips contig", COMPRESSION_NONE},
    };
}

class TiffcropSectionForm : public testing::TestWithParam<Written>
{
};

/* A section of the whole image, written in each form. */
TEST_P(TiffcropSectionForm, HoldsTheImage)
{
    const Written &want = GetParam();
    SKIP_WITHOUT_CODEC(want.compression, want.name);
    Files files;
    const Raster image = noise(32, 24, 3, 8);
    Layout layout;
    /* JPEG in YCbCr takes strips of a multiple of 16 rows. */
    layout.rowsPerStrip = 16;
    const std::string in = files.image(image, resolved(layout));
    const std::string out = files.other("out.tif");
    converted(tiffcroptool::joined({"-S", "1:1"}, want.options), in, out);
    EXPECT_EQ(tiffcroptool::formOf(out), want.form);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), want.compression);
    if (std::string(want.name) == "FillOrder")
    {
        EXPECT_EQ(shortTag(out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    }
    if (std::string(want.name) == "JpegInYCbCr")
    {
        EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    }
    /* JPEG loses some of the samples. */
    if (want.compression != COMPRESSION_JPEG)
    {
        EXPECT_EQ(rasterOf(out), image);
    }
}

std::string writtenName(const testing::TestParamInfo<Written> &info)
{
    return info.param.name;
}

INSTANTIATE_TEST_SUITE_P(Forms, TiffcropSectionForm,
                         testing::ValuesIn(sectionForms()), writtenName);

/* A tiled input gives strips of as many rows as the library chooses, no more
 * than the section has. */
TEST(TiffcropWriters, SectionsOfATiledInputInStrips)
{
    Files files;
    const Raster image = noise(32, 24, 1, 8);
    Layout layout;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    const std::string in = files.image(image, resolved(layout));
    const std::string out = files.other("out.tif");
    EXPECT_EQ(converted({"-s", "-S", "1:1"}, in, out), "");
    EXPECT_EQ(tiffcroptool::formOf(out), "strips contig");
    EXPECT_EQ(longTag(out, TIFFTAG_ROWSPERSTRIP), 24U);
    EXPECT_EQ(rasterOf(out), image);
}

/* -r 4294967295 is one strip, whatever the section has. */
TEST(TiffcropWriters, SectionsOfATiledInputInOneStrip)
{
    Files files;
    const Raster image = noise(32, 24, 1, 8);
    Layout layout;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    const std::string in = files.image(image, resolved(layout));
    const std::string out = files.other("out.tif");
    EXPECT_EQ(converted({"-s", "-r", "4294967295", "-S", "1:1"}, in, out), "");
    EXPECT_EQ(longTag(out, TIFFTAG_ROWSPERSTRIP), 24U);
    EXPECT_EQ(rasterOf(out), image);
}

/* -c jpeg:rgb of YCbCr labels the output RGB. */
TEST(TiffcropWriters, JpegInRgbOfAYCbCrImage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "the output");
    Files files;
    Layout layout;
    layout.photometric = PHOTOMETRIC_YCBCR;
    layout.entries = {toolinputs::shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1})};
    const std::string in = files.image(noise(16, 16, 3, 8), resolved(layout));
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{}, std::vector<std::string>{"-S", "1:1"}})
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        converted(tiffcroptool::joined({"-c", "jpeg:rgb"}, options), in, out);
        EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    }
}

/* With no -c a JPEG input gives sections in JPEG again. */
TEST(TiffcropWriters, SectionsOfAJpegImage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "the input");
    Files files;
    Layout layout;
    layout.compression = COMPRESSION_JPEG;
    layout.rowsPerStrip = 8;
    const std::string in = files.image(noise(32, 24, 1, 8), resolved(layout));
    const std::string out = files.other("out.tif");
    EXPECT_EQ(converted({"-S", "1:1"}, in, out), "");
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(tiffcroptool::sizes(out), "32x24");
}

} // namespace
