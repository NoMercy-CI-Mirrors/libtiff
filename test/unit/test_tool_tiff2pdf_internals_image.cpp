/*
 * In-process tests of the image paths of tiff2pdf (tools/tiff2pdf/image.c):
 * see test_tool_tiff2pdf_internals.cpp.
 */

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2pdf_internals.h"

using namespace t2ptest;

namespace
{

using Bytes = std::vector<uint8_t>;

/* -------------------------------------------------------------------- */
/* image.c: the data of the image streams                                */

class Tiff2PdfImage : public Tiff2PdfConvert
{
  protected:
    /* The pattern of strip or tile @p i of the input. */
    static std::string strile(size_t size, unsigned i)
    {
        return asString(patternBytes(size, i));
    }

    /* Convert with the input decoded, and return the first image stream. */
    std::string decodedStream()
    {
        const std::string pdf = convertValid();
        return imageStream(pdf);
    }
};

TEST_F(Tiff2PdfImage, StripsAreJoined)
{
    Image image;
    image.rowsPerStrip = 3;
    makePage(image);
    EXPECT_EQ(decodedStream(), strile(48, 0) + strile(48, 1) + strile(32, 2));
}

TEST_F(Tiff2PdfImage, SeparatePlanesAreInterleaved)
{
    Image image{4, 4, 8, 3, PHOTOMETRIC_RGB};
    image.planar = PLANARCONFIG_SEPARATE;
    image.rowsPerStrip = 2;
    makePage(image);
    std::string expected;
    for (unsigned strip = 0; strip < 2; strip++)
    {
        /* strips 0, 1 of red, 2, 3 of green and 4, 5 of blue */
        for (size_t i = 0; i < 8; i++)
        {
            for (unsigned c = 0; c < 3; c++)
            {
                expected += static_cast<char>(patternByte(i, 2 * c + strip));
            }
        }
    }
    EXPECT_EQ(decodedStream(), expected);
}

/* Four samples per pixel with the given ExtraSamples, and the RGB which
 * they become. */
TEST_F(Tiff2PdfImage, AlphaIsRemoved)
{
    for (const uint16_t extra :
         {uint16_t{EXTRASAMPLE_ASSOCALPHA}, uint16_t{EXTRASAMPLE_UNASSALPHA}})
    {
        /* t2p_sample_rgba_to_rgb() reads each pixel as a word, taking
         * red from its low byte, which is the first byte only on a
         * little-endian host. */
        if (extra == EXTRASAMPLE_UNASSALPHA &&
            std::endian::native != std::endian::little)
        {
            continue;
        }
        renew();
        const Image image{2, 2, 8, 4, PHOTOMETRIC_RGB};
        makePage(image,
                 [&](TIFF *tif)
                 {
                     ASSERT_EQ(
                         TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra), 1);
                 });
        std::string expected;
        for (size_t i = 0; i < 4; i++)
        {
            const uint8_t a = patternByte(4 * i + 3, 0);
            for (size_t c = 0; c < 3; c++)
            {
                const uint8_t v = patternByte(4 * i + c, 0);
                expected +=
                    static_cast<char>(extra == EXTRASAMPLE_ASSOCALPHA
                                          ? v
                                          : static_cast<uint8_t>(v + 255 - a));
            }
        }
        EXPECT_EQ(decodedStream(), expected) << extra;
    }
}

TEST_F(Tiff2PdfImage, LabChromaIsMadeUnsigned)
{
    const Image image{4, 2, 8, 3, PHOTOMETRIC_CIELAB};
    makePage(image);
    std::string expected;
    for (size_t i = 0; i < 24; i++)
    {
        const uint8_t v = patternByte(i, 0);
        expected +=
            static_cast<char>(i % 3 == 0 ? v : static_cast<uint8_t>(v ^ 0x80));
    }
    EXPECT_EQ(decodedStream(), expected);
}

/* The RGB of an image as libtiff's RGBA interface gives it, in file
 * order. */
std::string rgbaReference(TIFF *in, uint32_t width, uint32_t length)
{
    std::vector<uint32_t> raster(static_cast<size_t>(width) * length);
    EXPECT_EQ(TIFFReadRGBAImageOriented(in, width, length, raster.data(),
                                        ORIENTATION_TOPLEFT, 1),
              1);
    std::string rgbBytes;
    for (const uint32_t p : raster)
    {
        rgbBytes += static_cast<char>(TIFFGetR(p));
        rgbBytes += static_cast<char>(TIFFGetG(p));
        rgbBytes += static_cast<char>(TIFFGetB(p));
    }
    return rgbBytes;
}

TEST_F(Tiff2PdfImage, YcbcrIsConvertedToRgb)
{
    Image image{8, 6, 8, 3, PHOTOMETRIC_YCBCR};
    image.rowsPerStrip = 6;
    makePage(image, [](TIFF *tif)
             { TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2); },
             {patternBytes(4 * 3 * 6, 3)});
    const std::string reference = rgbaReference(in_, 8, 6);
    EXPECT_EQ(decodedStream(), reference);
}

/* Uncompressed tiles: each image is the part of its tile inside the
 * image. */
class Tiff2PdfTileImage : public Tiff2PdfImage
{
  protected:
    static constexpr uint32_t kWidth = 40;
    static constexpr uint32_t kLength = 20;

    /* The part of tile @p i inside the image, of the pixels made from the
     * pattern by @p pixel. */
    template <typename Pixel>
    static std::string part(unsigned i, size_t spp, const Pixel &pixel)
    {
        const uint32_t col = 16 * (i % 3);
        const uint32_t row = 16 * (i / 3);
        std::string bytes;
        for (uint32_t y = 0; y < std::min(16u, kLength - row); y++)
        {
            for (uint32_t x = 0; x < std::min(16u, kWidth - col); x++)
            {
                for (size_t c = 0; c < pixel.channels; c++)
                {
                    bytes += static_cast<char>(pixel(i, (16 * y + x) * spp, c));
                }
            }
        }
        return bytes;
    }

    template <typename Tags>
    void tiles(uint16_t spp, uint16_t photometric, const Tags &tags)
    {
        Image image{kWidth, kLength, 8, spp, photometric};
        image.tileWidth = 16;
        image.tileLength = 16;
        makePage(image, tags);
    }
};

struct Samples
{
    size_t channels;
    uint8_t operator()(unsigned tile, size_t at, size_t c) const
    {
        return patternByte(at + c, tile);
    }
};

TEST_F(Tiff2PdfTileImage, GrayAndRgbTiles)
{
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        renew();
        tiles(spp, spp == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB, noTags);
        const std::string pdf = convertValid();
        for (unsigned i = 0; i < 6; i++)
        {
            EXPECT_EQ(imageStream(pdf, i), part(i, spp, Samples{spp}))
                << spp << " " << i;
        }
    }
}

/* A tiled image with alpha: the tile is converted to three samples per
 * pixel, but the output is still described as four, so every such image
 * fails with a size mismatch.
 * See issue #1319. */
TEST_F(Tiff2PdfTileImage, AlphaTilesAreRefused)
{
    for (const uint16_t extra :
         {uint16_t{EXTRASAMPLE_ASSOCALPHA}, uint16_t{EXTRASAMPLE_UNASSALPHA}})
    {
        renew();
        tiles(4, PHOTOMETRIC_RGB,
              [&](TIFF *tif)
              {
                  ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra),
                            1);
              });
        convert();
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR) << extra;
        EXPECT_EQ(result_, 0) << extra;
        EXPECT_TRUE(diag_.errorsContain("Size mismatch input 768, output "
                                        "1024"))
            << lastError();
    }
}

struct Unsigned
{
    size_t channels = 3;
    uint8_t operator()(unsigned tile, size_t at, size_t c) const
    {
        const uint8_t v = patternByte(at + c, tile);
        return c == 0 ? v : static_cast<uint8_t>(v ^ 0x80);
    }
};

TEST_F(Tiff2PdfTileImage, LabTiles)
{
    tiles(3, PHOTOMETRIC_CIELAB, noTags);
    const std::string pdf = convertValid();
    for (unsigned i = 0; i < 6; i++)
    {
        EXPECT_EQ(imageStream(pdf, i), part(i, 3, Unsigned())) << i;
    }
}

TEST_F(Tiff2PdfTileImage, YcbcrTilesAreConvertedToRgb)
{
    Image image{kWidth, kLength, 8, 3, PHOTOMETRIC_YCBCR};
    image.tileWidth = 16;
    image.tileLength = 16;
    makePage(image, [](TIFF *tif)
             { TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2); });
    const std::string reference = rgbaReference(in_, kWidth, kLength);
    const std::string pdf = convertValid();
    for (unsigned i = 0; i < 6; i++)
    {
        const uint32_t col = 16 * (i % 3);
        const uint32_t row = 16 * (i / 3);
        std::string expected;
        for (uint32_t y = row; y < std::min(row + 16, kLength); y++)
        {
            expected += reference.substr(
                (static_cast<size_t>(kWidth) * y + col) * 3,
                static_cast<size_t>(std::min(16u, kWidth - col)) * 3);
        }
        EXPECT_EQ(imageStream(pdf, i), expected) << i;
    }
}

/* A known defect, also pinned by the command-line suite: a separate-plane
 * tile is read and interleaved, but only one plane's worth of it is
 * written.
 * See issue #1319. */
TEST_F(Tiff2PdfTileImage, SeparatePlaneTilesAreTruncated)
{
    Image image{32, 16, 8, 3, PHOTOMETRIC_RGB};
    image.planar = PLANARCONFIG_SEPARATE;
    image.tileWidth = 16;
    image.tileLength = 16;
    makePage(image);
    const std::string pdf = convertValid();
    std::string expected;
    for (size_t i = 0; i < 86; i++)
    {
        for (unsigned c = 0; c < 3; c++)
        {
            expected += static_cast<char>(patternByte(i, 2 * c));
        }
    }
    EXPECT_EQ(imageStream(pdf, 0), expected.substr(0, 256));
}

/* -------------------------------------------------------------------- */
/* Re-encoded and passed-through data                                    */

#if defined(ZIP_SUPPORT) || defined(CCITT_SUPPORT) || defined(JPEG_SUPPORT)
/* Decode @p stream, the whole of the data of one image of the layout
 * given, with libtiff. */
Bytes decodeStream(const std::string &stream, Image image)
{
    image.rowsPerStrip = image.length;
    MemoryTiff file;
    TIFF *tif = file.open("w");
    if (tif == nullptr)
    {
        return {};
    }
    writePage(tif, image, noTags, {Bytes(stream.begin(), stream.end())});
    TIFFClose(tif);
    tif = file.open("r");
    if (tif == nullptr)
    {
        return {};
    }
    Bytes data(static_cast<size_t>(TIFFStripSize(tif)), 0);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, data.data(),
                                   static_cast<tmsize_t>(data.size())),
              static_cast<tmsize_t>(data.size()));
    TIFFClose(tif);
    return data;
}
#endif

#ifdef ZIP_SUPPORT
TEST_F(Tiff2PdfImage, DeflateOutput)
{
    for (const uint16_t quality : {uint16_t{0}, uint16_t{2}, uint16_t{900}})
    {
        renew();
        Image image;
        image.length = 16;
        makePage(image);
        t2p_->pdf_defaultcompression = T2P_COMPRESS_ZIP;
        t2p_->pdf_defaultcompressionquality = quality;
        const std::string pdf = convertValid();
        EXPECT_TRUE(contains(pdf, "/Filter /FlateDecode ")) << quality;
        image.compression = COMPRESSION_ADOBE_DEFLATE;
        EXPECT_EQ(decodeStream(imageStream(pdf), image), patternBytes(256, 0))
            << quality;
    }
}

/* Without t2p_validate(), a predictor and a level reach the encoder. */
TEST_F(Tiff2PdfImage, DeflateOutputWithAPredictorAndALevel)
{
    for (const bool tiled : {false, true})
    {
        renew();
        Image image{32, 16, 8, 1};
        if (tiled)
        {
            image.tileWidth = 16;
            image.tileLength = 16;
        }
        makePage(image);
        t2p_->pdf_defaultcompression = T2P_COMPRESS_ZIP;
        t2p_->pdf_defaultcompressionquality = 902;
        result_ = t2p_write_pdf(t2p_, in_, out());
        const std::string pdf = written();
        ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        Image data{tiled ? 16u : 32u, 16, 8, 1};
        data.compression = COMPRESSION_ADOBE_DEFLATE;
        /* the predictor is not declared in the dictionary */
        EXPECT_FALSE(contains(pdf, "/Predictor"));
        const Bytes differences = decodeStream(imageStream(pdf), data);
        const Bytes original = patternBytes(tiled ? 256 : 512, 0);
        ASSERT_EQ(differences.size(), original.size());
        EXPECT_NE(differences, original);
    }
}

TEST_F(Tiff2PdfImage, DeflateOutputOfTiles)
{
    for (const uint16_t quality : {uint16_t{0}, uint16_t{900}})
    {
        renew();
        Image image{32, 16, 8, 1};
        image.tileWidth = 16;
        image.tileLength = 16;
        makePage(image);
        t2p_->pdf_defaultcompression = T2P_COMPRESS_ZIP;
        /* not validated, so that a zlib level reaches the encoder */
        t2p_->pdf_defaultcompressionquality = quality;
        t2p_->tiff_maxdatasize = 0;
        result_ = t2p_write_pdf(t2p_, in_, out());
        const std::string pdf = written();
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
        Image tile{16, 16, 8, 1};
        tile.compression = COMPRESSION_ADOBE_DEFLATE;
        EXPECT_EQ(decodeStream(imageStream(pdf, 1), tile),
                  patternBytes(256, 1));
    }
}

TEST_F(Tiff2PdfImage, DeflateIsPassedThroughInBothBitOrders)
{
    const Bytes strip = {0x01, 0x02, 0x80, 0x0f};
    for (const uint16_t order :
         {uint16_t{FILLORDER_MSB2LSB}, uint16_t{FILLORDER_LSB2MSB}})
    {
        renew();
        Image image;
        image.compression = COMPRESSION_ADOBE_DEFLATE;
        makePage(image, [&](TIFF *tif)
                 { TIFFSetField(tif, TIFFTAG_FILLORDER, order); }, {strip});
        const std::string pdf = convertValid();
        /* TIFFWriteRawStrip stores the bytes given, and a low-to-high
         * file has them reversed for the output */
        const std::string expected = order == FILLORDER_MSB2LSB
                                         ? std::string("\x01\x02\x80\x0f", 4)
                                         : std::string("\x80\x40\x01\xf0", 4);
        EXPECT_EQ(imageStream(pdf), expected) << order;
    }
}

TEST_F(Tiff2PdfImage, DeflateTilesArePassedThrough)
{
    for (const uint16_t order :
         {uint16_t{FILLORDER_MSB2LSB}, uint16_t{FILLORDER_LSB2MSB}})
    {
        renew();
        Image image{32, 16, 8, 1};
        image.compression = COMPRESSION_ADOBE_DEFLATE;
        image.tileWidth = 16;
        image.tileLength = 16;
        const Bytes tile = {0x01, 0x80, 0x0f};
        makePage(image, [&](TIFF *tif)
                 { TIFFSetField(tif, TIFFTAG_FILLORDER, order); },
                 {tile, tile});
        const std::string pdf = convertValid();
        const std::string expected = order == FILLORDER_MSB2LSB
                                         ? std::string("\x01\x80\x0f", 3)
                                         : std::string("\x80\x01\xf0", 3);
        EXPECT_EQ(imageStream(pdf, 1), expected) << order;
    }
}
#endif

#ifdef CCITT_SUPPORT
TEST_F(Tiff2PdfImage, Group4OutputAndPassThrough)
{
    Image image{32, 8, 1, 1};
    makePage(image);
    const std::string pdf = convertValid();
    EXPECT_TRUE(contains(pdf, "/Filter /CCITTFaxDecode "));
    image.compression = COMPRESSION_CCITTFAX4;
    EXPECT_EQ(decodeStream(imageStream(pdf), image), patternBytes(32, 0));

    const Bytes strip = {0x11, 0x80, 0x0f};
    for (const uint16_t order :
         {uint16_t{FILLORDER_MSB2LSB}, uint16_t{FILLORDER_LSB2MSB}})
    {
        renew();
        makePage(image, [&](TIFF *tif)
                 { TIFFSetField(tif, TIFFTAG_FILLORDER, order); }, {strip});
        const std::string raw = convertValid();
        const std::string expected = order == FILLORDER_MSB2LSB
                                         ? std::string("\x11\x80\x0f", 3)
                                         : std::string("\x88\x01\xf0", 3);
        EXPECT_EQ(imageStream(raw), expected) << order;
    }
}

TEST_F(Tiff2PdfImage, Group4TilesArePassedThrough)
{
    Image image{64, 16, 1, 1};
    image.compression = COMPRESSION_CCITTFAX4;
    image.tileWidth = 32;
    image.tileLength = 16;
    const Bytes tile = {0x11, 0x80, 0x0f};
    for (const uint16_t order :
         {uint16_t{FILLORDER_MSB2LSB}, uint16_t{FILLORDER_LSB2MSB}})
    {
        renew();
        makePage(image, [&](TIFF *tif)
                 { TIFFSetField(tif, TIFFTAG_FILLORDER, order); },
                 {tile, tile});
        const std::string pdf = convertValid();
        const std::string expected = order == FILLORDER_MSB2LSB
                                         ? std::string("\x11\x80\x0f", 3)
                                         : std::string("\x88\x01\xf0", 3);
        EXPECT_EQ(imageStream(pdf, 1), expected) << order;
    }
}

#endif

/* Palette images of 4 bits need no realisation without -j. */
TEST_F(Tiff2PdfImage, PaletteIndexesAreKept)
{
    Image image = palette();
    image.bps = 4;
    makePage(image, colormap(4));
    EXPECT_EQ(decodedStream(), strile(64, 0));
}

#ifdef JPEG_SUPPORT
/* A constant image, so that the decoded result of a lossy codec can be
 * compared. */
class Tiff2PdfJpegOutput : public Tiff2PdfImage
{
  protected:
    void constant(const Image &image, uint8_t value)
    {
        const size_t size =
            image.tileWidth != 0
                ? static_cast<size_t>(image.tileWidth) * image.tileLength *
                      image.spp
                : static_cast<size_t>(image.width) * image.length * image.spp;
        const size_t count =
            image.tileWidth != 0
                ? static_cast<size_t>((image.width + image.tileWidth - 1) /
                                      image.tileWidth) *
                      ((image.length + image.tileLength - 1) / image.tileLength)
                : 1;
        makePage(image, noTags, std::vector<Bytes>(count, Bytes(size, value)));
    }

    static void expectNear(const Bytes &data, size_t size, uint8_t value)
    {
        ASSERT_EQ(data.size(), size);
        for (size_t i = 0; i < size; i++)
        {
            ASSERT_NEAR(data[i], value, 2) << i;
        }
    }
};

/* JPEGTables without their SOI marker are copied up to the EOI. */
TEST_F(Tiff2PdfJpegOutput, PassThroughOfTablesWithoutSoi)
{
    const Bytes strip = {0xff, 0xd8, 0xff, 0xc0, 0x00, 0x0b, 0x08,
                         0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11,
                         0x00, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01,
                         0x00, 0x00, 0x3f, 0x00, 0x12, 0xff, 0xd9};
    const unsigned char tables[] = {0xff, 0xdb, 0x00, 0x03, 0x07, 0xff, 0xd9};
    Image image{8, 8, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_JPEG};
    makePage(
        image, [&](TIFF *tif)
        { ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLES, 7u, tables), 1); },
        {strip});
    const std::string pdf = convert();
    ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
    EXPECT_EQ(imageStream(pdf), std::string("\xff\xd8\xff\xdb\x00\x03\x07", 7) +
                                    asString(strip).substr(2));
}

TEST_F(Tiff2PdfJpegOutput, GrayAndRgbStripsAndTiles)
{
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        renew();
        const uint16_t photometric =
            spp == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB;
        constant(Image{16, 16, 8, spp, photometric}, 100);
        t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
        t2p_->pdf_defaultcompressionquality = 90;
        const std::string pdf = convertValid();
        EXPECT_TRUE(contains(pdf, "/Filter /DCTDecode ")) << spp;
        const std::string stream = imageStream(pdf);
        EXPECT_EQ(stream.substr(0, 2), "\xff\xd8");
        if (spp == 1)
        {
            Image data{16, 16, 8, 1};
            data.compression = COMPRESSION_JPEG;
            expectNear(decodeStream(stream, data), 256, 100);
        }

        renew();
        Image tiled{32, 16, 8, spp, photometric};
        tiled.tileWidth = 16;
        tiled.tileLength = 16;
        constant(tiled, 100);
        t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
        const std::string tiledPdf = convertValid();
        EXPECT_EQ(countOf(tiledPdf, "/Filter /DCTDecode "), 2u) << spp;
        EXPECT_EQ(imageStream(tiledPdf, 1).substr(0, 2), "\xff\xd8");
        if (spp == 1)
        {
            Image data{16, 16, 8, 1};
            data.compression = COMPRESSION_JPEG;
            expectNear(decodeStream(imageStream(tiledPdf, 1), data), 256, 100);
        }
    }
}

/* The image passed through from a single-strip JPEG TIFF is the strip with
 * an APP14 marker after the SOI, for RGB. */
TEST_F(Tiff2PdfJpegOutput, PassThroughInsertsTheAdobeMarker)
{
    const Bytes strip = {0xff, 0xd8, 0xff, 0xc0, 0x00, 0x0b, 0x08,
                         0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11,
                         0x00, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01,
                         0x00, 0x00, 0x3f, 0x00, 0x12, 0xff, 0xd9};
    const std::string app14("\xff\xee\x00\x0e"
                            "Adobe\0d\0\0\0\0\0",
                            16);
    const std::string frame = asString(strip).substr(2, strip.size() - 4);
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        renew();
        Image image{8,
                    8,
                    8,
                    spp,
                    static_cast<uint16_t>(spp == 1 ? PHOTOMETRIC_MINISBLACK
                                                   : PHOTOMETRIC_RGB),
                    COMPRESSION_JPEG};
        makePage(image, noTags, {strip});
        const std::string pdf = convert();
        ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        EXPECT_EQ(imageStream(pdf), std::string("\xff\xd8", 2) +
                                        (spp == 3 ? app14 : "") + frame +
                                        "\xff\xd9");
    }
}

/* The stream written is two bytes, the EOI marker, longer than the length
 * returned by t2p_readwrite_pdf_image(), so /Length and every object offset
 * after the stream are two bytes short.  Readers recover from a wrong
 * length, so the command-line tests, which read up to "endstream", pass.
 * See issue #1319. */
TEST_F(Tiff2PdfJpegOutput, PassThroughStripLengthLeavesOutTheEoi)
{
    const Bytes strip = {0xff, 0xd8, 0xff, 0xc0, 0x00, 0x0b, 0x08,
                         0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11,
                         0x00, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01,
                         0x00, 0x00, 0x3f, 0x00, 0x12, 0xff, 0xd9};
    Image image{8, 8, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_JPEG};
    makePage(image, noTags, {strip});
    const std::string pdf = convert();
    ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
    EXPECT_EQ(static_cast<size_t>(result_), pdf.size() - 2);
    const std::string stream = imageStream(pdf);
    EXPECT_TRUE(
        contains(pdf, "8 0 obj\n" + std::to_string(stream.size() - 2) + "\n"));
    const size_t table = pdf.rfind("\nxref\n") + 1;
    EXPECT_TRUE(
        contains(pdf, "startxref\n" + std::to_string(table - 2) + "\n"));
}
#endif /* JPEG_SUPPORT */

} // namespace
