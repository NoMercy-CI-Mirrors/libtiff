/*
 * In-process tests of directory.c of tiffcp: tiffcp_tiffcp(), which copies
 * one directory between two handles, what it leaves in the tool's
 * variables, tiffcp_cpWriteDirectory() and tiffcp_AbandonOutput().  See
 * test_tool_tiffcp_internals.cpp.
 */

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::contains;
using tcptest::Layout;
using tcptest::makePixels;
using tcptest::MemoryTiff;
using tcptest::noTags;
using tcptest::Pixels;
using tcptest::RawTiff;
using tcptest::ScratchFile;
using tcptest::strips;
using tcptest::TiffcpState;
using tcptest::tiles;

namespace
{

class TiffcpInternalsDirectory : public TiffcpState
{
  protected:
    void SetUp() override
    {
        TiffcpState::SetUp();
        startInput();
    }

    void TearDown() override
    {
        closeAll();
        TiffcpState::TearDown();
    }

    /* What main() sets before each input with no options given. */
    static void startInput()
    {
        tiffcp_config = UINT16_MAX;
        tiffcp_compression = tiffcp_defcompression;
        tiffcp_predictor = tiffcp_defpredictor;
        tiffcp_preset = tiffcp_defpreset;
        tiffcp_fillorder = 0;
        tiffcp_rowsperstrip = 0;
        tiffcp_tilewidth = UINT32_MAX;
        tiffcp_tilelength = UINT32_MAX;
        tiffcp_g3opts = tiffcp_defg3opts;
    }

    void closeAll()
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
            in_ = nullptr;
        }
        if (out_ != nullptr)
        {
            TIFFClose(out_);
            out_ = nullptr;
        }
    }

    void openOutput()
    {
        out_ = outFile_.open("w");
        ASSERT_NE(out_, nullptr);
    }

    void openInput()
    {
        in_ = inFile_.open("r");
        ASSERT_NE(in_, nullptr);
    }

    /* An input of @p p, and an empty output. */
    template <typename Tags>
    void open(const Pixels &p, const Layout &layout, const Tags &tags)
    {
        closeAll();
        tcptest::makeFile(inFile_, p, layout, tags);
        openInput();
        openOutput();
    }

    void open(const Pixels &p, const Layout &layout = strips())
    {
        open(p, layout, noTags);
    }

    /* Finish the output, and open it for reading. */
    TIFF *reopenOutput()
    {
        TIFFClose(out_);
        out_ = outFile_.open("r");
        return out_;
    }

    MemoryTiff inFile_;
    MemoryTiff outFile_;
    TIFF *in_ = nullptr;
    TIFF *out_ = nullptr;
};

uint16_t tag16(TIFF *tif, uint32_t tag)
{
    uint16_t value = 0xffff;
    (void)TIFFGetField(tif, tag, &value);
    return value;
}

uint32_t tag32(TIFF *tif, uint32_t tag)
{
    uint32_t value = 0;
    (void)TIFFGetField(tif, tag, &value);
    return value;
}

TEST_F(TiffcpInternalsDirectory, WithoutOptionsTheLayoutOfTheInputIsKept)
{
    const Pixels source = makePixels(37, 19, 8, 3);
    ASSERT_NO_FATAL_FAILURE(open(source, strips(PLANARCONFIG_SEPARATE, 4)));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    /* What the copy left in the variables. */
    EXPECT_EQ(tiffcp_outtiled, 0);
    EXPECT_EQ(tiffcp_rowsperstrip, 4u);
    EXPECT_EQ(tiffcp_config, PLANARCONFIG_SEPARATE);
    EXPECT_EQ(tiffcp_compression, COMPRESSION_NONE);
    EXPECT_EQ(tiffcp_predictor, UINT16_MAX);
    ASSERT_EQ(tiffcp_cpWriteDirectory(in_, out_), 1);
    TIFF *got = reopenOutput();
    ASSERT_NE(got, nullptr);
    EXPECT_EQ(tag16(got, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    Pixels pixels;
    tcptest::readPixels(got, pixels);
    EXPECT_TRUE(pixels == source);
}

TEST_F(TiffcpInternalsDirectory, TiledInputGivesTheSameTiles)
{
    const Pixels source = makePixels(37, 19, 8, 1);
    ASSERT_NO_FATAL_FAILURE(open(source, tiles(PLANARCONFIG_CONTIG, 32, 16)));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tiffcp_outtiled, 1);
    EXPECT_EQ(tiffcp_tilewidth, 32u);
    EXPECT_EQ(tiffcp_tilelength, 16u);
    EXPECT_EQ(tag32(out_, TIFFTAG_TILEWIDTH), 32u);
    EXPECT_EQ(tag32(out_, TIFFTAG_TILELENGTH), 16u);
}

/* TODO(maintainer): cite the issue number once filed.  Without -s or -t the
 * first input decides between strips and tiles for all the later ones:
 * main() does not reset the choice. */
TEST_F(TiffcpInternalsDirectory, TheFirstInputDecidesStripsOrTiles)
{
    ASSERT_NO_FATAL_FAILURE(
        open(makePixels(32, 16, 8, 1), tiles(PLANARCONFIG_CONTIG, 16, 16)));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    ASSERT_EQ(tiffcp_cpWriteDirectory(in_, out_), 1);
    TIFFClose(in_);
    tcptest::makeFile(inFile_, makePixels(32, 16, 8, 1), strips());
    openInput();
    startInput();
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(TIFFIsTiled(out_), 1);
}

TEST_F(TiffcpInternalsDirectory, RowsPerStrip)
{
    const Pixels source = makePixels(8, 12, 8, 1);
    struct
    {
        uint32_t given;
        uint32_t input;
        uint32_t expected;
    } const cases[] = {
        {0, 5, 5},           /* the input's */
        {0, 100, 12},        /* but no more than the length */
        {3, 5, 3},           /* -r */
        {100, 5, 100},       /* -r is not limited */
        {UINT32_MAX, 5, 12}, /* -r -1: the whole image */
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.given) + " " + std::to_string(c.input));
        ASSERT_NO_FATAL_FAILURE(
            open(source, strips(PLANARCONFIG_CONTIG, c.input)));
        startInput();
        tiffcp_outtiled = -1;
        tiffcp_rowsperstrip = c.given;
        ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
        EXPECT_EQ(tiffcp_rowsperstrip, c.expected);
    }
}

/* One strip for the whole image, given as "infinite" rows, stays so.  A
 * compressed input is used, as the library splits an uncompressed one. */
TEST_F(TiffcpInternalsDirectory, InfiniteRowsPerStripStays)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW support is not configured";
    }
    Layout layout = strips(PLANARCONFIG_CONTIG, UINT32_MAX);
    layout.compression = COMPRESSION_LZW;
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 12, 8, 1), layout));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tiffcp_rowsperstrip, UINT32_MAX);
}

/* A tiled input has no rows per strip: the library's default is used. */
TEST_F(TiffcpInternalsDirectory, RowsPerStripFromTiles)
{
    ASSERT_NO_FATAL_FAILURE(open(makePixels(32, 16, 8, 1), tiles()));
    tiffcp_outtiled = 0;
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tiffcp_rowsperstrip, 16u);
}

/* -t without sizes, and a striped input: the library's default tiles. */
TEST_F(TiffcpInternalsDirectory, DefaultTileSize)
{
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 1)));
    tiffcp_outtiled = 1;
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tiffcp_tilewidth, 256u);
    EXPECT_EQ(tiffcp_tilelength, 256u);
}

TEST_F(TiffcpInternalsDirectory, AnUnknownOutputCompression)
{
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 1)));
    tiffcp_compression = 12345;
    EXPECT_EQ(tiffcp_tiffcp(in_, out_), 0);
    EXPECT_TRUE(tcptest::anyContains(errors(),
                                     "Compression scheme 12345 is not "
                                     "supported"));
}

TEST_F(TiffcpInternalsDirectory, AnUnknownInputCompression)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t data[4] = {1, 2, 3, 4};
    const uint32_t at = static_cast<uint32_t>(raw.addData(data, 4));
    raw.addIfd({raw.entryShort(TIFFTAG_IMAGEWIDTH, {2}),
                raw.entryShort(TIFFTAG_IMAGELENGTH, {2}),
                raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
                raw.entryShort(TIFFTAG_COMPRESSION, {12345}),
                raw.entryShort(TIFFTAG_PHOTOMETRIC, {1}),
                raw.entryLong(TIFFTAG_STRIPOFFSETS, {at}),
                raw.entryShort(TIFFTAG_ROWSPERSTRIP, {2}),
                raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {4})});
    inFile_.data() = raw.bytes();
    openInput();
    openOutput();
    tiffcp_compression = COMPRESSION_NONE;
    EXPECT_EQ(tiffcp_tiffcp(in_, out_), 0);
    EXPECT_TRUE(tcptest::anyContains(errors(),
                                     "Compression scheme 12345 is not "
                                     "supported"))
        << (errors().empty() ? std::string() : errors().back());
}

/* A scheme which the library knows and this build leaves out. */
TEST_F(TiffcpInternalsDirectory, AnOutputCompressionLeftOutOfTheBuild)
{
    uint16_t scheme = 0;
    const char *name = nullptr;
    for (const uint16_t candidate :
         {COMPRESSION_OJPEG, COMPRESSION_JBIG, COMPRESSION_LERC,
          COMPRESSION_LZMA, COMPRESSION_ZSTD, COMPRESSION_WEBP,
          COMPRESSION_JP2000, COMPRESSION_JXL_DNG_1_7})
    {
        const TIFFCodec *codec = TIFFFindCODEC(candidate);
        if (codec != nullptr && !TIFFIsCODECConfigured(candidate))
        {
            scheme = candidate;
            name = codec->name;
            break;
        }
    }
    if (name == nullptr)
    {
        GTEST_SKIP() << "every codec tried is configured";
    }
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 1)));
    tiffcp_compression = scheme;
    EXPECT_EQ(tiffcp_tiffcp(in_, out_), 0);
    EXPECT_TRUE(tcptest::anyContains(
        errors(),
        std::string(name) + " compression support is not configured"));
}

/* -------------------------------------------------------------------- */
/* YCbCr and the photometric interpretation of the output                */

/* The tags of a YCbCr image with the given subsampling. */
struct Ycbcr
{
    uint16_t subsampling;

    void operator()(TIFF *tif) const
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, subsampling,
                               subsampling),
                  1);
    }
};

TEST_F(TiffcpInternalsDirectory, SubsampledYCbCrIsRefused)
{
    /* Only the tags are read before the refusal. */
    closeAll();
    TIFF *tif = inFile_.open("w");
    ASSERT_NE(tif, nullptr);
    tcptest::setTags(tif, makePixels(8, 8, 8, 3), strips());
    Ycbcr{2}(tif);
    std::vector<uint8_t> data(static_cast<size_t>(TIFFStripSize(tif)), 128);
    ASSERT_GT(TIFFWriteEncodedStrip(tif, 0, data.data(),
                                    static_cast<tmsize_t>(data.size())),
              0);
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
    TIFFClose(tif);
    openInput();
    openOutput();
    testing::internal::CaptureStderr();
    const int result = tiffcp_tiffcp(in_, out_);
    EXPECT_EQ(testing::internal::GetCapturedStderr(),
              "tiffcp: " + std::string(TIFFFileName(in_)) +
                  ": Can't copy/convert subsampled image.\n");
    EXPECT_EQ(result, 0);
}

TEST_F(TiffcpInternalsDirectory, UnsubsampledYCbCrStaysYCbCr)
{
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 3), strips(), Ycbcr{1}));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tag16(out_, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
}

TEST_F(TiffcpInternalsDirectory, YCbCrSamplesCannotBecomeRgbJpeg)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 3), strips(), Ycbcr{1}));
    tiffcp_compression = COMPRESSION_JPEG;
    tiffcp_jpeg_photometric = PHOTOMETRIC_RGB;
    testing::internal::CaptureStderr();
    const int result = tiffcp_tiffcp(in_, out_);
    EXPECT_TRUE(contains(testing::internal::GetCapturedStderr(),
                         "Can't convert YCbCr image to RGB for JPEG output."));
    EXPECT_EQ(result, 0);
}

TEST_F(TiffcpInternalsDirectory, JpegOutputSettings)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open(makePixels(16, 16, 8, 3)));
    tiffcp_compression = COMPRESSION_JPEG;
    tiffcp_quality = 33;
    tiffcp_rowsperstrip = 16;
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tag16(out_, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    int quality = 0;
    int mode = 0;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_JPEGQUALITY, &quality), 1);
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_JPEGCOLORMODE, &mode), 1);
    EXPECT_EQ(quality, 33);
    EXPECT_EQ(mode, JPEGCOLORMODE_RGB);
}

TEST_F(TiffcpInternalsDirectory, SgiLogSetsThePhotometric)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_SGILOG))
    {
        GTEST_SKIP() << "SGILOG support is not configured";
    }
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        SCOPED_TRACE(spp);
        ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 16, spp)));
        startInput();
        tiffcp_outtiled = -1;
        tiffcp_compression = COMPRESSION_SGILOG;
        /* Whether the samples can then be encoded does not matter here. */
        (void)tiffcp_tiffcp(in_, out_);
        EXPECT_EQ(tag16(out_, TIFFTAG_PHOTOMETRIC),
                  spp == 1 ? PHOTOMETRIC_LOGL : PHOTOMETRIC_LOGLUV);
    }
}

/* -------------------------------------------------------------------- */
/* Page numbers                                                          */

TEST_F(TiffcpInternalsDirectory, PageNumbers)
{
    struct
    {
        int pageInSeq;
        int pageNum;
        bool present;  /* whether the input has PageNumber */
        int expected0; /* -1: none written */
        int expected1;
        int pageNumAfter;
    } const cases[] = {
        /* One input: its numbers are copied. */
        {0, -1, true, 4, 9, -1},
        {0, -1, false, -1, -1, -1},
        {1, -1, true, 4, 9, -1},
        {1, -1, false, -1, -1, -1},
        /* Several inputs: pages with numbers are renumbered... */
        {0, 2, true, 2, 0, 3},
        {0, 2, false, -1, -1, 2},
        /* ...and with -x, every page. */
        {1, 2, true, 2, 0, 3},
        {1, 2, false, 2, 0, 3},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.pageInSeq) + " " +
                     std::to_string(c.pageNum) + " " +
                     std::to_string(c.present));
        const bool present = c.present;
        ASSERT_NO_FATAL_FAILURE(open(
            makePixels(8, 6, 8, 1), strips(),
            [present](TIFF *tif)
            {
                if (present)
                {
                    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PAGENUMBER, 4, 9), 1);
                }
            }));
        startInput();
        tiffcp_pageInSeq = c.pageInSeq;
        tiffcp_pageNum = c.pageNum;
        ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
        uint16_t a = 0;
        uint16_t b = 0;
        const bool written =
            TIFFGetField(out_, TIFFTAG_PAGENUMBER, &a, &b) == 1;
        EXPECT_EQ(written, c.expected0 >= 0);
        if (written)
        {
            EXPECT_EQ(a, c.expected0);
            EXPECT_EQ(b, c.expected1);
        }
        EXPECT_EQ(tiffcp_pageNum, c.pageNumAfter);
    }
}

/* -------------------------------------------------------------------- */
/* Codec settings                                                        */

TEST_F(TiffcpInternalsDirectory, DeflateLzmaAndZstdSettings)
{
    const struct
    {
        uint16_t compression;
        uint32_t levelTag;
    } cases[] = {
        {COMPRESSION_ADOBE_DEFLATE, TIFFTAG_ZIPQUALITY},
        {COMPRESSION_DEFLATE, TIFFTAG_ZIPQUALITY},
        {COMPRESSION_LZMA, TIFFTAG_LZMAPRESET},
        {COMPRESSION_ZSTD, TIFFTAG_ZSTD_LEVEL},
    };
    int ran = 0;
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.compression);
        if (!TIFFIsCODECConfigured(c.compression))
        {
            continue;
        }
        ran++;
        ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 1)));
        startInput();
        tiffcp_compression = c.compression;
        tiffcp_predictor = PREDICTOR_HORIZONTAL;
        tiffcp_preset = 3;
        ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
        int level = 0;
        ASSERT_EQ(TIFFGetField(out_, c.levelTag, &level), 1);
        EXPECT_EQ(level, 3);
        EXPECT_EQ(tag16(out_, TIFFTAG_PREDICTOR), PREDICTOR_HORIZONTAL);
    }
    if (ran == 0)
    {
        GTEST_SKIP() << "no Deflate, LZMA or ZSTD support is configured";
    }
}

/* The predictor of a compressed input is kept, and left in the variable. */
TEST_F(TiffcpInternalsDirectory, ThePredictorOfTheInputIsKept)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW support is not configured";
    }
    Layout layout = strips();
    layout.compression = COMPRESSION_LZW;
    ASSERT_NO_FATAL_FAILURE(open(
        makePixels(8, 6, 8, 1), layout,
        [](TIFF *tif)
        {
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL), 1);
        }));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tiffcp_compression, COMPRESSION_LZW);
    EXPECT_EQ(tiffcp_predictor, PREDICTOR_HORIZONTAL);
}

/* A setting which the codec refuses ends the copy before any data. */
TEST_F(TiffcpInternalsDirectory, SettingsWhichTheCodecRefuses)
{
    const struct
    {
        const char *name;
        uint16_t compression;
        void (*set)();
        const char *message; /* the codec's, naming the setting */
    } cases[] = {
        {"deflate subcodec", COMPRESSION_ADOBE_DEFLATE,
         [] { tiffcp_subcodec = 99; }, "Invalid DeflateCodec value"},
        {"lerc version", COMPRESSION_LERC, [] { tiffcp_lerc_version = 99; },
         "Invalid value for LercVersion: 99"},
        {"lerc subcodec", COMPRESSION_LERC, [] { tiffcp_subcodec = 99; },
         "Invalid value for LercAdditionalCompression: 99"},
        {"lerc deflate level", COMPRESSION_LERC,
         []
         {
             tiffcp_subcodec = LERC_ADD_COMPRESSION_DEFLATE;
             tiffcp_preset = 99;
         },
         "Invalid ZipQuality value"},
        {"jpeg2000 psnr", COMPRESSION_JP2000,
         [] { tiffcp_jpeg2000_psnr = 1e9; }, "JPEG2000_PSNR must be"},
        {"jpeg2000 ratio", COMPRESSION_JP2000,
         [] { tiffcp_jpeg2000_ratio = 0.5; }, "JPEG2000_RATIO must be"},
        {"jxl effort", COMPRESSION_JXL_DNG_1_7, [] { tiffcp_jxl_effort = 99; },
         "Invalid value for Effort: 99"},
        {"jxl distance", COMPRESSION_JXL_DNG_1_7,
         [] { tiffcp_jxl_distance = 99; }, "Invalid value for Distance: 99"},
        {"jxl alpha distance", COMPRESSION_JXL_DNG_1_7,
         [] { tiffcp_jxl_alpha_distance = 99; },
         "Invalid value for AlphaDistance: 99"},
    };
    int ran = 0;
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.name);
        if (!TIFFIsCODECConfigured(c.compression))
        {
            continue;
        }
        ran++;
        ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 8, 8, 1)));
        tcptest::resetState();
        startInput();
        tiffcp_compression = c.compression;
        c.set();
        errors().clear();
        EXPECT_EQ(tiffcp_tiffcp(in_, out_), 0);
        EXPECT_TRUE(tcptest::anyContains(errors(), c.message))
            << (errors().empty() ? std::string() : errors().back());
    }
    if (ran == 0)
    {
        GTEST_SKIP() << "none of these codecs is configured";
    }
}

/* Accepted settings reach the codec. */
TEST_F(TiffcpInternalsDirectory, LercSettings)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LERC))
    {
        GTEST_SKIP() << "LERC support is not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 8, 8, 1)));
    tiffcp_compression = COMPRESSION_LERC;
    tiffcp_max_z_error = 2.0;
    tiffcp_lerc_version = LERC_VERSION_2_4;
    tiffcp_subcodec = LERC_ADD_COMPRESSION_DEFLATE;
    tiffcp_preset = 7;
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    double error = 0;
    int level = 0;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_LERC_MAXZERROR, &error), 1);
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_ZIPQUALITY, &level), 1);
    EXPECT_EQ(error, 2.0);
    EXPECT_EQ(level, 7);
}

/* -------------------------------------------------------------------- */
/* tiffcp_cpWriteDirectory()                                             */

/* EXIF directory content. */
void usefulExif(TIFF *tif)
{
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_EXPOSURETIME, 0.25), 1);
}

void makerNoteOnly(TIFF *tif)
{
    const uint8_t note[4] = {1, 2, 3, 4};
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_MAKERNOTE, 4, note), 1);
}

class TiffcpInternalsWriteDirectory : public TiffcpInternalsDirectory
{
  protected:
    /* Copy the image, ready for the directory to be written. */
    template <typename Exif> void prepare(const Exif &exif)
    {
        closeAll();
        tcptest::makeExifFile(inFile_, exif);
        openInput();
        openOutput();
        startInput();
        tiffcp_outtiled = -1;
        ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
        errors().clear();
        warnings().clear();
    }

    bool outputHasExif()
    {
        TIFF *got = reopenOutput();
        uint64_t offset = 0;
        return got != nullptr &&
               TIFFGetField(got, TIFFTAG_EXIFIFD, &offset) == 1 && offset != 0;
    }
};

TEST_F(TiffcpInternalsWriteDirectory, WithoutExif)
{
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 1)));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    EXPECT_EQ(tiffcp_cpWriteDirectory(in_, out_), 1);
    EXPECT_FALSE(outputHasExif());
}

TEST_F(TiffcpInternalsWriteDirectory, TheExifDirectoryIsCopied)
{
    ASSERT_NO_FATAL_FAILURE(prepare(usefulExif));
    const uint64_t before = TIFFCurrentDirOffset(in_);
    ASSERT_EQ(tiffcp_cpWriteDirectory(in_, out_), 1);
    /* The input is back where it was. */
    EXPECT_EQ(TIFFCurrentDirOffset(in_), before);
    EXPECT_EQ(tag32(in_, TIFFTAG_IMAGEWIDTH), 8u);
    ASSERT_TRUE(outputHasExif());
    ASSERT_NO_FATAL_FAILURE(tcptest::readExif(out_));
    float exposure = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_EXPOSURETIME, &exposure), 1);
    EXPECT_EQ(exposure, 0.25F);
}

TEST_F(TiffcpInternalsWriteDirectory, AnExifDirectoryWithNothingToCopy)
{
    ASSERT_NO_FATAL_FAILURE(prepare(makerNoteOnly));
    ASSERT_EQ(tiffcp_cpWriteDirectory(in_, out_), 1);
    ASSERT_EQ(warnings().size(), 2u);
    EXPECT_TRUE(contains(warnings()[0], "Not copying EXIF tag MakerNote"));
    EXPECT_TRUE(contains(warnings()[1], "it has no copyable tags"));
    EXPECT_FALSE(outputHasExif());
}

TEST_F(TiffcpInternalsWriteDirectory, AnUnreadableExifDirectory)
{
    ASSERT_NO_FATAL_FAILURE(
        open(makePixels(8, 6, 8, 1), strips(),
             [](TIFF *tif)
             {
                 ASSERT_EQ(
                     TIFFSetField(tif, TIFFTAG_EXIFIFD, uint64_t{0x100000}), 1);
             }));
    ASSERT_EQ(tiffcp_tiffcp(in_, out_), 1);
    warnings().clear();
    ASSERT_EQ(tiffcp_cpWriteDirectory(in_, out_), 1);
    EXPECT_TRUE(tcptest::anyContains(
        warnings(), "Ignoring unreadable EXIF directory at offset 1048576"));
    EXPECT_FALSE(outputHasExif());
}

/* Fail each read, seek or write of the directory's copy in turn, and
 * collect what was reported.  Where a fault is not noticed the copy
 * succeeds. */
TEST_F(TiffcpInternalsWriteDirectory, InputAndOutputFailures)
{
    enum class Fault
    {
        read,
        seek,
        write
    };
    std::set<std::string> reported;
    for (const Fault fault : {Fault::read, Fault::seek, Fault::write})
    {
        for (const bool useful : {true, false})
        {
            for (uint64_t n = 0; n < 40; n++)
            {
                SCOPED_TRACE(std::to_string(static_cast<int>(fault)) + " " +
                             std::to_string(useful) + " " + std::to_string(n));
                ASSERT_NO_FATAL_FAILURE(
                    prepare(useful ? usefulExif : makerNoteOnly));
                switch (fault)
                {
                    case Fault::read:
                        inFile_.failReadsAfter(n);
                        break;
                    case Fault::seek:
                        inFile_.failSeeksAfter(n);
                        break;
                    case Fault::write:
                        outFile_.failWritesAfter(n);
                        break;
                }
                const int result = tiffcp_cpWriteDirectory(in_, out_);
                inFile_.resetFaults();
                outFile_.resetFaults();
                if (!result)
                {
                    EXPECT_FALSE(errors().empty());
                    for (const std::string &message : errors())
                    {
                        for (const char *ours :
                             {"Failed to restore input directory",
                              "Failed to write EXIF directory",
                              "Failed to rewrite output directory"})
                        {
                            if (contains(message, ours))
                            {
                                reported.insert(ours);
                            }
                        }
                    }
                }
            }
        }
    }
    EXPECT_EQ(reported,
              (std::set<std::string>{"Failed to restore input directory",
                                     "Failed to write EXIF directory",
                                     "Failed to rewrite output directory"}));
}

/* -------------------------------------------------------------------- */
/* tiffcp_AbandonOutput()                                                */

using TiffcpInternalsAbandon = TiffcpState;

TEST_F(TiffcpInternalsAbandon, RemovesOnlyARemovableOutput)
{
    for (const int removable : {0, 1})
    {
        SCOPED_TRACE(removable);
        ScratchFile file;
        TIFF *out = TIFFOpen(file.path().c_str(), "w");
        ASSERT_NE(out, nullptr);
        tiffcp_AbandonOutput(out, file.path().c_str(), removable);
        EXPECT_EQ(file.exists(), removable == 0);
    }
}

} // namespace
