/*
 * Command-line tests of tiff2pdf: YCbCr images re-encoded as JPEG, their
 * subsampling, coefficients and reference black and white.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* ----------------------- YCbCr re-encoded as JPEG ---------------------- */

/* Check that the image streams of @p pdf are JPEG streams holding
 * @p expected, cut as rgbTilesMatch() describes, each decoding to its part
 * of @p expected within a mean channel difference of @p maxMean: the loss
 * of a JPEG re-encoding.  Each stream is decoded through a single-strip
 * JPEG TIFF that wraps it, named after @p prefix.  The message gives the
 * mean of every stream. */
testing::AssertionResult
jpegTilesMatch(tifftest::ScratchFiles &scratch, const std::string &prefix,
               const std::string &pdf, const DecodedImage &expected,
               uint32_t tileWidth, uint32_t tileLength, double maxMean)
{
    if (!tifftest::contains(pdf, "/DCTDecode"))
    {
        return testing::AssertionFailure() << "no /DCTDecode image stream";
    }
    const std::vector<std::string> streams = imageStreams(pdf);
    const uint32_t across = (expected.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected.height + tileLength - 1) / tileLength;
    if (streams.size() != static_cast<size_t>(across) * down)
    {
        return testing::AssertionFailure()
               << streams.size() << " image streams instead of "
               << static_cast<size_t>(across) * down;
    }
    std::ostringstream means;
    means << std::fixed << std::setprecision(2);
    bool match = true;
    for (size_t t = 0; t < streams.size(); t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected.width - x0);
        const uint32_t h = std::min(tileLength, expected.height - y0);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[t].data());
        StripLayout layout;
        if (!readJpegFrame(jpeg, streams[t].size(), layout))
        {
            return testing::AssertionFailure()
                   << "image stream " << t
                   << " is not a baseline three-component JPEG stream";
        }
        const std::string wrapped =
            scratch.add(prefix + "-" + std::to_string(t) + ".tiff");
        std::string error;
        if (!wrapJpegStream(wrapped, layout, jpeg, streams[t].size()))
        {
            return testing::AssertionFailure()
                   << "cannot wrap image stream " << t;
        }
        const std::optional<DecodedImage> actual =
            decodeRGBA(wrapped, 0, &error);
        if (!actual.has_value())
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " does not decode: " << error;
        }
        if (actual->width < w || actual->height < h)
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " is " << actual->width << "x"
                   << actual->height << " instead of " << w << "x" << h;
        }
        const double mean =
            meanChannelDifference(expected, x0, y0, *actual, w, h);
        means << " " << t << ": " << mean;
        match = match && mean <= maxMean;
    }
    if (!match)
    {
        return testing::AssertionFailure()
               << "mean channel difference per image stream above " << maxMean
               << " for some:" << means.str();
    }
    return testing::AssertionSuccess()
           << "mean channel difference per image stream:" << means.str();
}

/* Decode the single-strip, 8-bit contiguous YCbCr image @p path written by
 * writePackedYcbcr() with TIFFYCbCrtoRGB(), block by block, independently
 * of the RGBA interface. */
std::optional<DecodedImage> decodePackedYcbcr(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t hs = 0;
    uint16_t vs = 0;
    float *coefficients = nullptr;
    float *refBlackWhite = nullptr;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING, &hs, &vs);
    TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRCOEFFICIENTS, &coefficients);
    TIFFGetFieldDefaulted(tif, TIFFTAG_REFERENCEBLACKWHITE, &refBlackWhite);
    std::vector<unsigned char> data(static_cast<size_t>(TIFFStripSize(tif)));
    TIFFYCbCrToRGB *ycbcr = TIFFYCbCrToRGBAlloc();
    const bool ok =
        !TIFFIsTiled(tif) && TIFFNumberOfStrips(tif) == 1 && ycbcr != nullptr &&
        TIFFYCbCrToRGBInit(ycbcr, coefficients, refBlackWhite) >= 0 &&
        TIFFReadEncodedStrip(tif, 0, data.data(),
                             static_cast<tmsize_t>(data.size())) >= 0;
    TIFFClose(tif);
    if (!ok)
    {
        TIFFYCbCrToRGBFree(ycbcr);
        return std::nullopt;
    }
    DecodedImage image;
    image.width = width;
    image.height = length;
    image.pixels.resize(static_cast<size_t>(width) * length);
    const uint32_t blocksAcross = (width + hs - 1) / hs;
    const size_t blockSize = static_cast<size_t>(hs) * vs + 2;
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            const unsigned char *block =
                data.data() +
                (static_cast<size_t>(y / vs) * blocksAcross + x / hs) *
                    blockSize;
            uint32_t r = 0;
            uint32_t g = 0;
            uint32_t b = 0;
            TIFFYCbCrtoRGB(ycbcr, block[(y % vs) * hs + x % hs],
                           block[blockSize - 2], block[blockSize - 1], &r, &g,
                           &b);
            image.pixels[static_cast<size_t>(y) * width + x] =
                r | (g << 8) | (b << 16) | 0xff000000U;
        }
    }
    TIFFYCbCrToRGBFree(ycbcr);
    return image;
}

/* Convert @p source with tiff2pdf and @p options into @p pdfFile, and check
 * as jpegTilesMatch() does that the PDF holds @p reference, or the RGBA
 * rendering of @p source if that is not set, tiled as the source is,
 * within a mean channel difference of @p maxMean per tile. */
void checkJpegTiles(tifftest::ScratchFiles &scratch, const std::string &source,
                    const std::string &pdfFile,
                    const std::vector<std::string> &options,
                    double maxMean = 4.0,
                    const std::optional<DecodedImage> &reference = std::nullopt)
{
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    if (TIFFIsTiled(tif))
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    }
    else
    {
        TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &tileLength);
    }
    TIFFClose(tif);
    ASSERT_NE(tileWidth, 0u);
    ASSERT_NE(tileLength, 0u);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);

    std::string error;
    const std::optional<DecodedImage> expected =
        reference.has_value() ? reference : decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << source << ": " << error;
    EXPECT_TRUE(jpegTilesMatch(scratch, pdfFile, slurpFile(pdfFile), *expected,
                               tileWidth, tileLength, maxMean));
}

class Tiff2PdfYcbcrJpeg : public testing::TestWithParam<PackedYcbcr>
{
  protected:
    /* Skip unless JPEG and the compression of the image are configured. */
    static bool configured()
    {
        return TIFFIsCODECConfigured(COMPRESSION_JPEG) != 0 &&
               TIFFIsCODECConfigured(GetParam().compression) != 0;
    }
};

/* With -j, tiff2pdf re-encoded YCbCr from its packed samples, and cropped
 * those of a partial right-edge tile as if they were rows of pixels: the
 * blocks of a subsampled image were cut apart, and the tile decoded to
 * noise (#1213).  The edge tiles are now cropped by whole blocks and
 * re-encoded from their samples.  The smooth image survives the
 * re-encoding at -q 100 with a mean channel difference of about 1.5 at
 * most; the broken edge tiles were 30-40 off. */
TEST_P(Tiff2PdfYcbcrJpeg, PartialRightEdgeTilesMatchTheRgbaRendering)
{
    if (!configured())
    {
        GTEST_SKIP() << "JPEG or compression " << GetParam().compression
                     << " is not configured";
    }
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_j_") + GetParam().name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, GetParam(), YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
    /* re-encoded from the cropped YCbCr samples, not converted to RGB */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/ColorTransform"));
}

/* With -j, tiff2pdf copied the ReferenceBlackWhite of the source into the
 * JPEG data only as a TIFF tag, which DCTDecode never sees: the PDF showed
 * the YCbCr as if it were full range (#1213). */
TEST_P(Tiff2PdfYcbcrJpeg, ReferenceBlackWhiteIsApplied)
{
    if (!configured())
    {
        GTEST_SKIP() << "JPEG or compression " << GetParam().compression
                     << " is not configured";
    }
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_rbw_") + GetParam().name;
    const std::string plain = scratch.add(prefix + "-plain.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(plain, GetParam(), YcbcrPattern::Smooth));
    ASSERT_TRUE(writePackedYcbcr(in, GetParam(), YcbcrPattern::Smooth, true));

    /* The control: the ReferenceBlackWhite changes the rendering. */
    std::string error;
    const std::optional<DecodedImage> withRbw = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(withRbw.has_value()) << error;
    const std::optional<DecodedImage> withoutRbw = decodeRGBA(plain, 0, &error);
    ASSERT_TRUE(withoutRbw.has_value()) << error;
    ASSERT_GT(meanChannelDifference(*withoutRbw, 0, 0, *withRbw, withRbw->width,
                                    withRbw->height),
              10.0)
        << "the ReferenceBlackWhite of the fixture makes no difference";

    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
}

constexpr PackedYcbcr kSmoothYcbcrImages[] = {
    /* one full, a partial right-edge, a partial bottom and a corner tile */
    {"DeflateTiled22", 25, 21, 16, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    {"DeflateTiled21", 25, 21, 16, 2, 1, COMPRESSION_ADOBE_DEFLATE},
    {"LzwTiled22", 25, 21, 16, 2, 2, COMPRESSION_LZW},
    {"PackBitsTiled22", 25, 21, 16, 2, 2, COMPRESSION_PACKBITS},
    {"NoneTiled22", 25, 21, 16, 2, 2, COMPRESSION_NONE},
    /* strips are never cropped across */
    {"DeflateStripOdd22", 25, 21, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpeg,
                         testing::ValuesIn(kSmoothYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* The case the review of !1200 gave: Y = 80 with luma
 * ReferenceBlackWhite 64-196 is RGB 30, and -j made it 80 (#1213). */
TEST(Tiff2PdfYcbcrJpegLevel, FlatReferenceBlackWhiteKeepsItsLevel)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_flat_rbw";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {
        "Flat", 24, 20, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Flat, true));

    /* The control: (80 - 64) * 255 / (196 - 64) is 30.9. */
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const uint32_t p = expected->pixels[0];
    EXPECT_NEAR(TIFFGetR(p), 30, 1);
    EXPECT_NEAR(TIFFGetG(p), 30, 1);
    EXPECT_NEAR(TIFFGetB(p), 30, 1);

    const ToolResult result =
        runTool("tiff2pdf", {"-j", "-q", "100", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(out);
    /* the image needs the RGB conversion, whose YCbCr DCTDecode converts */
    EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 1u);
    const auto *jpeg =
        reinterpret_cast<const unsigned char *>(streams[0].data());
    StripLayout layout;
    ASSERT_TRUE(readJpegFrame(jpeg, streams[0].size(), layout));
    const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
    ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, streams[0].size()));
    const std::optional<DecodedImage> actual = decodeRGBA(wrapped, 0, &error);
    ASSERT_TRUE(actual.has_value()) << error;
    ASSERT_EQ(actual->pixels.size(), expected->pixels.size());
    for (size_t i = 0; i < actual->pixels.size(); i++)
    {
        const uint32_t q = actual->pixels[i];
        for (const uint32_t channel : {TIFFGetR(q), TIFFGetG(q), TIFFGetB(q)})
        {
            ASSERT_NEAR(channel, 30, 3) << "pixel " << i;
        }
    }
}

/* New-style JPEG that is not passed through (-n) took the same path as the
 * other codecs, and its partial right-edge tiles broke the same way
 * (#1197, #1213).  Its tiles are now re-encoded from their cropped
 * samples.  The reference is the RGBA interface, which has libjpeg convert
 * this image, as it keeps the default colour tags (#1225). */
TEST(Tiff2PdfYcbcrJpegNewStyle, ReencodedTilesMatch)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_jpeg_jn";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* JPEG takes packed YCbCr in its default JPEGCOLORMODE_RAW */
    const PackedYcbcr image = {"Jpeg", 25, 21, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-n", "-q", "100"}, 1.0);
    /* re-encoded from the cropped YCbCr samples, not converted to RGB */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/ColorTransform"));
}

/* New-style JPEG with luma ReferenceBlackWhite 64-196 that is not passed
 * through (-n) is converted to RGB by the RGBA interface, which now applies
 * the colour tags to JPEG data as to other codecs: Y = 80 is level 30,
 * where libjpeg's JFIF conversion gave 80 (#1225).  With -j, the RGB is
 * re-encoded as YCbCr JPEG for DCTDecode; without, it is written as it
 * is. */
TEST(Tiff2PdfYcbcrJpegNewStyle, ColourTagsAppliedWithN)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_jpeg_rbw";
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Jpeg", 32, 32, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Flat, true));

    {
        SCOPED_TRACE("-j -n -q 100");
        const std::string out = scratch.add(prefix + "-jn.pdf");
        const ToolResult result =
            runTool("tiff2pdf", {"-j", "-n", "-q", "100", "-o", out, in});
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::string pdf = slurpFile(out);
        EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
        const std::vector<std::string> streams = imageStreams(pdf);
        ASSERT_EQ(streams.size(), 1u);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[0].data());
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(jpeg, streams[0].size(), layout));
        const std::string wrapped = scratch.add(prefix + "-jn-wrapped.tiff");
        ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, streams[0].size()));
        std::string error;
        const std::optional<DecodedImage> actual =
            decodeRGBA(wrapped, 0, &error);
        ASSERT_TRUE(actual.has_value()) << error;
        ASSERT_EQ(actual->pixels.size(), 32u * 32u);
        std::string levels;
        for (const uint32_t q : actual->pixels)
        {
            for (const uint32_t channel :
                 {TIFFGetR(q), TIFFGetG(q), TIFFGetB(q)})
            {
                if (channel < 29 || channel > 31)
                {
                    levels += " " + std::to_string(channel);
                }
            }
        }
        EXPECT_TRUE(levels.empty())
            << "levels other than 30:" << levels.substr(0, 40);
    }
    {
        SCOPED_TRACE("-n");
        const std::string out = scratch.add(prefix + "-n.pdf");
        const ToolResult result = runTool("tiff2pdf", {"-n", "-o", out, in});
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::vector<std::string> streams = imageStreams(slurpFile(out));
        ASSERT_EQ(streams.size(), 1u);
        /* uncompressed RGB, possibly followed by an end of line */
        constexpr size_t kRgbBytes = size_t{32} * 32 * 3;
        ASSERT_GE(streams[0].size(), kRgbBytes);
        std::string levels;
        for (size_t i = 0; i < kRgbBytes; i++)
        {
            const unsigned char level =
                static_cast<unsigned char>(streams[0][i]);
            if (level != 30)
            {
                levels += " " + std::to_string(level);
            }
        }
        EXPECT_TRUE(levels.empty())
            << "levels other than 30:" << levels.substr(0, 40);
    }
}

/* JPEG data that is passed through with -j is unchanged: the stream of each
 * full tile holds the tile's raw data after the JPEGTables, and keeps its
 * YCbCr, so it needs no colour transform. */
TEST(Tiff2PdfYcbcrJpegNewStyle, PassedThroughTilesAreUnchanged)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_jpeg_j.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_jpeg_j.pdf");
    /* 157x151 in 64x64 tiles: tiles 0, 1, 3 and 4 are full */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, "/ColorTransform"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 9u);
    for (const uint32_t t : {0u, 1u, 3u, 4u})
    {
        const std::string raw = readRawStrile(in, t);
        ASSERT_GT(raw.size(), 2u) << "tile " << t;
        /* the raw tile without its SOI marker */
        EXPECT_NE(streams[t].find(raw.substr(2)), std::string::npos)
            << "tile " << t << " is not passed through";
    }
}

class Tiff2PdfYcbcrJpegSubsampling : public testing::TestWithParam<PackedYcbcr>
{
};

/* The JPEG data re-encoded with -j keeps the chroma subsampling of the
 * source, including in the partial right-edge tiles, which are cropped by
 * whole blocks.  Re-encoding from RGB would subsample 2x2 by default, and
 * so halve the chroma resolution of a 2x1 source (#1213); the OJPEG tests,
 * whose 2x1 strips are converted to RGB, guard against that. */
TEST_P(Tiff2PdfYcbcrJpegSubsampling, SourceSubsamplingIsKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_sub_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::vector<std::string> streams = imageStreams(slurpFile(out));
    ASSERT_EQ(streams.size(), 4u);
    for (size_t t = 0; t < streams.size(); t++)
    {
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(
            reinterpret_cast<const unsigned char *>(streams[t].data()),
            streams[t].size(), layout))
            << "image stream " << t;
        EXPECT_EQ(layout.subsampling[0], image.hs) << "image stream " << t;
        EXPECT_EQ(layout.subsampling[1], image.vs) << "image stream " << t;
    }
}

constexpr PackedYcbcr kSubsampledYcbcrImages[] = {
    {"Lzw11", 25, 21, 16, 1, 1, COMPRESSION_LZW},
    {"Lzw21", 25, 21, 16, 2, 1, COMPRESSION_LZW},
    {"Lzw22", 25, 21, 16, 2, 2, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegSubsampling,
                         testing::ValuesIn(kSubsampledYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

class Tiff2PdfYcbcrJpegConvertedSubsampling
    : public testing::TestWithParam<PackedYcbcr>
{
};

/* The same for an image converted to RGB, here for its ReferenceBlackWhite:
 * libjpeg subsamples the RGB with the factors of the source, not its
 * default of 2x2, in strips and in tiles. */
TEST_P(Tiff2PdfYcbcrJpegConvertedSubsampling, SourceSubsamplingIsKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_conv_sub_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, true));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    /* the stream holds the YCbCr libjpeg made from the RGB */
    EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), image.tile != 0 ? 4u : 1u);
    for (size_t t = 0; t < streams.size(); t++)
    {
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(
            reinterpret_cast<const unsigned char *>(streams[t].data()),
            streams[t].size(), layout))
            << "image stream " << t;
        EXPECT_EQ(layout.subsampling[0], image.hs) << "image stream " << t;
        EXPECT_EQ(layout.subsampling[1], image.vs) << "image stream " << t;
    }
}

constexpr PackedYcbcr kConvertedSubsampledYcbcrImages[] = {
    {"Lzw11", 25, 21, 0, 1, 1, COMPRESSION_LZW},
    {"Lzw21", 25, 21, 0, 2, 1, COMPRESSION_LZW},
    {"LzwTiled11", 25, 21, 16, 1, 1, COMPRESSION_LZW},
    {"LzwTiled21", 25, 21, 16, 2, 1, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegConvertedSubsampling,
                         testing::ValuesIn(kConvertedSubsampledYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* libjpeg takes at most 10 blocks per MCU, so 4x4 subsampling (16 luma
 * blocks) cannot be kept: such an image is re-encoded with the default
 * subsampling instead of failing with "Sampling factors too large for
 * interleaved scan". */
TEST(Tiff2PdfYcbcrJpegSubsamplingLimit, FourByFourIsReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_sub_Lzw44";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Lzw44", 25, 21, 16, 4, 4, COMPRESSION_LZW};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
}

/* The same for a strip, whose samples would otherwise be re-encoded as
 * they are, needing no conversion for any other reason. */
TEST(Tiff2PdfYcbcrJpegSubsamplingLimit, FourByFourStripIsReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_sub_Lzw44Strip";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Lzw44Strip", 32, 32, 0, 4, 4, COMPRESSION_LZW};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
}

/* Images smaller than one subsampling block, which TIFF Technical Note #2
 * allows (the samples are padded to whole blocks).  With -j those that
 * need no conversion are re-encoded from their YCbCr samples, strips as
 * before #1213 sent every image through the RGB conversion, and tiles
 * cropped by whole blocks, where -j cropped through the blocks and wrote
 * noise before #1213. */
class Tiff2PdfYcbcrJpegSmall : public testing::TestWithParam<PackedYcbcr>
{
};

TEST_P(Tiff2PdfYcbcrJpegSmall, SmallerThanOneBlockIsReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_small_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    /* the reference decodes the strip; the tiled image has one full tile
     * whose samples the strip twin holds in the same order */
    PackedYcbcr strip = image;
    strip.tile = 0;
    const std::string twin = scratch.add(prefix + "-strip.tiff");
    ASSERT_TRUE(writePackedYcbcr(twin, strip, YcbcrPattern::Smooth));
    const std::optional<DecodedImage> expected = decodePackedYcbcr(twin);
    ASSERT_TRUE(expected.has_value());
    /* the control: the RGBA interface reads the image as the reference
     * does (#1226) */
    std::string error;
    const std::optional<DecodedImage> rgba = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(rgba.has_value()) << error;
    EXPECT_TRUE(tifftest::imagesIdentical(*expected, *rgba));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 1.5, expected);
}

constexpr PackedYcbcr kSmallYcbcrImages[] = {
    {"Lzw1x16", 1, 16, 0, 2, 2, COMPRESSION_LZW},
    {"Lzw16x1", 16, 1, 0, 2, 2, COMPRESSION_LZW},
    {"Lzw1x1", 1, 1, 0, 2, 2, COMPRESSION_LZW},
    {"Lzw3x16Sub42", 3, 16, 0, 4, 2, COMPRESSION_LZW},
    /* one full tile, which needs no cropping */
    {"LzwTiled16x1", 16, 1, 16, 2, 2, COMPRESSION_LZW},
    /* one partial right-edge tile, cropped to its first block column */
    {"LzwTiled1x16", 1, 16, 16, 2, 2, COMPRESSION_LZW},
    {"LzwTiled3x5Sub42", 3, 5, 16, 4, 2, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegSmall,
                         testing::ValuesIn(kSmallYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* An image smaller than one block that needs the RGB conversion, here for
 * its ReferenceBlackWhite, converts to its level, 30, with and without -j.
 * Before #1213 -j re-encoded its samples and lost the ReferenceBlackWhite
 * (RGB 80); after it, the RGBA interface refused the image both ways
 * (#1226). */
TEST(Tiff2PdfYcbcrJpegSmallConverted, ConvertsToItsLevel)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_small_rbw";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Lzw1x16Rbw", 1, 16, 0, 2, 2, COMPRESSION_LZW};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Flat, true));

    /* -j: the RGB conversion, whose YCbCr DCTDecode converts */
    {
        const ToolResult result =
            runTool("tiff2pdf", {"-j", "-q", "100", "-o", out, in});
        EXPECT_FALSE(result.signalled) << result.errors;
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::string pdf = slurpFile(out);
        EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
        const std::vector<std::string> streams = imageStreams(pdf);
        ASSERT_EQ(streams.size(), 1u);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[0].data());
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(jpeg, streams[0].size(), layout));
        const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
        ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, streams[0].size()));
        std::string error;
        const std::optional<DecodedImage> actual =
            decodeRGBA(wrapped, 0, &error);
        ASSERT_TRUE(actual.has_value()) << error;
        ASSERT_EQ(actual->pixels.size(), 16u);
        for (size_t i = 0; i < actual->pixels.size(); i++)
        {
            const uint32_t q = actual->pixels[i];
            for (const uint32_t channel :
                 {TIFFGetR(q), TIFFGetG(q), TIFFGetB(q)})
            {
                EXPECT_NEAR(channel, 30, 1) << "-j pixel " << i;
            }
        }
    }

    /* without -j: uncompressed RGB */
    {
        const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
        EXPECT_FALSE(result.signalled) << result.errors;
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::string pdf = slurpFile(out);
        EXPECT_TRUE(tifftest::contains(pdf, "/DeviceRGB"));
        const std::vector<std::string> streams = imageStreams(pdf);
        ASSERT_EQ(streams.size(), 1u);
        const size_t samples = size_t{16} * 3; /* 1x16 RGB */
        ASSERT_GE(streams[0].size(), samples);
        for (size_t i = 0; i < samples; i++)
        {
            EXPECT_NEAR(static_cast<unsigned char>(streams[0][i]), 30, 1)
                << "sample " << i;
        }
    }
}

class Tiff2PdfYcbcrJpegSaturated : public testing::TestWithParam<PackedYcbcr>
{
};

/* The review of !1205: the RGB conversion clips colours outside the RGB
 * gamut pixel by pixel, and libjpeg then subsamples the chroma of the
 * clipped pixels, which is not that of the source: at -q 100 the image of
 * luma alternating 15 and 235 with Cb = 220 and Cr = 230 was 7.17 levels
 * off.  Images that need no conversion are re-encoded from their YCbCr
 * samples, which keep the chroma, and so are partial right-edge tiles,
 * cropped by whole blocks: a partial tile sent the whole image through
 * the conversion, also 7.17 off.  Only the images that need the conversion
 * for their colour tags, OJPEG, 4x4 subsampling or RowsPerStrip still pay
 * this cost. */
TEST_P(Tiff2PdfYcbcrJpegSaturated, ChromaIsKeptAtFullQuality)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_sat_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Saturated));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 0.5);
}

constexpr PackedYcbcr kSaturatedYcbcrImages[] = {
    {"LzwStrip22", 32, 32, 0, 2, 2, COMPRESSION_LZW},
    {"LzwTiledFull22", 32, 32, 16, 2, 2, COMPRESSION_LZW},
    /* one full and one partial right-edge tile */
    {"LzwTiledPartial22", 24, 16, 16, 2, 2, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegSaturated,
                         testing::ValuesIn(kSaturatedYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* The samples of separate-plane YCbCr are not packed blocks, so the crop of
 * the partial right-edge tiles by whole subsampling blocks (#1213), which
 * is for contiguous data, must not take them, with or without -j.  It did,
 * and failed with "Can't crop tile" when the subsampling does not divide
 * the tile, here 3x1 in 16x16 tiles, which tiff2pdf converted before.
 * tiff2pdf does not convert separate-plane YCbCr correctly in any mode
 * (#1232); the test checks only that its edge tiles take the crop they took
 * before. */
TEST(Tiff2PdfYcbcrSeparate, EdgeTilesAreNotCroppedAsPackedBlocks)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_separate.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_separate.pdf");
    {
        TIFF *tif = TIFFOpen(in.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 40);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 40);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE);
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 3, 1);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
        const tmsize_t size = TIFFTileSize(tif);
        ASSERT_GT(size, 0);
        std::vector<unsigned char> samples(static_cast<size_t>(size), 128);
        bool written = true;
        for (ttile_t t = 0; t < TIFFNumberOfTiles(tif); t++)
        {
            written = written && TIFFWriteEncodedTile(tif, t, samples.data(),
                                                      size) == size;
        }
        TIFFClose(tif);
        ASSERT_TRUE(written);
    }
    const auto check = [&](const std::vector<std::string> &args)
    {
        const ToolResult result = runTool("tiff2pdf", args);
        EXPECT_FALSE(result.signalled) << result.errors;
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_FALSE(tifftest::contains(result.errors, "Can't crop tile"))
            << result.errors;
    };
    check({"-o", out, in});
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        check({"-j", "-o", out, in});
    }
}

/* The sampling factors of every component in the SOF marker of the
 * baseline JPEG stream @p jpeg, as {horizontal, vertical} pairs. */
testing::AssertionResult
jpegSamplingFactors(const std::string &jpeg,
                    std::vector<std::pair<int, int>> &factors)
{
    const auto *d = reinterpret_cast<const unsigned char *>(jpeg.data());
    const size_t len = jpeg.size();
    for (size_t i = 2; i + 9 < len;)
    {
        if (d[i] != 0xff || d[i + 1] == 0xda)
        {
            break;
        }
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (d[i + 1] == 0xc0 || d[i + 1] == 0xc1)
        {
            const size_t ncomp = d[i + 9];
            if (seglen != 8 + 3 * ncomp || i + 2 + seglen > len)
            {
                return testing::AssertionFailure() << "malformed SOF marker";
            }
            factors.clear();
            for (size_t c = 0; c < ncomp; c++)
            {
                const unsigned char hv = d[i + 11 + 3 * c];
                factors.emplace_back(hv >> 4, hv & 0x0f);
            }
            return testing::AssertionSuccess();
        }
        i += 2 + seglen;
    }
    return testing::AssertionFailure() << "no baseline SOF marker";
}

class Tiff2PdfYcbcrSubsamplingTag : public testing::TestWithParam<bool>
{
};

/* YCbCrSubsampling values other than 1, 2 and 4, which TIFF does not
 * allow, are not passed to the JPEG encoder (the review of !1205).  libtiff
 * refuses to open contiguous YCbCr with such values, but not separate-plane
 * YCbCr, which tiff2pdf -j re-encodes from its samples, and whose
 * subsampling it copied to the output unchecked.  That did not change the
 * output, since only the first plane is encoded, as one component:
 * tiff2pdf does not convert separate-plane YCbCr correctly (#1232, see
 * Tiff2PdfYcbcrSeparate above), and this test does not pin that.  So the
 * test passes without the check too: it pins that the conversion succeeds
 * and that every component is sampled as TIFF and libjpeg allow, and,
 * under UBSan, that the factors are checked before they are multiplied,
 * since 65535 squared overflows int. */
TEST_P(Tiff2PdfYcbcrSubsamplingTag, InvalidValuesConvert)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const bool tiled = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix = std::string("tool_tiff2pdf_ycbcr_sub_tag_") +
                               (tiled ? "tiled" : "strip");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const uint16_t kInvalid[][2] = {{3, 2}, {8, 1}, {1, 3}, {65535, 65535}};
    for (const auto &sub : kInvalid)
    {
        SCOPED_TRACE(testing::Message()
                     << "YCbCrSubsampling " << sub[0] << "," << sub[1]);
        {
            TIFF *tif = TIFFOpen(in.c_str(), "w");
            ASSERT_NE(tif, nullptr);
            TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 32);
            TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 32);
            TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
            TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
            TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE);
            TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, sub[0], sub[1]);
            TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
            if (tiled)
            {
                TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
                TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
            }
            else
            {
                TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 32);
            }
            const tmsize_t size =
                tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
            ASSERT_GT(size, 0);
            std::vector<unsigned char> samples(static_cast<size_t>(size), 128);
            const uint32_t count =
                tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
            bool written = true;
            for (uint32_t s = 0; s < count; s++)
            {
                written =
                    written &&
                    (tiled ? TIFFWriteEncodedTile(tif, s, samples.data(), size)
                           : TIFFWriteEncodedStrip(tif, s, samples.data(),
                                                   size)) == size;
            }
            TIFFClose(tif);
            ASSERT_TRUE(written);
        }
        const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
        EXPECT_FALSE(result.signalled) << result.errors;
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::vector<std::string> streams = imageStreams(slurpFile(out));
        ASSERT_EQ(streams.size(), tiled ? 4u : 1u);
        for (size_t t = 0; t < streams.size(); t++)
        {
            std::vector<std::pair<int, int>> factors;
            ASSERT_TRUE(jpegSamplingFactors(streams[t], factors))
                << "image stream " << t;
            int blocks = 0;
            for (const auto &[h, v] : factors)
            {
                EXPECT_TRUE(h == 1 || h == 2 || h == 4)
                    << "image stream " << t << ": horizontal factor " << h;
                EXPECT_TRUE(v == 1 || v == 2 || v == 4)
                    << "image stream " << t << ": vertical factor " << v;
                blocks += h * v;
            }
            EXPECT_LE(blocks, 10) << "image stream " << t;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Layouts, Tiff2PdfYcbcrSubsamplingTag, testing::Bool(),
                         [](const testing::TestParamInfo<bool> &info)
                         {
                             return std::string(info.param ? "Tiled" : "Strip");
                         });

/* DCTDecode assumes the JFIF coefficients, so an image with others is
 * converted to RGB, whatever its layout. */
TEST(Tiff2PdfYcbcrJpegCoefficients, OtherCoefficientsAreApplied)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_709.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_709.pdf");
    const PackedYcbcr image = {"Lzw709", 25, 21, 0, 2, 2, COMPRESSION_LZW};
    const float rec709[3] = {0.2126F, 0.7152F, 0.0722F};
    ASSERT_TRUE(
        writePackedYcbcr(in, image, YcbcrPattern::Smooth, false, rec709));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 2.5);
    /* the stream holds the YCbCr libjpeg made from the RGB */
    EXPECT_TRUE(tifftest::contains(slurpFile(out), "/ColorTransform 1"));
}

/* A RowsPerStrip that is not a multiple of the vertical subsampling, which
 * Technical Note #2 forbids, leaves a partial block row in each strip, so
 * the strips cannot be joined as packed samples: such an image is
 * converted to RGB. */
TEST(Tiff2PdfYcbcrJpegStrips, UnalignedRowsPerStripIsConverted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_rps5.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_rps5.pdf");
    const PackedYcbcr image = {"LzwRps5", 25, 21, 0, 2, 2, COMPRESSION_LZW};
    ASSERT_TRUE(
        writePackedYcbcr(in, image, YcbcrPattern::Smooth, false, nullptr, 5));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 3.0);
    /* the stream holds the YCbCr libjpeg made from the RGB */
    EXPECT_TRUE(tifftest::contains(slurpFile(out), "/ColorTransform 1"));
}

} // namespace
