/*
 * Command-line tests of tiff2pdf: CMYK images in JPEG streams.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* ---------------------------- CMYK JPEG data ---------------------------- */

/* A CMYK image (four samples, PhotometricInterpretation @p photometric:
 * Separated, or RGB, which tiff2pdf takes as inverse CMYK) with
 * @p compression, in square tiles of @p tile, or in strips of
 * @p rowsPerStrip rows if @p tile is 0, and for JPEG with the
 * JPEGTABLESMODE @p tablesMode. */
struct CmykImage
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint32_t tile;
    uint32_t rowsPerStrip;
    uint16_t compression;
    int tablesMode;
    uint16_t photometric = PHOTOMETRIC_SEPARATED;
};

void PrintTo(const CmykImage &image, std::ostream *os) { *os << image.name; }

/* The 8-bit samples of a CMYK image, four to a pixel, row by row. */
struct CmykSamples
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<unsigned char> samples;
};

/* Write @p image to @p path.  Each ink varies across the image in its own
 * way, the padding of the edge tiles too, so that the samples shown
 * transformed from YCCK, or in another order, differ from them. */
testing::AssertionResult writeCmykImage(const std::string &path,
                                        const CmykImage &image)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 4);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression);
    if (image.compression == COMPRESSION_JPEG)
    {
        TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, image.tablesMode);
    }
    const uint32_t blockWidth = image.tile != 0 ? image.tile : image.width;
    const uint32_t blockLength =
        image.tile != 0 ? image.tile : image.rowsPerStrip;
    if (image.tile != 0)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tile);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tile);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, image.rowsPerStrip);
    }
    const uint32_t count =
        image.tile != 0 ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    const uint32_t across = (image.width + blockWidth - 1) / blockWidth;
    const auto clamp = [](int value)
    { return static_cast<unsigned char>(std::clamp(value, 0, 255)); };
    std::vector<unsigned char> data(static_cast<size_t>(blockWidth) *
                                    blockLength * 4);
    bool written = true;
    for (uint32_t b = 0; written && b < count; b++)
    {
        const uint32_t ox = (b % across) * blockWidth;
        const uint32_t oy = (b / across) * blockLength;
        /* a strip ends at the end of the image, a tile is padded */
        const uint32_t rows = image.tile != 0
                                  ? blockLength
                                  : std::min(blockLength, image.length - oy);
        for (size_t p = 0; p < static_cast<size_t>(blockWidth) * rows; p++)
        {
            const int x = static_cast<int>(ox + p % blockWidth);
            const int y = static_cast<int>(oy + p / blockWidth);
            data[p * 4] = clamp(20 + x + y);
            data[p * 4 + 1] = clamp(200 - x + y / 2);
            data[p * 4 + 2] = clamp(100 + 2 * y - x / 2);
            data[p * 4 + 3] = clamp(10 + (x + y) / 2);
        }
        const size_t bytes = static_cast<size_t>(blockWidth) * rows * 4;
        const auto size = static_cast<tmsize_t>(bytes);
        written = image.tile != 0
                      ? TIFFWriteEncodedTile(tif, b, data.data(), size) >= 0
                      : TIFFWriteEncodedStrip(tif, b, data.data(), size) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* The CMYK samples that libtiff decodes from the image @p path, written by
 * writeCmykImage(). */
std::optional<CmykSamples> readCmykSamples(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    CmykSamples image;
    uint32_t blockWidth = 0;
    uint32_t blockLength = 0;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &image.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &image.height);
    const bool tiled = TIFFIsTiled(tif) != 0;
    if (tiled)
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &blockWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &blockLength);
    }
    else
    {
        blockWidth = image.width;
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &blockLength);
        blockLength = std::min(blockLength, image.height);
    }
    if (blockWidth == 0 || blockLength == 0)
    {
        TIFFClose(tif);
        return std::nullopt;
    }
    image.samples.assign(static_cast<size_t>(image.width) * image.height * 4,
                         0);
    std::vector<unsigned char> block(static_cast<size_t>(blockWidth) *
                                     blockLength * 4);
    const uint32_t across = (image.width + blockWidth - 1) / blockWidth;
    const uint32_t count =
        tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    bool read = true;
    for (uint32_t b = 0; read && b < count; b++)
    {
        const tmsize_t size = static_cast<tmsize_t>(block.size());
        read = tiled ? TIFFReadEncodedTile(tif, b, block.data(), size) >= 0
                     : TIFFReadEncodedStrip(tif, b, block.data(), size) >= 0;
        const uint32_t ox = (b % across) * blockWidth;
        const uint32_t oy = (b / across) * blockLength;
        const uint32_t w = std::min(blockWidth, image.width - ox);
        const uint32_t h = std::min(blockLength, image.height - oy);
        for (uint32_t y = 0; read && y < h; y++)
        {
            std::copy_n(block.data() + static_cast<size_t>(y) * blockWidth * 4,
                        static_cast<size_t>(w) * 4,
                        image.samples.data() +
                            ((static_cast<size_t>(oy) + y) * image.width + ox) *
                                4);
        }
    }
    TIFFClose(tif);
    if (!read)
    {
        return std::nullopt;
    }
    return image;
}

/* The CMYK samples that a DCTDecode filter shows for the four-component
 * baseline JPEG stream @p jpeg, with the /ColorTransform @p dictTransform
 * of its image dictionary (-1 if it gives none).  As the PDF specification
 * describes the filter, an Adobe APP14 marker in the stream says whether
 * the components are YCCK, and otherwise the /ColorTransform, which is 0
 * by default for four components; YCCK is transformed to CMYK.  The stream
 * is decoded by libtiff, which gives its components untransformed.  @p how
 * says which transform was applied. */
std::optional<CmykSamples>
decodeCmykStream(tifftest::ScratchFiles &scratch, const std::string &wrapped,
                 const std::string &jpeg, long dictTransform, std::string &how)
{
    const auto *d = reinterpret_cast<const unsigned char *>(jpeg.data());
    const size_t len = jpeg.size();
    CmykSamples image;
    for (size_t i = 2; i + 9 < len && image.width == 0;)
    {
        if (d[i] != 0xff || d[i + 1] == 0xda)
        {
            return std::nullopt;
        }
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (d[i + 1] == 0xc0 || d[i + 1] == 0xc1)
        {
            /* four components, none subsampled */
            if (seglen != 8 + 3 * 4 || i + 2 + seglen > len || d[i + 9] != 4)
            {
                return std::nullopt;
            }
            for (size_t c = 0; c < 4; c++)
            {
                if (d[i + 11 + 3 * c] != 0x11)
                {
                    return std::nullopt;
                }
            }
            image.height = (static_cast<uint32_t>(d[i + 5]) << 8) | d[i + 6];
            image.width = (static_cast<uint32_t>(d[i + 7]) << 8) | d[i + 8];
        }
        i += 2 + seglen;
    }
    if (image.width == 0 || image.height == 0)
    {
        return std::nullopt;
    }

    TIFF *tif = TIFFOpen(scratch.add(wrapped).c_str(), "w");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.height);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 4);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_SEPARATED);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, image.height);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    const bool written =
        TIFFWriteRawStrip(tif, 0, const_cast<char *>(jpeg.data()),
                          static_cast<tmsize_t>(len)) >= 0;
    TIFFClose(tif);
    if (!written)
    {
        return std::nullopt;
    }
    tif = TIFFOpen(wrapped.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    image.samples.assign(static_cast<size_t>(image.width) * image.height * 4,
                         0);
    const bool read =
        TIFFReadEncodedStrip(tif, 0, image.samples.data(),
                             static_cast<tmsize_t>(image.samples.size())) ==
        static_cast<tmsize_t>(image.samples.size());
    TIFFClose(tif);
    if (!read)
    {
        return std::nullopt;
    }

    const int adobe = jpegAdobeTransform(d, len);
    const bool ycck = adobe >= 0 ? adobe != 0 : dictTransform == 1;
    how = std::string(ycck ? "from YCCK" : "not transformed") + " (APP14 " +
          std::to_string(adobe) + ", /ColorTransform " +
          std::to_string(dictTransform) + ")";
    if (ycck)
    {
        const auto ink = [](double value)
        {
            /* the ink is the complement of the colour component */
            return static_cast<unsigned char>(
                255 - std::clamp(static_cast<int>(std::lround(value)), 0, 255));
        };
        for (size_t p = 0; p + 3 < image.samples.size(); p += 4)
        {
            const double y = image.samples[p];
            const double cb = image.samples[p + 1] - 128.0;
            const double cr = image.samples[p + 2] - 128.0;
            image.samples[p] = ink(y + 1.402 * cr);
            image.samples[p + 1] = ink(y - 0.344136 * cb - 0.714136 * cr);
            image.samples[p + 2] = ink(y + 1.772 * cb);
        }
    }
    return image;
}

/* Convert the CMYK image @p source with @p options, and check that each
 * image of the PDF shows its part of the CMYK that libtiff decodes from
 * @p source, as a DCTDecode filter shows it (decodeCmykStream()), within a
 * mean sample difference of @p maxMean.  An image is the whole page of an
 * image in strips, or a tile; the top-left part of the image shown, as
 * large as the part of the tile inside the image, is compared, as
 * Tiff2PdfJpegPassthroughEdge checks how edge tiles are shown. */
void checkCmykStreams(tifftest::ScratchFiles &scratch,
                      const std::string &source, const std::string &pdfFile,
                      const std::vector<std::string> &options, double maxMean)
{
    const std::optional<CmykSamples> expected = readCmykSamples(source);
    ASSERT_TRUE(expected.has_value()) << source;
    uint32_t tileWidth = expected->width;
    uint32_t tileLength = expected->height;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    TIFFClose(tif);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(pdfFile);
    const std::vector<std::string> streams = imageStreams(pdf);
    const std::vector<long> transforms = imageColorTransforms(pdf);
    const uint32_t across = (expected->width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected->height + tileLength - 1) / tileLength;
    const size_t count = static_cast<size_t>(across) * down;
    ASSERT_EQ(streams.size(), count);
    ASSERT_EQ(transforms.size(), count);
    ASSERT_TRUE(tifftest::contains(pdf, "/DCTDecode"));

    std::ostringstream report;
    report << std::fixed << std::setprecision(2);
    bool match = true;
    for (size_t t = 0; t < count; t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected->width - x0);
        const uint32_t h = std::min(tileLength, expected->height - y0);
        std::string how;
        const std::optional<CmykSamples> shown = decodeCmykStream(
            scratch, pdfFile + "-" + std::to_string(t) + ".tiff", streams[t],
            transforms[t], how);
        ASSERT_TRUE(shown.has_value())
            << "image stream " << t
            << " is not a four-component baseline JPEG stream that decodes";
        ASSERT_GE(shown->width, w) << "image stream " << t;
        ASSERT_GE(shown->height, h) << "image stream " << t;
        uint64_t total = 0;
        for (uint32_t y = 0; y < h; y++)
        {
            for (uint32_t x = 0; x < w; x++)
            {
                const size_t e =
                    ((static_cast<size_t>(y0) + y) * expected->width + x0 + x) *
                    4;
                const size_t s =
                    (static_cast<size_t>(y) * shown->width + x) * 4;
                for (size_t c = 0; c < 4; c++)
                {
                    total += static_cast<uint64_t>(
                        std::abs(static_cast<int>(expected->samples[e + c]) -
                                 static_cast<int>(shown->samples[s + c])));
                }
            }
        }
        const double mean =
            static_cast<double>(total) / (4.0 * static_cast<double>(w) * h);
        report << "\n  " << t << ": " << how << ", mean " << mean;
        match = match && mean <= maxMean;
    }
    EXPECT_TRUE(match) << "images not shown as their part of the CMYK (mean "
                          "at most "
                       << maxMean << "):" << report.str();
}

class Tiff2PdfJpegPassthroughCmyk : public testing::TestWithParam<CmykImage>
{
};

/* The JPEG data of a CMYK image codes the C, M, Y and K samples themselves:
 * libtiff writes no Adobe APP14 marker that could say so.  Its strips and
 * tiles are passed through, with -j as without it, but their image
 * dictionaries gave /ColorTransform 1, which tells the DCTDecode filter
 * that the components are YCCK, so that Poppler showed them in the wrong
 * colours (#1252). */
TEST_P(Tiff2PdfJpegPassthroughCmyk, StreamsShowTheirInks)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const CmykImage &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_cmyk_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeCmykImage(in, image));
    ASSERT_EQ(jpegTables(in).empty(), image.tablesMode == 0);
    /* passed through, the data decodes exactly as libtiff decodes it */
    {
        SCOPED_TRACE("-j");
        checkCmykStreams(scratch, in, scratch.add(prefix + "-j.pdf"), {"-j"},
                         0.5);
    }
    {
        SCOPED_TRACE("without -j");
        checkCmykStreams(scratch, in, scratch.add(prefix + ".pdf"), {}, 0.5);
    }
}

constexpr CmykImage kCmykJpegImages[] = {
    /* one strip, with JPEGTables or holding its own tables */
    {"Strip24x16", 24, 16, 0, 16, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    {"Strip24x16OwnTables", 24, 16, 0, 16, COMPRESSION_JPEG, 0},
    /* strips joined into one stream */
    {"Strips24x16", 24, 16, 0, 8, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    /* full tiles only */
    {"Tiles32x32", 32, 32, 16, 0, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    {"Tiles32x32OwnTables", 32, 32, 16, 0, COMPRESSION_JPEG, 0},
    /* a full tile and a right-edge tile */
    {"Tiles24x16", 24, 16, 16, 0, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    {"Tiles24x16OwnTables", 24, 16, 16, 0, COMPRESSION_JPEG, 0},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughCmyk,
                         testing::ValuesIn(kCmykJpegImages),
                         [](const testing::TestParamInfo<CmykImage> &info)
                         { return std::string(info.param.name); });

class Tiff2PdfJpegCmykEncoded : public testing::TestWithParam<CmykImage>
{
};

/* With -j, the samples of a CMYK image that is not JPEG-compressed are
 * encoded as JPEG by libtiff, which codes them as they are, as it codes
 * those of CMYK JPEG images (Tiff2PdfJpegPassthroughCmyk), and their image
 * dictionaries gave /ColorTransform 1 as well.  So did those of an RGB
 * image with four samples and no ExtraSamples, which tiff2pdf shows as
 * inverse CMYK. */
TEST_P(Tiff2PdfJpegCmykEncoded, StreamsShowTheirInks)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const CmykImage &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_cmyk_encoded_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeCmykImage(in, image));
    /* within the loss of the default JPEG quality */
    checkCmykStreams(scratch, in, scratch.add(prefix + ".pdf"), {"-j"}, 2.0);
}

constexpr CmykImage kCmykUncompressedImages[] = {
    {"Strips24x16", 24, 16, 0, 8, COMPRESSION_NONE, 0},
    /* a full tile and a right-edge tile */
    {"Tiles24x16", 24, 16, 16, 0, COMPRESSION_NONE, 0},
    {"InverseStrips24x16", 24, 16, 0, 8, COMPRESSION_NONE, 0, PHOTOMETRIC_RGB},
    {"InverseTiles24x16", 24, 16, 16, 0, COMPRESSION_NONE, 0, PHOTOMETRIC_RGB},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegCmykEncoded,
                         testing::ValuesIn(kCmykUncompressedImages),
                         [](const testing::TestParamInfo<CmykImage> &info)
                         { return std::string(info.param.name); });

} // namespace
