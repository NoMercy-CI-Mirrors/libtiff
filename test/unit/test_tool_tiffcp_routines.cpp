/*
 * Black-box tests of the tiffcp command-line tool: the choice of copy
 * routine (tiffcp_pickCopyFunc) and what each routine does with good input, a
 * bias image, unreadable input, a failing output and a low memory limit.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include "tif_config.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"
#include "tool_tiffcp_image.h"

using tiffcptool::Image;
using tiffcptool::Pixels;
using tiffcptool::pointPastEnd;
using tiffcptool::readImage;
using tiffcptool::runTiffcp;
using tiffcptool::samplesAre;
using tiffcptool::writeImage;
using tifftest::contains;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ScratchFiles;
using tifftest::ToolResult;

namespace
{

/* The bias of every pixel is small for 8 bit samples, and large enough for
 * the wider samples that some differences are clamped to 0. */
uint32_t biasValue(uint32_t x, uint32_t y, unsigned bps)
{
    return tiffcptool::sampleValue(x + 3, y + 1, 2, bps) / 2;
}

void writeBias(const std::string &path, const Image &source,
               int missingStrile = -1)
{
    Image img = source;
    img.spp = 1;
    img.planar = PLANARCONFIG_CONTIG;
    img.tiled = false;
    tiffcptool::TiffPtr tif = tiffcptool::openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    tiffcptool::setImageTags(tif.get(), img);
    /* writePixels() stores sampleValue(); store the bias values instead. */
    const size_t rowBytes = (static_cast<size_t>(img.width) * img.bps + 7) / 8;
    uint32_t strip = 0;
    for (uint32_t y0 = 0; y0 < img.length; y0 += img.rowsPerStrip, strip++)
    {
        const uint32_t rows = img.length - y0 < img.rowsPerStrip
                                  ? img.length - y0
                                  : img.rowsPerStrip;
        std::vector<uint8_t> buf(rowBytes * rows);
        for (uint32_t j = 0; j < rows; j++)
        {
            for (uint32_t x = 0; x < img.width; x++)
            {
                tiffcptool::putSample(buf.data() + rowBytes * j, x, img.bps,
                                      biasValue(x, y0 + j, img.bps));
            }
        }
        if (missingStrile != static_cast<int>(strip))
        {
            const tmsize_t size = static_cast<tmsize_t>(buf.size());
            ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), strip, buf.data(), size),
                      size);
        }
    }
}

/* ------------------------------ layouts ------------------------------- */

struct Route
{
    bool inTiled;
    uint16_t inPlanar;
    bool outTiled;
    uint16_t outPlanar;
    /* Whether the output has the chunks of the input: tiffcp_pickCopyFunc's
     * "bychunk". */
    bool sameChunks;
};

struct Depth
{
    uint16_t bps;
    uint16_t spp;
};

const Depth kDepths[] = {{8, 1},  {8, 3},  {16, 1}, {16, 3},
                         {32, 1}, {32, 3}, {1, 1},  {4, 3}};

/* The input layout of @p route and the arguments which give its output
 * layout.  The image edges cut tiles and strips short, but for the cases
 * where the chunks must match. */
Image routeInput(const Route &route, const Depth &depth,
                 std::vector<std::string> &args)
{
    Image in;
    in.bps = depth.bps;
    in.spp = depth.spp;
    in.planar = route.inPlanar;
    in.tiled = route.inTiled;
    args = {"-c", "none", "-p",
            route.outPlanar == PLANARCONFIG_CONTIG ? "contig" : "separate"};
    auto tiles = [&args](const char *w, const char *l)
    { args.insert(args.end(), {"-t", "-w", w, "-l", l}); };
    if (!route.inTiled && !route.outTiled)
    {
        args.emplace_back("-s");
        if (!route.sameChunks)
        {
            args.insert(args.end(), {"-r", "5"});
        }
    }
    else if (!route.inTiled)
    {
        if (route.sameChunks)
        {
            in.width = 48;
            in.length = 32;
            tiles("48", "32");
        }
        else
        {
            tiles("16", "16");
        }
    }
    else if (route.outTiled)
    {
        tiles(route.sameChunks ? "16" : "32", route.sameChunks ? "16" : "32");
    }
    else
    {
        args.emplace_back("-s");
        if (route.sameChunks)
        {
            in.width = 32;
            in.tileWidth = 32;
            args.insert(args.end(), {"-r", "16"});
        }
        else
        {
            args.insert(args.end(), {"-r", "7"});
        }
    }
    return in;
}

/* The diagnostic with which tiffcp refuses @p route for @p depth, or an
 * empty string when it copies the image. */
std::string refusal(const Route &route, const Depth &depth, bool bias)
{
    const bool crossed = route.inPlanar != route.outPlanar;
    if (crossed && depth.bps != 8 && depth.spp > 1)
    {
        return "Cannot handle different planar configuration w/ "
               "bits/sample != 8";
    }
    const bool strips = !route.inTiled && !route.outTiled;
    if (bias && !strips)
    {
        return "Cannot handle tiled configuration w/bias image";
    }
    if (strips)
    {
        if (route.inPlanar == PLANARCONFIG_CONTIG && !crossed && bias)
        {
            if (depth.spp > 1)
            {
                return "as it has >1 Sample/Pixel";
            }
            return depth.bps == 1 ? "No support for biasing 1 bit pixels" : "";
        }
        /* See issue #1323.  A single
         * sample has one layout, yet 16, 32 and 1 bit images cannot change
         * the PlanarConfiguration tag from strips to strips. */
        if (crossed && depth.bps != 8)
        {
            return "Error, can only handle BitsPerSample=8 in ";
        }
        return "";
    }
    /* The other routes go through a buffer of the whole image. */
    const bool wholeBytes = depth.bps % 8 == 0;
    if (route.inPlanar == PLANARCONFIG_SEPARATE && !wholeBytes)
    {
        if (route.inTiled)
        {
            return "Error, cannot handle BitsPerSample that is not a multiple "
                   "of 8";
        }
        if (depth.spp > 1)
        {
            return "Error, cannot handle BitsPerSample=4 with 3 samples/pixel";
        }
    }
    if (route.outPlanar == PLANARCONFIG_SEPARATE && !wholeBytes)
    {
        return "Error, cannot handle BitsPerSample that is not a multiple of 8";
    }
    return "";
}

class TiffcpRoutine : public testing::TestWithParam<
                          std::tuple<bool, uint16_t, bool, uint16_t, bool>>
{
};

TEST_P(TiffcpRoutine, CopiesOrRefusesEveryDepth)
{
    const Route route{std::get<0>(GetParam()), std::get<1>(GetParam()),
                      std::get<2>(GetParam()), std::get<3>(GetParam()),
                      std::get<4>(GetParam())};
    const std::string tag =
        std::string("tool_tiffcp_route_") + (route.inTiled ? "t" : "s") +
        std::to_string(route.inPlanar) + (route.outTiled ? "t" : "s") +
        std::to_string(route.outPlanar) + (route.sameChunks ? "y" : "n");
    ScratchFiles scratch;
    const std::string inPath = scratch.add(tag + "_in.tif");
    const std::string biasPath = scratch.add(tag + "_bias.tif");
    const std::string outPath = scratch.add(tag + "_out.tif");

    for (const Depth &depth : kDepths)
    {
        std::vector<std::string> options;
        const Image in = routeInput(route, depth, options);
        ASSERT_NO_FATAL_FAILURE(writeImage(inPath, in));
        ASSERT_NO_FATAL_FAILURE(writeBias(biasPath, in));
        struct Variant
        {
            bool ignore;
            bool bias;
        };
        const Variant variants[] = {
            {false, false}, {true, false}, {false, true}, {true, true}};
        /* -i and -b together for one depth. */
        const size_t count = depth.bps == 8 && depth.spp == 1 ? 4 : 3;
        for (size_t v = 0; v < count; v++)
        {
            const Variant &variant = variants[v];
            SCOPED_TRACE(std::to_string(depth.bps) + " bit, " +
                         std::to_string(depth.spp) + " sample(s)" +
                         (variant.ignore ? ", -i" : "") +
                         (variant.bias ? ", -b" : ""));
            std::vector<std::string> args = options;
            if (variant.ignore)
            {
                args.emplace_back("-i");
            }
            if (variant.bias)
            {
                args.insert(args.end(), {"-b", biasPath});
            }
            args.insert(args.end(), {inPath, outPath});
            const ToolResult r = runTiffcp(args);
            const std::string refused = refusal(route, depth, variant.bias);
            if (!refused.empty())
            {
                EXPECT_TRUE(failsWith(r, 1, refused));
                EXPECT_FALSE(fileExists(outPath));
                continue;
            }
            ASSERT_EQ(r.exitCode, 0) << r.errors;
            EXPECT_EQ(r.errors, "");
            Pixels got;
            ASSERT_NO_FATAL_FAILURE(readImage(outPath, got));
            EXPECT_EQ(got.layout.tiled, route.outTiled);
            EXPECT_EQ(got.layout.planar, route.outPlanar);
            /* See issue #1323.  -b is
             * ignored, without a diagnostic, unless both the input and the
             * output are contiguous. */
            const bool subtracted = variant.bias &&
                                    route.inPlanar == PLANARCONFIG_CONTIG &&
                                    route.outPlanar == PLANARCONFIG_CONTIG;
            EXPECT_TRUE(samplesAre(
                got, in, [&](uint32_t x, uint32_t y)
                { return subtracted ? biasValue(x, y, in.bps) : 0U; },
                [](uint32_t, uint32_t, uint32_t) { return false; }));
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Table, TiffcpRoutine,
    testing::Combine(testing::Bool(),
                     testing::Values(uint16_t{PLANARCONFIG_CONTIG},
                                     uint16_t{PLANARCONFIG_SEPARATE}),
                     testing::Bool(),
                     testing::Values(uint16_t{PLANARCONFIG_CONTIG},
                                     uint16_t{PLANARCONFIG_SEPARATE}),
                     testing::Bool()),
    [](const testing::TestParamInfo<TiffcpRoutine::ParamType> &info)
    {
        auto layout = [](bool tiled, uint16_t planar)
        {
            return std::string(planar == PLANARCONFIG_CONTIG ? "Contig"
                                                             : "Separate") +
                   (tiled ? "Tiles" : "Strips");
        };
        return layout(std::get<0>(info.param), std::get<1>(info.param)) + "To" +
               layout(std::get<2>(info.param), std::get<3>(info.param)) +
               (std::get<4>(info.param) ? "SameChunks" : "NewChunks");
    });

/* ------------------------------- bias --------------------------------- */

/* The bias image is rewound for each input image. */
TEST(TiffcpBias, IsSubtractedFromEveryImage)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_bias_pages_in.tif");
    const std::string bias = scratch.add("tool_tiffcp_bias_pages_bias.tif");
    const std::string out = scratch.add("tool_tiffcp_bias_pages_out.tif");
    Image img;
    img.bps = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
    ASSERT_NO_FATAL_FAILURE(writeBias(bias, img));
    tiffcptool::runTiffcpOk({"-b", bias, in, in, out});
    for (tdir_t d = 0; d < 2; d++)
    {
        Pixels got;
        ASSERT_NO_FATAL_FAILURE(readImage(out, got, d));
        EXPECT_TRUE(samplesAre(
            got, img,
            [](uint32_t x, uint32_t y) { return biasValue(x, y, 16); },
            [](uint32_t, uint32_t, uint32_t) { return false; }))
            << d;
    }
}

/* -b accepts an image number, after the file name. */
TEST(TiffcpBias, ImageNumberSelectsTheBias)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_bias_pick_in.tif");
    const std::string bias = scratch.add("tool_tiffcp_bias_pick_bias.tif");
    const std::string out = scratch.add("tool_tiffcp_bias_pick_out.tif");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
    ASSERT_NO_FATAL_FAILURE(writeImage(bias, img));
    {
        tiffcptool::TiffPtr tif = tiffcptool::openTiff(bias, "a");
        ASSERT_NE(tif, nullptr);
        Image dim = img;
        tiffcptool::setImageTags(tif.get(), dim);
        std::vector<uint8_t> row(img.width, 1);
        for (uint32_t y = 0; y < img.length; y++)
        {
            ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1);
        }
    }
    tiffcptool::runTiffcpOk({"-b", bias + ",1", in, out});
    Pixels got;
    ASSERT_NO_FATAL_FAILURE(readImage(out, got));
    EXPECT_TRUE(samplesAre(
        got, img, [](uint32_t, uint32_t) { return 1U; },
        [](uint32_t, uint32_t, uint32_t) { return false; }));
}

TEST(TiffcpBias, UnsuitableBiasImagesAreRefused)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_bias_bad_in.tif");
    const std::string grey = scratch.add("tool_tiffcp_bias_bad_grey.tif");
    const std::string tiled = scratch.add("tool_tiffcp_bias_bad_tiled.tif");
    const std::string rgb = scratch.add("tool_tiffcp_bias_bad_rgb.tif");
    const std::string narrow = scratch.add("tool_tiffcp_bias_bad_narrow.tif");
    const std::string shortImage =
        scratch.add("tool_tiffcp_bias_bad_short.tif");
    const std::string deep = scratch.add("tool_tiffcp_bias_bad_deep.tif");
    const std::string four = scratch.add("tool_tiffcp_bias_bad_four.tif");
    const std::string out = scratch.add("tool_tiffcp_bias_bad_out.tif");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
    ASSERT_NO_FATAL_FAILURE(writeImage(grey, img));
    Image other = img;
    other.tiled = true;
    ASSERT_NO_FATAL_FAILURE(writeImage(tiled, other));
    other = img;
    other.spp = 3;
    ASSERT_NO_FATAL_FAILURE(writeImage(rgb, other));
    other = img;
    other.width = 39;
    ASSERT_NO_FATAL_FAILURE(writeImage(narrow, other));
    other = img;
    other.length = 36;
    ASSERT_NO_FATAL_FAILURE(writeImage(shortImage, other));
    other = img;
    other.bps = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(deep, other));
    other = img;
    other.bps = 4;
    ASSERT_NO_FATAL_FAILURE(writeImage(four, other));

    EXPECT_TRUE(failsWith(runTiffcp({"-b", grey, "-b", grey, in, out}), 1,
                          "Only 1 bias image may be specified"));
    EXPECT_TRUE(failsWith(runTiffcp({"-b", tiled, in, out}), 1,
                          "Bias image must be organized in strips"));
    EXPECT_TRUE(failsWith(runTiffcp({"-b", rgb, in, out}), 1,
                          "Bias image must be monochrome"));
    EXPECT_TRUE(failsWith(runTiffcp({"-b", grey + ",4", in, out}), 1,
                          grey + ",4 not found!"));
    EXPECT_TRUE(
        failsWith(runTiffcp({"-b", "tool_tiffcp_bias_no_such.tif", in, out}), 1,
                  "tool_tiffcp_bias_no_such.tif"));
    EXPECT_FALSE(fileExists(out));
    for (const std::string &bias : {narrow, shortImage, deep})
    {
        const ToolResult r = runTiffcp({"-b", bias, in, out});
        EXPECT_TRUE(failsWith(r, 1, "Bias image " + bias + ",0"));
        EXPECT_TRUE(contains(r.errors, "is not the same size as " + in + ",0"))
            << r.errors;
        EXPECT_FALSE(fileExists(out));
    }
    EXPECT_TRUE(failsWith(runTiffcp({"-b", four, four, out}), 1,
                          "No support for biasing 4 bit pixels"));
    EXPECT_FALSE(fileExists(out));
}

/* See issue #1323.  SamplesPerPixel
 * defaults to 1, but a bias image without the tag is not "monochrome". */
TEST(TiffcpBias, BiasWithoutSamplesPerPixelIsRefused)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_bias_nospp_in.tif");
    const std::string bias = scratch.add("tool_tiffcp_bias_nospp_bias.tif");
    const std::string out = scratch.add("tool_tiffcp_bias_nospp_out.tif");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
    {
        tiffcptool::TiffPtr tif = tiffcptool::openTiff(bias, "w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif.get(), TIFFTAG_IMAGEWIDTH, img.width);
        TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, img.length);
        TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
        TIFFSetField(tif.get(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        std::vector<uint8_t> row(img.width);
        for (uint32_t y = 0; y < img.length; y++)
        {
            ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1);
        }
    }
    EXPECT_TRUE(failsWith(runTiffcp({"-b", bias, in, out}), 1,
                          "Bias image must be monochrome"));
}

/* ----------------------------- -i ------------------------------------- */

struct Unreadable
{
    const char *name;
    bool inTiled;
    uint16_t inPlanar;
    uint16_t spp;
    std::vector<std::string> options;
    const char *diagnostic;
};

/* One case for each place which reads the input. */
std::vector<Unreadable> unreadableCases()
{
    return {
        {"contigByRow",
         false,
         PLANARCONFIG_CONTIG,
         1,
         {"-r", "5"},
         "Error, can't read scanline 8"},
        {"decodedStrips",
         false,
         PLANARCONFIG_CONTIG,
         1,
         {},
         "Error, can't read strip 1"},
        {"separateByRow",
         false,
         PLANARCONFIG_SEPARATE,
         3,
         {},
         "Error, can't read scanline 8"},
        {"contigToSeparate",
         false,
         PLANARCONFIG_CONTIG,
         3,
         {"-p", "separate"},
         "Error, can't read scanline 8"},
        {"separateToContig",
         false,
         PLANARCONFIG_SEPARATE,
         3,
         {"-p", "contig"},
         "Error, can't read scanline 8"},
        {"contigStripsBuffer",
         false,
         PLANARCONFIG_CONTIG,
         1,
         {"-t", "-w", "16", "-l", "16"},
         "Error, can't read scanline 8"},
        {"separateStripsBuffer",
         false,
         PLANARCONFIG_SEPARATE,
         3,
         {"-t", "-w", "16", "-l", "16"},
         "Error, can't read scanline 8"},
        {"contigTilesBuffer",
         true,
         PLANARCONFIG_CONTIG,
         1,
         {"-s"},
         "Error, can't read tile at 16 0"},
        {"separateTilesBuffer",
         true,
         PLANARCONFIG_SEPARATE,
         3,
         {"-s"},
         "Error, can't read tile at 16 0, sample 0"},
    };
}

/* Whether the pixel is in the chunk which pointPastEnd() makes unreadable:
 * the second tile, or the second strip.
 *
 * The function is kept out of line for Visual C++.  Inlined into the loops
 * of the test below, the Release build of Visual Studio 2022 (compiler
 * 19.44) takes column 16 of row 20 of a tiled image to be in the tile of
 * rows 0 to 15, and the test then expects 0 there; out of line, and with
 * Visual Studio 2026, the answer is right. */
#if defined(_MSC_VER) && !defined(__clang__)
#define TIFFCP_TEST_NOINLINE __declspec(noinline)
#else
#define TIFFCP_TEST_NOINLINE
#endif

TIFFCP_TEST_NOINLINE bool inUnreadableChunk(bool tiled, uint32_t x, uint32_t y)
{
    if (tiled)
    {
        return y < 16 && x >= 16 && x < 32;
    }
    return y >= 8 && y < 16;
}

TEST(TiffcpIgnore, UnreadableStripOrTileStopsTheCopyWithoutDashI)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_ignore_in.tif");
    const std::string out = scratch.add("tool_tiffcp_ignore_out.tif");
    for (const Unreadable &c : unreadableCases())
    {
        SCOPED_TRACE(c.name);
        Image img;
        img.tiled = c.inTiled;
        img.planar = c.inPlanar;
        img.spp = c.spp;
        ASSERT_NO_FATAL_FAILURE(writeImage(in, img, 1));
        std::vector<std::string> args = c.options;
        args.insert(args.end(), {in, out});
#if defined(HAVE_MMAP) || defined(USE_WIN32_FILEIO)
        /* As writeImage() leaves it, with offset and byte count 0, the
         * strile is refused where the library maps the file. */
        EXPECT_TRUE(failsWith(runTiffcp(args), 1, c.diagnostic));
        EXPECT_FALSE(fileExists(out));
#endif
        ASSERT_NO_FATAL_FAILURE(pointPastEnd(in, 1));
        EXPECT_TRUE(failsWith(runTiffcp(args), 1, c.diagnostic));
        EXPECT_FALSE(fileExists(out));

        args.insert(args.begin(), "-i");
        const ToolResult r = runTiffcp(args);
        ASSERT_EQ(r.exitCode, 0) << r.errors;
        /* The library clears the buffer of a read which fails, so the
         * samples of the unreadable chunk are 0.  With separate planes the
         * chunk belongs to the first sample only. */
        Pixels got;
        ASSERT_NO_FATAL_FAILURE(readImage(out, got));
        for (uint32_t y = 0; y < img.length; y++)
        {
            for (uint32_t x = 0; x < img.width; x++)
            {
                for (uint32_t sample = 0; sample < img.spp; sample++)
                {
                    const bool unread =
                        inUnreadableChunk(c.inTiled, x, y) &&
                        (c.inPlanar != PLANARCONFIG_SEPARATE || sample == 0);
                    const uint32_t want =
                        unread ? 0U
                               : tiffcptool::sampleValue(x, y, sample, img.bps);
                    ASSERT_EQ(got.at(x, y, sample), want)
                        << "sample " << sample << " at column " << x << ", row "
                        << y << (unread ? ", in" : ", outside")
                        << " the unreadable chunk; " << img.bps
                        << " bits, output " << got.layout.width << " by "
                        << got.layout.length;
                }
            }
        }
    }
}

TEST(TiffcpIgnore, UnreadableScanlinesWithABiasImage)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_ignore_bias_in.tif");
    const std::string bad = scratch.add("tool_tiffcp_ignore_bias_bad.tif");
    const std::string bias = scratch.add("tool_tiffcp_ignore_bias.tif");
    const std::string badBias = scratch.add("tool_tiffcp_ignore_bias2.tif");
    const std::string out = scratch.add("tool_tiffcp_ignore_bias_out.tif");
    Image img;
    ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
    ASSERT_NO_FATAL_FAILURE(writeImage(bad, img, 1));
    ASSERT_NO_FATAL_FAILURE(writeBias(bias, img));
    ASSERT_NO_FATAL_FAILURE(writeBias(badBias, img, 1));

    EXPECT_TRUE(failsWith(runTiffcp({"-b", bias, bad, out}), 1,
                          bad + ": Error, can't read scanline 8"));
    EXPECT_FALSE(fileExists(out));
    /* See issue #1323.  The diagnostic
     * for the bias image names the input. */
    EXPECT_TRUE(failsWith(runTiffcp({"-b", badBias, in, out}), 1,
                          in + ": Error, can't read biased scanline 8"));
    EXPECT_FALSE(fileExists(out));
    /* An unread scanline of the input is 0, which no bias can lower; one
     * of the bias image subtracts nothing. */
    Pixels got;
    ASSERT_EQ(runTiffcp({"-i", "-b", bias, bad, out}).exitCode, 0);
    ASSERT_NO_FATAL_FAILURE(readImage(out, got));
    for (uint32_t y = 0; y < img.length; y++)
    {
        for (uint32_t x = 0; x < img.width; x++)
        {
            const uint32_t value = tiffcptool::sampleValue(x, y, 0, 8);
            const uint32_t less = biasValue(x, y, 8);
            const uint32_t want =
                (y >= 8 && y < 16) || value < less ? 0U : value - less;
            ASSERT_EQ(got.at(x, y, 0), want) << x << "," << y;
        }
    }
    ASSERT_EQ(runTiffcp({"-i", "-b", badBias, in, out}).exitCode, 0);
    ASSERT_NO_FATAL_FAILURE(readImage(out, got));
    EXPECT_TRUE(samplesAre(
        got, img, [](uint32_t x, uint32_t y)
        { return y >= 8 && y < 16 ? 0U : biasValue(x, y, 8); },
        [](uint32_t, uint32_t, uint32_t) { return false; }));
}

/* --------------------------- failing output --------------------------- */

struct Writer
{
    const char *name;
    bool inTiled;
    uint16_t planar;
    bool bias;
    std::vector<std::string> options;
    const char *diagnostic;
};

/* One case for each place which writes the output. */
std::vector<Writer> writerCases()
{
    return {
        {"contigByRow",
         false,
         PLANARCONFIG_CONTIG,
         false,
         {"-r", "5"},
         "Error, can't write scanline"},
        {"biased",
         false,
         PLANARCONFIG_CONTIG,
         true,
         {},
         "Error, can't write scanline"},
        {"decodedStrips",
         false,
         PLANARCONFIG_CONTIG,
         false,
         {},
         "Error, can't write strip"},
        {"separateByRow",
         false,
         PLANARCONFIG_SEPARATE,
         false,
         {},
         "Error, can't write scanline"},
        {"contigToSeparate",
         false,
         PLANARCONFIG_CONTIG,
         false,
         {"-p", "separate"},
         "Error, can't write scanline"},
        {"separateToContig",
         false,
         PLANARCONFIG_SEPARATE,
         false,
         {"-p", "contig"},
         "Error, can't write scanline"},
        {"contigStripsWriter",
         true,
         PLANARCONFIG_CONTIG,
         false,
         {"-s"},
         "Error, can't write strip"},
        {"separateStripsWriter",
         true,
         PLANARCONFIG_SEPARATE,
         false,
         {"-s"},
         "Error, can't write strip"},
        {"contigTilesWriter",
         false,
         PLANARCONFIG_CONTIG,
         false,
         {"-t", "-w", "16", "-l", "16"},
         "Error, can't write tile at"},
        {"separateTilesWriter",
         false,
         PLANARCONFIG_SEPARATE,
         false,
         {"-t", "-w", "16", "-l", "16"},
         "Error, can't write tile at"},
    };
}

TEST(TiffcpWriteFailure, EveryWriterReportsAFailedWrite)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_full_route_in.tif");
    const std::string bias = scratch.add("tool_tiffcp_full_route_bias.tif");
    const std::string out = scratch.add("tool_tiffcp_full_route_out.tif");
    for (const Writer &c : writerCases())
    {
        SCOPED_TRACE(c.name);
        Image img;
        img.width = 64;
        img.length = 64;
        img.spp = c.bias ? 1 : 3;
        img.tiled = c.inTiled;
        img.planar = c.planar;
        ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
        std::vector<std::string> args = {"-c", "none"};
        args.insert(args.end(), c.options.begin(), c.options.end());
        if (c.bias)
        {
            ASSERT_NO_FATAL_FAILURE(writeBias(bias, img));
            args.insert(args.end(), {"-b", bias});
        }
        args.insert(args.end(), {in, out});
        EXPECT_TRUE(tifftest::reportsFailedWrites("tiffcp", args, out));
        tiffcptool::runTiffcpOk(args);
        const size_t half = tiffcptool::readFile(out).size() / 2;
        std::remove(out.c_str());
        EXPECT_TRUE(
            failsWith(tifftest::runToolWithFileSizeLimit("tiffcp", args, half),
                      1, c.diagnostic));
        EXPECT_FALSE(fileExists(out));
    }
}

/* ---------------------------- memory limit ---------------------------- */

/* A row of more than 1 MiB, for the routines which copy by scanline or
 * strip. */
TEST(TiffcpMemoryLimit, ScanlineAndStripBuffersAreLimited)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_limit_wide_in.tif");
    const std::string bias = scratch.add("tool_tiffcp_limit_wide_bias.tif");
    const std::string out = scratch.add("tool_tiffcp_limit_wide_out.tif");
    Image img;
    img.width = 1100000;
    img.length = 2;
    img.rowsPerStrip = 1;
    struct Case
    {
        uint16_t planar;
        bool bias;
        std::vector<std::string> options;
    };
    const Case cases[] = {
        {PLANARCONFIG_CONTIG, false, {"-r", "2"}},
        {PLANARCONFIG_CONTIG, false, {}},
        {PLANARCONFIG_CONTIG, true, {}},
        {PLANARCONFIG_SEPARATE, false, {}},
        {PLANARCONFIG_CONTIG, false, {"-p", "separate"}},
        {PLANARCONFIG_SEPARATE, false, {"-p", "contig"}},
    };
    for (const Case &c : cases)
    {
        img.planar = c.planar;
        ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
        std::vector<std::string> args = {"-m", "1", "-c", "none"};
        args.insert(args.end(), c.options.begin(), c.options.end());
        if (c.bias)
        {
            ASSERT_NO_FATAL_FAILURE(writeBias(bias, img));
            args.insert(args.end(), {"-b", bias});
        }
        args.insert(args.end(), {in, out});
        const ToolResult r = runTiffcp(args);
        EXPECT_EQ(r.exitCode, 1) << r.errors;
        EXPECT_TRUE(contains(r.errors,
                             "MemoryLimitError: allocation of 1100000 "
                             "bytes is forbidden. Limit is 1048576."))
            << r.errors;
        EXPECT_TRUE(contains(r.errors, "use -m option to change limit."))
            << r.errors;
        EXPECT_FALSE(fileExists(out));
    }
}

/* The routines which hold the whole image, and their tile buffers. */
TEST(TiffcpMemoryLimit, ImageAndTileBuffersAreLimited)
{
    ScratchFiles scratch;
    const std::string large = scratch.add("tool_tiffcp_limit_large_in.tif");
    const std::string smallIn = scratch.add("tool_tiffcp_limit_small_in.tif");
    const std::string out = scratch.add("tool_tiffcp_limit_large_out.tif");
    Image img;
    img.width = 1024;
    img.length = 1100;
    ASSERT_NO_FATAL_FAILURE(writeImage(large, img));
    EXPECT_TRUE(failsWith(runTiffcp({"-m", "1", "-t", large, out}), 1,
                          "Error, can't allocate space for image buffer"));
    EXPECT_FALSE(fileExists(out));

    /* A tile of 2 MiB for an image of 1 KiB. */
    img.width = 32;
    img.length = 32;
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        SCOPED_TRACE(planar);
        img.planar = planar;
        img.spp = 3;
        ASSERT_NO_FATAL_FAILURE(writeImage(smallIn, img));
        const ToolResult r = runTiffcp(
            {"-m", "1", "-t", "-w", "2048", "-l", "1024", smallIn, out});
        /* The tile has 1 sample per pixel when the planes are separate. */
        EXPECT_TRUE(failsWith(r, 1,
                              planar == PLANARCONFIG_CONTIG
                                  ? "MemoryLimitError: allocation of 6291456"
                                  : "MemoryLimitError: allocation of 2097152"));
        EXPECT_FALSE(fileExists(out));
    }
}

/* The buffer for a tile of the input: 3 MiB for an image of 3 KiB. */
TEST(TiffcpMemoryLimit, InputTileBufferIsLimited)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_limit_tile_in.tif");
    const std::string out = scratch.add("tool_tiffcp_limit_tile_out.tif");
    Image img;
    img.width = 32;
    img.length = 32;
    img.spp = 3;
    img.tiled = true;
    img.tileWidth = 2048;
    img.tileLength = 512;
    ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
    EXPECT_TRUE(failsWith(runTiffcp({"-m", "1", "-s", in, out}), 1,
                          "MemoryLimitError: allocation of 3145728"));
    EXPECT_FALSE(fileExists(out));
    tiffcptool::runTiffcpOk({"-m", "0", "-s", in, out});
    Pixels got;
    ASSERT_NO_FATAL_FAILURE(readImage(out, got));
    EXPECT_TRUE(samplesAre(got, img));
}

/* See issue #1323.  A tiled image with
 * separate planes whose tiles are wider than the image (all samples of a
 * tile row together) cannot be copied. */
TEST(TiffcpRoutineLimits, SeparateTilesWiderThanTheImageAreRefused)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_wide_tile_in.tif");
    const std::string out = scratch.add("tool_tiffcp_wide_tile_out.tif");
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        SCOPED_TRACE(spp);
        Image img;
        img.width = 40;
        img.spp = spp;
        img.planar = PLANARCONFIG_SEPARATE;
        img.tiled = true;
        img.tileWidth = 48;
        ASSERT_NO_FATAL_FAILURE(writeImage(in, img));
        for (const char *layout : {"-s", "-t"})
        {
            SCOPED_TRACE(layout);
            EXPECT_TRUE(
                failsWith(runTiffcp({layout, in, out}), 1,
                          "Error, image raster scan line size is too large"));
            EXPECT_FALSE(fileExists(out));
        }
    }
}

} // namespace
