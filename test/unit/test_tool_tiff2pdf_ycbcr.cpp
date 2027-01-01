/*
 * Command-line tests of tiff2pdf: conversion of YCbCr to RGB, Deflate
 * input and old-style JPEG input.
 */

#include "tif_config.h"
#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* Overwrite the first 16 bytes of strip or tile @p index of the TIFF file
 * at @p path with zeros, so that a JPEG strip or tile loses its SOI marker
 * and no longer decodes. */
testing::AssertionResult corruptStrile(const std::string &path, uint32_t index)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    const uint64_t offset = TIFFGetStrileOffset(tif, index);
    const uint64_t length = TIFFGetStrileByteCount(tif, index);
    TIFFClose(tif);
    if (offset == 0 || length < 16)
    {
        return testing::AssertionFailure()
               << path << " has no strip or tile " << index;
    }
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    file.seekp(static_cast<std::streamoff>(offset));
    const std::string zeros(16, '\0');
    file.write(zeros.data(), static_cast<std::streamsize>(zeros.size()));
    if (!file.good())
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* A subsampled YCbCr image whose length is not a multiple of the vertical
 * subsampling ends in a fractional block row.  tiff2pdf decoded the
 * strips into a buffer sized for whole rows before converting the image
 * with the RGBA interface, and that failed (#1146). */
TEST(Tiff2PdfYcbcrToRgb, OddLengthSubsampledStripsConvert)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_odd.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_odd.pdf");
    /* 157x151, YCbCr subsampled 2x2 */
    const ToolResult cp = runTool(
        "tiffcp", {"-c", "jpeg", "-r", "16", imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    checkRgbConversion(in, out, {"-n"});
}

/* Tiled YCbCr images were refused with "No support for YCbCr to RGB in
 * tile" (#1146).  The right and bottom tiles are partial. */
TEST(Tiff2PdfYcbcrToRgb, TiledImageConverts)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_tiled.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_tiled.pdf");
    /* 157x151 in 64x64 tiles, YCbCr subsampled 2x2 */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    checkRgbConversion(in, out, {"-n"});
}

/* A YCbCr tile that does not decode fails the conversion. */
TEST(Tiff2PdfYcbcrToRgb, UndecodableTileFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_badtile.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_badtile.pdf");
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    ASSERT_TRUE(corruptStrile(in, 4));

    const ToolResult result = runTool("tiff2pdf", {"-n", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "tiff2pdf:"))
        << result.errors;
}

/* A YCbCr strip that does not decode still fails the conversion, rather
 * than leaving a hole in the image. */
TEST(Tiff2PdfYcbcrToRgb, UndecodableStripFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_bad.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_bad.pdf");
    const ToolResult cp = runTool(
        "tiffcp", {"-c", "jpeg", "-r", "16", imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    ASSERT_TRUE(corruptStrile(in, 1));

    const ToolResult result = runTool("tiff2pdf", {"-n", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "tiff2pdf:"))
        << result.errors;
}

/* Check that tiff2pdf placed the image @p source on the page of the PDF
 * @p pdfFile as it places an RGB image of the same size, tiling and
 * orientation, so that the orientation is applied once, by the page.
 * @p prefix names the scratch files. */
void checkPlacedLikeRgb(tifftest::ScratchFiles &scratch,
                        const std::string &source, const std::string &pdfFile,
                        const std::string &prefix)
{
    uint32_t width = 0;
    uint32_t length = 0;
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    if (TIFFIsTiled(tif))
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    }
    TIFFGetFieldDefaulted(tif, TIFFTAG_ORIENTATION, &orientation);
    TIFFClose(tif);

    const std::string control = scratch.add(prefix + "-control.tiff");
    const std::string controlPdf = scratch.add(prefix + "-control.pdf");
    ASSERT_TRUE(writeRgbControl(control, width, length, tileWidth, tileLength,
                                orientation));
    const ToolResult result = runTool("tiff2pdf", {"-o", controlPdf, control});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::vector<std::string> expected =
        pagePlacements(slurpFile(controlPdf));
    ASSERT_FALSE(expected.empty()) << "no image placements in the control";
    EXPECT_EQ(pagePlacements(slurpFile(pdfFile)), expected);
}

/* JPEG YCbCr data of rgb-3c-8b.tiff, written by tiffcp with
 * @p cpOptions and given Orientation @p orientation, is converted to RGB
 * with -n.  The PDF must hold the data in file order, which is the RGBA
 * rendering of an orientation-1 copy, and place it on the page like RGB
 * data: the page applies the orientation, so the conversion must not
 * apply it as well (#1198). */
void checkOrientedYcbcr(const std::string &layout,
                        const std::vector<std::string> &cpOptions,
                        uint16_t orientation)
{
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_orient_" + layout + "_" + std::to_string(orientation);
    const std::string topLeft = scratch.add(prefix + "_o1.tiff");
    const std::string oriented = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    for (const std::string &file : {topLeft, oriented})
    {
        std::vector<std::string> args = cpOptions;
        args.push_back(imagePath("rgb-3c-8b.tiff"));
        args.push_back(file);
        const ToolResult cp = runTool("tiffcp", args);
        ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    }
    const ToolResult set =
        runTool("tiffset",
                {"-s", "Orientation", std::to_string(orientation), oriented});
    ASSERT_EQ(set.exitCode, 0) << set.errors;

    checkRgbConversion(oriented, out, {"-n"}, topLeft);
    checkPlacedLikeRgb(scratch, oriented, out, prefix);
}

class Tiff2PdfYcbcrOrientation : public testing::TestWithParam<uint16_t>
{
};

/* Untiled YCbCr images were converted with the RGBA interface in top-left
 * order, and the page then applied the orientation again: mirrored or
 * upside down for 2-4 and 6-8.  5 was right only by accident, since the
 * RGBA interface cannot transpose. */
TEST_P(Tiff2PdfYcbcrOrientation, UntiledStreamIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkOrientedYcbcr("strips", {"-c", "jpeg", "-r", "16"}, GetParam());
}

/* Tiled YCbCr images are converted in file order. */
TEST_P(Tiff2PdfYcbcrOrientation, TiledStreamIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkOrientedYcbcr("tiles", {"-c", "jpeg", "-t", "-w", "64", "-l", "64"},
                       GetParam());
}

INSTANTIATE_TEST_SUITE_P(Orientations, Tiff2PdfYcbcrOrientation,
                         testing::Values<uint16_t>(2, 3, 4, 5, 6, 7, 8),
                         orientationTestName);

class Tiff2PdfDeflateYcbcr : public testing::TestWithParam<PackedYcbcr>
{
};

/* tiff2pdf passed tiled and single-strip Deflate data through into image
 * streams declared as RGB, also for YCbCr images, whose data is packed,
 * possibly subsampled YCbCr (#1199).  Such images are converted to RGB
 * like those of the other codecs, which are never passed through: the
 * default output is then uncompressed. */
TEST_P(Tiff2PdfDeflateYcbcr, DefaultOutputIsTheRgbaRendering)
{
    const PackedYcbcr &image = GetParam();
    if (!TIFFIsCODECConfigured(image.compression))
    {
        GTEST_SKIP() << "compression " << image.compression
                     << " is not configured";
    }
    tifftest::ScratchFiles scratch;
    const std::string prefix = std::string("tool_tiff2pdf_ycbcr_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image));
    checkRgbConversion(in, out, {});
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/FlateDecode"));
}

/* With -j, a YCbCr image is re-encoded as JPEG, and its Deflate data must
 * not be passed through either: it was, into a FlateDecode stream declared
 * as RGB (#1199).  This image needs no conversion, so it is re-encoded from
 * its YCbCr samples, which DCTDecode converts by default; the RGB
 * conversion, whose stream carries /ColorTransform 1, is for the images
 * that need it (#1213). */
TEST(Tiff2PdfDeflateYcbcrJpeg, StripIsReencodedAsJpeg)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_zip_j.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_zip_j.pdf");
    const PackedYcbcr image = {"StripSubsampledJpeg",    24, 20, 0, 2, 2,
                               COMPRESSION_ADOBE_DEFLATE};
    ASSERT_TRUE(writePackedYcbcr(in, image));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, "/FlateDecode"));
    EXPECT_FALSE(tifftest::contains(pdf, "/ColorTransform"));
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    EXPECT_TRUE(checkJpegStructure(
        reinterpret_cast<const unsigned char *>(pdf.data()) + start, length, 1,
        false));
}

constexpr PackedYcbcr kPackedYcbcrImages[] = {
    /* one full and three partial tiles (the review case of !1200) */
    {"TiledMixedFullAndPartial", 25, 21, 16, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    /* full tiles only: passed through on master as well */
    {"TiledAllFull", 32, 32, 16, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    {"TiledMixed21", 25, 21, 16, 2, 1, COMPRESSION_ADOBE_DEFLATE},
    /* the right size, but YCbCr */
    {"TiledNotSubsampled", 25, 21, 16, 1, 1, COMPRESSION_ADOBE_DEFLATE},
    {"StripSubsampled", 24, 20, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    /* a fractional block row at the bottom */
    {"StripOddSubsampled", 25, 21, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    {"StripNotSubsampled", 25, 21, 0, 1, 1, COMPRESSION_ADOBE_DEFLATE},
    /* the other Deflate tag value */
    {"DeflateTiledMixedFullAndPartial", 25, 21, 16, 2, 2, COMPRESSION_DEFLATE},
    /* codecs that are never passed through take the same conversion */
    {"LzwTiledMixedFullAndPartial", 25, 21, 16, 2, 2, COMPRESSION_LZW},
    {"PackBitsTiledMixedFullAndPartial", 25, 21, 16, 2, 2,
     COMPRESSION_PACKBITS},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfDeflateYcbcr,
                         testing::ValuesIn(kPackedYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* With -z, the converted tiles are Deflate-compressed by tiff2pdf, and
 * each must inflate to the RGB of its part of the image. */
TEST(Tiff2PdfDeflateYcbcrZip, CompressedOutputInflatesToTheRgbaRendering)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const PackedYcbcr &image = kPackedYcbcrImages[0];
    const uint32_t tile = image.tile;
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_zip.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_zip.pdf");
    const std::string wrapper = scratch.add("tool_tiff2pdf_ycbcr_zip-w.tiff");
    ASSERT_TRUE(writePackedYcbcr(in, image));
    const ToolResult result = runTool("tiff2pdf", {"-z", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    const std::vector<std::string> streams = imageStreams(pdf);
    const uint32_t across = (image.width + tile - 1) / tile;
    std::vector<std::string> tiles;
    for (size_t t = 0; t < streams.size(); t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tile;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tile;
        const uint32_t size = std::min(tile, image.width - x0) *
                              std::min(tile, image.length - y0) * 3;
        const std::optional<std::string> inflated =
            inflatePdfStream(wrapper, streams[t], size);
        ASSERT_TRUE(inflated.has_value())
            << "image stream " << t << " does not inflate to " << size
            << " bytes";
        tiles.push_back(*inflated);
    }
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    EXPECT_TRUE(rgbTilesMatch(tiles, *expected, tile, tile));
}

/* RGB Deflate data needs no conversion and is still passed through: the
 * stream of each full tile is the tile's raw data. */
TEST(Tiff2PdfDeflatePassthrough, RgbTilesStillPassThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_rgb_zip_tiled.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_rgb_zip_tiled.pdf");
    /* 157x151 in 64x64 tiles: tiles 0, 1, 3 and 4 are full */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "zip", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_TRUE(tifftest::contains(pdf, "/FlateDecode"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 9u);
    for (const uint32_t t : {0u, 1u, 3u, 4u})
    {
        const std::string raw = readRawStrile(in, t);
        ASSERT_FALSE(raw.empty()) << "tile " << t;
        EXPECT_EQ(streams[t].compare(0, raw.size(), raw), 0)
            << "tile " << t << " is not passed through";
    }
}

/* The same for a single-strip image. */
TEST(Tiff2PdfDeflatePassthrough, RgbStripStillPassesThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_rgb_zip_strip.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_rgb_zip_strip.pdf");
    const ToolResult cp = runTool(
        "tiffcp", {"-c", "zip", "-r", "1000", imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_TRUE(tifftest::contains(pdf, "/FlateDecode"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 1u);
    const std::string raw = readRawStrile(in, 0);
    ASSERT_FALSE(raw.empty());
    EXPECT_EQ(streams[0].compare(0, raw.size(), raw), 0)
        << "the strip is not passed through";
}

/* ------------------------- old-style JPEG ---------------------------- */

std::string imageTestName(const testing::TestParamInfo<ToolImage> &info)
{
    std::string name = info.param.name;
    for (char &c : name)
    {
        if (c == '.' || c == '-')
        {
            c = '_';
        }
    }
    return name;
}

class Tiff2PdfOjpeg : public testing::TestWithParam<ToolImage>
{
};

/* tiff2pdf passed OJPEG data through by default, and that failed for
 * every image with "Bad JPEGQTables field" (#1146).  The image is now
 * decoded: the default output is uncompressed RGB, which must be the
 * RGBA rendering of the source. */
TEST_P(Tiff2PdfOjpeg, DecodesToTheRgbaRenderingOfTheSource)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    tifftest::ScratchFiles scratch;
    const std::string out =
        scratch.add(std::string("tool_tiff2pdf_") + GetParam().name + ".pdf");
    checkRgbConversion(imagePath(GetParam().name), out, {});
}

/* Convert @p source with -j, which re-encodes the decoded data as one JPEG
 * stream, and check that the stream is valid, keeps the chroma subsampling
 * of the source and decodes to the pixels of @p expectedSource.  @p prefix
 * names the scratch files. */
void checkJpegOutput(const std::string &source,
                     const std::string &expectedSource,
                     const std::string &prefix)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add(prefix + ".pdf");
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, source});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_FALSE(tifftest::contains(result.errors, "JPEGQTables"))
        << result.errors;

    const std::string pdf = slurpFile(out);
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    const auto *jpeg =
        reinterpret_cast<const unsigned char *>(pdf.data()) + start;
    EXPECT_TRUE(checkJpegStructure(jpeg, length, 1, false));

    /* The stream must decode to the source's pixels, within the loss of
     * a JPEG re-encoding.  Converting packed subsampled data as if it
     * were pixels (partial right-edge tiles) or dropping the source's
     * ReferenceBlackWhite shows as a much larger mean difference. */
    StripLayout layout;
    ASSERT_TRUE(readJpegFrame(jpeg, length, layout));
    /* Re-encoding from RGB subsampled 2x2 by default (#1213). */
    StripLayout sourceLayout;
    ASSERT_TRUE(readStripLayout(source, sourceLayout));
    EXPECT_EQ(layout.subsampling[0], sourceLayout.subsampling[0]);
    EXPECT_EQ(layout.subsampling[1], sourceLayout.subsampling[1]);
    const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
    ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, length));
    std::string error;
    const std::optional<DecodedImage> expected =
        decodeRGBA(expectedSource, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const std::optional<DecodedImage> actual = decodeRGBA(wrapped, 0, &error);
    ASSERT_TRUE(actual.has_value()) << error;
    ASSERT_EQ(actual->width, expected->width);
    ASSERT_EQ(actual->height, expected->height);
    EXPECT_LE(meanChannelDifference(*expected, 0, 0, *actual, expected->width,
                                    expected->height),
              4.0)
        << "mean channel difference from the source";
}

/* -j re-encodes the decoded data as one JPEG stream. */
TEST_P(Tiff2PdfOjpeg, JpegOutputIsAValidJpegStream)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const std::string source = imagePath(GetParam().name);
    checkJpegOutput(source, source,
                    std::string("tool_tiff2pdf_j_") + GetParam().name);
}

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfOjpeg,
                         testing::ValuesIn(tifftest::kOjpegImages),
                         imageTestName);

/* Set the Orientation of the classic TIFF file @p path to @p orientation,
 * by rewriting the value of the entry in its first directory in place:
 * tiffset cannot rewrite an OJPEG directory, as libtiff cannot write its
 * JPEGInterchangeFormat tags. */
testing::AssertionResult setOrientationInPlace(const std::string &path,
                                               uint16_t orientation)
{
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    unsigned char header[8] = {};
    file.read(reinterpret_cast<char *>(header), sizeof(header));
    if (!file.good() || (header[0] != 'I' && header[0] != 'M'))
    {
        return testing::AssertionFailure() << path << " is not a TIFF file";
    }
    const bool big = header[0] == 'M';
    const auto get16 = [big](const unsigned char *p)
    {
        return static_cast<uint16_t>(big ? (p[0] << 8) | p[1]
                                         : (p[1] << 8) | p[0]);
    };
    const auto get32 = [big](const unsigned char *p)
    {
        return big ? (static_cast<uint32_t>(p[0]) << 24) |
                         (static_cast<uint32_t>(p[1]) << 16) |
                         (static_cast<uint32_t>(p[2]) << 8) | p[3]
                   : (static_cast<uint32_t>(p[3]) << 24) |
                         (static_cast<uint32_t>(p[2]) << 16) |
                         (static_cast<uint32_t>(p[1]) << 8) | p[0];
    };
    if (get16(header + 2) != 42)
    {
        return testing::AssertionFailure() << path << " is not classic TIFF";
    }
    const uint32_t ifd = get32(header + 4);
    unsigned char countBytes[2] = {};
    file.seekg(ifd);
    file.read(reinterpret_cast<char *>(countBytes), sizeof(countBytes));
    const uint16_t count = get16(countBytes);
    for (uint16_t i = 0; file.good() && i < count; i++)
    {
        unsigned char entry[12] = {};
        file.read(reinterpret_cast<char *>(entry), sizeof(entry));
        if (get16(entry) != TIFFTAG_ORIENTATION)
        {
            continue;
        }
        if (get16(entry + 2) != TIFF_SHORT || get32(entry + 4) != 1)
        {
            return testing::AssertionFailure()
                   << path << " has an unexpected Orientation entry";
        }
        const unsigned char value[2] = {
            static_cast<unsigned char>(big ? orientation >> 8
                                           : orientation & 0xff),
            static_cast<unsigned char>(big ? orientation & 0xff
                                           : orientation >> 8)};
        file.seekp(static_cast<std::streamoff>(ifd) + 2 +
                   static_cast<std::streamoff>(i) * 12 + 8);
        file.write(reinterpret_cast<const char *>(value), sizeof(value));
        return file.good()
                   ? testing::AssertionSuccess()
                   : testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionFailure() << path << " has no Orientation entry";
}

/* An OJPEG image (2x1 subsampled, in strips) with Orientation
 * GetParam(): one of each flip class, H, V, transpose and H, transpose
 * and V. */
class Tiff2PdfOjpegOrientation : public testing::TestWithParam<uint16_t>
{
  protected:
    static constexpr const char *kImage =
        "ojpeg_chewey_subsamp21_multi_strip.tiff";

    /* Copy kImage to @p path with Orientation GetParam(). */
    testing::AssertionResult writeOriented(const std::string &path) const
    {
        std::error_code ec;
        std::filesystem::copy_file(
            imagePath(kImage), path,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
        {
            return testing::AssertionFailure()
                   << "cannot copy " << kImage << ": " << ec.message();
        }
        return setOrientationInPlace(path, GetParam());
    }
};

/* OJPEG is decoded since !1200, and so took the untiled conversion that
 * applied the orientation twice (#1198). */
TEST_P(Tiff2PdfOjpegOrientation, DefaultOutputIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_ojpeg_o" + std::to_string(GetParam());
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeOriented(in));
    checkRgbConversion(in, out, {}, imagePath(kImage));
    checkPlacedLikeRgb(scratch, in, out, prefix);
}

/* -j re-encodes from the same conversion. */
TEST_P(Tiff2PdfOjpegOrientation, JpegOutputIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_ojpeg_j_o" + std::to_string(GetParam());
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeOriented(in));
    checkJpegOutput(in, imagePath(kImage), prefix);
}

INSTANTIATE_TEST_SUITE_P(Orientations, Tiff2PdfOjpegOrientation,
                         testing::Values<uint16_t>(2, 4, 6, 8),
                         orientationTestName);

/* OJPEG with separate planes stays refused, without reaching the
 * decoder.  A library built with deferred strile loading does not open the
 * file, so the tool's check is not reached. */
TEST(Tiff2PdfOjpegSeparate, SeparatePlanesFailCleanly)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
#ifdef DEFER_STRILE_LOAD
    GTEST_SKIP() << "built with deferred strile loading, the library does not "
                    "open the file";
#else
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_ojpeg_separate.pdf");
    const ToolResult result = runTool(
        "tiff2pdf",
        {"-o", out, imagePath("ojpeg_separate_planes_missing_sos.tiff")});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(tifftest::contains(
        result.errors,
        "with OJPEG compression and separated planar configuration"))
        << result.errors;
#endif
}

} // namespace
