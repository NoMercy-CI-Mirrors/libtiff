/*
 * Black-box tests of the tiffcp command-line tool (tools/tiffcp/), run
 * as a child process through tool_runner.h.
 *
 * These tests replace the tiffcp shell scripts and their CMake twins,
 * and extend them: where the scripts checked only the exit status (plus
 * a `tiffinfo -D` walk for some), these tests additionally verify that
 * every output decodes (structurallySound), that the basic metadata
 * survives the copy, and that the decoded pixels match the source
 * (exactly for lossless paths, within a pinned tolerance for lossy
 * ones).
 *
 * Replaced scripts (Autotools) and CMake test definitions:
 *  - tiffcp-TIFFIMG-* (add_convert_tests TIFFIMG)  -> TiffcpRoundTrip
 *  - tiffcp-g3.sh, -g3-1d.sh, -g3-1d-fill.sh, -g3-2d.sh, -g3-2d-fill.sh,
 *    -g4.sh                                        -> Convert.G3*, G4
 *  - tiffcp-lzw-compat.sh                          -> Convert.NoneFromOldLzw
 *  - tiffcp-lzw-scanline-decode.sh                 ->
 * Convert.NoneSingleRowStrips
 *  - tiffcp-logluv.sh                              -> Convert.LogLuvPipeline
 *  - tiffcp-32bpp-None-jpeg.sh                     -> Convert.Jpeg32bpp
 *  - tiffcp-lzw-single-strip-jbig.sh               -> Convert.JbigFromBilevel
 *  - tiffcp float64 CMake tests                    ->
 * Convert.Float64Predictor2*
 *  - tiffcp webp_lossless CMake test               ->
 * Convert.NoneFromLosslessWebp
 *  - tiffcp testfax3_bug54_1dnoEOL CMake test      -> (golden tests, see
 *    the TiffcpGolden suite added with the pipeline tests)
 *
 * The suite is in several files: this one has the round trips and the
 * command-line arguments, test_tool_tiffcp_<group>.cpp the rest, and
 * tool_tiffcp.h what they share.
 *
 * Output files follow the "<suite>_<test>_..." naming convention from
 * tiff_image_compare.h and are removed when each test ends.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"

using tiffcptool::runTiffcpOk;
using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::directoryCount;
using tifftest::imagePath;
using tifftest::imagesClose;
using tifftest::imagesIdentical;
using tifftest::runTool;
using tifftest::structurallySound;
using tifftest::ToolResult;

namespace
{

/* The tags whose values a plain copy must preserve. */
struct BasicTags
{
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t bitsPerSample = 0;
    uint16_t samplesPerPixel = 0;
    uint16_t photometric = 0;
    uint16_t compression = 0;
};

bool readBasicTags(const std::string &path, BasicTags &tags)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return false;
    }
    (void)TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &tags.width);
    (void)TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &tags.length);
    (void)TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE,
                                &tags.bitsPerSample);
    (void)TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL,
                                &tags.samplesPerPixel);
    (void)TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &tags.photometric);
    (void)TIFFGetFieldDefaulted(tif, TIFFTAG_COMPRESSION, &tags.compression);
    TIFFClose(tif);
    return true;
}

/* ------------------------- round-trip matrix ------------------------- */

enum class PixelCheck
{
    /* Decode source and output to RGBA and require identity. */
    Exact,
    /* As Exact, but allow the pinned per-channel tolerance (lossy codec
     * in the path, whose exact output varies with the codec library). */
    Tolerant,
    /* The source does not decode to RGBA; verify structure and metadata
     * only. */
    Structural,
};

struct RoundTripCase
{
    const char *image; /* file name under test/images */
    PixelCheck check;
    int tolerance;          /* for Tolerant */
    uint16_t requiredCodec; /* skip without it; 0 = none required */
};

class TiffcpRoundTrip : public testing::TestWithParam<RoundTripCase>
{
};

TEST_P(TiffcpRoundTrip, CopyPreservesPixelsAndStructure)
{
    const RoundTripCase &param = GetParam();
    if (param.requiredCodec != 0)
    {
        SKIP_WITHOUT_CODEC(param.requiredCodec, param.image);
    }

    const std::string source = imagePath(param.image);
    const std::string out = std::string("tool_tiffcp_roundtrip_") + param.image;

    runTiffcpOk({source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(directoryCount(out), directoryCount(source));

    BasicTags sourceTags;
    BasicTags outTags;
    ASSERT_TRUE(readBasicTags(source, sourceTags));
    ASSERT_TRUE(readBasicTags(out, outTags));
    EXPECT_EQ(outTags.width, sourceTags.width);
    EXPECT_EQ(outTags.length, sourceTags.length);
    EXPECT_EQ(outTags.bitsPerSample, sourceTags.bitsPerSample);
    EXPECT_EQ(outTags.samplesPerPixel, sourceTags.samplesPerPixel);
    EXPECT_EQ(outTags.photometric, sourceTags.photometric);
    /* A plain copy re-encodes with the source's compression scheme. */
    EXPECT_EQ(outTags.compression, sourceTags.compression);

    if (param.check != PixelCheck::Structural)
    {
        std::string error;
        std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
        ASSERT_TRUE(sourceImage.has_value()) << source << ": " << error;
        std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
        ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
        if (param.check == PixelCheck::Exact)
        {
            EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));
        }
        else
        {
            EXPECT_TRUE(imagesClose(*sourceImage, *outImage, param.tolerance));
        }
    }

    (void)std::remove(out.c_str());
}

std::string roundTripName(const testing::TestParamInfo<RoundTripCase> &info)
{
    std::string name = info.param.image;
    for (char &c : name)
    {
        if (c == '.' || c == '-')
        {
            c = '_';
        }
    }
    return name;
}

/* The TIFFIMAGES list that the scripts and CMake matrices iterated. */
INSTANTIATE_TEST_SUITE_P(
    Images, TiffcpRoundTrip,
    testing::Values(
        RoundTripCase{"custom_dir_EXIF_GPS.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"logluv-3c-16b.tiff", PixelCheck::Exact, 0,
                      COMPRESSION_SGILOG},
        RoundTripCase{"minisblack-1c-16b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"minisblack-1c-8b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"minisblack-2c-8b-alpha.tiff", PixelCheck::Exact, 0,
                      COMPRESSION_PACKBITS},
        RoundTripCase{"miniswhite-1c-1b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"palette-1c-1b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"palette-1c-4b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"palette-1c-8b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"rgb-3c-16b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"rgb-3c-8b.tiff", PixelCheck::Exact, 0, 0},
        RoundTripCase{"quad-lzw-compat.tiff", PixelCheck::Exact, 0,
                      COMPRESSION_LZW},
        RoundTripCase{"lzw-single-strip.tiff", PixelCheck::Exact, 0,
                      COMPRESSION_LZW},
        RoundTripCase{"testfax4.tiff", PixelCheck::Exact, 0,
                      COMPRESSION_CCITTFAX4},
        RoundTripCase{"testfax3_bug_513.tiff", PixelCheck::Exact, 0,
                      COMPRESSION_CCITTFAX3},
        RoundTripCase{"32bpp-None.tiff", PixelCheck::Exact, 0, 0},
        /* Decode + re-encode through libjpeg is lossy; 41 was the worst
         * channel difference observed with libjpeg-turbo, with headroom
         * for other libjpeg implementations. */
        RoundTripCase{"quad-tile.jpg.tiff", PixelCheck::Tolerant, 56,
                      COMPRESSION_JPEG}),
    roundTripName);

} // namespace

/* ---------------------- command-line argument tests ---------------------- */
/* The rows of the argument matrix in tool_cli.h that apply to tiffcp. */

namespace
{
const char *const kCliUsage = "usage: tiffcp [options] input... output";
} // namespace

TEST(TiffcpCli, NoArgumentsShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcp", {}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(TiffcpCli, HelpPrintsUsageOnStdoutAndSucceeds)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcp", {"-h"}), 0,
                                     tifftest::Stream::Out, kCliUsage));
}

/* The WebP usage lists the quality level and p100 for lossless, and no
 * predictor value, which WebP compression does not use. */
TEST(TiffcpCli, HelpDescribesWebpLossless)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_WEBP, "WebP");
    const ToolResult result = runTool("tiffcp", {"-h"});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.output.find(
                  " -c webp[:opts]  compress output with WEBP encoding\n"
                  "    p#           set lossy quality level (1-99, default "
                  "75)\n"
                  "    p100         use lossless compression\n"),
              std::string::npos)
        << result.output;
}

TEST(TiffcpCli, UnknownOptionShowsUsageAndFails)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_unknown_out.tif");
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiffcp", {"-Q", imagePath("minisblack-1c-8b.tiff"), out}), 1,
        tifftest::Stream::Err, kCliUsage));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcpCli, MissingOptionValueShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcp", {"-c"}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(TiffcpCli, InvalidOptionValuesShowUsageAndFail)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_invalid_out.tif");
    for (const char *option : {"-c", "-p", "-f"})
    {
        EXPECT_TRUE(tifftest::showsUsage(
            runTool("tiffcp",
                    {option, "bogus", imagePath("minisblack-1c-8b.tiff"), out}),
            1, tifftest::Stream::Err, kCliUsage))
            << option;
        EXPECT_FALSE(tifftest::fileExists(out)) << option;
    }
}

TEST(TiffcpCli, NonNumericDirectoryOffsetShowsUsage)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_offset_out.tif");
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiffcp",
                {"-o", "bogus", imagePath("minisblack-1c-8b.tiff"), out}),
        1, tifftest::Stream::Err, kCliUsage));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcpCli, TrailingJunkInDirectoryOffsetShowsUsage)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_offset8x_out.tif");
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiffcp",
                {"-o", "8x", imagePath("minisblack-1c-8b.tiff"), out}),
        1, tifftest::Stream::Err, kCliUsage));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcpCli, LargeDirectoryOffsetIsParsed)
{
    /* 2^32 does not fit in a 32-bit long: it must reach
     * TIFFSetSubDirectory() intact, which then fails for this file. */
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_offset_big_out.tif");
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp",
                {"-o", "0x100000000", imagePath("minisblack-1c-8b.tiff"), out}),
        1, "4294967296"));
}

TEST(TiffcpCli, OneOperandShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiffcp", {imagePath("minisblack-1c-8b.tiff")}), 1,
        tifftest::Stream::Err, kCliUsage));
}

TEST(TiffcpCli, MissingInputFailsWithoutOutput)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_missing_out.tif");
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {"tool_tiffcp_cli_no_such.tif", out}), 1,
        "tool_tiffcp_cli_no_such.tif"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcpCli, MissingInputRemovesAnExistingOutputFile)
{
    /* Opening the output truncated it, so a failed run removes it rather
     * than leave an empty TIFF behind. */
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_existing_out.tif");
    ASSERT_TRUE(tifftest::writeTextFile(out, "old contents"));
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {"tool_tiffcp_cli_no_such.tif", out}), 1,
        "tool_tiffcp_cli_no_such.tif"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcpCli, MissingInputKeepsAFifoOutput)
{
    /* An output that is not a regular file, such as /dev/null, is
     * never removed. */
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_fifo_out");
    if (!tifftest::makeFifo(out))
    {
        GTEST_SKIP() << "cannot create a FIFO";
    }
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {"tool_tiffcp_cli_no_such.tif", out}), 1,
        "tool_tiffcp_cli_no_such.tif"));
    EXPECT_TRUE(tifftest::isFifo(out));
}

TEST(TiffcpCli, AppendToNewOutputWithMissingInputCreatesNothing)
{
    /* -a with an output that did not exist: the run created it, so it
     * is removed. */
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_append_new_out.tif");
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {"-a", "tool_tiffcp_cli_no_such.tif", out}), 1,
        "tool_tiffcp_cli_no_such.tif"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcpCli, AppendWithMissingInputKeepsOutput)
{
    /* With -a the output is the user's existing file: a failed run must
     * leave it as it was, not remove it. */
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_cli_append_out.tif");
    {
        const ToolResult copy =
            runTool("tiffcp", {imagePath("minisblack-1c-8b.tiff"), out});
        ASSERT_EQ(copy.exitCode, 0) << copy.errors;
    }
    const auto readAll = [](const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),
                           std::istreambuf_iterator<char>());
    };
    const std::string before = readAll(out);
    ASSERT_FALSE(before.empty());
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {"-a", "tool_tiffcp_cli_no_such.tif", out}), 1,
        "tool_tiffcp_cli_no_such.tif"));
    EXPECT_EQ(readAll(out), before);
}

TEST(TiffcpCli, NonTiffInputFails)
{
    tifftest::ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiffcp_cli_junk.tif");
    const std::string out = scratch.add("tool_tiffcp_cli_junk_out.tif");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    EXPECT_TRUE(
        tifftest::failsWith(runTool("tiffcp", {junk, out}), 1, "Not a TIFF"));
}

TEST(TiffcpCli, UnwritableOutputFails)
{
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {imagePath("minisblack-1c-8b.tiff"),
                           "tool_tiffcp_cli_no_such_dir/out.tif"}),
        1, "tool_tiffcp_cli_no_such_dir/out.tif"));
}

TEST(TiffcpCli, FailedWriteFailsWithoutOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcp_full_out.tif");
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiffcp", {imagePath("rgb-3c-8b.tiff"), out}, out));
}

/*
 * The tests of failed writes above and in test_tool_tiffcp_routines.cpp
 * write new ClassicTIFF outputs.  Those below use an appended and a BigTIFF
 * output, and destinations which exist.
 *
 * A limit of seven bytes is under the eight of a ClassicTIFF header.  Part
 * of the header may be left or none of it, as a write past the limit may be
 * cut short or refused as a whole, so the size of what is left is bounded and
 * not fixed.
 */
namespace
{

constexpr size_t kPartOfHeader = 7;

/* Run tiffcp with @p args, which end with the output, under a limit which
 * the header does not fit, and require it to fail with the message of
 * TIFFClientOpenExt(): the tool adds none of its own. */
testing::AssertionResult
failsToWriteHeader(const std::vector<std::string> &args)
{
    return tifftest::ranExactly(
        tifftest::runToolWithFileSizeLimit("tiffcp", args, kPartOfHeader), 1,
        "",
        "TIFFClientOpenExt: " + args.back() + ": Error writing TIFF header.\n");
}

/* Append to @p out, a TIFF file of @p size bytes, under a limit of that
 * size: the first write of image data, at the end of the file, fails with
 * nothing written. */
testing::AssertionResult failsToAppend(const std::string &out, size_t size)
{
    return tifftest::failsWith(
        tifftest::runToolWithFileSizeLimit(
            "tiffcp", {"-a", imagePath("rgb-3c-8b.tiff"), out}, size),
        1, "TIFFAppendToStrip: Write error");
}

/* Make @p path an ordinary TIFF file and return its bytes; empty, after a
 * test failure, if it could not be written. */
std::string writeExistingOutput(const std::string &path)
{
    const ToolResult r =
        runTool("tiffcp", {imagePath("minisblack-1c-8b.tiff"), path});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    return tifftest::readFile(path);
}

} // namespace

TEST(TiffcpCli, FailedHeaderWriteLeavesNoNewOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames scratch("tool_tiffcp_");
    const std::string out = scratch.name("out.tif");
    const std::vector<std::vector<std::string>> options = {
        {"-a"}, {"-8"}, {"-a", "-8"}};
    for (const auto &option : options)
    {
        SCOPED_TRACE(option.front() + (option.size() > 1 ? " -8" : ""));
        std::vector<std::string> args = option;
        args.push_back(imagePath("rgb-3c-8b.tiff"));
        args.push_back(out);
        EXPECT_TRUE(failsToWriteHeader(args));
        EXPECT_FALSE(tifftest::fileExists(out));
    }
}

/* Without -a the destination is truncated as it is opened, and is not
 * removed when the header then cannot be written.
 * See issue #1323. */
TEST(TiffcpCli, FailedHeaderWriteLeavesAnExistingOutputTruncated)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames scratch("tool_tiffcp_");
    const std::string out = scratch.name("out.tif");
    const std::string before = writeExistingOutput(out);
    ASSERT_GT(before.size(), kPartOfHeader);
    EXPECT_TRUE(failsToWriteHeader({imagePath("rgb-3c-8b.tiff"), out}));
    ASSERT_TRUE(tifftest::fileExists(out));
    EXPECT_LE(tifftest::readFile(out).size(), kPartOfHeader);
}

/* Appending writes no header to a file which has one, so what fails is the
 * first write of image data. */
TEST(TiffcpCli, FailedAppendKeepsAnExistingOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames scratch("tool_tiffcp_");
    const std::string out = scratch.name("out.tif");
    const std::string before = writeExistingOutput(out);
    ASSERT_FALSE(before.empty());
    EXPECT_TRUE(failsToAppend(out, before.size()));
    EXPECT_EQ(tifftest::readFile(out), before);
}

/* A destination which is a symbolic link is not removed: the link and its
 * target remain.  The target is changed as an existing file is above.
 * See issue #1323. */
TEST(TiffcpCli, FailedWriteKeepsASymbolicLinkOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames scratch("tool_tiffcp_");
    const std::string target = scratch.name("target.tif");
    const std::string link = scratch.name("link.tif");
    const std::string before = writeExistingOutput(target);
    ASSERT_GT(before.size(), kPartOfHeader);
    std::error_code ec;
    std::filesystem::create_symlink(target, link, ec);
    if (ec)
    {
        GTEST_SKIP() << "symbolic links cannot be made: " << ec.message();
    }

    /* Appending first, as it leaves the target as it was. */
    EXPECT_TRUE(failsToAppend(link, before.size()));
    EXPECT_TRUE(std::filesystem::is_symlink(link, ec));
    EXPECT_EQ(tifftest::readFile(target), before);

    EXPECT_TRUE(failsToWriteHeader({imagePath("rgb-3c-8b.tiff"), link}));
    EXPECT_TRUE(std::filesystem::is_symlink(link, ec));
    ASSERT_TRUE(tifftest::fileExists(target));
    EXPECT_LE(tifftest::readFile(target).size(), kPartOfHeader);
}

/* A link whose target does not exist: the target is created through it, and
 * is left, with no more than part of a header, when the header cannot be
 * written.  A new output which is not a link is removed.
 * See issue #1323. */
TEST(TiffcpCli, FailedHeaderWriteLeavesTheTargetOfADanglingLink)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchNames scratch("tool_tiffcp_");
    const std::string target = scratch.name("target.tif");
    const std::string link = scratch.name("link.tif");
    std::error_code ec;
    std::filesystem::create_symlink(target, link, ec);
    if (ec)
    {
        GTEST_SKIP() << "symbolic links cannot be made: " << ec.message();
    }

    const std::vector<std::vector<std::string>> options = {
        {}, {"-a"}, {"-8"}, {"-a", "-8"}};
    for (const auto &option : options)
    {
        std::string trace = "options:";
        for (const auto &word : option)
        {
            trace += " " + word;
        }
        SCOPED_TRACE(trace);
        std::vector<std::string> args = option;
        args.push_back(imagePath("rgb-3c-8b.tiff"));
        args.push_back(link);
        ASSERT_FALSE(tifftest::fileExists(target));
        EXPECT_TRUE(failsToWriteHeader(args));
        EXPECT_TRUE(std::filesystem::is_symlink(link, ec));
        ASSERT_TRUE(tifftest::fileExists(target));
        EXPECT_LE(tifftest::readFile(target).size(), kPartOfHeader);
        /* The link dangles again for the next options. */
        ASSERT_TRUE(std::filesystem::remove(target, ec)) << ec.message();
    }
}

/* The output cannot be written with a codec this build does not have.
 * Builds with all of the codecs below have nothing to test. */
TEST(TiffcpCli, UnconfiguredOutputCodecIsReported)
{
    struct Codec
    {
        const char *option;
        uint16_t scheme;
        const char *name;
    };
    const Codec codecs[] = {
        {"packbits", COMPRESSION_PACKBITS, "PackBits"},
        {"lzw", COMPRESSION_LZW, "LZW"},
        {"g4", COMPRESSION_CCITTFAX4, "CCITT Group 4"},
        {"jbig", COMPRESSION_JBIG, "ISO JBIG"},
        {"lzma", COMPRESSION_LZMA, "LZMA"},
        {"zstd", COMPRESSION_ZSTD, "ZSTD"},
        {"webp", COMPRESSION_WEBP, "WEBP"},
        {"lerc", COMPRESSION_LERC, "LERC"},
    };
    bool tested = false;
    for (const Codec &codec : codecs)
    {
        if (TIFFIsCODECConfigured(codec.scheme))
        {
            continue;
        }
        tested = true;
        tifftest::ScratchFiles scratch;
        const std::string out = scratch.add("tool_tiffcp_no_codec_out.tif");
        EXPECT_TRUE(tifftest::failsWith(
            runTool("tiffcp", {"-c", codec.option,
                               imagePath("miniswhite-1c-1b.tiff"), out}),
            1,
            out + ": " + codec.name +
                " compression support is not configured"));
        EXPECT_FALSE(tifftest::fileExists(out));
    }
    if (!tested)
    {
        GTEST_SKIP() << "every codec is configured";
    }
}

/* An input whose compression scheme no codec handles, both when the
 * samples would be decoded and when the scheme would be copied. */
TEST(TiffcpCli, UnknownInputCompressionIsReported)
{
    constexpr uint16_t kUnknownScheme = 64999;
    ASSERT_EQ(TIFFFindCODEC(kUnknownScheme), nullptr);
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_unknown_codec_in.tif");
    const std::string out = scratch.add("tool_tiffcp_unknown_codec_out.tif");
    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::classic);
    const uint8_t data[4] = {1, 2, 3, 4};
    const uint32_t offset =
        static_cast<uint32_t>(raw.addData(data, sizeof(data)));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {2}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {2}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {kUnknownScheme}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {2}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {4}),
    });
    ASSERT_TRUE(tifftest::writeTextFile(
        in, std::string(raw.bytes().begin(), raw.bytes().end())));
    EXPECT_TRUE(tifftest::failsWith(runTool("tiffcp", {"-c", "none", in, out}),
                                    1,
                                    in + ": Compression scheme 64999 is not "
                                         "supported"));
    EXPECT_FALSE(tifftest::fileExists(out));
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcp", {in, out}), 1,
        out + ": Compression scheme 64999 is not supported"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

/* A numeric option argument that is not a number, has trailing
 * characters, or does not fit its type, is rejected rather than taken as
 * a different value. */
TEST(TiffcpCli, InvalidNumbersShowUsageAndFail)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-r", "abc"},      {"-r", "4294967296"}, {"-w", "16x"},
        {"-l", "-5"},       {"-c", "lzw:x2"},     {"-c", "zip:p9x"},
        {"-c", "zip:s"},    {"-c", "lerc:0.5x"},  {"-c", "lerc:v"},
        {"-c", "lerc:v-1"}, {"-c", "jpeg:9o"}};
    for (const auto &args : cases)
    {
        std::vector<std::string> argv = args;
        argv.emplace_back("in.tif");
        argv.emplace_back("out.tif");
        EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcp", argv), 1,
                                         tifftest::Stream::Err, kCliUsage))
            << args[0] << " " << args[1];
    }
}
