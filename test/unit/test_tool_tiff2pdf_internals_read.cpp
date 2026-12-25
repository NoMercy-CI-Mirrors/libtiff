/*
 * In-process tests of the reading paths of tiff2pdf (tools/tiff2pdf/read.c):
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

#include "tif_config.h"
#include "tiff2pdf_internals.h"

using namespace t2ptest;

namespace
{

using Bytes = std::vector<uint8_t>;

t2p_cs_t cs(int bits) { return static_cast<t2p_cs_t>(bits); }

/* -------------------------------------------------------------------- */
/* t2p_read_tiff_init()                                                  */

class Tiff2PdfRead : public Tiff2PdfConvert
{
};

/* The directory of each page, in the order of the pages. */
std::vector<tdir_t> pageOrder(const T2P *t2p)
{
    std::vector<tdir_t> order(t2p->tiff_pagecount);
    for (size_t i = 0; i < order.size(); i++)
    {
        order[i] = t2p->tiff_pages[i].page_directory;
    }
    return order;
}

TEST_F(Tiff2PdfRead, PagesAreOrderedByPageNumber)
{
    makeInput(
        [](TIFF *tif)
        {
            const uint16_t numbers[][2] = {{3, 4}, {1, 4}, {0, 4}, {7, 2}};
            for (const auto &n : numbers)
            {
                writePage(tif, Image(), [&](TIFF *t)
                          { TIFFSetField(t, TIFFTAG_PAGENUMBER, n[0], n[1]); });
            }
        });
    t2p_read_tiff_init(t2p_, in_);
    ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    /* the page number 7 of 2 is taken to be 2 */
    EXPECT_EQ(pageOrder(t2p_), (std::vector<tdir_t>{2, 1, 3, 0}));
}

TEST_F(Tiff2PdfRead, ReducedImagesAreNotPages)
{
    makeInput(
        [](TIFF *tif)
        {
            const uint32_t types[] = {0, FILETYPE_REDUCEDIMAGE, FILETYPE_PAGE,
                                      FILETYPE_MASK};
            for (const uint32_t type : types)
            {
                writePage(tif, Image(), [&](TIFF *t)
                          { TIFFSetField(t, TIFFTAG_SUBFILETYPE, type); });
            }
            writePage(tif, Image(), noTags);
        });
    t2p_read_tiff_init(t2p_, in_);
    ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    EXPECT_EQ(pageOrder(t2p_), (std::vector<tdir_t>{0, 2, 4}));
}

/* Each page adds five objects, and each optional object one or more. */
TEST_F(Tiff2PdfRead, ObjectCountsForTheOptionalObjects)
{
    static uint16_t curve[256] = {0, 1};
    makeInput(
        [](TIFF *tif)
        {
            writePage(tif, palette(), colormap(8));
            Image tiled;
            tiled.width = 32;
            tiled.length = 16;
            tiled.tileWidth = 16;
            tiled.tileLength = 16;
            writePage(tif, tiled, noTags);
        });
    t2p_read_tiff_init(t2p_, in_);
    ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    EXPECT_EQ(t2p_->tiff_pages[0].page_extra, 1u);
    EXPECT_EQ(t2p_->pdf_xrefcount, 3u + 6u + 5u + 2u);
    EXPECT_EQ(t2p_->pdf_minorversion, 1);

    renew();
    makePage(Image(), [](TIFF *tif)
             { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve); });
    t2p_read_tiff_init(t2p_, in_);
    EXPECT_EQ(t2p_->tiff_transferfunctioncount, 1);
    EXPECT_EQ(t2p_->tiff_pages[0].page_extra, 2u);
    EXPECT_EQ(t2p_->pdf_xrefcount, 3u + 5u + 2u);
    EXPECT_EQ(t2p_->pdf_minorversion, 2);
}

/* A separate-plane tiled page has a tile for each sample of each tile of
 * the image. */
TEST_F(Tiff2PdfRead, SeparatePlaneTileCounts)
{
    Image image;
    image.width = 32;
    image.length = 16;
    image.spp = 3;
    image.photometric = PHOTOMETRIC_RGB;
    image.planar = PLANARCONFIG_SEPARATE;
    image.tileWidth = 16;
    image.tileLength = 16;
    makePage(image);
    t2p_read_tiff_init(t2p_, in_);
    ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    EXPECT_EQ(t2p_->tiff_pages[0].page_tilecount, 6u);
    EXPECT_EQ(t2p_->tiff_tiles[0].tiles_tilecount, 2u);
    EXPECT_EQ(t2p_->tiff_tiles[0].tiles_tilewidth, 16u);
    EXPECT_EQ(t2p_->tiff_tiles[0].tiles_tilelength, 16u);
}

/* More directories than a PDF of 65534 pages can hold. */
TEST_F(Tiff2PdfRead, TooManyDirectoriesAreRefused)
{
    RawTiff first(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t offset = static_cast<uint32_t>(first.addData("x", 1));
    first.addIfd({first.entryShort(TIFFTAG_IMAGEWIDTH, {1}),
                  first.entryShort(TIFFTAG_IMAGELENGTH, {1}),
                  first.entryLong(TIFFTAG_STRIPOFFSETS, {offset}),
                  first.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1})});
    for (uint32_t i = 0; i < TIFF_DIR_MAX; i++)
    {
        first.addIfd({first.entryShort(TIFFTAG_IMAGEWIDTH, {1})});
    }
    source_.data() = first.bytes();
    openInput();
    t2p_read_tiff_init(t2p_, in_);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("TIFF contains too many directories"));
}

TEST_F(Tiff2PdfRead, ADirectoryWhichCannotBeReadIsRefused)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t offset = static_cast<uint32_t>(raw.addData("x", 1));
    raw.addIfd({raw.entryShort(TIFFTAG_IMAGEWIDTH, {1}),
                raw.entryShort(TIFFTAG_IMAGELENGTH, {1}),
                raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset}),
                raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1})});
    raw.addIfd({raw.entryShort(TIFFTAG_IMAGEWIDTH, {1})});
    source_.data() = raw.bytes();
    openInput();
    t2p_read_tiff_init(t2p_, in_);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("Can't set directory 1"));
}

/* -------------------------------------------------------------------- */
/* t2p_read_tiff_data()                                                  */

/* An 8 by 8, one-strip image assembled byte by byte, so that any tag can
 * be given any value, or be left out. */
class RawImage
{
  public:
    RawImage() : raw_(RawTiff::ByteOrder::little, RawTiff::Variant::classic)
    {
        const Bytes pixels(192, 0x40);
        offset_ =
            static_cast<uint32_t>(raw_.addData(pixels.data(), pixels.size()));
        set(TIFFTAG_IMAGEWIDTH, 8);
        set(TIFFTAG_IMAGELENGTH, 8);
        set(TIFFTAG_BITSPERSAMPLE, 8);
        set(TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
        set(TIFFTAG_SAMPLESPERPIXEL, 1);
        set(TIFFTAG_ROWSPERSTRIP, 8);
    }

    RawImage &set(uint16_t tag, uint32_t value)
    {
        entries_[tag] =
            value > 0xffff
                ? raw_.entryLong(tag, {value})
                : raw_.entryShort(tag, {static_cast<uint16_t>(value)});
        return *this;
    }

    RawImage &set(const RawTiff::Entry &entry)
    {
        entries_[entry.tag] = entry;
        return *this;
    }

    RawImage &remove(uint16_t tag)
    {
        entries_.erase(tag);
        return *this;
    }

    const RawTiff &raw() const { return raw_; }

    /* Three strips rather than one, as libtiff needs to keep separate
     * planes of an old-style JPEG image. */
    RawImage &threeStrips()
    {
        threeStrips_ = true;
        return *this;
    }

    Bytes bytes()
    {
        if (threeStrips_)
        {
            set(raw_.entryLong(TIFFTAG_STRIPOFFSETS,
                               {offset_, offset_ + 64, offset_ + 128}));
            set(raw_.entryLong(TIFFTAG_STRIPBYTECOUNTS, {64, 64, 64}));
        }
        else
        {
            set(raw_.entryLong(TIFFTAG_STRIPOFFSETS, {offset_}));
            set(raw_.entryLong(TIFFTAG_STRIPBYTECOUNTS, {192}));
        }
        std::vector<RawTiff::Entry> list(entries_.size());
        size_t i = 0;
        for (const auto &e : entries_)
        {
            list[i++] = e.second;
        }
        RawTiff copy = raw_;
        copy.addIfd(list);
        return copy.bytes();
    }

  private:
    RawTiff raw_;
    std::map<uint16_t, RawTiff::Entry> entries_;
    uint32_t offset_ = 0;
    bool threeStrips_ = false;
};

class Tiff2PdfReadData : public Tiff2PdfConvert
{
  protected:
    void load(RawImage image)
    {
        renew();
        closeInput();
        source_.data() = image.bytes();
        openInput();
    }

    void read(RawImage image)
    {
        ASSERT_NO_FATAL_FAILURE(load(std::move(image)));
        ASSERT_NO_FATAL_FAILURE(readPage());
    }

    /* The page is refused with a message holding @p phrase. */
    void refuses(RawImage image, const char *phrase)
    {
        ASSERT_NO_FATAL_FAILURE(read(std::move(image)));
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR) << phrase;
        EXPECT_TRUE(diag_.errorsContain(phrase))
            << phrase << ": " << lastError();
    }

    void accepts(RawImage image)
    {
        ASSERT_NO_FATAL_FAILURE(read(std::move(image)));
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
    }

    bool warned(const char *phrase)
    {
        for (const std::string &w : diag_.warnings())
        {
            if (contains(w, phrase))
            {
                return true;
            }
        }
        return false;
    }
};

TEST_F(Tiff2PdfReadData, RefusesUnsupportedImages)
{
    refuses(RawImage().set(TIFFTAG_COMPRESSION, 65000), "not configured");
    refuses(RawImage().set(TIFFTAG_BITSPERSAMPLE, 16),
            "with 16 bits per sample");
    refuses(RawImage().set(TIFFTAG_SAMPLESPERPIXEL, 5),
            "with 5 samples per pixel");
    refuses(RawImage().set(TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT),
            "with sample format 2");
    refuses(RawImage().set(TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP),
            "with sample format 3");
    refuses(RawImage().remove(TIFFTAG_PHOTOMETRIC),
            "no photometric interpretation tag");
    refuses(RawImage().set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGL),
            "LogL/LogLuv");
    refuses(RawImage()
                .set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGLUV)
                .set(TIFFTAG_SAMPLESPERPIXEL, 3),
            "LogL/LogLuv");
    refuses(RawImage().set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MASK),
            "with photometric interpretation 4");
}

TEST_F(Tiff2PdfReadData, AcceptsUnsignedAndUndefinedSampleFormats)
{
    accepts(RawImage().set(TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT));
    accepts(RawImage().set(TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_VOID));
}

TEST_F(Tiff2PdfReadData, GrayAndBilevel)
{
    accepts(RawImage());
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_GRAY);
    EXPECT_EQ(t2p_->pdf_switchdecode, 0);
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_NOTHING);
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
    accepts(RawImage().set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE));
    EXPECT_EQ(t2p_->pdf_switchdecode, 1);
    for (const uint16_t photometric :
         {uint16_t{PHOTOMETRIC_MINISWHITE}, uint16_t{PHOTOMETRIC_MINISBLACK}})
    {
        accepts(RawImage()
                    .set(TIFFTAG_PHOTOMETRIC, photometric)
                    .set(TIFFTAG_BITSPERSAMPLE, 1));
        EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_BILEVEL);
        EXPECT_EQ(t2p_->pdf_switchdecode,
                  photometric == PHOTOMETRIC_MINISWHITE ? 1 : 0);
#ifdef CCITT_SUPPORT
        EXPECT_EQ(t2p_->pdf_compression, T2P_COMPRESS_G4);
#endif
    }
}

/* -i inverts the decoding, which a min-is-white image inverts back. */
TEST_F(Tiff2PdfReadData, InversionOfColours)
{
    ASSERT_NO_FATAL_FAILURE(load(RawImage()));
    t2p_->pdf_colorspace_invert = 1;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_switchdecode, 1);
    ASSERT_NO_FATAL_FAILURE(
        load(RawImage().set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE)));
    t2p_->pdf_colorspace_invert = 1;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_switchdecode, 0);
}

RawImage rgb(uint16_t spp = 3)
{
    RawImage image;
    image.set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB)
        .set(TIFFTAG_SAMPLESPERPIXEL, spp);
    return image;
}

TEST_F(Tiff2PdfReadData, RgbAndItsExtraSamples)
{
    accepts(rgb());
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_RGB);
    accepts(rgb(4).set(TIFFTAG_EXTRASAMPLES, EXTRASAMPLE_ASSOCALPHA));
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_RGBAA_TO_RGB);
    accepts(rgb(4).set(TIFFTAG_EXTRASAMPLES, EXTRASAMPLE_UNASSALPHA));
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_RGBA_TO_RGB);
    accepts(rgb(4).set(TIFFTAG_EXTRASAMPLES, EXTRASAMPLE_UNSPECIFIED));
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_NOTHING);
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_RGB);
    EXPECT_TRUE(warned("assuming RGBA"));
    accepts(rgb(4));
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_CMYK);
    EXPECT_EQ(t2p_->pdf_switchdecode, 1);
    EXPECT_TRUE(warned("assuming inverse CMYK"));
}

TEST_F(Tiff2PdfReadData, RgbRefusals)
{
    refuses(rgb(4)
                .set(TIFFTAG_BITSPERSAMPLE, 4)
                .set(TIFFTAG_EXTRASAMPLES, EXTRASAMPLE_ASSOCALPHA),
            "No support for BitsPerSample=4 for RGBA");
    refuses(rgb(4)
                .set(TIFFTAG_BITSPERSAMPLE, 4)
                .set(TIFFTAG_EXTRASAMPLES, EXTRASAMPLE_UNASSALPHA),
            "No support for BitsPerSample=4 for RGBA");
    refuses(rgb(2), "with 2 samples per pixel");
    refuses(rgb(1), "with 1 samples per pixel");
}

/* Values which libtiff passes on, or corrects, before tiff2pdf sees
 * them. */
TEST_F(Tiff2PdfReadData, OddValuesOfTags)
{
    RawImage noPlanes = rgb();
    noPlanes.set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE)
        .remove(TIFFTAG_SAMPLESPERPIXEL);
    ASSERT_NO_FATAL_FAILURE(load(noPlanes));
    t2p_read_tiff_init(t2p_, in_);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("Missing SamplesPerPixel"));

    /* an orientation above 8 does not reach tiff2pdf */
    accepts(RawImage().set(TIFFTAG_ORIENTATION, 9));
    EXPECT_EQ(t2p_->tiff_orientation, ORIENTATION_TOPLEFT);
    accepts(RawImage().remove(TIFFTAG_COMPRESSION));
    EXPECT_EQ(t2p_->tiff_compression, COMPRESSION_NONE);
}

RawImage indexed(uint16_t photometric, uint16_t spp = 1)
{
    RawImage image;
    image.set(TIFFTAG_PHOTOMETRIC, photometric)
        .set(TIFFTAG_SAMPLESPERPIXEL, spp);
    return image;
}

/* A 3 component color map of 8 bit values, or 16 bit with @p high. */
RawImage &withColorMap(RawImage &image, bool high)
{
    std::vector<uint8_t> map(768 * 2, 0);
    for (size_t i = 0; i < 768; i++)
    {
        const uint16_t v =
            static_cast<uint16_t>((i % 256) * (high ? 257u : 1u));
        map[2 * i] = static_cast<uint8_t>(v & 0xff);
        map[2 * i + 1] = static_cast<uint8_t>(v >> 8);
    }
    return image.set(RawTiff::entryRaw(TIFFTAG_COLORMAP, TIFF_SHORT, 768, map));
}

TEST_F(Tiff2PdfReadData, Palettes)
{
    for (const bool high : {false, true})
    {
        RawImage image = indexed(PHOTOMETRIC_PALETTE);
        accepts(withColorMap(image, high));
        EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_PALETTE));
        EXPECT_EQ(t2p_->pdf_palettesize, 768);
        ASSERT_NE(t2p_->pdf_palette, nullptr);
        for (int i = 0; i < 256; i++)
        {
            ASSERT_EQ(t2p_->pdf_palette[static_cast<size_t>(i) * 3], i);
            ASSERT_EQ(t2p_->pdf_palette[static_cast<size_t>(i) * 3 + 2], i);
        }
        EXPECT_EQ(warned("Assuming 8-bit colormap"), !high);
    }
    /* an RGB image marked as indexed, but without a color map */
    refuses(indexed(PHOTOMETRIC_RGB).set(TIFFTAG_INDEXED, 1),
            "has no color map");
    /* an RGB image marked as indexed is a palette image too */
    RawImage image = indexed(PHOTOMETRIC_RGB);
    image.set(TIFFTAG_INDEXED, 1);
    accepts(withColorMap(image, true));
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_PALETTE));
}

/* The same context reads a second palette over the first. */
TEST_F(Tiff2PdfReadData, APaletteReplacesTheLast)
{
    RawImage image = indexed(PHOTOMETRIC_PALETTE);
    accepts(withColorMap(image, true));
    const uint16_t size = t2p_->pdf_palettesize;
    t2p_read_tiff_data(t2p_, in_);
    EXPECT_EQ(t2p_->pdf_palettesize, size);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
}

TEST_F(Tiff2PdfReadData, PaletteRefusals)
{
    /* Without a color map, libtiff itself changes the photometric
     * interpretation, so only the sample count can be refused. */
    RawImage image = indexed(PHOTOMETRIC_PALETTE, 3);
    refuses(withColorMap(image, true), "not one sample per pixel");
}

RawImage cmyk()
{
    RawImage image;
    image.set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_SEPARATED)
        .set(TIFFTAG_SAMPLESPERPIXEL, 4);
    return image;
}

TEST_F(Tiff2PdfReadData, Separated)
{
    accepts(cmyk());
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_CMYK);
    accepts(cmyk().set(TIFFTAG_INKSET, INKSET_CMYK));
    refuses(cmyk().set(TIFFTAG_INKSET, INKSET_MULTIINK),
            "its inkset is not CMYK");
    refuses(cmyk().set(TIFFTAG_SAMPLESPERPIXEL, 3),
            "because it has 3 samples per pixel");
    refuses(cmyk().set(TIFFTAG_INDEXED, 1), "not one sample per pixel");
}

/* A CMYK palette needs four color map arrays, but libtiff's ColorMap has
 * three, so every such image is refused and the rest of the CMYK palette
 * code cannot be reached.
 * See issue #1319. */
TEST_F(Tiff2PdfReadData, ACmykPaletteAlwaysLacksItsFourthArray)
{
    RawImage image = indexed(PHOTOMETRIC_SEPARATED);
    image.set(TIFFTAG_INDEXED, 1);
    refuses(withColorMap(image, true), "Error getting 4 components");
    image = indexed(PHOTOMETRIC_SEPARATED);
    image.set(TIFFTAG_INDEXED, 1);
    refuses(image, "has no color map");
}

RawImage lab(uint16_t photometric, uint16_t spp = 3, uint16_t bps = 8)
{
    RawImage image;
    image.set(TIFFTAG_PHOTOMETRIC, photometric)
        .set(TIFFTAG_SAMPLESPERPIXEL, spp)
        .set(TIFFTAG_BITSPERSAMPLE, bps);
    return image;
}

TEST_F(Tiff2PdfReadData, LabImages)
{
    accepts(lab(PHOTOMETRIC_CIELAB));
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_LAB);
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED);
    EXPECT_EQ(t2p_->pdf_labrange[0], -127);
    EXPECT_EQ(t2p_->pdf_labrange[3], 127);
    EXPECT_FLOAT_EQ(t2p_->tiff_whitechromaticities[0], 0.3457f);
    EXPECT_FLOAT_EQ(t2p_->tiff_whitechromaticities[1], 0.3585f);

    accepts(lab(PHOTOMETRIC_ICCLAB));
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_NOTHING);
    EXPECT_EQ(t2p_->pdf_labrange[0], 0);
    EXPECT_EQ(t2p_->pdf_labrange[3], 255);

    accepts(lab(PHOTOMETRIC_ITULAB));
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED);
    EXPECT_EQ(t2p_->pdf_labrange[0], -85);
    EXPECT_EQ(t2p_->pdf_labrange[1], 85);
    EXPECT_EQ(t2p_->pdf_labrange[2], -75);
    EXPECT_EQ(t2p_->pdf_labrange[3], 124);

    refuses(lab(PHOTOMETRIC_CIELAB, 1), "samplesperpixel = 1 for CIELAB");
    refuses(lab(PHOTOMETRIC_CIELAB, 3, 4), "bitspersample = 4 for CIELAB");
    refuses(lab(PHOTOMETRIC_ITULAB, 1), "samplesperpixel = 1 for ITULAB");
    refuses(lab(PHOTOMETRIC_ITULAB, 3, 4), "bitspersample = 4 for ITULAB");
}

TEST_F(Tiff2PdfReadData, YcbcrImages)
{
    /* libtiff rejects one-sample contiguous YCbCr itself */
    accepts(lab(PHOTOMETRIC_YCBCR, 1)
                .set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE));
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_GRAY);
    EXPECT_EQ(t2p_->tiff_photometric, PHOTOMETRIC_MINISBLACK);
    accepts(lab(PHOTOMETRIC_YCBCR));
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_RGB);
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_YCBCR_TO_RGB);
}

TEST_F(Tiff2PdfReadData, PlanarConfiguration)
{
    accepts(rgb().set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG));
    accepts(rgb().set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE));
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG);
    refuses(rgb()
                .set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE)
                .set(TIFFTAG_BITSPERSAMPLE, 4),
            "separated planar configuration and 4 bits per sample");
}

TEST_F(Tiff2PdfReadData, ResolutionUnits)
{
    const auto resolution = [](RawImage &image) -> RawImage &
    {
        const RawTiff &raw = image.raw();
        image.set(raw.entryRational(TIFFTAG_XRESOLUTION, 100, 1));
        image.set(raw.entryRational(TIFFTAG_YRESOLUTION, 50, 1));
        return image;
    };
    RawImage image;
    accepts(resolution(image));
    EXPECT_EQ(t2p_->tiff_resunit, RESUNIT_INCH);
    EXPECT_FLOAT_EQ(t2p_->tiff_xres, 100.0f);
    EXPECT_FLOAT_EQ(t2p_->tiff_yres, 50.0f);
    image.set(TIFFTAG_RESOLUTIONUNIT, RESUNIT_CENTIMETER);
    accepts(resolution(image));
    EXPECT_FLOAT_EQ(t2p_->tiff_xres, 254.0f);
    EXPECT_FLOAT_EQ(t2p_->tiff_yres, 127.0f);
    /* -u m applies to images without a unit */
    image.set(TIFFTAG_RESOLUTIONUNIT, RESUNIT_NONE);
    ASSERT_NO_FATAL_FAILURE(load(resolution(image)));
    t2p_->pdf_centimeters = 1;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_FLOAT_EQ(t2p_->tiff_xres, 254.0f);
    accepts(RawImage());
    EXPECT_EQ(t2p_->tiff_xres, 0.0f);
    EXPECT_EQ(t2p_->tiff_yres, 0.0f);
}

TEST_F(Tiff2PdfReadData, ColourCalibrationAndProfiles)
{
    const auto white = [](RawImage &image) -> RawImage &
    {
        std::vector<uint8_t> value(16, 0);
        const uint32_t pairs[4] = {3127, 10000, 3290, 10000};
        for (size_t i = 0; i < 4; i++)
        {
            for (size_t b = 0; b < 4; b++)
            {
                value[4 * i + b] = static_cast<uint8_t>(pairs[i] >> (8 * b));
            }
        }
        return image.set(
            RawTiff::entryRaw(TIFFTAG_WHITEPOINT, TIFF_RATIONAL, 2, value));
    };
    RawImage gray;
    accepts(white(gray));
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_GRAY | T2P_CS_CALGRAY));
    EXPECT_FLOAT_EQ(t2p_->tiff_whitechromaticities[0], 0.3127f);
    EXPECT_FLOAT_EQ(t2p_->tiff_whitechromaticities[1], 0.3290f);
    RawImage colour = rgb();
    accepts(white(colour));
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_CALRGB));
    RawImage labImage = lab(PHOTOMETRIC_CIELAB);
    accepts(white(labImage));
    EXPECT_FLOAT_EQ(t2p_->tiff_whitechromaticities[0], 0.3127f);

    ASSERT_NO_FATAL_FAILURE(load(rgb().set(RawTiff::entryRaw(
        TIFFTAG_ICCPROFILE, TIFF_UNDEFINED, 6, Bytes{1, 2, 3, 4, 5, 6}))));
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_ICCBASED));
    EXPECT_EQ(t2p_->tiff_iccprofilelength, 6u);
}

TEST_F(Tiff2PdfReadData, PrimaryChromaticitiesCalibrateRgb)
{
    makePage(
        Image{8, 8, 8, 3, PHOTOMETRIC_RGB},
        [](TIFF *tif)
        {
            const float primaries[6] = {0.64f, 0.33f, 0.3f, 0.6f, 0.15f, 0.06f};
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_PRIMARYCHROMATICITIES, primaries), 1);
        });
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_CALRGB));
    EXPECT_FLOAT_EQ(t2p_->tiff_primarychromaticities[0], 0.64f);
    EXPECT_FLOAT_EQ(t2p_->tiff_primarychromaticities[5], 0.06f);
}

TEST_F(Tiff2PdfReadData, ThreeTransferFunctions)
{
    static uint16_t curve[3][256] = {{1}, {2}, {3}};
    makePage(Image{8, 8, 8, 3, PHOTOMETRIC_RGB},
             [](TIFF *tif)
             {
                 ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve[0],
                                        curve[1], curve[2]),
                           1);
             });
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->tiff_transferfunctioncount, 3);
    EXPECT_EQ(t2p_->tiff_transferfunction[2][0], 3);
}

#ifdef CCITT_SUPPORT
TEST_F(Tiff2PdfReadData, Group4IsPassedThroughWhenOneStrip)
{
    RawImage image;
    image.set(TIFFTAG_BITSPERSAMPLE, 1)
        .set(TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
    accepts(image);
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_RAW);
    EXPECT_EQ(t2p_->pdf_compression, T2P_COMPRESS_G4);
    accepts(image.set(TIFFTAG_ROWSPERSTRIP, 4));
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
    EXPECT_EQ(t2p_->pdf_compression, T2P_COMPRESS_G4);
    image.set(TIFFTAG_ROWSPERSTRIP, 8);
    ASSERT_NO_FATAL_FAILURE(load(image));
    t2p_->pdf_nopassthrough = 1;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
}
#endif

#ifdef ZIP_SUPPORT
TEST_F(Tiff2PdfReadData, DeflateIsPassedThroughExceptForYcbcr)
{
    for (const uint16_t codec :
         {uint16_t{COMPRESSION_ADOBE_DEFLATE}, uint16_t{COMPRESSION_DEFLATE}})
    {
        accepts(RawImage().set(TIFFTAG_COMPRESSION, codec));
        EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_RAW);
        EXPECT_EQ(t2p_->pdf_compression, T2P_COMPRESS_ZIP);
        EXPECT_EQ(t2p_->pdf_compressionquality, PREDICTOR_NONE);
        EXPECT_EQ(t2p_->pdf_minorversion, 2);
    }
    accepts(RawImage()
                .set(TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE)
                .set(TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL));
    EXPECT_EQ(t2p_->pdf_compressionquality, PREDICTOR_HORIZONTAL);
    accepts(lab(PHOTOMETRIC_YCBCR)
                .set(TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE));
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
}
#endif

#ifdef JPEG_SUPPORT
TEST_F(Tiff2PdfReadData, JpegPassThroughLimits)
{
    const auto jpeg = []
    {
        RawImage image;
        image.set(TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
        return image;
    };
    accepts(jpeg());
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_RAW);
    EXPECT_EQ(t2p_->pdf_compression, T2P_COMPRESS_JPEG);
    /* many strips: the height must fit in 16 bits */
    accepts(
        jpeg().set(TIFFTAG_IMAGELENGTH, 70000).set(TIFFTAG_ROWSPERSTRIP, 8));
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
    EXPECT_TRUE(warned("restart interval or image height"));
    /* and so must the MCUs in a strip */
    diag_.warnings().clear();
    accepts(jpeg()
                .set(TIFFTAG_IMAGEWIDTH, 100000)
                .set(TIFFTAG_IMAGELENGTH, 60000)
                .set(TIFFTAG_ROWSPERSTRIP, 64));
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
    EXPECT_TRUE(warned("restart interval or image height"));
    refuses(jpeg()
                .set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB)
                .set(TIFFTAG_SAMPLESPERPIXEL, 3)
                .set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE),
            "JPEG compression and separated planar configuration");
}

/* With -j, YCbCr is re-encoded from its samples only where DCTDecode shows
 * them as they are; otherwise it is converted to RGB first. */
TEST_F(Tiff2PdfReadData, JpegOutputOfYcbcr)
{
    const auto ycbcr = []
    {
        RawImage image = lab(PHOTOMETRIC_YCBCR);
        image.set(image.raw().entryShort(TIFFTAG_YCBCRSUBSAMPLING, {2, 2}));
        return image;
    };
    const auto fromSamples = [this](RawImage image)
    {
        ASSERT_NO_FATAL_FAILURE(load(std::move(image)));
        t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
        ASSERT_NO_FATAL_FAILURE(readPage());
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_NOTHING);
        EXPECT_EQ(t2p_->tiff_photometric, PHOTOMETRIC_YCBCR);
    };
    const auto converted = [this](RawImage image)
    {
        ASSERT_NO_FATAL_FAILURE(load(std::move(image)));
        t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
        ASSERT_NO_FATAL_FAILURE(readPage());
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_YCBCR_TO_RGB);
        EXPECT_EQ(t2p_->tiff_photometric, PHOTOMETRIC_RGB);
    };
    fromSamples(ycbcr());
    /* strips of whole rows of blocks */
    fromSamples(ycbcr().set(TIFFTAG_ROWSPERSTRIP, 4));
    converted(ycbcr().set(TIFFTAG_ROWSPERSTRIP, 3));
    /* 4x4 is too many blocks for one MCU */
    {
        RawImage image = lab(PHOTOMETRIC_YCBCR);
        image.set(image.raw().entryShort(TIFFTAG_YCBCRSUBSAMPLING, {4, 4}));
        converted(image);
    }
    /* coefficients and reference black and white other than JFIF's */
    {
        RawImage image = ycbcr();
        const std::vector<uint8_t> coefficients = {1, 0, 0, 0, 4, 0, 0, 0,
                                                   1, 0, 0, 0, 2, 0, 0, 0,
                                                   1, 0, 0, 0, 4, 0, 0, 0};
        image.set(RawTiff::entryRaw(TIFFTAG_YCBCRCOEFFICIENTS, TIFF_RATIONAL, 3,
                                    coefficients));
        converted(image);
    }
    {
        RawImage image = ycbcr();
        std::vector<uint8_t> black(48, 0);
        const uint32_t values[6] = {16, 235, 128, 240, 128, 240};
        for (size_t i = 0; i < 6; i++)
        {
            black[8 * i] = static_cast<uint8_t>(values[i]);
            black[8 * i + 4] = 1;
        }
        image.set(RawTiff::entryRaw(TIFFTAG_REFERENCEBLACKWHITE, TIFF_RATIONAL,
                                    6, black));
        converted(image);
    }
    converted(ycbcr().set(TIFFTAG_BITSPERSAMPLE, 4));
}

/* A palette is realised for JPEG output, which then needs no palette
 * object. */
TEST_F(Tiff2PdfReadData, JpegOutputOfAPalette)
{
    RawImage image = indexed(PHOTOMETRIC_PALETTE);
    ASSERT_NO_FATAL_FAILURE(load(withColorMap(image, true)));
    t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_sample, T2P_SAMPLE_REALIZE_PALETTE);
    EXPECT_EQ(t2p_->pdf_colorspace, T2P_CS_RGB);
    EXPECT_EQ(t2p_->tiff_samplesperpixel, 3);
    EXPECT_EQ(t2p_->tiff_photometric, PHOTOMETRIC_RGB);
    EXPECT_EQ(t2p_->tiff_pages[0].page_extra, 0u);
}
#endif /* JPEG_SUPPORT */

#ifdef OJPEG_SUPPORT
TEST_F(Tiff2PdfReadData, SeparateOldStyleJpegIsRefused)
{
#ifdef DEFER_STRILE_LOAD
    GTEST_SKIP() << "built with deferred strile loading, the library does not "
                    "open the file";
#else
    refuses(rgb()
                .set(TIFFTAG_COMPRESSION, COMPRESSION_OJPEG)
                .set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE)
                .threeStrips(),
            "OJPEG compression and separated planar configuration");
#endif
}
#endif

/* -------------------------------------------------------------------- */
/* t2p_read_tiff_size() and t2p_read_tiff_size_tile()                    */

class Tiff2PdfReadSize : public Tiff2PdfReadData
{
  protected:
    void size(RawImage image)
    {
        accepts(std::move(image));
        t2p_read_tiff_size(t2p_, in_);
    }
};

TEST_F(Tiff2PdfReadSize, DecodedImages)
{
    size(RawImage());
    EXPECT_EQ(t2p_->tiff_datasize, 64);
    size(rgb());
    EXPECT_EQ(t2p_->tiff_datasize, 192);
    size(rgb().set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE));
    EXPECT_EQ(t2p_->tiff_datasize, 192);
}

TEST_F(Tiff2PdfReadSize, SizesWhichDoNotFitAreRefused)
{
    if (sizeof(tmsize_t) <= 4)
    {
        GTEST_SKIP() << "the large images cannot be opened";
    }
    /* scanlines of 2^32 bytes: 2^31 rows do not fit a tmsize_t, and
     * 2^32 - 1 rows do not fit 64 bits */
    ASSERT_NO_FATAL_FAILURE(load(rgb(4).set(TIFFTAG_IMAGEWIDTH, 0x40000000)));
    t2p_->pdf_transcode = T2P_TRANSCODE_ENCODE;
    t2p_->tiff_length = 0x80000000u;
    t2p_read_tiff_size(t2p_, in_);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("Integer overflow"));
    t2p_->t2p_error = T2P_ERR_OK;
    t2p_->tiff_length = UINT32_MAX;
    t2p_->tiff_samplesperpixel = 4;
    t2p_->tiff_planar = PLANARCONFIG_SEPARATE;
    t2p_read_tiff_size(t2p_, in_);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
}

/* Raw data with no codec of its own is sized as decoded data. */
TEST_F(Tiff2PdfReadSize, RawDataWithoutACodec)
{
    accepts(RawImage());
    t2p_->pdf_transcode = T2P_TRANSCODE_RAW;
    t2p_->pdf_compression = T2P_COMPRESS_NONE;
    t2p_read_tiff_size(t2p_, in_);
    EXPECT_EQ(t2p_->tiff_datasize, 64);
}

TEST_F(Tiff2PdfReadSize, AnImageOfNoRowsIsRefused)
{
    ASSERT_NO_FATAL_FAILURE(load(RawImage()));
    t2p_->tiff_length = 0;
    t2p_read_tiff_size(t2p_, in_);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
}

#ifdef CCITT_SUPPORT
TEST_F(Tiff2PdfReadSize, PassedThroughGroup4IsTheStripByteCount)
{
    size(RawImage()
             .set(TIFFTAG_BITSPERSAMPLE, 1)
             .set(TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4));
    EXPECT_EQ(t2p_->tiff_datasize, 192);
}
#endif

#ifdef JPEG_SUPPORT
/* A JPEG passed through: SOI, the tables without their markers, APP14 for
 * RGB, each strip without SOI and EOI, restart markers, DRI and EOI. */
TEST_F(Tiff2PdfReadSize, PassedThroughJpeg)
{
    const Bytes strip(100, 0);
    const Bytes tables = {0xff, 0xd8, 0xff, 0xdb, 0x00, 0x03, 0x01, 0xff, 0xd9};
    const auto tags = [&](TIFF *tif)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLES,
                               static_cast<uint32_t>(tables.size()),
                               tables.data()),
                  1);
    };
    Image image{8, 16, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_JPEG};
    image.rowsPerStrip = 8;
    const uint64_t used = tables.size() - 4;
    for (const bool colour : {false, true})
    {
        renew();
        Image i = image;
        if (colour)
        {
            i.spp = 3;
            i.photometric = PHOTOMETRIC_RGB;
        }
        closeInput();
        makePage(i, tags, {strip, strip});
        t2p_->pdf_transcode = T2P_TRANSCODE_RAW;
        t2p_->pdf_compression = T2P_COMPRESS_JPEG;
        t2p_->tiff_compression = COMPRESSION_JPEG;
        t2p_->tiff_photometric = i.photometric;
        t2p_read_tiff_size(t2p_, in_);
        EXPECT_EQ(static_cast<uint64_t>(t2p_->tiff_datasize),
                  2u + used + (colour ? 16u : 0u) + 2 * (100 - 4) + 2 + 6 + 2);
    }
}
#endif

class Tiff2PdfReadTileSize : public Tiff2PdfConvert
{
  protected:
    /* A 24 by 20 image of 16 by 16 tiles. */
    void tiles(uint16_t compression = COMPRESSION_NONE, uint16_t spp = 1,
               uint16_t planar = PLANARCONFIG_CONTIG)
    {
        Image image;
        image.width = 24;
        image.length = 20;
        image.spp = spp;
        image.photometric = spp == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB;
        image.compression = compression;
        image.planar = planar;
        image.tileWidth = 16;
        image.tileLength = 16;
        closeInput();
        renew();
        if (compression == COMPRESSION_NONE)
        {
            makePage(image);
        }
        else
        {
            makePage(
                image, noTags,
                std::vector<Bytes>(
                    (planar == PLANARCONFIG_SEPARATE ? size_t{spp} : 1u) * 4,
                    Bytes(10, 0)));
        }
        t2p_read_tiff_init(t2p_, in_);
        t2p_->pdf_page = 0;
        t2p_read_tiff_data(t2p_, in_);
        ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
    }

    tsize_t sizeOf(ttile_t tile)
    {
        t2p_read_tiff_size_tile(t2p_, in_, tile);
        return t2p_->tiff_datasize;
    }
};

TEST_F(Tiff2PdfReadTileSize, DecodedTiles)
{
    tiles();
    EXPECT_EQ(sizeOf(0), 256);
    EXPECT_EQ(sizeOf(3), 256);
    tiles(COMPRESSION_NONE, 3);
    EXPECT_EQ(sizeOf(0), 768);
    tiles(COMPRESSION_NONE, 3, PLANARCONFIG_SEPARATE);
    EXPECT_EQ(sizeOf(0), 768);
}

#ifdef ZIP_SUPPORT
/* Interior tiles passed through are their byte count; edge tiles are
 * decoded, so are the size of a whole tile. */
TEST_F(Tiff2PdfReadTileSize, PassedThroughTiles)
{
    tiles(COMPRESSION_ADOBE_DEFLATE);
    EXPECT_EQ(sizeOf(0), 10);
    EXPECT_EQ(sizeOf(1), 256);
    EXPECT_EQ(sizeOf(2), 256);
    EXPECT_EQ(sizeOf(3), 256);
}
#endif

#ifdef JPEG_SUPPORT
/* A JPEG tile passed through: the tile and the tables, edge or not. */
TEST_F(Tiff2PdfReadTileSize, PassedThroughJpegTiles)
{
    tiles(COMPRESSION_JPEG);
    EXPECT_EQ(sizeOf(0), 10);
    EXPECT_EQ(sizeOf(3), 10);
}
#endif

} // namespace
