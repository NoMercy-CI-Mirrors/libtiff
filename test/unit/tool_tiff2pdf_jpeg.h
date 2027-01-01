/*
 * Helpers shared by the JPEG and YCbCr suites of the tiff2pdf command-line
 * tests: JPEG streams, YCbCr input images and the placement of tiles.
 */

#ifndef TOOL_TIFF2PDF_JPEG_H
#define TOOL_TIFF2PDF_JPEG_H

#include "tool_tiff2pdf.h"

namespace tiff2pdftool
{

/* Find the JPEG (DCTDecode) stream in a PDF (test_tiff2pdf_jpeg.c
 * find_jpeg_in_pdf). */
inline testing::AssertionResult findJpegInPdf(const std::string &pdf,
                                              size_t &start, size_t &length)
{
    size_t i = pdf.find("/DCTDecode");
    if (i == std::string::npos)
    {
        return testing::AssertionFailure() << "no /DCTDecode stream in PDF";
    }
    i = pdf.find("stream", i);
    if (i == std::string::npos)
    {
        return testing::AssertionFailure()
               << "no stream keyword after /DCTDecode";
    }
    i += 6;
    if (i < pdf.size() && pdf[i] == '\r')
    {
        i++;
    }
    if (i < pdf.size() && pdf[i] == '\n')
    {
        i++;
    }
    start = i;
    size_t end = pdf.find("endstream", i);
    if (end == std::string::npos)
    {
        return testing::AssertionFailure()
               << "no endstream keyword after stream";
    }
    while (end > start && (pdf[end - 1] == '\n' || pdf[end - 1] == '\r'))
    {
        end--;
    }
    if (end <= start)
    {
        return testing::AssertionFailure() << "empty JPEG stream in PDF";
    }
    length = end - start;
    return testing::AssertionSuccess();
}

/* Check the structure of a JPEG stream written by tiff2pdf for an image
 * with the given number of strips (test_tiff2pdf_jpeg.c
 * check_jpeg_structure). */
inline testing::AssertionResult checkJpegStructure(const unsigned char *d,
                                                   size_t len, uint32_t strips,
                                                   bool expectApp14)
{
    size_t i;
    unsigned int nsof = 0, ndri = 0, napp14 = 0, nrst = 0;
    bool haveEoi = false;

    if (len < 4 || d[0] != 0xff || d[1] != 0xd8)
    {
        return testing::AssertionFailure()
               << "JPEG stream does not start with SOI";
    }
    i = 2;
    /* marker segments up to the start of scan */
    while (!haveEoi)
    {
        if (i >= len || d[i] != 0xff)
        {
            return testing::AssertionFailure()
                   << "expected marker at offset " << i;
        }
        size_t j = i + 1;
        while (j < len && d[j] == 0xff)
        {
            j++;
        }
        if (j >= len)
        {
            return testing::AssertionFailure()
                   << "truncated marker at offset " << i;
        }
        const unsigned char marker = d[j];
        if (marker == 0xd8)
        {
            return testing::AssertionFailure()
                   << "duplicate SOI marker at offset " << i;
        }
        if (marker == 0xd9)
        {
            return testing::AssertionFailure()
                   << "EOI marker before start of scan";
        }
        if (marker >= 0xd0 && marker <= 0xd7)
        {
            return testing::AssertionFailure()
                   << "restart marker outside a scan";
        }
        if (j + 2 >= len)
        {
            return testing::AssertionFailure() << "truncated marker segment";
        }
        const size_t datalen = (static_cast<size_t>(d[j + 1]) << 8) | d[j + 2];
        if (datalen < 2 || j + 1 + datalen > len)
        {
            return testing::AssertionFailure() << "bad marker segment length";
        }
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 &&
            marker != 0xc8 && marker != 0xcc)
        {
            nsof++;
        }
        else if (marker == 0xdd)
        {
            if (datalen != 4)
            {
                return testing::AssertionFailure() << "bad DRI marker length";
            }
            const unsigned int interval =
                (static_cast<unsigned int>(d[j + 3]) << 8) | d[j + 4];
            if (strips > 1 && interval == 0)
            {
                return testing::AssertionFailure() << "zero restart interval";
            }
            ndri++;
        }
        else if (marker == 0xee)
        {
            napp14++;
        }
        i = j + 1 + datalen;
        if (marker == 0xda)
        {
            break; /* start of scan */
        }
    }
    /* entropy-coded data */
    while (i < len)
    {
        if (d[i] != 0xff)
        {
            i++;
            continue;
        }
        if (i + 1 >= len)
        {
            return testing::AssertionFailure() << "truncated marker in scan";
        }
        if (d[i + 1] == 0x00)
        {
            i += 2; /* stuffed 0xff data byte */
        }
        else if (d[i + 1] >= 0xd0 && d[i + 1] <= 0xd7)
        {
            if (static_cast<unsigned int>(d[i + 1] - 0xd0) != nrst % 8)
            {
                return testing::AssertionFailure()
                       << "restart marker out of sequence";
            }
            nrst++;
            i += 2;
        }
        else if (d[i + 1] == 0xd9)
        {
            haveEoi = true;
            i += 2;
            break;
        }
        else
        {
            return testing::AssertionFailure()
                   << "unexpected marker in scan: " << std::hex
                   << static_cast<int>(d[i + 1]);
        }
    }
    if (!haveEoi)
    {
        return testing::AssertionFailure() << "missing EOI marker";
    }
    if (i != len)
    {
        return testing::AssertionFailure() << "trailing data after EOI marker";
    }
    if (nsof != 1)
    {
        return testing::AssertionFailure()
               << nsof << " SOF markers instead of 1";
    }
    if (napp14 > 1 || (expectApp14 && napp14 != 1))
    {
        return testing::AssertionFailure() << napp14 << " APP14 markers";
    }
    if (strips > 1)
    {
        if (ndri != 1)
        {
            return testing::AssertionFailure()
                   << ndri << " DRI markers instead of 1";
        }
        if (nrst != strips - 1)
        {
            return testing::AssertionFailure()
                   << nrst << " restart markers instead of " << strips - 1;
        }
    }
    else if (nrst != 0)
    {
        return testing::AssertionFailure()
               << nrst << " restart markers in a single-strip image";
    }
    return testing::AssertionSuccess();
}

/* The layout of the tiffcp-produced input the checks depend on. */
struct StripLayout
{
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t bps = 0;
    uint16_t spp = 0;
    uint16_t photometric = 0;
    uint16_t planar = 0;
    uint32_t rowsPerStrip = 1;
    uint32_t strips = 0;
    uint16_t subsampling[2] = {1, 1};
};

inline bool readStripLayout(const std::string &path, StripLayout &layout)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &layout.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &layout.height);
    TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &layout.bps);
    TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &layout.spp);
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &layout.photometric);
    TIFFGetField(tif, TIFFTAG_PLANARCONFIG, &layout.planar);
    TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &layout.rowsPerStrip);
    if (layout.rowsPerStrip == 0 || layout.rowsPerStrip > layout.height)
    {
        layout.rowsPerStrip = layout.height;
    }
    layout.strips = TIFFNumberOfStrips(tif);
    if (layout.photometric == PHOTOMETRIC_YCBCR)
    {
        TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING,
                              &layout.subsampling[0], &layout.subsampling[1]);
    }
    TIFFClose(tif);
    return true;
}

/* Wrap the extracted JPEG stream into a single-strip TIFF with the
 * input's layout (test_tiff2pdf_jpeg.c check(), middle part). */
inline bool wrapJpegStream(const std::string &path, const StripLayout &layout,
                           const unsigned char *jpeg, size_t jpeglen)
{
    TIFF *tmp = TIFFOpen(path.c_str(), "w");
    if (tmp == nullptr)
    {
        return false;
    }
    TIFFSetField(tmp, TIFFTAG_IMAGEWIDTH, layout.width);
    TIFFSetField(tmp, TIFFTAG_IMAGELENGTH, layout.height);
    TIFFSetField(tmp, TIFFTAG_BITSPERSAMPLE, layout.bps);
    TIFFSetField(tmp, TIFFTAG_SAMPLESPERPIXEL, layout.spp);
    TIFFSetField(tmp, TIFFTAG_PHOTOMETRIC, layout.photometric);
    TIFFSetField(tmp, TIFFTAG_PLANARCONFIG, layout.planar);
    TIFFSetField(tmp, TIFFTAG_ROWSPERSTRIP, layout.height);
    TIFFSetField(tmp, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    if (layout.photometric == PHOTOMETRIC_YCBCR)
    {
        TIFFSetField(tmp, TIFFTAG_YCBCRSUBSAMPLING, layout.subsampling[0],
                     layout.subsampling[1]);
    }
    const bool written =
        TIFFWriteRawStrip(tmp, 0, const_cast<unsigned char *>(jpeg),
                          static_cast<tmsize_t>(jpeglen)) >= 0;
    TIFFClose(tmp);
    return written;
}

/* Check that the image data @p tiles hold the RGB of @p expected, cut into
 * tiles of @p tileWidth by @p tileLength (the image size for an untiled
 * image), each tile cropped at the right and bottom edges of the image. */
inline testing::AssertionResult
rgbTilesMatch(const std::vector<std::string> &tiles,
              const DecodedImage &expected, uint32_t tileWidth,
              uint32_t tileLength)
{
    const uint32_t across = (expected.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected.height + tileLength - 1) / tileLength;
    if (tiles.size() != static_cast<size_t>(across) * down)
    {
        return testing::AssertionFailure()
               << tiles.size() << " image streams instead of "
               << static_cast<size_t>(across) * down;
    }
    for (size_t t = 0; t < tiles.size(); t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected.width - x0);
        const uint32_t h = std::min(tileLength, expected.height - y0);
        if (tiles[t].size() < static_cast<size_t>(w) * h * 3)
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " holds " << tiles[t].size()
                   << " bytes instead of " << static_cast<size_t>(w) * h * 3;
        }
        const auto *bytes =
            reinterpret_cast<const unsigned char *>(tiles[t].data());
        for (uint32_t y = 0; y < h; y++)
        {
            for (uint32_t x = 0; x < w; x++)
            {
                const uint32_t p =
                    expected
                        .pixels[static_cast<size_t>(y0 + y) * expected.width +
                                x0 + x];
                const unsigned char *d =
                    bytes + (static_cast<size_t>(y) * w + x) * 3;
                if (d[0] != TIFFGetR(p) || d[1] != TIFFGetG(p) ||
                    d[2] != TIFFGetB(p))
                {
                    return testing::AssertionFailure()
                           << "pixel (" << x0 + x << ", " << y0 + y
                           << ") differs from the RGBA rendering";
                }
            }
        }
    }
    return testing::AssertionSuccess();
}

/* Check that the uncompressed DeviceRGB image streams of a one-page PDF
 * hold the RGB of @p expected, as rgbTilesMatch() describes. */
inline testing::AssertionResult rgbStreamsMatch(const std::string &pdf,
                                                const DecodedImage &expected,
                                                uint32_t tileWidth,
                                                uint32_t tileLength)
{
    if (!tifftest::contains(pdf, "/DeviceRGB"))
    {
        return testing::AssertionFailure() << "no /DeviceRGB colour space";
    }
    return rgbTilesMatch(imageStreams(pdf), expected, tileWidth, tileLength);
}

/* Convert @p source with tiff2pdf and @p options into the PDF @p pdfFile,
 * and check that the uncompressed RGB it holds is the RGBA rendering of
 * @p expectedSource (by default the source itself), tiled as the source
 * is.  The RGBA rendering is in top-left order, which is the file order
 * of an image with orientation 1: for a source with another orientation,
 * pass an orientation-1 copy of it, as the PDF holds the file order. */
inline void
checkRgbConversion(const std::string &source, const std::string &pdfFile,
                   const std::vector<std::string> &options,
                   const std::string &expectedSource = std::string())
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

    const std::string pdf = slurpFile(pdfFile);
    EXPECT_EQ(pdf.rfind("%PDF-", 0), 0u);
    EXPECT_FALSE(tifftest::contains(pdf, "/DCTDecode"));
    const std::string &reference =
        expectedSource.empty() ? source : expectedSource;
    std::string error;
    const std::optional<DecodedImage> expected =
        decodeRGBA(reference, 0, &error);
    ASSERT_TRUE(expected.has_value()) << reference << ": " << error;
    EXPECT_TRUE(rgbStreamsMatch(pdf, *expected, tileWidth, tileLength));
}

/* Write an uncompressed RGB image of @p width by @p length with
 * Orientation @p orientation, in tiles of @p tileWidth by @p tileLength,
 * or in one strip if @p tileWidth is 0.  Its pixels do not matter: it is
 * a control whose placement on the page tiff2pdf is known to get right. */
inline testing::AssertionResult
writeRgbControl(const std::string &path, uint32_t width, uint32_t length,
                uint32_t tileWidth, uint32_t tileLength, uint16_t orientation)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tif, TIFFTAG_ORIENTATION, orientation);
    bool written = true;
    if (tileWidth != 0)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, tileWidth);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, tileLength);
        std::vector<unsigned char> tile(static_cast<size_t>(TIFFTileSize(tif)));
        for (uint32_t t = 0; t < TIFFNumberOfTiles(tif); t++)
        {
            written = written && TIFFWriteEncodedTile(
                                     tif, t, tile.data(),
                                     static_cast<tmsize_t>(tile.size())) >= 0;
        }
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length);
        std::vector<unsigned char> strip(
            static_cast<size_t>(TIFFStripSize(tif)));
        written =
            TIFFWriteEncodedStrip(tif, 0, strip.data(),
                                  static_cast<tmsize_t>(strip.size())) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

inline std::string
orientationTestName(const testing::TestParamInfo<uint16_t> &info)
{
    return "Orientation" + std::to_string(info.param);
}

/* ------------------------ Deflate pass-through ------------------------ */

/* A YCbCr image written by writePackedYcbcr(). */
struct PackedYcbcr
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint32_t tile; /* square tile size, or 0 for one strip */
    uint16_t hs;   /* horizontal subsampling */
    uint16_t vs;   /* vertical subsampling */
    uint16_t compression;
};

/* Name the image in the failure messages of the parameterised tests. */
inline void PrintTo(const PackedYcbcr &image, std::ostream *os)
{
    *os << image.name;
}

/* The samples writePackedYcbcr() writes. */
enum class YcbcrPattern
{
    /* Samples that vary with the position in the strip or tile and between
     * strips or tiles, with no relation between neighbours. */
    Noise,
    /* A gradient over the image, Y = 32+5x+3y, Cb = 100+3x-y and
     * Cr = 150-2x+2y, clamped to 16-240, with the chroma of each block
     * taken at its top-left pixel.  JPEG compresses it with little loss. */
    Smooth,
    /* Y = 80 and Cb = Cr = 128 everywhere. */
    Flat,
    /* Y alternating 15 and 235 between neighbouring pixels, with Cb = 220
     * and Cr = 230: colours outside the RGB gamut, which the RGB
     * conversion clips. */
    Saturated
};

/* The ReferenceBlackWhite writePackedYcbcr() can set: luma 64-196, so that
 * the RGB differs clearly from that of the default 0-255. */
inline constexpr float kReferenceBlackWhite[6] = {64.0F,  196.0F, 128.0F,
                                                  255.0F, 128.0F, 255.0F};

/* Write an 8-bit contiguous YCbCr image with the geometry and compression
 * of @p image, the ReferenceBlackWhite kReferenceBlackWhite if
 * @p referenceBlackWhite is set, and the YCbCrCoefficients @p coefficients
 * if not null.  A stripped image has @p rowsPerStrip rows per strip, or
 * one strip if that is 0 or at least the image length.  JPEG compression
 * uses the JPEGTABLESMODE @p jpegTablesMode if it is not negative.  Each
 * strip or tile holds packed blocks of hs * vs luma and two chroma samples,
 * filled as @p pattern describes.  The luma of the noise stays within
 * 16-235 and its chroma away from the extremes, so that little of the RGB
 * is clipped. */
inline testing::AssertionResult
writePackedYcbcr(const std::string &path, const PackedYcbcr &image,
                 YcbcrPattern pattern = YcbcrPattern::Noise,
                 bool referenceBlackWhite = false,
                 const float *coefficients = nullptr, uint32_t rowsPerStrip = 0,
                 int jpegTablesMode = -1)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, image.hs, image.vs);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression);
    if (referenceBlackWhite)
    {
        TIFFSetField(tif, TIFFTAG_REFERENCEBLACKWHITE, kReferenceBlackWhite);
    }
    if (coefficients != nullptr)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, coefficients);
    }
    if (jpegTablesMode >= 0)
    {
        TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, jpegTablesMode);
    }
    const uint32_t rps = rowsPerStrip != 0 && rowsPerStrip < image.length
                             ? rowsPerStrip
                             : image.length;
    const bool tiled = image.tile != 0;
    if (tiled)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tile);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tile);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rps);
    }
    const tmsize_t size = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    const uint32_t count =
        tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    const size_t luma = static_cast<size_t>(image.hs) * image.vs;
    /* the blocks in a row of a strip or tile, and the tiles in a row */
    const uint32_t blocksAcross =
        ((tiled ? image.tile : image.width) + image.hs - 1) / image.hs;
    const uint32_t tilesAcross =
        tiled ? (image.width + image.tile - 1) / image.tile : 1;
    const auto clamp = [](int value)
    { return static_cast<unsigned char>(std::clamp(value, 16, 240)); };
    std::vector<unsigned char> data(static_cast<size_t>(size));
    bool written = size > 0;
    for (uint32_t s = 0; written && s < count; s++)
    {
        const size_t strile = s;
        /* the image position of the top-left pixel of the strip or tile */
        const int ox =
            tiled ? static_cast<int>((s % tilesAcross) * image.tile) : 0;
        const int oy = tiled ? static_cast<int>((s / tilesAcross) * image.tile)
                             : static_cast<int>(s * rps);
        for (size_t i = 0; i < data.size(); i++)
        {
            const size_t block = i / (luma + 2);
            const size_t sample = i % (luma + 2);
            const int x =
                ox + static_cast<int>((block % blocksAcross) * image.hs);
            const int y =
                oy + static_cast<int>((block / blocksAcross) * image.vs);
            switch (pattern)
            {
                case YcbcrPattern::Noise:
                    data[i] = static_cast<unsigned char>(
                        sample < luma ? 16 + (strile * 37 + i * 7) % 220
                                      : 64 + (strile * 11 + i * 5) % 128);
                    break;
                case YcbcrPattern::Smooth:
                    if (sample < luma)
                    {
                        const int px = x + static_cast<int>(sample % image.hs);
                        const int py = y + static_cast<int>(sample / image.hs);
                        data[i] = clamp(32 + 5 * px + 3 * py);
                    }
                    else
                    {
                        data[i] = clamp(sample == luma ? 100 + 3 * x - y
                                                       : 150 - 2 * x + 2 * y);
                    }
                    break;
                case YcbcrPattern::Flat:
                    data[i] = sample < luma ? 80 : 128;
                    break;
                case YcbcrPattern::Saturated:
                    if (sample < luma)
                    {
                        const size_t px = sample % image.hs;
                        const size_t py = sample / image.hs;
                        data[i] = ((px + py) & 1) != 0 ? 235 : 15;
                    }
                    else
                    {
                        data[i] = sample == luma ? 220 : 230;
                    }
                    break;
            }
        }
        const uint32_t rows = tiled ? 0 : std::min(rps, image.length - s * rps);
        written =
            (tiled ? TIFFWriteEncodedTile(tif, s, data.data(), size)
                   : TIFFWriteEncodedStrip(tif, s, data.data(),
                                           TIFFVStripSize(tif, rows))) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* Fill @p layout for wrapJpegStream() from the SOF marker of the
 * baseline JPEG stream @p d: its size, and the sampling of the first
 * component as the YCbCr subsampling. */
inline bool readJpegFrame(const unsigned char *d, size_t len,
                          StripLayout &layout)
{
    for (size_t i = 2; i + 9 < len;)
    {
        if (d[i] != 0xff)
        {
            return false;
        }
        const unsigned char marker = d[i + 1];
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (marker == 0xc0 || marker == 0xc1)
        {
            if (seglen < 11 || i + 2 + seglen > len || d[i + 9] != 3)
            {
                return false;
            }
            layout.height = (static_cast<uint32_t>(d[i + 5]) << 8) | d[i + 6];
            layout.width = (static_cast<uint32_t>(d[i + 7]) << 8) | d[i + 8];
            layout.bps = 8;
            layout.spp = 3;
            layout.photometric = PHOTOMETRIC_YCBCR;
            layout.planar = PLANARCONFIG_CONTIG;
            layout.rowsPerStrip = layout.height;
            layout.strips = 1;
            layout.subsampling[0] = static_cast<uint16_t>(d[i + 11] >> 4);
            layout.subsampling[1] = static_cast<uint16_t>(d[i + 11] & 0x0f);
            return true;
        }
        if (marker == 0xda)
        {
            return false;
        }
        i += 2 + seglen;
    }
    return false;
}

/* The mean absolute difference of the R, G and B channels of the
 * @p width by @p height pixels at the top left of @p actual from those at
 * (@p x0, @p y0) of @p expected, which must both hold them. */
inline double meanChannelDifference(const DecodedImage &expected, uint32_t x0,
                                    uint32_t y0, const DecodedImage &actual,
                                    uint32_t width, uint32_t height)
{
    uint64_t total = 0;
    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            const uint32_t a =
                expected.pixels[static_cast<size_t>(y0 + y) * expected.width +
                                x0 + x];
            const uint32_t b =
                actual.pixels[static_cast<size_t>(y) * actual.width + x];
            total +=
                static_cast<uint64_t>(std::abs(static_cast<int>(TIFFGetR(a)) -
                                               static_cast<int>(TIFFGetR(b))) +
                                      std::abs(static_cast<int>(TIFFGetG(a)) -
                                               static_cast<int>(TIFFGetG(b))) +
                                      std::abs(static_cast<int>(TIFFGetB(a)) -
                                               static_cast<int>(TIFFGetB(b))));
        }
    }
    return static_cast<double>(total) /
           (3.0 * static_cast<double>(width) * static_cast<double>(height));
}

/* ------------------- JPEG pass-through of edge tiles ------------------- */

/* The width and height that the image XObject dictionaries of @p pdf
 * declare, in the order of imageStreams(). */
inline std::vector<std::pair<uint32_t, uint32_t>>
imageSizes(const std::string &pdf)
{
    std::vector<std::pair<uint32_t, uint32_t>> sizes;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        const size_t end = pdf.find("stream", at);
        const size_t width = pdf.find("/Width ", at);
        const size_t height = pdf.find("/Height ", at);
        if (end == std::string::npos || width > end || height > end)
        {
            break;
        }
        sizes.emplace_back(static_cast<uint32_t>(std::strtoul(
                               pdf.c_str() + width + 7, nullptr, 10)),
                           static_cast<uint32_t>(std::strtoul(
                               pdf.c_str() + height + 8, nullptr, 10)));
    }
    return sizes;
}

/* The /ColorTransform that the image XObject dictionaries of @p pdf give
 * their DCTDecode filter, in the order of imageStreams(), or -1 where a
 * dictionary gives none. */
inline std::vector<long> imageColorTransforms(const std::string &pdf)
{
    std::vector<long> transforms;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        const size_t end = pdf.find("stream", at);
        if (end == std::string::npos)
        {
            break;
        }
        const size_t key = pdf.find("/ColorTransform ", at);
        transforms.push_back(
            key < end ? std::strtol(pdf.c_str() + key + 16, nullptr, 10) : -1);
    }
    return transforms;
}

/* The transform flag of the Adobe APP14 marker segment before the scan of
 * the JPEG stream @p d of @p len bytes (0 none, 1 YCbCr, 2 YCCK), or -1 if
 * it has none. */
inline int jpegAdobeTransform(const unsigned char *d, size_t len)
{
    static const std::string kAdobe = "Adobe";
    for (size_t i = 2; i + 4 <= len;)
    {
        if (d[i] != 0xff || d[i + 1] == 0xda)
        {
            return -1;
        }
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        /* the marker, the length word, "Adobe", three version and flag
         * words, and the transform */
        if (d[i + 1] == 0xee && seglen >= 14 && i + 2 + seglen <= len &&
            kAdobe.compare(0, kAdobe.size(),
                           reinterpret_cast<const char *>(d + i + 4),
                           kAdobe.size()) == 0)
        {
            return d[i + 15];
        }
        i += 2 + seglen;
    }
    return -1;
}

/* A placement line of a page content stream, as pagePlacements() finds it,
 * taken apart: the part up to the matrix that maps the unit square onto the
 * box of the tile on the page, and whether the image is clipped to that
 * square ("0 0 1 1 re W n") and then drawn with the matrix
 * "sx 0 0 sy 0 ty cm". */
struct TilePlacement
{
    std::string box;
    bool clipped = false;
    double sx = 1.0;
    double sy = 1.0;
    double ty = 0.0;
};

inline std::optional<TilePlacement> parsePlacement(const std::string &line)
{
    static const std::string kClip = "0 0 1 1 re W n ";
    TilePlacement placement;
    const size_t cm = line.find(" cm ");
    if (cm == std::string::npos)
    {
        return std::nullopt;
    }
    placement.box = line.substr(0, cm + 3);
    std::string rest = line.substr(cm + 4);
    if (rest.compare(0, kClip.size(), kClip) == 0)
    {
        std::istringstream matrix(rest.substr(kClip.size()));
        double b = 0.0;
        double c = 0.0;
        double e = 0.0;
        std::string op;
        matrix >> placement.sx >> b >> c >> placement.sy >> e >> placement.ty >>
            op;
        if (!matrix || op != "cm" || b != 0.0 || c != 0.0 || e != 0.0)
        {
            return std::nullopt;
        }
        placement.clipped = true;
        std::getline(matrix, rest);
        const size_t name = rest.find_first_not_of(' ');
        if (name == std::string::npos)
        {
            return std::nullopt;
        }
        rest = rest.substr(name);
    }
    if (rest.compare(0, 3, "/Im") != 0)
    {
        return std::nullopt;
    }
    return placement;
}

/* How a PDF reader shows a JPEG stream whose frame is larger than the image
 * dictionary declares.  Poppler takes the decoded samples in order, rows of
 * the declared width; Quartz scales the frame to the declared size. */
enum class ReaderModel
{
    InOrder,
    Scaled
};

/* The pixel (@p x, @p y) of an image declared @p width by @p height whose
 * stream decodes to @p frame, as @p model reads it; 0 if past the data. */
inline uint32_t shownPixel(const DecodedImage &frame, uint32_t width,
                           uint32_t height, uint32_t x, uint32_t y,
                           ReaderModel model)
{
    if (model == ReaderModel::InOrder)
    {
        const size_t i = static_cast<size_t>(y) * width + x;
        return i < frame.pixels.size() ? frame.pixels[i] : 0;
    }
    const uint64_t fx = (2 * static_cast<uint64_t>(x) + 1) * frame.width /
                        (2 * static_cast<uint64_t>(width));
    const uint64_t fy = (2 * static_cast<uint64_t>(y) + 1) * frame.height /
                        (2 * static_cast<uint64_t>(height));
    return frame.pixels[static_cast<size_t>(fy * frame.width + fx)];
}

/* The mean channel difference of the @p w by @p h pixels at the top left of
 * the image declared @p width by @p height over @p frame, read as @p model
 * does, from those at (@p x0, @p y0) of @p expected. */
inline double shownDifference(const DecodedImage &expected, uint32_t x0,
                              uint32_t y0, const DecodedImage &frame,
                              uint32_t width, uint32_t height, uint32_t w,
                              uint32_t h, ReaderModel model)
{
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; y++)
    {
        for (uint32_t x = 0; x < w; x++)
        {
            pixels[static_cast<size_t>(y) * w + x] =
                shownPixel(frame, width, height, x, y, model);
        }
    }
    DecodedImage shown;
    shown.width = w;
    shown.height = h;
    shown.pixels = std::move(pixels);
    return meanChannelDifference(expected, x0, y0, shown, w, h);
}

/* Check that the JPEG tiles of @p pdf, passed through from an image tiled
 * @p tileWidth by @p tileLength that decodes to @p expected, show their part
 * of it.  Each image dictionary must declare the size of the frame of its
 * stream, and the content stream must show exactly the part of the tile
 * inside the image: a full tile whole, and an edge tile, whose frame is the
 * padded tile, clipped to its top-left part.  The part shown, read both as
 * Poppler and as Quartz read an image (ReaderModel), must match within a
 * mean channel difference of @p maxMean per tile.  The streams are decoded
 * as jpegTilesMatch() does, from YCbCr or not as a DCTDecode filter does:
 * as an Adobe APP14 marker in the stream says, or else as the /ColorTransform
 * of the dictionary says, which is YCbCr by default for three components.
 * The message gives the means of every tile. */
inline testing::AssertionResult
passthroughTilesMatch(tifftest::ScratchFiles &scratch,
                      const std::string &prefix, const std::string &pdf,
                      const DecodedImage &expected, uint32_t tileWidth,
                      uint32_t tileLength, double maxMean)
{
    const std::vector<std::string> streams = imageStreams(pdf);
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = imageSizes(pdf);
    const std::vector<long> transforms = imageColorTransforms(pdf);
    const std::vector<std::string> placements = pagePlacements(pdf);
    const uint32_t across = (expected.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected.height + tileLength - 1) / tileLength;
    const size_t count = static_cast<size_t>(across) * down;
    if (streams.size() != count || sizes.size() != count ||
        transforms.size() != count || placements.size() != count)
    {
        return testing::AssertionFailure()
               << streams.size() << " image streams, " << sizes.size()
               << " image dictionaries and " << placements.size()
               << " placements instead of " << count;
    }
    std::ostringstream report;
    report << std::fixed << std::setprecision(2);
    bool match = true;
    for (size_t t = 0; t < count; t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected.width - x0);
        const uint32_t h = std::min(tileLength, expected.height - y0);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[t].data());
        StripLayout frame;
        if (!readJpegFrame(jpeg, streams[t].size(), frame))
        {
            return testing::AssertionFailure()
                   << "image stream " << t
                   << " is not a baseline three-component JPEG stream";
        }
        const int adobe = jpegAdobeTransform(jpeg, streams[t].size());
        const bool ycbcr = adobe >= 0 ? adobe != 0 : transforms[t] != 0;
        frame.photometric =
            static_cast<uint16_t>(ycbcr ? PHOTOMETRIC_YCBCR : PHOTOMETRIC_RGB);
        const std::string wrapped =
            scratch.add(prefix + "-" + std::to_string(t) + ".tiff");
        std::string error;
        if (!wrapJpegStream(wrapped, frame, jpeg, streams[t].size()))
        {
            return testing::AssertionFailure()
                   << "cannot wrap image stream " << t;
        }
        const std::optional<DecodedImage> decoded =
            decodeRGBA(wrapped, 0, &error);
        if (!decoded.has_value())
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " does not decode: " << error;
        }
        const std::optional<TilePlacement> placement =
            parsePlacement(placements[t]);
        if (!placement.has_value())
        {
            return testing::AssertionFailure()
                   << "cannot read placement " << t << ": " << placements[t];
        }
        const uint32_t width = sizes[t].first;
        const uint32_t height = sizes[t].second;
        report << "\n  " << t << ": declared " << width << "x" << height
               << ", frame " << frame.width << "x" << frame.height
               << (ycbcr ? " from YCbCr" : " not transformed")
               << (placement->clipped ? ", clipped" : "");
        if (width != frame.width || height != frame.height)
        {
            report << " (size mismatch)";
            match = false;
        }
        if (placement->clipped != (w < frame.width || h < frame.height))
        {
            report << (placement->clipped ? " (should not be clipped)"
                                          : " (should be clipped)");
            match = false;
        }
        if (width == 0 || height == 0)
        {
            report << " (empty)";
            match = false;
            continue;
        }
        /* the part of the declared image that the unit square shows */
        const double shownWidth = width / placement->sx;
        const double shownHeight = height / placement->sy;
        if (std::abs(shownWidth - w) > 1e-3 ||
            std::abs(shownHeight - h) > 1e-3 ||
            std::abs(placement->ty - (1.0 - placement->sy)) > 1e-4)
        {
            report << " (shows " << shownWidth << "x" << shownHeight
                   << " at ty " << placement->ty << " instead of the top-left "
                   << w << "x" << h << ")";
            match = false;
            continue;
        }
        if (w > width || h > height)
        {
            report << " (smaller than " << w << "x" << h << ")";
            match = false;
            continue;
        }
        const double inOrder =
            shownDifference(expected, x0, y0, *decoded, width, height, w, h,
                            ReaderModel::InOrder);
        const double scaled =
            shownDifference(expected, x0, y0, *decoded, width, height, w, h,
                            ReaderModel::Scaled);
        report << ", mean " << inOrder << " in order, " << scaled << " scaled";
        match = match && inOrder <= maxMean && scaled <= maxMean;
    }
    if (!match)
    {
        return testing::AssertionFailure()
               << "tiles not shown as their part of the image (mean at most "
               << maxMean << "):" << report.str();
    }
    return testing::AssertionSuccess() << report.str();
}

/* Convert the JPEG-compressed tiled image @p source with -j, or with
 * @p options, and check as passthroughTilesMatch() does that the PDF shows
 * @p reference, or the RGBA rendering of @p source if that is not set. */
inline void checkPassthroughTiles(
    tifftest::ScratchFiles &scratch, const std::string &source,
    const std::string &pdfFile, double maxMean,
    const std::optional<DecodedImage> &reference = std::nullopt,
    const std::vector<std::string> &options = {"-j"})
{
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    uint16_t photometric = 0;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric);
    TIFFClose(tif);
    ASSERT_NE(tileWidth, 0u);
    ASSERT_NE(tileLength, 0u);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(pdfFile);
    if (photometric == PHOTOMETRIC_YCBCR)
    {
        /* passed through: the YCbCr of the tiles needs no colour transform */
        EXPECT_FALSE(tifftest::contains(pdf, "/ColorTransform"));
    }

    std::string error;
    const std::optional<DecodedImage> expected =
        reference.has_value() ? reference : decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << source << ": " << error;
    EXPECT_TRUE(passthroughTilesMatch(scratch, pdfFile, pdf, *expected,
                                      tileWidth, tileLength, maxMean));
}

/* The JPEGTables of the JPEG-compressed image @p path, empty if it has
 * none. */
inline std::string jpegTables(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::string();
    }
    uint32_t count = 0;
    void *tables = nullptr;
    std::string result;
    if (TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables) != 0 &&
        tables != nullptr)
    {
        result.assign(static_cast<const char *>(tables), count);
    }
    TIFFClose(tif);
    return result;
}

/* A JPEG marker segment: the marker @p marker, the length word
 * @p length, and @p length - 2 bytes of @p fill. */
inline std::string jpegSegment(unsigned char marker, size_t length, char fill)
{
    std::string segment;
    segment += '\xff';
    segment += static_cast<char>(marker);
    segment += static_cast<char>((length >> 8) & 0xff);
    segment += static_cast<char>(length & 0xff);
    segment.append(length - 2, fill);
    return segment;
}

} // namespace tiff2pdftool

#endif /* TOOL_TIFF2PDF_JPEG_H */
