/*
 * Black-box tests of the tiffcp command-line tool: TransferFunction,
 * split and join, the thumbnail pipeline and the golden references.
 */

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"

using tiffcptool::readScanlines;
using tiffcptool::readTag16;
using tiffcptool::runTiffcp;
using tiffcptool::runTiffcpOk;
using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::directoryCount;
using tifftest::imagePath;
using tifftest::imagesIdentical;
using tifftest::runTool;
using tifftest::structurallySound;
using tifftest::ToolResult;

namespace
{

/* -------------------- TransferFunction (#1149) ----------------------- */

/* An image layout for the TransferFunction tests: @c samples samples per
 * pixel, of which @c extras are unassociated alpha. */
struct TransferCase
{
    const char *name;
    uint16_t samples;
    uint16_t extras;
};

constexpr uint32_t kTransferSize = 4;
constexpr uint32_t kTransferEntries = 256; /* 1 << BitsPerSample */

/* The number of TransferFunction curves libtiff expects for a layout. */
int transferCurveCount(uint16_t samples, uint16_t extras)
{
    return samples - extras > 1 ? 3 : 1;
}

/* Write a 4x4 8-bit contiguous image in one strip with a TransferFunction
 * of one or three curves (as many as libtiff expects), each curve
 * distinct, and @p extras unassociated alpha samples. */
void writeTransferFunctionImage(const std::string &path, uint16_t samples,
                                uint16_t extras)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kTransferSize), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kTransferSize), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, samples), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                           samples - extras == 1 ? PHOTOMETRIC_MINISBLACK
                                                 : PHOTOMETRIC_RGB),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kTransferSize), 1);
    if (extras > 0)
    {
        std::vector<uint16_t> kinds(extras, EXTRASAMPLE_UNASSALPHA);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, extras, kinds.data()),
                  1);
    }
    std::vector<uint16_t> curves[3];
    for (unsigned c = 0; c < 3; c++)
    {
        curves[c].resize(kTransferEntries);
        for (uint32_t i = 0; i < kTransferEntries; i++)
        {
            curves[c][i] = static_cast<uint16_t>((i * 257U) ^ (c * 0x0101U));
        }
    }
    if (transferCurveCount(samples, extras) == 1)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curves[0].data()),
                  1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curves[0].data(),
                               curves[1].data(), curves[2].data()),
                  1);
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(kTransferSize) *
                                kTransferSize * samples);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = static_cast<uint8_t>(17 + 13 * i);
    }
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, pixels.data(),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(pixels.size()));
    TIFFClose(tif);
}

/* @p out has the TransferFunction and ExtraSamples of @p source. */
void expectSameTransferFunction(const std::string &source,
                                const std::string &out)
{
    TIFF *src = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(src, nullptr);
    TIFF *dst = TIFFOpen(out.c_str(), "r");
    if (dst == nullptr)
    {
        TIFFClose(src);
        FAIL() << "cannot open " << out;
    }

    uint16_t samples = 0;
    uint16_t srcCount = 0;
    uint16_t *srcKinds = nullptr;
    uint16_t dstCount = 0;
    uint16_t *dstKinds = nullptr;
    (void)TIFFGetFieldDefaulted(src, TIFFTAG_SAMPLESPERPIXEL, &samples);
    (void)TIFFGetFieldDefaulted(src, TIFFTAG_EXTRASAMPLES, &srcCount,
                                &srcKinds);
    (void)TIFFGetFieldDefaulted(dst, TIFFTAG_EXTRASAMPLES, &dstCount,
                                &dstKinds);
    EXPECT_EQ(dstCount, srcCount);
    for (uint16_t i = 0; i < srcCount && i < dstCount; i++)
    {
        EXPECT_EQ(dstKinds[i], srcKinds[i]) << "extra sample " << i;
    }

    uint16_t *srcCurves[3] = {nullptr, nullptr, nullptr};
    uint16_t *dstCurves[3] = {nullptr, nullptr, nullptr};
    const bool srcHas =
        TIFFGetField(src, TIFFTAG_TRANSFERFUNCTION, &srcCurves[0],
                     &srcCurves[1], &srcCurves[2]) == 1;
    const bool dstHas =
        TIFFGetField(dst, TIFFTAG_TRANSFERFUNCTION, &dstCurves[0],
                     &dstCurves[1], &dstCurves[2]) == 1;
    EXPECT_TRUE(srcHas) << source << " has no TransferFunction";
    EXPECT_TRUE(dstHas) << out << " has no TransferFunction";
    if (srcHas && dstHas)
    {
        const int curves = transferCurveCount(samples, srcCount);
        for (int c = 0; c < curves; c++)
        {
            ASSERT_NE(srcCurves[c], nullptr);
            ASSERT_NE(dstCurves[c], nullptr) << "curve " << c;
            EXPECT_TRUE(std::equal(
                srcCurves[c], srcCurves[c] + kTransferEntries, dstCurves[c]))
                << "curve " << c << " differs";
        }
    }
    TIFFClose(src);
    TIFFClose(dst);
}

class TiffcpTransferFunction : public testing::TestWithParam<TransferCase>
{
};

/* TransferFunction is kept, with its ExtraSamples, and without a
 * TransferFunction diagnostic: before #1149 was fixed, tiffcp set it
 * before ExtraSamples, so libtiff asked for three curves of a grey image
 * with alpha and dropped the tag with an error (but exit status 0). */
TEST_P(TiffcpTransferFunction, CurvesAndExtraSamplesAreKept)
{
    const TransferCase &tc = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string in =
        scratch.add(std::string("tool_tiffcp_transfer_") + tc.name + "_in.tif");
    const std::string out = scratch.add(std::string("tool_tiffcp_transfer_") +
                                        tc.name + "_out.tif");
    writeTransferFunctionImage(in, tc.samples, tc.extras);
    if (HasFatalFailure())
    {
        return;
    }

    const ToolResult r = runTiffcp({in, out});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(r.errors.find("TransferFunction"), std::string::npos) << r.errors;
    expectSameTransferFunction(in, out);

    std::vector<uint8_t> expected;
    std::vector<uint8_t> actual;
    uint32_t width = 0;
    uint32_t length = 0;
    ASSERT_TRUE(readScanlines(in, expected, width, length));
    ASSERT_TRUE(readScanlines(out, actual, width, length));
    EXPECT_EQ(actual, expected);
}

INSTANTIATE_TEST_SUITE_P(Layouts, TiffcpTransferFunction,
                         testing::Values(TransferCase{"grey", 1, 0},
                                         TransferCase{"grey_alpha", 2, 1},
                                         TransferCase{"rgb_alpha", 4, 1}),
                         [](const testing::TestParamInfo<TransferCase> &info)
                         { return std::string(info.param.name); });

/* The same with separate planes in the output. */
TEST(TiffcpTransferFunctionPlanar, GreyAlphaSeparatePlanesKeepCurve)
{
    tifftest::ScratchFiles scratch;
    const std::string in =
        scratch.add("tool_tiffcp_transfer_separate_grey_alpha_in.tif");
    const std::string out =
        scratch.add("tool_tiffcp_transfer_separate_grey_alpha_out.tif");
    writeTransferFunctionImage(in, 2, 1);
    if (HasFatalFailure())
    {
        return;
    }

    const ToolResult r = runTiffcp({"-p", "separate", in, out});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(r.errors.find("TransferFunction"), std::string::npos) << r.errors;
    expectSameTransferFunction(in, out);
    EXPECT_EQ(readTag16(out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_SEPARATE);
}

/* ------------------------ split / join pipeline ---------------------- */

/* The seven uncompressed images conjoined by tiffcp-split{,-join}.sh and
 * TiffSplitTest.cmake. */
const char *const kUncompressedImages[] = {
    "minisblack-1c-16b.tiff", "minisblack-1c-8b.tiff", "miniswhite-1c-1b.tiff",
    "palette-1c-1b.tiff",     "palette-1c-4b.tiff",    "palette-1c-8b.tiff",
    "rgb-3c-8b.tiff",
};
constexpr unsigned kUncompressedImageCount =
    sizeof(kUncompressedImages) / sizeof(kUncompressedImages[0]);

/* The name tiffsplit generates for the n-th output file (1-based), as
 * pinned by the tiffsplit suite. */
std::string splitName(const std::string &prefix, unsigned n)
{
    char number[16];
    std::snprintf(number, sizeof(number), "%07u", n);
    return prefix + number + ".tif";
}

/* Decode page `dir` of a multi-page file and require identity with the
 * single page of the named distributed image. */
void expectPageMatchesImage(const std::string &path, uint16_t dir,
                            const char *image)
{
    std::string error;
    std::optional<DecodedImage> expected =
        decodeRGBA(imagePath(image), 0, &error);
    ASSERT_TRUE(expected.has_value()) << image << ": " << error;
    std::optional<DecodedImage> page = decodeRGBA(path, dir, &error);
    ASSERT_TRUE(page.has_value())
        << path << " directory " << dir << ": " << error;
    EXPECT_TRUE(imagesIdentical(*expected, *page))
        << path << " directory " << dir << " vs " << image;
}

TEST(TiffcpSplitJoin, ConjoinSplitRejoinPreservesEveryPage)
{
    const std::string conjoined = "tool_tiffcp_sj_conjoined.tiff";
    const std::string prefix = "tool_tiffcp_sj_piece_";
    const std::string rejoined = "tool_tiffcp_sj_rejoined.tiff";

    /* Conjoin the seven images into one multi-directory file. */
    std::vector<std::string> args;
    for (const char *image : kUncompressedImages)
    {
        args.push_back(imagePath(image));
    }
    args.push_back(conjoined);
    runTiffcpOk(args);
    ASSERT_EQ(directoryCount(conjoined), kUncompressedImageCount);
    EXPECT_TRUE(structurallySound(conjoined));
    for (unsigned i = 0; i < kUncompressedImageCount; i++)
    {
        expectPageMatchesImage(conjoined, static_cast<uint16_t>(i),
                               kUncompressedImages[i]);
    }

    /* Split it into single-page files. */
    ToolResult split = runTool("tiffsplit", {conjoined, prefix});
    ASSERT_EQ(split.exitCode, 0) << split.errors;
    std::vector<std::string> pieces;
    for (unsigned i = 0; i < kUncompressedImageCount; i++)
    {
        pieces.push_back(splitName(prefix, i + 1));
        EXPECT_TRUE(structurallySound(pieces.back()));
        expectPageMatchesImage(pieces.back(), 0, kUncompressedImages[i]);
    }

    /* Rejoin the pieces and compare every page once more. */
    std::vector<std::string> joinArgs = pieces;
    joinArgs.push_back(rejoined);
    runTiffcpOk(joinArgs);
    ASSERT_EQ(directoryCount(rejoined), kUncompressedImageCount);
    for (unsigned i = 0; i < kUncompressedImageCount; i++)
    {
        expectPageMatchesImage(rejoined, static_cast<uint16_t>(i),
                               kUncompressedImages[i]);
    }

    (void)std::remove(conjoined.c_str());
    (void)std::remove(rejoined.c_str());
    for (const std::string &piece : pieces)
    {
        (void)std::remove(piece.c_str());
    }
}

/* --------------------- thumbnail pipeline (tiffcp-thumbnail.sh) ------ */

TEST(TiffcpPipeline, ThumbnailFromG3)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    /* thumbnail always compresses its thumbnails with PackBits. */
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const std::string source = imagePath("miniswhite-1c-1b.tiff");
    const std::string middle = "tool_tiffcp_thumb_in.tif";
    const std::string out = "tool_tiffcp_thumb_out.tif";

    runTiffcpOk({"-c", "g3:1d", source, middle});

    ToolResult result = runTool("thumbnail", {middle, out});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    /* The tool prints per-row tracing ("bpr=..., sy=...") on stdout in
     * normal operation; only the exit status is contractual. */
    EXPECT_TRUE(structurallySound(out));

    /* The main directory chain holds one reduced-resolution image of the
     * tool's default thumbnail size, with the original page attached as
     * a SubIFD. */
    EXPECT_EQ(directoryCount(out), 1u);
    TIFF *tif = TIFFOpen(out.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    uint32_t width = 0, length = 0, subfileType = 0;
    (void)TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    (void)TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    (void)TIFFGetField(tif, TIFFTAG_SUBFILETYPE, &subfileType);
    EXPECT_EQ(width, 216u);
    EXPECT_EQ(length, 274u);
    EXPECT_EQ(subfileType, static_cast<uint32_t>(FILETYPE_REDUCEDIMAGE));

    uint16_t subIfdCount = 0;
    toff_t *subIfdOffsets = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_SUBIFD, &subIfdCount, &subIfdOffsets),
              1);
    ASSERT_EQ(subIfdCount, 1);
    toff_t subIfd = subIfdOffsets[0];
    /* The SubIFD carries the original page, byte for byte. */
    ASSERT_EQ(TIFFSetSubDirectory(tif, subIfd), 1);
    uint32_t subWidth = 0, subLength = 0;
    (void)TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &subWidth);
    (void)TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &subLength);
    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    EXPECT_EQ(subWidth, sourceImage->width);
    EXPECT_EQ(subLength, sourceImage->height);
    DecodedImage subImage;
    subImage.width = subWidth;
    subImage.height = subLength;
    subImage.pixels.resize(static_cast<size_t>(subWidth) * subLength);
    ASSERT_EQ(TIFFReadRGBAImageOriented(tif, subWidth, subLength,
                                        subImage.pixels.data(),
                                        ORIENTATION_TOPLEFT, 0),
              1);
    EXPECT_TRUE(imagesIdentical(*sourceImage, subImage));
    TIFFClose(tif);

    (void)std::remove(middle.c_str());
    (void)std::remove(out.c_str());
}

/* -------------------- golden-reference conversions ------------------- */

/* Convert and compare the decoded output against a reference file under
 * test/refs (replacing the scripts' tiffcmp invocation). */
void convertAgainstGolden(const char *testName,
                          const std::vector<std::string> &codecArgs,
                          const char *image, const char *ref)
{
    const std::string source = imagePath(image);
    const std::string out = std::string("tool_tiffcp_") + testName + ".tiff";

    std::vector<std::string> args = codecArgs;
    args.push_back(source);
    args.push_back(out);
    runTiffcpOk(args);
    EXPECT_TRUE(structurallySound(out));

    std::string error;
    std::optional<DecodedImage> expected =
        decodeRGBA(tifftest::refPath(ref), 0, &error);
    ASSERT_TRUE(expected.has_value()) << ref << ": " << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*expected, *outImage));

    (void)std::remove(out.c_str());
}

/* testfax4.sh: a CCITT Group 4 file with zero-length runs. */
TEST(TiffcpGolden, Fax4ZeroRuns)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    convertAgainstGolden("fax4", {"-c", "lzw"}, "testfax4.tiff",
                         "o-testfax4.tiff");
}

/* testfax3_bug_513.sh: Group 3 decoding regression (issue #513). */
TEST(TiffcpGolden, Fax3Bug513)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    convertAgainstGolden("fax3_bug513", {"-c", "none"}, "testfax3_bug_513.tiff",
                         "o-testfax3_bug_513.tiff");
}

/* testfax3_bug54_1dnoEOL.sh: Group 3 1-D data without EOL codes
 * (issue #54); also registered as a plain conversion in CMake. */
TEST(TiffcpGolden, Fax3Bug54NoEol)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    convertAgainstGolden("fax3_bug54", {"-c", "none"},
                         "testfax3_bug54_1dnoEOL.tif",
                         "o-testfax3_bug54_1dnoEOL.tiff");
}

/* testdeflatelaststripextradata.sh: a deflate file whose last strip
 * contains more data than its four rows need, recompressed to strips and
 * to tiles. */
TEST(TiffcpGolden, DeflateLastStripExtraData)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    convertAgainstGolden("deflate_extra", {"-c", "zip"},
                         "deflate-last-strip-extra-data.tiff",
                         "o-deflate-last-strip-extra-data.tiff");
    convertAgainstGolden("deflate_extra_tiled",
                         {"-c", "zip", "-t", "-w", "256", "-l", "256"},
                         "deflate-last-strip-extra-data.tiff",
                         "o-deflate-last-strip-extra-data.tiff");
}

} // namespace
