/*
 * Tests of the images which tiff2ps (tools/tiff2ps.c) does not convert, of
 * the strips and tiles which cannot be read, and of the memory limit, -M,
 * which leaves a page without all of its data.
 */

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_codecs.h"
#include "tool_converter_inputs.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using convertertool::greyImage;
using convertertool::rgbImage;
using convertertool::tiledFileBytes;
using convertertool::truncated;
using tiff2psinputs::withExtra;
using toolinputs::Image;
using toolinputs::shortEntry;

Image plain(uint16_t photometric, uint16_t samples = 1, uint16_t bits = 8)
{
    Image image;
    image.photometric = photometric;
    image.samples = samples;
    image.bits = bits;
    return image;
}

struct Refused
{
    const char *name;
    Image image;
    const char *message;
    /* The levels which refuse it. */
    std::vector<std::string> levels;
};

inline void PrintTo(const Refused &value, std::ostream *out)
{
    *out << value.name;
}

std::vector<std::string> allLevels() { return {"-1", "-2", "-3"}; }

std::vector<Refused> refusals()
{
    return {
        {"ycbcr",
         convertertool::ycbcrImage(2, 2, ramp(12)),
         "Can not handle image with PhotometricInterpretation=YCbCr",
         {"-1"}},
        {"ycbcr_planes",
         []
         {
             Image image = convertertool::ycbcrImage(2, 2, ramp(12));
             image.planar = PLANARCONFIG_SEPARATE;
             return image;
         }(),
         "Can not handle image with PhotometricInterpretation=YCbCr",
         {"-1"}},
        {"alpha16",
         withExtra(plain(PHOTOMETRIC_RGB, 1, 16), 4, {EXTRASAMPLE_ASSOCALPHA}),
         "Can not handle 16-bit/sample RGB image with alpha", allLevels()},
        {"alpha4",
         withExtra(plain(PHOTOMETRIC_RGB, 1, 4), 4, {EXTRASAMPLE_ASSOCALPHA}),
         "Can not handle 4-bit/sample RGB image with alpha", allLevels()},
        {"logl", plain(PHOTOMETRIC_LOGL, 1, 16),
         "Can not handle LogL data with compression other than SGILog",
         allLevels()},
        {"logluv", plain(PHOTOMETRIC_LOGLUV, 3, 16),
         "Can not handle LogLuv data with compression other than SGILog",
         allLevels()},
        {"cielab", plain(PHOTOMETRIC_CIELAB, 3), "PhotometricInterpretation=8",
         allLevels()},
        {"icclab", plain(PHOTOMETRIC_ICCLAB, 3), "PhotometricInterpretation=9",
         allLevels()},
        {"itulab", plain(PHOTOMETRIC_ITULAB, 3), "PhotometricInterpretation=10",
         allLevels()},
        {"mask", plain(PHOTOMETRIC_MASK, 1), "PhotometricInterpretation=4",
         allLevels()},
        {"cfa", plain(PHOTOMETRIC_CFA, 1), "PhotometricInterpretation=32803",
         allLevels()},
        {"bits3", plain(PHOTOMETRIC_MINISBLACK, 1, 3),
         "Can not handle 3-bit/sample image", allLevels()},
        {"bits5", plain(PHOTOMETRIC_MINISBLACK, 1, 5),
         "Can not handle 5-bit/sample image", allLevels()},
        {"bits12", plain(PHOTOMETRIC_MINISBLACK, 1, 12),
         "Can not handle 12-bit/sample image", allLevels()},
        {"bits32", plain(PHOTOMETRIC_MINISBLACK, 1, 32),
         "Can not handle 32-bit/sample image", allLevels()},
        {"rgb2", plain(PHOTOMETRIC_RGB, 2),
         "Can not handle RGB image with 2 colour samples (SamplesPerPixel=2, "
         "ExtraSamples=0)",
         allLevels()},
        {"rgb_two_extra", withExtra(plain(PHOTOMETRIC_RGB, 1), 4, {0, 0}),
         "Can not handle RGB image with 2 colour samples (SamplesPerPixel=4, "
         "ExtraSamples=2)",
         allLevels()},
        {"cmyk3", plain(PHOTOMETRIC_SEPARATED, 3),
         "Can not handle CMYK image with 3 colour samples", allLevels()},
        {"palette_extra",
         []
         {
             Image image = withExtra(plain(PHOTOMETRIC_PALETTE), 1, {0});
             image.entries.push_back(convertertool::colourMapEntry(
                 convertertool::rampMap(1, 1, 1, 256)));
             return image;
         }(),
         "Can not handle palette image with 0 colour samples", allLevels()},
        {"grey_extra", withExtra(plain(PHOTOMETRIC_MINISBLACK), 1, {0}),
         "Can not handle greyscale image with 0 colour samples "
         "(SamplesPerPixel=1, ExtraSamples=1)",
         allLevels()},
        {"ycbcr_extra",
         withExtra(plain(PHOTOMETRIC_YCBCR, 1), 3, {0}),
         "Can not handle YCbCr image with 2 colour samples",
         {"-2", "-3"}},
    };
}

class Tiff2PsImageRefused : public testing::TestWithParam<Refused>
{
};

/* An image which is refused ends the run with usage and status 1, after the
 * header and without a page. */
TEST_P(Tiff2PsImageRefused, IsRefused)
{
    const Refused &refused = GetParam();
    for (const std::string &level : refused.levels)
    {
        Files files;
        const ToolResult result =
            tiff2ps({level}, {files.write({refused.image})});
        EXPECT_EQ(result.exitCode, 1) << level;
        EXPECT_TRUE(contains(result.errors, refused.message))
            << level << ": " << result.errors;
        EXPECT_TRUE(contains(result.errors, kUsageLine)) << level;
        EXPECT_TRUE(contains(result.output, "%!PS-Adobe-3.0")) << level;
        EXPECT_FALSE(contains(result.output, "%%Page:")) << level;
    }
}

INSTANTIATE_TEST_SUITE_P(Kinds, Tiff2PsImageRefused,
                         testing::ValuesIn(refusals()),
                         [](const testing::TestParamInfo<Refused> &info)
                         { return std::string(info.param.name); });

/*
 * Strips which cannot be read.  The inputs have one row to a strip and the
 * strip which is bad has an offset past the end of the file.
 */

struct Bad
{
    const char *name;
    int strip; /* of 5 */
};

inline void PrintTo(const Bad &value, std::ostream *out) { *out << value.name; }

const Bad kBad[] = {{"first", 0}, {"middle", 2}, {"last", 4}};

class Tiff2PsBadStrip : public testing::TestWithParam<Bad>
{
};

INSTANTIATE_TEST_SUITE_P(Strips, Tiff2PsBadStrip, testing::ValuesIn(kBad),
                         [](const testing::TestParamInfo<Bad> &info)
                         { return std::string(info.param.name); });

/* A run over @p image with @p options, which succeeds although it says
 * something on standard error.
 * TODO(maintainer): cite the issue number once filed. */
ToolResult failedRun(const std::vector<std::string> &options,
                     const Image &image)
{
    Files files;
    const ToolResult result = tiff2ps(options, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.errors.empty());
    EXPECT_TRUE(contains(result.output, "showpage\n")) << result.output;
    return result;
}

/* Grey at level 1: the strips before the bad one are written, a message is
 * printed and the page is closed. */
TEST_P(Tiff2PsBadStrip, GreyAtLevelOne)
{
    const int bad = GetParam().strip;
    const ToolResult result =
        failedRun({}, truncated(greyImage(4, 5, ramp(20)), bad));
    EXPECT_TRUE(contains(result.errors, "Can't read strip.")) << result.errors;
    EXPECT_EQ(dataOf(level1Of(result.output)),
              part(ramp(20), 0, static_cast<size_t>(bad) * 4));
}

/* RGB at level 1 says only what the library says. */
TEST_P(Tiff2PsBadStrip, RgbAtLevelOne)
{
    const int bad = GetParam().strip;
    const ToolResult result =
        failedRun({}, truncated(rgbImage(2, 5, ramp(30)), bad));
    EXPECT_EQ(dataOf(level1Of(result.output)),
              part(ramp(30), 0, static_cast<size_t>(bad) * 6));
}

/* A palette image at level 1: rows of two colours. */
TEST_P(Tiff2PsBadStrip, PaletteAtLevelOne)
{
    const int bad = GetParam().strip;
    Image image = convertertool::paletteImage(
        2, 5, convertertool::rampMap(257, 257, 257, 65536), ramp(10));
    const ToolResult result = failedRun({}, truncated(image, bad));
    Bytes expected(static_cast<size_t>(bad) * 6);
    for (size_t i = 0; i < expected.size(); i++)
    {
        expected[i] = ramp(10)[i / 3];
    }
    EXPECT_EQ(dataOf(level1Of(result.output)), expected);
}

/* Separate planes at level 1: the rows before, and then the planes of the
 * bad row before the bad one.  The bad strip is that of the last plane of
 * the row. */
TEST_P(Tiff2PsBadStrip, PlanesAtLevelOne)
{
    const int row = GetParam().strip;
    /* 4 by 5 pixels: strips of one row, 5 to a plane. */
    Image image = rgbImage(2, 5, ramp(30), PLANARCONFIG_SEPARATE);
    const ToolResult result = failedRun({}, truncated(image, 10 + row));
    const Bytes planes = convertertool::toPlanes(ramp(30), 3);
    Bytes expected(static_cast<size_t>(row) * 6 + 4);
    for (size_t i = 0; i < expected.size(); i++)
    {
        const size_t r = i / 6;
        const size_t plane = (i % 6) / 2;
        expected[i] = planes[plane * 10 + r * 2 + i % 2];
    }
    EXPECT_EQ(dataOf(level1Of(result.output)), expected);
}

/* Levels 2 and 3 write an empty block for the bad strip and go on. */
TEST_P(Tiff2PsBadStrip, LevelTwoGoesOnWithAnEmptyBlock)
{
    const int bad = GetParam().strip;
    for (const bool ascii85 : {false, true})
    {
        const ToolResult result =
            failedRun(ascii85 ? std::vector<std::string>{"-2"}
                              : std::vector<std::string>{"-2", "-8"},
                      truncated(greyImage(4, 5, ramp(20)), bad));
        EXPECT_TRUE(contains(result.errors,
                             "Can't read strip " + std::to_string(bad) + "."))
            << result.errors;
        const Level2Image image = level2Of(result.output, ascii85);
        std::vector<Bytes> expected(5);
        for (size_t i = 0; i < expected.size(); i++)
        {
            if (static_cast<int>(i) != bad)
            {
                expected[i] = part(ramp(20), i * 4, 4);
            }
        }
        EXPECT_EQ(image.chunks, expected) << ascii85;
    }
}

/* A bad strip of a 16-bit image: nothing to swap, and status 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsBadStripSixteen, LevelTwoWritesAnEmptyBlock)
{
    Files files;
    const std::string input = files.other("in.tif");
    tifftest::writeBytes(
        input, toolinputs::fileBytes({truncated(
                   greyImage(2, 2, ramp(8), PHOTOMETRIC_MINISBLACK, 16), 1)}));
    const ToolResult result = tiff2ps({"-2", "-8"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Can't read strip 1."))
        << result.errors;
    /* the first strip, its samples swapped */
    EXPECT_EQ(level2Of(result.output, false).chunks,
              (std::vector<Bytes>{{8, 1, 22, 15}, {}}));
}

/* The same for tiles.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsBadTile, LevelTwoGoesOnWithAnEmptyBlock)
{
    for (const int bad : {0, 1, 2})
    {
        Files files;
        const std::string input = files.other("in.tif");
        tifftest::writeBytes(
            input, tiledFileBytes(greyImage(16, 48, ramp(768)), 16, 16, bad));
        const ToolResult result = tiff2ps({"-2", "-8"}, {input});
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_TRUE(contains(result.errors,
                             "Can't read tile " + std::to_string(bad) + "."))
            << result.errors;
        const Level2Image image = level2Of(result.output, false);
        std::vector<Bytes> expected(3);
        for (size_t i = 0; i < expected.size(); i++)
        {
            if (static_cast<int>(i) != bad)
            {
                expected[i] = part(ramp(768), i * 256, 256);
            }
        }
        EXPECT_EQ(image.chunks, expected) << bad;
    }
}

/* Strips whose byte counts are all zero, in a compressed image, have no
 * buffer: the allocation of 0 bytes fails, and level 1 follows "exec" as it
 * does past the memory limit.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsBadStripCount, ZeroBytesFallBackToLevelOne)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    Image image = greyImage(4, 4, Bytes());
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS}),
                     toolinputs::longEntry(TIFFTAG_STRIPBYTECOUNTS, {0, 0})};
    image.rowsPerStrip = 2;
    const ToolResult result = failedRun({"-2", "-8"}, image);
    EXPECT_TRUE(contains(result.errors, "Can't alloc 0 bytes for strips"))
        << result.errors;
    EXPECT_TRUE(contains(result.output, "\nexec\n%ImageData: 4 4 8 1 0 1 2 "
                                        "\"image\"\n"))
        << result.output;
    EXPECT_EQ(dataOf(level1Of(result.output)), Bytes());
}

/* A LogL image of two samples to a pixel is accepted, but the codec refuses
 * to decode it: the dictionary of two colour samples has no /Decode, and the
 * page has no data.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsBadLogL, TwoSamplesHaveNoDecodeArray)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_SGILOG, "SGILog");
    Image image = plain(PHOTOMETRIC_LOGL, 2, 16);
    image.data = Bytes(16);
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_SGILOG})};
    const ToolResult result = failedRun({"-2", "-8"}, image);
    EXPECT_TRUE(contains(result.errors, "can not handle LogL image"))
        << result.errors;
    EXPECT_FALSE(contains(result.output, "/Decode")) << result.output;
    EXPECT_EQ(level2Of(result.output, false).chunks,
              std::vector<Bytes>{Bytes()});
}

/*
 * The memory limit of -M, 1 MiB here.
 */

/* A run over @p image with -M 1 and @p options, which succeeds and says that
 * an allocation was refused. */
ToolResult limitedRun(std::vector<std::string> options, const Image &image)
{
    options.resize(options.size() + 2);
    options[options.size() - 2] = "-M";
    options[options.size() - 1] = "1";
    Files files;
    const ToolResult result = tiff2ps(options, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "MemoryLimitError")) << result.errors;
    return result;
}

struct Wide
{
    const char *name;
    uint32_t width;
    uint16_t samples;
    uint16_t photometric;
    uint16_t planar;
};

inline void PrintTo(const Wide &value, std::ostream *out)
{
    *out << value.name;
}

class Tiff2PsRowOverTheLimit : public testing::TestWithParam<Wide>
{
};

/* Level 1 reads rows of 8-bit contiguous and separate RGB and palette images
 * into a buffer of a row; refused, the page has its procedures and no
 * data.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Tiff2PsRowOverTheLimit, HasNoData)
{
    const Wide &wide = GetParam();
    Image image;
    image.width = wide.width;
    image.length = 1;
    image.samples = wide.samples;
    image.photometric = wide.photometric;
    image.planar = wide.planar;
    if (wide.photometric == PHOTOMETRIC_PALETTE)
    {
        image.entries = {convertertool::colourMapEntry(
            convertertool::rampMap(257, 257, 257, 65536))};
    }
    const ToolResult result = limitedRun({}, image);
    EXPECT_TRUE(contains(result.errors, "No space for scanline buffer"))
        << result.errors;
    EXPECT_EQ(dataOf(level1Of(result.output)), Bytes());
    EXPECT_TRUE(contains(result.output, "showpage\n"));
}

INSTANTIATE_TEST_SUITE_P(
    Kinds, Tiff2PsRowOverTheLimit,
    testing::Values(
        Wide{"rgb", 400000, 3, PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG},
        Wide{"planes", 1100000, 3, PHOTOMETRIC_RGB, PLANARCONFIG_SEPARATE},
        Wide{"palette", 1100000, 1, PHOTOMETRIC_PALETTE, PLANARCONFIG_CONTIG}),
    [](const testing::TestParamInfo<Wide> &info)
    { return std::string(info.param.name); });

/* @p image whose single strip has, after its samples, zeros up to 2 MiB, so
 * that the strip in the file is over the limit and the decoded one is not. */
Image padded(Image image, const Bytes &samples)
{
    image.data = Bytes(size_t{2} * 1024 * 1024);
    std::copy(samples.begin(), samples.end(), image.data.begin());
    return image;
}

/* When levels 2 and 3 cannot allocate for the strips, they have written the
 * colour space, the dictionary and "exec", and the page goes on as level 1
 * after them, which the interpreter cannot read.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLimitedLevelTwo, FallsBackToLevelOneAfterExec)
{
    for (const bool ascii85 : {false, true})
    {
        const ToolResult result =
            limitedRun(ascii85 ? std::vector<std::string>{"-2"}
                               : std::vector<std::string>{"-2", "-8"},
                       padded(greyImage(4, 2, {}), ramp(8)));
        EXPECT_TRUE(
            contains(result.errors, "Can't alloc 2097152 bytes for strips"))
            << result.errors;
        EXPECT_TRUE(contains(result.output, "\nexec\n%ImageData: 4 2 8 1 0 1 "
                                            "2 \"image\"\n"))
            << result.output;
        const Level1Image image = level1Of(result.output);
        if (ascii85)
        {
            EXPECT_EQ(pstool::decodeAscii85(image.data),
                      std::optional<Bytes>(ramp(8)));
        }
        else
        {
            EXPECT_EQ(image.data.back(), '\n');
            EXPECT_EQ(dataOf(image), ramp(8));
            EXPECT_TRUE(contains(image.data, ">\n"));
        }
        EXPECT_TRUE(contains(result.output, "showpage\n"));
    }
}

/* The level 1 which follows mats associated alpha and inverts MinIsWhite,
 * and names imagemask with -m.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLimitedLevelTwo, FallbackMatsAndInverts)
{
    const Bytes pairs = {10, 255, 100, 200, 5, 128, 0, 0};
    const Image alpha = withExtra(padded(greyImage(4, 1, {}), pairs), 2,
                                  {EXTRASAMPLE_ASSOCALPHA});
    for (const bool ascii85 : {false, true})
    {
        const ToolResult result =
            limitedRun(ascii85 ? std::vector<std::string>{"-2"}
                               : std::vector<std::string>{"-2", "-8"},
                       alpha);
        const Level1Image image = level1Of(result.output);
        const std::optional<Bytes> data =
            ascii85 ? pstool::decodeAscii85(image.data)
                    : std::optional<Bytes>(dataOf(image));
        EXPECT_EQ(data, std::optional<Bytes>({10, 155, 132, 255})) << ascii85;
    }
    const ToolResult mask = limitedRun(
        {"-2", "-m"},
        padded(greyImage(16, 1, {}, PHOTOMETRIC_MINISWHITE, 1), {0x0F, 0xF1}));
    const Level1Image image = level1Of(mask.output);
    EXPECT_EQ(image.banner, "%ImageData: 16 1 1 1 0 1 2 \"imagemask\"");
    EXPECT_EQ(image.op, "imagemask");
    EXPECT_EQ(pstool::decodeAscii85(image.data),
              std::optional<Bytes>({0xF0, 0x0E}));
}

/* The fallback of a tiled image reads no data; the message is of tiles.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLimitedLevelTwo, FallbackOfATiledImageHasNoData)
{
    Image image = padded(greyImage(16, 16, {}), ramp(256));
    image.tiled = true;
    const ToolResult result = limitedRun({"-2", "-8"}, image);
    EXPECT_TRUE(contains(result.errors, "Can't alloc 2097152 bytes for tiles"))
        << result.errors;
    EXPECT_EQ(dataOf(level1Of(result.output)), Bytes());
}

/* A YCbCr image has no level 1, so the fallback writes a blank line.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLimitedLevelTwo, FallbackOfYcbcrWritesNothing)
{
    const ToolResult result = limitedRun(
        {"-2", "-8"}, padded(convertertool::ycbcrImage(2, 2, {}), ramp(12)));
    EXPECT_TRUE(contains(result.output, "\nexec\n\nend\n")) << result.output;
}

/* The buffer of the ASCII85 text is one and a half times the strip and is
 * refused too, both by level 2 and by the level 1 which follows it: the page
 * has procedures and no data.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsLimitedLevelTwo, Ascii85BufferOverTheLimit)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    Image image = greyImage(1000, 800, Bytes(800000));
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
    const ToolResult result = limitedRun({"-2"}, image);
    EXPECT_EQ(tifftest::countOf(result.errors,
                                "Cannot allocate ASCII85 encoding buffer."),
              2u)
        << result.errors;
    EXPECT_TRUE(contains(result.output, "\nexec\n%ImageData: 1000 800 8 1 0 1 "
                                        "2 \"image\"\n"))
        << result.output;
    EXPECT_EQ(level1Of(result.output).data, "\n");
    EXPECT_TRUE(contains(result.output, "showpage\n"));
}

} // namespace
