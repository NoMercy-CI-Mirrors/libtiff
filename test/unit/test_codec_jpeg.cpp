/*
 * Black-box tests of the JPEG codec (tif_jpeg.c, new-style
 * COMPRESSION_JPEG per TIFF Technical Note #2) through the public API.
 * Old-style JPEG (COMPRESSION_OJPEG) is out of scope.
 *
 * JPEG is lossy and the compressed bytes depend on the JPEG library
 * underneath (IJG libjpeg, libjpeg-turbo, mozjpeg, 8- or 12-bit), so
 * unlike the other codec suites these tests never pin encoded bytes,
 * exact compressed sizes, or the wording of diagnostics the JPEG
 * library itself produces (reported under the "JPEGLib" module).  They
 * pin what libtiff owns: pseudo-tag handling, size reporting, which
 * operations succeed or fail, and libtiff's own diagnostics.  Decoded
 * pixels are compared against the input on smooth images with
 * deliberately generous tolerances, so that a different JPEG
 * implementation still passes.
 *
 * Decoder robustness is tested with hand-assembled files (RawTiff)
 * whose JPEG streams disagree with the TIFF directory.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio> // jpeglib.h uses FILE and size_t
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include <memory>

#ifdef TIFFTEST_HAVE_LIBJPEG
/* Only for the limit on libjpeg's allocations; see libjpegMaxAllocChunk(). */
extern "C"
{
#include "jpeglib.h"
}
#endif

using tifftest::ErrorCapture;
using tifftest::isDiag;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

namespace
{

/* Maximum per-sample error accepted for a greyscale round trip of a
 * smooth ramp at default quality.  Observed error is 1-2 grey levels
 * with libjpeg-turbo; the margin absorbs other DCT implementations. */
constexpr int kGreyTolerance = 6;

/* Maximum per-sample error for an RGB round trip through libtiff's
 * RGB<->YCbCr conversion (no subsampling).  Colour conversion rounding
 * adds to the DCT error. */
constexpr int kRgbTolerance = 12;

/* Maximum per-sample error for a 2x2 chroma-subsampled round trip of
 * an image whose chroma varies slowly. */
constexpr int kSubsampledTolerance = 16;

// Every test skips when the codec is not compiled in.
class Jpeg : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
        {
            GTEST_SKIP() << "JPEG codec not configured";
        }
    }
};

// Set the fields of a width x length 8-bit greyscale JPEG image.
void setGreyFields(TIFF *tif, uint32_t width, uint32_t length,
                   uint32_t rowsPerStrip)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
}

// A smooth greyscale ramp which compresses gently.
std::vector<uint8_t> greyRamp(uint32_t width, uint32_t length)
{
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * length);
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            pixels[y * width + x] = static_cast<uint8_t>(x * 4 + y * 2);
        }
    }
    return pixels;
}

// A smooth RGB gradient: slow luminance and chroma variation.
std::vector<uint8_t> rgbRamp(uint32_t width, uint32_t length)
{
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * length * 3);
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            uint8_t *px = &pixels[(static_cast<size_t>(y) * width + x) * 3];
            px[0] = static_cast<uint8_t>(40 + x * 3);
            px[1] = static_cast<uint8_t>(60 + y * 3);
            px[2] = 110;
        }
    }
    return pixels;
}

int maxAbsDiff(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
    EXPECT_EQ(a.size(), b.size());
    int worst = 0;
    const size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; i++)
    {
        const int d = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
        if (d > worst)
        {
            worst = d;
        }
    }
    return worst;
}

// Write `pixels` as a greyscale JPEG file via the scanline interface.
void writeGreyJpeg(MemoryTiff &mem, const char *mode, uint32_t width,
                   uint32_t length, uint32_t rowsPerStrip,
                   const std::vector<uint8_t> &pixels, int quality = -1,
                   int tablesMode = -1)
{
    TIFF *tif = mem.open(mode);
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, width, length, rowsPerStrip);
    if (quality >= 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGQUALITY, quality), 1);
    }
    if (tablesMode >= 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, tablesMode), 1);
    }
    for (uint32_t y = 0; y < length; y++)
    {
        std::vector<uint8_t> row(&pixels[static_cast<size_t>(y) * width],
                                 &pixels[static_cast<size_t>(y) * width] +
                                     width);
        ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1) << y;
    }
    TIFFClose(tif);
}

// Read a greyscale file back through the scanline interface, expecting
// no diagnostics.
std::vector<uint8_t> readGreyScanlines(MemoryTiff &mem, uint32_t width,
                                       uint32_t length)
{
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    std::vector<uint8_t> out(static_cast<size_t>(width) * length);
    for (uint32_t y = 0; y < length; y++)
    {
        EXPECT_EQ(
            TIFFReadScanline(tif, &out[static_cast<size_t>(y) * width], y, 0),
            1)
            << y;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(tif);
    return out;
}

// The raw (compressed) bytes of strip 0.
std::vector<uint8_t> rawStrip0(MemoryTiff &mem)
{
    TIFF *tif = mem.open("r");
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    const tmsize_t rawSize = TIFFRawStripSize(tif, 0);
    EXPECT_GT(rawSize, 0);
    std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
    EXPECT_EQ(TIFFReadRawStrip(tif, 0, raw.data(), rawSize), rawSize);
    TIFFClose(tif);
    return raw;
}

/*
 * Build a one-IFD single-strip JPEG file around a hand-assembled strip.
 * `byteCount` may disagree with strip.size() deliberately, and
 * `jpegTables`, when non-null, is written as a JPEGTables entry.
 * RowsPerStrip is `rowsPerStrip`, or the image length if that is zero;
 * with `writeRowsPerStrip` false the entry is left out.
 */
void buildJpegFile(MemoryTiff &mem, const std::vector<uint8_t> &strip,
                   uint32_t width, uint32_t length, uint16_t samplesPerPixel,
                   uint16_t photometric, uint32_t byteCount,
                   const std::vector<uint8_t> *jpegTables = nullptr,
                   const std::vector<uint16_t> &ycbcrSubsampling = {},
                   uint16_t bitsPerSample = 8, uint32_t rowsPerStrip = 0,
                   bool writeRowsPerStrip = true)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(strip.data(), strip.size());
    std::vector<RawTiff::Entry> entries = {
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {width}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {length}),
        samplesPerPixel == 3
            ? raw.entryShort(TIFFTAG_BITSPERSAMPLE,
                             {bitsPerSample, bitsPerSample, bitsPerSample})
            : raw.entryShort(TIFFTAG_BITSPERSAMPLE, {bitsPerSample}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_JPEG}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {photometric}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {samplesPerPixel}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {byteCount}),
    };
    if (writeRowsPerStrip)
    {
        entries.push_back(raw.entryLong(
            TIFFTAG_ROWSPERSTRIP, {rowsPerStrip != 0 ? rowsPerStrip : length}));
    }
    if (jpegTables != nullptr)
    {
        entries.push_back(RawTiff::entryRaw(TIFFTAG_JPEGTABLES,
                                            7 /* UNDEFINED */,
                                            jpegTables->size(), *jpegTables));
    }
    if (!ycbcrSubsampling.empty())
    {
        entries.push_back(
            raw.entryShort(TIFFTAG_YCBCRSUBSAMPLING,
                           {ycbcrSubsampling.at(0), ycbcrSubsampling.at(1)}));
    }
    raw.addIfd(std::move(entries));
    mem.data() = raw.bytes();
}

} // namespace

TEST_F(Jpeg, CodecIsRegisteredWithPinnedMaxRatio)
{
    const TIFFCodec *codec = TIFFFindCODEC(COMPRESSION_JPEG);
    ASSERT_NE(codec, nullptr);
    EXPECT_STREQ(codec->name, "JPEG");

    MemoryTiff mem;
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, 16, 16, 16);
    /* The anti-decompression-bomb heuristic for 8-bit JPEG. */
    EXPECT_EQ(TIFFGetMaxCompressionRatio(tif), 256u);
    TIFFClose(tif);
}

TEST_F(Jpeg, PseudoTagDefaultsArePinned)
{
    MemoryTiff mem;
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, 16, 16, 16);

    int value = -1;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGQUALITY, &value), 1);
    EXPECT_EQ(value, 75); /* the IJG default */
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGCOLORMODE, &value), 1);
    EXPECT_EQ(value, JPEGCOLORMODE_RAW);
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLESMODE, &value), 1);
    EXPECT_EQ(value, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF);

    /* JPEGTables is not reported before anything has been encoded. */
    uint32_t count = 0;
    void *tables = nullptr;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables), 0);
    TIFFClose(tif);
}

TEST_F(Jpeg, QualityIsNotRangeChecked)
{
    /* Surprise: TIFFSetField accepts any quality value; libtiff performs
     * no validation and hands the value to the JPEG library at encode
     * time, which clamps it to its own range.  Out-of-range values are
     * stored and returned verbatim, and encoding still succeeds. */
    const std::vector<uint8_t> pixels = greyRamp(16, 16);
    for (int quality : {150, 0, -3})
    {
        SCOPED_TRACE(quality);
        MemoryTiff mem;
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        setGreyFields(tif, 16, 16, 16);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGQUALITY, quality), 1);
        int stored = -999;
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGQUALITY, &stored), 1);
        EXPECT_EQ(stored, quality);
        for (uint32_t y = 0; y < 16; y++)
        {
            std::vector<uint8_t> row(&pixels[static_cast<size_t>(y) * 16],
                                     &pixels[static_cast<size_t>(y) * 16] + 16);
            ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1) << y;
        }
        TIFFClose(tif);
    }
}

TEST_F(Jpeg, QualityAffectsCompressedSize)
{
    /* No exact sizes (they belong to the JPEG library); only that a
     * higher quality produces a larger strip on textured data. */
    constexpr uint32_t kDim = 32;
    std::vector<uint8_t> pixels(static_cast<size_t>(kDim) * kDim);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = static_cast<uint8_t>((i * 19 + (i / kDim) * 31) % 251);
    }

    MemoryTiff low;
    writeGreyJpeg(low, "wl", kDim, kDim, kDim, pixels, 10);
    MemoryTiff high;
    writeGreyJpeg(high, "wl", kDim, kDim, kDim, pixels, 90);

    const std::vector<uint8_t> lowRaw = rawStrip0(low);
    const std::vector<uint8_t> highRaw = rawStrip0(high);
    ASSERT_FALSE(lowRaw.empty());
    ASSERT_FALSE(highRaw.empty());
    EXPECT_GT(highRaw.size(), lowRaw.size());
}

TEST_F(Jpeg, GreySingleStripRoundTripWithinTolerance)
{
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, pixels);

    /* Read through the encoded-strip interface. */
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    const tmsize_t stripSize = TIFFStripSize(tif);
    ASSERT_EQ(stripSize, static_cast<tmsize_t>(kDim * kDim));
    std::vector<uint8_t> out(static_cast<size_t>(stripSize));
    ASSERT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), stripSize), stripSize);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(tif);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);

    /* And through the scanline interface. */
    const std::vector<uint8_t> rows = readGreyScanlines(mem, kDim, kDim);
    EXPECT_LE(maxAbsDiff(rows, pixels), kGreyTolerance);
}

TEST_F(Jpeg, GreyMultiStripRoundTripWithinTolerance)
{
    /* RowsPerStrip must be a multiple of 8 (the JPEG MCU height) for a
     * multi-strip greyscale image; 24 rows in strips of 8 gives 3. */
    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kLength = 24;
    constexpr uint32_t kRowsPerStrip = 8;
    const std::vector<uint8_t> pixels = greyRamp(kWidth, kLength);
    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kWidth, kLength, kRowsPerStrip, pixels);

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(TIFFNumberOfStrips(tif), 3u);
    std::vector<uint8_t> out(static_cast<size_t>(kWidth) * kLength);
    for (uint32_t y = 0; y < kLength; y++)
    {
        ASSERT_EQ(
            TIFFReadScanline(tif, &out[static_cast<size_t>(y) * kWidth], y, 0),
            1)
            << y;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(tif);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
}

namespace
{

struct Format
{
    const char *name;
    const char *mode;
};

void PrintTo(const Format &format, std::ostream *os) { *os << format.name; }

class JpegFormat : public ::testing::TestWithParam<Format>
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
        {
            GTEST_SKIP() << "JPEG codec not configured";
        }
    }
};

} // namespace

INSTANTIATE_TEST_SUITE_P(Formats, JpegFormat,
                         ::testing::Values(Format{"ClassicLE", "wl"},
                                           Format{"ClassicBE", "wb"},
                                           Format{"BigTiffLE", "w8l"},
                                           Format{"BigTiffBE", "w8b"}),
                         [](const ::testing::TestParamInfo<Format> &info)
                         { return std::string(info.param.name); });

TEST_P(JpegFormat, GreyRoundTrip)
{
    /* JPEG data is byte-oriented, so the container's byte order and
     * BigTIFF layout must not affect an 8-bit round trip. */
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);

    MemoryTiff mem;
    TIFF *w = mem.open(GetParam().mode);
    ASSERT_NE(w, nullptr);
    setGreyFields(w, kDim, kDim, kDim);
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, const_cast<uint8_t *>(pixels.data()),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(pixels.size()));
    TIFFClose(w);

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<uint8_t> out(pixels.size());
    ASSERT_EQ(TIFFReadEncodedStrip(r, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(out.size()));
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
}

TEST_F(Jpeg, RgbRoundTripThroughYcbcrConversion)
{
    /* With PHOTOMETRIC_YCBCR and JPEGCOLORMODE_RGB the application
     * supplies and receives RGB while libtiff and the JPEG library
     * convert; the file itself advertises YCbCr.  Subsampling 1x1
     * keeps the comparison to colour-conversion and DCT error. */
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = rgbRamp(kDim, kDim);

    MemoryTiff mem;
    TIFF *w = mem.open("wl");
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, kDim), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    for (uint32_t y = 0; y < kDim; y++)
    {
        std::vector<uint8_t> row(&pixels[static_cast<size_t>(y) * kDim * 3],
                                 &pixels[static_cast<size_t>(y) * kDim * 3] +
                                     static_cast<size_t>(kDim) * 3);
        ASSERT_EQ(TIFFWriteScanline(w, row.data(), y, 0), 1) << y;
    }
    TIFFClose(w);

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    /* The file advertises YCbCr whatever the writer's colour mode. */
    uint16_t photometric = 0;
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_PHOTOMETRIC, &photometric), 1);
    EXPECT_EQ(photometric, PHOTOMETRIC_YCBCR);
    /* The reader asks for RGB and never sees YCbCr samples. */
    ASSERT_EQ(TIFFSetField(r, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    ASSERT_EQ(TIFFScanlineSize(r), static_cast<tmsize_t>(kDim * 3));
    std::vector<uint8_t> out(static_cast<size_t>(kDim) * kDim * 3);
    for (uint32_t y = 0; y < kDim; y++)
    {
        ASSERT_EQ(
            TIFFReadScanline(r, &out[static_cast<size_t>(y) * kDim * 3], y, 0),
            1)
            << y;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
    EXPECT_LE(maxAbsDiff(out, pixels), kRgbTolerance);
}

TEST_F(Jpeg, SubsampledSizeReportingIsPinned)
{
    /* What the size queries report for 2x2-subsampled YCbCr, in both
     * colour modes.  In raw mode a 2x2 sampling block of 16x16 pixels
     * holds 4 Y + Cb + Cr = 6 samples: a 16-pixel row averages
     * 8 blocks * 6 bytes / 2 rows = 24 bytes.  With JPEGCOLORMODE_RGB
     * the handle reports up-sampled (full RGB) sizes instead. */
    constexpr uint32_t kDim = 16;
    MemoryTiff mem;
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kDim), 1);

    EXPECT_EQ(TIFFScanlineSize(tif), static_cast<tmsize_t>(24));
    /* 48 bytes per two-row sampling row */
    EXPECT_EQ(TIFFVStripSize(tif, kDim), static_cast<tmsize_t>(384));
    EXPECT_EQ(TIFFStripSize(tif), static_cast<tmsize_t>(384));

    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    EXPECT_EQ(TIFFScanlineSize(tif), static_cast<tmsize_t>(kDim * 3));
    EXPECT_EQ(TIFFVStripSize(tif, kDim),
              static_cast<tmsize_t>(kDim * kDim * 3));
    EXPECT_EQ(TIFFStripSize(tif), static_cast<tmsize_t>(kDim * kDim * 3));
    TIFFClose(tif);
}

namespace
{

// Write a 2x2-subsampled YCbCr JPEG file from RGB input data.
void writeSubsampledRgb(MemoryTiff &mem, uint32_t width, uint32_t length,
                        const std::vector<uint8_t> &rgb)
{
    TIFF *tif = mem.open("wl");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, const_cast<uint8_t *>(rgb.data()),
                                    static_cast<tmsize_t>(rgb.size())),
              static_cast<tmsize_t>(rgb.size()));
    TIFFClose(tif);
}

} // namespace

TEST_F(Jpeg, SubsampledRoundTripThroughRGBAImage)
{
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    const std::vector<uint8_t> pixels = rgbRamp(kWidth, kLength);
    MemoryTiff mem;
    writeSubsampledRgb(mem, kWidth, kLength, pixels);

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    uint16_t h = 0, v = 0;
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING, &h, &v), 1);
    EXPECT_EQ(h, 2);
    EXPECT_EQ(v, 2);

    /* TIFFReadRGBAImage enables the RGB colour mode itself; the raster
     * is bottom-up. */
    std::vector<uint32_t> raster(static_cast<size_t>(kWidth) * kLength);
    ASSERT_EQ(TIFFReadRGBAImage(tif, kWidth, kLength, raster.data(), 1), 1);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(tif);

    int worst = 0;
    for (uint32_t y = 0; y < kLength; y++)
    {
        for (uint32_t x = 0; x < kWidth; x++)
        {
            const uint32_t px = raster[(kLength - 1 - y) * kWidth + x];
            const uint8_t *in =
                &pixels[(static_cast<size_t>(y) * kWidth + x) * 3];
            const int dr = std::abs(static_cast<int>(TIFFGetR(px)) - in[0]);
            const int dg = std::abs(static_cast<int>(TIFFGetG(px)) - in[1]);
            const int db = std::abs(static_cast<int>(TIFFGetB(px)) - in[2]);
            worst = std::max({worst, dr, dg, db});
            EXPECT_EQ(TIFFGetA(px), 255u);
        }
    }
    EXPECT_LE(worst, kSubsampledTolerance);
}

TEST_F(Jpeg, ScanlineAccessToSubsampledDataIsRejected)
{
    /* In the default raw colour mode, downsampled YCbCr data has no
     * scanline representation, and TIFFReadScanline fails with
     * libtiff's own diagnostic. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    MemoryTiff mem;
    writeSubsampledRgb(mem, kWidth, kLength, rgbRamp(kWidth, kLength));

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> row(static_cast<size_t>(TIFFScanlineSize(tif)));
    EXPECT_EQ(TIFFReadScanline(tif, row.data(), 0, 0), -1);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "TIFFReadScanline",
                       {"downsampled JPEG", "JPEGCOLORMODE_RGB"}));
    TIFFClose(tif);
}

/*
 * ITU L*a*b* (PHOTOMETRIC_ITULAB) with chroma subsampling, issue #39.
 *
 * RFC 2301 (TIFF-FX) allows the a* and b* components of a JPEG-compressed
 * ITULAB image to be subsampled relative to L*, signalled by the
 * YCbCrSubSampling tag (renamed ChromaSubSampling there; its default is
 * 2,2).  libjpeg up-samples on decode, so the application always reads
 * and writes full-resolution, pixel-interleaved L*a*b* samples.
 */
namespace
{

/* The luminance (first component) sampling factors recorded in the SOF0
 * marker of a JPEG stream, as 0xHV; zero if there is no such marker. */
uint8_t sofLumaSampling(const std::vector<uint8_t> &jpeg)
{
    for (size_t i = 0; i + 11 < jpeg.size(); i++)
    {
        if (jpeg[i] == 0xff && jpeg[i + 1] == 0xc0)
        {
            /* FF C0, length(2), precision, height(2), width(2),
             * component count, then id and HV for component 1 */
            return jpeg[i + 11];
        }
    }
    return 0;
}

/* Write an 8-bit, three-sample ITULAB JPEG file in one contiguous strip,
 * setting YCbCrSubSampling only when `h` is non-zero.  JPEGTables are
 * disabled so that the strip is a self-contained JPEG stream. */
void writeItulab(MemoryTiff &mem, uint32_t width, uint32_t length,
                 const std::vector<uint8_t> &lab, uint16_t h = 0,
                 uint16_t v = 0)
{
    TIFF *tif = mem.open("wl");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_ITULAB), 1);
    if (h != 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, h, v), 1);
    }
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, 0), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length), 1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, const_cast<uint8_t *>(lab.data()),
                                    static_cast<tmsize_t>(lab.size())),
              static_cast<tmsize_t>(lab.size()));
    TIFFClose(tif);
}

/* Read a three-sample image back through the scanline interface,
 * expecting full-resolution scanlines and no diagnostics. */
std::vector<uint8_t> readInterleavedScanlines(MemoryTiff &mem, uint32_t width,
                                              uint32_t length)
{
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    EXPECT_EQ(TIFFScanlineSize(tif), static_cast<tmsize_t>(width * 3));
    EXPECT_EQ(TIFFStripSize(tif), static_cast<tmsize_t>(width * length * 3));
    std::vector<uint8_t> out(static_cast<size_t>(width) * length * 3);
    for (uint32_t y = 0; y < length; y++)
    {
        EXPECT_EQ(TIFFReadScanline(
                      tif, &out[static_cast<size_t>(y) * width * 3], y, 0),
                  1)
            << y;
    }
    for (const auto &e : capture.errors())
    {
        ADD_FAILURE() << "unexpected error: " << e;
    }
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(tif);
    return out;
}

} // namespace

TEST_F(Jpeg, ItulabSubsampledRoundTrip)
{
    /* An explicit YCbCrSubSampling of 2,2 produces a 2x2-subsampled JPEG
     * stream, which reads back up-sampled at full resolution. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    const std::vector<uint8_t> lab = rgbRamp(kWidth, kLength);
    MemoryTiff mem;
    writeItulab(mem, kWidth, kLength, lab, 2, 2);

    EXPECT_EQ(sofLumaSampling(rawStrip0(mem)), 0x22);
    const std::vector<uint8_t> out =
        readInterleavedScanlines(mem, kWidth, kLength);
    EXPECT_LE(maxAbsDiff(out, lab), kSubsampledTolerance);
}

TEST_F(Jpeg, ItulabSubsampledMaxRatioMatchesYcbcr)
{
    /* Subsampled ITULAB compresses like subsampled YCbCr, so the
     * anti-decompression-bomb heuristic allows the same ratio. */
    MemoryTiff mem;
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_ITULAB), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    EXPECT_EQ(TIFFGetMaxCompressionRatio(tif), 512u);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
    EXPECT_EQ(TIFFGetMaxCompressionRatio(tif), 256u);
    /* Subsampling that TIFF-FX does not allow must not return 0, which
     * would switch the decompression-bomb heuristic off. */
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 2), 1);
    EXPECT_EQ(TIFFGetMaxCompressionRatio(tif), 256u);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 4, 4), 1);
    EXPECT_EQ(TIFFGetMaxCompressionRatio(tif), 256u);
    TIFFClose(tif);
}

TEST_F(Jpeg, ItulabUnsetSubsamplingWritesUnsubsampledStream)
{
    /* Without an explicit YCbCrSubSampling the writer keeps its former
     * behaviour and does not subsample, and such files (including those
     * written by earlier libtiff releases) still read back even though
     * the tag's default is 2,2. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    const std::vector<uint8_t> lab = rgbRamp(kWidth, kLength);
    MemoryTiff mem;
    writeItulab(mem, kWidth, kLength, lab);

    EXPECT_EQ(sofLumaSampling(rawStrip0(mem)), 0x11);
    const std::vector<uint8_t> out =
        readInterleavedScanlines(mem, kWidth, kLength);
    EXPECT_LE(maxAbsDiff(out, lab), kRgbTolerance);
}

TEST_F(Jpeg, ItulabSubsampledStreamDecodesWithTag)
{
    /* The layout of the TIFF-FX conformance image c03x_02x.tif from
     * issue #39: YCbCrSubSampling 2,2 and a 2x2-subsampled stream. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    const std::vector<uint8_t> lab = rgbRamp(kWidth, kLength);
    MemoryTiff src;
    writeItulab(src, kWidth, kLength, lab, 2, 2);
    const std::vector<uint8_t> strip = rawStrip0(src);
    ASSERT_EQ(sofLumaSampling(strip), 0x22);

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, kLength, 3, PHOTOMETRIC_ITULAB,
                  static_cast<uint32_t>(strip.size()), nullptr, {2, 2});
    const std::vector<uint8_t> out =
        readInterleavedScanlines(mem, kWidth, kLength);
    EXPECT_LE(maxAbsDiff(out, lab), kSubsampledTolerance);
}

TEST_F(Jpeg, ItulabSubsampledStreamDecodesWithDefaultTag)
{
    /* TIFF-FX makes 2,2 the default, so a 2x2-subsampled stream without
     * the tag is valid. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    const std::vector<uint8_t> lab = rgbRamp(kWidth, kLength);
    MemoryTiff src;
    writeItulab(src, kWidth, kLength, lab, 2, 2);
    const std::vector<uint8_t> strip = rawStrip0(src);

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, kLength, 3, PHOTOMETRIC_ITULAB,
                  static_cast<uint32_t>(strip.size()));
    const std::vector<uint8_t> out =
        readInterleavedScanlines(mem, kWidth, kLength);
    EXPECT_LE(maxAbsDiff(out, lab), kSubsampledTolerance);
}

TEST_F(Jpeg, ItulabSubsampledStreamDecodesWithMismatchedTag)
{
    /* The JPEG stream, not the tag, decides how libjpeg up-samples, and
     * the decoded layout is the same either way, so a tag that disagrees
     * with the stream is not an error. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    const std::vector<uint8_t> lab = rgbRamp(kWidth, kLength);
    MemoryTiff src;
    writeItulab(src, kWidth, kLength, lab, 2, 2);
    const std::vector<uint8_t> strip = rawStrip0(src);

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, kLength, 3, PHOTOMETRIC_ITULAB,
                  static_cast<uint32_t>(strip.size()), nullptr, {1, 1});
    const std::vector<uint8_t> out =
        readInterleavedScanlines(mem, kWidth, kLength);
    EXPECT_LE(maxAbsDiff(out, lab), kSubsampledTolerance);
}

TEST_F(Jpeg, ItulabSubsampledChromaIsStillRejected)
{
    /* Only L* may carry sampling factors above 1: a stream whose a*
     * component is subsampled relative to nothing is malformed. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 16;
    MemoryTiff src;
    writeItulab(src, kWidth, kLength, rgbRamp(kWidth, kLength), 2, 2);
    std::vector<uint8_t> strip = rawStrip0(src);
    /* Swap the HV bytes of components 1 and 2 in the SOF0 marker. */
    bool patched = false;
    for (size_t i = 0; i + 14 < strip.size(); i++)
    {
        if (strip[i] == 0xff && strip[i + 1] == 0xc0)
        {
            std::swap(strip[i + 11], strip[i + 14]);
            patched = true;
            break;
        }
    }
    ASSERT_TRUE(patched);

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, kLength, 3, PHOTOMETRIC_ITULAB,
                  static_cast<uint32_t>(strip.size()));
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> row(static_cast<size_t>(TIFFScanlineSize(tif)));
    EXPECT_EQ(TIFFReadScanline(tif, row.data(), 0, 0), -1);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "JPEGPreDecode",
                       {"Improper JPEG sampling factors"}));
    TIFFClose(tif);
}

TEST_F(Jpeg, ItulabSeparatePlanesAreNotSubsampled)
{
    /* TIFF-FX does not define subsampled ITULAB planes, and libtiff's
     * strip sizes for separate planes take no account of it, so each
     * plane is written at full resolution whatever the tag says. */
    constexpr uint32_t kDim = 16;
    std::vector<uint8_t> plane(static_cast<size_t>(kDim) * kDim);
    for (uint32_t i = 0; i < kDim * kDim; i++)
    {
        plane[i] = static_cast<uint8_t>(i);
    }
    MemoryTiff mem;
    {
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kDim), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kDim), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_ITULAB),
                  1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, 0), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kDim), 1);
        for (uint32_t s = 0; s < 3; s++)
        {
            ASSERT_EQ(
                TIFFWriteEncodedStrip(tif, s, plane.data(),
                                      static_cast<tmsize_t>(plane.size())),
                static_cast<tmsize_t>(plane.size()))
                << s;
        }
        TIFFClose(tif);
    }
    EXPECT_EQ(sofLumaSampling(rawStrip0(mem)), 0x11);

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    for (uint32_t s = 0; s < 3; s++)
    {
        std::vector<uint8_t> out(plane.size());
        EXPECT_EQ(TIFFReadEncodedStrip(tif, s, out.data(),
                                       static_cast<tmsize_t>(out.size())),
                  static_cast<tmsize_t>(out.size()))
            << s;
        EXPECT_LE(maxAbsDiff(out, plane), kGreyTolerance) << s;
    }
    EXPECT_TRUE(capture.errors().empty());
    TIFFClose(tif);
}

TEST_F(Jpeg, JpegTablesFieldIsWrittenByDefault)
{
    /* The default JPEGTABLESMODE writes the quantisation and Huffman
     * tables once, into a JPEGTables directory entry holding an
     * abbreviated JPEG datastream (SOI ... EOI). */
    constexpr uint32_t kDim = 16;
    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim));

    TIFF *tif = mem.open("r");
    ASSERT_NE(tif, nullptr);
    uint32_t count = 0;
    void *tables = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables), 1);
    ASSERT_NE(tables, nullptr);
    ASSERT_GT(count, 4u);
    const uint8_t *bytes = static_cast<const uint8_t *>(tables);
    EXPECT_EQ(bytes[0], 0xFF); /* SOI */
    EXPECT_EQ(bytes[1], 0xD8);
    EXPECT_EQ(bytes[count - 2], 0xFF); /* EOI */
    EXPECT_EQ(bytes[count - 1], 0xD9);
    TIFFClose(tif);
}

TEST_F(Jpeg, TablesModeZeroOmitsTablesAndStillDecodes)
{
    /* With JPEGTABLESMODE 0 every strip carries its own tables: no
     * JPEGTables entry is written and decoding still works. */
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, pixels, -1, 0);

    TIFF *tif = mem.open("r");
    ASSERT_NE(tif, nullptr);
    uint32_t count = 0;
    void *tables = nullptr;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables), 0);
    TIFFClose(tif);

    const std::vector<uint8_t> out = readGreyScanlines(mem, kDim, kDim);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
}

TEST_F(Jpeg, RowsPerStripMustBeAMultipleOfTheMcuHeight)
{
    /* For a multi-strip greyscale image RowsPerStrip must be a multiple
     * of the 8-line MCU. */
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, 16, 16, 6); /* 6 is not a multiple of 8 */
    std::vector<uint8_t> row(16, 0x40);
    EXPECT_EQ(TIFFWriteScanline(tif, row.data(), 0, 0), -1);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "JPEGSetupEncode",
                       {"RowsPerStrip", "multiple of 8"}));
    TIFFClose(tif);
}

TEST_F(Jpeg, GarbageStripFailsCleanly)
{
    /* A strip which is not a JPEG stream at all: the read fails with an
     * error.  The message text comes from the JPEG library (reported
     * under the "JPEGLib" module), so only its presence is asserted. */
    MemoryTiff mem;
    const std::vector<uint8_t> garbage(64, 0xAB);
    buildJpegFile(mem, garbage, 16, 16, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(garbage.size()));

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(16 * 16, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());
    TIFFClose(tif);
}

TEST_F(Jpeg, TruncatedStripReadContract)
{
    /* JPEG libraries differ on truncated streams: libtiff feeds a fake
     * EOI marker to the decoder, which typically decodes what it can
     * and warns ("Premature end of JPEG file" with libjpeg-turbo), but
     * may also error out.  Only the structural contract is asserted:
     * the read either succeeds with a diagnostic or fails with -1, and
     * never crashes or reads out of bounds. */
    constexpr uint32_t kDim = 16;
    MemoryTiff source;
    writeGreyJpeg(source, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim), -1,
                  0 /* standalone stream */);
    std::vector<uint8_t> strip = rawStrip0(source);
    ASSERT_GT(strip.size(), 8u);
    strip.resize(strip.size() / 2);

    MemoryTiff mem;
    buildJpegFile(mem, strip, kDim, kDim, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()));
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(kDim) * kDim, 0xCC);
    const tmsize_t ret = TIFFReadEncodedStrip(
        tif, 0, out.data(), static_cast<tmsize_t>(out.size()));
    EXPECT_TRUE(ret == static_cast<tmsize_t>(out.size()) || ret == -1)
        << "unexpected return " << ret;
    EXPECT_FALSE(capture.errors().empty() && capture.warnings().empty());
    TIFFClose(tif);
}

TEST_F(Jpeg, ZeroByteCountStripFails)
{
    /* Surprise: a zero StripByteCounts entry is not caught by libtiff's
     * own "Invalid strip byte count" check in TIFFFillStrip, because
     * JPEG strips are read through the chunked-read path; the empty
     * buffer reaches the JPEG library, whose parse error is reported
     * instead.  The read still fails cleanly with -1. */
    MemoryTiff mem;
    const std::vector<uint8_t> strip(16, 0x00);
    buildJpegFile(mem, strip, 16, 16, 1, PHOTOMETRIC_MINISBLACK,
                  0 /* byte count */);

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(16 * 16, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());
    TIFFClose(tif);
}

TEST_F(Jpeg, BogusJpegTablesFieldIsRejected)
{
    /* A JPEGTables entry which is not an abbreviated JPEG datastream:
     * decoding fails, ending with libtiff's own diagnostic (the JPEG
     * library reports the underlying parse failure first). */
    constexpr uint32_t kDim = 16;
    MemoryTiff source;
    writeGreyJpeg(source, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim), -1,
                  0 /* strip needs no tables */);
    const std::vector<uint8_t> strip = rawStrip0(source);
    ASSERT_FALSE(strip.empty());

    const std::vector<uint8_t> bogusTables = {1, 2,  3,  4,  5,  6,  7,  8,
                                              9, 10, 11, 12, 13, 14, 15, 16};
    MemoryTiff mem;
    buildJpegFile(mem, strip, kDim, kDim, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), &bogusTables);

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(kDim) * kDim, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain("Bogus JPEGTables field"));
    TIFFClose(tif);
}

TEST_F(Jpeg, JpegTablesCopyFailureLeavesNoTable)
{
    /* #971: TIFFSetField(JPEGTABLES) whose copy cannot be allocated
     * fails and leaves the field absent, rather than reporting a NULL
     * table with a nonzero length. */
    std::vector<uint8_t> tables(8192, 0);
    MemoryTiff mem;
    ErrorCapture capture;
    TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), 4096);
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, 16, 16, 16);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLES,
                           static_cast<uint32_t>(tables.size()), tables.data()),
              0);
    EXPECT_TRUE(capture.errorsContain("Cannot set JPEGTables"));
    uint32_t count = 0;
    void *ptr = nullptr;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &ptr), 0);
    TIFFClose(tif);
}

TEST_F(Jpeg, JpegTablesNullSourceLeavesNoTable)
{
    /* A NULL table pointer with a nonzero count is rejected and removes
     * any previously set table. */
    const std::vector<uint8_t> tables(64, 0);
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, 16, 16, 16);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLES,
                           static_cast<uint32_t>(tables.size()), tables.data()),
              1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLES, static_cast<uint32_t>(64),
                           static_cast<void *>(nullptr)),
              0);
    EXPECT_TRUE(capture.errorsContain("Cannot set JPEGTables"));
    uint32_t count = 0;
    void *ptr = nullptr;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &ptr), 0);
    TIFFClose(tif);
}

TEST_F(Jpeg, JpegTablesReadCopyFailureLeavesNoTable)
{
    /* #971: under a cumulative memory limit, the directory reader's copy
     * of JPEGTables can fit while the codec's second copy does not.  The
     * codec must then report no table, never a NULL table with a nonzero
     * length (which libjpeg would read from address 0).  The limit at
     * which this happens depends on the allocation pattern, so scan a
     * range of limits and require that the failing case was reached. */
    constexpr uint32_t kDim = 16;
    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim));

    bool sawCopyFailure = false;
    bool sawTables = false;
    for (tmsize_t limit = 256; limit < 1024 * 1024 && !sawTables; limit += 16)
    {
        ErrorCapture capture;
        TIFFOpenOptionsSetMaxCumulatedMemAlloc(capture.options(), limit);
        TIFF *tif = mem.open("r", capture.options());
        if (tif == nullptr)
        {
            continue;
        }
        uint32_t count = 0;
        void *ptr = nullptr;
        if (TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &ptr))
        {
            EXPECT_NE(ptr, nullptr) << "limit " << limit;
            EXPECT_GT(count, 0u) << "limit " << limit;
            sawTables = ptr != nullptr;
        }
        else if (capture.errorsContain("Cannot set JPEGTables"))
        {
            sawCopyFailure = true;
            /* The strip has no tables of its own; decoding must fail
             * cleanly. */
            std::vector<uint8_t> out(static_cast<size_t>(kDim) * kDim, 0xCC);
            EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                           static_cast<tmsize_t>(out.size())),
                      static_cast<tmsize_t>(-1))
                << "limit " << limit;
        }
        TIFFClose(tif);
        if (::testing::Test::HasFailure())
        {
            break;
        }
    }
    EXPECT_TRUE(sawCopyFailure);
    EXPECT_TRUE(sawTables);
}

TEST_F(Jpeg, LastStripAsTallAsRowsPerStripIsTolerated)
{
    /* Some writers leave the last strip's JPEG stream at the full
     * RowsPerStrip height instead of cutting it to the image length.  The
     * decoder warns and decodes the rows the image needs. */
    constexpr uint32_t kWidth = 16;
    const std::vector<uint8_t> pixels = greyRamp(kWidth, 32);
    MemoryTiff source;
    writeGreyJpeg(source, "wl", kWidth, 32, 32, pixels, -1,
                  0 /* standalone stream */);
    const std::vector<uint8_t> strip = rawStrip0(source);
    ASSERT_FALSE(strip.empty());

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, 24, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 8, 32);
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(kWidth) * 24, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(out.size()));
    EXPECT_TRUE(capture.errors().empty());
    ASSERT_FALSE(capture.warnings().empty());
    EXPECT_TRUE(isDiag(capture.warnings()[0], "JPEGPreDecode",
                       {"JPEG strip size exceeds expected dimensions"}));
    EXPECT_LE(maxAbsDiff(out, std::vector<uint8_t>(pixels.begin(),
                                                   pixels.begin() + 16 * 24)),
              8);
    TIFFClose(tif);
}

TEST_F(Jpeg, LastStripTallerThanRowsPerStripIsRejected)
{
    /* Regression test for #967: the tolerance above also accepted a last
     * strip whose JPEG stream was taller than RowsPerStrip, by any amount,
     * and libjpeg then sized its buffers from the stream's height (a 20-row
     * image declaring 39953 rows used gigabytes).  A stream taller than
     * RowsPerStrip is now refused like any other oversized strip. */
    constexpr uint32_t kWidth = 16;
    MemoryTiff source;
    writeGreyJpeg(source, "wl", kWidth, 32, 32, greyRamp(kWidth, 32), -1,
                  0 /* standalone stream */);
    const std::vector<uint8_t> strip = rawStrip0(source);
    ASSERT_FALSE(strip.empty());

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, 16, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()));
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(kWidth) * 16, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain(
        "JPEG strip/tile size exceeds expected dimensions"));
    TIFFClose(tif);
}

/*
 * The bound above must not be RowsPerStrip itself when RowsPerStrip is its
 * default of 2**32-1 (one strip for the whole image), whether the entry is
 * absent or stores that value: a 16-row image could then carry a stream of
 * any height.  The image length bounds such a strip instead.
 */
static void expectTallerStreamRejected(bool writeRowsPerStrip,
                                       uint32_t rowsPerStrip)
{
    constexpr uint32_t kWidth = 16;
    MemoryTiff source;
    writeGreyJpeg(source, "wl", kWidth, 32, 32, greyRamp(kWidth, 32), -1,
                  0 /* standalone stream */);
    const std::vector<uint8_t> strip = rawStrip0(source);
    ASSERT_FALSE(strip.empty());

    MemoryTiff mem;
    buildJpegFile(mem, strip, kWidth, 16, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 8,
                  rowsPerStrip, writeRowsPerStrip);
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    uint32_t rps = 0;
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &rps), 1);
    EXPECT_EQ(rps, UINT32_MAX);
    std::vector<uint8_t> out(static_cast<size_t>(kWidth) * 16, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain(
        "JPEG strip/tile size exceeds expected dimensions"));
    TIFFClose(tif);
}

TEST_F(Jpeg, TallerStreamWithoutRowsPerStripIsRejected)
{
    expectTallerStreamRejected(false, 0);
}

TEST_F(Jpeg, TallerStreamWithWholeImageRowsPerStripIsRejected)
{
    expectTallerStreamRejected(true, UINT32_MAX);
}

/*
 * A progressive JPEG stream of the given size, with one component for each
 * of the given sampling factors (horizontal in the high four bits, vertical
 * in the low four): its headers, with the first (DC) scan of all-zero
 * coefficients.  libjpeg buffers the coefficients of a multi-scan stream
 * for the whole image before it outputs a row, so its memory grows with the
 * stream's height, not the strip's.
 */
static std::vector<uint8_t>
progressiveStream(uint16_t width, uint16_t height,
                  const std::vector<uint8_t> &sampling = {0x11})
{
    /* SOI, then the quantisation table 0: all ones */
    const uint8_t start[] = {0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x00};
    const uint8_t components = static_cast<uint8_t>(sampling.size());
    const uint8_t frame[] = {
        0xFF,
        0xC2, /* SOF2: progressive */
        0x00,
        static_cast<uint8_t>(8 + 3 * components),
        8,
        static_cast<uint8_t>(height >> 8),
        static_cast<uint8_t>(height & 0xFF),
        static_cast<uint8_t>(width >> 8),
        static_cast<uint8_t>(width & 0xFF),
        components,
    };
    /* DC Huffman table 0: one code of one bit, for category 0 */
    const uint8_t dht[] = {0xFF, 0xC4, 0x00, 0x14, 0x00, 1, 0, 0, 0, 0, 0,
                           0,    0,    0,    0,    0,    0, 0, 0, 0, 0, 0};
    const uint8_t sos[] = {
        0xFF, 0xDA, 0x00, static_cast<uint8_t>(6 + 2 * components), components};
    /* the first DC scan: Ss = Se = 0, Ah = Al = 0 */
    const uint8_t scan[] = {0, 0, 0x00};
    constexpr size_t kTable = 64; /* quantisation values */
    constexpr size_t kData = 64;  /* zero DC differences */
    /* Created at its final size: GCC reports false array bounds errors in
     * libstdc++ for a vector grown by insert() at -O3. */
    std::vector<uint8_t> s(sizeof(start) + kTable + sizeof(frame) +
                               3 * sampling.size() + sizeof(dht) + sizeof(sos) +
                               2 * sampling.size() + sizeof(scan) + kData + 2,
                           0);
    auto out = std::copy(std::begin(start), std::end(start), s.begin());
    out = std::fill_n(out, kTable, static_cast<uint8_t>(1));
    out = std::copy(std::begin(frame), std::end(frame), out);
    uint8_t id = 1;
    for (const uint8_t factors : sampling)
    {
        *out++ = id++; /* its identifier */
        *out++ = factors;
        *out++ = 0; /* quantisation table */
    }
    out = std::copy(std::begin(dht), std::end(dht), out);
    out = std::copy(std::begin(sos), std::end(sos), out);
    for (id = 1; id <= components; ++id)
    {
        *out++ = id;
        *out++ = 0x00; /* Huffman tables */
    }
    out = std::copy(std::begin(scan), std::end(scan), out);
    out += kData;
    *out++ = 0xFF;
    *out = 0xD9;
    return s;
}

namespace
{

/* The open-options memory limits; zero is unlimited. */
struct MemLimits
{
    tmsize_t single;
    tmsize_t cumulated;
};

} // namespace

/* Reads strip 0 of the file under the given limits.  Returns the decoded
 * bytes, or an empty vector if the strip was refused; the errors are left in
 * the given string. */
static std::vector<uint8_t>
readStrip0Limited(MemoryTiff &mem, const MemLimits &limits, std::string &errors)
{
    ErrorCapture capture;
    TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), limits.single);
    TIFFOpenOptionsSetMaxCumulatedMemAlloc(capture.options(), limits.cumulated);
    errors.clear();
    std::vector<uint8_t> out;
    TIFF *tif = mem.open("r", capture.options());
    EXPECT_NE(tif, nullptr);
    if (tif != nullptr)
    {
        out =
            std::vector<uint8_t>(static_cast<size_t>(TIFFStripSize(tif)), 0xCC);
        if (TIFFReadEncodedStrip(tif, 0, out.data(),
                                 static_cast<tmsize_t>(out.size())) !=
            static_cast<tmsize_t>(out.size()))
        {
            out.clear();
        }
        TIFFClose(tif);
    }
    for (const std::string &e : capture.errors())
    {
        errors += e + "\n";
    }
    return out;
}

TEST_F(Jpeg, MultiScanStreamTallerThanTheImageIsRejected)
{
    /* Regression test for #1189: a 16-row image with a RowsPerStrip of
     * 4096 carried a multi-scan stream 2048 rows tall.  The tolerance for a
     * last strip as tall as RowsPerStrip accepted it, and libjpeg buffered
     * the coefficients of all 2048 rows (OSS-Fuzz: gigabytes, for a wider
     * stream).  For a multi-scan stream, the image length bounds it too. */
    const std::vector<uint8_t> strip = progressiveStream(64, 2048);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 64, 16, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 8, 4096);
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(64) * 16, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain(
        "JPEG strip/tile size exceeds expected dimensions"));
    TIFFClose(tif);
}

TEST_F(Jpeg, MultiScanStreamPaddedToAnMcuRowIsTolerated)
{
    /* A 12-row image whose multi-scan stream is 16 rows tall: the image
     * length rounded up to a whole MCU row, which is still tolerated. */
    const std::vector<uint8_t> strip = progressiveStream(64, 16);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 64, 12, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 8, 32);
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(64) * 12, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(out.size()));
    EXPECT_TRUE(capture.errors().empty());
    bool warned = false;
    for (const std::string &w : capture.warnings())
    {
        warned =
            warned || w.find("JPEG strip size exceeds expected dimensions") !=
                          std::string::npos;
    }
    EXPECT_TRUE(warned);
    TIFFClose(tif);
}

constexpr tmsize_t kKiB = 1024;
constexpr tmsize_t kMiB = 1024 * kKiB;

TEST_F(Jpeg, MultiScanMemoryBeyondOpenOptionLimitsIsRefused)
{
    /* libjpeg's allocations are not counted against the limits of the open
     * options, and libjpeg-turbo sets no limit of its own (#1189).  A
     * 1024x1024 multi-scan stream needs one array of 2 MiB for its
     * coefficients, and working memory. */
    const std::vector<uint8_t> strip = progressiveStream(1024, 1024);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 1024, 1024, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()));
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;

    EXPECT_TRUE(readStrip0Limited(mem, {kMiB, 0}, errors).empty());
    EXPECT_NE(errors.find("single allocation limit"), std::string::npos)
        << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 2 * kMiB}, errors).empty());
    EXPECT_NE(errors.find("cumulated byte limit"), std::string::npos) << errors;

    /* libjpeg allocates a little more than the array itself. */
    EXPECT_TRUE(readStrip0Limited(mem, {2 * kMiB, 0}, errors).empty());

    /* The single limit applies to the array, not to the total. */
    EXPECT_TRUE(readStrip0Limited(mem, {2 * kMiB + 512 * kKiB, 0}, errors) ==
                expected)
        << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 4 * kMiB}, errors) == expected)
        << errors;
}

TEST_F(Jpeg, SmallMultiScanStripIsDecodedUnderASmallSingleLimit)
{
    /* The coefficients of a 32x32 stream take 2 KiB.  The allowance for
     * libjpeg's other, small allocations in the estimate of its total memory
     * must not count towards the limit on a single allocation. */
    const std::vector<uint8_t> strip = progressiveStream(32, 32);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 32, 32, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()));
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {128 * kKiB, 0}, errors) == expected)
        << errors;
}

TEST_F(Jpeg, SubsampledMultiScanMemoryIsNotUnderestimated)
{
    /* A 1024x1024 stream with 2x2 luma: 128x128 luma blocks (2 MiB) and two
     * components of 64x64 blocks (512 KiB each), so 3 MiB of coefficients,
     * and 1 MiB is allowed for working memory.  Dividing the luma blocks by
     * its sampling factors would estimate 2.5 MiB in total. */
    const std::vector<uint8_t> strip =
        progressiveStream(1024, 1024, {0x22, 0x11, 0x11});
    MemoryTiff mem;
    buildJpegFile(mem, strip, 1024, 1024, 3, PHOTOMETRIC_YCBCR,
                  static_cast<uint32_t>(strip.size()), nullptr, {2, 2});
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;

    EXPECT_TRUE(
        readStrip0Limited(mem, {0, 3 * kMiB + 512 * kKiB}, errors).empty());
    EXPECT_NE(errors.find("cumulated byte limit"), std::string::npos) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 5 * kMiB}, errors) == expected)
        << errors;

    /* The largest array, that of the luma blocks, is 2 MiB. */
    EXPECT_TRUE(readStrip0Limited(mem, {kMiB + 512 * kKiB, 0}, errors).empty());
    EXPECT_NE(errors.find("allocate about 2097216 bytes at once"),
              std::string::npos)
        << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {2 * kMiB + 512 * kKiB, 0}, errors) ==
                expected)
        << errors;
}

TEST_F(Jpeg, MultiScanMemoryCountsBlocksPaddedToTheSamplingFactors)
{
    /* 1032x1032 with 2x2 luma: 129x129 luma blocks, which libjpeg pads to
     * 130x130, a multiple of the sampling factors. */
    const std::vector<uint8_t> strip =
        progressiveStream(1032, 1032, {0x22, 0x11, 0x11});
    MemoryTiff mem;
    buildJpegFile(mem, strip, 1032, 1032, 3, PHOTOMETRIC_YCBCR,
                  static_cast<uint32_t>(strip.size()), nullptr, {2, 2});
    std::string errors;
    EXPECT_TRUE(readStrip0Limited(mem, {kMiB, 0}, errors).empty());
    EXPECT_NE(errors.find("allocate about 2163264 bytes at once"),
              std::string::npos)
        << errors;
}

TEST_F(Jpeg, WideMultiScanMemoryCountsOutputRows)
{
    /* For a 65500x16 image, the coefficients take 6 MiB, and the rows that
     * libjpeg decodes them to another 1.5 MiB, which is more than the
     * allowance of 1 MiB for its other memory: 7880032 bytes in all, as
     * measured with libjpeg-turbo 3.2.1. */
    const std::vector<uint8_t> strip =
        progressiveStream(65500, 16, {0x11, 0x11, 0x11});
    MemoryTiff mem;
    buildJpegFile(mem, strip, 65500, 16, 3, PHOTOMETRIC_RGB,
                  static_cast<uint32_t>(strip.size()));
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;
    EXPECT_TRUE(
        readStrip0Limited(mem, {0, 7 * kMiB + 256 * kKiB}, errors).empty());
    EXPECT_NE(errors.find("cumulated byte limit"), std::string::npos) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 16 * kMiB}, errors) == expected)
        << errors;
}

TEST_F(Jpeg, RawMultiScanMemoryCountsNoUpsampledRows)
{
    /* Subsampled YCbCr is read as downsampled data, so libjpeg neither
     * up-samples it nor keeps the rows around it for that.  A 65500x16 image
     * takes 4735840 bytes, as measured with libjpeg-turbo 3.2.1; counting
     * those rows would refuse it under a limit of 6 MiB. */
    const std::vector<uint8_t> strip =
        progressiveStream(65500, 16, {0x22, 0x11, 0x11});
    MemoryTiff mem;
    buildJpegFile(mem, strip, 65500, 16, 3, PHOTOMETRIC_YCBCR,
                  static_cast<uint32_t>(strip.size()), nullptr, {2, 2});
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 6 * kMiB}, errors) == expected)
        << errors;
    EXPECT_TRUE(
        readStrip0Limited(mem, {0, 4 * kMiB + 512 * kKiB}, errors).empty());
    EXPECT_NE(errors.find("cumulated byte limit"), std::string::npos) << errors;
}

#ifdef TIFFTEST_HAVE_LIBJPEG
/* The most that the libjpeg in use allocates at once.  It is set when libjpeg
 * is built: 1 GB by default. */
static uint64_t libjpegMaxAllocChunk()
{
    jpeg_decompress_struct cinfo{};
    jpeg_error_mgr err{};
    cinfo.err = jpeg_std_error(&err);
    jpeg_CreateDecompress(&cinfo, JPEG_LIB_VERSION, sizeof(cinfo));
    const long limit = cinfo.mem->max_alloc_chunk;
    jpeg_destroy_decompress(&cinfo);
    return limit > 0 ? static_cast<uint64_t>(limit) : UINT64_MAX;
}

TEST_F(Jpeg, SingleLimitCountsLibjpegAllocationChunks)
{
    /* The coefficients of this image take 2 GiB, but libjpeg allocates an
     * array of more than max_alloc_chunk bytes in several chunks.  How many
     * rows fit in a chunk depends on how libjpeg was built, so the size given
     * is max_alloc_chunk itself.  Refused before anything of that size is
     * allocated. */
    constexpr uint16_t kSize = 32768;
    constexpr uint64_t kWholeArray = 2147483648U;
    constexpr tmsize_t kLimit = 16 * kMiB;
    const uint64_t chunk = libjpegMaxAllocChunk();
    if (chunk <= static_cast<uint64_t>(kLimit))
    {
        /* No allocation would be over the limit, so libjpeg would go on to
         * allocate the whole array. */
        GTEST_SKIP() << "libjpeg allocates at most " << chunk
                     << " bytes at once";
    }
    const std::vector<uint8_t> stream = progressiveStream(kSize, kSize);
    /* Padded so that the strip's compression ratio is plausible. */
    std::vector<uint8_t> strip(static_cast<size_t>(4 * kMiB), 0);
    std::copy(stream.begin(), stream.end(), strip.begin());
    MemoryTiff mem;
    buildJpegFile(mem, strip, kSize, kSize, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()));
    ErrorCapture capture;
    TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), kLimit);
    /* Checked after the single limit: refuses the image even if that check is
     * wrong. */
    TIFFOpenOptionsSetMaxCumulatedMemAlloc(capture.options(), 4 * kLimit);
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> row(kSize, 0xCC);
    EXPECT_EQ(TIFFReadScanline(tif, row.data(), 0, 0), -1);
    TIFFClose(tif);

    const std::string prefix = "allocate about ";
    uint64_t size = 0;
    for (const std::string &e : capture.errors())
    {
        const size_t pos = e.find(prefix);
        if (pos != std::string::npos &&
            e.find("single allocation limit") != std::string::npos)
        {
            size = std::strtoull(e.c_str() + pos + prefix.size(), nullptr, 10);
        }
    }
    if (chunk < kWholeArray)
    {
        EXPECT_EQ(size, chunk);
    }
    else
    {
        /* One chunk, with libjpeg's overhead */
        EXPECT_GE(size, kWholeArray);
        EXPECT_LE(size, kWholeArray + kKiB);
    }
}
#endif /* TIFFTEST_HAVE_LIBJPEG */

TEST_F(Jpeg, ComponentCountMismatchIsRejected)
{
    /* A greyscale (one-component) JPEG stream inside a directory which
     * claims three RGB samples per pixel: the decoder notices the
     * mismatch and refuses rather than under-filling the buffer. */
    constexpr uint32_t kDim = 16;
    MemoryTiff source;
    writeGreyJpeg(source, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim), -1,
                  0 /* standalone stream */);
    const std::vector<uint8_t> strip = rawStrip0(source);
    ASSERT_FALSE(strip.empty());

    MemoryTiff mem;
    buildJpegFile(mem, strip, kDim, kDim, 3, PHOTOMETRIC_RGB,
                  static_cast<uint32_t>(strip.size()));

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(kDim) * kDim * 3, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain("Improper JPEG component count"));
    TIFFClose(tif);
}

TEST_F(Jpeg, WriteFaultFailsEncodedStrip)
{
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, kDim, kDim, kDim);

    mem.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif, 0,
                                    const_cast<uint8_t *>(pixels.data()),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());

    /* Clearing the fault, the same handle can encode the strip. */
    mem.resetFaults();
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0,
                                    const_cast<uint8_t *>(pixels.data()),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(pixels.size()));
    TIFFClose(tif);

    const std::vector<uint8_t> out = readGreyScanlines(mem, kDim, kDim);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
}

TEST_F(Jpeg, ReadFaultFailsEncodedStrip)
{
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, pixels);

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    mem.failReadsAfter(0);
    std::vector<uint8_t> out(static_cast<size_t>(kDim) * kDim, 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());

    /* After clearing the fault, the same handle reads the strip. */
    mem.resetFaults();
    ASSERT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(out.size()));
    TIFFClose(tif);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
}

namespace
{

/* Owns a TIFF handle so that a failed ASSERT cannot leak it. */
using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

TiffPtr adopt(TIFF *tif) { return TiffPtr(tif, &TIFFClose); }

} // namespace

/* ===================================================================== */
/* Ported plain-C JPEG-family programs (gtest consolidation batch 5).    */
/* ===================================================================== */

namespace
{

/* ported from test/raw_decode.c
 *
 * JPEGRawDecode() through TIFFReadEncodedTile() on tile 9 of
 * images/quad-tile.jpg.tiff: raw (still subsampled), with the library's
 * JPEGCOLORMODE_RGB conversion, and through TIFFReadRGBATile().  JPEG
 * decoding is inherently inexact, so the RGB checks use ranges; the raw
 * clusters are exact.  (The program's jpeglib.h include only fetched
 * JPEG_LIB_VERSION for a comment and is not needed.) */

::testing::AssertionResult clusterIs(int cluster, const unsigned char *buffer,
                                     const unsigned char *expected)
{
    const unsigned char *target = buffer + static_cast<ptrdiff_t>(cluster) * 6;
    if (memcmp(target, expected, 6) == 0)
    {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure()
           << "cluster " << cluster << ": expected " << (int)expected[0] << " "
           << (int)expected[1] << " " << (int)expected[2] << " "
           << (int)expected[3] << " " << (int)expected[4] << " "
           << (int)expected[5] << ", got " << (int)target[0] << " "
           << (int)target[1] << " " << (int)target[2] << " " << (int)target[3]
           << " " << (int)target[4] << " " << (int)target[5];
}

::testing::AssertionResult rgbPixelInRange(int pixel, int minRed, int maxRed,
                                           int minGreen, int maxGreen,
                                           int minBlue, int maxBlue,
                                           const unsigned char *buffer)
{
    const unsigned char *rgb = buffer + 3 * static_cast<ptrdiff_t>(pixel);
    if (rgb[0] >= minRed && rgb[0] <= maxRed && rgb[1] >= minGreen &&
        rgb[1] <= maxGreen && rgb[2] >= minBlue && rgb[2] <= maxBlue)
    {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure()
           << "pixel " << pixel << ": got R=" << (int)rgb[0] << " (expected "
           << minRed << ".." << maxRed << "), G=" << (int)rgb[1]
           << " (expected " << minGreen << ".." << maxGreen
           << "), B=" << (int)rgb[2] << " (expected " << minBlue << ".."
           << maxBlue << ")";
}

::testing::AssertionResult rgbaPixelInRange(int pixel, int minRed, int maxRed,
                                            int minGreen, int maxGreen,
                                            int minBlue, int maxBlue,
                                            const uint32_t *buffer)
{
    /* RGBA rasters are upside down: adjust to normal ordering. */
    const int adjusted = pixel % 128 + (127 - pixel / 128) * 128;
    const uint32_t rgba = buffer[adjusted];
    if (TIFFGetR(rgba) >= (uint32_t)minRed &&
        TIFFGetR(rgba) <= (uint32_t)maxRed &&
        TIFFGetG(rgba) >= (uint32_t)minGreen &&
        TIFFGetG(rgba) <= (uint32_t)maxGreen &&
        TIFFGetB(rgba) >= (uint32_t)minBlue &&
        TIFFGetB(rgba) <= (uint32_t)maxBlue && TIFFGetA(rgba) == 255)
    {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure()
           << "pixel " << pixel << ": got R=" << TIFFGetR(rgba) << " (expected "
           << minRed << ".." << maxRed << "), G=" << TIFFGetG(rgba)
           << " (expected " << minGreen << ".." << maxGreen
           << "), B=" << TIFFGetB(rgba) << " (expected " << minBlue << ".."
           << maxBlue << "), A=" << TIFFGetA(rgba) << " (expected 255)";
}

TiffPtr openQuadTileJpeg(ErrorCapture &cap)
{
    return adopt(TIFFOpenExt(tifftest::imagePath("quad-tile.jpg.tiff").c_str(),
                             "r", cap.options()));
}

} // namespace

TEST_F(Jpeg, RawDecodeQuadTileClusters)
{
    static unsigned char cluster0[] = {0, 0, 2, 0, 138, 139};
    static unsigned char cluster64[] = {0, 0, 9, 6, 134, 119};
    static unsigned char cluster128[] = {44, 40, 63, 59, 230, 95};
    ErrorCapture cap;
    TiffPtr tif = openQuadTileJpeg(cap);
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();

    uint16_t h = 0;
    uint16_t v = 0;
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_YCBCRSUBSAMPLING, &h, &v), 1);
    ASSERT_EQ(h, 2);
    ASSERT_EQ(v, 2);

    /* The size of a YCbCr-encoded (still subsampled) tile. */
    const tmsize_t sz = TIFFTileSize(t);
    ASSERT_EQ(sz, 24576);
    std::vector<unsigned char> buffer((size_t)sz);
    ASSERT_EQ(TIFFReadEncodedTile(t, 9, buffer.data(), sz), sz);
    EXPECT_TRUE(clusterIs(0, buffer.data(), cluster0));
    EXPECT_TRUE(clusterIs(64, buffer.data(), cluster64));
    EXPECT_TRUE(clusterIs(128, buffer.data(), cluster128));
}

TEST_F(Jpeg, RawDecodeQuadTileRgbConversion)
{
    ErrorCapture cap;
    TiffPtr tif = openQuadTileJpeg(cap);
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();

    /* The library's built-in conversion to RGB. */
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    const tmsize_t sz = TIFFTileSize(t);
    ASSERT_EQ(sz, 128 * 128 * 3);
    std::vector<unsigned char> buffer((size_t)sz);
    ASSERT_EQ(TIFFReadEncodedTile(t, 9, buffer.data(), sz), sz);
    EXPECT_TRUE(rgbPixelInRange(0, 15, 18, 0, 0, 18, 41, buffer.data()));
    EXPECT_TRUE(rgbPixelInRange(64, 0, 0, 0, 0, 0, 2, buffer.data()));
    EXPECT_TRUE(rgbPixelInRange(512, 5, 6, 34, 36, 182, 196, buffer.data()));
}

TEST_F(Jpeg, RawDecodeQuadTileRgbaInterface)
{
    ErrorCapture cap;
    TiffPtr tif = openQuadTileJpeg(cap);
    ASSERT_NE(tif, nullptr);

    std::vector<uint32_t> raster(128 * 128);
    ASSERT_EQ(TIFFReadRGBATile(tif.get(), 1 * 128, 2 * 128, raster.data()), 1);
    /* TIFFReadRGBATile() uses JPEGCOLORMODE_RGB, so this matches the RGB
     * results. */
    EXPECT_TRUE(rgbaPixelInRange(0, 15, 18, 0, 0, 18, 41, raster.data()));
    EXPECT_TRUE(rgbaPixelInRange(64, 0, 0, 0, 0, 0, 2, raster.data()));
    EXPECT_TRUE(rgbaPixelInRange(512, 5, 6, 34, 36, 182, 196, raster.data()));
}

/* ported from test/test_jpeg12.c
 *
 * 12-bit YCbCr JPEG: a strip whose height is not a multiple of the MCU
 * height is padded with initialized data, and raw (downsampled) reads
 * keep all 12 bits of each sample.  12-bit support is build-time only,
 * so the cases are gated on TIFFTEST_HAVE_JPEG12. */

#ifdef TIFFTEST_HAVE_JPEG12

namespace
{

constexpr uint32_t kJ12Width = 16;
/* Mid-scale: encodes as a DC coefficient of 0, so it reads back exactly,
 * and mid-grey YCbCr converts to R = G = B = kJ12Value. */
constexpr unsigned kJ12Value = 0x800U;

/* Store/fetch a 12-bit sample in a packed 12-bit buffer. */
void putSample12(unsigned char *buf, tmsize_t i, unsigned value)
{
    unsigned char *p = buf + (i / 2) * 3;
    if (i % 2 == 0)
    {
        p[0] = (unsigned char)(value >> 4);
        p[1] = (unsigned char)((p[1] & 0x0f) | ((value & 0x0f) << 4));
    }
    else
    {
        p[1] = (unsigned char)((p[1] & 0xf0) | (value >> 8));
        p[2] = (unsigned char)(value & 0xff);
    }
}

unsigned getSample12(const unsigned char *buf, tmsize_t i)
{
    const unsigned char *p = buf + (i / 2) * 3;
    if (i % 2 == 0)
    {
        return ((unsigned)p[0] << 4) | (p[1] >> 4);
    }
    return ((unsigned)(p[1] & 0x0f) << 8) | p[2];
}

/* Write a kJ12Width x length 12-bit YCbCr 4:2:0 JPEG image; the last
 * strip is filled with kJ12Value, earlier strips with varying values. */
void writeJpeg12File(MemoryTiff &mem, ErrorCapture &cap, uint32_t length,
                     uint32_t rowsperstrip)
{
    TiffPtr tif = adopt(mem.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kJ12Width), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 12), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, rowsperstrip), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);

    std::vector<unsigned char> buf((size_t)TIFFStripSize(t), 0);
    const uint32_t nstrips = (length + rowsperstrip - 1) / rowsperstrip;
    for (uint32_t strip = 0; strip < nstrips; strip++)
    {
        uint32_t rows = length - strip * rowsperstrip;
        if (rows > rowsperstrip)
        {
            rows = rowsperstrip;
        }
        const tmsize_t size = TIFFVStripSize(t, rows);
        for (tmsize_t i = 0; i < size * 2 / 3; i++)
        {
            if (strip + 1 < nstrips)
            {
                putSample12(buf.data(), i, (unsigned)((i * 2654435761U) >> 20));
            }
            else
            {
                putSample12(buf.data(), i, kJ12Value);
            }
        }
        ASSERT_EQ(TIFFWriteEncodedStrip(t, strip, buf.data(), size), size)
            << "strip " << strip;
    }
}

/* Every sample of the given strip of `rows` rows must be kJ12Value. */
void checkJpeg12Strip(TIFF *tif, uint32_t strip, uint32_t rows)
{
    const tmsize_t size = TIFFVStripSize(tif, rows);
    std::vector<unsigned char> buf((size_t)size);
    ASSERT_EQ(TIFFReadEncodedStrip(tif, strip, buf.data(), size), size);
    for (tmsize_t i = 0; i < size * 2 / 3; i++)
    {
        ASSERT_EQ(getSample12(buf.data(), i), kJ12Value)
            << "sample " << i << " of strip " << strip;
    }
}

} // namespace

TEST_F(Jpeg, Jpeg12McuPaddingReadsBackUnchanged)
{
    /* The second strip has 4 rows, less than one 16-row MCU; its partial
     * MCU row must read back unchanged as RGB. */
    constexpr uint32_t kRowsPerStrip = 16;
    constexpr uint32_t kLength = kRowsPerStrip + 4;
    MemoryTiff mem;
    ErrorCapture cap;
    ASSERT_NO_FATAL_FAILURE(writeJpeg12File(mem, cap, kLength, kRowsPerStrip));
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
              1);
    ASSERT_NO_FATAL_FAILURE(
        checkJpeg12Strip(tif.get(), 1, kLength - kRowsPerStrip));
}

TEST_F(Jpeg, Jpeg12RawReadKeepsAllBits)
{
    /* Raw (downsampled) data keeps all 12 bits of each sample. */
    constexpr uint32_t kLength = 16;
    MemoryTiff mem;
    ErrorCapture cap;
    ASSERT_NO_FATAL_FAILURE(writeJpeg12File(mem, cap, kLength, kLength));
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(checkJpeg12Strip(tif.get(), 0, kLength));
}

TEST_F(Jpeg, Jpeg12LineBufferAllocationFailureFailsRead)
{
    /* #982: 12-bit decoding reads each row into a temporary buffer of
     * 2 * width * samples bytes.  If that allocation fails, the read must
     * fail and clear the caller's buffer, rather than report the strip as
     * decoded and leave the buffer unwritten. */
    constexpr uint32_t kWidth = 4100; /* line buffer: 8200 bytes */
    constexpr uint32_t kLength = 2;
    MemoryTiff mem;
    tmsize_t stripSize = 0;
    {
        ErrorCapture cap;
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kLength), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 12), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kLength), 1);
        stripSize = TIFFStripSize(t);
        ASSERT_EQ(stripSize, static_cast<tmsize_t>(kWidth * kLength * 3 / 2));
        std::vector<unsigned char> buf(static_cast<size_t>(stripSize), 0);
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, buf.data(), stripSize),
                  stripSize);
    }

    ErrorCapture cap;
    TIFFOpenOptionsSetMaxSingleMemAlloc(cap.options(), 8000);
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<unsigned char> buf(static_cast<size_t>(stripSize), 0xAB);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, buf.data(), stripSize),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(cap.errorsContain("Cannot allocate 12-bit line buffer"));
    EXPECT_EQ(std::count(buf.begin(), buf.end(), 0), stripSize);
}

#else /* !TIFFTEST_HAVE_JPEG12 */

TEST_F(Jpeg, Jpeg12McuPaddingReadsBackUnchanged)
{
    GTEST_SKIP() << "12-bit JPEG not built";
}

TEST_F(Jpeg, Jpeg12LineBufferAllocationFailureFailsRead)
{
    GTEST_SKIP() << "12-bit JPEG not built";
}

TEST_F(Jpeg, Jpeg12RawReadKeepsAllBits)
{
    GTEST_SKIP() << "12-bit JPEG not built";
}

#endif /* TIFFTEST_HAVE_JPEG12 */

/*
 * 16-bit lossless JPEG (ITU-T T.81 process 14, SOF3), as used by DNG
 * (#635).  libjpeg-turbo 3.0 and later provide it through the jpeg16_*
 * functions; without them, 16-bit JPEG is rejected.  Unlike the lossy
 * cases above, decoded samples must match exactly.
 */

#ifdef TIFFTEST_HAVE_JPEG16

namespace
{

/* Geometry of a 16-bit test image.  tileWidth == 0 selects strips. */
struct Layout16
{
    uint32_t width;
    uint32_t length;
    uint16_t samples;
    uint16_t photometric;
    uint16_t planar;
    uint32_t rowsPerStrip;
    uint32_t tileWidth;
    uint32_t tileLength;
};

/* Deterministic samples covering the whole 16-bit range, with adjacent
 * differences of every magnitude, so that every difference category of
 * the lossless coder is used.  Defined outside the image as well, for
 * the padding of edge tiles. */
uint16_t sample16(uint32_t x, uint32_t y, uint32_t s)
{
    if ((x + 2 * y + s) % 7 == 0)
    {
        return 0xFFFF;
    }
    if ((x + y + s) % 11 == 0)
    {
        return 0;
    }
    uint32_t h = (x * 73856093U) ^ (y * 19349663U) ^ ((s + 1) * 83492791U);
    h ^= h >> 13;
    h *= 0x5bd1e995U;
    h ^= h >> 15;
    /* Mix noisy and smooth regions */
    return (x / 8 + y / 8) % 2 == 0 ? static_cast<uint16_t>(h)
                                    : static_cast<uint16_t>(x * 997 + y * 61);
}

void setFields16(TIFF *tif, const Layout16 &l)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, l.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, l.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, l.samples), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, l.photometric), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, l.planar), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    if (l.tileWidth != 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, l.tileWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, l.tileLength), 1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, l.rowsPerStrip), 1);
    }
}

/* The samples of strile `index` as TIFFReadEncodedStrip/Tile returns
 * them: whole tiles, and a last strip cut to the image length. */
std::vector<uint16_t> strile16(const Layout16 &l, uint32_t index)
{
    const bool tiled = l.tileWidth != 0;
    const uint32_t blockWidth = tiled ? l.tileWidth : l.width;
    const uint32_t blockLength = tiled ? l.tileLength : l.rowsPerStrip;
    const uint32_t across = tiled ? (l.width + blockWidth - 1) / blockWidth : 1;
    const uint32_t down = (l.length + blockLength - 1) / blockLength;
    const uint32_t perPlane = across * down;
    const uint32_t plane =
        l.planar == PLANARCONFIG_SEPARATE ? index / perPlane : 0;
    const uint32_t block = index % perPlane;
    const uint32_t x0 = (block % across) * blockWidth;
    const uint32_t y0 = (block / across) * blockLength;
    const uint32_t rows =
        tiled ? blockLength : std::min(blockLength, l.length - y0);
    const uint32_t channels = l.planar == PLANARCONFIG_CONTIG ? l.samples : 1;
    std::vector<uint16_t> out;
    for (uint32_t y = 0; y < rows; y++)
    {
        for (uint32_t x = 0; x < blockWidth; x++)
        {
            for (uint32_t c = 0; c < channels; c++)
            {
                out.push_back(sample16(x0 + x, y0 + y, plane + c));
            }
        }
    }
    return out;
}

uint32_t strileCount16(TIFF *tif)
{
    return TIFFIsTiled(tif) ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
}

/* Write every strile of `l` with TIFFWriteEncodedStrip/Tile, each from a
 * buffer starting `offset` bytes into its storage, and check that the
 * caller's samples are left unchanged. */
void writeJpeg16(MemoryTiff &mem, const char *mode, const Layout16 &l,
                 size_t offset = 0)
{
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open(mode, capture.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
    const uint32_t count = strileCount16(tif.get());
    for (uint32_t i = 0; i < count; i++)
    {
        const std::vector<uint16_t> samples = strile16(l, i);
        const size_t bytes = samples.size() * sizeof(uint16_t);
        std::vector<uint8_t> storage(bytes + offset);
        std::memcpy(storage.data() + offset, samples.data(), bytes);
        const tmsize_t size = static_cast<tmsize_t>(bytes);
        const tmsize_t written =
            TIFFIsTiled(tif.get())
                ? TIFFWriteEncodedTile(tif.get(), i, storage.data() + offset,
                                       size)
                : TIFFWriteEncodedStrip(tif.get(), i, storage.data() + offset,
                                        size);
        ASSERT_EQ(written, size) << "strile " << i;
        EXPECT_EQ(std::memcmp(storage.data() + offset, samples.data(), bytes),
                  0)
            << "strile " << i << " input modified";
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

/* Read every strile back, into a buffer starting `offset` bytes into its
 * storage, and compare the samples exactly. */
void checkJpeg16(MemoryTiff &mem, const Layout16 &l, size_t offset = 0)
{
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    const uint32_t count = strileCount16(tif.get());
    for (uint32_t i = 0; i < count; i++)
    {
        const std::vector<uint16_t> expected = strile16(l, i);
        const size_t bytes = expected.size() * sizeof(uint16_t);
        std::vector<uint8_t> storage(bytes + offset, 0xA5);
        const tmsize_t size = static_cast<tmsize_t>(bytes);
        const tmsize_t read =
            TIFFIsTiled(tif.get())
                ? TIFFReadEncodedTile(tif.get(), i, storage.data() + offset,
                                      size)
                : TIFFReadEncodedStrip(tif.get(), i, storage.data() + offset,
                                       size);
        ASSERT_EQ(read, size) << "strile " << i;
        std::vector<uint16_t> actual(expected.size());
        std::memcpy(actual.data(), storage.data() + offset, bytes);
        ASSERT_EQ(actual, expected) << "strile " << i;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

/* 8x4 greyscale lossless JPEG streams written by libjpeg-turbo 3.2's
 * cjpeg -lossless 1, with 14 and 12 bits of data precision. */
constexpr uint8_t kLossless14[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01,
    0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xc3, 0x00, 0x0b,
    0x0e, 0x00, 0x04, 0x00, 0x08, 0x01, 0x01, 0x11, 0x00, 0xff, 0xc4, 0x00,
    0x17, 0x00, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x0c, 0x0a, 0x0e, 0xff, 0xda,
    0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x00, 0x00, 0xe7, 0xff, 0x00, 0xf7,
    0xd1, 0xbe, 0x8d, 0xf4, 0x6f, 0xa3, 0x7d, 0x1b, 0xe8, 0xdf, 0x45, 0x77,
    0x2b, 0xda, 0xbd, 0xab, 0xda, 0xbd, 0xab, 0xda, 0xbd, 0xab, 0xdb, 0x5d,
    0xcb, 0xf9, 0x3f, 0x93, 0xf9, 0x3f, 0x93, 0xf9, 0x70, 0xfe, 0x2f, 0xe5,
    0x5d, 0xcd, 0x3e, 0xf4, 0xfb, 0xf1, 0x3e, 0xd4, 0xfb, 0xd3, 0xef, 0x4f,
    0xbd, 0x3e, 0xff, 0x00, 0xff, 0xd9};
constexpr uint16_t kLossless14Samples[] = {
    0,    1000, 2000,  3000,  4000,  5000, 6000, 7000,  3001,  4518,  6035,
    7552, 9069, 10586, 12103, 13620, 6002, 8036, 10070, 12104, 14138, 16172,
    1822, 3856, 9003,  11554, 14105, 272,  2823, 5374,  7925,  10476};
constexpr uint8_t kLossless12[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01,
    0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xc3, 0x00, 0x0b,
    0x0c, 0x00, 0x04, 0x00, 0x08, 0x01, 0x01, 0x11, 0x00, 0xff, 0xc4, 0x00,
    0x16, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0b, 0x0c, 0x0a, 0xff, 0xda, 0x00,
    0x08, 0x01, 0x01, 0x00, 0x01, 0x00, 0x00, 0x9f, 0xff, 0x00, 0x7d, 0x1b,
    0xe8, 0xdf, 0x46, 0xfa, 0x23, 0xe7, 0xdf, 0x46, 0xfa, 0x2b, 0xb9, 0x97,
    0xb1, 0x7b, 0x57, 0xb6, 0x5e, 0xc5, 0xed, 0x5e, 0xd9, 0x7b, 0x0e, 0xe1,
    0xfc, 0xa7, 0xf1, 0x7f, 0x29, 0xfc, 0x5f, 0xca, 0x7f, 0x17, 0xf2, 0x3b,
    0x8a, 0x7d, 0xc7, 0xd8, 0x7d, 0xa9, 0xf7, 0x1f, 0x6a, 0x7d, 0xc7, 0xdb,
    0xff, 0xd9};

/* A test vector as a vector. */
template <typename T, size_t N> std::vector<T> vec(const T (&array)[N])
{
    return std::vector<T>(array, array + N);
}

/* Whether a JPEG stream contains the marker FF `code`. */
bool hasMarker(const std::vector<uint8_t> &jpeg, uint8_t code)
{
    for (size_t i = 0; i + 1 < jpeg.size(); i++)
    {
        if (jpeg[i] == 0xff && jpeg[i + 1] == code)
        {
            return true;
        }
    }
    return false;
}

/* What a JPEG stream's header markers say, up to the first SOS. */
struct JpegHeader16
{
    bool jfif = false;                  /* APP0 */
    bool adobe = false;                 /* APP14 */
    std::vector<uint8_t> componentIds;  /* SOF */
    std::vector<uint8_t> huffmanTables; /* DHT class and id bytes */
    std::vector<uint8_t> scanDcTables;  /* SOS DC table selectors */
};

JpegHeader16 parseJpegHeader16(const std::vector<uint8_t> &jpeg)
{
    JpegHeader16 h;
    size_t i = 2; /* after SOI */
    while (i + 4 <= jpeg.size() && jpeg[i] == 0xff)
    {
        const uint8_t marker = jpeg[i + 1];
        const size_t length = (static_cast<size_t>(jpeg[i + 2]) << 8) |
                              static_cast<size_t>(jpeg[i + 3]);
        const size_t body = i + 4;
        if (length < 2 || i + 2 + length > jpeg.size())
        {
            break;
        }
        if (marker == 0xe0)
        {
            h.jfif = true;
        }
        else if (marker == 0xee)
        {
            h.adobe = true;
        }
        else if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 &&
                 marker != 0xc8 && marker != 0xcc && length >= 8)
        {
            const size_t count = jpeg[body + 5];
            for (size_t c = 0; c < count && body + 6 + 3 * c < jpeg.size(); c++)
            {
                h.componentIds.push_back(jpeg[body + 6 + 3 * c]);
            }
        }
        else if (marker == 0xc4)
        {
            /* One or more tables: class/id, 16 counts, then the values */
            size_t t = body;
            while (t + 17 <= i + 2 + length)
            {
                h.huffmanTables.push_back(jpeg[t]);
                size_t values = 0;
                for (size_t k = 1; k <= 16; k++)
                {
                    values += jpeg[t + k];
                }
                t += 17 + values;
            }
        }
        else if (marker == 0xda)
        {
            const size_t count = jpeg[body];
            for (size_t c = 0; c < count && body + 2 + 2 * c < jpeg.size(); c++)
            {
                h.scanDcTables.push_back(
                    static_cast<uint8_t>(jpeg[body + 2 + 2 * c] >> 4));
            }
            break;
        }
        i += 2 + length;
    }
    return h;
}

/* The raw (compressed) bytes of strip `strip`. */
std::vector<uint8_t> rawStrip16(MemoryTiff &mem, uint32_t strip)
{
    TiffPtr tif = adopt(mem.open("r"));
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    const tmsize_t rawSize = TIFFRawStripSize(tif.get(), strip);
    EXPECT_GT(rawSize, 0);
    if (rawSize <= 0)
    {
        return {};
    }
    std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
    EXPECT_EQ(TIFFReadRawStrip(tif.get(), strip, raw.data(), rawSize), rawSize);
    return raw;
}

/* Write one strile of `l` (which must have a single strile). */
void writeOneStrip16(TIFF *tif, const Layout16 &l)
{
    std::vector<uint16_t> samples = strile16(l, 0);
    const tmsize_t size = static_cast<tmsize_t>(samples.size()) *
                          static_cast<tmsize_t>(sizeof(uint16_t));
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, samples.data(), size), size);
}

} // namespace

TEST_F(Jpeg, Jpeg16GreyStripsRoundTripExactly)
{
    /* 5-row strips: a lossless MCU is one sample, so RowsPerStrip need
     * not be a multiple of 8 as it must be for lossy JPEG. */
    const Layout16 l = {37, 21, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG,
                        5,  0,  0};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l));
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l));
}

TEST_F(Jpeg, Jpeg16RgbTilesRoundTripExactly)
{
    /* Edge tiles are partly outside the image. */
    const Layout16 l = {40, 35, 3, PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG,
                        0,  16, 16};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l));
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l));
}

TEST_F(Jpeg, Jpeg16SeparatePlanesRoundTripExactly)
{
    const Layout16 l = {24, 20, 3, PHOTOMETRIC_RGB, PLANARCONFIG_SEPARATE,
                        8,  0,  0};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l));
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l));
}

TEST_F(Jpeg, Jpeg16UnsubsampledYcbcrRoundTripsExactly)
{
    /* YCbCr without subsampling is coded as stored, with no conversion */
    const Layout16 l = {16, 16, 3, PHOTOMETRIC_YCBCR, PLANARCONFIG_CONTIG,
                        16, 0,  0};
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TiffPtr tif = adopt(mem.open("w", capture.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
        ASSERT_NO_FATAL_FAILURE(writeOneStrip16(tif.get(), l));
        EXPECT_TRUE(capture.errors().empty());
    }
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l));
}

TEST_F(Jpeg, Jpeg16SeparateYcbcrRoundTripsExactly)
{
    /* Each plane is a separate one-component stream.  The lossy codec
     * codes the chroma planes with the second Huffman table, which
     * libjpeg-turbo does not select in a lossless SOS marker (see
     * libjpeg-turbo #952): every plane must use table 0. */
    const Layout16 l = {21, 10, 3, PHOTOMETRIC_YCBCR, PLANARCONFIG_SEPARATE,
                        10, 0,  0};
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TiffPtr tif = adopt(mem.open("w", capture.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
        for (uint32_t i = 0; i < 3; i++)
        {
            std::vector<uint16_t> samples = strile16(l, i);
            const tmsize_t size = static_cast<tmsize_t>(samples.size()) *
                                  static_cast<tmsize_t>(sizeof(uint16_t));
            ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), i, samples.data(), size),
                      size)
                << "plane " << i;
        }
        EXPECT_TRUE(capture.errors().empty());
    }
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l));
    for (uint32_t i = 0; i < 3; i++)
    {
        const JpegHeader16 h = parseJpegHeader16(rawStrip16(mem, i));
        EXPECT_EQ(h.huffmanTables, std::vector<uint8_t>{0x00}) << "plane " << i;
        EXPECT_EQ(h.scanDcTables, std::vector<uint8_t>{0}) << "plane " << i;
    }
}

TEST_F(Jpeg, Jpeg16ColourSpaceMarkers)
{
    /* In lossless mode libjpeg-turbo writes the marker of the JPEG colour
     * space: an Adobe marker and 'R', 'G', 'B' component ids for RGB, so
     * that other decoders recognise it.  YCbCr and greyscale are coded
     * with no colour space (to avoid libjpeg-turbo #952), so with neither
     * a JFIF nor an Adobe marker. */
    {
        const Layout16 l = {8, 4, 3, PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG,
                            4, 0, 0};
        MemoryTiff mem;
        ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l));
        const JpegHeader16 h = parseJpegHeader16(rawStrip16(mem, 0));
        EXPECT_TRUE(h.adobe);
        EXPECT_FALSE(h.jfif);
        EXPECT_EQ(h.componentIds, (std::vector<uint8_t>{'R', 'G', 'B'}));
        EXPECT_EQ(h.huffmanTables, std::vector<uint8_t>{0x00});
    }
    {
        const Layout16 l = {8, 4, 3, PHOTOMETRIC_YCBCR, PLANARCONFIG_CONTIG,
                            4, 0, 0};
        MemoryTiff mem;
        {
            ErrorCapture capture;
            TiffPtr tif = adopt(mem.open("w", capture.options()));
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 1, 1),
                      1);
            ASSERT_NO_FATAL_FAILURE(writeOneStrip16(tif.get(), l));
            EXPECT_TRUE(capture.errors().empty());
        }
        const JpegHeader16 h = parseJpegHeader16(rawStrip16(mem, 0));
        EXPECT_FALSE(h.adobe);
        EXPECT_FALSE(h.jfif);
        EXPECT_EQ(h.huffmanTables, std::vector<uint8_t>{0x00});
        EXPECT_EQ(h.scanDcTables, (std::vector<uint8_t>{0, 0, 0}));
    }
    {
        const Layout16 l = {
            8, 4, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG, 4, 0, 0};
        MemoryTiff mem;
        ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l));
        const JpegHeader16 h = parseJpegHeader16(rawStrip16(mem, 0));
        EXPECT_FALSE(h.adobe);
        EXPECT_FALSE(h.jfif);
    }
}

TEST_F(Jpeg, Jpeg16BigEndianFileRoundTripsExactly)
{
    /* Samples go to libjpeg in native byte order whatever the file's byte
     * order, and the caller's buffer is not byte-swapped. */
    const Layout16 l = {19, 12, 3, PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG,
                        4,  0,  0};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "wb", l));
    ASSERT_EQ(mem.data().at(0), 'M');
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l));
}

TEST_F(Jpeg, Jpeg16MisalignedBuffersRoundTripExactly)
{
    /* Caller buffers need not be aligned for 16-bit samples */
    const Layout16 l = {13, 9, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG,
                        9,  0, 0};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l, 1));
    ASSERT_NO_FATAL_FAILURE(checkJpeg16(mem, l, 1));
}

TEST_F(Jpeg, Jpeg16ScanlineRoundTripExactly)
{
    constexpr uint32_t kWidth = 11;
    constexpr uint32_t kLength = 7;
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TiffPtr tif = adopt(mem.open("w", capture.options()));
        ASSERT_NE(tif, nullptr);
        const Layout16 l = {
            kWidth, kLength, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG,
            3,      0,       0};
        ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
        for (uint32_t y = 0; y < kLength; y++)
        {
            std::vector<uint16_t> row(kWidth);
            for (uint32_t x = 0; x < kWidth; x++)
            {
                row[x] = sample16(x, y, 0);
            }
            ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1) << y;
        }
        EXPECT_TRUE(capture.errors().empty());
    }
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t y = 0; y < kLength; y++)
    {
        std::vector<uint16_t> row(kWidth);
        ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), y, 0), 1) << y;
        for (uint32_t x = 0; x < kWidth; x++)
        {
            ASSERT_EQ(row[x], sample16(x, y, 0)) << x << "," << y;
        }
    }
    EXPECT_TRUE(capture.errors().empty());
}

TEST_F(Jpeg, Jpeg16StripsAreLosslessWithoutJpegTables)
{
    /* Each strip is a complete lossless (SOF3) stream with its own Huffman
     * tables and no quantisation tables, so no JPEGTables are written. */
    const Layout16 l = {16, 8, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG,
                        8,  0, 0};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeJpeg16(mem, "w", l));
    {
        TiffPtr tif = adopt(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        uint32_t count = 0;
        void *tables = nullptr;
        EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEGTABLES, &count, &tables),
                  0);
    }
    const std::vector<uint8_t> raw = rawStrip0(mem);
    ASSERT_GE(raw.size(), 2u);
    EXPECT_EQ(raw[0], 0xff);
    EXPECT_EQ(raw[1], 0xd8);
    EXPECT_TRUE(hasMarker(raw, 0xc3)) << "no SOF3";
    EXPECT_TRUE(hasMarker(raw, 0xc4)) << "no DHT";
    EXPECT_FALSE(hasMarker(raw, 0xdb)) << "unexpected DQT";
    EXPECT_FALSE(hasMarker(raw, 0xe0)) << "unexpected JFIF APP0";
}

TEST_F(Jpeg, Jpeg16FourteenBitStream)
{
    /* DNG writers may code fewer significant bits than BitsPerSample.
     * libjpeg-turbo 3.1 decodes 13- to 15-bit data with the 16-bit
     * interface; 3.0 rejects it when reading the JPEG header. */
    const std::vector<uint8_t> strip = vec(kLossless14);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 8, 4, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    const std::vector<uint16_t> expected = vec(kLossless14Samples);
    std::vector<uint16_t> out(expected.size());
    const tmsize_t size = static_cast<tmsize_t>(out.size()) *
                          static_cast<tmsize_t>(sizeof(uint16_t));
#ifdef TIFFTEST_HAVE_JPEG16_ANY_PRECISION
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), size), size);
    EXPECT_EQ(out, expected);
    EXPECT_TRUE(capture.errors().empty());
#else
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), size),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain("precision"));
#endif
}

/*
 * A 16-bit lossless RGB stream whose components are in separate scans, so
 * that libjpeg buffers the samples of the whole image.  Every difference is
 * zero, which makes every sample the initial prediction, 32768.
 */
static std::vector<uint8_t> multiScanLosslessStream(uint16_t width,
                                                    uint16_t height)
{
    const uint8_t start[] = {
        0xFF,
        0xD8,
        0xFF,
        0xC3, /* SOF3: lossless */
        0x00,
        0x11,
        16,
        static_cast<uint8_t>(height >> 8),
        static_cast<uint8_t>(height & 0xFF),
        static_cast<uint8_t>(width >> 8),
        static_cast<uint8_t>(width & 0xFF),
        3,
        /* identifier, sampling factors and quantisation table */
        1,
        0x11,
        0,
        2,
        0x11,
        0,
        3,
        0x11,
        0,
        /* Huffman table 0: one code of one bit, for category 0 */
        0xFF,
        0xC4,
        0x00,
        0x14,
        0x00,
        1,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
    };
    constexpr size_t kSos = 10;
    /* one bit for each sample */
    const size_t scanData = (static_cast<size_t>(width) * height + 7) / 8;
    std::vector<uint8_t> s(sizeof(start) + 3 * (kSos + scanData) + 2, 0);
    auto out = std::copy(std::begin(start), std::end(start), s.begin());
    for (uint8_t id = 1; id <= 3; ++id)
    {
        /* one component, predictor 1, no point transform */
        const uint8_t sos[kSos] = {0xFF, 0xDA, 0x00, 0x08, 1,
                                   id,   0x00, 1,    0,    0};
        out = std::copy(std::begin(sos), std::end(sos), out);
        out += static_cast<std::ptrdiff_t>(scanData);
    }
    *out++ = 0xFF;
    *out = 0xD9;
    return s;
}

TEST_F(Jpeg, Jpeg16MultiScanMemoryIsEstimatedInSamples)
{
    /* In lossless mode, libjpeg buffers samples, not blocks of coefficients:
     * 128 KiB for each component of a 256x256 image. */
    constexpr uint16_t kDim = 256;
    const std::vector<uint8_t> strip = multiScanLosslessStream(kDim, kDim);
    MemoryTiff mem;
    buildJpegFile(mem, strip, kDim, kDim, 3, PHOTOMETRIC_RGB,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_EQ(expected.size(), static_cast<size_t>(kDim) * kDim * 3 * 2)
        << errors;
    uint16_t sample = 0;
    std::memcpy(&sample, expected.data(), sizeof(sample));
    EXPECT_EQ(sample, 32768);

    EXPECT_TRUE(readStrip0Limited(mem, {512 * kKiB, 2 * kMiB}, errors) ==
                expected)
        << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {100 * kKiB, 0}, errors).empty());
    EXPECT_NE(errors.find("allocate about 131136 bytes at once"),
              std::string::npos)
        << errors;
}

TEST_F(Jpeg, Jpeg16MultiScanMemoryCountsAlignedRows)
{
    /* libjpeg-turbo aligns each row of samples, to 64 bytes in a build with
     * SIMD: 33 samples take 128 bytes, not 66, so each component of a 33x1024
     * image takes 128 KiB. */
    const std::vector<uint8_t> strip = multiScanLosslessStream(33, 1024);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 33, 1024, 3, PHOTOMETRIC_RGB,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {100 * kKiB, 0}, errors).empty());
    EXPECT_NE(errors.find("allocate about 131136 bytes at once"),
              std::string::npos)
        << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {512 * kKiB, 2 * kMiB}, errors) ==
                expected)
        << errors;
}

TEST_F(Jpeg, Jpeg16MultiScanMemoryCountsRowPointers)
{
    /* libjpeg also allocates a pointer for each row.  For a 1x32768 image,
     * the aligned rows take 2 MiB for each component, and the pointers
     * another 128 KiB, or 256 KiB with 64-bit pointers.  With 1 MiB for
     * working memory, that is more than 7.25 MiB; without the pointers, it
     * would be less. */
    const std::vector<uint8_t> strip = multiScanLosslessStream(1, 32768);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 1, 32768, 3, PHOTOMETRIC_RGB,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;
    EXPECT_TRUE(
        readStrip0Limited(mem, {0, 7 * kMiB + 256 * kKiB}, errors).empty());
    EXPECT_NE(errors.find("cumulated byte limit"), std::string::npos) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 8 * kMiB}, errors) == expected)
        << errors;
}

TEST_F(Jpeg, Jpeg16WideMultiScanMemoryCountsPredictorRows)
{
    /* For each component, libjpeg-turbo also allocates two rows of 4-byte
     * differences.  For a 65500x16 image, they take 1.5 MiB, and all of its
     * memory 8998569 bytes, as measured with version 3.2.1. */
    const std::vector<uint8_t> strip = multiScanLosslessStream(65500, 16);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 65500, 16, 3, PHOTOMETRIC_RGB,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    std::string errors;
    const std::vector<uint8_t> expected =
        readStrip0Limited(mem, {0, 0}, errors);
    ASSERT_FALSE(expected.empty()) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 8 * kMiB}, errors).empty());
    EXPECT_NE(errors.find("cumulated byte limit"), std::string::npos) << errors;
    EXPECT_TRUE(readStrip0Limited(mem, {0, 16 * kMiB}, errors) == expected)
        << errors;
}

TEST_F(Jpeg, Jpeg16MultiScanStreamTallerThanTheImageIsRejected)
{
    /* An MCU of a lossless stream is one row high, not eight, so the image
     * length is not rounded up: a stream one row taller than the image is
     * not a last strip padded to a whole MCU row. */
    constexpr uint16_t kWidth = 16;
    constexpr uint16_t kLength = 12;
    std::string errors;
    for (const uint16_t height : {kLength, static_cast<uint16_t>(kLength + 1),
                                  static_cast<uint16_t>(16)})
    {
        SCOPED_TRACE(height);
        const std::vector<uint8_t> strip =
            multiScanLosslessStream(kWidth, height);
        MemoryTiff mem;
        buildJpegFile(mem, strip, kWidth, kLength, 3, PHOTOMETRIC_RGB,
                      static_cast<uint32_t>(strip.size()), nullptr, {}, 16, 32);
        const bool decoded = !readStrip0Limited(mem, {0, 0}, errors).empty();
        EXPECT_EQ(decoded, height == kLength) << errors;
        EXPECT_EQ(errors.find("JPEG strip/tile size exceeds expected "
                              "dimensions") != std::string::npos,
                  height != kLength)
            << errors;
    }
}

TEST_F(Jpeg, Jpeg16TwelveBitStreamIsRejected)
{
    /* 9- to 12-bit data would need the 12-bit interface */
    const std::vector<uint8_t> strip = vec(kLossless12);
    MemoryTiff mem;
    buildJpegFile(mem, strip, 8, 4, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint16_t> out(32, 0xA5A5);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), 64),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain("Improper JPEG data precision"));
}

TEST_F(Jpeg, Jpeg16LossyStreamIsRejected)
{
    /* An 8-bit baseline stream in a 16-bit image */
    constexpr uint32_t kDim = 16;
    MemoryTiff lossy;
    writeGreyJpeg(lossy, "w", kDim, kDim, kDim, greyRamp(kDim, kDim), -1, 0);
    const std::vector<uint8_t> strip = rawStrip0(lossy);
    MemoryTiff mem;
    buildJpegFile(mem, strip, kDim, kDim, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint16_t> out(static_cast<size_t>(kDim) * kDim);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(),
                                   static_cast<tmsize_t>(out.size()) * 2),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain("Improper JPEG data precision"));
}

TEST_F(Jpeg, Jpeg16ColourConversionIsRejected)
{
    /* Lossless JPEG has no colour conversion: RGB data cannot be written
     * as YCbCr, nor YCbCr data read as RGB. */
    const Layout16 l = {16, 8, 3, PHOTOMETRIC_YCBCR, PLANARCONFIG_CONTIG,
                        8,  0, 0};
    {
        MemoryTiff mem;
        ErrorCapture capture;
        TiffPtr tif = adopt(mem.open("w", capture.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
        ASSERT_EQ(
            TIFFSetField(tif.get(), TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
            1);
        std::vector<uint16_t> samples = strile16(l, 0);
        const tmsize_t size = static_cast<tmsize_t>(samples.size()) *
                              static_cast<tmsize_t>(sizeof(uint16_t));
        EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, samples.data(), size),
                  static_cast<tmsize_t>(-1));
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "JPEGPreEncode",
                           {"conversion", "16-bit"}));
    }
    MemoryTiff mem;
    {
        TiffPtr tif = adopt(mem.open("w"));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
        ASSERT_NO_FATAL_FAILURE(writeOneStrip16(tif.get(), l));
    }
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
              1);
    const tmsize_t size = TIFFStripSize(tif.get());
    ASSERT_GT(size, 0);
    std::vector<uint8_t> out(static_cast<size_t>(size));
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), size),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "JPEGPreDecode", {"conversion", "16-bit"}));
}

TEST_F(Jpeg, Jpeg16SubsampledYcbcrIsRejected)
{
    const Layout16 l = {16, 16, 3, PHOTOMETRIC_YCBCR, PLANARCONFIG_CONTIG,
                        16, 0,  0};
    MemoryTiff mem;
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("w", capture.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
    const tmsize_t size = TIFFStripSize(tif.get());
    ASSERT_GT(size, 0);
    std::vector<uint8_t> buf(static_cast<size_t>(size));
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, buf.data(), size),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "JPEGPreEncode", {"Subsampled", "16-bit"}));
}

TEST_F(Jpeg, Jpeg16And8BitDirectoriesShareOneHandle)
{
    /* Moving between directories selects the matching sample precision */
    constexpr uint32_t kDim = 16;
    const Layout16 l = {
        kDim, kDim, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG, kDim, 0, 0};
    std::vector<uint8_t> grey = greyRamp(kDim, kDim);
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TiffPtr tif = adopt(mem.open("w", capture.options()));
        ASSERT_NE(tif, nullptr);
        for (int dir = 0; dir < 3; dir++)
        {
            if (dir == 1)
            {
                ASSERT_NO_FATAL_FAILURE(
                    setGreyFields(tif.get(), kDim, kDim, kDim));
                ASSERT_EQ(
                    TIFFWriteEncodedStrip(tif.get(), 0, grey.data(),
                                          static_cast<tmsize_t>(grey.size())),
                    static_cast<tmsize_t>(grey.size()));
            }
            else
            {
                ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), l));
                ASSERT_NO_FATAL_FAILURE(writeOneStrip16(tif.get(), l));
            }
            ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
        }
        EXPECT_TRUE(capture.errors().empty());
    }
    const std::vector<uint8_t> expectedGrey = greyRamp(kDim, kDim);
    const std::vector<uint16_t> expected16 = strile16(l, 0);
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    for (tdir_t dir : {0, 1, 2, 1, 0})
    {
        ASSERT_EQ(TIFFSetDirectory(tif.get(), dir), 1);
        if (dir == 1)
        {
            std::vector<uint8_t> out(expectedGrey.size());
            ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(),
                                           static_cast<tmsize_t>(out.size())),
                      static_cast<tmsize_t>(out.size()));
            EXPECT_LE(maxAbsDiff(out, expectedGrey), kGreyTolerance) << dir;
        }
        else
        {
            std::vector<uint16_t> out(expected16.size());
            const tmsize_t size = static_cast<tmsize_t>(out.size()) *
                                  static_cast<tmsize_t>(sizeof(uint16_t));
            ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), size),
                      size);
            EXPECT_EQ(out, expected16) << dir;
        }
    }
    EXPECT_TRUE(capture.errors().empty());
}

#else /* !TIFFTEST_HAVE_JPEG16 */

TEST_F(Jpeg, SixteenBitSamplesAreRejected)
{
    /* Without libjpeg-turbo 3.0, the codec supports the JPEG library's
     * sample width (8, and 12 in dual-mode builds), never 16. */
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, 16, 16, 16);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16), 1);
    std::vector<uint16_t> pixels(16 * 16, 0x1234);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif, 0, pixels.data(),
                                    static_cast<tmsize_t>(pixels.size()) * 2),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "JPEGSetupEncode",
               {"BitsPerSample 16", "not allowed", "libjpeg-turbo 3.0"}));
    TIFFClose(tif);
}

TEST_F(Jpeg, SixteenBitStreamsAreNotDecoded)
{
    /* Diagnosed by libtiff before libjpeg parses the stream, which a
     * libjpeg without lossless support would reject as an unsupported
     * process */
    const std::vector<uint8_t> strip = {0xff, 0xd8, 0xff, 0xd9};
    MemoryTiff mem;
    buildJpegFile(mem, strip, 8, 4, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), nullptr, {}, 16);
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint16_t> out(32);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), 64),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "JPEGPreDecode",
                       {"16-bit JPEG is not supported", "libjpeg-turbo 3.0"}));
}

#endif /* TIFFTEST_HAVE_JPEG16 */

/*
 * FillOrder=2 (LSB2MSB) JPEG data.
 *
 * RFC 2301 (TIFF-FX) allows FillOrder 1 or 2 for JPEG data and requires
 * readers to accept both bit orders; the TIFF-FX conformance image
 * m11x_02x.tif stores its JPEG layers bit-reversed.  libtiff itself (and
 * tiffcp -f lsb2msb) writes FillOrder=2 with JPEG data in normal order,
 * so the bit order has to be taken from the data: a JPEG stream starts
 * with SOI (FF D8), which reads FF 1B when bit-reversed.
 */
namespace
{

/* Bit-reverse, in the memory image of the file, the strile data of
 * directory `dir` and, if `tables` is true, its JPEGTables value. */
void reverseJpegData(MemoryTiff &mem, tdir_t dir, bool tables)
{
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    std::vector<uint8_t> jpegTables;
    {
        TIFF *tif = mem.open("r");
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetDirectory(tif, dir), 1);
        for (uint32_t s = 0; s < TIFFNumberOfStrips(tif); s++)
        {
            ranges.emplace_back(TIFFGetStrileOffset(tif, s),
                                TIFFGetStrileByteCount(tif, s));
        }
        uint32_t count = 0;
        void *data = nullptr;
        if (tables && TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &data))
        {
            const uint8_t *p = static_cast<const uint8_t *>(data);
            jpegTables.assign(p, p + count);
        }
        TIFFClose(tif);
    }
    std::vector<uint8_t> &bytes = mem.data();
    if (tables)
    {
        ASSERT_GT(jpegTables.size(), 2u);
        auto it = std::search(bytes.begin(), bytes.end(), jpegTables.begin(),
                              jpegTables.end());
        ASSERT_NE(it, bytes.end());
        TIFFReverseBits(&*it, static_cast<tmsize_t>(jpegTables.size()));
    }
    for (const auto &r : ranges)
    {
        ASSERT_LE(r.first + r.second, bytes.size());
        ASSERT_EQ(bytes[r.first], 0xff);
        ASSERT_EQ(bytes[r.first + 1], 0xd8);
        TIFFReverseBits(&bytes[r.first], static_cast<tmsize_t>(r.second));
    }
}

/* Decode every strip of directory `dir` with TIFFReadEncodedStrip,
 * expecting no diagnostics. */
std::vector<uint8_t> decodeStrips(MemoryTiff &mem, const char *mode,
                                  tdir_t dir = 0, bool rgb = false)
{
    ErrorCapture capture;
    TIFF *tif = mem.open(mode, capture.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    EXPECT_EQ(TIFFSetDirectory(tif, dir), 1);
    if (rgb)
    {
        EXPECT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
                  1);
    }
    const tmsize_t stripSize = TIFFStripSize(tif);
    std::vector<uint8_t> out;
    std::vector<uint8_t> buf(static_cast<size_t>(stripSize));
    for (uint32_t s = 0; s < TIFFNumberOfStrips(tif); s++)
    {
        const tmsize_t n = TIFFReadEncodedStrip(tif, s, buf.data(), stripSize);
        EXPECT_GT(n, 0) << "strip " << s;
        if (n <= 0)
        {
            break;
        }
        out.insert(out.end(), buf.begin(), buf.begin() + n);
    }
    for (const auto &e : capture.errors())
    {
        ADD_FAILURE() << "unexpected error: " << e;
    }
    for (const auto &w : capture.warnings())
    {
        ADD_FAILURE() << "unexpected warning: " << w;
    }
    TIFFClose(tif);
    return out;
}

/* Write a two-strip greyscale JPEG file tagged FillOrder=2. */
void writeLsbGreyJpeg(MemoryTiff &mem, int tablesMode)
{
    constexpr uint32_t kDim = 32;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    setGreyFields(tif, kDim, kDim, 16);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_LSB2MSB), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, tablesMode), 1);
    for (uint32_t y = 0; y < kDim; y++)
    {
        ASSERT_EQ(TIFFWriteScanline(tif,
                                    const_cast<uint8_t *>(
                                        &pixels[static_cast<size_t>(y) * kDim]),
                                    y, 0),
                  1)
            << y;
    }
    TIFFClose(tif);
}

} // namespace

TEST_F(Jpeg, FillOrderLsbIsNotAppliedWhenWriting)
{
    /* The JPEG encoder never bit-reverses its output, so FillOrder=2
     * files written by libtiff hold JPEG data in normal order, and they
     * keep reading back. */
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeLsbGreyJpeg(mem, 0));
    const std::vector<uint8_t> raw = rawStrip0(mem);
    ASSERT_GE(raw.size(), 2u);
    EXPECT_EQ(raw[0], 0xff);
    EXPECT_EQ(raw[1], 0xd8);
    EXPECT_LE(maxAbsDiff(decodeStrips(mem, "r"), greyRamp(32, 32)),
              kGreyTolerance);
}

namespace
{

class JpegFillOrder : public Jpeg,
                      public ::testing::WithParamInterface<const char *>
{
};

} // namespace

TEST_P(JpegFillOrder, BitReversedStripsAndTablesDecode)
{
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(
        writeLsbGreyJpeg(mem, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF));
    const std::vector<uint8_t> expected = decodeStrips(mem, GetParam());
    ASSERT_FALSE(expected.empty());
    ASSERT_NO_FATAL_FAILURE(reverseJpegData(mem, 0, true));
    EXPECT_EQ(decodeStrips(mem, GetParam()), expected);
}

TEST_P(JpegFillOrder, BitReversedStripsWithoutTablesDecode)
{
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeLsbGreyJpeg(mem, 0));
    const std::vector<uint8_t> expected = decodeStrips(mem, GetParam());
    ASSERT_FALSE(expected.empty());
    ASSERT_NO_FATAL_FAILURE(reverseJpegData(mem, 0, false));
    EXPECT_EQ(decodeStrips(mem, GetParam()), expected);
}

/* "r" reads strips through the memory mapping, "rm" with reads; "rL"
 * asks for LSB-first caller data, which does not touch byte-aligned
 * JPEG samples and must not disturb the stored-order detection (#1179). */
INSTANTIATE_TEST_SUITE_P(MappedAndUnmapped, JpegFillOrder,
                         ::testing::Values("r", "rm", "rL"));

TEST_F(Jpeg, LsbOpenModeDoesNotChangeTheData)
{
    /* The 'L' open-mode flag gives the caller's bit order for data packed
     * more than one sample to the byte.  JPEG samples are byte-aligned, so
     * it changes nothing in either direction (#1179). */
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(
        writeGreyJpeg(mem, "w", 32, 32, 16, greyRamp(32, 32)));
    const std::vector<uint8_t> expected = decodeStrips(mem, "r");
    ASSERT_FALSE(expected.empty());
    EXPECT_EQ(decodeStrips(mem, "rL"), expected);

    MemoryTiff lsb;
    ASSERT_NO_FATAL_FAILURE(
        writeGreyJpeg(lsb, "wL", 32, 32, 16, greyRamp(32, 32)));
    EXPECT_EQ(rawStrip0(lsb), rawStrip0(mem));
    EXPECT_EQ(decodeStrips(lsb, "r"), expected);
}

TEST_F(Jpeg, FillOrderLsbBitOrderIsDecidedPerDirectory)
{
    /* Directory 0 is bit-reversed and directory 1 is not; both are
     * tagged FillOrder=2. */
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    MemoryTiff mem;
    {
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        for (int dir = 0; dir < 2; dir++)
        {
            setGreyFields(tif, kDim, kDim, kDim);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_LSB2MSB),
                      1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, 0), 1);
            ASSERT_EQ(TIFFWriteEncodedStrip(
                          tif, 0, const_cast<uint8_t *>(pixels.data()),
                          static_cast<tmsize_t>(pixels.size())),
                      static_cast<tmsize_t>(pixels.size()));
            ASSERT_EQ(TIFFWriteDirectory(tif), 1);
        }
        TIFFClose(tif);
    }
    const std::vector<uint8_t> expected = decodeStrips(mem, "r", 0);
    ASSERT_FALSE(expected.empty());
    ASSERT_EQ(decodeStrips(mem, "r", 1), expected);
    ASSERT_NO_FATAL_FAILURE(reverseJpegData(mem, 0, false));

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(expected.size());
    const tmsize_t size = static_cast<tmsize_t>(buf.size());
    for (const tdir_t dir : {0, 1, 0})
    {
        ASSERT_EQ(TIFFSetDirectory(tif, dir), 1);
        std::fill(buf.begin(), buf.end(), 0);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), size), size)
            << "directory " << dir;
        EXPECT_EQ(buf, expected) << "directory " << dir;
    }
    EXPECT_TRUE(capture.errors().empty());
    TIFFClose(tif);
}

TEST_F(Jpeg, FillOrderLsbBitReversedSubsampledYcbcrDecodes)
{
    /* Without a YCbCrSubsampling tag, the subsampling probe reads the
     * first strip itself and must see the marker segments in normal bit
     * order too, or it warns that the data is corrupt. */
    constexpr uint32_t kWidth = 32;
    constexpr uint32_t kLength = 32;
    const std::vector<uint8_t> rgb = rgbRamp(kWidth, kLength);
    MemoryTiff mem;
    {
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kLength), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 16), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_LSB2MSB), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
                  1);
        for (uint32_t y = 0; y < kLength; y++)
        {
            ASSERT_EQ(TIFFWriteScanline(
                          tif,
                          const_cast<uint8_t *>(
                              &rgb[static_cast<size_t>(y) * kWidth * 3]),
                          y, 0),
                      1)
                << y;
        }
        TIFFClose(tif);
    }
    {
        TIFF *tif = mem.open("r+");
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFUnsetField(tif, TIFFTAG_YCBCRSUBSAMPLING), 1);
        ASSERT_EQ(TIFFRewriteDirectory(tif), 1);
        TIFFClose(tif);
    }
    const std::vector<uint8_t> expected = decodeStrips(mem, "r", 0, true);
    ASSERT_FALSE(expected.empty());
    ASSERT_NO_FATAL_FAILURE(reverseJpegData(mem, 0, true));
    EXPECT_EQ(decodeStrips(mem, "r", 0, true), expected);
}

#ifdef TIFFTEST_HAVE_JPEG12
TEST_F(Jpeg, FillOrderLsbBitReversed12BitDecodes)
{
    /* Twelve-bit directories switch to the 12-bit codec after the first
     * strip has been read; every strip must still be bit-reversed. */
    MemoryTiff mem;
    ErrorCapture cap;
    ASSERT_NO_FATAL_FAILURE(writeJpeg12File(mem, cap, 32, 16));
    {
        TIFF *tif = mem.open("r+");
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_LSB2MSB), 1);
        ASSERT_EQ(TIFFRewriteDirectory(tif), 1);
        TIFFClose(tif);
    }
    const std::vector<uint8_t> expected = decodeStrips(mem, "r");
    ASSERT_FALSE(expected.empty());
    ASSERT_NO_FATAL_FAILURE(reverseJpegData(mem, 0, true));
    EXPECT_EQ(decodeStrips(mem, "r"), expected);
}
#endif /* TIFFTEST_HAVE_JPEG12 */

/* ported from test/test_jpeg_upsampled_dir_switch.c
 *
 * Selecting JPEGCOLORMODE_RGB on a YCbCr JPEG directory must not change
 * the strip size computed for another YCbCr directory of the file. */
TEST_F(Jpeg, UpsampledModeDoesNotLeakAcrossDirectories)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    constexpr int kW = 16;
    constexpr int kH = 16;
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        for (const uint16_t compression :
             {(uint16_t)COMPRESSION_LZW, (uint16_t)COMPRESSION_JPEG})
        {
            /* 2x2 subsampled YCbCr: 4 Y + Cb + Cr per 2x2 block. */
            unsigned char buf[(kW / 2) * (kH / 2) * 6];
            memset(buf, 0x80, sizeof(buf));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kW), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kH), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
            ASSERT_EQ(
                TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR),
                      1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kH), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, compression), 1);
            if (compression == COMPRESSION_JPEG)
            {
                unsigned char rgb[kW * 3];
                ASSERT_EQ(
                    TIFFSetField(t, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
                    1);
                memset(rgb, 0x80, sizeof(rgb));
                for (int row = 0; row < kH; row++)
                {
                    ASSERT_EQ(TIFFWriteScanline(t, rgb, (uint32_t)row, 0), 1);
                }
            }
            else
            {
                ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, buf, sizeof(buf)),
                          (tmsize_t)sizeof(buf));
            }
            ASSERT_EQ(TIFFWriteDirectory(t), 1);
        }
    }

    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    const tmsize_t sizeBefore = TIFFStripSize(t);
    ASSERT_EQ(TIFFSetDirectory(t, 1), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    ASSERT_EQ(TIFFSetDirectory(t, 0), 1);
    EXPECT_EQ(TIFFStripSize(t), sizeBefore)
        << "TIFFStripSize() of directory 0 changed after visiting "
           "directory 1";
}

/* ported from test/test_jpeg_separate_short_scanline.c
 *
 * TIFFReadScanline() must fill the whole scanline when it reports
 * success.  The test image is a 10x10 YCbCr JPEG-in-TIFF with 2x2
 * subsampling and separate planes: the chroma planes are stored
 * downsampled (5 samples per row) while TIFFScanlineSize() is 10 bytes,
 * and the decoder used to return success leaving half the scanline
 * uninitialized.  Checked value-based with two pre-fill patterns. */

namespace
{

/* 10x10, YCbCr, 2x2 subsampling, 3 samples/pixel, planar separate. */
const unsigned char kJpegPlanarImage[] = {
    0x49, 0x49, 0x2a, 0x00, 0x8a, 0x00, 0x00, 0x00, 0xff, 0xd8, 0xff, 0xc0,
    0x00, 0x0b, 0x08, 0x00, 0x0a, 0x00, 0x0a, 0x01, 0x00, 0x11, 0x00, 0xff,
    0xda, 0x00, 0x08, 0x01, 0x00, 0x00, 0x00, 0x3f, 0x00, 0xf2, 0x7f, 0xec,
    0x69, 0x24, 0xdf, 0xbc, 0xbb, 0x6f, 0x6d, 0xef, 0x93, 0x9d, 0xcd, 0xcf,
    0x27, 0xd4, 0xf2, 0x7f, 0x33, 0x4f, 0xfe, 0xc1, 0xff, 0x00, 0x62, 0xbb,
    0x04, 0x55, 0xfe, 0xe8, 0xfc, 0xaa, 0x6d, 0xab, 0xfd, 0xd1, 0xf9, 0x57,
    0xff, 0xd9, 0xff, 0xd8, 0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x05, 0x00,
    0x05, 0x01, 0x01, 0x11, 0x01, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x11,
    0x00, 0x3f, 0x00, 0xc5, 0x61, 0x20, 0x7f, 0xff, 0xd9, 0xff, 0xd8, 0xff,
    0xc0, 0x00, 0x0b, 0x08, 0x00, 0x05, 0x00, 0x05, 0x01, 0x02, 0x11, 0x01,
    0xff, 0xda, 0x00, 0x08, 0x01, 0x02, 0x11, 0x00, 0x3f, 0x00, 0xfd, 0x2d,
    0x61, 0x20, 0x7f, 0xff, 0xd9, 0x00, 0x0e, 0x00, 0x00, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x01, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x02, 0x01, 0x03, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x38, 0x01, 0x00, 0x00, 0x03, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x11, 0x01, 0x04, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x44, 0x01, 0x00, 0x00, 0x12, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x15, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x16, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x0b, 0x00, 0x00, 0x00, 0x17, 0x01, 0x03, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x3e, 0x01, 0x00, 0x00, 0x1c, 0x01, 0x03, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x5b, 0x01, 0x07, 0x00,
    0x3e, 0x02, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x12, 0x02, 0x03, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x14, 0x02, 0x05, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x50, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x08, 0x00, 0x08, 0x00, 0x42, 0x00, 0x1f, 0x00, 0x20, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x4a, 0x00, 0x00, 0x00, 0x69, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0xff, 0xd8, 0xff, 0xdb, 0x00, 0x43, 0x00, 0x08, 0x06, 0x06, 0x07, 0x06,
    0x05, 0x08, 0x07, 0x07, 0x07, 0x09, 0x09, 0x08, 0x0a, 0x0c, 0x14, 0x0d,
    0x0c, 0x0b, 0x0b, 0x0c, 0x19, 0x12, 0x13, 0x0f, 0x14, 0x1d, 0x1a, 0x1f,
    0x1e, 0x1d, 0x1a, 0x1c, 0x1c, 0x20, 0x24, 0x2e, 0x27, 0x20, 0x22, 0x2c,
    0x23, 0x1c, 0x1c, 0x28, 0x37, 0x29, 0x2c, 0x30, 0x31, 0x34, 0x34, 0x34,
    0x1f, 0x27, 0x39, 0x3d, 0x38, 0x32, 0x3c, 0x2e, 0x33, 0x34, 0x32, 0xff,
    0xdb, 0x00, 0x43, 0x01, 0x09, 0x09, 0x09, 0x0c, 0x0b, 0x0c, 0x18, 0x0d,
    0x0d, 0x18, 0x32, 0x21, 0x1c, 0x21, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0xff, 0xc4, 0x00, 0x1f,
    0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x10, 0x00, 0x02,
    0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04, 0x00, 0x00,
    0x01, 0x7d, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31,
    0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91,
    0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33,
    0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43,
    0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57,
    0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73,
    0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
    0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
    0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2,
    0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff, 0xc4, 0x00, 0x1f,
    0x01, 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x11, 0x00, 0x02,
    0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01,
    0x02, 0x77, 0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06,
    0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14,
    0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62,
    0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19,
    0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a,
    0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56,
    0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a,
    0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85,
    0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2,
    0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8,
    0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2,
    0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff, 0xd9,
};

} // namespace

TEST_F(Jpeg, SeparateShortScanlinesAreFullyWritten)
{
    MemoryTiff mem1;
    MemoryTiff mem2;
    mem1.data().assign(kJpegPlanarImage,
                       kJpegPlanarImage + sizeof(kJpegPlanarImage));
    mem2.data() = mem1.data();
    ErrorCapture cap;

    uint16_t compression = 0;
    uint16_t pc = 0;
    uint16_t spp = 1;
    tmsize_t sl;
    {
        TiffPtr tif = adopt(mem1.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_COMPRESSION, &compression),
                  1);
        ASSERT_EQ(compression, COMPRESSION_JPEG);
        TIFFGetFieldDefaulted(tif.get(), TIFFTAG_PLANARCONFIG, &pc);
        TIFFGetFieldDefaulted(tif.get(), TIFFTAG_SAMPLESPERPIXEL, &spp);
        sl = TIFFScanlineSize(tif.get());
    }
    ASSERT_EQ(pc, PLANARCONFIG_SEPARATE);
    ASSERT_GE(spp, 2);
    ASSERT_GT(sl, 0);

    std::vector<unsigned char> buf1((size_t)sl);
    std::vector<unsigned char> buf2((size_t)sl);
    TiffPtr t1 = adopt(mem1.open("r", cap.options()));
    TiffPtr t2 = adopt(mem2.open("r", cap.options()));
    ASSERT_NE(t1, nullptr);
    ASSERT_NE(t2, nullptr);
    for (uint16_t plane = 1; plane < spp; plane++)
    {
        /* The chroma components of this 10x10 image are stored at half
         * height (2x2 subsampling), so only rows 0..4 exist; reading past
         * them makes libjpeg take its error exit, which is not what this
         * test is about. */
        for (uint32_t row = 0; row < 5; row++)
        {
            memset(buf1.data(), 0xAA, (size_t)sl);
            memset(buf2.data(), 0x55, (size_t)sl);
            ASSERT_GE(TIFFReadScanline(t1.get(), buf1.data(), row, plane), 0)
                << "plane " << plane << " row " << row;
            ASSERT_GE(TIFFReadScanline(t2.get(), buf2.data(), row, plane), 0)
                << "plane " << plane << " row " << row;
            for (tmsize_t i = 0; i < sl; i++)
            {
                ASSERT_FALSE(buf1[(size_t)i] == 0xAA && buf2[(size_t)i] == 0x55)
                    << "plane " << plane << " row " << row << " byte " << i
                    << " was not written although the decode reported "
                       "success";
            }
        }
    }
}

namespace
{

/* The same defect through TIFFReadEncodedStrip(): with 4x1 subsampling
 * the chroma rows are a quarter of TIFFScanlineSize(), so whole-strip
 * reads used to return success with three quarters of every chroma row
 * unwritten.  The file is produced by libtiff's own encoder. */
void checkSeparateShortStrip(uint16_t bps)
{
    constexpr uint32_t kW = 64;
    constexpr uint32_t kH = 8;
    MemoryTiff mem;
    ErrorCapture cap;
    tmsize_t ss;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kW);
        TIFFSetField(t, TIFFTAG_IMAGELENGTH, kH);
        TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, bps);
        TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3);
        TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE);
        TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
        TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, 4, 1);
        TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kH);
        ss = TIFFStripSize(t);
        ASSERT_GT(ss, 0);
        std::vector<unsigned char> wbuf((size_t)ss, 0x40);
        for (uint32_t strip = 0; strip < 3; strip++)
        {
            if (TIFFWriteEncodedStrip(t, strip, wbuf.data(), ss) < 0)
            {
                /* The pinned escape of the original: a 12-bit write
                 * failure is not an error of this test's subject. */
                if (bps == 12)
                {
                    GTEST_SKIP()
                        << "12-bit separate-plane JPEG write unsupported";
                }
                FAIL() << "cannot write strip " << strip;
            }
        }
    }

    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<unsigned char> buf1((size_t)ss);
    std::vector<unsigned char> buf2((size_t)ss);
    for (uint32_t strip = 1; strip < 3; strip++)
    {
        memset(buf1.data(), 0xAA, (size_t)ss);
        memset(buf2.data(), 0x55, (size_t)ss);
        ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), strip, buf1.data(), ss), ss);
        ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), strip, buf2.data(), ss), ss);
        for (tmsize_t i = 0; i < ss; i++)
        {
            ASSERT_FALSE(buf1[(size_t)i] == 0xAA && buf2[(size_t)i] == 0x55)
                << bps << "-bit strip " << strip << " byte " << i
                << " was not written although the decode reported success";
        }
    }
}

} // namespace

TEST_F(Jpeg, SeparateShortStripsAreFullyWritten8Bit)
{
    checkSeparateShortStrip(8);
}

TEST_F(Jpeg, SeparateShortStripsAreFullyWritten12Bit)
{
    checkSeparateShortStrip(12);
}

TEST_F(Jpeg, ModeSwitchEncodeSetupFailureIsRejectedAndNotBypassed)
{
    /* Switching from decoding to encoding on an "r+" handle invokes
     * tif_setupencode() from JPEGPreEncode() while TIFF_CODERSETUP is
     * already set.  If setup fails (here because RowsPerStrip = 4 is
     * smaller than ImageLength = 16 and not a multiple of 8), pre-encode
     * must return an error without continuing into libjpeg, and must clear
     * TIFF_CODERSETUP so a subsequent write does not skip setup. */
    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kRowsPerStrip = 4;
    constexpr uint32_t kLength = 16;

    MemoryTiff stripSource;
    writeGreyJpeg(stripSource, "wl", kWidth, kRowsPerStrip, kRowsPerStrip,
                  greyRamp(kWidth, kRowsPerStrip), -1, 0);
    const std::vector<uint8_t> stripBytes = rawStrip0(stripSource);
    ASSERT_FALSE(stripBytes.empty());

    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t off = raw.addData(stripBytes.data(), stripBytes.size());
    const uint32_t off32 = static_cast<uint32_t>(off);
    const uint32_t cnt32 = static_cast<uint32_t>(stripBytes.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {kWidth}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {kLength}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_JPEG}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {off32, off32, off32, off32}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {kRowsPerStrip}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {cnt32, cnt32, cnt32, cnt32}),
    });

    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r+", cap.options()));
    ASSERT_NE(tif, nullptr);

    const tmsize_t stripSize = TIFFStripSize(tif.get());
    ASSERT_EQ(stripSize, static_cast<tmsize_t>(kWidth * kRowsPerStrip));
    std::vector<uint8_t> buf(static_cast<size_t>(stripSize), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, buf.data(), stripSize),
              stripSize);
    ASSERT_TRUE(cap.errors().empty());

    auto countDiag =
        [&](const char *module, std::initializer_list<std::string> phrases)
    {
        size_t n = 0;
        for (const auto &e : cap.errors())
        {
            if (isDiag(e, module, phrases))
            {
                n++;
            }
        }
        return n;
    };

    /* First write switches decode -> encode: setup must fail cleanly without
     * continuing into libjpeg with an unset destination manager. */
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, buf.data(), stripSize),
              static_cast<tmsize_t>(-1));
    EXPECT_EQ(countDiag("JPEGSetupEncode", {"RowsPerStrip", "multiple of 8"}),
              1u);
    EXPECT_EQ(countDiag("JPEGLib", {}), 0u);

    /* Second write must re-run setup rather than bypassing it with a
     * half-initialised compressor left behind by the first failure. */
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, buf.data(), stripSize),
              static_cast<tmsize_t>(-1));
    EXPECT_EQ(countDiag("JPEGSetupEncode", {"RowsPerStrip", "multiple of 8"}),
              2u);
    EXPECT_EQ(countDiag("JPEGLib", {}), 0u);
}

TEST_F(Jpeg, ModeSwitchDecodeSetupFailureIsRejectedAndNotBypassed)
{
    /* Switching from encoding to decoding on a "w+" handle invokes
     * tif_setupdecode() from JPEGPreDecode() while TIFF_CODERSETUP is
     * already set.  A full JPEG frame stored in JPEGTables is ignored by
     * JPEGSetupEncode() (non-zero prefix) but rejected by JPEGSetupDecode()
     * with "Bogus JPEGTables field" while leaving the tables source manager
     * installed.  Pre-decode must return an error and clear TIFF_CODERSETUP
     * so neither call decodes from the tables buffer or skips setup. */
    constexpr uint32_t kDim = 16;

    MemoryTiff frameSource;
    writeGreyJpeg(frameSource, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim), -1,
                  0);
    const std::vector<uint8_t> fullFrame = rawStrip0(frameSource);
    ASSERT_FALSE(fullFrame.empty());

    MemoryTiff mem;
    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("w+", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), kDim, kDim, kDim));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLES,
                           static_cast<uint32_t>(fullFrame.size()),
                           fullFrame.data()),
              1);

    std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    const tmsize_t stripSize = static_cast<tmsize_t>(pixels.size());
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(), stripSize),
              stripSize);
    ASSERT_TRUE(cap.errors().empty());

    auto countBogus = [&]
    {
        size_t n = 0;
        for (const auto &e : cap.errors())
        {
            if (isDiag(e, "JPEGSetupDecode", {"Bogus JPEGTables field"}))
            {
                n++;
            }
        }
        return n;
    };

    std::vector<uint8_t> out(static_cast<size_t>(stripSize), 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), stripSize),
              static_cast<tmsize_t>(-1));
    EXPECT_EQ(countBogus(), 1u);

    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), stripSize),
              static_cast<tmsize_t>(-1));
    EXPECT_EQ(countBogus(), 2u);
    /* Only those: the second setup must not reuse the decompressor the
     * first left ready to decode the tables' image, which made libjpeg
     * report "Improper call to JPEG library in state 202" as well. */
    EXPECT_EQ(cap.errors().size(), 2u)
        << ::testing::PrintToString(cap.errors());
}

TEST_F(Jpeg, RejectedJpegTablesDoNotBlockValidTables)
{
    /* JPEGTables holding a whole image are rejected.  The decompressor was
     * left ready to decode that image and was reused by the next setup, so
     * the first read after valid tables were set still failed, with
     * "Improper call to JPEG library in state 202".  It now decodes. */
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);

    MemoryTiff frameSource;
    writeGreyJpeg(frameSource, "wl", kDim, kDim, kDim, pixels, -1, 0);
    const std::vector<uint8_t> fullFrame = rawStrip0(frameSource);
    ASSERT_FALSE(fullFrame.empty());

    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, pixels);
    const tmsize_t stripSize = static_cast<tmsize_t>(pixels.size());
    std::vector<uint8_t> expected(pixels.size());
    {
        TiffPtr tif = adopt(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(
            TIFFReadEncodedStrip(tif.get(), 0, expected.data(), stripSize),
            stripSize);
    }

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    uint32_t count = 0;
    void *data = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEGTABLES, &count, &data), 1);
    const std::vector<uint8_t> tables(static_cast<uint8_t *>(data),
                                      static_cast<uint8_t *>(data) + count);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLES,
                           static_cast<uint32_t>(fullFrame.size()),
                           fullFrame.data()),
              1);

    std::vector<uint8_t> out(pixels.size(), 0xCC);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), stripSize),
              static_cast<tmsize_t>(-1));
    ASSERT_EQ(cap.errors().size(), 1u);
    EXPECT_TRUE(
        isDiag(cap.errors()[0], "JPEGSetupDecode", {"Bogus JPEGTables field"}));

    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLES,
                           static_cast<uint32_t>(tables.size()), tables.data()),
              1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), stripSize),
              stripSize);
    EXPECT_EQ(out, expected);
    EXPECT_EQ(cap.errors().size(), 1u)
        << ::testing::PrintToString(cap.errors());
}

TEST_F(Jpeg, ModeSwitchDecodeAndEncodeSucceedsOnUpdateHandle)
{
    /* Valid decode -> encode -> decode switching on an 8-bit "r+" handle
     * succeeds without diagnostics and reads back the updated strip. */
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> original = greyRamp(kDim, kDim);
    std::vector<uint8_t> updated(original.size());
    for (size_t i = 0; i < original.size(); i++)
    {
        updated[i] = static_cast<uint8_t>(255u - original[i]);
    }

    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, original, -1, 0);

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r+", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLESMODE, 0), 1);

    const tmsize_t stripSize = static_cast<tmsize_t>(original.size());
    std::vector<uint8_t> out(original.size(), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), stripSize),
              stripSize);
    EXPECT_LE(maxAbsDiff(out, original), kGreyTolerance);

    std::vector<uint8_t> writeBuf = updated;
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, writeBuf.data(), stripSize),
              stripSize);

    std::fill(out.begin(), out.end(), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), stripSize),
              stripSize);
    EXPECT_LE(maxAbsDiff(out, updated), kGreyTolerance);
    EXPECT_TRUE(cap.errors().empty());
}

TEST_F(Jpeg, ModeSwitchEncodeTo12BitReinitializesCodec)
{
#ifndef TIFFTEST_HAVE_JPEG12
    GTEST_SKIP() << "12-bit JPEG not built";
#else
    /* 8-bit decode -> 12-bit encode -> 12-bit decode on "r+".
     * JPEGPreEncode() runs in the 8-bit translation unit with
     * TIFF_CODERSETUP set; JPEGSetupEncode() must destroy the 8-bit
     * decompressor before TIFFReInitJPEG_12() and JPEGPreEncode() must
     * delegate to the 12-bit pre-encode handler. */
    constexpr uint32_t kDim = 16;
    const tmsize_t stripSize12 = static_cast<tmsize_t>(kDim * kDim * 3 / 2);

    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim), -1, 0);

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r+", cap.options()));
    ASSERT_NE(tif, nullptr);

    std::vector<uint8_t> out8(size_t{kDim} * kDim, 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out8.data(),
                                   static_cast<tmsize_t>(out8.size())),
              static_cast<tmsize_t>(out8.size()));

    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 12), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLESMODE, 0), 1);

    std::vector<unsigned char> in12(static_cast<size_t>(stripSize12), 0);
    for (tmsize_t i = 0; i < stripSize12 * 2 / 3; i++)
    {
        putSample12(in12.data(), i, kJ12Value);
    }
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, in12.data(), stripSize12),
              stripSize12);

    std::vector<unsigned char> out12(static_cast<size_t>(stripSize12), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out12.data(), stripSize12),
              stripSize12);
    for (tmsize_t i = 0; i < stripSize12 * 2 / 3; i++)
    {
        ASSERT_EQ(getSample12(out12.data(), i), kJ12Value) << "sample " << i;
    }
    EXPECT_TRUE(cap.errors().empty());
#endif
}

TEST_F(Jpeg, ModeSwitchDecodeTo12BitReinitializesCodec)
{
#ifndef TIFFTEST_HAVE_JPEG12
    GTEST_SKIP() << "12-bit JPEG not built";
#else
    /* 8-bit encode -> 12-bit decode on "r+".  Keep scanlinesize unchanged
     * (24 bytes: 24x8-bit vs 16x12-bit) and flush the updated strile arrays
     * with TIFFForceStrileArrayWriting(), which clears TIFF_BEENWRITING while
     * leaving TIFF_CODERSETUP set; JPEGPreDecode() in the 8-bit translation
     * unit must destroy the 8-bit compressor before TIFFReInitJPEG_12() and
     * delegate to the 12-bit pre-decode handler. */
    constexpr uint32_t kDim = 16;
    const tmsize_t stripSize12 = static_cast<tmsize_t>(kDim * kDim * 3 / 2);

    MemoryTiff src12;
    {
        ErrorCapture cap;
        TiffPtr tif = adopt(src12.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGEWIDTH, kDim), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, kDim), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 12), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC,
                               PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(
            TIFFSetField(tif.get(), TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, kDim), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLESMODE, 0), 1);
        std::vector<unsigned char> in12(static_cast<size_t>(stripSize12), 0);
        for (tmsize_t i = 0; i < stripSize12 * 2 / 3; i++)
        {
            putSample12(in12.data(), i, kJ12Value);
        }
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, in12.data(), stripSize12),
                  stripSize12);
    }
    std::vector<uint8_t> raw12 = rawStrip0(src12);
    ASSERT_FALSE(raw12.empty());

    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", 24, kDim * 2, kDim, greyRamp(24, kDim * 2), -1, 0);

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r+", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLESMODE, 0), 1);

    std::vector<uint8_t> strip8 = greyRamp(24, kDim);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, strip8.data(),
                                    static_cast<tmsize_t>(strip8.size())),
              static_cast<tmsize_t>(strip8.size()));
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 1, raw12.data(),
                                static_cast<tmsize_t>(raw12.size())),
              static_cast<tmsize_t>(raw12.size()));
    ASSERT_EQ(TIFFForceStrileArrayWriting(tif.get()), 1);

    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGEWIDTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 12), 1);

    std::vector<unsigned char> out12(static_cast<size_t>(stripSize12), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 1, out12.data(), stripSize12),
              stripSize12);
    for (tmsize_t i = 0; i < stripSize12 * 2 / 3; i++)
    {
        ASSERT_EQ(getSample12(out12.data(), i), kJ12Value) << "sample " << i;
    }
    EXPECT_TRUE(cap.errors().empty());
#endif
}

TEST_F(Jpeg, ModeSwitchEncodeTo16BitReinitializesCodec)
{
#ifndef TIFFTEST_HAVE_JPEG16
    GTEST_SKIP() << "16-bit lossless JPEG not built";
#else
    /* 8-bit decode -> 16-bit lossless encode -> 16-bit decode on "r+". */
    constexpr uint32_t kDim = 16;
    const Layout16 layout = {
        kDim, kDim, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG, kDim, 0, 0};
    const std::vector<uint16_t> expected16 = strile16(layout, 0);
    const tmsize_t stripSize16 = static_cast<tmsize_t>(expected16.size()) *
                                 static_cast<tmsize_t>(sizeof(uint16_t));

    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", kDim, kDim, kDim, greyRamp(kDim, kDim), -1, 0);

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r+", cap.options()));
    ASSERT_NE(tif, nullptr);

    std::vector<uint8_t> out8(size_t{kDim} * kDim, 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out8.data(),
                                   static_cast<tmsize_t>(out8.size())),
              static_cast<tmsize_t>(out8.size()));

    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 16), 1);

    std::vector<uint16_t> in16 = expected16;
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, in16.data(), stripSize16),
              stripSize16);

    std::vector<uint16_t> out16(expected16.size(), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out16.data(), stripSize16),
              stripSize16);
    EXPECT_EQ(out16, expected16);
    EXPECT_TRUE(cap.errors().empty());
#endif
}

TEST_F(Jpeg, ModeSwitchDecodeTo16BitReinitializesCodec)
{
#ifndef TIFFTEST_HAVE_JPEG16
    GTEST_SKIP() << "16-bit lossless JPEG not built";
#else
    /* 8-bit encode -> 16-bit lossless decode on "r+" (scanlinesize = 32 bytes:
     * 32x8-bit vs 16x16-bit). */
    constexpr uint32_t kDim = 16;
    const Layout16 layout = {
        kDim, kDim, 1, PHOTOMETRIC_MINISBLACK, PLANARCONFIG_CONTIG, kDim, 0, 0};
    const std::vector<uint16_t> expected16 = strile16(layout, 0);
    const tmsize_t stripSize16 = static_cast<tmsize_t>(expected16.size()) *
                                 static_cast<tmsize_t>(sizeof(uint16_t));

    MemoryTiff src16;
    {
        ErrorCapture cap;
        TiffPtr tif = adopt(src16.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setFields16(tif.get(), layout));
        ASSERT_NO_FATAL_FAILURE(writeOneStrip16(tif.get(), layout));
    }
    std::vector<uint8_t> raw16 = rawStrip16(src16, 0);
    ASSERT_FALSE(raw16.empty());

    MemoryTiff mem;
    writeGreyJpeg(mem, "wl", 32, kDim * 2, kDim, greyRamp(32, kDim * 2), -1, 0);

    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r+", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGTABLESMODE, 0), 1);

    std::vector<uint8_t> strip8 = greyRamp(32, kDim);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, strip8.data(),
                                    static_cast<tmsize_t>(strip8.size())),
              static_cast<tmsize_t>(strip8.size()));
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 1, raw16.data(),
                                static_cast<tmsize_t>(raw16.size())),
              static_cast<tmsize_t>(raw16.size()));
    ASSERT_EQ(TIFFForceStrileArrayWriting(tif.get()), 1);

    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGEWIDTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 16), 1);

    std::vector<uint16_t> out16(expected16.size(), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 1, out16.data(), stripSize16),
              stripSize16);
    EXPECT_EQ(out16, expected16);
    EXPECT_TRUE(cap.errors().empty());
#endif
}

/* ported from test/test_ojpeg_short_scanlines.c
 *
 * OJPEG cases live in the JPEG suite (planning ruling): a whole suite for
 * one decode-only program is not worth the registration surface.  A 64x32
 * tiled OJPEG image with 32x32 tiles whose JPEG frame only has the lines
 * of the first tile: reading the second tile used to report success
 * without writing the buffer and must fail.  The padded-tile cases cover
 * the opposite: frames ending at ImageLength whose padding rows must be
 * written as zeros, not rejected. */

namespace
{

const unsigned char kOjpegShortFrame[] = {
    0x49, 0x49, 0x2a, 0x00, 0xfa, 0x01, 0x00, 0x00, 0xff, 0xd8, 0xff, 0xe0,
    0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43, 0x00, 0x02, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x02, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02,
    0x04, 0x03, 0x02, 0x02, 0x02, 0x02, 0x05, 0x04, 0x04, 0x03, 0x04, 0x06,
    0x05, 0x06, 0x06, 0x06, 0x05, 0x06, 0x06, 0x06, 0x07, 0x09, 0x08, 0x06,
    0x07, 0x09, 0x07, 0x06, 0x06, 0x08, 0x0b, 0x08, 0x09, 0x0a, 0x0a, 0x0a,
    0x0a, 0x0a, 0x06, 0x08, 0x0b, 0x0c, 0x0b, 0x0a, 0x0c, 0x09, 0x0a, 0x0a,
    0x0a, 0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x20, 0x01, 0x01,
    0x11, 0x00, 0xff, 0xc4, 0x00, 0x1f, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff,
    0xc4, 0x00, 0xb5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03,
    0x05, 0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7d, 0x01, 0x02, 0x03, 0x00,
    0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1,
    0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
    0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35,
    0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65,
    0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79,
    0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94,
    0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
    0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4,
    0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6,
    0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00,
    0xfc, 0x6f, 0xf0, 0x47, 0xc2, 0x4f, 0xb9, 0xfe, 0x8b, 0xfa, 0x57, 0xb0,
    0x78, 0x23, 0xe1, 0x27, 0xdc, 0xff, 0x00, 0x45, 0xfd, 0x2b, 0xd8, 0x3c,
    0x11, 0xf0, 0x93, 0xee, 0x7f, 0xa2, 0xfe, 0x95, 0xec, 0x1e, 0x08, 0xf8,
    0x49, 0xf7, 0x3f, 0xd1, 0x7f, 0x4a, 0xf9, 0xff, 0x00, 0xc1, 0x1f, 0x09,
    0x3e, 0xe7, 0xfa, 0x2f, 0xe9, 0x5e, 0xc1, 0xe0, 0x8f, 0x84, 0x9f, 0x73,
    0xfd, 0x17, 0xf4, 0xaf, 0x60, 0xf0, 0x47, 0xc2, 0x4f, 0xb9, 0xfe, 0x8b,
    0xfa, 0x57, 0xb0, 0x78, 0x23, 0xe1, 0x27, 0xdc, 0xff, 0x00, 0x45, 0xfd,
    0x2b, 0xe7, 0xff, 0x00, 0x04, 0x7c, 0x24, 0xfb, 0x9f, 0xe8, 0xbf, 0xa5,
    0x7b, 0x07, 0x82, 0x3e, 0x12, 0x7d, 0xcf, 0xf4, 0x5f, 0xd2, 0xbd, 0x83,
    0xc1, 0x1f, 0x09, 0x3e, 0xe7, 0xfa, 0x2f, 0xe9, 0x5e, 0xc1, 0xe0, 0x8f,
    0x84, 0x9f, 0x73, 0xfd, 0x17, 0xf4, 0xaf, 0x9f, 0xfc, 0x11, 0xf0, 0x93,
    0xee, 0x7f, 0xa2, 0xfe, 0x95, 0xec, 0x1e, 0x08, 0xf8, 0x49, 0xf7, 0x3f,
    0xd1, 0x7f, 0x4a, 0xf6, 0x0f, 0x04, 0x7c, 0x24, 0xfb, 0x9f, 0xe8, 0xbf,
    0xa5, 0x7b, 0x07, 0x82, 0x3e, 0x12, 0x7d, 0xcf, 0xf4, 0x5f, 0xd2, 0xbf,
    0xff, 0xd9, 0x0c, 0x00, 0x00, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x40, 0x00, 0x00, 0x00, 0x01, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x02, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x03, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x15, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x1c, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x42, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x43, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x44, 0x01, 0x04, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x90, 0x02, 0x00, 0x00, 0x45, 0x01, 0x04, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x98, 0x02, 0x00, 0x00, 0x00, 0x02, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0xf2, 0x01, 0x00, 0x00, 0xf2, 0x01, 0x00, 0x00,
};

const unsigned char kOjpegPaddedGray[] = {
    0x49, 0x49, 0x2a, 0x00, 0x3c, 0x02, 0x00, 0x00, 0xff, 0xd8, 0xff, 0xdb,
    0x00, 0x43, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0xff, 0xc0, 0x00, 0x0b, 0x08,
    0x00, 0x28, 0x00, 0x20, 0x01, 0x01, 0x11, 0x00, 0xff, 0xc4, 0x00, 0x1f,
    0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
    0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5, 0x10, 0x00, 0x02,
    0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04, 0x00, 0x00,
    0x01, 0x7d, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31,
    0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91,
    0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33,
    0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43,
    0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57,
    0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73,
    0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
    0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
    0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2,
    0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff, 0xdd, 0x00, 0x04,
    0x00, 0x10, 0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00,
    0xfe, 0x29, 0xff, 0x00, 0xe1, 0x49, 0x7f, 0xd3, 0xa7, 0xfe, 0x39, 0xff,
    0x00, 0xd6, 0xa3, 0xfe, 0x14, 0x97, 0xfd, 0x3a, 0x7f, 0xe3, 0x9f, 0xfd,
    0x6a, 0x3f, 0xe1, 0x49, 0x7f, 0xd3, 0xa7, 0xfe, 0x39, 0xff, 0x00, 0xd6,
    0xa3, 0xfe, 0x14, 0x97, 0xfd, 0x3a, 0x7f, 0xe3, 0x9f, 0xfd, 0x6a, 0xfd,
    0x80, 0xff, 0x00, 0x85, 0x25, 0xff, 0x00, 0x4e, 0x9f, 0xf8, 0xe7, 0xff,
    0x00, 0x5a, 0x8f, 0xf8, 0x52, 0x5f, 0xf4, 0xe9, 0xff, 0x00, 0x8e, 0x7f,
    0xf5, 0xa8, 0xff, 0x00, 0x85, 0x25, 0xff, 0x00, 0x4e, 0x9f, 0xf8, 0xe7,
    0xff, 0x00, 0x5a, 0x8f, 0xf8, 0x52, 0x5f, 0xf4, 0xe9, 0xff, 0x00, 0x8e,
    0x7f, 0xf5, 0xab, 0xf6, 0x03, 0xfe, 0x14, 0x97, 0xfd, 0x3a, 0x7f, 0xe3,
    0x9f, 0xfd, 0x6a, 0x3f, 0xe1, 0x49, 0x7f, 0xd3, 0xa7, 0xfe, 0x39, 0xff,
    0x00, 0xd6, 0xa3, 0xfe, 0x14, 0x97, 0xfd, 0x3a, 0x7f, 0xe3, 0x9f, 0xfd,
    0x6a, 0x3f, 0xe1, 0x49, 0x7f, 0xd3, 0xa7, 0xfe, 0x39, 0xff, 0x00, 0xd6,
    0xaf, 0xd8, 0x0f, 0xf8, 0x52, 0x5f, 0xf4, 0xe9, 0xff, 0x00, 0x8e, 0x7f,
    0xf5, 0xa8, 0xff, 0x00, 0x85, 0x25, 0xff, 0x00, 0x4e, 0x9f, 0xf8, 0xe7,
    0xff, 0x00, 0x5a, 0x8f, 0xf8, 0x52, 0x5f, 0xf4, 0xe9, 0xff, 0x00, 0x8e,
    0x7f, 0xf5, 0xa8, 0xff, 0x00, 0x85, 0x25, 0xff, 0x00, 0x4e, 0x9f, 0xf8,
    0xe7, 0xff, 0x00, 0x5a, 0xbf, 0xff, 0xd0, 0xfe, 0xaa, 0x3f, 0xe1, 0x49,
    0x7f, 0xd3, 0xa7, 0xfe, 0x39, 0xff, 0x00, 0xd6, 0xa3, 0xfe, 0x14, 0x97,
    0xfd, 0x3a, 0x7f, 0xe3, 0x9f, 0xfd, 0x6a, 0x3f, 0xe1, 0x49, 0x7f, 0xd3,
    0xa7, 0xfe, 0x39, 0xff, 0x00, 0xd6, 0xa3, 0xfe, 0x14, 0x97, 0xfd, 0x3a,
    0x7f, 0xe3, 0x9f, 0xfd, 0x6a, 0xff, 0xd9, 0x00, 0x0b, 0x00, 0x00, 0x01,
    0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x02, 0x01,
    0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x03, 0x01,
    0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x06, 0x01,
    0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x15, 0x01,
    0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x1c, 0x01,
    0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x42, 0x01,
    0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x43, 0x01,
    0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x44, 0x01,
    0x04, 0x00, 0x02, 0x00, 0x00, 0x00, 0xc6, 0x02, 0x00, 0x00, 0x45, 0x01,
    0x04, 0x00, 0x02, 0x00, 0x00, 0x00, 0xce, 0x02, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x0b, 0x02, 0x00, 0x00, 0x01, 0x02,
    0x00, 0x00, 0x2e, 0x00, 0x00, 0x00,
};

const unsigned char kOjpegPaddedYcbcr[] = {
    0x49, 0x49, 0x2a, 0x00, 0x32, 0x03, 0x00, 0x00, 0xff, 0xd8, 0xff, 0xdb,
    0x00, 0x43, 0x00, 0x03, 0x02, 0x02, 0x03, 0x02, 0x02, 0x03, 0x03, 0x03,
    0x03, 0x04, 0x03, 0x03, 0x04, 0x05, 0x08, 0x05, 0x05, 0x04, 0x04, 0x05,
    0x0a, 0x07, 0x07, 0x06, 0x08, 0x0c, 0x0a, 0x0c, 0x0c, 0x0b, 0x0a, 0x0b,
    0x0b, 0x0d, 0x0e, 0x12, 0x10, 0x0d, 0x0e, 0x11, 0x0e, 0x0b, 0x0b, 0x10,
    0x16, 0x10, 0x11, 0x13, 0x14, 0x15, 0x15, 0x15, 0x0c, 0x0f, 0x17, 0x18,
    0x16, 0x14, 0x18, 0x12, 0x14, 0x15, 0x14, 0xff, 0xdb, 0x00, 0x43, 0x01,
    0x03, 0x04, 0x04, 0x05, 0x04, 0x05, 0x09, 0x05, 0x05, 0x09, 0x14, 0x0d,
    0x0b, 0x0d, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
    0x14, 0x14, 0x14, 0x14, 0xff, 0xc0, 0x00, 0x11, 0x08, 0x00, 0x30, 0x00,
    0x20, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xff,
    0xc4, 0x00, 0x1f, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03,
    0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5,
    0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04,
    0x04, 0x00, 0x00, 0x01, 0x7d, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05,
    0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14,
    0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1,
    0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19,
    0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38,
    0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54,
    0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84,
    0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
    0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa,
    0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4,
    0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7,
    0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9,
    0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff,
    0xc4, 0x00, 0x1f, 0x01, 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03,
    0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0xc4, 0x00, 0xb5,
    0x11, 0x00, 0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04,
    0x04, 0x00, 0x01, 0x02, 0x77, 0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05,
    0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32,
    0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52,
    0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1,
    0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37,
    0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53,
    0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67,
    0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82,
    0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95,
    0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8,
    0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2,
    0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5,
    0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8,
    0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xff,
    0xdd, 0x00, 0x04, 0x00, 0x04, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00,
    0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00, 0xfc, 0xcf, 0xb6, 0xd1, 0x3a,
    0x7c, 0xb5, 0xab, 0x6d, 0xa2, 0x74, 0xf9, 0x6b, 0xab, 0xb6, 0xd1, 0x3a,
    0x7c, 0xb5, 0xab, 0x6d, 0xa2, 0x74, 0xf9, 0x6b, 0xed, 0x7f, 0xaf, 0xeb,
    0xfa, 0xd4, 0xfb, 0x5f, 0xeb, 0xfa, 0xfe, 0xb4, 0x39, 0x5b, 0x6d, 0x13,
    0xa7, 0xcb, 0x5a, 0xb6, 0xda, 0x27, 0x4f, 0x96, 0xba, 0xbb, 0x6d, 0x13,
    0xa7, 0xcb, 0x5a, 0xb6, 0xda, 0x27, 0x4f, 0x96, 0x8f, 0xeb, 0xfa, 0xfd,
    0x5f, 0xc9, 0x0f, 0xfa, 0xfe, 0xbf, 0xad, 0x42, 0xdb, 0x44, 0xe9, 0xf2,
    0xd6, 0xad, 0xb6, 0x89, 0xd3, 0xe5, 0xae, 0xae, 0xdb, 0x44, 0xe9, 0xf2,
    0xd6, 0xad, 0xb6, 0x89, 0xd3, 0xe5, 0xa3, 0xfa, 0xfe, 0xbf, 0x57, 0xf2,
    0x42, 0xfe, 0xbf, 0xaf, 0xd1, 0xfc, 0x99, 0xca, 0xdb, 0x68, 0x9d, 0x3e,
    0x5a, 0xd5, 0xb6, 0xd1, 0x3a, 0x7c, 0xb5, 0xd5, 0xdb, 0x68, 0x9d, 0x3e,
    0x5a, 0xd5, 0xb6, 0xd1, 0x3a, 0x7c, 0xb4, 0xff, 0x00, 0xaf, 0xeb, 0xfa,
    0xd0, 0x3f, 0xaf, 0xeb, 0xfa, 0xd0, 0xff, 0xd0, 0xe3, 0xed, 0xb4, 0x4e,
    0x9f, 0x2d, 0x6a, 0xdb, 0x68, 0x9d, 0x3e, 0x5a, 0x28, 0xaf, 0xb5, 0x5f,
    0xe5, 0xf8, 0xff, 0x00, 0x97, 0x43, 0xed, 0x5f, 0xf9, 0xfe, 0x1f, 0xe7,
    0xd4, 0xd6, 0xb6, 0xd1, 0x3a, 0x7c, 0xb5, 0xab, 0x6d, 0xa2, 0x74, 0xf9,
    0x68, 0xa2, 0x97, 0x4b, 0xfa, 0xfe, 0x63, 0xb6, 0xb6, 0xf4, 0xfc, 0x8f,
    0xff, 0xd9, 0x0c, 0x00, 0x00, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x01, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x30, 0x00, 0x00, 0x00, 0x02, 0x01, 0x03, 0x00, 0x03, 0x00, 0x00, 0x00,
    0xc8, 0x03, 0x00, 0x00, 0x03, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x15, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x1c, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x42, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x43, 0x01, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x44, 0x01, 0x04, 0x00, 0x02, 0x00, 0x00, 0x00,
    0xce, 0x03, 0x00, 0x00, 0x45, 0x01, 0x04, 0x00, 0x02, 0x00, 0x00, 0x00,
    0xd6, 0x03, 0x00, 0x00, 0x12, 0x02, 0x03, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x08, 0x00,
    0x08, 0x00, 0x08, 0x00, 0x00, 0x00, 0xfc, 0x02, 0x00, 0x00, 0xf2, 0x02,
    0x00, 0x00, 0x34, 0x00, 0x00, 0x00,
};

/* Read the second tile of a padded 32x32-tiled image: the read succeeds,
 * the image rows are written and the padding rows are zero. */
void checkOjpegPaddedTile(const unsigned char *image, size_t imagesize)
{
    MemoryTiff mem;
    mem.data().assign(image, image + imagesize);
    mem.enableMap(true);
    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();

    uint32_t imagewidth = 0;
    uint32_t imagelength = 0;
    uint32_t tilewidth = 0;
    uint32_t tilelength = 0;
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &imagewidth), 1);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGELENGTH, &imagelength), 1);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_TILEWIDTH, &tilewidth), 1);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_TILELENGTH, &tilelength), 1);
    ASSERT_NE(tilewidth, 0u);
    ASSERT_NE(tilelength, 0u);
    const tmsize_t tilesize = TIFFTileSize(t);
    const tmsize_t rowsize = TIFFTileRowSize(t);
    ASSERT_GT(tilesize, 0);
    /* A plain test rather than ASSERT_GT() so that static analysers see
     * the guard on the divisor below. */
    if (rowsize <= 0)
    {
        FAIL() << "TIFFTileRowSize() returned " << rowsize;
    }
    ASSERT_EQ(tilesize % rowsize, 0);

    uint32_t tilesAcross = (imagewidth + tilewidth - 1) / tilewidth;
    if (tilesAcross == 0)
    {
        tilesAcross = 1;
    }
    const uint32_t tileRow = 1 / tilesAcross;
    const uint32_t rowStart = tileRow * tilelength;
    const uint32_t rows = (uint32_t)(tilesize / rowsize);
    uint32_t valid = rowStart < imagelength ? imagelength - rowStart : 0;
    if (valid > rows)
    {
        valid = rows;
    }

    std::vector<unsigned char> buf((size_t)tilesize, 0xA5);
    ASSERT_EQ(TIFFReadEncodedTile(t, 1, buf.data(), tilesize), tilesize);
    bool written = false;
    for (tmsize_t i = 0; i < (tmsize_t)valid * rowsize; i++)
    {
        written |= buf[(size_t)i] != 0xA5;
    }
    if (valid > 0)
    {
        EXPECT_TRUE(written) << "image rows were not written";
    }
    for (tmsize_t i = (tmsize_t)valid * rowsize; i < tilesize; i++)
    {
        ASSERT_EQ(buf[(size_t)i], 0) << "padding byte " << i;
    }
}

} // namespace

TEST(OJpegShortScanlines, ShortFrameSecondTileFails)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "OJPEG codec not configured";
    }
    MemoryTiff mem;
    mem.data().assign(kOjpegShortFrame,
                      kOjpegShortFrame + sizeof(kOjpegShortFrame));
    mem.enableMap(true);
    ErrorCapture cap;
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    unsigned char tile[32 * 32];
    ASSERT_EQ(TIFFReadEncodedTile(tif.get(), 0, tile, sizeof(tile)),
              (tmsize_t)sizeof(tile));
    EXPECT_EQ(TIFFReadEncodedTile(tif.get(), 1, tile, sizeof(tile)), -1)
        << "reading the tile past the short frame did not fail";
}

TEST(OJpegShortScanlines, PaddedGrayTileWritesPaddingAsZero)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "OJPEG codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(
        checkOjpegPaddedTile(kOjpegPaddedGray, sizeof(kOjpegPaddedGray)));
}

TEST(OJpegShortScanlines, PaddedYcbcrTileWritesPaddingAsZero)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "OJPEG codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(
        checkOjpegPaddedTile(kOjpegPaddedYcbcr, sizeof(kOjpegPaddedYcbcr)));
}

/*
 * JPEG decoding refuses a NULL output buffer rather than writing through
 * it: in the raw YCbCr path (libtiff's own memset and copy) and when
 * libjpeg converts to RGB (issue #940).
 */
TEST_F(Jpeg, NullDecodeBufferIsRefused)
{
    constexpr uint32_t kDim = 16;
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(
        writeSubsampledRgb(mem, kDim, kDim, rgbRamp(kDim, kDim)));

    for (const int colorMode : {JPEGCOLORMODE_RAW, JPEGCOLORMODE_RGB})
    {
        SCOPED_TRACE(::testing::Message() << "colour mode " << colorMode);
        ErrorCapture capture;
        TIFF *tif = mem.open("r", capture.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, colorMode), 1);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, nullptr, -1), -1);
        ASSERT_EQ(capture.errors().size(), 1u);
        EXPECT_TRUE(isDiag(capture.errors()[0], "TIFFReadEncodedStrip",
                           {"Output buffer is NULL"}));
        std::vector<uint8_t> out(static_cast<size_t>(TIFFStripSize(tif)));
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), -1),
                  static_cast<tmsize_t>(out.size()));
        EXPECT_EQ(capture.errors().size(), 1u);
        TIFFClose(tif);
    }
}

namespace
{

/*
 * Expect exactly one warning that JPEGSetupEncode() replaced short
 * JPEGTables. The only other warning allowed is the one JPEGSetupEncode()
 * gives with MozJPEG, whose default progressive configuration makes it
 * stop writing the Huffman tables to JPEGTables.
 */
void expectOneShortTablesWarning(ErrorCapture &capture)
{
    size_t shortTables = 0;
    for (const auto &w : capture.warnings())
    {
        if (isDiag(w, "JPEGSetupEncode", {"JPEGTables", "too short"}))
        {
            shortTables++;
        }
        else if (!isDiag(w, "JPEGSetupEncode",
                         {"mozjpeg library likely detected"}))
        {
            ADD_FAILURE() << "unexpected warning: " << w;
        }
    }
    EXPECT_EQ(shortTables, 1u);
}

} // namespace

/*
 * An application-supplied JPEGTables value too short to hold any tables
 * (here 1 to 7 bytes) is replaced by the tables the encoder builds, with
 * a warning, instead of being read past (issue #927). The file then
 * decodes.
 */
TEST_F(Jpeg, ShortJpegTablesAreReplaced)
{
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    for (uint32_t length = 1; length < 8; length++)
    {
        SCOPED_TRACE(::testing::Message() << "length " << length);
        MemoryTiff mem;
        {
            ErrorCapture capture;
            TIFF *tif = mem.open("w", capture.options());
            ASSERT_NE(tif, nullptr);
            setGreyFields(tif, kDim, kDim, kDim);
            /* Exactly `length` bytes, so ASan catches a longer read. */
            std::vector<uint8_t> shortTables(length, 0xFF);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGTABLES, length,
                                   shortTables.data()),
                      1);
            for (uint32_t y = 0; y < kDim; y++)
            {
                ASSERT_EQ(TIFFWriteScanline(
                              tif,
                              const_cast<uint8_t *>(
                                  &pixels[static_cast<size_t>(y) * kDim]),
                              y, 0),
                          1)
                    << y;
            }
            TIFFClose(tif);
            EXPECT_TRUE(capture.errors().empty());
            expectOneShortTablesWarning(capture);
        }

        TIFF *tif = mem.open("r");
        ASSERT_NE(tif, nullptr);
        uint32_t count = 0;
        void *tables = nullptr;
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables), 1);
        ASSERT_GT(count, 8u);
        const uint8_t *bytes = static_cast<const uint8_t *>(tables);
        EXPECT_EQ(bytes[0], 0xFF); /* SOI */
        EXPECT_EQ(bytes[1], 0xD8);
        TIFFClose(tif);
        const std::vector<uint8_t> out = readGreyScanlines(mem, kDim, kDim);
        EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
    }
}

/*
 * The same through a file: a one-byte JPEGTables entry read from a file
 * opened for update, then a strip rewritten (issue #892).
 */
TEST_F(Jpeg, ShortJpegTablesFromAFileAreReplacedOnRewrite)
{
    constexpr uint32_t kDim = 16;
    const std::vector<uint8_t> pixels = greyRamp(kDim, kDim);
    const std::vector<uint8_t> strip(64, 0);
    const std::vector<uint8_t> oneByteTables = {0xFF};
    MemoryTiff mem;
    buildJpegFile(mem, strip, kDim, kDim, 1, PHOTOMETRIC_MINISBLACK,
                  static_cast<uint32_t>(strip.size()), &oneByteTables);

    {
        ErrorCapture capture;
        TIFF *tif = mem.open("r+", capture.options());
        ASSERT_NE(tif, nullptr);
        uint32_t count = 0;
        void *tables = nullptr;
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables), 1);
        ASSERT_EQ(count, 1u);
        EXPECT_EQ(TIFFWriteEncodedStrip(tif, 0,
                                        const_cast<uint8_t *>(pixels.data()),
                                        static_cast<tmsize_t>(pixels.size())),
                  static_cast<tmsize_t>(pixels.size()));
        TIFFClose(tif);
        EXPECT_TRUE(capture.errors().empty());
        expectOneShortTablesWarning(capture);
    }

    const std::vector<uint8_t> out = readGreyScanlines(mem, kDim, kDim);
    EXPECT_LE(maxAbsDiff(out, pixels), kGreyTolerance);
}

/* ===================================================================== */
/* Packed YCbCr through JPEGCOLORMODE_RAW and the RGBA interface.        */
/* ===================================================================== */

namespace
{

/* The geometry of a packed YCbCr test image: tiled when tile is not zero,
 * otherwise in strips of rowsPerStrip rows, or one strip if that is 0. */
struct PackedLayout
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint16_t hs; /* horizontal subsampling */
    uint16_t vs; /* vertical subsampling */
    uint32_t rowsPerStrip;
    uint32_t tile; /* square tile size */
};

/* The samples of a test image: y, cb and cr everywhere, or, if smooth is
 * set, gradients over the image position, which JPEG at quality 100
 * changes by a level at most.  Up to 64x40, the smooth luma stays within
 * 70-172, so that little of the RGB is clipped even with a narrowed luma
 * ReferenceBlackWhite such as 64-196. */
struct YcbcrSamples
{
    bool smooth;
    uint8_t y;
    uint8_t cb;
    uint8_t cr;
};

constexpr YcbcrSamples kSmoothSamples = {true, 0, 0, 0};

/* The colour tags of a test image; a null pointer leaves a tag out. */
struct ColourTags
{
    const float *refBlackWhite;
    const float *coefficients;
};

constexpr ColourTags kNoColourTags = {nullptr, nullptr};

/* Sample @p component (0 = Y, 1 = Cb, 2 = Cr) at image position (x, y). */
uint8_t packedSample(const YcbcrSamples &samples, int component, uint32_t x,
                     uint32_t y)
{
    if (!samples.smooth)
    {
        return component == 0 ? samples.y
                              : (component == 1 ? samples.cb : samples.cr);
    }
    const int ix = static_cast<int>(x);
    const int iy = static_cast<int>(y);
    const int value = component == 0   ? 70 + ix + iy
                      : component == 1 ? 96 + ix
                                       : 150 - iy;
    return static_cast<uint8_t>(std::clamp(value, 16, 240));
}

/* Write an 8-bit contiguous YCbCr image of @p layout to @p mem, with
 * @p compression (JPEG at quality 100), the colour tags @p tags, and each
 * strip or tile holding packed blocks of hs * vs luma samples followed by
 * Cb and Cr, taken from @p samples (the chroma at the top-left pixel of
 * the block).  JPEG takes these packed samples in its default
 * JPEGCOLORMODE_RAW. */
void writePackedYcbcr(MemoryTiff &mem, const PackedLayout &layout,
                      uint16_t compression, const ColourTags &tags,
                      const YcbcrSamples &samples)
{
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, layout.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, layout.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, layout.hs, layout.vs),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, compression), 1);
    if (compression == COMPRESSION_JPEG)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGQUALITY, 100), 1);
    }
    if (tags.refBlackWhite != nullptr)
    {
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_REFERENCEBLACKWHITE, tags.refBlackWhite),
            1);
    }
    if (tags.coefficients != nullptr)
    {
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, tags.coefficients), 1);
    }
    const bool tiled = layout.tile != 0;
    const uint32_t rowsPerStrip =
        layout.rowsPerStrip != 0 && layout.rowsPerStrip < layout.length
            ? layout.rowsPerStrip
            : layout.length;
    if (tiled)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, layout.tile), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, layout.tile), 1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
    }
    const uint32_t strileWidth = tiled ? layout.tile : layout.width;
    const uint32_t across =
        tiled ? (layout.width + layout.tile - 1) / layout.tile : 1;
    const uint32_t count =
        tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    const uint32_t blocksAcross = (strileWidth + layout.hs - 1) / layout.hs;
    for (uint32_t s = 0; s < count; s++)
    {
        const uint32_t x0 = tiled ? (s % across) * layout.tile : 0;
        const uint32_t y0 =
            tiled ? (s / across) * layout.tile : s * rowsPerStrip;
        const uint32_t rows =
            tiled ? layout.tile : std::min(rowsPerStrip, layout.length - y0);
        const tmsize_t size =
            tiled ? TIFFTileSize(tif) : TIFFVStripSize(tif, rows);
        ASSERT_GT(size, 0);
        std::vector<uint8_t> data(static_cast<size_t>(size));
        const uint32_t blocksDown = (rows + layout.vs - 1) / layout.vs;
        size_t i = 0;
        for (uint32_t by = 0; by < blocksDown; by++)
        {
            for (uint32_t bx = 0; bx < blocksAcross; bx++)
            {
                const uint32_t x = x0 + bx * layout.hs;
                const uint32_t y = y0 + by * layout.vs;
                for (uint32_t j = 0; j < layout.vs; j++)
                {
                    for (uint32_t k = 0; k < layout.hs; k++)
                    {
                        data.at(i++) = packedSample(samples, 0, x + k, y + j);
                    }
                }
                data.at(i++) = packedSample(samples, 1, x, y);
                data.at(i++) = packedSample(samples, 2, x, y);
            }
        }
        ASSERT_EQ(i, data.size());
        const tmsize_t written =
            tiled ? TIFFWriteEncodedTile(tif, s, data.data(), size)
                  : TIFFWriteEncodedStrip(tif, s, data.data(), size);
        ASSERT_EQ(written, size) << "strip or tile " << s;
    }
    TIFFClose(tif);
}

} // namespace

/* Every tile of a subsampled tiled JPEG image decodes in the default
 * JPEGCOLORMODE_RAW, including those of the last tile column.  For tiles,
 * TIFFStartTile() sets the current row to the tile's column times the tile
 * length (48 for tile 3 here), which can exceed the image length, and
 * JPEGDecodeRaw() computed the rows left in the image from it before
 * checking that the image was not tiled: an unsigned wraparound ("40 - 48")
 * which the result never used.  Builds with
 * -fsanitize=unsigned-integer-overflow, as CI's sanitizer job, aborted
 * there; other builds pass with or without the fix. */
TEST_F(Jpeg, RawTilesPastImageLengthDecode)
{
    const PackedLayout layout = {"Tiled64x40", 64, 40, 2, 2, 0, 16};
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writePackedYcbcr(mem, layout, COMPRESSION_JPEG,
                                             kNoColourTags, kSmoothSamples));

    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    const tmsize_t size = TIFFTileSize(tif.get());
    /* 8x8 blocks of four luma samples, Cb and Cr */
    ASSERT_EQ(size, 8 * 8 * 6);
    ASSERT_EQ(TIFFNumberOfTiles(tif.get()), 12u);
    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    for (uint32_t t = 0; t < 12; t++)
    {
        EXPECT_EQ(TIFFReadEncodedTile(tif.get(), t, buffer.data(), size), size)
            << "tile " << t;
    }
    EXPECT_TRUE(capture.errors().empty());
}

/*
 * YCbCr colour tags of JPEG-compressed data through the RGBA interface
 * (#1225).
 *
 * The RGBA interface left the colour conversion of contiguous JPEG data to
 * libjpeg (JPEGCOLORMODE_RGB), which uses the JFIF equations and so ignores
 * ReferenceBlackWhite and YCbCrCoefficients.  Each test writes the same
 * packed samples and tags twice, as JPEG and as LZW, whose RGBA rendering
 * applies the tags, and compares the two RGBA rasters.  The reference is
 * the LZW twin rather than levels computed by hand, as both go through the
 * same conversion (TIFFYCbCrToRGBInit() truncates its scaled codes, so Y =
 * 80 with luma ReferenceBlackWhite 64-196 gives 30, not 30.9).  JPEG at
 * quality 100 changes the samples of these images by at most one level,
 * which gives the RGB at most kJpegTwinTolerance.
 */
namespace
{

constexpr int kJpegTwinTolerance = 2;

/* Luma ReferenceBlackWhite 64-196, so that Y = 80 is RGB 30, not 80. */
constexpr float kStudioRefBlackWhite[6] = {64.0F,  196.0F, 128.0F,
                                           255.0F, 128.0F, 255.0F};

/* The Rec. 709 luma coefficients. */
constexpr float kRec709Coefficients[3] = {0.2125F, 0.7154F, 0.0721F};

/* JPEG and LZW both configured. */
class JpegRgba : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_JPEG) ||
            !TIFFIsCODECConfigured(COMPRESSION_LZW))
        {
            GTEST_SKIP() << "JPEG or LZW codec not configured";
        }
    }
};

/* The name of a layout, such as Tiles_40x33_22 for 2x2 subsampling. */
std::string layoutName(const PackedLayout &layout)
{
    return std::string(layout.name) + "_" + std::to_string(layout.width) + "x" +
           std::to_string(layout.length) + "_" + std::to_string(layout.hs) +
           std::to_string(layout.vs);
}

/* Name the layout in the failure messages of the parameterised tests. */
void PrintTo(const PackedLayout &layout, std::ostream *os)
{
    *os << layoutName(layout);
}

/* An RGBA raster of an image, top-left first, as TIFFGetR() and friends
 * take it apart. */
struct RgbaRaster
{
    uint32_t width = 0;
    uint32_t length = 0;
    std::vector<uint32_t> pixels;
};

/* Read @p mem with TIFFReadRGBAImageOriented(), top-left first, expecting
 * no diagnostics. */
void readRgbaImage(MemoryTiff &mem, RgbaRaster &raster)
{
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGEWIDTH, &raster.width), 1);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &raster.length), 1);
    raster.pixels.assign(static_cast<size_t>(raster.width) * raster.length, 0);
    ASSERT_EQ(TIFFReadRGBAImageOriented(tif.get(), raster.width, raster.length,
                                        raster.pixels.data(),
                                        ORIENTATION_TOPLEFT, 1),
              1);
    EXPECT_TRUE(capture.errors().empty());
}

/* Read @p mem with TIFFReadRGBAStrip() or TIFFReadRGBATile(), one strip or
 * tile at a time, into one raster, top-left first, expecting no
 * diagnostics.  Both return their rows bottom-up. */
void readRgbaByStrile(MemoryTiff &mem, RgbaRaster &raster)
{
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &raster.width), 1);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGELENGTH, &raster.length), 1);
    raster.pixels.assign(static_cast<size_t>(raster.width) * raster.length, 0);
    uint32_t strileWidth = raster.width;
    uint32_t strileLength = 0;
    if (TIFFIsTiled(t))
    {
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_TILEWIDTH, &strileWidth), 1);
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_TILELENGTH, &strileLength), 1);
    }
    else
    {
        ASSERT_EQ(TIFFGetFieldDefaulted(t, TIFFTAG_ROWSPERSTRIP, &strileLength),
                  1);
        strileLength = std::min(strileLength, raster.length);
    }
    std::vector<uint32_t> part(static_cast<size_t>(strileWidth) * strileLength);
    for (uint32_t y0 = 0; y0 < raster.length; y0 += strileLength)
    {
        const uint32_t rows = std::min(strileLength, raster.length - y0);
        for (uint32_t x0 = 0; x0 < raster.width; x0 += strileWidth)
        {
            const uint32_t columns = std::min(strileWidth, raster.width - x0);
            /* a strip raster has as many rows as the strip; a tile raster
             * always has a whole tile's */
            uint32_t partRows = rows;
            if (TIFFIsTiled(t))
            {
                ASSERT_EQ(TIFFReadRGBATile(t, x0, y0, part.data()), 1)
                    << "tile at " << x0 << "," << y0;
                partRows = strileLength;
            }
            else
            {
                ASSERT_EQ(TIFFReadRGBAStrip(t, y0, part.data()), 1)
                    << "strip at row " << y0;
            }
            for (uint32_t i = 0; i < rows; i++)
            {
                for (uint32_t j = 0; j < columns; j++)
                {
                    raster.pixels[static_cast<size_t>(y0 + i) * raster.width +
                                  x0 + j] =
                        part[static_cast<size_t>(partRows - 1 - i) *
                                 strileWidth +
                             j];
                }
            }
        }
    }
    EXPECT_TRUE(capture.errors().empty());
}

/* Read the strips of @p mem with libjpeg's own conversion
 * (JPEGCOLORMODE_RGB), into an RGBA raster with opaque alpha, top-left
 * first. */
void readJpegRgb(MemoryTiff &mem, RgbaRaster &raster)
{
    ErrorCapture capture;
    TiffPtr tif = adopt(mem.open("r", capture.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_FALSE(TIFFIsTiled(t));
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &raster.width), 1);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGELENGTH, &raster.length), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    const size_t count = static_cast<size_t>(raster.width) * raster.length;
    std::vector<uint8_t> rgb(count * 3);
    size_t done = 0;
    for (uint32_t s = 0; s < TIFFNumberOfStrips(t); s++)
    {
        const tmsize_t n = TIFFReadEncodedStrip(
            t, s, rgb.data() + done, static_cast<tmsize_t>(rgb.size() - done));
        ASSERT_GT(n, 0) << "strip " << s;
        done += static_cast<size_t>(n);
    }
    ASSERT_EQ(done, rgb.size());
    raster.pixels.assign(count, 0);
    for (size_t i = 0; i < count; i++)
    {
        raster.pixels[i] = static_cast<uint32_t>(rgb[i * 3]) |
                           (static_cast<uint32_t>(rgb[i * 3 + 1]) << 8) |
                           (static_cast<uint32_t>(rgb[i * 3 + 2]) << 16) |
                           0xFF000000U;
    }
    EXPECT_TRUE(capture.errors().empty());
}

/* Whether every R, G and B of @p actual is within @p tolerance of
 * @p expected, and every alpha is 255.  The failure names the worst
 * pixel. */
::testing::AssertionResult rastersMatch(const RgbaRaster &expected,
                                        const RgbaRaster &actual, int tolerance)
{
    if (expected.width != actual.width || expected.length != actual.length ||
        expected.pixels.size() != actual.pixels.size())
    {
        return ::testing::AssertionFailure()
               << "geometry " << actual.width << "x" << actual.length
               << ", expected " << expected.width << "x" << expected.length;
    }
    int worst = 0;
    size_t worstAt = 0;
    for (size_t i = 0; i < actual.pixels.size(); i++)
    {
        const uint32_t e = expected.pixels[i];
        const uint32_t a = actual.pixels[i];
        if (TIFFGetA(a) != 255)
        {
            return ::testing::AssertionFailure()
                   << "alpha " << TIFFGetA(a) << " at pixel " << i;
        }
        const int d = std::max({std::abs(static_cast<int>(TIFFGetR(e)) -
                                         static_cast<int>(TIFFGetR(a))),
                                std::abs(static_cast<int>(TIFFGetG(e)) -
                                         static_cast<int>(TIFFGetG(a))),
                                std::abs(static_cast<int>(TIFFGetB(e)) -
                                         static_cast<int>(TIFFGetB(a)))});
        if (d > worst)
        {
            worst = d;
            worstAt = i;
        }
    }
    if (worst <= tolerance)
    {
        return ::testing::AssertionSuccess();
    }
    const uint32_t e = expected.pixels[worstAt];
    const uint32_t a = actual.pixels[worstAt];
    return ::testing::AssertionFailure()
           << "worst difference " << worst << " > " << tolerance << " at ("
           << worstAt % actual.width << ", " << worstAt / actual.width
           << "): RGB (" << TIFFGetR(a) << ", " << TIFFGetG(a) << ", "
           << TIFFGetB(a) << "), expected (" << TIFFGetR(e) << ", "
           << TIFFGetG(e) << ", " << TIFFGetB(e) << ")";
}

/* Write @p layout as JPEG and as LZW with the same samples and tags, and
 * expect the RGBA rasters of the two to match, read whole and, if
 * @p byStrile, strip by strip or tile by tile. */
void expectJpegMatchesLzwTwin(const PackedLayout &layout,
                              const ColourTags &tags,
                              const YcbcrSamples &samples, bool byStrile)
{
    MemoryTiff jpeg;
    MemoryTiff lzw;
    ASSERT_NO_FATAL_FAILURE(
        writePackedYcbcr(jpeg, layout, COMPRESSION_JPEG, tags, samples));
    ASSERT_NO_FATAL_FAILURE(
        writePackedYcbcr(lzw, layout, COMPRESSION_LZW, tags, samples));
    RgbaRaster expected;
    RgbaRaster actual;
    ASSERT_NO_FATAL_FAILURE(readRgbaImage(lzw, expected));
    ASSERT_NO_FATAL_FAILURE(readRgbaImage(jpeg, actual));
    EXPECT_TRUE(rastersMatch(expected, actual, kJpegTwinTolerance))
        << "TIFFReadRGBAImageOriented()";
    if (byStrile)
    {
        RgbaRaster pieces;
        ASSERT_NO_FATAL_FAILURE(readRgbaByStrile(jpeg, pieces));
        EXPECT_TRUE(rastersMatch(expected, pieces, kJpegTwinTolerance))
            << (layout.tile != 0 ? "TIFFReadRGBATile()"
                                 : "TIFFReadRGBAStrip()");
    }
}

/* The JPEGCOLORMODE that TIFFRGBAImageBegin() leaves on a handle of
 * @p mem. */
int colourModeAfterBegin(MemoryTiff &mem)
{
    TiffPtr tif = adopt(mem.open("r"));
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return -1;
    }
    char emsg[1024] = "";
    TIFFRGBAImage img = {};
    if (TIFFRGBAImageBegin(&img, tif.get(), 0, emsg) != 1)
    {
        ADD_FAILURE() << "TIFFRGBAImageBegin(): " << emsg;
        return -1;
    }
    int mode = -1;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEGCOLORMODE, &mode), 1);
    TIFFRGBAImageEnd(&img);
    return mode;
}

/* A 32x32 image in one strip at 2x2 subsampling. */
constexpr PackedLayout kStrip22 = {"Strip22", 32, 32, 2, 2, 0, 0};

} // namespace

/* The issue's case: Y = 80 with luma ReferenceBlackWhite 64-196 is RGB 30
 * through LZW, and was 80 through JPEG. */
TEST_F(JpegRgba, ReferenceBlackWhiteIsApplied)
{
    expectJpegMatchesLzwTwin(kStrip22, {kStudioRefBlackWhite, nullptr},
                             {false, 80, 128, 128}, true);
}

/* Rec. 709 coefficients: (36, 89, 121) through LZW, (41, 92, 119) with
 * libjpeg's JFIF equations. */
TEST_F(JpegRgba, YCbCrCoefficientsAreApplied)
{
    expectJpegMatchesLzwTwin(kStrip22, {nullptr, kRec709Coefficients},
                             {false, 80, 150, 100}, true);
}

/* The TIFF 6.0 default ReferenceBlackWhite, 0-255 for chroma too, is
 * inappropriate for YCbCr (Technical Note #2), but libtiff applies an
 * explicit value as it is for the other codecs, and now for JPEG too:
 * neutral chroma is then strongly tinted, not grey. */
TEST_F(JpegRgba, LiteralFullRangeReferenceBlackWhiteIsApplied)
{
    static const float kFullRange[6] = {0.0F,   255.0F, 0.0F,
                                        255.0F, 0.0F,   255.0F};
    expectJpegMatchesLzwTwin(kStrip22, {kFullRange, nullptr},
                             {false, 80, 128, 128}, false);
}

/* A 1x16 image is smaller than one 2x2 block across (#1226). */
TEST_F(JpegRgba, SmallerThanOneBlockAppliesTags)
{
    const PackedLayout layout = {"Narrow", 1, 16, 2, 2, 0, 0};
    expectJpegMatchesLzwTwin(layout, {kStudioRefBlackWhite, nullptr},
                             {false, 80, 128, 128}, true);
}

/* Tags that differ from JFIF's by more than the tolerances (0.0005 for the
 * coefficients, 0.5 for ReferenceBlackWhite) are applied, and the handle
 * is left in JPEGCOLORMODE_RAW. */
TEST_F(JpegRgba, TagsJustOutsideTheTolerancesAreApplied)
{
    static const float kWhite256[6] = {0.0F,   256.0F, 128.0F,
                                       255.0F, 128.0F, 255.0F};
    static const float kRed2996[3] = {0.2996F, 0.587F, 0.114F};
    for (const ColourTags &tags :
         {ColourTags{kWhite256, nullptr}, ColourTags{nullptr, kRed2996}})
    {
        SCOPED_TRACE(tags.refBlackWhite != nullptr ? "ReferenceBlackWhite"
                                                   : "YCbCrCoefficients");
        expectJpegMatchesLzwTwin(kStrip22, tags, kSmoothSamples, false);
        MemoryTiff jpeg;
        ASSERT_NO_FATAL_FAILURE(writePackedYcbcr(
            jpeg, kStrip22, COMPRESSION_JPEG, tags, kSmoothSamples));
        EXPECT_EQ(colourModeAfterBegin(jpeg), JPEGCOLORMODE_RAW);
    }
}

/* Data converted by the RGBA interface itself is read raw, so Begin leaves
 * the handle in JPEGCOLORMODE_RAW, and End does not restore the mode the
 * caller had set. */
TEST_F(JpegRgba, NativeConversionLeavesRawColourMode)
{
    MemoryTiff jpeg;
    ASSERT_NO_FATAL_FAILURE(writePackedYcbcr(jpeg, kStrip22, COMPRESSION_JPEG,
                                             {kStudioRefBlackWhite, nullptr},
                                             kSmoothSamples));
    EXPECT_EQ(colourModeAfterBegin(jpeg), JPEGCOLORMODE_RAW);

    TiffPtr tif = adopt(jpeg.open("r"));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB),
              1);
    std::vector<uint32_t> raster(32 * 32);
    ASSERT_EQ(TIFFReadRGBAImage(tif.get(), 32, 32, raster.data(), 1), 1);
    int mode = -1;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEGCOLORMODE, &mode), 1);
    EXPECT_EQ(mode, JPEGCOLORMODE_RAW);
}

/* Tags equal to JFIF's, or within the tolerances of them, leave the
 * conversion to libjpeg, whose chroma interpolation is closer on natural
 * images and which is faster: the RGBA raster is exactly what libjpeg
 * gives, and Begin leaves the handle in JPEGCOLORMODE_RGB. */
TEST_F(JpegRgba, JfifTagsUseLibjpeg)
{
    static const float kJfifRefBlackWhite[6] = {0.0F,   255.0F, 128.0F,
                                                255.0F, 128.0F, 255.0F};
    static const float kWhite2554[6] = {0.0F,   255.4F, 128.0F,
                                        255.0F, 128.0F, 255.0F};
    static const float kRed2994[3] = {0.2994F, 0.587F, 0.114F};
    const struct
    {
        const char *name;
        ColourTags tags;
    } cases[] = {
        {"no colour tags", {nullptr, nullptr}},
        {"explicit JFIF ReferenceBlackWhite", {kJfifRefBlackWhite, nullptr}},
        {"white 255.4", {kWhite2554, nullptr}},
        {"red coefficient 0.2994", {nullptr, kRed2994}},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.name);
        MemoryTiff jpeg;
        ASSERT_NO_FATAL_FAILURE(writePackedYcbcr(
            jpeg, kStrip22, COMPRESSION_JPEG, c.tags, kSmoothSamples));
        RgbaRaster expected;
        RgbaRaster actual;
        ASSERT_NO_FATAL_FAILURE(readJpegRgb(jpeg, expected));
        ASSERT_NO_FATAL_FAILURE(readRgbaImage(jpeg, actual));
        EXPECT_TRUE(rastersMatch(expected, actual, 0));
        EXPECT_EQ(colourModeAfterBegin(jpeg), JPEGCOLORMODE_RGB);
    }
}

/* 2x4 subsampling is valid JPEG, but Technical Note #2 does not allow
 * vertical subsampling greater than horizontal, and the RGBA interface has
 * no routine to convert it: libjpeg still converts it, and the colour tags
 * are still ignored for it. */
TEST_F(JpegRgba, UnsupportedSubsamplingKeepsLibjpeg)
{
    const PackedLayout layout = {"Strip24", 32, 32, 2, 4, 0, 0};
    MemoryTiff jpeg;
    ASSERT_NO_FATAL_FAILURE(writePackedYcbcr(jpeg, layout, COMPRESSION_JPEG,
                                             {kStudioRefBlackWhite, nullptr},
                                             kSmoothSamples));
    RgbaRaster expected;
    RgbaRaster actual;
    ASSERT_NO_FATAL_FAILURE(readJpegRgb(jpeg, expected));
    ASSERT_NO_FATAL_FAILURE(readRgbaImage(jpeg, actual));
    EXPECT_TRUE(rastersMatch(expected, actual, 0));
    EXPECT_EQ(colourModeAfterBegin(jpeg), JPEGCOLORMODE_RGB);
}

/* Colour tags that the RGBA conversion rejects (here a zero green
 * coefficient) are ignored for JPEG, as before, rather than making the
 * image unreadable: libjpeg converts it. */
TEST_F(JpegRgba, InvalidColourTagsKeepLibjpeg)
{
    static const float kZeroGreen[3] = {0.299F, 0.0F, 0.114F};
    MemoryTiff jpeg;
    ASSERT_NO_FATAL_FAILURE(writePackedYcbcr(jpeg, kStrip22, COMPRESSION_JPEG,
                                             {nullptr, kZeroGreen},
                                             kSmoothSamples));
    RgbaRaster expected;
    RgbaRaster actual;
    ASSERT_NO_FATAL_FAILURE(readJpegRgb(jpeg, expected));
    ASSERT_NO_FATAL_FAILURE(readRgbaImage(jpeg, actual));
    EXPECT_TRUE(rastersMatch(expected, actual, 0));
    EXPECT_EQ(colourModeAfterBegin(jpeg), JPEGCOLORMODE_RGB);
}

namespace
{

class JpegRgbaSubsampling : public JpegRgba,
                            public ::testing::WithParamInterface<PackedLayout>
{
};

/* Every subsampling the RGBA interface can convert, in one strip, in
 * strips of eight rows of blocks, and in tiles with partial right and
 * bottom edges, with both colour tags and smooth samples. */
std::vector<PackedLayout> subsampledLayouts()
{
    static const struct
    {
        uint16_t hs;
        uint16_t vs;
    } kSubsamplings[] = {{1, 1}, {2, 1}, {2, 2}, {4, 1}, {4, 2}, {1, 2}};
    std::vector<PackedLayout> layouts;
    for (const auto &s : kSubsamplings)
    {
        /* a JPEG tile holds whole MCUs of 8 blocks of samples */
        const uint32_t tile = std::max<uint32_t>(16, 8U * std::max(s.hs, s.vs));
        layouts.push_back({"OneStrip", 40, 33, s.hs, s.vs, 0, 0});
        layouts.push_back({"Strips", 40, 33, s.hs, s.vs, 8U * s.vs, 0});
        layouts.push_back({"Tiles", 40, 33, s.hs, s.vs, 0, tile});
        layouts.push_back({"Tiles", 64, 40, s.hs, s.vs, 0, tile});
    }
    return layouts;
}

} // namespace

TEST_P(JpegRgbaSubsampling, MatchesLzwTwin)
{
    static const ColourTags kBoth = {kStudioRefBlackWhite, kRec709Coefficients};
    expectJpegMatchesLzwTwin(GetParam(), kBoth, kSmoothSamples, true);
}

INSTANTIATE_TEST_SUITE_P(Layouts, JpegRgbaSubsampling,
                         ::testing::ValuesIn(subsampledLayouts()),
                         [](const ::testing::TestParamInfo<PackedLayout> &info)
                         { return layoutName(info.param); });

/*
 * Only contiguous YCbCr is up-sampled by JPEGCOLORMODE_RGB, so changing the
 * PlanarConfiguration must recompute the up-sampling, and with it the
 * scanline and strip sizes.  They kept the separate-plane values, and
 * TIFFWriteScanline() handed libjpeg rows shorter than it read (#1187).
 */
TEST_F(Jpeg, PlanarConfigurationChangeRecomputesUpsampling)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    const tmsize_t separate = TIFFScanlineSize(tif);

    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    const tmsize_t contig = TIFFScanlineSize(tif);
    /* Up-sampled RGB: three bytes a pixel. */
    EXPECT_EQ(contig, 16 * 3);
    EXPECT_NE(contig, separate);
    /* Setting the colour mode again recomputes nothing new. */
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
    EXPECT_EQ(TIFFScanlineSize(tif), contig);
    TIFFClose(tif);
}

#ifdef TIFFTEST_HAVE_JPEG12
/* Write one 64x16 RGB JPEG strip of the given precision; return what
 * TIFFWriteEncodedStrip() returns. */
static tmsize_t writeJpegPage(TIFF *tif, uint16_t bits)
{
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 64), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bits), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 16), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG), 1);
    const tmsize_t size = TIFFStripSize(tif);
    std::vector<uint8_t> strip(static_cast<size_t>(size), 0);
    return TIFFWriteEncodedStrip(tif, 0, strip.data(), size);
}

/* The precision of the frame of strip 0 of the current directory, or 0. */
static int jpegFramePrecision(TIFF *tif)
{
    const tmsize_t rawSize = TIFFRawStripSize(tif, 0);
    if (rawSize <= 0)
    {
        return 0;
    }
    std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
    if (TIFFReadRawStrip(tif, 0, raw.data(), rawSize) != rawSize)
    {
        return 0;
    }
    size_t i = 2;
    while (i + 4 < raw.size() && raw[i] == 0xFF && raw[i + 1] != 0xC0 &&
           raw[i + 1] != 0xC1)
    {
        i += 2 + ((static_cast<size_t>(raw[i + 2]) << 8) | raw[i + 3]);
    }
    return i + 4 < raw.size() ? raw[i + 4] : 0;
}

/*
 * TIFFWriteDirectory() shuts the encoder down before writing.  When the
 * write then fails and the application goes on writing on the handle, the
 * next image must set the encoder up again (#1227).  It was not: the image
 * was encoded with the setup of the previous one, here a 12-bit image by
 * the 8-bit encoder, with an 8-bit frame.
 */
TEST_F(Jpeg, FailedDirectoryWriteSetsTheEncoderUpAgain)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    ASSERT_GT(writeJpegPage(tif, 8), 0);
    mem.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteDirectory(tif), 0);
    mem.resetFaults();
    ASSERT_GT(writeJpegPage(tif, 12), 0);
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
    TIFFClose(tif);

    tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    bool found = false;
    do
    {
        uint16_t bits = 0;
        TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bits);
        if (bits == 12)
        {
            found = true;
            EXPECT_EQ(jpegFramePrecision(tif), 12);
        }
    } while (TIFFReadDirectory(tif));
    EXPECT_TRUE(found);
    TIFFClose(tif);
}

/*
 * The reverse, as in #1227: after a 12-bit image, the handle's JPEG codec
 * does not return to 8 bits, so the 8-bit image now fails with an error
 * when the encoder is set up again, rather than being written with a
 * 12-bit frame.
 */
TEST_F(Jpeg, FailedDirectoryWriteRefusesAPrecisionItCannotSetUp)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    ASSERT_GT(writeJpegPage(tif, 12), 0);
    mem.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteDirectory(tif), 0);
    mem.resetFaults();
    EXPECT_EQ(writeJpegPage(tif, 8), static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain("BitsPerSample 8 not allowed for JPEG"));

    /* The refused write leaves the 12-bit strip, which is not put in a
     * directory that says 8 bits. */
    EXPECT_NE(TIFFGetStrileByteCount(tif, 0), 0U);
    EXPECT_EQ(TIFFWriteDirectory(tif), 0);
    EXPECT_TRUE(capture.errorsContain("no longer match the strips or tiles"));

    /* It can still be written with its own tags. */
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 12), 1);
    EXPECT_EQ(TIFFWriteDirectory(tif), 1);
    TIFFClose(tif);
    tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    uint16_t bits = 0;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bits), 1);
    EXPECT_EQ(bits, 12);
    EXPECT_EQ(jpegFramePrecision(tif), 12);
    TIFFClose(tif);
}
#endif
