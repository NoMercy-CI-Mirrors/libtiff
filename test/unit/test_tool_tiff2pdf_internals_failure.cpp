/*
 * In-process tests of the failures of tiff2pdf: the -m allocation limit,
 * the errors of the image paths, its I/O procedures and failed writes: see
 * test_tool_tiff2pdf_internals.cpp.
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
#include "tool_allocation_refusal.h"

using namespace t2ptest;

namespace
{

using Bytes = std::vector<uint8_t>;

/* -------------------------------------------------------------------- */
/* The -m limit                                                          */

class Tiff2PdfLimit : public Tiff2PdfConvert
{
  protected:
    /* The conversion fails with a limit of one byte less than @p size, and
     * succeeds with a limit of it, having written something. */
    void limitIs(tsize_t size, const std::function<void()> &prepare)
    {
        renew();
        prepare();
        t2p_->tiff_maxdatasize = size - 1;
        convert();
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR) << size;
        EXPECT_EQ(result_, 0) << size;
        EXPECT_TRUE(diag_.errorsContain("is forbidden. Limit is"))
            << lastError();
        renew();
        prepare();
        t2p_->tiff_maxdatasize = size;
        convert();
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << size << lastError();
    }
};

TEST_F(Tiff2PdfLimit, DecodedStripsAndTiles)
{
    limitIs(128, [&] { makePage(Image()); });
    Image tiled{32, 16, 8, 3, PHOTOMETRIC_RGB};
    tiled.tileWidth = 16;
    tiled.tileLength = 16;
    limitIs(768, [&] { makePage(tiled); });
}

#ifdef ZIP_SUPPORT
TEST_F(Tiff2PdfLimit, PassedThroughDeflate)
{
    Image image;
    image.compression = COMPRESSION_ADOBE_DEFLATE;
    limitIs(20, [&] { makePage(image, noTags, {Bytes(20, 1)}); });
    image.width = 32;
    image.length = 16;
    image.tileWidth = 16;
    image.tileLength = 16;
    limitIs(20, [&] { makePage(image, noTags, {Bytes(20, 1), Bytes(20, 1)}); });
}
#endif

/* The palette, the RGBA raster and the expanded buffers are larger than the
 * size checked against the limit.
 * See issue #1319. */
TEST_F(Tiff2PdfLimit, ExpansionsAreNotLimited)
{
#ifdef JPEG_SUPPORT
    /* a palette of 16 by 8 indexes becomes 384 bytes of RGB */
    makePage(palette(), colormap(8));
    t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
    t2p_->tiff_maxdatasize = 128;
    convert();
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
#endif
    /* a YCbCr raster is 4 bytes per pixel */
    renew();
    Image image{8, 8, 8, 3, PHOTOMETRIC_YCBCR};
    makePage(image, [](TIFF *tif)
             { TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 1); });
    t2p_->tiff_maxdatasize = 192;
    convert();
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
}

/* -------------------------------------------------------------------- */
/* Errors within the image functions                                     */

/* The image functions, called on a page which has been read, with the
 * fields they use changed to reach their checks. */
class Tiff2PdfImageError : public Tiff2PdfConvert
{
  protected:
    template <typename Tags>
    void prepare(const Image &image, const Tags &tags,
                 const std::vector<Bytes> &raw = {})
    {
        closeInput();
        renew();
        makePage(image, tags, raw);
        ASSERT_NO_FATAL_FAILURE(readPage());
        ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        t2p_read_tiff_size(t2p_, in_);
    }

    void prepare(const Image &image) { prepare(image, noTags); }

    void expectFails(tsize_t result, const char *phrase)
    {
        EXPECT_EQ(result, 0) << phrase;
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR) << phrase;
        EXPECT_TRUE(diag_.errorsContain(phrase))
            << phrase << ": " << lastError();
    }

    tsize_t image() { return t2p_readwrite_pdf_image(t2p_, in_, out()); }

    tsize_t tile(ttile_t i)
    {
        t2p_read_tiff_size_tile(t2p_, in_, i);
        return t2p_readwrite_pdf_image_tile(t2p_, in_, out(), i);
    }
};

Image tiledImage(uint16_t spp = 1, uint16_t photometric = 1)
{
    Image image{40, 20, 8, spp, photometric};
    image.tileWidth = 16;
    image.tileLength = 16;
    return image;
}

/* Strips past the size of the buffer are not read. */
TEST_F(Tiff2PdfImageError, StripsBeyondTheBufferAreLeftOut)
{
    Image image_;
    image_.rowsPerStrip = 2;
    prepare(image_);
    t2p_->tiff_datasize = 32;
    EXPECT_EQ(image(), 32);
    EXPECT_EQ(written(), asString(patternBytes(32, 0)));
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);

    Image rgba{16, 8, 8, 4, PHOTOMETRIC_RGB};
    rgba.rowsPerStrip = 2;
    prepare(rgba,
            [](TIFF *tif)
            {
                const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
                TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
            });
    t2p_->tiff_datasize = 512; /* all of it */
    EXPECT_EQ(image(), 384);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    prepare(rgba,
            [](TIFF *tif)
            {
                const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
                TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
            });
    t2p_->tiff_datasize = 256;
    t2p_->tiff_length = 4;
    EXPECT_EQ(image(), 192);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
}

/* Raw data with no codec of its own is decoded. */
TEST_F(Tiff2PdfImageError, RawDataWithoutACodec)
{
    prepare(Image());
    t2p_->pdf_transcode = T2P_TRANSCODE_RAW;
    EXPECT_EQ(image(), 128);
    EXPECT_EQ(written(), asString(patternBytes(128, 0)));

    prepare(tiledImage());
    t2p_->pdf_transcode = T2P_TRANSCODE_RAW;
    EXPECT_EQ(tile(0), 256);
    EXPECT_EQ(written(), asString(patternBytes(256, 0)));
}

TEST_F(Tiff2PdfImageError, APriorErrorWritesNothing)
{
    prepare(Image());
    t2p_->t2p_error = T2P_ERR_ERROR;
    EXPECT_EQ(image(), 0);
    EXPECT_EQ(t2p_readwrite_pdf_image_tile(t2p_, in_, out(), 0), 0);
    EXPECT_EQ(written(), "");
    EXPECT_TRUE(diag_.errors().empty());
}

/* An allocation of no bytes fails. */
TEST_F(Tiff2PdfImageError, AllocationFailures)
{
    const auto noData = [this]
    {
        t2p_->tiff_datasize = 0;
        return image();
    };
    const auto noTileData = [this](ttile_t i)
    {
        t2p_read_tiff_size_tile(t2p_, in_, i);
        t2p_->tiff_datasize = 0;
        return t2p_readwrite_pdf_image_tile(t2p_, in_, out(), i);
    };
    prepare(Image());
    expectFails(noData(), "Can't allocate 0 bytes");
    const auto alpha = [](TIFF *tif)
    {
        const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
        TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
    };
    prepare(Image{4, 4, 8, 4, PHOTOMETRIC_RGB}, alpha);
    expectFails(noData(), "Can't allocate 0 bytes");
    prepare(tiledImage(3, PHOTOMETRIC_CIELAB));
    expectFails(noTileData(0), "Can't allocate 0 bytes");
    Image planes{4, 4, 8, 3, PHOTOMETRIC_RGB};
    planes.planar = PLANARCONFIG_SEPARATE;
    prepare(planes);
    expectFails(noData(), "Can't allocate 0 bytes");
    prepare(tiledImage());
    expectFails(noTileData(0), "Can't allocate 0 bytes");
    Image tiledPlanes = tiledImage(3, PHOTOMETRIC_RGB);
    tiledPlanes.planar = PLANARCONFIG_SEPARATE;
    prepare(tiledPlanes);
    expectFails(noTileData(0), "Can't allocate 0 bytes");
#ifdef ZIP_SUPPORT
    Image deflate;
    deflate.compression = COMPRESSION_ADOBE_DEFLATE;
    prepare(deflate, noTags, {Bytes(8, 0)});
    expectFails(noData(), "Can't allocate 0 bytes");
    Image deflateTiles = tiledImage();
    deflateTiles.compression = COMPRESSION_ADOBE_DEFLATE;
    prepare(deflateTiles, noTags, std::vector<Bytes>(6, Bytes(8, 0)));
    expectFails(noTileData(0), "Can't allocate 0 bytes");
#endif
#ifdef CCITT_SUPPORT
    Image fax{32, 8, 1, 1};
    fax.compression = COMPRESSION_CCITTFAX4;
    prepare(fax, noTags, {Bytes(8, 0)});
    expectFails(noData(), "Can't allocate 0 bytes");
    Image faxTiles{64, 16, 1, 1};
    faxTiles.compression = COMPRESSION_CCITTFAX4;
    faxTiles.tileWidth = 32;
    faxTiles.tileLength = 16;
    prepare(faxTiles, noTags, std::vector<Bytes>(2, Bytes(8, 0)));
    expectFails(noTileData(0), "Can't allocate 0 bytes");
#endif
#ifdef JPEG_SUPPORT
    Image jpeg{8, 8, 8, 1, 1, COMPRESSION_JPEG};
    prepare(jpeg, noTags, {Bytes(20, 0)});
    expectFails(noData(), "Can't allocate 0 bytes");
    Image jpegTiles = tiledImage();
    jpegTiles.compression = COMPRESSION_JPEG;
    prepare(jpegTiles, noTags, std::vector<Bytes>(6, Bytes(20, 0)));
    expectFails(noTileData(0), "Can't allocate 0 bytes");
#endif
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
/* The image and the strip buffer of separate planes differ in size here
 * (48 and 24 bytes): refusing the second also shows that the first is freed,
 * to leaks(1) or LeakSanitizer.  Its message gives the size of the first,
 * not the 24 bytes asked for.
 * See issue #1319. */
TEST_F(Tiff2PdfImageError, SeparateStripBuffersAreRefused)
{
    Image planes{4, 4, 8, 3, PHOTOMETRIC_RGB};
    planes.planar = PLANARCONFIG_SEPARATE;
    planes.rowsPerStrip = 2;
    prepare(planes);
    ASSERT_EQ(t2p_->tiff_datasize, 48);
    const int first =
        toolalloc::requestsIn(48, [&] { EXPECT_EQ(image(), 48); });
    prepare(planes);
    const int second =
        toolalloc::requestsIn(24, [&] { EXPECT_EQ(image(), 48); });
    SKIP_UNLESS_REFUSABLE(first, 1);
    SKIP_UNLESS_REFUSABLE(second, 1);

    for (const tmsize_t size : {tmsize_t{48}, tmsize_t{24}})
    {
        prepare(planes);
        toolalloc::refuse(size);
        const tsize_t result = image();
        EXPECT_EQ(toolalloc::counted(), 1) << size;
        toolalloc::allowAll();
        expectFails(result, "Can't allocate 48 bytes of memory for "
                            "t2p_readwrite_pdf_image, ");
        EXPECT_EQ(diag_.errors().size(), 1u) << size;
        EXPECT_EQ(written(), "") << size;
    }
}

/* Both buffers of a tile of separate planes are of the size of the image
 * tile: the second is refused, then the first. */
TEST_F(Tiff2PdfImageError, SeparateTileBuffersAreRefused)
{
    Image planes = tiledImage(3, PHOTOMETRIC_RGB);
    planes.planar = PLANARCONFIG_SEPARATE;
    prepare(planes);
    t2p_read_tiff_size_tile(t2p_, in_, 0);
    ASSERT_EQ(t2p_->tiff_datasize, 768);
    const int requests =
        toolalloc::requestsIn(768, [&] { EXPECT_GT(tile(0), 0); });
    SKIP_UNLESS_REFUSABLE(requests, 2);

    for (const int which : {2, 1})
    {
        prepare(planes);
        toolalloc::refuse(768, which);
        const tsize_t result = tile(0);
        EXPECT_EQ(toolalloc::counted(), which);
        toolalloc::allowAll();
        expectFails(result, "Can't allocate 768 bytes of memory for "
                            "t2p_readwrite_pdf_image_tile, ");
        EXPECT_EQ(diag_.errors().size(), 1u) << which;
        EXPECT_EQ(written(), "") << which;
    }
}
#endif

/* A failed read of raw data: tiff2pdf reports a failed strip of Group 4 or
 * Deflate, but sets no error state, so the image is empty (a known defect,
 * pinned by the command-line suite too).
 * See issue #1319. */
TEST_F(Tiff2PdfImageError, RawStripReadFailures)
{
#ifdef ZIP_SUPPORT
    Image deflate;
    deflate.compression = COMPRESSION_ADOBE_DEFLATE;
    prepare(deflate, noTags, {Bytes(8, 0)});
    source_.failReadsAfter(0);
    EXPECT_EQ(image(), 0);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    EXPECT_TRUE(diag_.errorsContain("TIFFReadRawStrip() failed"));
    source_.resetFaults();
#endif
#ifdef CCITT_SUPPORT
    Image fax{32, 8, 1, 1};
    fax.compression = COMPRESSION_CCITTFAX4;
    prepare(fax, noTags, {Bytes(8, 0)});
    source_.failReadsAfter(0);
    EXPECT_EQ(image(), 0);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    source_.resetFaults();
#endif
}

TEST_F(Tiff2PdfImageError, RawTileReadFailures)
{
    const auto fails = [this](const Image &image_, bool tables = false)
    {
        prepare(
            image_,
            [tables](TIFF *tif)
            {
                if (tables)
                {
                    const unsigned char jpt[] = {0xff, 0xd8, 0xff, 0xdb,
                                                 0x00, 0x02, 0xff, 0xd9};
                    TIFFSetField(tif, TIFFTAG_JPEGTABLES, 8u, jpt);
                }
            },
            std::vector<Bytes>(image_.length == 16 ? 2 : 6, Bytes(8, 0)));
        t2p_read_tiff_size_tile(t2p_, in_, 0);
        source_.failReadsAfter(0);
        const tsize_t n = t2p_readwrite_pdf_image_tile(t2p_, in_, out(), 0);
        source_.resetFaults();
        EXPECT_EQ(n, 0);
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    };
#ifdef ZIP_SUPPORT
    Image deflate = tiledImage();
    deflate.compression = COMPRESSION_ADOBE_DEFLATE;
    fails(deflate);
#endif
#ifdef CCITT_SUPPORT
    Image fax{64, 16, 1, 1};
    fax.compression = COMPRESSION_CCITTFAX4;
    fax.tileWidth = 32;
    fax.tileLength = 16;
    fails(fax);
#endif
#ifdef JPEG_SUPPORT
    Image jpeg = tiledImage();
    jpeg.compression = COMPRESSION_JPEG;
    fails(jpeg);
    fails(jpeg, true);
#endif
    (void)fails;
}

TEST_F(Tiff2PdfImageError, DecodeFailures)
{
    prepare(Image());
    source_.failReadsAfter(0);
    expectFails(image(), "Error on decoding strip 0");
    source_.resetFaults();

    prepare(Image{4, 4, 8, 4, PHOTOMETRIC_RGB},
            [](TIFF *tif)
            {
                const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
                TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
            });
    source_.failReadsAfter(0);
    expectFails(image(), "Error on decoding strip 0");
    source_.resetFaults();

    Image planes{4, 4, 8, 3, PHOTOMETRIC_RGB};
    planes.planar = PLANARCONFIG_SEPARATE;
    prepare(planes);
    source_.failReadsAfter(0);
    expectFails(image(), "Error on decoding strip 0");
    source_.resetFaults();

    prepare(tiledImage());
    source_.failReadsAfter(0);
    expectFails(tile(0), "Error on decoding tile 0");
    source_.resetFaults();

    prepare(tiledImage(3, PHOTOMETRIC_CIELAB));
    source_.failReadsAfter(0);
    expectFails(tile(0), "Error on decoding tile 0");
    source_.resetFaults();

    Image tiledPlanes = tiledImage(3, PHOTOMETRIC_RGB);
    tiledPlanes.planar = PLANARCONFIG_SEPARATE;
    prepare(tiledPlanes);
    source_.failReadsAfter(0);
    expectFails(tile(0), "Error on decoding tile 0");
    source_.resetFaults();
}

TEST_F(Tiff2PdfImageError, RgbConversionFailures)
{
    Image ycbcr{8, 8, 8, 3, PHOTOMETRIC_YCBCR};
    const auto subsampling = [](TIFF *tif)
    { TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 1); };
    prepare(ycbcr, subsampling);
    source_.failReadsAfter(0);
    expectFails(image(), "to RGB at column 0, row 0");
    source_.resetFaults();

    /* libtiff's RGBA interface refuses 4-bit YCbCr */
    Image shallow = ycbcr;
    shallow.bps = 4;
    prepare(shallow, subsampling);
    expectFails(image(), "Can't convert");

    Image tiled = tiledImage(3, PHOTOMETRIC_YCBCR);
    prepare(tiled, subsampling);
    source_.failReadsAfter(0);
    expectFails(tile(0), "to RGB at column 0, row 0");
    source_.resetFaults();
    prepare(tiled, subsampling);
    t2p_->tiff_tiles[0].tiles_tilewidth = 0;
    expectFails(tile(0), "Invalid tile geometry");
    prepare(tiled, subsampling);
    expectFails(tile(6), "Tile 6 is outside");
    prepare(tiled, subsampling);
    t2p_->tiff_width = 100000;
    t2p_->tiff_length = 100000;
    t2p_->tiff_tiles[0].tiles_tilewidth = 100000;
    t2p_->tiff_tiles[0].tiles_tilelength = 100000;
    expectFails(tile(0), "Integer overflow while allocating RGBA tile raster");
}

/* The checks of the sample count against the 32 bits of the samples, which
 * the decoded sizes would exceed first in a real file. */
TEST_F(Tiff2PdfImageError, SampleCountOverflows)
{
    const auto huge = [this]
    {
        t2p_->tiff_width = 100000;
        t2p_->tiff_length = 100000;
    };
    const auto none = [this] { t2p_->tiff_width = 0; };
    const struct
    {
        Image image;
        uint16_t extra;
    } cases[] = {
        {Image{4, 4, 8, 4, PHOTOMETRIC_RGB}, EXTRASAMPLE_ASSOCALPHA},
        {Image{4, 4, 8, 4, PHOTOMETRIC_RGB}, EXTRASAMPLE_UNASSALPHA},
        {Image{4, 4, 8, 3, PHOTOMETRIC_CIELAB}, 0},
    };
    for (const auto &c : cases)
    {
        const auto tags = [&](TIFF *tif)
        {
            if (c.extra != 0)
            {
                TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &c.extra);
            }
        };
        prepare(c.image, tags);
        huge();
        expectFails(image(), "Integer overflow computing sample count");
        Image tiled = c.image;
        tiled.width = 32;
        tiled.length = 16;
        tiled.tileWidth = 16;
        tiled.tileLength = 16;
        prepare(tiled, tags);
        t2p_->tiff_tiles[0].tiles_tilewidth = 100000;
        t2p_->tiff_tiles[0].tiles_tilelength = 100000;
        expectFails(tile(0), "Integer overflow computing tile sample count");
    }
    Image ycbcr{8, 8, 8, 3, PHOTOMETRIC_YCBCR};
    const auto subsampling = [](TIFF *tif)
    { TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 1); };
    prepare(ycbcr, subsampling);
    huge();
    expectFails(image(), "Integer overflow while allocating RGBA raster");
    prepare(ycbcr, subsampling);
    none();
    expectFails(image(), "Integer overflow while allocating RGBA raster");
}

TEST_F(Tiff2PdfImageError, TileCroppingFailures)
{
    /* a YCbCr tile whose width is no multiple of the subsampling */
    Image image_ = tiledImage(3, PHOTOMETRIC_YCBCR);
    prepare(image_, [](TIFF *tif)
            { TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2); });
    t2p_->pdf_sample = T2P_SAMPLE_NOTHING;
    t2p_read_tiff_size_tile(t2p_, in_, 2);
    t2p_->tiff_tiles[0].tiles_tilewidth = 15;
    expectFails(t2p_readwrite_pdf_image_tile(t2p_, in_, out(), 2),
                "Can't crop tile 2");

    prepare(tiledImage());
    t2p_->tiff_tiles[0].tiles_tilewidth = 0;
    expectFails(tile(2), "Integer overflow while collapsing tile");

    /* a buffer too small to hold the rows of the tile: it is not cropped,
     * and then is too small for the output */
    prepare(tiledImage());
    t2p_read_tiff_size_tile(t2p_, in_, 2);
    t2p_->tiff_datasize = 100;
    expectFails(t2p_readwrite_pdf_image_tile(t2p_, in_, out(), 2),
                "Size mismatch");
    EXPECT_FALSE(diag_.warnings().empty());
}

#ifdef JPEG_SUPPORT
TEST_F(Tiff2PdfImageError, BadJpegDataIsRefused)
{
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        Image jpeg{8,
                   8,
                   8,
                   spp,
                   static_cast<uint16_t>(spp == 1 ? PHOTOMETRIC_MINISBLACK
                                                  : PHOTOMETRIC_RGB),
                   COMPRESSION_JPEG};
        prepare(jpeg, noTags, {Bytes(20, 0)});
        expectFails(image(), "Can't process JPEG data");
        prepare(jpeg, noTags, {Bytes(20, 0)});
        source_.failReadsAfter(0);
        expectFails(image(), "TIFFReadRawStrip() failed");
        source_.resetFaults();
    }
}
#endif

/* -------------------------------------------------------------------- */
/* io.c: the client procedures of the output handle                      */

class Tiff2PdfIo : public Tiff2PdfOutput
{
};

TEST_F(Tiff2PdfIo, OnlyWritesDoAnything)
{
    /* A C cast: thandle_t is not void * with the Win32 file procedures. */
    thandle_t handle = (thandle_t)t2p_;
    unsigned char byte = 0;
    void *map = nullptr;
    toff_t size = 0;
    EXPECT_EQ(t2p_readproc(handle, &byte, 1), -1);
    EXPECT_EQ(t2p_sizeproc(handle), static_cast<uint64_t>(-1));
    EXPECT_EQ(t2p_mapproc(handle, &map, &size), -1);
    t2p_unmapproc(handle, map, size);
    EXPECT_EQ(t2p_closeproc(handle), 0);
}

TEST_F(Tiff2PdfIo, DisabledWritesAndSeeksAreDiscarded)
{
    const unsigned char data[3] = {'a', 'b', 'c'};
    EXPECT_EQ(t2pWriteFile(out(), data, 3), 3);
    t2p_disable(out());
    EXPECT_EQ(t2pWriteFile(out(), data, 3), 3);
    EXPECT_EQ(t2pSeekFile(out(), 17, SEEK_SET), 17u);
    t2p_enable(out());
    EXPECT_EQ(t2pSeekFile(out(), 0, SEEK_END), 0u);
    EXPECT_EQ(written(), "abc");
    EXPECT_EQ(t2p_->outputwritten, 3);
}

/* Standard output is not sought, and without a stream writes are
 * discarded. */
TEST_F(Tiff2PdfIo, StandardOutputAndNoStream)
{
    t2p_->outputfile = stdout;
    EXPECT_EQ(t2pSeekFile(out(), 9, SEEK_SET), 9u);
    t2p_->outputfile = nullptr;
    EXPECT_EQ(t2pSeekFile(out(), 5, SEEK_SET), 5u);
    const unsigned char byte = 'x';
    EXPECT_EQ(t2pWriteFile(out(), &byte, 1), 1);
    t2p_->outputfile = file_;
    EXPECT_EQ(written(), "");
}

/* -------------------------------------------------------------------- */
/* Output failures                                                       */

/* The write procedure of the output handle of the first image: it stops
 * accepting bytes after a budget, and stays failed.  Writes discarded
 * while the output is disabled are not counted. */
struct FailingWrite
{
    static uint64_t budget;
    static uint64_t count;
    static bool failed;

    static tmsize_t proc(thandle_t handle, void *data, tmsize_t size)
    {
        const T2P *t2p = static_cast<const T2P *>(handle);
        if (t2p->outputdisable <= 0)
        {
            if (failed || count + static_cast<uint64_t>(size) > budget)
            {
                failed = true;
                return -1;
            }
            count += static_cast<uint64_t>(size);
        }
        return t2p_writeproc(handle, data, size);
    }

    static void reset(uint64_t bytes)
    {
        budget = bytes;
        count = 0;
        failed = false;
    }
};

uint64_t FailingWrite::budget = 0;
uint64_t FailingWrite::count = 0;
bool FailingWrite::failed = false;

class Tiff2PdfFailure : public Tiff2PdfConvert
{
  protected:
    void openFailing(uint64_t budget)
    {
        closeOutput();
        renewContext();
        FailingWrite::reset(budget);
        openOutput(FailingWrite::proc);
    }

    /* Convert the input with each number of bytes from 0 accepted by the
     * write procedure of the first handle, which is replaced after the
     * first image, and check that each failure is reported. */
    void sweep()
    {
        openFailing(UINT64_MAX);
        convert();
        ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        const uint64_t total = FailingWrite::count;
        ASSERT_GT(total, 100u);
        for (uint64_t n = 0; n < total; n++)
        {
            openFailing(n);
            convert();
            ASSERT_EQ(t2p_->t2p_error, T2P_ERR_ERROR) << n << " of " << total;
            ASSERT_TRUE(FailingWrite::failed) << n;
            ASSERT_FALSE(diag_.errors().empty()) << n;
            ASSERT_LE(written().size(), n) << n;
        }
    }
};

TEST_F(Tiff2PdfFailure, ASmallDocument)
{
    makePage(Image());
    sweep();
}

/* Palette, ICC profile, transfer function and information objects. */
TEST_F(Tiff2PdfFailure, ADocumentWithTheOptionalObjects)
{
    static uint16_t curve[256] = {0, 1, 2};
    makePage(palette(),
             [](TIFF *tif)
             {
                 ColorMap{8}(tif);
                 TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve);
                 TIFFSetField(tif, TIFFTAG_ICCPROFILE, 4, "icc!");
                 TIFFSetField(tif, TIFFTAG_DATETIME, "2024:01:02 03:04:05");
                 TIFFSetField(tif, TIFFTAG_SOFTWARE, "a");
                 TIFFSetField(tif, TIFFTAG_ARTIST, "b");
                 TIFFSetField(tif, TIFFTAG_DOCUMENTNAME, "c");
                 TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, "d");
             });
    sweep();
}

TEST_F(Tiff2PdfFailure, ATiledDocument)
{
    makePage(tiledImage());
    sweep();
}

#ifdef CCITT_SUPPORT
TEST_F(Tiff2PdfFailure, APassedThroughImage)
{
    Image fax{32, 8, 1, 1};
    fax.compression = COMPRESSION_CCITTFAX4;
    makePage(fax, noTags, {Bytes(8, 0x5a)});
    sweep();
}
#endif

/* The writers of the end of the file, which the sweep cannot reach, since
 * the handle is replaced after each image. */
TEST_F(Tiff2PdfFailure, TheWritersOfTheTrailer)
{
    makePage(Image());
    openFailing(0);
    t2p_->pdf_xrefcount = 1;
    t2p_->pdf_xrefoffsets =
        static_cast<uint32_t *>(_TIFFmalloc(sizeof(uint32_t)));
    ASSERT_NE(t2p_->pdf_xrefoffsets, nullptr);
    t2p_->pdf_xrefoffsets[0] = 0;
    EXPECT_EQ(t2p_write_pdf_xreftable(t2p_, out()), 0);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    t2p_->t2p_error = T2P_ERR_OK;
    EXPECT_EQ(t2p_write_pdf_trailer(t2p_, out()), 0);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
}

/* The writers without a context report a failure but cannot set the error
 * state. */
TEST_F(Tiff2PdfFailure, WritersWithoutAContextReportOnly)
{
    openFailing(0);
    const std::function<tsize_t()> writers[] = {
        [&] { return t2p_write_pdf_obj_start(1, out()); },
        [&] { return t2p_write_pdf_obj_end(out()); },
        [&] { return t2p_write_pdf_string("x", out()); },
        [&] { return t2p_write_pdf_stream_length(1, out()); },
        [&] { return t2p_write_pdf_stream_dict(0, 1, out()); },
        [&]
        {
            unsigned char byte = 'x';
            return t2p_write_pdf_stream(&byte, 1, out());
        },
    };
    for (const auto &writer : writers)
    {
        GlobalDiagnostics::errors().clear();
        EXPECT_EQ(writer(), 0);
        EXPECT_FALSE(diag_.errors().empty());
    }
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
}

/* The tool's own write procedure returns the short count of fwrite(), which
 * the writers take as success, so only the image data, written by libtiff,
 * sets the error state; main() also checks ferror().
 * See issue #1319. */
TEST_F(Tiff2PdfFailure, AStreamWhichCannotBeWritten)
{
    /* removed when the test ends, after the stream below is closed */
    const struct Remover
    {
        const char *path;
        ~Remover() { (void)std::remove(path); }
    } remover{"tool_tiff2pdf_internals_readonly.tmp"};
    const char *path = remover.path;
    makePage(Image());
    ASSERT_TRUE(std::ofstream(path, std::ios::binary).good());
    const std::unique_ptr<FILE, int (*)(FILE *)> readOnly(
        std::fopen(path, "rb"), &std::fclose);
    FILE *fp = readOnly.get();
    ASSERT_NE(fp, nullptr);
    t2p_->outputfile = fp;
    result_ = t2p_write_pdf(t2p_, in_, out());
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("Error writing encoded strip"));
    EXPECT_NE(std::ferror(fp), 0);
    t2p_->outputfile = file_;
}

} // namespace
