/*
 * Black-box tests of the SGI LogLuv/LogL codecs (tif_luv.c) through the
 * public API: COMPRESSION_SGILOG (run-length coded 32-bit LogLuv or
 * 16-bit LogL) and COMPRESSION_SGILOG24 (packed 24-bit LogLuv).
 *
 * These tests characterise the current behaviour before any internal
 * refactoring.  Where behaviour is surprising, or a known defect is
 * involved, it is pinned with a comment citing the issue rather than
 * asserting what might be preferable.
 *
 * The user-facing data format is selected with the TIFFTAG_SGILOGDATAFMT
 * pseudo-tag, which exists only once the compression tag has installed
 * the codec, and which rewrites BitsPerSample/SampleFormat (and so the
 * scanline size); the ordering requirements are pinned below.  All
 * encoding uses SGILOGENCODE_NODITHER so that encoded values are
 * deterministic (SGILOG24 defaults to RANDITHER).
 *
 * Decoder robustness is tested with hand-assembled strips (RawTiff),
 * including a golden decode of the documented run/literal stream layout.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"

using tifftest::ErrorCapture;
using tifftest::isDiag;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

namespace
{

/* TIFFTAG_SGILOGDATAFMT reads back as this before the data format has
 * been chosen or guessed (tif_luv.c's SGILOGDATAFMT_UNKNOWN, which
 * tiff.h does not export). */
constexpr int kDataFmtUnknown = -1;

// Every test skips when the codecs are not compiled in (both schemes
// come from the one LOGLUV_SUPPORT module).
class Luv : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_SGILOG) ||
            !TIFFIsCODECConfigured(COMPRESSION_SGILOG24))
        {
            GTEST_SKIP() << "SGILog codecs not configured";
        }
    }
};

// Set the fields of a LogLuv colour image.  The compression tag must
// precede TIFFTAG_SGILOGDATAFMT (pinned in DataFmtPseudoTagLifecycle).
void setLuvFields(TIFF *tif, uint32_t width, uint32_t length,
                  uint32_t rowsPerStrip, uint16_t compression, int datafmt)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, compression), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGLUV), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, datafmt), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
              1);
}

// Set the fields of a LogL greyscale image (COMPRESSION_SGILOG only).
void setLogLFields(TIFF *tif, uint32_t width, uint32_t length, int datafmt)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGL), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, datafmt), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
              1);
}

// Write a 16-bit LogLuv image, one scanline at a time, in the given mode.
void writeLuv16(MemoryTiff &mem, const char *mode, uint16_t compression,
                const std::vector<int16_t> &pixels, uint32_t width,
                uint32_t length, uint32_t rowsPerStrip)
{
    ErrorCapture capture;
    TIFF *w = mem.open(mode, capture.options());
    ASSERT_NE(w, nullptr);
    setLuvFields(w, width, length, rowsPerStrip, compression,
                 SGILOGDATAFMT_16BIT);
    for (uint32_t y = 0; y < length; y++)
    {
        std::vector<int16_t> row(&pixels[static_cast<size_t>(y) * width * 3],
                                 &pixels[static_cast<size_t>(y) * width * 3] +
                                     static_cast<size_t>(width) * 3);
        ASSERT_EQ(TIFFWriteScanline(w, row.data(), y, 0), 1) << y;
    }
    TIFFClose(w);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

// Read a 16-bit LogLuv/LogL image back, expecting no diagnostics.
std::vector<int16_t> readBack16(MemoryTiff &mem, uint32_t width,
                                uint32_t length, uint32_t samplesPerPixel)
{
    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    EXPECT_NE(r, nullptr);
    std::vector<int16_t> out(static_cast<size_t>(width) * length *
                             samplesPerPixel);
    if (r != nullptr)
    {
        EXPECT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT),
                  1);
        for (uint32_t y = 0; y < length; y++)
        {
            EXPECT_EQ(
                TIFFReadScanline(
                    r, &out[static_cast<size_t>(y) * width * samplesPerPixel],
                    y, 0),
                1)
                << y;
        }
        EXPECT_TRUE(capture.errors().empty());
        EXPECT_TRUE(capture.warnings().empty());
        TIFFClose(r);
    }
    return out;
}

/* A 16-bit u or v channel value that survives the 8-bit encoding
 * exactly: the value the decoder produces for the given encoded byte
 * (Luv32toLuv48's expression), which the encoder maps back to the same
 * byte.  `code` is the encoded 8-bit value, 0..255. */
int16_t chroma16FromCode(int code)
{
    const double uv = 1. / 410. * (code + .5);
    return static_cast<int16_t>(uv * (1 << 15));
}

// Build a one-IFD SGILog file around a hand-assembled strip.
void buildSgiLogFile(MemoryTiff &mem, uint16_t compression,
                     const std::vector<uint8_t> &strip, uint32_t width,
                     uint32_t length)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(strip.data(), strip.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {width}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {length}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {16, 16, 16}),
        raw.entryShort(TIFFTAG_COMPRESSION, {compression}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_LOGLUV}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {3}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {length}),
        raw.entryShort(TIFFTAG_SAMPLEFORMAT,
                       {SAMPLEFORMAT_INT, SAMPLEFORMAT_INT, SAMPLEFORMAT_INT}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                      {static_cast<uint32_t>(strip.size())}),
    });
    mem.data() = raw.bytes();
}

// Read strip 0 of a hand-built file as raw 32-bit codes.
std::vector<uint32_t> decodeRawCodes(MemoryTiff &mem, size_t npixels,
                                     ErrorCapture &capture, tmsize_t &result)
{
    TIFF *r = mem.open("r", capture.options());
    EXPECT_NE(r, nullptr);
    std::vector<uint32_t> out(npixels, 0xAAAAAAAAu);
    result = -1;
    if (r != nullptr)
    {
        EXPECT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW), 1);
        const tmsize_t size = static_cast<tmsize_t>(npixels) * 4;
        result = TIFFReadEncodedStrip(r, 0, out.data(), size);
        TIFFClose(r);
    }
    return out;
}

} // namespace

TEST_F(Luv, CodecsAreRegistered)
{
    const TIFFCodec *codec = TIFFFindCODEC(COMPRESSION_SGILOG);
    ASSERT_NE(codec, nullptr);
    EXPECT_STREQ(codec->name, "SGILog");
    codec = TIFFFindCODEC(COMPRESSION_SGILOG24);
    ASSERT_NE(codec, nullptr);
    EXPECT_STREQ(codec->name, "SGILog24");
}

TEST_F(Luv, DataFmtPseudoTagLifecycle)
{
    /* TIFFTAG_SGILOGDATAFMT is a codec pseudo-tag: it does not exist
     * until the compression tag has installed the codec, it defaults to
     * "unknown" (-1), and setting it rewrites BitsPerSample and
     * SampleFormat, and with them the scanline size.  It must therefore
     * be set before size queries and scanline I/O. */
    constexpr uint32_t kWidth = 5;
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);

    /* Before the compression tag, the pseudo-tag is unknown. */
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT), 0);
    EXPECT_FALSE(capture.errors().empty());

    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGLUV), 1);

    int fmt = 42;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
    EXPECT_EQ(fmt, kDataFmtUnknown);

    /* An out-of-range format is rejected with a diagnostic, and the
     * stored format is left unchanged (#991). */
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, 42), 0);
    EXPECT_TRUE(capture.errorsContain("Unknown data format"));
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
    EXPECT_EQ(fmt, kDataFmtUnknown);

    /* Each format rewrites the sample layout the app sees. */
    uint16_t bps = 0, sampleFormat = 0;
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_BITSPERSAMPLE, &bps), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_SAMPLEFORMAT, &sampleFormat), 1);
    EXPECT_EQ(bps, 16);
    EXPECT_EQ(sampleFormat, SAMPLEFORMAT_INT);
    EXPECT_EQ(TIFFScanlineSize(w), static_cast<tmsize_t>(kWidth * 3 * 2));

    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_BITSPERSAMPLE, &bps), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_SAMPLEFORMAT, &sampleFormat), 1);
    EXPECT_EQ(bps, 32);
    EXPECT_EQ(sampleFormat, SAMPLEFORMAT_IEEEFP);
    EXPECT_EQ(TIFFScanlineSize(w), static_cast<tmsize_t>(kWidth * 3 * 4));
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
    EXPECT_EQ(fmt, SGILOGDATAFMT_FLOAT);

    /* SGILOGDATAFMT_RAW additionally forces one sample per pixel. */
    uint16_t spp = 0;
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_SAMPLESPERPIXEL, &spp), 1);
    EXPECT_EQ(spp, 1);
    EXPECT_EQ(TIFFScanlineSize(w), static_cast<tmsize_t>(kWidth * 4));
    TIFFClose(w);
}

TEST_F(Luv, RejectedDataFmtKeepsPreviousFormatIssue991)
{
    /* #991: a rejected TIFFTAG_SGILOGDATAFMT value must not replace the
     * stored format.  Previously the invalid value was stored before it
     * was validated, so a later read failed (before decoder setup) or
     * reported success without writing the caller's buffer (after RAW
     * decoder setup). */
    constexpr uint32_t kWidth = 4;
    constexpr uint32_t kLength = 2;
    std::vector<uint32_t> codes;
    codes.reserve(static_cast<size_t>(kWidth) * kLength);
    for (uint32_t i = 0; i < kWidth * kLength; i++)
    {
        codes.push_back(0x340256C2u + i);
    }
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setLuvFields(w, kWidth, kLength, kLength, COMPRESSION_SGILOG,
                     SGILOGDATAFMT_RAW);
        for (uint32_t y = 0; y < kLength; y++)
        {
            ASSERT_EQ(TIFFWriteScanline(
                          w, &codes[static_cast<size_t>(y) * kWidth], y, 0),
                      1);
        }
        TIFFClose(w);
        EXPECT_TRUE(capture.errors().empty());
    }

    /* Rejected before the decoder is set up: the format stays unknown
     * and the first read still guesses 16-bit and succeeds. */
    {
        ErrorCapture capture;
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, 99), 0);
        EXPECT_TRUE(capture.errorsContain("Unknown data format"));
        int fmt = 42;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
        EXPECT_EQ(fmt, kDataFmtUnknown);
        std::vector<int16_t> row(static_cast<size_t>(kWidth) * 3, 0);
        EXPECT_EQ(TIFFReadScanline(r, row.data(), 0, 0), 1);
        EXPECT_EQ(row[0], 0x3402); /* L of the first code */
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
        EXPECT_EQ(fmt, SGILOGDATAFMT_16BIT);
        TIFFClose(r);
    }

    /* Rejected after RAW decoder setup: the format stays RAW and the
     * next row is still written to the caller's buffer. */
    {
        ErrorCapture capture;
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW), 1);
        std::vector<uint32_t> row(kWidth, 0xAAAAAAAAu);
        ASSERT_EQ(TIFFReadScanline(r, row.data(), 0, 0), 1);
        EXPECT_EQ(row,
                  std::vector<uint32_t>(codes.begin(), codes.begin() + kWidth));
        EXPECT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, 99), 0);
        int fmt = 42;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
        EXPECT_EQ(fmt, SGILOGDATAFMT_RAW);
        std::fill(row.begin(), row.end(), 0xAAAAAAAAu);
        ASSERT_EQ(TIFFReadScanline(r, row.data(), 1, 0), 1);
        EXPECT_EQ(row,
                  std::vector<uint32_t>(codes.begin() + kWidth, codes.end()));
        TIFFClose(r);
    }
}

TEST_F(Luv, RejectedEncodeMethodKeepsPreviousMethod)
{
    /* A rejected TIFFTAG_SGILOGENCODE value must not replace the stored
     * method either.  Y below encodes to the 16-bit LogL value
     * Le = 256 * (log2(Y) + 64) = 16384.99: NODITHER truncates every
     * pixel to 16384, whereas dithering (adding a random value in
     * [-0.5, 0.5] before truncating) would give 16385 for about half of
     * them. */
    constexpr uint32_t kWidth = 64;
    const float y = static_cast<float>(std::exp2(0.99 / 256.));
    std::vector<float> pixels;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        pixels.push_back(y);
        pixels.push_back(y);
        pixels.push_back(y);
    }
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG, SGILOGDATAFMT_FLOAT);
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_SGILOGENCODE, 99), 0);
        EXPECT_TRUE(capture.errorsContain("Unknown encoding"));
        ASSERT_EQ(TIFFWriteScanline(w, pixels.data(), 0, 0), 1);
        TIFFClose(w);
    }
    const std::vector<int16_t> out = readBack16(mem, kWidth, 1, 3);
    ASSERT_EQ(out.size(), pixels.size());
    for (uint32_t x = 0; x < kWidth; x++)
    {
        EXPECT_EQ(out[static_cast<size_t>(x) * 3], 16384) << x;
    }
}

TEST_F(Luv, FloatXYZRoundTripWithinTolerance)
{
    /* SGILOG is lossy for float input: 16-bit log luminance quantises Y
     * to a relative step of 2^(1/256) (max error 2^(1/512)-1, about
     * 0.14%), and u'v' chromaticity is quantised to 8 bits (absolute
     * step 1/410), which the XYZ reconstruction spreads into X and Z.
     * Empirically the pixels below round-trip with a maximum relative
     * error of about 0.0014 in Y and 0.027 in X/Z; the bounds assert
     * a little above that. */
    constexpr uint32_t kWidth = 3;
    constexpr uint32_t kLength = 4;
    constexpr uint32_t kRowsPerStrip = 2; /* two strips */
    const float pixels[kWidth * kLength][3] = {
        {1.f, 1.f, 1.f}, /* neutral white [1 1 1] */
        {0.5f, 0.4f, 0.3f},    {0.1f, 0.2f, 0.3f},
        {2.5f, 3.0f, 1.5f},    {1e-3f, 2e-3f, 1.5e-3f},
        {1e4f, 9e3f, 8e3f},    {0.f, 0.f, 0.f}, /* black is exact */
        {0.21f, 0.18f, 0.13f}, {7.f, 5.f, 11.f},
        {0.9f, 1.1f, 1.3f},    {3e2f, 2e2f, 1e2f},
        {0.05f, 0.06f, 0.04f},
    };

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLuvFields(w, kWidth, kLength, kRowsPerStrip, COMPRESSION_SGILOG,
                 SGILOGDATAFMT_FLOAT);
    for (uint32_t y = 0; y < kLength; y++)
    {
        float row[kWidth * 3];
        std::memcpy(row, pixels[static_cast<size_t>(y) * kWidth], sizeof(row));
        ASSERT_EQ(TIFFWriteScanline(w, row, y, 0), 1) << y;
    }
    TIFFClose(w);
    EXPECT_TRUE(capture.errors().empty());

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    /* Whatever format the app wrote, the file advertises the encoded
     * layout: 16-bit signed, three samples per pixel. */
    uint16_t bps = 0, sampleFormat = 0, spp = 0;
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_BITSPERSAMPLE, &bps), 1);
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_SAMPLEFORMAT, &sampleFormat), 1);
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_SAMPLESPERPIXEL, &spp), 1);
    EXPECT_EQ(bps, 16);
    EXPECT_EQ(sampleFormat, SAMPLEFORMAT_INT);
    EXPECT_EQ(spp, 3);

    ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT), 1);
    EXPECT_EQ(TIFFNumberOfStrips(r), 2u);
    for (uint32_t y = 0; y < kLength; y++)
    {
        float row[kWidth * 3] = {0};
        ASSERT_EQ(TIFFReadScanline(r, row, y, 0), 1) << y;
        for (uint32_t x = 0; x < kWidth; x++)
        {
            const float *in = pixels[y * kWidth + x];
            const float *out = &row[static_cast<size_t>(x) * 3];
            if (in[1] == 0.f)
            {
                /* Zero luminance encodes Le = 0 and decodes to exact
                 * black. */
                EXPECT_EQ(out[0], 0.f);
                EXPECT_EQ(out[1], 0.f);
                EXPECT_EQ(out[2], 0.f);
                continue;
            }
            EXPECT_NEAR(out[1], in[1], 0.003 * in[1]) << y << "," << x;
            EXPECT_NEAR(out[0], in[0], 0.04 * in[0]) << y << "," << x;
            EXPECT_NEAR(out[2], in[2], 0.04 * in[2]) << y << "," << x;
        }
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
}

TEST_F(Luv, SixteenBitRoundTrip)
{
    /* In the 16-bit data format the L channel is stored verbatim in the
     * top 16 bits of the 32-bit code, so it round-trips exactly for any
     * value, sign bit included.  u and v are quantised to 8 bits: a
     * value the decoder itself produces (chroma16FromCode) round-trips
     * exactly; an arbitrary value comes back within the quantisation
     * step of 2^15/410, about 80, of itself. */
    constexpr uint32_t kWidth = 6;
    constexpr uint32_t kLength = 2;
    const int16_t ue = chroma16FromCode(86);  /* near u' neutral */
    const int16_t ve = chroma16FromCode(194); /* near v' neutral */
    std::vector<int16_t> pixels;
    const int16_t lvalues[kWidth] = {0, 1, 3314, 13314, 30000, -5};
    for (int16_t l : lvalues) /* row 0: varied L (literals) */
    {
        pixels.push_back(l);
        pixels.push_back(ue);
        pixels.push_back(ve);
    }
    for (uint32_t x = 0; x < kWidth; x++) /* row 1: uniform (runs) */
    {
        pixels.push_back(20000);
        pixels.push_back(ue);
        pixels.push_back(ve);
    }

    MemoryTiff mem;
    writeLuv16(mem, "w", COMPRESSION_SGILOG, pixels, kWidth, kLength, kLength);
    const std::vector<int16_t> out = readBack16(mem, kWidth, kLength, 3);
    EXPECT_EQ(out, pixels);

    /* Arbitrary (not exactly representable) chroma values survive
     * within the 8-bit quantisation step. */
    std::vector<int16_t> rough;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        rough.push_back(13314);
        rough.push_back(static_cast<int16_t>(6898 + 13 * x));
        rough.push_back(static_cast<int16_t>(15522 - 7 * x));
    }
    MemoryTiff mem2;
    writeLuv16(mem2, "w", COMPRESSION_SGILOG, rough, kWidth, 1, 1);
    const std::vector<int16_t> roughOut = readBack16(mem2, kWidth, 1, 3);
    ASSERT_EQ(roughOut.size(), rough.size());
    for (size_t i = 0; i < rough.size(); i++)
    {
        if (i % 3 == 0)
        {
            EXPECT_EQ(roughOut[i], rough[i]) << i; /* L exact */
        }
        else
        {
            EXPECT_NEAR(roughOut[i], rough[i], 41) << i;
        }
    }
}

TEST_F(Luv, BigTiffNativeOrderRoundTrip)
{
    /* The same 16-bit round trip through a native-order BigTIFF file.
     * Opposite-order writing is tested in
     * CrossEndianWriteRoundTripsIssue1016. */
    constexpr uint32_t kWidth = 4;
    std::vector<int16_t> pixels;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        pixels.push_back(static_cast<int16_t>(13314 + 101 * x));
        pixels.push_back(chroma16FromCode(90));
        pixels.push_back(chroma16FromCode(190));
    }
    MemoryTiff mem;
    writeLuv16(mem, "w8", COMPRESSION_SGILOG, pixels, kWidth, 1, 1);
    EXPECT_EQ(readBack16(mem, kWidth, 1, 3), pixels);
}

TEST_F(Luv, CrossEndianWriteRoundTripsIssue1016)
{
    /* #1016: writing to an opposite-byte-order file must neither modify
     * the caller's native-order buffer nor change the encoded values: the
     * SGILog codestream is byte-order independent.  Previously
     * LogLuvSetupEncode did not reset tif_postdecode, which the write
     * path uses as the pre-encode byte swab, so the buffer was swapped in
     * place and the swapped values were encoded.  Each user data format
     * (16-bit, raw, float) and the LogL photometric are covered, in both
     * file byte orders. */
    constexpr uint32_t kWidth = 4;
    const int16_t ue = chroma16FromCode(90), ve = chroma16FromCode(190);
    const std::vector<int16_t> luv16 = {
        13314, ue, ve, 20000, ue, ve, 30000, ue, ve, 5000, ue, ve,
    };
    for (const char *mode : {"wl", "wb"})
    {
        SCOPED_TRACE(mode);

        /* 16-bit LogLuv: SGILOG is exact, and SGILOG24 (which quantises)
         * must decode the same as a native-order file. */
        for (uint16_t compression : {COMPRESSION_SGILOG, COMPRESSION_SGILOG24})
        {
            SCOPED_TRACE(compression);
            std::vector<int16_t> outs[2];
            for (int pass = 0; pass < 2; pass++)
            {
                MemoryTiff mem;
                ErrorCapture capture;
                TIFF *w = mem.open(pass == 0 ? "w" : mode, capture.options());
                ASSERT_NE(w, nullptr);
                setLuvFields(w, kWidth, 1, 1, compression, SGILOGDATAFMT_16BIT);
                std::vector<int16_t> buf = luv16;
                ASSERT_EQ(TIFFWriteScanline(w, buf.data(), 0, 0), 1);
                EXPECT_EQ(buf, luv16); /* caller's buffer is unchanged */
                TIFFClose(w);
                EXPECT_TRUE(capture.errors().empty());
                outs[pass] = readBack16(mem, kWidth, 1, 3);
            }
            if (compression == COMPRESSION_SGILOG)
            {
                EXPECT_EQ(outs[1], luv16);
            }
            EXPECT_EQ(outs[1], outs[0]);
        }

        /* Raw 32-bit codes. */
        {
            const std::vector<uint32_t> codes = {0x340256C2u, 0x4E205AB0u,
                                                 0x75305AB0u, 0x13885AB0u};
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open(mode, capture.options());
            ASSERT_NE(w, nullptr);
            setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG,
                         SGILOGDATAFMT_RAW);
            std::vector<uint32_t> buf = codes;
            ASSERT_EQ(TIFFWriteScanline(w, buf.data(), 0, 0), 1);
            EXPECT_EQ(buf, codes);
            TIFFClose(w);
            tmsize_t result = -1;
            const std::vector<uint32_t> out =
                decodeRawCodes(mem, kWidth, capture, result);
            EXPECT_EQ(result, static_cast<tmsize_t>(kWidth * 4));
            EXPECT_EQ(out, codes);
            EXPECT_TRUE(capture.errors().empty());
        }

        /* Float XYZ, compared with the same data written natively. */
        {
            const std::vector<float> xyz = {1.f,  1.f,  1.f,  0.5f, 0.4f, 0.3f,
                                            2.5f, 3.0f, 1.5f, 7.f,  5.f,  11.f};
            std::vector<int16_t> outs[2];
            for (int pass = 0; pass < 2; pass++)
            {
                MemoryTiff mem;
                ErrorCapture capture;
                TIFF *w = mem.open(pass == 0 ? "w" : mode, capture.options());
                ASSERT_NE(w, nullptr);
                setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG,
                             SGILOGDATAFMT_FLOAT);
                std::vector<float> buf = xyz;
                ASSERT_EQ(TIFFWriteScanline(w, buf.data(), 0, 0), 1);
                EXPECT_EQ(buf, xyz);
                TIFFClose(w);
                EXPECT_TRUE(capture.errors().empty());
                outs[pass] = readBack16(mem, kWidth, 1, 3);
            }
            EXPECT_EQ(outs[1], outs[0]);
        }

        /* 16-bit LogL. */
        {
            const std::vector<int16_t> l16 = {13314, 20000, 30000, 5000};
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open(mode, capture.options());
            ASSERT_NE(w, nullptr);
            setLogLFields(w, kWidth, 1, SGILOGDATAFMT_16BIT);
            std::vector<int16_t> buf = l16;
            ASSERT_EQ(TIFFWriteScanline(w, buf.data(), 0, 0), 1);
            EXPECT_EQ(buf, l16);
            TIFFClose(w);
            EXPECT_TRUE(capture.errors().empty());
            EXPECT_EQ(readBack16(mem, kWidth, 1, 1), l16);
        }
    }
}

TEST_F(Luv, ReadGuessesSixteenBitFromFileHeader)
{
    /* With no TIFFTAG_SGILOGDATAFMT set by the reader, the data format
     * is guessed from the directory.  A file libtiff wrote advertises
     * 16-bit signed samples (see FloatXYZRoundTripWithinTolerance), so
     * the default read format is SGILOGDATAFMT_16BIT - not RAW - and
     * the guess is only made at the first decode: before it,
     * TIFFTAG_SGILOGDATAFMT still reads back as unknown. */
    constexpr uint32_t kWidth = 4;
    std::vector<int16_t> pixels;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        pixels.push_back(static_cast<int16_t>(10000 + x));
        pixels.push_back(chroma16FromCode(86));
        pixels.push_back(chroma16FromCode(194));
    }
    MemoryTiff mem;
    writeLuv16(mem, "w", COMPRESSION_SGILOG, pixels, kWidth, 1, 1);

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    int fmt = 42;
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
    EXPECT_EQ(fmt, kDataFmtUnknown);
    EXPECT_EQ(TIFFScanlineSize(r), static_cast<tmsize_t>(kWidth * 3 * 2));

    std::vector<int16_t> out(static_cast<size_t>(kWidth) * 3, 0);
    ASSERT_EQ(TIFFReadScanline(r, out.data(), 0, 0), 1);
    EXPECT_EQ(out, pixels);
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_SGILOGDATAFMT, &fmt), 1);
    EXPECT_EQ(fmt, SGILOGDATAFMT_16BIT);
    EXPECT_TRUE(capture.errors().empty());
    TIFFClose(r);
}

TEST_F(Luv, RawDataFmtExposesEncodedCodes)
{
    /* SGILOGDATAFMT_RAW reads the 32-bit codes themselves: 16-bit L in
     * the top half, then the 8-bit u and v encodings.  Writing with the
     * 16-bit format and reading RAW pins the documented code layout. */
    constexpr uint32_t kWidth = 4;
    constexpr int kUe = 86, kVe = 194;
    std::vector<int16_t> pixels;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        pixels.push_back(13314);
        pixels.push_back(chroma16FromCode(kUe));
        pixels.push_back(chroma16FromCode(kVe));
    }
    MemoryTiff mem;
    writeLuv16(mem, "w", COMPRESSION_SGILOG, pixels, kWidth, 1, 1);

    ErrorCapture capture;
    tmsize_t result = -1;
    const std::vector<uint32_t> codes =
        decodeRawCodes(mem, kWidth, capture, result);
    EXPECT_EQ(result, static_cast<tmsize_t>(kWidth * 4));
    const uint32_t expected =
        (static_cast<uint32_t>(13314) << 16) | (kUe << 8) | kVe;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        EXPECT_EQ(codes[x], expected) << x;
    }
    EXPECT_TRUE(capture.errors().empty());
}

TEST_F(Luv, NegativeChromaIsMaskedNotClipped)
{
    /* u and v are scaled by 410/2^15 and masked, not clipped, to 8 bits.
     * A negative value, which no valid colour has, keeps the low bits of
     * its scaled two's complement value: -100 * 410 >> 7 gives 0xfe and
     * -200 * 410 >> 15 gives 0xfd.  The unsigned sanitizers check that
     * this does not wrap. */
    const std::vector<int16_t> pixels = {1000, -100, -200, 1000, 5000, 6000};
    MemoryTiff mem;
    writeLuv16(mem, "w", COMPRESSION_SGILOG, pixels, 2, 1, 1);

    ErrorCapture capture;
    tmsize_t result = -1;
    const std::vector<uint32_t> codes = decodeRawCodes(mem, 2, capture, result);
    EXPECT_EQ(result, static_cast<tmsize_t>(2 * 4));
    EXPECT_EQ(codes[0], 0x03E8FEFDu);
    EXPECT_EQ(codes[1], 0x03E83E4Bu);
    EXPECT_TRUE(capture.errors().empty());
}

TEST_F(Luv, NegativeChromaIsMaskedWhenDithered)
{
    /* With dithering, -1000 and -2000 scale to -12.5 and -25.0, which
     * round to -13 or -12 and to -25 or -24. */
    const std::vector<int16_t> pixels = {1000, -1000, -2000};
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setLuvFields(w, 1, 1, 1, COMPRESSION_SGILOG, SGILOGDATAFMT_16BIT);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGENCODE, SGILOGENCODE_RANDITHER),
                  1);
        std::vector<int16_t> row = pixels;
        ASSERT_EQ(TIFFWriteScanline(w, row.data(), 0, 0), 1);
        TIFFClose(w);
        EXPECT_TRUE(capture.errors().empty());
    }

    ErrorCapture capture;
    tmsize_t result = -1;
    const std::vector<uint32_t> codes = decodeRawCodes(mem, 1, capture, result);
    EXPECT_EQ(result, static_cast<tmsize_t>(4));
    EXPECT_EQ(codes[0] >> 16, 1000u);
    const uint32_t ue = (codes[0] >> 8) & 0xff;
    const uint32_t ve = codes[0] & 0xff;
    EXPECT_TRUE(ue == 0xF3 || ue == 0xF4) << ue;
    EXPECT_TRUE(ve == 0xE7 || ve == 0xE8) << ve;
    EXPECT_TRUE(capture.errors().empty());
}

TEST_F(Luv, EncoderWireBytesArePinnedForUniformRow)
{
    /* The SGILOG stream stores each byte plane of the 32-bit codes in
     * turn, most significant first, run-length coded: control bytes
     * 128+n repeat the next byte n+2 times, 0..127 copy that many
     * literal bytes.  A uniform 4-pixel row is one 4-run per plane.
     * These bytes are visible to every reader of the files libtiff
     * writes, so they are pinned exactly. */
    constexpr uint32_t kWidth = 4;
    const uint32_t code = 0x340256C2u;
    std::vector<uint32_t> row(kWidth, code);

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG, SGILOGDATAFMT_RAW);
    ASSERT_EQ(TIFFWriteScanline(w, row.data(), 0, 0), 1);
    TIFFClose(w);
    EXPECT_TRUE(capture.errors().empty());

    TIFF *r = mem.open("r");
    ASSERT_NE(r, nullptr);
    const tmsize_t rawSize = TIFFRawStripSize(r, 0);
    ASSERT_EQ(rawSize, 8);
    std::vector<uint8_t> wire(static_cast<size_t>(rawSize));
    ASSERT_EQ(TIFFReadRawStrip(r, 0, wire.data(), rawSize), rawSize);
    TIFFClose(r);
    const std::vector<uint8_t> expected = {
        0x82, 0x34, /* plane 24: run of 4 */
        0x82, 0x02, /* plane 16 */
        0x82, 0x56, /* plane 8 */
        0x82, 0xC2, /* plane 0 */
    };
    EXPECT_EQ(wire, expected);
}

TEST_F(Luv, HandBuiltRunAndLiteralStreamDecodes)
{
    /* Golden decode of a hand-assembled SGILOG strip mixing runs and
     * literals, including forms the encoder would not produce (a run
     * shorter than its minimum run length of 4, and a literal
     * continuing into a run), read back as raw codes. */
    constexpr uint32_t kWidth = 5;
    const std::vector<uint8_t> strip = {
        0x83, 0x20,                      /* plane 24: run of 5 x 0x20 */
        0x05, 1,    2,    3,    4,    5, /* plane 16: literal of 5 */
        0x82, 0x40, 0x01, 0x99,          /* plane 8: run of 4, literal of 1 */
        0x02, 0x0A, 0x0B, 0x81, 0x0C,    /* plane 0: literal of 2, run of 3 */
    };
    MemoryTiff mem;
    buildSgiLogFile(mem, COMPRESSION_SGILOG, strip, kWidth, 1);

    ErrorCapture capture;
    tmsize_t result = -1;
    const std::vector<uint32_t> codes =
        decodeRawCodes(mem, kWidth, capture, result);
    EXPECT_EQ(result, static_cast<tmsize_t>(kWidth * 4));
    for (uint32_t x = 0; x < kWidth; x++)
    {
        const uint32_t expected = (0x20u << 24) | ((x + 1u) << 16) |
                                  ((x < 4 ? 0x40u : 0x99u) << 8) |
                                  (x == 0   ? 0x0Au
                                   : x == 1 ? 0x0Bu
                                            : 0x0Cu);
        EXPECT_EQ(codes[x], expected) << x;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

TEST_F(Luv, HandBuiltSgiLog24StripDecodes)
{
    /* SGILOG24 is not run-length coded: each pixel is a 24-bit code
     * stored as three bytes, most significant first. */
    constexpr uint32_t kWidth = 2;
    const std::vector<uint8_t> strip = {0x12, 0x34, 0x56, 0xAB, 0xCD, 0xEF};
    MemoryTiff mem;
    buildSgiLogFile(mem, COMPRESSION_SGILOG24, strip, kWidth, 1);

    ErrorCapture capture;
    tmsize_t result = -1;
    const std::vector<uint32_t> codes =
        decodeRawCodes(mem, kWidth, capture, result);
    EXPECT_EQ(result, static_cast<tmsize_t>(kWidth * 4));
    EXPECT_EQ(codes[0], 0x123456u);
    EXPECT_EQ(codes[1], 0xABCDEFu);
    EXPECT_TRUE(capture.errors().empty());
}

TEST_F(Luv, SgiLog24SixteenBitLuminanceIgnoresChroma)
{
    /* The 24-bit code is Le' (10 bits) above Ce (14 bits), and 16-bit
     * decoding maps L to exactly 4 * Le' + 13314 whatever the chroma
     * index.  Previously the decoder masked (code >> 12) with 0xffd
     * rather than 0xffc, so bit 12 of the code (bit 12 of Ce) leaked into
     * the low bit of L. */
    struct Pixel
    {
        uint32_t le;
        uint32_t ce;
    };
    const Pixel pixels[] = {
        {0, 0x0000},   {0, 0x1000},   {0, 0x2000},    {0, 0x3000},
        {512, 0x1000}, {512, 0x2FFF}, {1023, 0x1000}, {1023, 0x3F00},
    };
    constexpr uint32_t kWidth = sizeof(pixels) / sizeof(pixels[0]);
    std::vector<uint8_t> strip;
    for (const Pixel &p : pixels)
    {
        const uint32_t code = p.le << 14 | p.ce;
        strip.push_back(static_cast<uint8_t>(code >> 16));
        strip.push_back(static_cast<uint8_t>(code >> 8));
        strip.push_back(static_cast<uint8_t>(code));
    }
    MemoryTiff mem;
    buildSgiLogFile(mem, COMPRESSION_SGILOG24, strip, kWidth, 1);
    const std::vector<int16_t> out = readBack16(mem, kWidth, 1, 3);
    ASSERT_EQ(out.size(), kWidth * 3);
    for (uint32_t x = 0; x < kWidth; x++)
    {
        EXPECT_EQ(out[static_cast<size_t>(x) * 3],
                  static_cast<int16_t>(4 * pixels[x].le + 13314))
            << "pixel " << x;
    }
}

namespace
{

/* Write 16-bit L values (with near-neutral chroma) through SGILOG24 using
 * the given encoding method, and return the L values read back. */
std::vector<int16_t> sgiLog24RoundTripL(const std::vector<int16_t> &lin,
                                        int encodeMethod)
{
    const uint32_t width = static_cast<uint32_t>(lin.size());
    const int16_t ue = 6898, ve = 15522; /* near-neutral chroma */
    std::vector<int16_t> pixels;
    for (int16_t l : lin)
    {
        pixels.push_back(l);
        pixels.push_back(ue);
        pixels.push_back(ve);
    }
    MemoryTiff mem;
    {
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        EXPECT_NE(w, nullptr);
        if (w == nullptr)
        {
            return {};
        }
        setLuvFields(w, width, 1, 1, COMPRESSION_SGILOG24, SGILOGDATAFMT_16BIT);
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_SGILOGENCODE, encodeMethod), 1);
        EXPECT_EQ(TIFFWriteScanline(w, pixels.data(), 0, 0), 1);
        TIFFClose(w);
        EXPECT_TRUE(capture.errors().empty());
    }
    const std::vector<int16_t> out = readBack16(mem, width, 1, 3);
    /* Chroma is quantised to cells of about 0.0035 (115 when scaled by
     * 2^15), and dithering can move it to a neighbouring cell. */
    const int tolerance = encodeMethod == SGILOGENCODE_NODITHER ? 64 : 192;
    std::vector<int16_t> lout;
    for (size_t i = 0; i < out.size(); i += 3)
    {
        lout.push_back(out[i]);
        EXPECT_NEAR(out[i + 1], ue, tolerance) << "u, pixel " << i / 3;
        EXPECT_NEAR(out[i + 2], ve, tolerance) << "v, pixel " << i / 3;
    }
    return lout;
}

} // namespace

TEST_F(Luv, SgiLog24SixteenBitLuminanceRoundTripsIssue1022)
{
    /* #1022: SGILOG24 stores a 10-bit log luminance Le', which the
     * decoder maps to 16-bit as 4 * Le' + 13314 (as documented in
     * tif_luv.c).  The encoder must invert that exactly, so every one of
     * the 1024 decoded values round-trips, and values in between
     * truncate to the code below.  Previously the encoder used offset
     * 3314, so values came back about 10000 too high or clamped. */
    std::vector<int16_t> codes;
    codes.reserve(1024);
    for (int le = 0; le < 1024; le++)
    {
        codes.push_back(static_cast<int16_t>(4 * le + 13314));
    }
    EXPECT_EQ(sgiLog24RoundTripL(codes, SGILOGENCODE_NODITHER), codes);

    for (int r = 1; r < 4; r++)
    {
        SCOPED_TRACE(r);
        std::vector<int16_t> between;
        between.reserve(codes.size());
        for (int16_t c : codes)
        {
            between.push_back(static_cast<int16_t>(c + r));
        }
        EXPECT_EQ(sgiLog24RoundTripL(between, SGILOGENCODE_NODITHER), codes);
    }

    /* With dithering, Le' = (int)(x + d) for x = (L - 13314) / 4 and d in
     * [-0.5, 0.5], so Le' lies in [x - 1.5, x + 0.5] and the decoded L is
     * a code within [L - 6, L + 2]. */
    std::vector<int16_t> lin;
    for (int16_t l = 13314; l <= 17406; l += 3)
    {
        lin.push_back(l);
    }
    const std::vector<int16_t> dithered =
        sgiLog24RoundTripL(lin, SGILOGENCODE_RANDITHER);
    ASSERT_EQ(dithered.size(), lin.size());
    for (size_t i = 0; i < lin.size(); i++)
    {
        EXPECT_EQ((dithered[i] - 13314) % 4, 0) << lin[i];
        EXPECT_GE(dithered[i], lin[i] - 6) << lin[i];
        EXPECT_LE(dithered[i], lin[i] + 2) << lin[i];
    }
}

TEST_F(Luv, SgiLog24SixteenBitLuminanceClampsIssue1017)
{
    /* #1017: 16-bit L values below the 10-bit range (L < 13314) clamp to
     * Le' = 0 and decode as 13314, and values from 4 * 1023 + 13314 =
     * 17406 up clamp to Le' = 1023.  Previously (with offset 3314) L in
     * (0, 3314) produced a negative Le' that wrapped in the 10-bit field,
     * so L = 3000 decoded brighter than L = 6800. */
    struct Mapping
    {
        int16_t in;
        int16_t out;
    };
    const std::vector<Mapping> mapping = {
        {-32768, 13314}, {-100, 13314},  {0, 13314},     {100, 13314},
        {1000, 13314},   {3000, 13314},  {3314, 13314},  {6800, 13314},
        {13313, 13314},  {13314, 13314}, {13317, 13314}, {13318, 13318},
        {17405, 17402},  {17406, 17406}, {17409, 17406}, {17410, 17406},
        {20000, 17406},  {32767, 17406},
    };
    std::vector<int16_t> lin, expected;
    for (const Mapping &m : mapping)
    {
        lin.push_back(m.in);
        expected.push_back(m.out);
    }
    EXPECT_EQ(sgiLog24RoundTripL(lin, SGILOGENCODE_NODITHER), expected);

    /* Dithering must not move clamped values, and must not round the top
     * of the range past Le' = 1023 (which would wrap to 0). */
    const std::vector<int16_t> dithered =
        sgiLog24RoundTripL(lin, SGILOGENCODE_RANDITHER);
    ASSERT_EQ(dithered.size(), lin.size());
    for (size_t i = 0; i < lin.size(); i++)
    {
        if (lin[i] <= 13314 || lin[i] >= 17410)
        {
            EXPECT_EQ(dithered[i], expected[i]) << lin[i];
        }
        else if (lin[i] >= 17406)
        {
            EXPECT_GE(dithered[i], 17402) << lin[i];
        }
    }

    /* A pixel row of the top values exercises the dither cap many times:
     * none may wrap to the bottom of the range. */
    const std::vector<int16_t> top(256, 17409);
    for (int16_t l : sgiLog24RoundTripL(top, SGILOGENCODE_RANDITHER))
    {
        EXPECT_GE(l, 17402);
    }
}

TEST_F(Luv, LogLSixteenBitRoundTripIsExact)
{
    /* PHOTOMETRIC_LOGL greyscale with the 16-bit format passes the
     * encoded luminance through unchanged, so it round-trips exactly,
     * negative (sign-bit) values included. */
    constexpr uint32_t kWidth = 8;
    const std::vector<int16_t> pixels = {0,     1,     13314, 13314,
                                         13314, 13314, 32000, -42};
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLogLFields(w, kWidth, 1, SGILOGDATAFMT_16BIT);
    std::vector<int16_t> row = pixels;
    ASSERT_EQ(TIFFWriteScanline(w, row.data(), 0, 0), 1);
    TIFFClose(w);
    EXPECT_TRUE(capture.errors().empty());

    EXPECT_EQ(readBack16(mem, kWidth, 1, 1), pixels);
}

TEST_F(Luv, LogLFloatRoundTripWithinTolerance)
{
    /* LOGL float data is a single Y channel; the 16-bit log encoding
     * quantises it to a relative step of 2^(1/256) (max error about
     * 0.14%; the bound asserts 0.3%).  Zero is exact and the sign is
     * preserved. */
    constexpr uint32_t kWidth = 6;
    const float pixels[kWidth] = {0.f, 1.f, 0.25f, 100.f, 1e-5f, -0.5f};
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLogLFields(w, kWidth, 1, SGILOGDATAFMT_FLOAT);
    float row[kWidth];
    std::memcpy(row, pixels, sizeof(row));
    ASSERT_EQ(TIFFWriteScanline(w, row, 0, 0), 1);
    TIFFClose(w);
    EXPECT_TRUE(capture.errors().empty());

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT), 1);
    float out[kWidth] = {0};
    ASSERT_EQ(TIFFReadScanline(r, out, 0, 0), 1);
    EXPECT_EQ(out[0], 0.f);
    for (uint32_t x = 1; x < kWidth; x++)
    {
        EXPECT_NEAR(out[x], pixels[x], 0.003 * std::fabs(pixels[x])) << x;
    }
    EXPECT_TRUE(capture.errors().empty());
    TIFFClose(r);
}

TEST_F(Luv, StonitsRoundTripsThroughDirectory)
{
    /* TIFFTAG_STONITS carries the sample-to-candelas/m^2 calibration
     * multiplier alongside SGILog data; it is an ordinary directory
     * double and round-trips exactly. */
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLuvFields(w, 1, 1, 1, COMPRESSION_SGILOG, SGILOGDATAFMT_16BIT);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_STONITS, 179.5), 1);
    int16_t pixel[3] = {13314, 6898, 15522};
    ASSERT_EQ(TIFFWriteScanline(w, pixel, 0, 0), 1);
    TIFFClose(w);
    EXPECT_TRUE(capture.errors().empty());

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    double stonits = 0.0;
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_STONITS, &stonits), 1);
    EXPECT_EQ(stonits, 179.5);
    TIFFClose(r);
}

TEST_F(Luv, TruncatedStripFailsAndZeroFills)
{
    /* A SGILOG strip ending after the first byte plane: the decode
     * fails with a diagnostic and the whole output buffer is zeroed,
     * not left stale (like PackBits, unlike the fax decoder's partial
     * rows). */
    constexpr uint32_t kWidth = 4;
    MemoryTiff mem;
    buildSgiLogFile(mem, COMPRESSION_SGILOG, {0x82, 0x12}, kWidth, 1);

    ErrorCapture capture;
    tmsize_t result = 0;
    const std::vector<uint32_t> codes =
        decodeRawCodes(mem, kWidth, capture, result);
    EXPECT_EQ(result, -1);
    for (uint32_t x = 0; x < kWidth; x++)
    {
        EXPECT_EQ(codes[x], 0u) << x;
    }
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "LogLuvDecode32", {"Not enough data"}));
}

TEST_F(Luv, TruncatedSgiLog24StripFailsAndZeroFills)
{
    /* A SGILOG24 strip holding one complete pixel plus one stray byte
     * of two pixels' worth: the read fails and the buffer is zeroed
     * entirely - the successfully decoded first pixel included. */
    constexpr uint32_t kWidth = 2;
    MemoryTiff mem;
    buildSgiLogFile(mem, COMPRESSION_SGILOG24, {0x12, 0x34, 0x56, 0xAB}, kWidth,
                    1);

    ErrorCapture capture;
    tmsize_t result = 0;
    const std::vector<uint32_t> codes =
        decodeRawCodes(mem, kWidth, capture, result);
    EXPECT_EQ(result, -1);
    EXPECT_EQ(codes[0], 0u);
    EXPECT_EQ(codes[1], 0u);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "LogLuvDecode24", {"Not enough data"}));
}

TEST_F(Luv, WriteFaultFailsEncodedStrip)
{
    constexpr uint32_t kWidth = 4;
    std::vector<int16_t> pixels;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        pixels.push_back(static_cast<int16_t>(13314 + x));
        pixels.push_back(chroma16FromCode(86));
        pixels.push_back(chroma16FromCode(194));
    }
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG, SGILOGDATAFMT_16BIT);
    const tmsize_t size = static_cast<tmsize_t>(pixels.size()) * 2;

    mem.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), size),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());

    mem.resetFaults();
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), size), size);
    TIFFClose(w);

    EXPECT_EQ(readBack16(mem, kWidth, 1, 3), pixels);
}

TEST_F(Luv, ReadFaultFailsDecode)
{
    constexpr uint32_t kWidth = 4;
    std::vector<int16_t> pixels;
    for (uint32_t x = 0; x < kWidth; x++)
    {
        pixels.push_back(static_cast<int16_t>(13314 + x));
        pixels.push_back(chroma16FromCode(86));
        pixels.push_back(chroma16FromCode(194));
    }
    MemoryTiff mem;
    writeLuv16(mem, "w", COMPRESSION_SGILOG, pixels, kWidth, 1, 1);

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT), 1);
    std::vector<int16_t> out(pixels.size(), 0);
    const tmsize_t size = static_cast<tmsize_t>(out.size()) * 2;

    mem.failReadsAfter(0);
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), size),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());

    /* The strip is re-read successfully once the fault clears. */
    mem.resetFaults();
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), size), size);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        EXPECT_EQ(out[i], pixels[i]) << i;
    }
    TIFFClose(r);
}

TEST_F(Luv, EncodeRejectsUnsupportedConfigurations)
{
    constexpr uint32_t kWidth = 4;
    {
        /* SGILog compression demands a LogLuv or LogL photometric. */
        SCOPED_TRACE("RGB photometric");
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, 1), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 1), 1);
        uint8_t row[kWidth * 3] = {0};
        EXPECT_EQ(TIFFWriteScanline(w, row, 0, 0), -1);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LogLuvSetupEncode",
                           {"Inappropriate photometric interpretation"}));
        TIFFClose(w);
    }
    {
        /* Separate planar configuration is not supported. */
        SCOPED_TRACE("separate planes");
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, 1), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGLUV), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE),
                  1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 1), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT),
                  1);
        int16_t row[kWidth] = {0};
        EXPECT_EQ(TIFFWriteScanline(w, row, 0, 0), -1);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LogLuvInitState",
                           {"non-contiguous data"}));
        TIFFClose(w);
    }
    {
        /* SGILOGDATAFMT_8BIT is decode-only. */
        SCOPED_TRACE("8-bit data format");
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG, SGILOGDATAFMT_8BIT);
        uint8_t row[kWidth * 3] = {0};
        EXPECT_EQ(TIFFWriteScanline(w, row, 0, 0), -1);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LogLuvSetupEncode",
                           {"supported only for"}));
        TIFFClose(w);
    }
    {
        /* LogL is single-channel only. */
        SCOPED_TRACE("LogL with three samples");
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, 1), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGL), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 1), 1);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT),
                  1);
        int16_t row[kWidth * 3] = {0};
        EXPECT_EQ(TIFFWriteScanline(w, row, 0, 0), -1);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LogL16InitState",
                           {"can not handle LogL image"}));
        TIFFClose(w);
    }
}

/* ===================================================================== */
/* ported from test/test_sgilog_small_write_buffer.c                     */
/*                                                                       */
/* The SGILog encoders (LogL16Encode, LogLuvEncode24, LogLuvEncode32)    */
/* never write past the end of a small raw data buffer installed with    */
/* TIFFWriteBufferSetup().  Writing may either fail cleanly or succeed;  */
/* if it succeeds, the image must read back exactly as when it is        */
/* written with the default raw buffer.                                  */
/* ===================================================================== */

namespace
{

constexpr size_t kSgiGuardSize = 512;
constexpr uint8_t kSgiGuardByte = 0xA5;

/* Write a 3-row image from `data`, using `rawbuf`/`bufsize` as the raw
 * data buffer when rawbuf is not null, then read it back into
 * `readback`.  Returns -1 on unexpected error, 0 if writing failed, 1 on
 * success.  Errors are captured, as the overflow cases are expected to
 * fail writing. */
int sgiWriteRead(MemoryTiff &mem, uint16_t compression, uint16_t photometric,
                 uint32_t width, uint32_t height, const uint8_t *data,
                 tmsize_t rowsize, uint8_t *rawbuf, tmsize_t bufsize,
                 uint8_t *readback)
{
    const uint16_t spp = photometric == PHOTOMETRIC_LOGL ? 1 : 3;
    const int datafmt = photometric == PHOTOMETRIC_LOGL ? SGILOGDATAFMT_16BIT
                                                        : SGILOGDATAFMT_RAW;
    ErrorCapture cap;
    int ret = 1;
    {
        TIFF *tif = mem.open("w", cap.options());
        if (tif == nullptr)
        {
            return -1;
        }
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, height);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spp);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, height);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photometric);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, compression);
        TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, datafmt);
        if (rawbuf != nullptr && !TIFFWriteBufferSetup(tif, rawbuf, bufsize))
        {
            TIFFClose(tif);
            return -1;
        }
        for (uint32_t row = 0; row < height; row++)
        {
            if (TIFFWriteScanline(tif,
                                  const_cast<uint8_t *>(data + row * rowsize),
                                  row, 0) != 1)
            {
                ret = 0;
                break;
            }
        }
        TIFFClose(tif);
    }
    if (ret == 0)
    {
        return 0;
    }

    TIFF *tif = mem.open("r", cap.options());
    if (tif == nullptr)
    {
        return -1;
    }
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, datafmt);
    for (uint32_t row = 0; row < height; row++)
    {
        if (TIFFReadScanline(tif, readback + row * rowsize, row, 0) != 1)
        {
            ret = -1;
            break;
        }
    }
    TIFFClose(tif);
    return ret;
}

void sgiCheckSmallBuffer(const char *name, uint16_t compression,
                         uint16_t photometric, uint32_t width, tmsize_t bufsize,
                         bool mustSucceed)
{
    const uint32_t height = 3;
    const tmsize_t rowsize =
        (tmsize_t)width * (photometric == PHOTOMETRIC_LOGL ? 2 : 4);
    const size_t imagesize = (size_t)(rowsize * height);
    std::vector<uint8_t> data(imagesize);
    std::vector<uint8_t> expected(imagesize);
    std::vector<uint8_t> readback(imagesize);
    std::vector<uint8_t> rawbuf((size_t)bufsize + kSgiGuardSize, kSgiGuardByte);

    /* Pseudo-random bytes give long literal (non-run) blocks. */
    unsigned int seed = 1;
    for (size_t i = 0; i < imagesize; i++)
    {
        seed = static_cast<uint32_t>(uint64_t{seed} * 1103515245U + 12345U);
        data[i] = (uint8_t)(seed >> 16);
    }

    /* Reference: default (large) raw buffer. */
    {
        MemoryTiff ref;
        ASSERT_EQ(sgiWriteRead(ref, compression, photometric, width, height,
                               data.data(), rowsize, nullptr, 0,
                               expected.data()),
                  1)
            << name << ": reference write failed";
    }

    MemoryTiff mem;
    const int status =
        sgiWriteRead(mem, compression, photometric, width, height, data.data(),
                     rowsize, rawbuf.data(), bufsize, readback.data());
    for (size_t i = (size_t)bufsize; i < (size_t)bufsize + kSgiGuardSize; i++)
    {
        ASSERT_EQ(rawbuf[i], kSgiGuardByte)
            << name << ": encoder wrote past the end of a " << bufsize
            << "-byte raw buffer (offset " << i << ")";
    }
    ASSERT_GE(status, 0) << name;
    if (mustSucceed)
    {
        ASSERT_EQ(status, 1) << name << ": write failed with a " << bufsize
                             << "-byte raw buffer";
    }
    if (status == 1)
    {
        ASSERT_EQ(memcmp(expected.data(), readback.data(), imagesize), 0)
            << name << ": output differs from default-buffer output";
    }
}

} // namespace

TEST_F(Luv, SmallRawWriteBufferNeverOverflows)
{
    /* Raw buffers smaller than one literal block (1 + 127 bytes). */
    ASSERT_NO_FATAL_FAILURE(sgiCheckSmallBuffer(
        "LogL16Encode", COMPRESSION_SGILOG, PHOTOMETRIC_LOGL, 400, 64, false));
    ASSERT_NO_FATAL_FAILURE(
        sgiCheckSmallBuffer("LogLuvEncode32", COMPRESSION_SGILOG,
                            PHOTOMETRIC_LOGLUV, 200, 64, false));
    /* Raw buffer smaller than one 3-byte LogLuv24 pixel. */
    ASSERT_NO_FATAL_FAILURE(
        sgiCheckSmallBuffer("LogLuvEncode24", COMPRESSION_SGILOG24,
                            PHOTOMETRIC_LOGLUV, 50, 2, false));
    /* Control: a buffer large enough for any unit must still work. */
    ASSERT_NO_FATAL_FAILURE(
        sgiCheckSmallBuffer("LogL16Encode/control", COMPRESSION_SGILOG,
                            PHOTOMETRIC_LOGL, 400, 256, true));
    ASSERT_NO_FATAL_FAILURE(
        sgiCheckSmallBuffer("LogLuvEncode32/control", COMPRESSION_SGILOG,
                            PHOTOMETRIC_LOGLUV, 200, 256, true));
    ASSERT_NO_FATAL_FAILURE(
        sgiCheckSmallBuffer("LogLuvEncode24/control", COMPRESSION_SGILOG24,
                            PHOTOMETRIC_LOGLUV, 50, 256, true));
}

/* ===================================================================== */
/* ported from test/test_sgilog_datafmt_change.c                         */
/*                                                                       */
/* Changing TIFFTAG_SGILOGDATAFMT after the SGILog codec has been set up */
/* must take effect on the next read: the decoder must not keep writing  */
/* pixels of the previous size into a buffer sized for the new format.   */
/* ===================================================================== */

namespace
{

constexpr uint32_t kDfcWidth = 64;
constexpr uint32_t kDfcHeight = 4;
constexpr size_t kDfcGuard = 256;

void dfcMakeTiff(MemoryTiff &mem, uint16_t photometric, uint16_t compression,
                 uint16_t spp)
{
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    int16_t row[kDfcWidth * 3];
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kDfcWidth);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kDfcHeight);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, compression);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photometric);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spp);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kDfcHeight);
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT);
    for (uint32_t i = 0; i < kDfcWidth * spp; i++)
    {
        row[i] = (int16_t)(1000 + 37 * i);
    }
    for (uint32_t y = 0; y < kDfcHeight; y++)
    {
        ASSERT_GE(TIFFWriteScanline(tif, row, y, 0), 0) << "row " << y;
    }
    TIFFClose(tif);
}

/* Decode one row at 8 bit, switch to newDatafmt and read rows 1 and 0:
 * the guard past the new scanline size stays untouched, and 16-bit
 * values decode to the written pixels. */
void dfcCheck(MemoryTiff &mem, const char *mode, int newDatafmt)
{
    TIFF *tif = mem.open(mode);
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_8BIT);
    {
        std::vector<unsigned char> buf8((size_t)TIFFScanlineSize(tif));
        ASSERT_GE(TIFFReadScanline(tif, buf8.data(), 0, 0), 0)
            << mode << ": cannot read the 8-bit row";
    }

    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, newDatafmt);
    const tmsize_t size = TIFFScanlineSize(tif);
    std::vector<unsigned char> buf((size_t)size + kDfcGuard);
    for (uint32_t row = 1;; row = 0)
    {
        memset(buf.data() + size, 0xA5, kDfcGuard);
        ASSERT_GE(TIFFReadScanline(tif, buf.data(), row, 0), 0)
            << mode << ": cannot read row " << row;
        for (size_t i = 0; i < kDfcGuard; i++)
        {
            ASSERT_EQ(buf[(size_t)size + i], 0xA5)
                << mode << ": row " << row << " written past the " << size
                << " byte scanline";
        }
        if (newDatafmt == SGILOGDATAFMT_16BIT)
        {
            const int16_t *l16 = (const int16_t *)buf.data();
            for (uint32_t i = 0; i < kDfcWidth; i++)
            {
                ASSERT_EQ(l16[i], (int16_t)(1000 + 37 * i))
                    << mode << ": row " << row << " pixel " << i;
            }
        }
        if (row == 0)
        {
            break;
        }
    }
    TIFFClose(tif);
}

} // namespace

TEST_F(Luv, DataFmtChangeTakesEffectOnTheNextRead)
{
    MemoryTiff logl, logluv;
    ASSERT_NO_FATAL_FAILURE(
        dfcMakeTiff(logl, PHOTOMETRIC_LOGL, COMPRESSION_SGILOG, 1));
    ASSERT_NO_FATAL_FAILURE(
        dfcMakeTiff(logluv, PHOTOMETRIC_LOGLUV, COMPRESSION_SGILOG24, 3));
    ASSERT_NO_FATAL_FAILURE(dfcCheck(logl, "r", SGILOGDATAFMT_16BIT));
    ASSERT_NO_FATAL_FAILURE(dfcCheck(logl, "r+", SGILOGDATAFMT_16BIT));
    ASSERT_NO_FATAL_FAILURE(dfcCheck(logluv, "r", SGILOGDATAFMT_RAW));
    ASSERT_NO_FATAL_FAILURE(dfcCheck(logluv, "r+", SGILOGDATAFMT_RAW));
}

TEST_F(Luv, DataFmtRawToEightBitRestoresThreeSamples)
{
    /* Switching from SGILOGDATAFMT_RAW back to SGILOGDATAFMT_8BIT must
     * restore 3 samples/pixel, and TIFFReadRGBAImage() must then work. */
    MemoryTiff logluv;
    ASSERT_NO_FATAL_FAILURE(
        dfcMakeTiff(logluv, PHOTOMETRIC_LOGLUV, COMPRESSION_SGILOG24, 3));
    TIFF *tif = logluv.open("r");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW);
    {
        std::vector<uint32_t> raw((size_t)TIFFScanlineSize(tif) / 4 + 1);
        ASSERT_GE(TIFFReadScanline(tif, raw.data(), 0, 0), 0);
    }
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_8BIT);
    uint16_t spp = 0;
    TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &spp);
    EXPECT_EQ(spp, 3);
    EXPECT_EQ(TIFFScanlineSize(tif), (tmsize_t)(kDfcWidth * 3));
    std::vector<uint32_t> raster((size_t)kDfcWidth * kDfcHeight);
    EXPECT_EQ(TIFFReadRGBAImage(tif, kDfcWidth, kDfcHeight, raster.data(), 0),
              1)
        << "TIFFReadRGBAImage() failed after RAW";
    TIFFClose(tif);
}

/* ===================================================================== */
/* ported from test/test_logluv_stale_tags.c                             */
/*                                                                       */
/* LogLuvClose() normalizes BitsPerSample/SamplesPerPixel before the     */
/* directory is written; tags sized by the previous BPS/SPP (SMin/SMax,  */
/* ColorMap, TransferFunction) must be dropped, or the directory writer  */
/* reads past their allocation.                                          */
/* ===================================================================== */

namespace
{

/* The common 8x2 LogLuv strip layout of the retired program. */
void staleSetCommonFields(TIFF *tif)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 8);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGLUV);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
}

void staleWriteZeroStrips(TIFF *tif)
{
    const tmsize_t sz = TIFFScanlineSize(tif);
    std::vector<unsigned char> buf((size_t)(sz > 0 ? sz : 1), 0);
    for (uint32_t y = 0; y < 2; y++)
    {
        TIFFWriteEncodedStrip(tif, y, buf.data(), sz);
    }
}

} // namespace

TEST_F(Luv, SminIsDroppedWhenRawFormatChangesSamplesPerPixel)
{
    MemoryTiff mem;
    {
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        staleSetCommonFields(tif);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW),
                  1);
        TIFFSetField(tif, TIFFTAG_SMINSAMPLEVALUE, 0.0);
        TIFFSetField(tif, TIFFTAG_SMAXSAMPLEVALUE, 1.0);
        staleWriteZeroStrips(tif);
        TIFFClose(tif);
    }
    TIFF *tif = mem.open("r");
    ASSERT_NE(tif, nullptr);
    double dv;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_SMINSAMPLEVALUE, &dv), 0)
        << "SMin should have been dropped (SPP changed from 1 to 3)";
    TIFFClose(tif);
}

TEST_F(Luv, TablesAreDroppedWhenFloatFormatChangesBitsPerSample)
{
    for (const bool useColormap : {true, false})
    {
        MemoryTiff mem;
        {
            TIFF *tif = mem.open("w");
            ASSERT_NE(tif, nullptr);
            staleSetCommonFields(tif);
            TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
            uint16_t table[256];
            for (int i = 0; i < 256; i++)
            {
                table[i] = (uint16_t)(i * 257);
            }
            if (useColormap)
            {
                TIFFSetField(tif, TIFFTAG_COLORMAP, table, table, table);
            }
            else
            {
                TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, table, table,
                             table);
            }
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT),
                1);
            staleWriteZeroStrips(tif);
            TIFFClose(tif);
        }
        TIFF *tif = mem.open("r");
        ASSERT_NE(tif, nullptr);
        uint16_t *r, *g, *b;
        const int hasTable =
            useColormap
                ? TIFFGetField(tif, TIFFTAG_COLORMAP, &r, &g, &b)
                : TIFFGetField(tif, TIFFTAG_TRANSFERFUNCTION, &r, &g, &b);
        EXPECT_EQ(hasTable, 0) << (useColormap ? "cmap" : "xfer")
                               << "-float: table should have been dropped";
        TIFFClose(tif);
    }
}

TEST_F(Luv, SminSurvivesTheSixteenBitFormat)
{
    MemoryTiff mem;
    {
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        staleSetCommonFields(tif);
        TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT);
        TIFFSetField(tif, TIFFTAG_SMINSAMPLEVALUE, 0.0);
        TIFFSetField(tif, TIFFTAG_SMAXSAMPLEVALUE, 1.0);
        staleWriteZeroStrips(tif);
        TIFFClose(tif);
    }
    TIFF *tif = mem.open("r");
    ASSERT_NE(tif, nullptr);
    double dv;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_SMINSAMPLEVALUE, &dv), 1)
        << "SMin should have survived (no BPS/SPP change)";
    TIFFClose(tif);
}

TEST_F(Luv, DataFmtIsRejectedAfterTheFirstStrip)
{
    MemoryTiff mem;
    ErrorCapture cap;
    TIFF *tif = mem.open("w", cap.options());
    ASSERT_NE(tif, nullptr);
    staleSetCommonFields(tif);
    TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT);
    const tmsize_t sz = TIFFScanlineSize(tif);
    std::vector<unsigned char> buf((size_t)(sz > 0 ? sz : 1), 0);
    TIFFWriteEncodedStrip(tif, 0, buf.data(), sz);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT), 0)
        << "SGILOGDATAFMT should be rejected after the first strip";
    TIFFClose(tif);
}

TEST_F(Luv, LogLFloatFormatDropsSminSmax)
{
    MemoryTiff mem;
    {
        TIFF *tif = mem.open("w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 8);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2);
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGL);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
        /* Sets BitsPerSample 32 and SampleFormat IEEEFP; LogLuvClose
         * resets BitsPerSample to 16 before the directory is written. */
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT),
                  1);
        TIFFSetField(tif, TIFFTAG_SMINSAMPLEVALUE, 0.0);
        TIFFSetField(tif, TIFFTAG_SMAXSAMPLEVALUE, 1.0);
        const tmsize_t sz = TIFFScanlineSize(tif);
        ASSERT_EQ(sz, 8 * (tmsize_t)sizeof(float));
        float row[8];
        for (int x = 0; x < 8; x++)
        {
            row[x] = 0.125f * (float)(x + 1);
        }
        for (uint32_t y = 0; y < 2; y++)
        {
            ASSERT_EQ(TIFFWriteEncodedStrip(tif, y, row, sz), sz)
                << "strip " << y;
        }
        TIFFClose(tif);
    }
    TIFF *tif = mem.open("r");
    ASSERT_NE(tif, nullptr);
    double dv;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_SMINSAMPLEVALUE, &dv), 0)
        << "SMin should have been dropped (BPS changed from 32 to 16)";
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_SMAXSAMPLEVALUE, &dv), 0)
        << "SMax should have been dropped (BPS changed from 32 to 16)";
    TIFFClose(tif);
}

/* ===================================================================== */
/* ported from test/logluv_fractional_rows.c                             */
/*                                                                       */
/* LogLuvDecodeStrip/Tile and LogLuvEncodeStrip/Tile walk the caller     */
/* buffer in whole rows with a signed byte count: a count that is not a  */
/* whole number of rows historically drove the count negative and the    */
/* loop wrote past the end of the caller's buffer (CWE-787), guarded     */
/* only by an assert() compiled out in release builds.  The codec must   */
/* reject the count at runtime instead.                                  */
/* ===================================================================== */

namespace
{

constexpr uint32_t kFracDim = 32;
constexpr uint8_t kFracCanary = 0x41;

void fracSetFields(TIFF *tif, bool tiled)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kFracDim);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kFracDim);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGLUV);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG);
    if (tiled)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, kFracDim);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, kFracDim);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kFracDim);
    }
}

/* A size that is deliberately not a whole number of rows. */
tmsize_t fracSize(tmsize_t rowlen) { return rowlen + rowlen / 2; }

/* Write one zeroed strip or tile and report the row length. */
void fracMakeFile(MemoryTiff &mem, bool tiled, tmsize_t &rowlen)
{
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    fracSetFields(tif, tiled);
    const tmsize_t full = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    ASSERT_GT(full, 0);
    std::vector<unsigned char> b((size_t)full, 0);
    const tmsize_t rc = tiled ? TIFFWriteTile(tif, b.data(), 0, 0, 0, 0)
                              : TIFFWriteEncodedStrip(tif, 0, b.data(), full);
    ASSERT_NE(rc, (tmsize_t)(-1));
    rowlen = tiled ? TIFFTileRowSize(tif) : TIFFScanlineSize(tif);
    ASSERT_GE(rowlen, 2);
    TIFFClose(tif);
}

void fracCheckRead(bool tiled)
{
    MemoryTiff mem;
    tmsize_t rowlen = 0;
    ASSERT_NO_FATAL_FAILURE(fracMakeFile(mem, tiled, rowlen));

    ErrorCapture cap;
    TIFF *tif = mem.open("r", cap.options());
    ASSERT_NE(tif, nullptr);
    /* Allocate the full size but pass a fractional count, so that an
     * overflowing decoder changes canary bytes instead of writing past
     * the allocation. */
    const tmsize_t full = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    const tmsize_t sz = fracSize(rowlen);
    ASSERT_GT(full, sz);
    std::vector<unsigned char> buf((size_t)full, kFracCanary);
    const tmsize_t rc = tiled ? TIFFReadEncodedTile(tif, 0, buf.data(), sz)
                              : TIFFReadEncodedStrip(tif, 0, buf.data(), sz);
    EXPECT_EQ(rc, (tmsize_t)(-1))
        << (tiled ? "TIFFReadEncodedTile()" : "TIFFReadEncodedStrip()")
        << " accepted a fractional row count";
    for (tmsize_t i = sz; i < full; i++)
    {
        ASSERT_EQ(buf[(size_t)i], kFracCanary)
            << (tiled ? "tile" : "strip")
            << " decode wrote past the fractional count at offset " << i;
    }
    TIFFClose(tif);
}

void fracCheckEncode(bool tiled)
{
    MemoryTiff mem;
    ErrorCapture cap;
    TIFF *tif = mem.open("w", cap.options());
    ASSERT_NE(tif, nullptr);
    fracSetFields(tif, tiled);
    const tmsize_t rowlen =
        tiled ? TIFFTileRowSize(tif) : TIFFScanlineSize(tif);
    const tmsize_t full = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    const tmsize_t sz = fracSize(rowlen);
    ASSERT_GT(rowlen, 0);
    ASSERT_GT(full, sz);
    std::vector<unsigned char> buf((size_t)full, 0);

    tmsize_t rc = tiled ? TIFFWriteEncodedTile(tif, 0, buf.data(), sz)
                        : TIFFWriteEncodedStrip(tif, 0, buf.data(), sz);
    EXPECT_EQ(rc, (tmsize_t)(-1))
        << (tiled ? "TIFFWriteEncodedTile()" : "TIFFWriteEncodedStrip()")
        << " with a fractional row count did not fail";

    /* The valid full-size write afterwards must still succeed. */
    rc = tiled ? TIFFWriteEncodedTile(tif, 0, buf.data(), full)
               : TIFFWriteEncodedStrip(tif, 0, buf.data(), full);
    EXPECT_EQ(rc, full) << "valid full-size write failed";
    TIFFClose(tif);
}

} // namespace

TEST_F(Luv, FractionalRowCountIsRejectedOnTileRead)
{
    ASSERT_NO_FATAL_FAILURE(fracCheckRead(true));
}

TEST_F(Luv, FractionalRowCountIsRejectedOnStripRead)
{
    ASSERT_NO_FATAL_FAILURE(fracCheckRead(false));
}

TEST_F(Luv, FractionalRowCountIsRejectedOnTileEncode)
{
    ASSERT_NO_FATAL_FAILURE(fracCheckEncode(true));
}

TEST_F(Luv, FractionalRowCountIsRejectedOnStripEncode)
{
    ASSERT_NO_FATAL_FAILURE(fracCheckEncode(false));
}

/* Regression test for #1067: NaN float input must not reach tiff_itrunc()
 * where (int)NaN is undefined behavior.  The fix negates the ordered
 * comparisons so NaN takes the same early-return path as zero/negative. */

TEST_F(Luv, NanFloatXyzPreservesValidLuminance)
{
    constexpr uint32_t kWidth = 5;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const uint16_t compression :
         {uint16_t{COMPRESSION_SGILOG}, uint16_t{COMPRESSION_SGILOG24}})
    {
        SCOPED_TRACE(compression);
        /* At Y=1, X=-15 and Z=0 give a zero chromaticity denominator.
         * This reference pixel uses the codec's neutral chroma fallback. */
        float pixels[kWidth * 3] = {
            -15.f, 1.f, 0.f, nan, 1.f, 0.f, 0.f, 1.f,
            nan,   0.f, nan, 0.f, nan, nan, nan,
        };

        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setLuvFields(w, kWidth, 1, 1, compression, SGILOGDATAFMT_FLOAT);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
                  1);
        EXPECT_EQ(TIFFWriteScanline(w, pixels, 0, 0), 1);
        TIFFClose(w);

        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT),
                  1);
        float out[kWidth * 3] = {};
        const int result = TIFFReadScanline(r, out, 0, 0);
        TIFFClose(r);
        ASSERT_EQ(result, 1);

        EXPECT_GT(out[1], 0.f);
        for (uint32_t component = 0; component < 3; ++component)
        {
            EXPECT_EQ(out[3 + component], out[component]);
            EXPECT_EQ(out[6 + component], out[component]);
            EXPECT_EQ(out[9 + component], 0.f);
            EXPECT_EQ(out[12 + component], 0.f);
        }
    }
}

/*
 * A finite but tiny chromaticity denominator s = X + 15Y + 3Z makes
 * u = 4X/s or v = 9Y/s huge, and both encoders converted it to int before
 * any range check (the float-cast-overflow of #1067, without a NaN).  Huge
 * chroma is now encoded as the largest value (SGILog) or out of gamut
 * (SGILog24) before the conversion, and the luminance is kept.
 */
TEST_F(Luv, TinyChromaDenominatorIsEncoded)
{
    struct Case
    {
        uint16_t compression;
        float xyz[3];
        int ue; /* expected SGILog chroma bytes, or -1 for SGILog24 */
        int ve;
    };
    /* v huge and u hugely negative; and, for SGILog, u huge with a negative
     * luminance, which only SGILog encodes (it decodes to black XYZ). */
    const Case cases[] = {
        {COMPRESSION_SGILOG, {-15.f, 1.f, 1e-30f}, 0, 255},
        {COMPRESSION_SGILOG, {15.f, -1.f, 1e-30f}, 255, 0},
        {COMPRESSION_SGILOG24, {-15.f, 1.f, 1e-30f}, -1, -1},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(::testing::Message()
                     << c.compression << " X=" << c.xyz[0] << " Y=" << c.xyz[1]
                     << " Z=" << c.xyz[2]);
        float pixels[3] = {c.xyz[0], c.xyz[1], c.xyz[2]};

        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setLuvFields(w, 1, 1, 1, c.compression, SGILOGDATAFMT_FLOAT);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
                  1);
        EXPECT_EQ(TIFFWriteScanline(w, pixels, 0, 0), 1);
        TIFFClose(w);

        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT),
                  1);
        float out[3] = {};
        ASSERT_EQ(TIFFReadScanline(r, out, 0, 0), 1);
        TIFFClose(r);
        EXPECT_NEAR(out[1], c.xyz[1] > 0.f ? c.xyz[1] : 0.f, 0.02f);

        if (c.ue >= 0)
        {
            r = mem.open("r", capture.options());
            ASSERT_NE(r, nullptr);
            ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW),
                      1);
            uint32_t raw = 0;
            ASSERT_EQ(TIFFReadScanline(r, &raw, 0, 0), 1);
            TIFFClose(r);
            EXPECT_EQ((int)(raw >> 8 & 0xff), c.ue);
            EXPECT_EQ((int)(raw & 0xff), c.ve);
        }
        EXPECT_TRUE(capture.errors().empty())
            << ::testing::PrintToString(capture.errors());
    }
}

/*
 * Dithering moves a chroma value by up to half a bin before truncation, so
 * a value just past the end of an SGILog24 table row can still select the
 * row's last bin.  Row 0 has four bins: at a scaled column of 4.25 (u' about
 * 0.26254, v' about 0.01869, centred in row 0), about a quarter of the
 * dithered encodings select bin 3 and the rest go out of gamut.  The check
 * added for huge chroma sent every one out of gamut.
 */
TEST_F(Luv, DitheredChromaJustPastTheTableSelectsTheLastBin)
{
    constexpr uint32_t kWidth = 128;
    /* Y = 1, s = 9Y / v' and X = u' s / 4 give the chromaticity above. */
    const double v = 0.01869;
    const double u = 0.262538;
    const double s = 9. / v;
    const float x = (float)(u * s / 4.);
    const float z = (float)((s - u * s / 4. - 15.) / 3.);
    std::vector<float> pixels;
    for (uint32_t i = 0; i < kWidth; i++)
    {
        pixels.insert(pixels.end(), {x, 1.f, z});
    }

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setLuvFields(w, kWidth, 1, 1, COMPRESSION_SGILOG24, SGILOGDATAFMT_FLOAT);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SGILOGENCODE, SGILOGENCODE_RANDITHER), 1);
    EXPECT_EQ(TIFFWriteScanline(w, pixels.data(), 0, 0), 1);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    ASSERT_EQ(TIFFSetField(r, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW), 1);
    std::vector<uint32_t> raw(kWidth);
    ASSERT_EQ(TIFFReadScanline(r, raw.data(), 0, 0), 1);
    TIFFClose(r);

    /* The 14-bit chroma code of each LogLuv24 pixel; bin 3 is code 3.  A
     * dither below -0.25 selects it, so all 128 missing it has a chance of
     * 0.75^128, about 1e-16. */
    const auto lastBin = std::count_if(raw.begin(), raw.end(), [](uint32_t p)
                                       { return (p & 0x3fff) == 3; });
    EXPECT_GT(lastBin, 0);
    EXPECT_LT(lastBin, (std::ptrdiff_t)kWidth);
    EXPECT_TRUE(capture.errors().empty())
        << ::testing::PrintToString(capture.errors());
}

/* ===================================================================== */
/* The data format decides how many bytes the codec takes for a pixel,   */
/* while BitsPerSample and SamplesPerPixel decide how long libtiff takes */
/* a row to be.  Tags changed after TIFFTAG_SGILOGDATAFMT can disagree   */
/* with it: such images used to be stored or decoded wrongly without an  */
/* error, or read past the end of the caller's buffer.                   */
/* ===================================================================== */

namespace
{

constexpr uint32_t kMixDim = 16;
constexpr size_t kMixPixels = static_cast<size_t>(kMixDim) * kMixDim;
constexpr const char *kMixMessage = "do not match the SGILog data format";

struct MixFormat
{
    const char *name;
    uint16_t compression;
    uint16_t photometric;
    int datafmt;
    uint16_t bitsPerSample;   // set by TIFFTAG_SGILOGDATAFMT
    uint16_t samplesPerPixel; // set by TIFFTAG_SGILOGDATAFMT or the test
    size_t pixelSize;
};

const MixFormat kMixFormats[] = {
    {"LogL float", COMPRESSION_SGILOG, PHOTOMETRIC_LOGL, SGILOGDATAFMT_FLOAT,
     32, 1, 4},
    {"LogL 16-bit", COMPRESSION_SGILOG, PHOTOMETRIC_LOGL, SGILOGDATAFMT_16BIT,
     16, 1, 2},
    {"LogLuv32 float", COMPRESSION_SGILOG, PHOTOMETRIC_LOGLUV,
     SGILOGDATAFMT_FLOAT, 32, 3, 12},
    {"LogLuv32 16-bit", COMPRESSION_SGILOG, PHOTOMETRIC_LOGLUV,
     SGILOGDATAFMT_16BIT, 16, 3, 6},
    {"LogLuv32 raw", COMPRESSION_SGILOG, PHOTOMETRIC_LOGLUV, SGILOGDATAFMT_RAW,
     32, 1, 4},
    {"LogLuv24 float", COMPRESSION_SGILOG24, PHOTOMETRIC_LOGLUV,
     SGILOGDATAFMT_FLOAT, 32, 3, 12},
    {"LogLuv24 16-bit", COMPRESSION_SGILOG24, PHOTOMETRIC_LOGLUV,
     SGILOGDATAFMT_16BIT, 16, 3, 6},
    {"LogLuv24 raw", COMPRESSION_SGILOG24, PHOTOMETRIC_LOGLUV,
     SGILOGDATAFMT_RAW, 32, 1, 4}};

enum class MixAccess
{
    strip,
    tile,
    wholeTile, // a size of -1: the library takes it from the tags
    scanline
};
constexpr MixAccess kMixAccesses[] = {MixAccess::strip, MixAccess::tile,
                                      MixAccess::wholeTile,
                                      MixAccess::scanline};

bool mixTiled(MixAccess access)
{
    return access == MixAccess::tile || access == MixAccess::wholeTile;
}

// Sample tags set after the data format.
struct MixTags
{
    uint16_t bitsPerSample;
    uint16_t samplesPerPixel;
    uint16_t sampleFormat;
};

std::string mixDescribe(const MixFormat &f, const MixTags &tags,
                        MixAccess access)
{
    return std::string(f.name) + ", BitsPerSample " +
           std::to_string(tags.bitsPerSample) + ", SamplesPerPixel " +
           std::to_string(tags.samplesPerPixel) + ", SampleFormat " +
           std::to_string(tags.sampleFormat) + ", access " +
           std::to_string(static_cast<int>(access));
}

// Image data in the application's format, exactly as large as it needs, so
// that AddressSanitizer sees a read past the end.
std::vector<uint8_t> mixPixels(const MixFormat &f)
{
    std::vector<uint8_t> bytes(kMixPixels * f.pixelSize);
    const auto store = [&bytes](size_t i, auto value)
    { memcpy(&bytes[i * sizeof(value)], &value, sizeof(value)); };
    for (size_t i = 0; i < bytes.size() / (f.bitsPerSample / 8U); i++)
    {
        if (f.datafmt == SGILOGDATAFMT_FLOAT)
        {
            store(i, 0.1F + static_cast<float>(i % 97) / 50.F);
        }
        else if (f.datafmt == SGILOGDATAFMT_RAW)
        {
            store(i, static_cast<uint32_t>((i * 9973U) & 0xffffffU));
        }
        else
        {
            store(i, static_cast<int16_t>(8000 + (i % 251) * 20));
        }
    }
    return bytes;
}

void mixSetFields(TIFF *tif, const MixFormat &f, bool tiled)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kMixDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kMixDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL,
                           f.photometric == PHOTOMETRIC_LOGL ? 1 : 3),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, f.compression), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, f.photometric), 1);
    if (tiled)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, kMixDim), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, kMixDim), 1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kMixDim), 1);
    }
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
              1);
}

void mixSetTags(TIFF *tif, const MixTags &tags)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, tags.bitsPerSample), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, tags.samplesPerPixel),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, tags.sampleFormat), 1);
}

// Write a strip or tile of the image; true if every call succeeded.
bool mixWrite(TIFF *tif, MixAccess access, std::vector<uint8_t> &pixels,
              uint32_t strile = 0)
{
    const tmsize_t size = static_cast<tmsize_t>(pixels.size());
    switch (access)
    {
        case MixAccess::strip:
            return TIFFWriteEncodedStrip(tif, strile, pixels.data(), size) ==
                   size;
        case MixAccess::tile:
            return TIFFWriteEncodedTile(tif, strile, pixels.data(), size) ==
                   size;
        case MixAccess::wholeTile:
            return TIFFWriteEncodedTile(tif, strile, pixels.data(), -1) == size;
        case MixAccess::scanline:
            break;
    }
    const std::ptrdiff_t rowSize =
        static_cast<std::ptrdiff_t>(pixels.size() / kMixDim);
    bool ok = true;
    for (uint32_t y = 0; y < kMixDim; y++)
    {
        const auto begin = pixels.begin() + rowSize * y;
        std::vector<uint8_t> row(begin, begin + rowSize);
        ok = TIFFWriteScanline(tif, row.data(), strile * kMixDim + y, 0) == 1 &&
             ok;
    }
    return ok;
}

// Read a strip or tile into a buffer of the application's size; true if every
// call succeeded.
bool mixRead(TIFF *tif, MixAccess access, std::vector<uint8_t> &out,
             uint32_t strile = 0)
{
    const tmsize_t size = static_cast<tmsize_t>(out.size());
    switch (access)
    {
        case MixAccess::strip:
            return TIFFReadEncodedStrip(tif, strile, out.data(), size) == size;
        case MixAccess::tile:
        case MixAccess::wholeTile:
            return TIFFReadEncodedTile(tif, strile, out.data(), size) == size;
        case MixAccess::scanline:
            break;
    }
    // Rows go through a larger buffer: a wrong scanline size is allowed to
    // fail, not to overflow this test's own buffer.
    std::vector<uint8_t> row(static_cast<size_t>(kMixDim) * 64);
    const size_t rowSize = out.size() / kMixDim;
    bool ok = true;
    for (uint32_t y = 0; y < kMixDim; y++)
    {
        ok = TIFFReadScanline(tif, row.data(), strile * kMixDim + y, 0) == 1 &&
             ok;
        memcpy(&out[rowSize * y], row.data(), rowSize);
    }
    return ok;
}

// The compressed bytes of a strip or tile; empty if none was stored.
std::vector<uint8_t> mixStored(MemoryTiff &mem, uint32_t strile = 0)
{
    std::vector<uint8_t> stored;
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    if (tif == nullptr)
    {
        return stored;
    }
    const uint64_t size = TIFFGetStrileByteCount(tif, strile);
    stored.resize(static_cast<size_t>(size));
    if (size != 0)
    {
        const tmsize_t want = static_cast<tmsize_t>(size);
        const tmsize_t got =
            TIFFIsTiled(tif)
                ? TIFFReadRawTile(tif, strile, stored.data(), want)
                : TIFFReadRawStrip(tif, strile, stored.data(), want);
        EXPECT_EQ(got, want);
    }
    TIFFClose(tif);
    return stored;
}

// Write a file with tags that match the data format.
void mixWriteReference(MemoryTiff &mem, const MixFormat &f, MixAccess access)
{
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NO_FATAL_FAILURE(mixSetFields(tif, f, mixTiled(access)));
    std::vector<uint8_t> pixels = mixPixels(f);
    EXPECT_TRUE(mixWrite(tif, access, pixels));
    TIFFClose(tif);
    EXPECT_TRUE(capture.errors().empty())
        << ::testing::PrintToString(capture.errors());
}

// Every tag combination of interest whose rows are not those of the format.
std::vector<MixTags> mixMismatches(const MixFormat &f)
{
    std::vector<MixTags> result;
    for (const uint16_t bits : {8, 16, 32})
    {
        for (const uint16_t samples : {1, 3})
        {
            // LogL accepts only one sample, whatever the size.
            if (static_cast<size_t>(bits) / 8 * samples != f.pixelSize &&
                (samples == 1 || f.photometric == PHOTOMETRIC_LOGLUV))
            {
                result.push_back({bits, samples, SAMPLEFORMAT_INT});
            }
        }
    }
    return result;
}

} // namespace

TEST_F(Luv, WriteRefusesTagsThatDoNotMatchTheDataFormat)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixTags &tags : mixMismatches(f))
        {
            for (const MixAccess access : kMixAccesses)
            {
                SCOPED_TRACE(mixDescribe(f, tags, access));
                MemoryTiff mem;
                ErrorCapture capture;
                TIFF *tif = mem.open("w", capture.options());
                ASSERT_NO_FATAL_FAILURE(mixSetFields(tif, f, mixTiled(access)));
                ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, tags));
                std::vector<uint8_t> pixels = mixPixels(f);
                const std::vector<uint8_t> before = pixels;
                EXPECT_FALSE(mixWrite(tif, access, pixels));
                EXPECT_TRUE(capture.errorsContain(kMixMessage))
                    << ::testing::PrintToString(capture.errors());
                EXPECT_EQ(pixels, before);
                TIFFClose(tif);
                EXPECT_TRUE(mixStored(mem).empty());
            }
        }
    }
}

TEST_F(Luv, WriteRefusalNamesBothRowSizes)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NO_FATAL_FAILURE(mixSetFields(tif, kMixFormats[0], false));
    ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, {16, 1, SAMPLEFORMAT_INT}));
    std::vector<uint8_t> pixels = mixPixels(kMixFormats[0]);
    EXPECT_FALSE(mixWrite(tif, MixAccess::strip, pixels));
    ASSERT_EQ(capture.errors().size(), 1U);
    EXPECT_TRUE(capture.errorsContain(
        "BitsPerSample 16 and SamplesPerPixel 1 do not match the SGILog data "
        "format: a row has 32 bytes instead of 64"))
        << capture.errors()[0];
    TIFFClose(tif);
}

/* Tags that describe pixels of the same size as the data format's are only
 * a different name for them, and must keep working. */
TEST_F(Luv, TagsOfTheSamePixelSizeAreAccepted)
{
    for (const MixFormat &f : kMixFormats)
    {
        std::vector<MixTags> same;
        for (const uint16_t format : {SAMPLEFORMAT_UINT, SAMPLEFORMAT_INT,
                                      SAMPLEFORMAT_IEEEFP, SAMPLEFORMAT_VOID})
        {
            same.push_back({f.bitsPerSample, f.samplesPerPixel, format});
        }
        if (f.datafmt == SGILOGDATAFMT_RAW)
        {
            same.push_back({8, 4, SAMPLEFORMAT_UINT});
            same.push_back({16, 2, SAMPLEFORMAT_UINT});
        }
        for (const MixAccess access : kMixAccesses)
        {
            MemoryTiff reference;
            ASSERT_NO_FATAL_FAILURE(mixWriteReference(reference, f, access));
            const std::vector<uint8_t> stored = mixStored(reference);
            ASSERT_FALSE(stored.empty());
            for (const MixTags &tags : same)
            {
                SCOPED_TRACE(mixDescribe(f, tags, access));
                MemoryTiff mem;
                ErrorCapture capture;
                TIFF *tif = mem.open("w", capture.options());
                ASSERT_NO_FATAL_FAILURE(mixSetFields(tif, f, mixTiled(access)));
                ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, tags));
                std::vector<uint8_t> pixels = mixPixels(f);
                EXPECT_TRUE(mixWrite(tif, access, pixels));
                TIFFClose(tif);
                EXPECT_TRUE(capture.errors().empty())
                    << ::testing::PrintToString(capture.errors());
                EXPECT_EQ(mixStored(mem), stored);
            }
        }
    }
}

TEST_F(Luv, ReadRefusesTagsThatDoNotMatchTheDataFormat)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixAccess access : kMixAccesses)
        {
            MemoryTiff mem;
            ASSERT_NO_FATAL_FAILURE(mixWriteReference(mem, f, access));

            std::vector<uint8_t> want(kMixPixels * f.pixelSize);
            {
                TIFF *tif = mem.open("r");
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt),
                          1);
                ASSERT_TRUE(mixRead(tif, access, want));
                TIFFClose(tif);
            }

            for (const MixTags &tags : mixMismatches(f))
            {
                SCOPED_TRACE(mixDescribe(f, tags, access));
                ErrorCapture capture;
                TIFF *tif = mem.open("r", capture.options());
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt),
                          1);
                ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, tags));
                std::vector<uint8_t> out(want.size(), 0xCD);
                EXPECT_FALSE(mixRead(tif, access, out));
                EXPECT_TRUE(capture.errorsContain(kMixMessage))
                    << ::testing::PrintToString(capture.errors());

                /* Correcting the tags is enough to read the image. */
                ASSERT_NO_FATAL_FAILURE(
                    mixSetTags(tif, {f.bitsPerSample, f.samplesPerPixel,
                                     SAMPLEFORMAT_UINT}));
                EXPECT_TRUE(mixRead(tif, access, out));
                EXPECT_EQ(out, want);
                TIFFClose(tif);
            }
        }
    }
}

/* A malformed file has the same effect as a tag set by the application:
 * LogLuv data with one sample per pixel is not what SGILOGDATAFMT_FLOAT
 * expects.  Reading used to succeed and leave part of the buffer as it was. */
TEST_F(Luv, ReadRefusesAFileWithTooFewSamplesForTheDataFormat)
{
    for (const uint16_t compression :
         {COMPRESSION_SGILOG, COMPRESSION_SGILOG24})
    {
        SCOPED_TRACE(compression);
        RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
        const std::vector<uint8_t> strip(4096, 0x04);
        const uint64_t data = raw.addData(strip.data(), strip.size());
        raw.addIfd({
            raw.entryLong(TIFFTAG_IMAGEWIDTH, {kMixDim}),
            raw.entryLong(TIFFTAG_IMAGELENGTH, {kMixDim}),
            raw.entryShort(TIFFTAG_BITSPERSAMPLE, {16}),
            raw.entryShort(TIFFTAG_COMPRESSION, {compression}),
            raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_LOGLUV}),
            raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
            raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
            raw.entryLong(TIFFTAG_ROWSPERSTRIP, {kMixDim}),
            raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                          {static_cast<uint32_t>(strip.size())}),
            raw.entryShort(TIFFTAG_SAMPLEFORMAT, {SAMPLEFORMAT_INT}),
        });
        MemoryTiff mem;
        mem.data() = raw.bytes();

        ErrorCapture capture;
        TIFF *tif = mem.open("r", capture.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT),
                  1);
        std::vector<uint8_t> out(static_cast<size_t>(TIFFStripSize(tif)), 0xCD);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(),
                                       static_cast<tmsize_t>(out.size())),
                  static_cast<tmsize_t>(-1));
        EXPECT_TRUE(capture.errorsContain(kMixMessage))
            << ::testing::PrintToString(capture.errors());
        EXPECT_EQ(out, std::vector<uint8_t>(out.size(), 0));

        /* The packed codes need only one sample. */
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_RAW),
                  1);
        std::vector<uint32_t> codes(kMixPixels);
        const tmsize_t size = static_cast<tmsize_t>(kMixPixels) * 4;
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, codes.data(), size), size);
        TIFFClose(tif);
    }
}

/* Without TIFFTAG_SGILOGDATAFMT the format is guessed from the tags at the
 * first write, so tags changed before that always match it. */
TEST_F(Luv, GuessedDataFormatFollowsTheTags)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *tif = mem.open("w", capture.options());
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kMixDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kMixDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kMixDim), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGL), 1);
    ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, {16, 1, SAMPLEFORMAT_INT}));
    ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, {32, 1, SAMPLEFORMAT_IEEEFP}));
    std::vector<uint8_t> pixels = mixPixels(kMixFormats[0]);
    EXPECT_TRUE(mixWrite(tif, MixAccess::strip, pixels));
    TIFFClose(tif);
    EXPECT_TRUE(capture.errors().empty())
        << ::testing::PrintToString(capture.errors());

    MemoryTiff reference;
    ASSERT_NO_FATAL_FAILURE(
        mixWriteReference(reference, kMixFormats[0], MixAccess::strip));
    EXPECT_EQ(mixStored(mem), mixStored(reference));
}

/* TIFFFlush() in update mode lets the tags be changed again, but leaves the
 * encoder set up for the old ones. */
TEST_F(Luv, WriteRefusesTagsChangedAfterAFlush)
{
    constexpr uint32_t kStrips = 2;
    constexpr tmsize_t kStripSize = static_cast<tmsize_t>(kMixPixels) * 2;
    MemoryTiff mem;
    std::vector<int16_t> flat(kMixPixels, 9000);
    {
        TIFF *tif = mem.open("w");
        ASSERT_NO_FATAL_FAILURE(mixSetFields(tif, kMixFormats[1], false));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kMixDim * kStrips), 1);
        for (uint32_t s = 0; s < kStrips; s++)
        {
            ASSERT_EQ(TIFFWriteEncodedStrip(tif, s, flat.data(), kStripSize),
                      kStripSize);
        }
        TIFFClose(tif);
    }

    ErrorCapture capture;
    TIFF *tif = mem.open("r+", capture.options());
    ASSERT_NE(tif, nullptr);
    /* A strip that compresses worse moves, so that the flush writes the
     * strip arrays. */
    std::vector<uint8_t> busy = mixPixels(kMixFormats[1]);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, busy.data(), kStripSize),
              kStripSize);
    ASSERT_EQ(TIFFFlush(tif), 1);
    ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, {32, 1, SAMPLEFORMAT_IEEEFP}));
    std::vector<uint8_t> pixels = mixPixels(kMixFormats[0]);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif, 1, pixels.data(),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(-1));
    EXPECT_TRUE(capture.errorsContain(kMixMessage))
        << ::testing::PrintToString(capture.errors());
    TIFFClose(tif);

    /* The strip is as it was. */
    TIFF *r = mem.open("r");
    ASSERT_NE(r, nullptr);
    std::vector<int16_t> out(kMixPixels);
    EXPECT_EQ(TIFFReadEncodedStrip(r, 1, out.data(), kStripSize), kStripSize);
    EXPECT_EQ(out, flat);
    TIFFClose(r);
}

/* ===================================================================== */
/* In update mode, TIFFFlush() and TIFFForceStrileArrayWriting() let the */
/* data format be changed between two strips.  The encoder stayed set up */
/* for the old format, and setting the format installed a conversion for */
/* reading, which the encoder then called on the caller's buffer.        */
/* ===================================================================== */

namespace
{

constexpr uint32_t kFlushStriles = 3;

// How the tags are made changeable again after a strip or tile is written.
enum class FlushKind
{
    flush,
    forceArrays
};
constexpr FlushKind kFlushKinds[] = {FlushKind::flush, FlushKind::forceArrays};

/* A file of three strips or tiles whose tags describe pixels of format f, as
 * the application passes them.  Only the last one is written, so that writing
 * either of the others changes the strip arrays.  TIFFClose() would replace
 * the tags by those of the stored data: keep the file as it was before. */
void flushMakeFile(MemoryTiff &mem, const MixFormat &f, bool tiled)
{
    MemoryTiff work;
    ErrorCapture capture;
    TIFF *tif = work.open("w", capture.options());
    ASSERT_NO_FATAL_FAILURE(mixSetFields(tif, f, tiled));
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kMixDim * kFlushStriles),
              1);
    std::vector<uint8_t> pixels = mixPixels(f);
    ASSERT_TRUE(mixWrite(tif, tiled ? MixAccess::tile : MixAccess::strip,
                         pixels, kFlushStriles - 1));
    ASSERT_EQ(TIFFCheckpointDirectory(tif), 1);
    mem.data() = work.data();
    TIFFClose(tif);
    ASSERT_TRUE(capture.errors().empty())
        << ::testing::PrintToString(capture.errors());
}

/* Open such a file for update, and write its first strip or tile.  The data
 * format is guessed from the tags: setting it would change the directory, and
 * TIFFFlush() would then start a new one. */
TIFF *flushOpenAndWrite(MemoryTiff &mem, ErrorCapture &capture,
                        const MixFormat &f, MixAccess access)
{
    TIFF *tif = mem.open("r+", capture.options());
    EXPECT_NE(tif, nullptr);
    if (tif != nullptr)
    {
        EXPECT_EQ(
            TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER), 1);
        std::vector<uint8_t> pixels = mixPixels(f);
        EXPECT_TRUE(mixWrite(tif, access, pixels));
    }
    return tif;
}

int flushNow(TIFF *tif, FlushKind kind)
{
    if (kind == FlushKind::flush)
    {
        return TIFFFlush(tif);
    }
    return TIFFFlushData(tif) == 1 ? TIFFForceStrileArrayWriting(tif) : 0;
}

// The pixels of a strip or tile, read on a new handle as format f.
std::vector<uint8_t> flushReadBack(MemoryTiff &mem, const MixFormat &f,
                                   MixAccess access, uint32_t strile)
{
    std::vector<uint8_t> out(kMixPixels * f.pixelSize, 0xCD);
    TIFF *tif = mem.open("r");
    EXPECT_NE(tif, nullptr);
    if (tif != nullptr)
    {
        EXPECT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt), 1);
        EXPECT_TRUE(mixRead(tif, access, out, strile));
        TIFFClose(tif);
    }
    return out;
}

// Call test(from, to) for every two data formats of the same kind of image.
template <typename Test> void flushForEachChange(Test test)
{
    for (const MixFormat &from : kMixFormats)
    {
        for (const MixFormat &to : kMixFormats)
        {
            if (from.compression == to.compression &&
                from.photometric == to.photometric &&
                from.datafmt != to.datafmt)
            {
                SCOPED_TRACE(std::string(from.name) + " to " + to.name);
                test(from, to);
            }
        }
    }
}

} // namespace

TEST_F(Luv, DataFmtChangedAfterAFlushIsUsedByTheNextWrite)
{
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            for (const MixAccess access : kMixAccesses)
            {
                SCOPED_TRACE(static_cast<int>(access));
                MemoryTiff file;
                MemoryTiff fromReference;
                MemoryTiff toReference;
                ASSERT_NO_FATAL_FAILURE(
                    flushMakeFile(file, from, mixTiled(access)));
                ASSERT_NO_FATAL_FAILURE(
                    mixWriteReference(fromReference, from, access));
                ASSERT_NO_FATAL_FAILURE(
                    mixWriteReference(toReference, to, access));
                for (const FlushKind kind : kFlushKinds)
                {
                    SCOPED_TRACE(static_cast<int>(kind));
                    MemoryTiff mem;
                    mem.data() = file.data();
                    ErrorCapture capture;
                    TIFF *tif = flushOpenAndWrite(mem, capture, from, access);
                    ASSERT_NE(tif, nullptr);
                    ASSERT_EQ(flushNow(tif, kind), 1);
                    ASSERT_EQ(
                        TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, to.datafmt),
                        1);
                    std::vector<uint8_t> pixels = mixPixels(to);
                    const std::vector<uint8_t> before = pixels;
                    EXPECT_TRUE(mixWrite(tif, access, pixels, 1));
                    EXPECT_EQ(pixels, before);
                    TIFFClose(tif);
                    EXPECT_TRUE(capture.errors().empty())
                        << ::testing::PrintToString(capture.errors());

                    EXPECT_EQ(mixStored(mem, 0), mixStored(fromReference));
                    EXPECT_EQ(mixStored(mem, 1), mixStored(toReference));
                }
            }
        });
}

/* TIFFForceStrileArrayWriting() does not flush: rows of the last strip can
 * still be waiting when the format changes, and belong to that strip. */
TEST_F(Luv, DataFmtChangeKeepsRowsThatAreNotYetWritten)
{
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            MemoryTiff fromReference;
            MemoryTiff toReference;
            ASSERT_NO_FATAL_FAILURE(
                mixWriteReference(fromReference, from, MixAccess::scanline));
            ASSERT_NO_FATAL_FAILURE(
                mixWriteReference(toReference, to, MixAccess::scanline));
            for (const MixAccess access :
                 {MixAccess::strip, MixAccess::scanline})
            {
                SCOPED_TRACE(static_cast<int>(access));
                MemoryTiff mem;
                ErrorCapture capture;
                ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, from, false));
                TIFF *tif =
                    flushOpenAndWrite(mem, capture, from, MixAccess::strip);
                ASSERT_NE(tif, nullptr);
                std::vector<uint8_t> rows = mixPixels(from);
                ASSERT_TRUE(mixWrite(tif, MixAccess::scanline, rows, 1));
                ASSERT_EQ(TIFFForceStrileArrayWriting(tif), 1);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, to.datafmt),
                          1);
                std::vector<uint8_t> pixels = mixPixels(to);
                EXPECT_TRUE(mixWrite(tif, access, pixels, 2));
                TIFFClose(tif);
                EXPECT_TRUE(capture.errors().empty())
                    << ::testing::PrintToString(capture.errors());

                EXPECT_EQ(mixStored(mem, 1), mixStored(fromReference));
                EXPECT_EQ(mixStored(mem, 2), mixStored(toReference));
            }
        });
}

/* A strip cannot hold rows of both formats. */
TEST_F(Luv, DataFmtChangeInTheMiddleOfAStripRefusesItsNextRow)
{
    MemoryTiff mem;
    ErrorCapture capture;
    const MixFormat &from = kMixFormats[1];
    ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, from, false));
    TIFF *tif = flushOpenAndWrite(mem, capture, from, MixAccess::strip);
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> row = mixPixels(from);
    ASSERT_EQ(TIFFWriteScanline(tif, row.data(), kMixDim, 0), 1);
    ASSERT_EQ(TIFFForceStrileArrayWriting(tif), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_FLOAT), 1);
    std::vector<uint8_t> pixels = mixPixels(kMixFormats[0]);
    const std::vector<uint8_t> before = pixels;
    EXPECT_EQ(TIFFWriteScanline(tif, pixels.data(), kMixDim + 1, 0), -1);
    EXPECT_TRUE(capture.errorsContain("Cannot continue strip 1"))
        << ::testing::PrintToString(capture.errors());
    EXPECT_EQ(pixels, before);
    TIFFClose(tif);
}

TEST_F(Luv, DataFmtChangedAfterAFlushIsUsedByTheNextRead)
{
    struct Accesses
    {
        MixAccess write;
        MixAccess read;
    };
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            for (const Accesses &a :
                 {Accesses{MixAccess::strip, MixAccess::strip},
                  Accesses{MixAccess::tile, MixAccess::tile},
                  Accesses{MixAccess::scanline, MixAccess::scanline},
                  // The strip written last is the one that is read.
                  Accesses{MixAccess::strip, MixAccess::scanline}})
            {
                SCOPED_TRACE(static_cast<int>(a.write));
                SCOPED_TRACE(static_cast<int>(a.read));
                MemoryTiff mem;
                ErrorCapture capture;
                ASSERT_NO_FATAL_FAILURE(
                    flushMakeFile(mem, from, mixTiled(a.write)));
                TIFF *tif = flushOpenAndWrite(mem, capture, from, a.write);
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFFlush(tif), 1);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, to.datafmt),
                          1);
                std::vector<uint8_t> out(kMixPixels * to.pixelSize, 0xCD);
                EXPECT_TRUE(mixRead(tif, a.read, out));
                TIFFClose(tif);
                EXPECT_TRUE(capture.errors().empty())
                    << ::testing::PrintToString(capture.errors());
                EXPECT_EQ(out, flushReadBack(mem, to, a.read, 0));
            }
        });
}

/* Once the handle reads again, a format change must take effect on the next
 * row, as on a handle that has not written. */
TEST_F(Luv, DataFmtChangeWhileReadingTakesEffectAfterAWrite)
{
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            MemoryTiff mem;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, from, false));
            TIFF *tif = flushOpenAndWrite(mem, capture, from, MixAccess::strip);
            ASSERT_NE(tif, nullptr);
            ASSERT_EQ(TIFFFlush(tif), 1);

            std::vector<uint8_t> toRows(kMixPixels * to.pixelSize);
            std::vector<uint8_t> fromRows(kMixPixels * from.pixelSize);
            const size_t toSize = toRows.size() / kMixDim;
            const size_t fromSize = fromRows.size() / kMixDim;
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, to.datafmt), 1);
            EXPECT_EQ(TIFFReadScanline(tif, toRows.data(), 0, 0), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, from.datafmt),
                      1);
            EXPECT_EQ(TIFFReadScanline(tif, &fromRows[fromSize], 1, 0), 1);
            TIFFClose(tif);
            EXPECT_TRUE(capture.errors().empty())
                << ::testing::PrintToString(capture.errors());

            const std::vector<uint8_t> toWant =
                flushReadBack(mem, to, MixAccess::strip, 0);
            const std::vector<uint8_t> fromWant =
                flushReadBack(mem, from, MixAccess::strip, 0);
            EXPECT_EQ(memcmp(toRows.data(), toWant.data(), toSize), 0);
            EXPECT_EQ(
                memcmp(&fromRows[fromSize], &fromWant[fromSize], fromSize), 0);
        });
}

/* The read sets the codec up for the new format, but to decode: the write must
 * set it up again, not convert the caller's buffer with the conversion for
 * reading. */
TEST_F(Luv, WriteAfterAReadUsesTheChangedDataFmt)
{
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            for (const MixAccess access : kMixAccesses)
            {
                SCOPED_TRACE(static_cast<int>(access));
                MemoryTiff mem;
                MemoryTiff toReference;
                ErrorCapture capture;
                ASSERT_NO_FATAL_FAILURE(
                    flushMakeFile(mem, from, mixTiled(access)));
                ASSERT_NO_FATAL_FAILURE(
                    mixWriteReference(toReference, to, access));
                TIFF *tif = flushOpenAndWrite(mem, capture, from, access);
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFFlush(tif), 1);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, to.datafmt),
                          1);
                std::vector<uint8_t> out(kMixPixels * to.pixelSize);
                EXPECT_TRUE(mixRead(tif, access, out));

                std::vector<uint8_t> pixels = mixPixels(to);
                const std::vector<uint8_t> before = pixels;
                EXPECT_TRUE(mixWrite(tif, access, pixels, 1));
                EXPECT_EQ(pixels, before);
                TIFFClose(tif);
                EXPECT_TRUE(capture.errors().empty())
                    << ::testing::PrintToString(capture.errors());
                EXPECT_EQ(mixStored(mem, 1), mixStored(toReference));
            }
        });
}

/* The other way round.  A refused read selects the decoder first, and
 * correcting the tags lets the encoder be set up.  Reading then used to succeed
 * without storing the pixels in the caller's buffer, which it converted as if
 * they were to be written. */
TEST_F(Luv, ReadAfterAWriteSucceedsAfterARefusedRead)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixAccess access : kMixAccesses)
        {
            SCOPED_TRACE(f.name);
            SCOPED_TRACE(static_cast<int>(access));
            MemoryTiff mem;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, f, mixTiled(access)));
            const std::vector<uint8_t> want = flushReadBack(mem, f, access, 2);
            TIFF *tif = mem.open("r+", capture.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt), 1);
            ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, mixMismatches(f)[0]));
            std::vector<uint8_t> out(kMixPixels * f.pixelSize);
            EXPECT_FALSE(mixRead(tif, access, out, 2));
            EXPECT_TRUE(capture.errorsContain(kMixMessage))
                << ::testing::PrintToString(capture.errors());
            const size_t refusals = capture.errors().size();

            ASSERT_NO_FATAL_FAILURE(mixSetTags(
                tif, {f.bitsPerSample, f.samplesPerPixel, SAMPLEFORMAT_UINT}));
            std::vector<uint8_t> pixels = mixPixels(f);
            EXPECT_TRUE(mixWrite(tif, access, pixels));
            EXPECT_TRUE(mixRead(tif, access, out, 2));
            EXPECT_EQ(out, want);
            TIFFClose(tif);
            EXPECT_EQ(capture.errors().size(), refusals)
                << ::testing::PrintToString(capture.errors());
        }
    }
}

/* Reading after a write sets the codec up to decode, so that a change of the
 * format then sets up the decoder again. */
TEST_F(Luv, DataFmtChangeAfterAWriteAndAReadIsUsedByTheNextRead)
{
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            MemoryTiff mem;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, from, false));
            TIFF *tif = flushOpenAndWrite(mem, capture, from, MixAccess::strip);
            ASSERT_NE(tif, nullptr);
            ASSERT_EQ(TIFFFlush(tif), 1);
            std::vector<uint8_t> first(kMixPixels * from.pixelSize, 0xCD);
            EXPECT_TRUE(mixRead(tif, MixAccess::strip, first, 2));

            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, to.datafmt), 1);
            std::vector<uint8_t> out(kMixPixels * to.pixelSize, 0xCD);
            EXPECT_TRUE(mixRead(tif, MixAccess::scanline, out, 2));
            TIFFClose(tif);
            EXPECT_TRUE(capture.errors().empty())
                << ::testing::PrintToString(capture.errors());
            EXPECT_EQ(first, flushReadBack(mem, from, MixAccess::strip, 2));
            EXPECT_EQ(out, flushReadBack(mem, to, MixAccess::strip, 2));
        });
}

/* SGILOGDATAFMT_8BIT is only for reading. */
TEST_F(Luv, EightBitDataFmtSetAfterAFlushIsRefusedByTheNextWrite)
{
    for (const MixFormat &from : kMixFormats)
    {
        SCOPED_TRACE(from.name);
        MemoryTiff mem;
        ErrorCapture capture;
        ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, from, false));
        TIFF *tif = flushOpenAndWrite(mem, capture, from, MixAccess::strip);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFFlush(tif), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_8BIT),
                  1);
        std::vector<uint8_t> pixels(static_cast<size_t>(TIFFStripSize(tif)),
                                    0x40);
        const std::vector<uint8_t> before = pixels;
        EXPECT_FALSE(mixWrite(tif, MixAccess::strip, pixels, 1));
        EXPECT_TRUE(capture.errorsContain("SGILog compression supported only"))
            << ::testing::PrintToString(capture.errors());
        EXPECT_EQ(pixels, before);
        TIFFClose(tif);
    }
}

/* ===================================================================== */
/* An update-mode handle can both read and write.  TIFF_CODERSETUP stays */
/* set after the first access, so the codec itself has to notice that it */
/* is set up for the other direction.  It used to fail with "scanline    */
/* encoding is not implemented" or "decoding".                           */
/* ===================================================================== */

namespace
{

// How a test writes and reads the striles of one image.
struct SwitchAccesses
{
    MixAccess write;
    MixAccess read;
};
constexpr SwitchAccesses kSwitchAccesses[] = {
    {MixAccess::strip, MixAccess::strip},
    {MixAccess::tile, MixAccess::tile},
    {MixAccess::wholeTile, MixAccess::wholeTile},
    {MixAccess::scanline, MixAccess::scanline},
    {MixAccess::strip, MixAccess::scanline},
    {MixAccess::scanline, MixAccess::strip}};

struct SwitchStep
{
    bool write;
    uint32_t strile;
    size_t variant; // of the pixels to write
};

// Different pixels for each variant, so that one strile is not mistaken for
// another.
std::vector<uint8_t> switchPixels(const MixFormat &f, size_t variant)
{
    std::vector<uint8_t> pixels = mixPixels(f);
    std::rotate(pixels.begin(),
                pixels.begin() +
                    static_cast<std::ptrdiff_t>(variant * 5 * f.pixelSize),
                pixels.end());
    return pixels;
}

// Write a strile on a handle that is used for nothing else.
void switchWriteAlone(MemoryTiff &mem, const MixFormat &f, MixAccess access,
                      uint32_t strile, std::vector<uint8_t> &pixels)
{
    ErrorCapture capture;
    TIFF *tif = mem.open("r+", capture.options());
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
              1);
    EXPECT_TRUE(mixWrite(tif, access, pixels, strile));
    TIFFClose(tif);
    EXPECT_TRUE(capture.errors().empty())
        << ::testing::PrintToString(capture.errors());
}

/* Run the steps on one handle.  Every read must return, and every strile must
 * store, what separate handles do. */
void switchRun(const MixFormat &f, const SwitchAccesses &access,
               const std::vector<SwitchStep> &steps)
{
    MemoryTiff mem;
    ErrorCapture capture;
    ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, f, mixTiled(access.write)));
    MemoryTiff reference;
    reference.data() = mem.data();
    TIFF *tif = mem.open("r+", capture.options());
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
              1);
    for (size_t i = 0; i < steps.size(); i++)
    {
        SCOPED_TRACE("step " + std::to_string(i));
        const SwitchStep &step = steps[i];
        if (step.write)
        {
            std::vector<uint8_t> pixels = switchPixels(f, step.variant);
            const std::vector<uint8_t> before = pixels;
            EXPECT_TRUE(mixWrite(tif, access.write, pixels, step.strile));
            EXPECT_EQ(pixels, before);
            ASSERT_NO_FATAL_FAILURE(switchWriteAlone(reference, f, access.write,
                                                     step.strile, pixels));
        }
        else
        {
            std::vector<uint8_t> out(kMixPixels * f.pixelSize, 0xCD);
            EXPECT_TRUE(mixRead(tif, access.read, out, step.strile));
            EXPECT_EQ(out,
                      flushReadBack(reference, f, access.read, step.strile));
        }
    }
    TIFFClose(tif);
    EXPECT_TRUE(capture.errors().empty())
        << ::testing::PrintToString(capture.errors());
    for (uint32_t strile = 0; strile < kFlushStriles; strile++)
    {
        EXPECT_EQ(mixStored(mem, strile), mixStored(reference, strile))
            << "strile " << strile;
    }
}

// Run the steps for every data format and access.
void switchRunAll(const std::vector<SwitchStep> &steps)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const SwitchAccesses &access : kSwitchAccesses)
        {
            SCOPED_TRACE(f.name);
            SCOPED_TRACE("write access " +
                         std::to_string(static_cast<int>(access.write)) +
                         ", read access " +
                         std::to_string(static_cast<int>(access.read)));
            switchRun(f, access, steps);
        }
    }
}

} // namespace

TEST_F(Luv, OneHandleCanReadAndThenWrite)
{
    switchRunAll({{false, 2, 0},
                  {true, 0, 1},
                  {false, 0, 0},
                  {true, 1, 2},
                  {false, 2, 0},
                  {true, 2, 3}, // the strile that was read last
                  {false, 1, 0},
                  {false, 2, 0}});
}

TEST_F(Luv, OneHandleCanWriteAndThenRead)
{
    switchRunAll({{true, 0, 1},
                  {false, 2, 0},
                  {true, 1, 2},
                  {false, 1, 0}, // the strile that was written last
                  {true, 1, 3},
                  {true, 0, 4},
                  {false, 1, 0},
                  {false, 0, 0}});
}

/* Scanline access continues a strip without starting it again.  A read in the
 * middle of a strip that is being written ends that strip: its next row must
 * not reach the decoder's conversion, or be stored after the wrong rows. */
TEST_F(Luv, ReadingInTheMiddleOfAWrittenStripEndsIt)
{
    constexpr uint32_t kHalf = kMixDim / 2;
    for (const MixFormat &f : kMixFormats)
    {
        for (const uint32_t readStrip : {0U, 2U})
        {
            SCOPED_TRACE(f.name);
            SCOPED_TRACE(readStrip);
            MemoryTiff mem;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, f, false));
            TIFF *tif = mem.open("r+", capture.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER),
                1);
            std::vector<uint8_t> pixels = switchPixels(f, 1);
            const std::vector<uint8_t> before = pixels;
            const size_t rowSize = pixels.size() / kMixDim;
            std::vector<uint8_t> out(pixels.size(), 0xCD);
            for (uint32_t y = 0; y < kHalf; y++)
            {
                ASSERT_EQ(TIFFWriteScanline(tif, &pixels[rowSize * y], y, 0),
                          1);
            }
            for (uint32_t y = 0; y < kHalf; y++)
            {
                EXPECT_EQ(TIFFReadScanline(tif, &out[rowSize * y],
                                           readStrip * kMixDim + y, 0),
                          1);
            }
            EXPECT_TRUE(capture.errors().empty())
                << ::testing::PrintToString(capture.errors());

            EXPECT_EQ(
                TIFFWriteScanline(tif, &pixels[rowSize * kHalf], kHalf, 0), -1);
            EXPECT_EQ(capture.errors().size(), 1U)
                << ::testing::PrintToString(capture.errors());
            EXPECT_EQ(pixels, before);

            /* The strip can be written again from its first row. */
            EXPECT_TRUE(mixWrite(tif, MixAccess::scanline, pixels, 0));
            TIFFClose(tif);
            EXPECT_EQ(capture.errors().size(), 1U)
                << ::testing::PrintToString(capture.errors());

            const std::vector<uint8_t> want =
                flushReadBack(mem, f, MixAccess::strip, readStrip);
            EXPECT_EQ(memcmp(out.data(), want.data(), rowSize * kHalf), 0);
            MemoryTiff reference;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(reference, f, false));
            ASSERT_NO_FATAL_FAILURE(
                switchWriteAlone(reference, f, MixAccess::scanline, 0, pixels));
            EXPECT_EQ(mixStored(mem), mixStored(reference));
        }
    }
}

/* And the other way round: the next row of a strip that was being read must
 * not reach the encoder's conversion. */
TEST_F(Luv, WritingInTheMiddleOfAReadStripEndsIt)
{
    constexpr uint32_t kHalf = kMixDim / 2;
    constexpr uint32_t kFirst = 2 * kMixDim;
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixAccess access : {MixAccess::strip, MixAccess::scanline})
        {
            SCOPED_TRACE(f.name);
            SCOPED_TRACE(static_cast<int>(access));
            MemoryTiff mem;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, f, false));
            const std::vector<uint8_t> want =
                flushReadBack(mem, f, MixAccess::strip, 2);
            TIFF *tif = mem.open("r+", capture.options());
            ASSERT_NE(tif, nullptr);
            std::vector<uint8_t> out(want.size(), 0xCD);
            const size_t rowSize = out.size() / kMixDim;
            for (uint32_t y = 0; y < kHalf; y++)
            {
                ASSERT_EQ(
                    TIFFReadScanline(tif, &out[rowSize * y], kFirst + y, 0), 1);
            }
            std::vector<uint8_t> pixels = mixPixels(f);
            EXPECT_TRUE(mixWrite(tif, access, pixels, 0));
            EXPECT_TRUE(capture.errors().empty())
                << ::testing::PrintToString(capture.errors());

            /* The codec cannot seek, so the strip starts at its first row. */
            EXPECT_EQ(
                TIFFReadScanline(tif, &out[rowSize * kHalf], kFirst + kHalf, 0),
                -1);
            EXPECT_EQ(capture.errors().size(), 1U)
                << ::testing::PrintToString(capture.errors());
            EXPECT_TRUE(mixRead(tif, MixAccess::scanline, out, 2));
            EXPECT_EQ(out, want);
            TIFFClose(tif);
            EXPECT_EQ(capture.errors().size(), 1U)
                << ::testing::PrintToString(capture.errors());
        }
    }
}

/* TIFFReadFromUserBuffer() decodes without reading a strile of the file. */
TEST_F(Luv, UserBufferCanBeDecodedBetweenWrites)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixAccess access : kMixAccesses)
        {
            SCOPED_TRACE(f.name);
            SCOPED_TRACE(static_cast<int>(access));
            MemoryTiff mem;
            MemoryTiff reference;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, f, mixTiled(access)));
            ASSERT_NO_FATAL_FAILURE(mixWriteReference(reference, f, access));
            std::vector<uint8_t> stored = mixStored(mem, 2);
            const std::vector<uint8_t> want = flushReadBack(mem, f, access, 2);
            TIFF *tif = flushOpenAndWrite(mem, capture, f, access);
            ASSERT_NE(tif, nullptr);
            std::vector<uint8_t> out(want.size(), 0xCD);
            EXPECT_EQ(TIFFReadFromUserBuffer(
                          tif, 2, stored.data(),
                          static_cast<tmsize_t>(stored.size()), out.data(),
                          static_cast<tmsize_t>(out.size())),
                      1);
            EXPECT_EQ(out, want);
            std::vector<uint8_t> pixels = mixPixels(f);
            EXPECT_TRUE(mixWrite(tif, access, pixels, 1));
            TIFFClose(tif);
            EXPECT_TRUE(capture.errors().empty())
                << ::testing::PrintToString(capture.errors());
            EXPECT_EQ(mixStored(mem, 0), mixStored(reference));
            EXPECT_EQ(mixStored(mem, 1), mixStored(reference));
        }
    }
}

/* A write that cannot be set up is refused, and leaves the handle able to read
 * the same strile. */
TEST_F(Luv, ReadingGoesOnAfterAWriteThatTheDataFormatDoesNotAllow)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixAccess access : kMixAccesses)
        {
            SCOPED_TRACE(f.name);
            SCOPED_TRACE(static_cast<int>(access));
            MemoryTiff mem;
            ErrorCapture capture;
            ASSERT_NO_FATAL_FAILURE(flushMakeFile(mem, f, mixTiled(access)));
            TIFF *tif = mem.open("r+", capture.options());
            ASSERT_NE(tif, nullptr);
            /* The file made for the raw format has only one. */
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL,
                                   f.photometric == PHOTOMETRIC_LOGL ? 1 : 3),
                      1);
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_8BIT),
                1);
            const tmsize_t size =
                TIFFIsTiled(tif) ? TIFFTileSize(tif) : TIFFStripSize(tif);
            std::vector<uint8_t> first(static_cast<size_t>(size), 0xCD);
            ASSERT_TRUE(mixRead(tif, access, first, 2));
            ASSERT_TRUE(capture.errors().empty())
                << ::testing::PrintToString(capture.errors());

            std::vector<uint8_t> pixels(first.size(), 0x40);
            const std::vector<uint8_t> before = pixels;
            EXPECT_FALSE(mixWrite(tif, access, pixels, 2));
            EXPECT_TRUE(
                capture.errorsContain("SGILog compression supported only"))
                << ::testing::PrintToString(capture.errors());
            EXPECT_EQ(pixels, before);
            const size_t refusals = capture.errors().size();

            std::vector<uint8_t> again(first.size(), 0xCD);
            EXPECT_TRUE(mixRead(tif, access, again, 2));
            EXPECT_EQ(again, first);
            EXPECT_EQ(capture.errors().size(), refusals)
                << ::testing::PrintToString(capture.errors());
            TIFFClose(tif);
        }
    }
}

/* The row size is checked for the write as well, not only when the codec was
 * set up to read. */
TEST_F(Luv, WriteAfterAReadRefusesTagsThatDoNotMatchTheDataFormat)
{
    for (const MixFormat &f : kMixFormats)
    {
        for (const MixTags &tags : mixMismatches(f))
        {
            for (const MixAccess access : kMixAccesses)
            {
                SCOPED_TRACE(mixDescribe(f, tags, access));
                MemoryTiff mem;
                ErrorCapture capture;
                ASSERT_NO_FATAL_FAILURE(
                    flushMakeFile(mem, f, mixTiled(access)));
                TIFF *tif = mem.open("r+", capture.options());
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, f.datafmt),
                          1);
                std::vector<uint8_t> out(kMixPixels * f.pixelSize);
                ASSERT_TRUE(mixRead(tif, access, out, 2));
                ASSERT_TRUE(capture.errors().empty())
                    << ::testing::PrintToString(capture.errors());
                ASSERT_NO_FATAL_FAILURE(mixSetTags(tif, tags));
                std::vector<uint8_t> pixels = mixPixels(f);
                const std::vector<uint8_t> before = pixels;
                EXPECT_FALSE(mixWrite(tif, access, pixels));
                EXPECT_TRUE(capture.errorsContain(kMixMessage))
                    << ::testing::PrintToString(capture.errors());
                EXPECT_EQ(pixels, before);
                TIFFClose(tif);
            }
        }
    }
}

/* A data format that was guessed for the read is guessed again for the write,
 * from the tags the application has set since. */
TEST_F(Luv, DataFormatGuessedForAReadIsGuessedAgainForAWrite)
{
    flushForEachChange(
        [](const MixFormat &from, const MixFormat &to)
        {
            for (const MixAccess access : kMixAccesses)
            {
                SCOPED_TRACE(static_cast<int>(access));
                MemoryTiff mem;
                MemoryTiff reference;
                ErrorCapture capture;
                ASSERT_NO_FATAL_FAILURE(
                    flushMakeFile(mem, from, mixTiled(access)));
                ASSERT_NO_FATAL_FAILURE(
                    mixWriteReference(reference, to, access));
                TIFF *tif = mem.open("r+", capture.options());
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SGILOGENCODE,
                                       SGILOGENCODE_NODITHER),
                          1);
                std::vector<uint8_t> out(kMixPixels * from.pixelSize);
                ASSERT_TRUE(mixRead(tif, access, out, 2));
                const int sampleFormat =
                    to.datafmt == SGILOGDATAFMT_FLOAT ? SAMPLEFORMAT_IEEEFP
                    : to.datafmt == SGILOGDATAFMT_RAW ? SAMPLEFORMAT_UINT
                                                      : SAMPLEFORMAT_INT;
                ASSERT_NO_FATAL_FAILURE(
                    mixSetTags(tif, {to.bitsPerSample, to.samplesPerPixel,
                                     static_cast<uint16_t>(sampleFormat)}));
                std::vector<uint8_t> pixels = mixPixels(to);
                EXPECT_TRUE(mixWrite(tif, access, pixels));
                TIFFClose(tif);
                EXPECT_TRUE(capture.errors().empty())
                    << ::testing::PrintToString(capture.errors());
                EXPECT_EQ(mixStored(mem), mixStored(reference));
            }
        });
}
