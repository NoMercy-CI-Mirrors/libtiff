/*
 * Black-box tests of the LERC codec (tif_lerc.c) through the public API.
 *
 * These tests characterise the current behaviour before any internal
 * refactoring.  The compression itself is performed by the external
 * liblerc, whose encoded bytes and message wording vary between
 * versions, so unlike the byte-oriented codec suites nothing here pins
 * encoder output bytes or liblerc-generated text.  What is pinned is
 * libtiff's own contract: the accepted sample formats, the codec
 * pseudo-tags, lossless round trips at the default MAXZERROR of 0, the
 * error bound at a nonzero MAXZERROR, and the diagnostics tif_lerc.c
 * itself reports (checked by module name and discriminating phrase).
 *
 * Decoder robustness is tested with hand-assembled files (RawTiff)
 * carrying garbage, truncated or transplanted LERC blobs, which the
 * library's writer could not produce.
 */

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"

#ifdef LERC_SUPPORT
/* For the liblerc API version libtiff was built with: some tests need a
 * newer one. */
#include "Lerc_c_api.h"
#endif
#ifndef LERC_AT_LEAST_VERSION
#define LERC_AT_LEAST_VERSION(maj, min, patch) 0
#endif

using tifftest::ErrorCapture;
using tifftest::isDiag;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

namespace
{

// Every test skips when the codec is not compiled in.
class Lerc : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_LERC))
        {
            GTEST_SKIP() << "LERC codec not configured";
        }
    }
};

// Set the fields of a greyscale (or RGB, for samplesPerPixel 3) LERC image.
void setFields(TIFF *tif, uint32_t width, uint32_t length,
               uint32_t rowsPerStrip, uint16_t bitsPerSample,
               uint16_t sampleFormat, uint16_t samplesPerPixel = 1,
               uint16_t planarConfig = PLANARCONFIG_CONTIG)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bitsPerSample), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, sampleFormat), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, samplesPerPixel), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                           samplesPerPixel == 3 ? PHOTOMETRIC_RGB
                                                : PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, planarConfig), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_LERC), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
}

// Deterministic, varied sample values of any supported element type.
template <typename T> std::vector<T> makePixels(size_t count)
{
    std::vector<T> pixels(count);
    for (size_t i = 0; i < count; i++)
    {
        if constexpr (std::is_floating_point_v<T>)
        {
            pixels[i] =
                static_cast<T>(i) * static_cast<T>(0.25) - static_cast<T>(100);
        }
        else
        {
            pixels[i] = static_cast<T>(i * 2654435761u + 12345u);
        }
    }
    return pixels;
}

/*
 * Write `pixels` as a single-strip greyscale image and read it back.
 * maxZError 0 keeps the codec's default; additionalCompression -1 keeps
 * LERC_ADD_COMPRESSION_NONE.
 */
template <typename T>
std::vector<T> stripRoundTrip(MemoryTiff &mem, ErrorCapture &capture,
                              const std::vector<T> &pixels, uint32_t width,
                              uint32_t length, uint16_t sampleFormat,
                              double maxZError = 0.0,
                              int additionalCompression = -1)
{
    std::vector<T> out;
    const tmsize_t nbytes =
        static_cast<tmsize_t>(pixels.size()) * static_cast<tmsize_t>(sizeof(T));

    TIFF *w = mem.open("w", capture.options());
    EXPECT_NE(w, nullptr);
    if (w == nullptr)
    {
        return out;
    }
    setFields(w, width, length, length, static_cast<uint16_t>(sizeof(T) * 8),
              sampleFormat);
    if (maxZError != 0.0)
    {
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_MAXZERROR, maxZError), 1);
    }
    if (additionalCompression >= 0)
    {
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_ADD_COMPRESSION,
                               additionalCompression),
                  1);
    }
    std::vector<T> src = pixels; /* the writer may alter its input */
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, src.data(), nbytes), nbytes);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    EXPECT_NE(r, nullptr);
    if (r == nullptr)
    {
        return out;
    }
    out.resize(pixels.size());
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), nbytes), nbytes);
    TIFFClose(r);
    return out;
}

template <typename T> void expectLosslessRoundTrip(uint16_t sampleFormat)
{
    constexpr uint32_t kDim = 8;
    MemoryTiff mem;
    ErrorCapture capture;
    const std::vector<T> pixels = makePixels<T>(kDim * kDim);
    const std::vector<T> out =
        stripRoundTrip(mem, capture, pixels, kDim, kDim, sampleFormat);
    ASSERT_EQ(out.size(), pixels.size());
    EXPECT_EQ(std::memcmp(out.data(), pixels.data(), pixels.size() * sizeof(T)),
              0);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

// Encode an 8-bit greyscale image and return the raw LERC blob of strip 0.
std::vector<uint8_t> encodeLercStrip(MemoryTiff &mem,
                                     const std::vector<uint8_t> &pixels,
                                     uint32_t width, uint32_t length)
{
    TIFF *tif = mem.open("wl");
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    setFields(tif, width, length, length, 8, SAMPLEFORMAT_UINT);
    std::vector<uint8_t> src = pixels;
    EXPECT_EQ(TIFFWriteEncodedStrip(tif, 0, src.data(),
                                    static_cast<tmsize_t>(src.size())),
              static_cast<tmsize_t>(src.size()));
    TIFFClose(tif);

    TIFF *r = mem.open("r");
    EXPECT_NE(r, nullptr);
    if (r == nullptr)
    {
        return {};
    }
    const tmsize_t rawSize = TIFFRawStripSize(r, 0);
    EXPECT_GT(rawSize, 0);
    std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
    EXPECT_EQ(TIFFReadRawStrip(r, 0, raw.data(), rawSize), rawSize);
    TIFFClose(r);
    return raw;
}

// Build a one-IFD 8-bit greyscale LERC file around a hand-assembled strip.
void buildLercFile(MemoryTiff &mem, const std::vector<uint8_t> &strip,
                   uint32_t width, uint32_t length, uint32_t rowsPerStrip)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(strip.data(), strip.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {width}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {length}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {rowsPerStrip}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                      {static_cast<uint32_t>(strip.size())}),
    });
    mem.data() = raw.bytes();
}

} // namespace

TEST_F(Lerc, CodecIsRegistered)
{
    const TIFFCodec *codec = TIFFFindCODEC(COMPRESSION_LERC);
    ASSERT_NE(codec, nullptr);
    EXPECT_STREQ(codec->name, "LERC");

    /* tif_lerc.c deliberately defines no maximum compression ratio (the
     * real ratio can reach millions), so the anti-decompression-bomb
     * heuristic reports 0, "unknown". */
    MemoryTiff mem;
    TIFF *tif = mem.open("w");
    ASSERT_NE(tif, nullptr);
    setFields(tif, 8, 8, 8, 8, SAMPLEFORMAT_UINT);
    EXPECT_EQ(TIFFGetMaxCompressionRatio(tif), 0u);
    TIFFClose(tif);
}

/*
 * GetLercDataType() accepts exactly the 8/16/32-bit signed and unsigned
 * integer formats and 32/64-bit IEEE floats.  At the default MAXZERROR
 * of 0 every one of them round-trips bit-exactly, floats included.
 */
TEST_F(Lerc, AllSupportedSampleTypesRoundTripLosslessly)
{
    {
        SCOPED_TRACE("int8");
        expectLosslessRoundTrip<int8_t>(SAMPLEFORMAT_INT);
    }
    {
        SCOPED_TRACE("uint8");
        expectLosslessRoundTrip<uint8_t>(SAMPLEFORMAT_UINT);
    }
    {
        SCOPED_TRACE("int16");
        expectLosslessRoundTrip<int16_t>(SAMPLEFORMAT_INT);
    }
    {
        SCOPED_TRACE("uint16");
        expectLosslessRoundTrip<uint16_t>(SAMPLEFORMAT_UINT);
    }
    {
        SCOPED_TRACE("int32");
        expectLosslessRoundTrip<int32_t>(SAMPLEFORMAT_INT);
    }
    {
        SCOPED_TRACE("uint32");
        expectLosslessRoundTrip<uint32_t>(SAMPLEFORMAT_UINT);
    }
    {
        SCOPED_TRACE("float32");
        expectLosslessRoundTrip<float>(SAMPLEFORMAT_IEEEFP);
    }
    {
        SCOPED_TRACE("float64");
        expectLosslessRoundTrip<double>(SAMPLEFORMAT_IEEEFP);
    }
}

/*
 * #1222: an unsupported sample type is rejected when encoding or
 * decoding is set up, with an error that names SampleFormat and
 * BitsPerSample.  It used to be reported by GetLercDataType() at each
 * PreEncode or PreDecode, naming an internal field instead of the values.
 */
TEST_F(Lerc, UnsupportedSampleTypesAreRejectedOnWrite)
{
    struct Case
    {
        const char *name;
        uint16_t bitsPerSample;
        uint16_t sampleFormat;
        const char *expected;
    };
    const Case cases[] = {
        {"1-bit bilevel", 1, SAMPLEFORMAT_UINT,
         "SampleFormat=UINT with BitsPerSample=1"},
        {"64-bit integer", 64, SAMPLEFORMAT_INT,
         "SampleFormat=INT with BitsPerSample=64"},
        {"16-bit float", 16, SAMPLEFORMAT_IEEEFP,
         "SampleFormat=IEEEFP with BitsPerSample=16"},
    };

    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.name);
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        /* Two strips: each failing write reports one error, from setup. */
        setFields(w, 8, 8, 4, c.bitsPerSample, c.sampleFormat);
        const tmsize_t stripBytes = TIFFStripSize(w);
        ASSERT_GT(stripBytes, 0);
        std::vector<uint8_t> data(static_cast<size_t>(stripBytes), 0x5A);
        for (uint32_t s = 0; s < 2; s++)
        {
            EXPECT_EQ(TIFFWriteEncodedStrip(w, s, data.data(), stripBytes),
                      static_cast<tmsize_t>(-1));
            ASSERT_EQ(capture.errors().size(), s + 1u);
            EXPECT_TRUE(isDiag(capture.errors()[s], "LERCSetupEncode",
                               {"LERC does not support", c.expected}));
        }
        TIFFClose(w);
    }
}

TEST_F(Lerc, UnsupportedSampleTypeIsRejectedOnRead)
{
    const uint8_t garbage[16] = {0};
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(garbage, sizeof(garbage));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {16}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {sizeof(garbage)}),
        raw.entryShort(TIFFTAG_SAMPLEFORMAT, {SAMPLEFORMAT_IEEEFP}),
    });
    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    uint16_t out[4];
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out, sizeof(out)),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "LERCSetupDecode",
                       {"LERC does not support",
                        "SampleFormat=IEEEFP with BitsPerSample=16"}));
    TIFFClose(r);
}

TEST_F(Lerc, FloatMaxZErrorBoundsTheErrorAndQuantizes)
{
    constexpr uint32_t kDim = 32;
    constexpr double kMaxZError = 0.5;
    std::vector<float> pixels(static_cast<size_t>(kDim) * kDim);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = -30.0f + 0.1f * static_cast<float>(i);
    }

    MemoryTiff mem;
    ErrorCapture capture;
    const std::vector<float> out = stripRoundTrip(
        mem, capture, pixels, kDim, kDim, SAMPLEFORMAT_IEEEFP, kMaxZError);
    ASSERT_EQ(out.size(), pixels.size());

    size_t changed = 0;
    for (size_t i = 0; i < pixels.size(); i++)
    {
        EXPECT_LE(std::fabs(static_cast<double>(out[i]) -
                            static_cast<double>(pixels[i])),
                  kMaxZError + 1e-6)
            << i;
        if (std::bit_cast<uint32_t>(out[i]) !=
            std::bit_cast<uint32_t>(pixels[i]))
        {
            changed++;
        }
    }
    /* Values spaced 0.1 apart cannot all survive quantization to a grid
     * coarse enough for a 0.5 error bound, so the round trip is lossy. */
    EXPECT_GT(changed, 0u);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

TEST_F(Lerc, IntegerMaxZErrorStaysWithinBound)
{
    constexpr uint32_t kDim = 16;
    const std::vector<uint16_t> pixels =
        makePixels<uint16_t>(static_cast<size_t>(kDim) * kDim);

    {
        /* A nonzero MAXZERROR is honoured for integer data too, not
         * ignored: the bound applies as for floats.  Below 0.5 it
         * forces exactness, since the decoded samples are integers. */
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<uint16_t> out = stripRoundTrip(
            mem, capture, pixels, kDim, kDim, SAMPLEFORMAT_UINT, 0.4);
        ASSERT_EQ(out.size(), pixels.size());
        EXPECT_EQ(std::memcmp(out.data(), pixels.data(),
                              pixels.size() * sizeof(uint16_t)),
                  0);
        EXPECT_TRUE(capture.errors().empty());
    }

    {
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<uint16_t> out = stripRoundTrip(
            mem, capture, pixels, kDim, kDim, SAMPLEFORMAT_UINT, 8.0);
        ASSERT_EQ(out.size(), pixels.size());
        for (size_t i = 0; i < pixels.size(); i++)
        {
            EXPECT_LE(std::fabs(static_cast<double>(out[i]) -
                                static_cast<double>(pixels[i])),
                      8.0)
                << i;
        }
        EXPECT_TRUE(capture.errors().empty());
    }
}

TEST_F(Lerc, PseudoTagDefaultsSetGetAndValidation)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, 8, 8, 8, 8, SAMPLEFORMAT_UINT);

    /* Defaults. */
    int version = -1;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_VERSION, &version), 1);
    EXPECT_EQ(version, LERC_VERSION_2_4);
    int addComp = -1;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_ADD_COMPRESSION, &addComp), 1);
    EXPECT_EQ(addComp, LERC_ADD_COMPRESSION_NONE);
    double maxZError = -1.0;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_MAXZERROR, &maxZError), 1);
    EXPECT_DOUBLE_EQ(maxZError, 0.0);
    int zipQuality = 0;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZIPQUALITY, &zipQuality), 1);
    EXPECT_EQ(zipQuality, -1); /* Z_DEFAULT_COMPRESSION */

    /* Set/get. */
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_MAXZERROR, 0.25), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_MAXZERROR, &maxZError), 1);
    EXPECT_DOUBLE_EQ(maxZError, 0.25);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_VERSION, LERC_VERSION_2_4), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ZIPQUALITY, 9), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZIPQUALITY, &zipQuality), 1);
    EXPECT_EQ(zipQuality, 9);

    /* The LercParameters directory tag carries version and additional
     * compression together, and updates both pseudo-tags. */
    int params[2] = {LERC_VERSION_2_4, LERC_ADD_COMPRESSION_DEFLATE};
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_ADD_COMPRESSION, &addComp), 1);
    EXPECT_EQ(addComp, LERC_ADD_COMPRESSION_DEFLATE);

    /* Invalid values are rejected and leave the previous value. */
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_VERSION, 999), 0);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors().back(), "LERCVSetField",
                       {"Invalid value for LercVersion"}));
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_VERSION, &version), 1);
    EXPECT_EQ(version, LERC_VERSION_2_4);

    EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_ADD_COMPRESSION, 3), 0);
    EXPECT_TRUE(isDiag(capture.errors().back(), "LERCVSetField",
                       {"Invalid value for LercAdditionalCompression"}));
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_ADD_COMPRESSION, &addComp), 1);
    EXPECT_EQ(addComp, LERC_ADD_COMPRESSION_DEFLATE);

    int shortParams[1] = {LERC_VERSION_2_4};
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 1, shortParams), 0);
    EXPECT_TRUE(isDiag(capture.errors().back(), "LERCVSetField",
                       {"Invalid count for LercParameters"}));

    EXPECT_EQ(TIFFSetField(w, TIFFTAG_ZIPQUALITY, 13), 0);
    EXPECT_TRUE(isDiag(capture.errors().back(), "LERCVSetField",
                       {"Invalid ZipQuality value"}));
    /* The rejected ZipQuality is not stored, so the previous level stays
     * in effect (#1023). */
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZIPQUALITY, &zipQuality), 1);
    EXPECT_EQ(zipQuality, 9);

    if (TIFFIsCODECConfigured(COMPRESSION_ZSTD))
    {
        int level = 0;
        ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZSTD_LEVEL, &level), 1);
        EXPECT_EQ(level, 9); /* the codec's default */
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_ZSTD_LEVEL, 5), 1);
        ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZSTD_LEVEL, &level), 1);
        EXPECT_EQ(level, 5);
        /* An out-of-range zstd level is stored with a warning, as in the
         * ZSTD codec; libzstd clamps the level when compressing. */
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_ZSTD_LEVEL, 1000), 1);
        ASSERT_FALSE(capture.warnings().empty());
        EXPECT_TRUE(
            isDiag(capture.warnings().back(), "LERCVSetField", {"ZSTD_LEVEL"}));
        ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZSTD_LEVEL, &level), 1);
        EXPECT_EQ(level, 1000);
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_ZSTD_LEVEL, 9), 1);
    }

    /* The handle is still usable for writing after the rejections. */
    std::vector<uint8_t> pixels = makePixels<uint8_t>(64);
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), 64), 64);
    TIFFClose(w);
}

/*
 * #1218: a NaN LercMaximumError used to be accepted and made the encoder
 * write every sample as the first value; a negative one made every write
 * fail with only "lerc_encode() failed".  Infinity behaves like NaN.  All
 * three are rejected, and the previous value stays in effect.
 */
TEST_F(Lerc, InvalidMaxZErrorIsRejected)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, 4, 1, 1, 32, SAMPLEFORMAT_IEEEFP);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_MAXZERROR, 0.25), 1);

    const double invalid[] = {std::numeric_limits<double>::quiet_NaN(), -1.0,
                              std::numeric_limits<double>::infinity(),
                              -std::numeric_limits<double>::infinity()};
    for (const double v : invalid)
    {
        SCOPED_TRACE(v);
        const size_t before = capture.errors().size();
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_MAXZERROR, v), 0);
        ASSERT_EQ(capture.errors().size(), before + 1);
        EXPECT_TRUE(isDiag(capture.errors().back(), "LERCVSetField",
                           {"Invalid value for LercMaximumError"}));
        double got = -1.0;
        ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_MAXZERROR, &got), 1);
        EXPECT_DOUBLE_EQ(got, 0.25);
    }

    for (const double v : {0.0, 1e300})
    {
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_MAXZERROR, v), 1);
        double got = -1.0;
        ASSERT_EQ(TIFFGetField(w, TIFFTAG_LERC_MAXZERROR, &got), 1);
        EXPECT_DOUBLE_EQ(got, v);
    }
    TIFFClose(w);
}

/*
 * #1218: LercParameters set through the API used to be stored without
 * the checks of the LercVersion and LercAdditionalCompression
 * pseudo-tags, and the write then failed with only "lerc_encode()
 * failed".  The setter cannot tell a value read from a file from one
 * set by the caller, so it warns and keeps the value, and the write
 * fails when encoding is set up, naming the value.
 */
TEST_F(Lerc, UnsupportedLercParametersFailAtEncodeSetup)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, 4, 1, 1, 8, SAMPLEFORMAT_UINT);

    int params[2] = {99, 7};
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
    ASSERT_EQ(capture.warnings().size(), 2u);
    EXPECT_TRUE(isDiag(capture.warnings()[0], "LERCVSetField",
                       {"LercParameters", "version", "99"}));
    EXPECT_TRUE(isDiag(capture.warnings()[1], "LERCVSetField",
                       {"LercParameters", "additional compression", "7"}));

    uint8_t pixels[4] = {1, 2, 3, 4};
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, pixels, 4),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "LERCSetupEncode",
                       {"LercParameters", "version 99"}));
    TIFFClose(w);
}

TEST_F(Lerc, UnsupportedLercParametersInFileAreReadable)
{
    constexpr uint32_t kWidth = 4;
    MemoryTiff enc;
    const std::vector<uint8_t> pixels = makePixels<uint8_t>(kWidth);
    const std::vector<uint8_t> strip = encodeLercStrip(enc, pixels, kWidth, 1);
    ASSERT_FALSE(strip.empty());

    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(strip.data(), strip.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {kWidth}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                      {static_cast<uint32_t>(strip.size())}),
        raw.entryLong(TIFFTAG_LERC_PARAMETERS, {99, 0}),
    });
    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    EXPECT_TRUE(std::any_of(
        capture.warnings().begin(), capture.warnings().end(),
        [](const std::string &e)
        {
            return static_cast<bool>(isDiag(
                e, "LERCVSetField", {"LercParameters", "version", "99"}));
        }));
    uint32_t count = 0;
    uint32_t *stored = nullptr;
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_LERC_PARAMETERS, &count, &stored), 1);
    ASSERT_EQ(count, 2u);
    EXPECT_EQ(stored[0], 99u);
    EXPECT_EQ(stored[1], 0u);

    std::vector<uint8_t> out(kWidth);
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), kWidth),
              static_cast<tmsize_t>(kWidth));
    EXPECT_EQ(out, pixels);
    EXPECT_TRUE(capture.errors().empty());
    TIFFClose(r);
}

/*
 * LercParameters versions 2, 3, 5 and 6 (Lerc2 v2.2 to v2.6) could be
 * written before LercParameters was validated, and still can, where the
 * liblerc in use writes them.  Versions 2 and 3 store one sample per
 * pixel, so they are refused at setup for a contiguous image of several:
 * lerc_encode() used to fail on such striles.
 */
TEST_F(Lerc, LercParametersKeepEarlierWritableVersions)
{
    for (const int version : {2, 3, 5, 6})
    {
        SCOPED_TRACE(version);
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<uint8_t> pixels = makePixels<uint8_t>(4);
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setFields(w, 4, 1, 1, 8, SAMPLEFORMAT_UINT);
        int params[2] = {version, LERC_ADD_COMPRESSION_NONE};
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
        std::vector<uint8_t> src = pixels;
        const tmsize_t written = TIFFWriteEncodedStrip(w, 0, src.data(), 4);
        TIFFClose(w);
        if (written < 0)
        {
            /* Only a liblerc too old to write the version may refuse it. */
            ASSERT_FALSE(capture.errors().empty());
            EXPECT_TRUE(isDiag(capture.errors()[0], "LERCSetupEncode",
                               {"not supported by this liblerc"}));
            continue;
        }
        ASSERT_EQ(written, 4);
        EXPECT_TRUE(capture.warnings().empty());
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        std::vector<uint8_t> out(4);
        EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 4), 4);
        TIFFClose(r);
        EXPECT_EQ(out, pixels);
        EXPECT_TRUE(capture.errors().empty());
    }

    for (const int version : {2, 3})
    {
        SCOPED_TRACE(version);
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setFields(w, 4, 4, 4, 8, SAMPLEFORMAT_UINT, 3);
        int params[2] = {version, LERC_ADD_COMPRESSION_NONE};
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
        std::vector<uint8_t> px = makePixels<uint8_t>(48);
        EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, px.data(), 48),
                  static_cast<tmsize_t>(-1));
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LERCSetupEncode",
                           {"version " + std::to_string(version)}));
        TIFFClose(w);
    }
}

/*
 * Versions 2 and 3 store one value per pixel, which a contiguous image of
 * two samples can still have: grey and binary alpha stored with the alpha
 * as the mask, or floating-point data with NaN in some samples of a pixel,
 * stored as one band per sample (liblerc 3.0 or later).  Grey and alpha
 * whose grey is not 0 under alpha 0 cannot use the mask; with liblerc 3.0
 * or later they are stored as one band per sample too, so their samples
 * are kept.  Such striles are written; one that needs two values per pixel
 * fails, naming the version.
 */
TEST_F(Lerc, OldVersionsWriteOneValuePerPixelBlobs)
{
    for (const int version : {2, 3})
    {
        SCOPED_TRACE(version);
        int params[2] = {version, LERC_ADD_COMPRESSION_NONE};
        {
            /* Grey and binary alpha, 0 under alpha 0. */
            const std::vector<uint8_t> pixels = {0, 0, 2, 255, 0, 0, 4, 255};
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open("w", capture.options());
            ASSERT_NE(w, nullptr);
            setFields(w, 4, 1, 1, 8, SAMPLEFORMAT_UINT, 2);
            uint16_t extra[] = {EXTRASAMPLE_UNASSALPHA};
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 1, extra), 1);
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
            std::vector<uint8_t> src = pixels;
            const tmsize_t written = TIFFWriteEncodedStrip(w, 0, src.data(), 8);
            TIFFClose(w);
            if (written < 0 && !capture.errors().empty() &&
                isDiag(capture.errors()[0], "LERCSetupEncode",
                       {"not supported by this liblerc"}))
            {
                continue;
            }
            ASSERT_EQ(written, 8);
            TIFF *r = mem.open("r", capture.options());
            ASSERT_NE(r, nullptr);
            std::vector<uint8_t> out(8);
            EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 8), 8);
            TIFFClose(r);
            EXPECT_EQ(out, pixels);
            EXPECT_TRUE(capture.errors().empty());
        }
        {
            /* Grey and binary alpha, not 0 under alpha 0. */
            const std::vector<uint8_t> pixels = {9, 255, 17, 0, 2, 255, 0, 0};
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open("w", capture.options());
            ASSERT_NE(w, nullptr);
            setFields(w, 4, 1, 1, 8, SAMPLEFORMAT_UINT, 2);
            uint16_t extra[] = {EXTRASAMPLE_UNASSALPHA};
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 1, extra), 1);
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
            std::vector<uint8_t> src = pixels;
            const tmsize_t written = TIFFWriteEncodedStrip(w, 0, src.data(), 8);
            TIFFClose(w);
            if constexpr (LERC_AT_LEAST_VERSION(3, 0, 0))
            {
                ASSERT_EQ(written, 8);
                TIFF *r = mem.open("r", capture.options());
                ASSERT_NE(r, nullptr);
                std::vector<uint8_t> out(8);
                EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 8), 8);
                TIFFClose(r);
                EXPECT_EQ(out, pixels);
                EXPECT_TRUE(capture.errors().empty());
            }
            else
            {
                /* There is no band per sample without liblerc 3.0. */
                EXPECT_EQ(written, static_cast<tmsize_t>(-1));
                ASSERT_FALSE(capture.errors().empty());
                EXPECT_TRUE(isDiag(capture.errors()[0], "LERCPostEncode",
                                   {"version " + std::to_string(version),
                                    "one value per pixel"}))
                    << capture.errors()[0];
            }
        }
        {
            /* Float64 with NaN in one sample of one pixel. */
            const std::vector<double> pixels = {
                std::numeric_limits<double>::quiet_NaN(), 1, 2, 3, 4, 5, 6, 7};
            MemoryTiff mem;
            ErrorCapture capture;
            std::vector<double> out;
            TIFF *w = mem.open("w", capture.options());
            ASSERT_NE(w, nullptr);
            setFields(w, 4, 1, 1, 64, SAMPLEFORMAT_IEEEFP, 2);
            uint16_t extra[] = {EXTRASAMPLE_UNSPECIFIED};
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 1, extra), 1);
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
            std::vector<double> src = pixels;
            const tmsize_t written =
                TIFFWriteEncodedStrip(w, 0, src.data(), 64);
            TIFFClose(w);
            /* Without liblerc 3.0 there is no band per sample, so the
             * floating-point image is refused when encoding is set up. */
            const bool needsLiblerc3 =
                written < 0 && !capture.errors().empty() &&
                isDiag(capture.errors()[0], "LERCSetupEncode",
                       {"version " + std::to_string(version),
                        "one value per pixel"});
            if (!needsLiblerc3)
            {
                ASSERT_EQ(written, 64);
                TIFF *r = mem.open("r", capture.options());
                ASSERT_NE(r, nullptr);
                out.assign(8, 0.0);
                EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 64), 64);
                TIFFClose(r);
                EXPECT_TRUE(std::isnan(out[0]));
                for (size_t i = 1; i < 8; i++)
                {
                    EXPECT_EQ(std::bit_cast<uint64_t>(out[i]),
                              std::bit_cast<uint64_t>(pixels[i]))
                        << i;
                }
                EXPECT_TRUE(capture.errors().empty());
            }
        }
        {
            /* Float64 without NaN: two values per pixel. */
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open("w", capture.options());
            ASSERT_NE(w, nullptr);
            setFields(w, 4, 1, 1, 64, SAMPLEFORMAT_IEEEFP, 2);
            uint16_t extra[] = {EXTRASAMPLE_UNSPECIFIED};
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 1, extra), 1);
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 1);
            std::vector<double> src = {0, 1, 2, 3, 4, 5, 6, 7};
            EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, src.data(), 64),
                      static_cast<tmsize_t>(-1));
            TIFFClose(w);
            /* Refused for this strile, or, without liblerc 3.0, when
             * encoding is set up. */
            ASSERT_FALSE(capture.errors().empty());
            const std::string &e = capture.errors()[0];
            EXPECT_TRUE(isDiag(e, "LERCPostEncode",
                               {"version " + std::to_string(version),
                                "one value per pixel"}) ||
                        isDiag(e, "LERCSetupEncode",
                               {"version " + std::to_string(version),
                                "one value per pixel"}))
                << e;
        }
    }
}

/*
 * LercParameters are checked once per directory, when encoding is set up.
 * That is enough because they cannot change once writing has started.
 */
TEST_F(Lerc, LercParametersCannotChangeWhileWriting)
{
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, 4, 2, 1, 8, SAMPLEFORMAT_UINT);
    std::vector<uint8_t> px = makePixels<uint8_t>(8);
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, px.data(), 4), 4);
    int params[2] = {99, LERC_ADD_COMPRESSION_NONE};
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_PARAMETERS, 2, params), 0);
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_VERSION, 99), 0);
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 1, px.data() + 4, 4), 4);
    TIFFClose(w);
}

TEST_F(Lerc, RejectedZipQualityDoesNotBreakDeflateWrites)
{
    /* Regression test for #1023: a ZipQuality rejected by TIFFSetField()
     * used to be stored anyway, after which every DEFLATE-compressed
     * write failed with "Cannot allocate compressor" (libdeflate) or used
     * the rejected level (zlib). */
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, 8, 8, 8, 8, SAMPLEFORMAT_UINT);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_ADD_COMPRESSION,
                           LERC_ADD_COMPRESSION_DEFLATE),
              1);

    EXPECT_EQ(TIFFSetField(w, TIFFTAG_ZIPQUALITY, 9999), 0);
    ASSERT_EQ(capture.errors().size(), 1u);
    int zipQuality = 0;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_ZIPQUALITY, &zipQuality), 1);
    EXPECT_EQ(zipQuality, -1); /* the default is kept */

    std::vector<uint8_t> pixels = makePixels<uint8_t>(64);
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), 64), 64);
    EXPECT_EQ(capture.errors().size(), 1u);
    ASSERT_TRUE(TIFFWriteDirectory(w));
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<uint8_t> out(64);
    ASSERT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 64), 64);
    EXPECT_EQ(out, pixels);
    TIFFClose(r);
}

TEST_F(Lerc, AdditionalCompressionRoundTripsAndPersists)
{
    struct Case
    {
        const char *name;
        int value;
        bool available;
    };
    const Case cases[] = {
        {"deflate", LERC_ADD_COMPRESSION_DEFLATE, true},
        {"zstd", LERC_ADD_COMPRESSION_ZSTD,
         TIFFIsCODECConfigured(COMPRESSION_ZSTD) != 0},
    };

    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.name);
        if (!c.available)
        {
            continue;
        }

        MemoryTiff mem;
        ErrorCapture capture;
        constexpr uint32_t kDim = 16;
        const std::vector<uint16_t> pixels =
            makePixels<uint16_t>(static_cast<size_t>(kDim) * kDim);
        const std::vector<uint16_t> out = stripRoundTrip(
            mem, capture, pixels, kDim, kDim, SAMPLEFORMAT_UINT, 0.0, c.value);
        ASSERT_EQ(out.size(), pixels.size());
        EXPECT_EQ(std::memcmp(out.data(), pixels.data(),
                              pixels.size() * sizeof(uint16_t)),
                  0);

        /* The choice persists in the file through the LercParameters
         * directory tag and is visible on a plain reading handle. */
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        int addComp = -1;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_LERC_ADD_COMPRESSION, &addComp), 1);
        EXPECT_EQ(addComp, c.value);
        int version = -1;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_LERC_VERSION, &version), 1);
        EXPECT_EQ(version, LERC_VERSION_2_4);
        TIFFClose(r);

        EXPECT_TRUE(capture.errors().empty());
        EXPECT_TRUE(capture.warnings().empty());
    }
}

namespace
{

struct Format
{
    const char *name;
    const char *mode;
};

void PrintTo(const Format &format, std::ostream *os) { *os << format.name; }

class LercFormat : public ::testing::TestWithParam<Format>
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_LERC))
        {
            GTEST_SKIP() << "LERC codec not configured";
        }
    }
};

} // namespace

INSTANTIATE_TEST_SUITE_P(Formats, LercFormat,
                         ::testing::Values(Format{"ClassicLE", "wl"},
                                           Format{"ClassicBE", "wb"},
                                           Format{"BigTiffLE", "w8l"},
                                           Format{"BigTiffBE", "w8b"}),
                         [](const ::testing::TestParamInfo<Format> &info)
                         { return std::string(info.param.name); });

TEST_P(LercFormat, MultiStripSixteenBitRoundTrip)
{
    constexpr uint32_t kWidth = 7;
    constexpr uint32_t kLength = 5; /* 3 strips of 2, 2 and 1 rows */
    constexpr uint32_t kRowsPerStrip = 2;

    std::vector<uint16_t> pixels(static_cast<size_t>(kWidth) * kLength);
    for (uint32_t y = 0; y < kLength; y++)
    {
        for (uint32_t x = 0; x < kWidth; x++)
        {
            pixels[y * kWidth + x] = static_cast<uint16_t>(y * 4096 + x * 17);
        }
    }

    MemoryTiff mem;
    TIFF *w = mem.open(GetParam().mode);
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, kLength, kRowsPerStrip, 16, SAMPLEFORMAT_UINT);
    for (uint32_t y = 0; y < kLength; y++)
    {
        /* Copy each row: scanline writes may swab the given buffer. */
        std::vector<uint16_t> row(&pixels[static_cast<size_t>(y) * kWidth],
                                  &pixels[static_cast<size_t>(y) * kWidth] +
                                      kWidth);
        ASSERT_EQ(TIFFWriteScanline(w, row.data(), y, 0), 1) << y;
    }
    TIFFClose(w);

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(TIFFNumberOfStrips(r), 3u);
    for (uint32_t y = 0; y < kLength; y++)
    {
        std::vector<uint16_t> row(kWidth);
        ASSERT_EQ(TIFFReadScanline(r, row.data(), y, 0), 1) << y;
        EXPECT_EQ(std::memcmp(row.data(),
                              &pixels[static_cast<size_t>(y) * kWidth],
                              static_cast<size_t>(kWidth) * 2),
                  0)
            << y;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
}

TEST_F(Lerc, TiledBigEndianInt32RoundTripWithPartialEdgeTile)
{
    constexpr uint32_t kWidth = 20; /* two 16x16 tiles, second 4 wide */
    constexpr uint32_t kLength = 12;
    constexpr uint32_t kTileDim = 16;

    MemoryTiff mem;
    TIFF *w = mem.open("wb");
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, kLength), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_BITSPERSAMPLE, 32), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_LERC), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILEWIDTH, kTileDim), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILELENGTH, kTileDim), 1);

    const tmsize_t tileSize = TIFFTileSize(w);
    ASSERT_EQ(tileSize, static_cast<tmsize_t>(kTileDim * kTileDim * 4));
    const std::vector<int32_t> tile0 =
        makePixels<int32_t>(static_cast<size_t>(kTileDim) * kTileDim);
    std::vector<int32_t> tile1(static_cast<size_t>(kTileDim) * kTileDim);
    for (size_t i = 0; i < tile1.size(); i++)
    {
        tile1[i] = static_cast<int32_t>(i * 9973) - 70000;
    }
    /* Write copies: TIFFWriteTile swabs the supplied buffer in place when
     * the file byte order differs from the host. */
    std::vector<int32_t> scratch = tile0;
    ASSERT_EQ(TIFFWriteTile(w, scratch.data(), 0, 0, 0, 0), tileSize);
    scratch = tile1;
    ASSERT_EQ(TIFFWriteTile(w, scratch.data(), kTileDim, 0, 0, 0), tileSize);
    TIFFClose(w);

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(TIFFNumberOfTiles(r), 2u);
    std::vector<int32_t> out(static_cast<size_t>(kTileDim) * kTileDim);
    ASSERT_EQ(TIFFReadTile(r, out.data(), 0, 0, 0, 0), tileSize);
    EXPECT_EQ(
        std::memcmp(out.data(), tile0.data(), static_cast<size_t>(tileSize)),
        0);
    ASSERT_EQ(TIFFReadTile(r, out.data(), kTileDim, 0, 0, 0), tileSize);
    EXPECT_EQ(
        std::memcmp(out.data(), tile1.data(), static_cast<size_t>(tileSize)),
        0);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
}

TEST_F(Lerc, ContigRgbRoundTripsLosslessly)
{
    constexpr uint32_t kWidth = 10;
    constexpr uint32_t kLength = 6;
    constexpr uint16_t kSamples = 3;

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, kLength, kLength, 8, SAMPLEFORMAT_UINT, kSamples);
    std::vector<uint8_t> pixels =
        makePixels<uint8_t>(static_cast<size_t>(kWidth) * kLength * kSamples);
    const tmsize_t nbytes = static_cast<tmsize_t>(pixels.size());
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), nbytes), nbytes);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<uint8_t> out(pixels.size());
    ASSERT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), nbytes), nbytes);
    EXPECT_EQ(out, pixels);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
}

TEST_F(Lerc, SeparatePlanarRoundTripsLosslessly)
{
    constexpr uint32_t kWidth = 6;
    constexpr uint32_t kLength = 4;
    constexpr uint16_t kSamples = 3;
    constexpr size_t kPlanePixels = static_cast<size_t>(kWidth) * kLength;

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, kLength, kLength, 16, SAMPLEFORMAT_UINT, kSamples,
              PLANARCONFIG_SEPARATE);
    /* One strip per plane: each is an independent single-band segment. */
    EXPECT_EQ(TIFFNumberOfStrips(w), 3u);

    std::vector<uint16_t> pixels =
        makePixels<uint16_t>(kPlanePixels * kSamples);
    const tmsize_t planeBytes = static_cast<tmsize_t>(kPlanePixels) * 2;
    for (uint16_t s = 0; s < kSamples; s++)
    {
        ASSERT_EQ(
            TIFFWriteEncodedStrip(w, s, &pixels[s * kPlanePixels], planeBytes),
            planeBytes)
            << s;
    }
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    for (uint16_t s = 0; s < kSamples; s++)
    {
        std::vector<uint16_t> plane(kPlanePixels);
        ASSERT_EQ(TIFFReadEncodedStrip(r, s, plane.data(), planeBytes),
                  planeBytes)
            << s;
        EXPECT_EQ(std::memcmp(plane.data(), &pixels[s * kPlanePixels],
                              static_cast<size_t>(planeBytes)),
                  0)
            << s;
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
    TIFFClose(r);
}

TEST_F(Lerc, GarbageStripFailsAtPreDecode)
{
    std::vector<uint8_t> garbage(32);
    for (size_t i = 0; i < garbage.size(); i++)
    {
        garbage[i] = static_cast<uint8_t>(0x21 * (i + 3));
    }

    MemoryTiff mem;
    buildLercFile(mem, garbage, 4, 4, 4);
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(16, 0xAA);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), 16), -1);
    /* The failed read zero-fills the destination, so no stale bytes
     * leak through. */
    for (uint8_t byte : out)
    {
        EXPECT_EQ(byte, 0);
    }
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "LERCPreDecode",
                       {"lerc_getBlobInfo() failed"}));
    TIFFClose(tif);
}

TEST_F(Lerc, TruncatedOrPaddedStripFailsAtPreDecode)
{
    MemoryTiff src;
    const std::vector<uint8_t> blob =
        encodeLercStrip(src, makePixels<uint8_t>(64), 8, 8);
    ASSERT_GT(blob.size(), 8u);

    {
        /* Truncation is caught inside liblerc's own blob validation. */
        SCOPED_TRACE("truncated");
        std::vector<uint8_t> truncated = blob;
        truncated.resize(truncated.size() - 4);
        MemoryTiff mem;
        buildLercFile(mem, truncated, 8, 8, 8);
        ErrorCapture capture;
        TIFF *tif = mem.open("r", capture.options());
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> out(64, 0xAA);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), 64), -1);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LERCPreDecode",
                           {"lerc_getBlobInfo() failed"}));
        TIFFClose(tif);
    }

    {
        /* Trailing padding parses, but the size recorded in the blob
         * header no longer matches the strip's byte count. */
        SCOPED_TRACE("padded");
        std::vector<uint8_t> padded = blob;
        padded.insert(padded.end(), 8, 0x00);
        MemoryTiff mem;
        buildLercFile(mem, padded, 8, 8, 8);
        ErrorCapture capture;
        TIFF *tif = mem.open("r", capture.options());
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> out(64, 0xAA);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), 64), -1);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LERCPreDecode",
                           {"Unexpected blobSize"}));
        TIFFClose(tif);
    }
}

TEST_F(Lerc, BlobDimensionMismatchIsRejected)
{
    /* A valid 4x4 blob transplanted into a file declaring 8x8: the
     * decoder cross-checks the blob header against the directory and
     * refuses, rather than trusting either side. */
    MemoryTiff src;
    const std::vector<uint8_t> blob =
        encodeLercStrip(src, makePixels<uint8_t>(16), 4, 4);
    ASSERT_FALSE(blob.empty());

    MemoryTiff mem;
    buildLercFile(mem, blob, 8, 8, 8);
    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(64, 0xAA);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), 64), -1);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "LERCPreDecode", {"Unexpected nCols"}));
    TIFFClose(tif);
}

namespace
{

/*
 * LERC blobs of a 3x2 image with three samples per pixel, encoded as
 * nDim 1, nBands 3 and no mask, so the bands follow one another.
 * libtiff's encoder writes this layout only with one mask per band; a
 * blob without masks comes from another writer.  Generated with liblerc
 * 4.0 as Lerc2 v4 (readable by liblerc 2.4 and later):
 *   lerc_encodeForVersion(bands, 4, dataType, 1, 3, 2, 3, 0, NULL, 0.0, ...)
 * with dataType 6 (float) or 7 (double) and
 * bands[b * 6 + p] = p * 10 + b + 0.5.
 */
const uint8_t kFloatBandsNoMaskBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x6F, 0x7E,
    0x71, 0xF5, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x67, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x40, 0x49, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x3F, 0x00, 0x00, 0x4A, 0x42, 0x01, 0x00, 0x00, 0x00, 0x3F, 0x00,
    0x00, 0x28, 0x41, 0x00, 0x00, 0xA4, 0x41, 0x00, 0x00, 0xF4, 0x41, 0x00,
    0x00, 0x22, 0x42, 0x00, 0x00, 0x4A, 0x42, 0x4C, 0x65, 0x72, 0x63, 0x32,
    0x20, 0x04, 0x00, 0x00, 0x00, 0xD8, 0x5B, 0x28, 0x82, 0x02, 0x00, 0x00,
    0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00,
    0x00, 0x08, 0x00, 0x00, 0x00, 0x67, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xF8, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x49,
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0x4E,
    0x42, 0x01, 0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0x38, 0x41, 0x00, 0x00,
    0xAC, 0x41, 0x00, 0x00, 0xFC, 0x41, 0x00, 0x00, 0x26, 0x42, 0x00, 0x00,
    0x4E, 0x42, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00,
    0xDE, 0xCC, 0x4B, 0xE7, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0x67, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x4A, 0x40, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x20, 0x40, 0x00, 0x00, 0x52, 0x42, 0x01, 0x00, 0x00, 0x20,
    0x40, 0x00, 0x00, 0x48, 0x41, 0x00, 0x00, 0xB4, 0x41, 0x00, 0x00, 0x02,
    0x42, 0x00, 0x00, 0x2A, 0x42, 0x00, 0x00, 0x52, 0x42,
};

const uint8_t kDoubleBandsNoMaskBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x87, 0xF7,
    0x90, 0x52, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x87, 0x00,
    0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x40, 0x49, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40,
    0x49, 0x40, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x25, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x80, 0x34, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3E, 0x40, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x40, 0x44, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x40, 0x49, 0x40, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00,
    0x00, 0xA5, 0x28, 0xE7, 0x04, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00,
    0x00, 0x87, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8,
    0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x49, 0x40, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0x3F, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xC0, 0x49, 0x40, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xF8, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x27, 0x40, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x80, 0x35, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80,
    0x3F, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x44, 0x40, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xC0, 0x49, 0x40, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20,
    0x04, 0x00, 0x00, 0x00, 0xB6, 0x01, 0x2F, 0xEB, 0x02, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x87, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x04, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x4A, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x4A, 0x40, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x29,
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x36, 0x40, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x40, 0x40, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x45,
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x4A, 0x40,
};

/*
 * Read back a one-strip, three-sample contiguous IEEE FP image whose strip
 * is `blob`, and check the samples come back in pixel order.
 */
template <typename T>
void expectBandsBlobInterleaved(const uint8_t *blob, size_t blobSize)
{
    constexpr uint32_t kWidth = 3;
    constexpr uint32_t kLength = 2;
    constexpr uint16_t kSamples = 3;
    constexpr uint16_t kBits = static_cast<uint16_t>(sizeof(T) * 8);

    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(blob, blobSize);
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {kWidth}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {kLength}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {kBits, kBits, kBits}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_RGB}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {kSamples}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {kLength}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                      {static_cast<uint32_t>(blobSize)}),
        raw.entryShort(TIFFTAG_PLANARCONFIG, {PLANARCONFIG_CONTIG}),
        raw.entryShort(
            TIFFTAG_SAMPLEFORMAT,
            {SAMPLEFORMAT_IEEEFP, SAMPLEFORMAT_IEEEFP, SAMPLEFORMAT_IEEEFP}),
    });
    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<T> out(static_cast<size_t>(kWidth) * kLength * kSamples,
                       static_cast<T>(-1));
    const tmsize_t nbytes =
        static_cast<tmsize_t>(out.size()) * static_cast<tmsize_t>(sizeof(T));
    const tmsize_t got = TIFFReadEncodedStrip(r, 0, out.data(), nbytes);
    TIFFClose(r);
    /* Built with liblerc older than 3.0, libtiff accepts only the
     * pixel-interleaved layout and rejects the blob's dimensions. */
    const std::vector<std::string> &errors = capture.errors();
    if (got < 0 && std::any_of(
                       errors.begin(), errors.end(),
                       [](const std::string &e)
                       {
                           return static_cast<bool>(
                               isDiag(e, "LERCPreDecode",
                                      {"Unexpected nDim: 1", "Expected: 3"}));
                       }))
    {
        GTEST_SKIP() << "libtiff built with liblerc older than 3.0";
    }
    ASSERT_EQ(got, nbytes);
    for (size_t p = 0; p < static_cast<size_t>(kWidth) * kLength; p++)
    {
        for (size_t b = 0; b < kSamples; b++)
        {
            EXPECT_EQ(out[p * kSamples + b],
                      static_cast<T>(p * 10 + b) + static_cast<T>(0.5))
                << "pixel " << p << " sample " << b;
        }
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

} // namespace

TEST_F(Lerc, FloatBandsBlobWithoutMasksIsInterleaved)
{
    expectBandsBlobInterleaved<float>(kFloatBandsNoMaskBlob,
                                      sizeof(kFloatBandsNoMaskBlob));
}

TEST_F(Lerc, DoubleBandsBlobWithoutMasksIsInterleaved)
{
    expectBandsBlobInterleaved<double>(kDoubleBandsNoMaskBlob,
                                       sizeof(kDoubleBandsNoMaskBlob));
}

TEST_F(Lerc, ZeroByteCountStripFailsCleanly)
{
    /* Two strips so that the single-strip byte-count estimation
     * heuristic does not rewrite the zero count at directory read. */
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint64_t data0 = raw.addData(junk, sizeof(junk));
    const uint64_t data1 = raw.addData(junk, sizeof(junk));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {4}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {2}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data0),
                                             static_cast<uint32_t>(data1)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {0, 8}),
    });
    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(8, 0xAA);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, out.data(), 8), -1);
    for (uint8_t byte : out)
    {
        EXPECT_EQ(byte, 0); /* the failed read zero-fills the output */
    }
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "TIFFFillStrip",
                       {"Invalid strip byte count"}));
    TIFFClose(tif);
}

TEST_F(Lerc, OversizeTileIsRejectedBeforeAllocation)
{
    /* A 65536x65536 tile needs a 4 GiB uncompressed buffer, which does
     * not fit the codec's unsigned int size accounting.  SetupBuffers()
     * computes the size at 64 bits and refuses anything over UINT_MAX
     * before allocating.  The other 32-bit size products in tif_lerc.c
     * (the pixel count, the mask size and the per-band buffer sizes) are
     * either bounded by this check or need a segment of more than 4G
     * pixels, so they cannot be exercised safely through the public API
     * with modest allocations. */
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t stub[16] = {0};
    const uint64_t data = raw.addData(stub, sizeof(stub));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {65536}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {65536}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_TILEWIDTH, {65536}),
        raw.entryLong(TIFFTAG_TILELENGTH, {65536}),
        raw.entryLong(TIFFTAG_TILEOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_TILEBYTECOUNTS, {16}),
    });
    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture capture;
    TIFF *tif = mem.open("r", capture.options());
    ASSERT_NE(tif, nullptr);
    uint8_t out[16];
    std::memset(out, 0xAA, sizeof(out));
    EXPECT_EQ(TIFFReadEncodedTile(tif, 0, out, sizeof(out)), -1);
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(isDiag(capture.errors()[0], "LERCPreDecode",
                       {"Too large uncompressed strip/tile"}));
    TIFFClose(tif);
}

TEST_F(Lerc, IoFaultsSurfaceAsErrors)
{
    /* Write fault: the encoded blob is flushed from within
     * LERCPostEncode, so the injected failure fails the strip write. */
    {
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setFields(w, 8, 8, 8, 8, SAMPLEFORMAT_UINT);
        std::vector<uint8_t> pixels = makePixels<uint8_t>(64);

        mem.failWritesAfter(0);
        EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), 64),
                  static_cast<tmsize_t>(-1));
        EXPECT_FALSE(capture.errors().empty());
        mem.resetFaults();
        TIFFClose(w);
    }

    /* Read fault: filling the strip fails and the read reports it. */
    {
        MemoryTiff mem;
        ErrorCapture capture;
        TIFF *w = mem.open("w", capture.options());
        ASSERT_NE(w, nullptr);
        setFields(w, 8, 8, 8, 8, SAMPLEFORMAT_UINT);
        std::vector<uint8_t> pixels = makePixels<uint8_t>(64);
        ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, pixels.data(), 64), 64);
        TIFFClose(w);

        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        mem.failReadsAfter(0);
        std::vector<uint8_t> out(64, 0xAA);
        EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 64), -1);
        EXPECT_TRUE(capture.errorsContain("Read error"));
        mem.resetFaults();
        TIFFClose(r);
    }
}

/*
 * Validity masks.  The codec carries an unassociated alpha band of 8-bit
 * data that holds only 0 and 255, and the NaN samples of floating-point
 * data, as LERC
 * validity masks rather than as sample values.  These paths index the
 * codec's mask staging buffer per pixel, or per pixel and band, so they are
 * also where its size matters.
 */
namespace
{

/*
 * Image layout for the mask tests.  A strip layout when tileWidth is 0;
 * for RGB with alpha, photometric is RGB and the last sample is an
 * unassociated alpha extra sample.
 */
struct MaskLayout
{
    uint32_t width;
    uint32_t length;
    uint16_t samplesPerPixel;
    uint16_t bitsPerSample;
    uint16_t sampleFormat;
    uint16_t planarConfig;
    bool rgbAlpha;
    uint32_t rowsPerStrip;
    uint32_t tileWidth;
    uint32_t tileLength;
};

void setMaskFields(TIFF *tif, const MaskLayout &l)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, l.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, l.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, l.bitsPerSample), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, l.sampleFormat), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, l.samplesPerPixel), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, l.planarConfig), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_LERC), 1);
    if (l.rgbAlpha)
    {
        uint16_t extra[] = {EXTRASAMPLE_UNASSALPHA};
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, extra), 1);
    }
    else
    {
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
        if (l.samplesPerPixel > 1)
        {
            /* Declare the samples past the first, as the reader expects. */
            std::vector<uint16_t> extra(l.samplesPerPixel - 1u,
                                        EXTRASAMPLE_UNSPECIFIED);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXTRASAMPLES,
                                   static_cast<uint16_t>(extra.size()),
                                   extra.data()),
                      1);
        }
    }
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

/*
 * Write a contiguous image held as one row-major array of T, one strip or
 * tile at a time, and read it back the same way into a buffer of the same
 * shape.  Returns false if any call fails.  A failed write records no
 * test failure itself, so that a caller can skip instead.
 */
template <typename T>
bool maskRoundTrip(MemoryTiff &mem, ErrorCapture &capture, const MaskLayout &l,
                   const std::vector<T> &image, std::vector<T> &out)
{
    const size_t spp = l.samplesPerPixel;
    const size_t rowSamples = static_cast<size_t>(l.width) * spp;
    const bool tiled = l.tileWidth != 0;
    const uint32_t segW = tiled ? l.tileWidth : l.width;
    const uint32_t segL = tiled ? l.tileLength : l.rowsPerStrip;
    const size_t segSamples = static_cast<size_t>(segW) * segL * spp;
    const tmsize_t segBytes =
        static_cast<tmsize_t>(segSamples) * static_cast<tmsize_t>(sizeof(T));

    TIFF *w = mem.open("w", capture.options());
    EXPECT_NE(w, nullptr);
    if (w == nullptr)
    {
        return false;
    }
    setMaskFields(w, l);
    bool ok = true;
    for (uint32_t y0 = 0; ok && y0 < l.length; y0 += segL)
    {
        for (uint32_t x0 = 0; ok && x0 < l.width; x0 += segW)
        {
            /* Copy the segment out, padding past the image edge. */
            std::vector<T> seg(segSamples, T{});
            for (uint32_t y = 0; y < segL && y0 + y < l.length; y++)
            {
                for (uint32_t x = 0; x < segW && x0 + x < l.width; x++)
                {
                    for (size_t s = 0; s < spp; s++)
                    {
                        seg[(static_cast<size_t>(y) * segW + x) * spp + s] =
                            image[(y0 + y) * rowSamples + (x0 + x) * spp + s];
                    }
                }
            }
            /* A short last strip is written at its own size. */
            const uint32_t rows = std::min(segL, l.length - y0);
            const tmsize_t bytes =
                tiled ? segBytes
                      : static_cast<tmsize_t>(static_cast<size_t>(rows) *
                                              rowSamples * sizeof(T));
            const tmsize_t written =
                tiled
                    ? TIFFWriteEncodedTile(w, TIFFComputeTile(w, x0, y0, 0, 0),
                                           seg.data(), bytes)
                    : TIFFWriteEncodedStrip(w, TIFFComputeStrip(w, y0, 0),
                                            seg.data(), bytes);
            ok = written == bytes;
        }
    }
    TIFFClose(w);
    if (!ok)
    {
        return false;
    }

    TIFF *r = mem.open("r", capture.options());
    EXPECT_NE(r, nullptr);
    if (r == nullptr)
    {
        return false;
    }
    out.assign(image.size(), T{});
    for (uint32_t y0 = 0; ok && y0 < l.length; y0 += segL)
    {
        for (uint32_t x0 = 0; ok && x0 < l.width; x0 += segW)
        {
            std::vector<T> seg(segSamples, T{});
            const tmsize_t got =
                tiled ? TIFFReadEncodedTile(r, TIFFComputeTile(r, x0, y0, 0, 0),
                                            seg.data(), segBytes)
                      : TIFFReadEncodedStrip(r, TIFFComputeStrip(r, y0, 0),
                                             seg.data(), segBytes);
            /* A strip reads back at its own, possibly truncated, size. */
            const tmsize_t expected =
                tiled ? segBytes
                      : static_cast<tmsize_t>(
                            static_cast<size_t>(std::min(segL, l.length - y0)) *
                            rowSamples * sizeof(T));
            EXPECT_EQ(got, expected) << "segment at " << x0 << "," << y0;
            if (got != expected)
            {
                ok = false;
                break;
            }
            for (uint32_t y = 0; y < segL && y0 + y < l.length; y++)
            {
                for (uint32_t x = 0; x < segW && x0 + x < l.width; x++)
                {
                    for (size_t s = 0; s < spp; s++)
                    {
                        out[(y0 + y) * rowSamples + (x0 + x) * spp + s] =
                            seg[(static_cast<size_t>(y) * segW + x) * spp + s];
                    }
                }
            }
        }
    }
    TIFFClose(r);
    return ok;
}

// RGBA bytes whose alpha follows `alphaAt(pixel)`, with colour 0 under 0.
template <typename Alpha>
std::vector<uint8_t> makeRgba(size_t pixels, Alpha alphaAt)
{
    std::vector<uint8_t> image = makePixels<uint8_t>(pixels * 4);
    for (size_t i = 0; i < pixels; i++)
    {
        image[i * 4 + 3] = alphaAt(i);
        if (image[i * 4 + 3] == 0)
        {
            /* Colour 0 under alpha 0 lets binary alpha use the mask. */
            image[i * 4] = image[i * 4 + 1] = image[i * 4 + 2] = 0;
        }
    }
    return image;
}

// A little-endian int32 of a Lerc2 v4 blob header.
uint32_t lercHeaderInt(const std::vector<uint8_t> &blob, size_t offset)
{
    uint32_t v = 0;
    for (size_t i = 0; i < 4; i++)
    {
        v |= static_cast<uint32_t>(blob[offset + i]) << (8 * i);
    }
    return v;
}

/*
 * The nDepth (values per pixel) of each strip's Lerc2 v4 blob, from the
 * int32 at offset 22 of its header, after "Lerc2 ", version, checksum,
 * nRows and nCols.
 */
std::vector<uint32_t> stripBlobDepths(MemoryTiff &mem)
{
    std::vector<uint32_t> depths;
    TIFF *r = mem.open("r");
    EXPECT_NE(r, nullptr);
    if (r == nullptr)
    {
        return depths;
    }
    for (uint32_t s = 0; s < TIFFNumberOfStrips(r); s++)
    {
        const tmsize_t size = TIFFRawStripSize(r, s);
        std::vector<uint8_t> blob(static_cast<size_t>(size > 0 ? size : 0));
        if (size < 26 || TIFFReadRawStrip(r, s, blob.data(), size) != size)
        {
            depths.push_back(0);
            continue;
        }
        depths.push_back(lercHeaderInt(blob, 22));
    }
    TIFFClose(r);
    return depths;
}

/*
 * Floating-point samples where `isNan(pixel, sample)` selects NaN; other
 * samples are finite and distinct.
 */
template <typename T, typename Pred>
std::vector<T> makeFloatsWithNan(size_t pixels, size_t spp, Pred isNan)
{
    std::vector<T> image = makePixels<T>(pixels * spp);
    for (size_t i = 0; i < pixels; i++)
    {
        for (size_t s = 0; s < spp; s++)
        {
            if (isNan(i, s))
            {
                image[i * spp + s] = std::numeric_limits<T>::quiet_NaN();
            }
        }
    }
    return image;
}

// NaN must come back exactly where it was written, everything else exactly.
template <typename T>
void expectSameWithNan(const std::vector<T> &in, const std::vector<T> &out)
{
    ASSERT_EQ(in.size(), out.size());
    for (size_t k = 0; k < in.size(); k++)
    {
        if (std::isnan(in[k]))
        {
            EXPECT_TRUE(std::isnan(out[k])) << "sample " << k;
        }
        else
        {
            EXPECT_EQ(in[k], out[k]) << "sample " << k;
        }
    }
}

/*
 * Per-band masks need liblerc 3.0 or later; an older liblerc makes the
 * write fail with this diagnostic.
 */
bool perBandMasksUnsupported(ErrorCapture &capture)
{
    const std::vector<std::string> &errors = capture.errors();
    return std::any_of(
        errors.begin(), errors.end(),
        [](const std::string &e)
        {
            return static_cast<bool>(
                isDiag(e, "LERCPostEncode", {"requires liblerc >= 3.0"}));
        });
}

} // namespace

TEST_F(Lerc, BinaryAlphaRoundTripsForOpaquePixels)
{
    /* Alpha of only 0 and 255, with colour 0 under alpha 0, is sent as a
     * mask: each blob holds 3 values per pixel, and the image comes back
     * exactly. */
    const MaskLayout l{7,    5, 4, 8, SAMPLEFORMAT_UINT, PLANARCONFIG_CONTIG,
                       true, 5, 0, 0};
    const size_t pixels = static_cast<size_t>(l.width) * l.length;
    const std::vector<uint8_t> image = makeRgba(
        pixels, [](size_t i) -> uint8_t { return (i % 3 == 0) ? 0 : 255; });

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<uint8_t> out;
    ASSERT_TRUE(maskRoundTrip(mem, capture, l, image, out));
    EXPECT_EQ(out, image);
    for (const uint32_t depth : stripBlobDepths(mem))
    {
        EXPECT_EQ(depth, 3u);
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

TEST_F(Lerc, PartialAlphaRoundTripsLosslessly)
{
    /* One intermediate alpha value keeps alpha as an ordinary band. */
    const MaskLayout l{7,    5, 4, 8, SAMPLEFORMAT_UINT, PLANARCONFIG_CONTIG,
                       true, 5, 0, 0};
    const size_t pixels = static_cast<size_t>(l.width) * l.length;
    const std::vector<uint8_t> image =
        makeRgba(pixels, [](size_t i) -> uint8_t
                 { return i == 17 ? 128 : ((i % 3 == 0) ? 0 : 255); });

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<uint8_t> out;
    ASSERT_TRUE(maskRoundTrip(mem, capture, l, image, out));
    EXPECT_EQ(out, image);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

TEST_F(Lerc, BinaryAlphaAcrossStripsWithShortLastStrip)
{
    /* Three strips of 4, 4 and 1 rows, each with the alpha as its mask,
     * reuse the same mask staging; the last strip is decoded at its
     * truncated height. */
    const MaskLayout l{6,    9, 4, 8, SAMPLEFORMAT_UINT, PLANARCONFIG_CONTIG,
                       true, 4, 0, 0};
    const size_t pixels = static_cast<size_t>(l.width) * l.length;
    const std::vector<uint8_t> image = makeRgba(
        pixels, [](size_t i) -> uint8_t { return (i % 5 == 1) ? 0 : 255; });

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<uint8_t> out;
    ASSERT_TRUE(maskRoundTrip(mem, capture, l, image, out));
    EXPECT_EQ(out, image);
    for (const uint32_t depth : stripBlobDepths(mem))
    {
        EXPECT_EQ(depth, 3u);
    }
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

/*
 * Striles that use the alpha mask alternate with striles that cannot,
 * because they have colour under alpha 0: the mask staging is reused and
 * the full-depth striles do not depend on it.
 */
TEST_F(Lerc, AlphaMaskStrilesAlternateWithFullDepth)
{
    const MaskLayout l{4,    6, 4, 8, SAMPLEFORMAT_UINT, PLANARCONFIG_CONTIG,
                       true, 1, 0, 0};
    const size_t pixels = static_cast<size_t>(l.width) * l.length;
    std::vector<uint8_t> image = makeRgba(pixels, [](size_t i) -> uint8_t
                                          { return (i % 2 == 0) ? 0 : 255; });
    for (size_t i = 0; i < pixels; i++)
    {
        /* Rows 1, 3 and 5 keep colour under alpha 0. */
        if ((i / l.width) % 2 == 1 && image[i * 4 + 3] == 0)
        {
            image[i * 4] = static_cast<uint8_t>(i + 1);
        }
    }

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<uint8_t> out;
    ASSERT_TRUE(maskRoundTrip(mem, capture, l, image, out));
    EXPECT_EQ(out, image);
    const std::vector<uint32_t> depths = stripBlobDepths(mem);
    ASSERT_EQ(depths.size(), 6u);
    for (size_t s = 0; s < depths.size(); s++)
    {
        EXPECT_EQ(depths[s], s % 2 == 0 ? 3u : 4u) << "strip " << s;
    }
    EXPECT_TRUE(capture.errors().empty());
}

TEST_F(Lerc, SingleBandFloatNanRoundTrips)
{
    const MaskLayout l32{
        9, 4, 1, 32, SAMPLEFORMAT_IEEEFP, PLANARCONFIG_CONTIG, false, 4, 0, 0};
    const MaskLayout l64{
        9, 4, 1, 64, SAMPLEFORMAT_IEEEFP, PLANARCONFIG_CONTIG, false, 4, 0, 0};
    const size_t pixels = 36;
    auto nanAt = [](size_t i, size_t) { return i % 5 == 0; };
    {
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<float> image =
            makeFloatsWithNan<float>(pixels, 1, nanAt);
        std::vector<float> out;
        ASSERT_TRUE(maskRoundTrip(mem, capture, l32, image, out));
        expectSameWithNan(image, out);
        EXPECT_TRUE(capture.errors().empty());
        EXPECT_TRUE(capture.warnings().empty());
    }
    {
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<double> image =
            makeFloatsWithNan<double>(pixels, 1, nanAt);
        std::vector<double> out;
        ASSERT_TRUE(maskRoundTrip(mem, capture, l64, image, out));
        expectSameWithNan(image, out);
        EXPECT_TRUE(capture.errors().empty());
        EXPECT_TRUE(capture.warnings().empty());
    }
}

TEST_F(Lerc, SeparatePlanarFloatNanRoundTrips)
{
    /* Each plane is its own single-band segment with its own mask. */
    constexpr uint32_t kWidth = 5;
    constexpr uint32_t kLength = 4;
    constexpr uint16_t kSamples = 2;
    constexpr size_t kPlanePixels = static_cast<size_t>(kWidth) * kLength;
    const MaskLayout l{kWidth,
                       kLength,
                       kSamples,
                       64,
                       SAMPLEFORMAT_IEEEFP,
                       PLANARCONFIG_SEPARATE,
                       false,
                       kLength,
                       0,
                       0};

    /* Plane-major: plane 1 has NaN where plane 0 does not. */
    std::vector<double> planes = makeFloatsWithNan<double>(
        kPlanePixels * kSamples, 1, [](size_t k, size_t)
        { return (k < kPlanePixels) ? (k % 3 == 0) : (k % 3 == 1); });

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setMaskFields(w, l);
    const tmsize_t planeBytes = static_cast<tmsize_t>(kPlanePixels) * 8;
    for (uint16_t s = 0; s < kSamples; s++)
    {
        std::vector<double> src(
            planes.begin() + static_cast<std::ptrdiff_t>(s * kPlanePixels),
            planes.begin() +
                static_cast<std::ptrdiff_t>((s + 1) * kPlanePixels));
        ASSERT_EQ(TIFFWriteEncodedStrip(w, s, src.data(), planeBytes),
                  planeBytes)
            << s;
    }
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<double> out(planes.size());
    for (uint16_t s = 0; s < kSamples; s++)
    {
        ASSERT_EQ(
            TIFFReadEncodedStrip(r, s, &out[s * kPlanePixels], planeBytes),
            planeBytes)
            << s;
    }
    TIFFClose(r);
    expectSameWithNan(planes, out);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

TEST_F(Lerc, ContigFloatNanInEveryBandRoundTrips)
{
    /* NaN in all samples of a pixel: one mask covers every band. */
    const MaskLayout l{
        6, 5, 3, 32, SAMPLEFORMAT_IEEEFP, PLANARCONFIG_CONTIG, false, 5, 0, 0};
    const size_t pixels = static_cast<size_t>(l.width) * l.length;
    const std::vector<float> image = makeFloatsWithNan<float>(
        pixels, 3, [](size_t i, size_t) { return i % 4 == 2; });

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<float> out;
    ASSERT_TRUE(maskRoundTrip(mem, capture, l, image, out));
    expectSameWithNan(image, out);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

TEST_F(Lerc, ContigFloatNanInSomeBandsRoundTrips)
{
    /* NaN in only some samples of a pixel needs one mask per band, laid
     * out band after band in the mask staging. */
    const MaskLayout l32{
        6, 5, 3, 32, SAMPLEFORMAT_IEEEFP, PLANARCONFIG_CONTIG, false, 5, 0, 0};
    const MaskLayout l64{
        6, 5, 3, 64, SAMPLEFORMAT_IEEEFP, PLANARCONFIG_CONTIG, false, 5, 0, 0};
    const size_t pixels = 30;
    auto nanAt = [](size_t i, size_t s) { return (i + s) % 4 == 0; };
    {
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<float> image =
            makeFloatsWithNan<float>(pixels, 3, nanAt);
        std::vector<float> out;
        const bool ok = maskRoundTrip(mem, capture, l32, image, out);
        if (!ok && perBandMasksUnsupported(capture))
        {
            /* Skips the double half too: it needs the same liblerc. */
            GTEST_SKIP() << "liblerc older than 3.0";
        }
        ASSERT_TRUE(ok);
        expectSameWithNan(image, out);
        EXPECT_TRUE(capture.errors().empty());
        EXPECT_TRUE(capture.warnings().empty());
    }
    {
        MemoryTiff mem;
        ErrorCapture capture;
        const std::vector<double> image =
            makeFloatsWithNan<double>(pixels, 3, nanAt);
        std::vector<double> out;
        ASSERT_TRUE(maskRoundTrip(mem, capture, l64, image, out));
        expectSameWithNan(image, out);
        EXPECT_TRUE(capture.errors().empty());
        EXPECT_TRUE(capture.warnings().empty());
    }
}

TEST_F(Lerc, ContigFloatNanInTilesWithPartialEdgeTiles)
{
    /* A 20x18 image in 16x16 tiles: the right and bottom tiles extend past
     * the image.  Every tile has pixels with NaN in one of its two samples,
     * so every tile uses per-band masks, sized for the full tile. */
    const MaskLayout l{
        20,    18, 2,  32, SAMPLEFORMAT_IEEEFP, PLANARCONFIG_CONTIG,
        false, 0,  16, 16};
    const size_t pixels = static_cast<size_t>(l.width) * l.length;
    const std::vector<float> image = makeFloatsWithNan<float>(
        pixels, 2, [](size_t i, size_t s) { return (i + s) % 3 == 0; });

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<float> out;
    const bool ok = maskRoundTrip(mem, capture, l, image, out);
    if (!ok && perBandMasksUnsupported(capture))
    {
        GTEST_SKIP() << "liblerc older than 3.0";
    }
    ASSERT_TRUE(ok);
    expectSameWithNan(image, out);
    EXPECT_TRUE(capture.errors().empty());
    EXPECT_TRUE(capture.warnings().empty());
}

/*
 * #1222: with one sample that is unassociated alpha, the encoder took
 * the alpha-mask path, removed the only sample and failed in
 * lerc_encode().  The image is valid, and is written as ordinary data.
 */
TEST_F(Lerc, AlphaOnlyImageRoundTrips)
{
    constexpr uint32_t kWidth = 4;
    constexpr uint32_t kLength = 2;
    std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kLength);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = (i % 2 == 0) ? 0 : 255;
    }

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, kLength, kLength, 8, SAMPLEFORMAT_UINT);
    uint16_t extra[] = {EXTRASAMPLE_UNASSALPHA};
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 1, extra), 1);
    std::vector<uint8_t> src = pixels;
    const tmsize_t nbytes = static_cast<tmsize_t>(src.size());
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, src.data(), nbytes), nbytes);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<uint8_t> out(pixels.size());
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), nbytes), nbytes);
    TIFFClose(r);
    EXPECT_EQ(out, pixels);
    EXPECT_TRUE(capture.errors().empty());
}

namespace
{

// Write one 4x2 8-bit YCbCr strip with the given subsampling.
tmsize_t writeYCbCrStrip(MemoryTiff &mem, ErrorCapture &capture, uint16_t hSub,
                         uint16_t vSub, std::vector<uint8_t> &pixels)
{
    TIFF *w = mem.open("w", capture.options());
    EXPECT_NE(w, nullptr);
    if (w == nullptr)
    {
        return -1;
    }
    setFields(w, 4, 2, 2, 8, SAMPLEFORMAT_UINT, 3);
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    EXPECT_EQ(TIFFSetField(w, TIFFTAG_YCBCRSUBSAMPLING, hSub, vSub), 1);
    const tmsize_t nbytes = TIFFStripSize(w);
    pixels = makePixels<uint8_t>(static_cast<size_t>(nbytes));
    std::vector<uint8_t> src = pixels;
    const tmsize_t written = TIFFWriteEncodedStrip(w, 0, src.data(), nbytes);
    TIFFClose(w);
    return written;
}

} // namespace

/*
 * #1222: LERC sizes a strile as width * height * SamplesPerPixel, but a
 * subsampled YCbCr strile is packed in blocks, so the write failed late
 * with "Unexpected number of bytes in the buffer", and a file with such
 * a strile would be misread.  Subsampled YCbCr is rejected at setup;
 * without subsampling it is ordinary three-sample data.
 */
TEST_F(Lerc, SubsampledYCbCrIsRejectedAtSetup)
{
    {
        MemoryTiff mem;
        ErrorCapture capture;
        std::vector<uint8_t> pixels;
        EXPECT_EQ(writeYCbCrStrip(mem, capture, 2, 2, pixels),
                  static_cast<tmsize_t>(-1));
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors()[0], "LERCSetupEncode",
                           {"subsampled YCbCr"}));
    }
    {
        MemoryTiff mem;
        ErrorCapture capture;
        std::vector<uint8_t> pixels;
        const tmsize_t nbytes = writeYCbCrStrip(mem, capture, 1, 1, pixels);
        ASSERT_EQ(nbytes, static_cast<tmsize_t>(pixels.size()));
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        std::vector<uint8_t> out(pixels.size());
        EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), nbytes), nbytes);
        TIFFClose(r);
        EXPECT_EQ(out, pixels);
        EXPECT_TRUE(capture.errors().empty());
    }
}

TEST_F(Lerc, SubsampledYCbCrIsRejectedOnRead)
{
    const uint8_t garbage[16] = {0};
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint64_t data = raw.addData(garbage, sizeof(garbage));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {2}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8, 8, 8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_YCBCR}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {3}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {2}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {sizeof(garbage)}),
        raw.entryShort(TIFFTAG_YCBCRSUBSAMPLING, {2, 2}),
    });
    MemoryTiff mem;
    mem.data() = raw.bytes();

    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<uint8_t> out(static_cast<size_t>(TIFFStripSize(r)));
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              static_cast<tmsize_t>(-1));
    ASSERT_FALSE(capture.errors().empty());
    EXPECT_TRUE(
        isDiag(capture.errors()[0], "LERCSetupDecode", {"subsampled YCbCr"}));
    TIFFClose(r);
}

namespace
{

/*
 * Write `in` strip by strip as a LERC image with `spp` samples per pixel
 * (extra samples unspecified), read it back strip by strip into `out`,
 * and return whether every strip was written and read in full.  For
 * separate planes, `in` holds the planes one after another.
 */
template <typename T>
bool stripsRoundTrip(MemoryTiff &mem, ErrorCapture &capture, uint32_t width,
                     uint32_t length, uint16_t spp, uint32_t rowsPerStrip,
                     uint16_t sampleFormat, const std::vector<T> &in,
                     std::vector<T> &out, int additionalCompression = -1,
                     uint16_t planarConfig = PLANARCONFIG_CONTIG)
{
    TIFF *w = mem.open("w", capture.options());
    if (w == nullptr)
    {
        return false;
    }
    setFields(w, width, length, rowsPerStrip,
              static_cast<uint16_t>(sizeof(T) * 8), sampleFormat, spp,
              planarConfig);
    if (spp != 3)
    {
        std::vector<uint16_t> extra(spp - 1u, EXTRASAMPLE_UNSPECIFIED);
        if (spp > 1)
        {
            TIFFSetField(w, TIFFTAG_EXTRASAMPLES,
                         static_cast<uint16_t>(extra.size()), extra.data());
        }
    }
    if (additionalCompression >= 0 &&
        TIFFSetField(w, TIFFTAG_LERC_ADD_COMPRESSION, additionalCompression) !=
            1)
    {
        TIFFClose(w);
        return false;
    }
    std::vector<T> src = in;
    const uint32_t nstrips = TIFFNumberOfStrips(w);
    const uint32_t perPlane =
        planarConfig == PLANARCONFIG_SEPARATE ? nstrips / spp : nstrips;
    bool ok = true;
    size_t offset = 0;
    for (uint32_t s = 0; s < nstrips && ok; s++)
    {
        const uint32_t k = s % perPlane;
        const uint32_t rows = std::min(rowsPerStrip, length - k * rowsPerStrip);
        const tmsize_t n = TIFFVStripSize(w, rows);
        ok =
            TIFFWriteEncodedStrip(
                w, s, reinterpret_cast<uint8_t *>(src.data()) + offset, n) == n;
        offset += static_cast<size_t>(n);
    }
    TIFFClose(w);
    if (!ok)
    {
        return false;
    }

    TIFF *r = mem.open("r", capture.options());
    if (r == nullptr)
    {
        return false;
    }
    out.assign(in.size(), T{});
    offset = 0;
    for (uint32_t s = 0; s < nstrips && ok; s++)
    {
        const uint32_t k = s % perPlane;
        const uint32_t rows = std::min(rowsPerStrip, length - k * rowsPerStrip);
        const tmsize_t n = TIFFVStripSize(r, rows);
        ok =
            TIFFReadEncodedStrip(
                r, s, reinterpret_cast<uint8_t *>(out.data()) + offset, n) == n;
        offset += static_cast<size_t>(n);
    }
    TIFFClose(r);
    return ok;
}

} // namespace

/*
 * #1217: a LERC blob carries a header of about 70 bytes per band, and
 * minimum and maximum values per depth, so for a small strile with many
 * samples it is larger than the uncompressed data plus the encoder's
 * fixed margin, and lerc_encode() failed.  With one mask per band
 * (contiguous float with NaN in some samples of a pixel), writes failed
 * up to 4x4 pixels with 5 samples.
 */
TEST_F(Lerc, SmallFloatStrileWithPerBandMasksIsWritable)
{
    constexpr uint32_t kDim = 4;
    constexpr uint16_t kSpp = 5;
    std::vector<float> in(static_cast<size_t>(kDim) * kDim * kSpp);
    for (size_t i = 0; i < in.size(); i++)
    {
        in[i] = static_cast<float>(i) * 1.5f;
    }
    in[0] = std::numeric_limits<float>::quiet_NaN();

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<float> out;
    const bool ok = stripsRoundTrip(mem, capture, kDim, kDim, kSpp, kDim,
                                    SAMPLEFORMAT_IEEEFP, in, out);
    if (!ok && perBandMasksUnsupported(capture))
    {
        GTEST_SKIP() << "liblerc older than 3.0";
    }
    ASSERT_TRUE(ok);
    EXPECT_TRUE(std::isnan(out[0]));
    for (size_t i = 1; i < in.size(); i++)
    {
        EXPECT_EQ(out[i], in[i]) << i;
    }
    EXPECT_TRUE(capture.errors().empty());
}

/*
 * #1217: without masks, a strile one or two pixels wide failed from 256
 * samples per pixel of 8-bit data.  Whether it failed also depended on
 * what had been written before, since the codec's buffers only grow, so
 * each strip is written on its own (RowsPerStrip 1).
 */
TEST_F(Lerc, NarrowStrileWithManySamplesIsWritable)
{
    constexpr uint32_t kWidth = 2;
    constexpr uint32_t kLength = 9;
    constexpr uint16_t kSpp = 256;
    /* Incompressible data, so the blob holds each value in full. */
    std::vector<uint8_t> in(static_cast<size_t>(kWidth) * kLength * kSpp);
    uint32_t state = 7;
    for (uint8_t &v : in)
    {
        state = state * 1103515245u + 12345u;
        v = static_cast<uint8_t>(state >> 24);
    }

    MemoryTiff mem;
    ErrorCapture capture;
    std::vector<uint8_t> out;
    ASSERT_TRUE(stripsRoundTrip(mem, capture, kWidth, kLength, kSpp, 1,
                                SAMPLEFORMAT_UINT, in, out));
    EXPECT_EQ(out, in);
    EXPECT_TRUE(capture.errors().empty());
}

/*
 * A strile that fails to encode (here, because its staging buffer is
 * over the memory limit) leaves the codec able to encode the next one.
 */
TEST_F(Lerc, EncodeFailureDoesNotBreakNextStrile)
{
    constexpr uint32_t kWidth = 256;
    constexpr uint32_t kLength = 65;
    constexpr uint32_t kRows = 64;
    const std::vector<uint8_t> in =
        makePixels<uint8_t>(static_cast<size_t>(kWidth) * kLength);

    MemoryTiff mem;
    ErrorCapture capture;
    TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), 20000);
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, kLength, kRows, 8, SAMPLEFORMAT_UINT);
    std::vector<uint8_t> src = in;
    const tmsize_t big = static_cast<tmsize_t>(kWidth) * kRows;
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, src.data(), big),
              static_cast<tmsize_t>(-1));
    EXPECT_FALSE(capture.errors().empty());
    EXPECT_EQ(TIFFWriteEncodedStrip(w, 1, src.data() + big, kWidth),
              static_cast<tmsize_t>(kWidth));
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    std::vector<uint8_t> out(kWidth);
    EXPECT_EQ(TIFFReadEncodedStrip(r, 1, out.data(), kWidth),
              static_cast<tmsize_t>(kWidth));
    TIFFClose(r);
    EXPECT_EQ(0, std::memcmp(out.data(), in.data() + big, kWidth));
}

namespace
{

// Incompressible bytes, so a LERC blob holds each value in full.
std::vector<uint8_t> makeNoise(size_t count, uint32_t seed)
{
    std::vector<uint8_t> v(count);
    for (uint8_t &b : v)
    {
        seed = seed * 1103515245u + 12345u;
        b = static_cast<uint8_t>(seed >> 24);
    }
    return v;
}

// The additional compressions this build supports, with their names.
std::vector<std::pair<int, const char *>> additionalCompressions()
{
    std::vector<std::pair<int, const char *>> v{
        {LERC_ADD_COMPRESSION_DEFLATE, "Deflate"}};
    if (TIFFIsCODECConfigured(COMPRESSION_ZSTD))
    {
        v.emplace_back(LERC_ADD_COMPRESSION_ZSTD, "ZSTD");
    }
    return v;
}

/*
 * Write a 2x9 strip-per-row image of 256 8-bit samples, whose LERC blobs
 * are larger than the strips, with an additional compression.
 */
bool writeNarrowWithAdditionalCompression(MemoryTiff &mem,
                                          ErrorCapture &capture,
                                          int additionalCompression,
                                          const std::vector<uint8_t> &in)
{
    TIFF *w = mem.open("w", capture.options());
    if (w == nullptr)
    {
        return false;
    }
    setFields(w, 2, 9, 1, 8, SAMPLEFORMAT_UINT, 256);
    std::vector<uint16_t> extra(255, EXTRASAMPLE_UNSPECIFIED);
    TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 255, extra.data());
    bool ok = TIFFSetField(w, TIFFTAG_LERC_ADD_COMPRESSION,
                           additionalCompression) == 1;
    std::vector<uint8_t> src = in;
    for (uint32_t s = 0; s < 9 && ok; s++)
    {
        ok = TIFFWriteEncodedStrip(w, s, src.data() + size_t{512} * s, 512) ==
             512;
    }
    TIFFClose(w);
    return ok;
}

} // namespace

/*
 * #1217: the Deflate or ZSTD output was written into a buffer of
 * 256 + size + size / 3 bytes, too small for a LERC blob larger than the
 * strile, and the write failed with "Output buffer for libdeflate too
 * small" or a ZSTD error.
 */
TEST_F(Lerc, AdditionalCompressionOfLargeBlobIsWritable)
{
    const std::vector<uint8_t> in = makeNoise(size_t{2} * 9 * 256, 7);
    for (const auto &[comp, name] : additionalCompressions())
    {
        SCOPED_TRACE(name);
        MemoryTiff mem;
        ErrorCapture capture;
        EXPECT_TRUE(
            writeNarrowWithAdditionalCompression(mem, capture, comp, in));
        EXPECT_TRUE(capture.errors().empty());
    }
}

/*
 * With separate planes, the buffers are sized for one plane.  Eight
 * one-pixel planes, with an additional compression, round-trip.
 */
TEST_F(Lerc, SeparatePlanesWithAdditionalCompressionRoundTrip)
{
    const std::vector<uint8_t> in = makeNoise(8, 3);
    for (const auto &[comp, name] : additionalCompressions())
    {
        SCOPED_TRACE(name);
        MemoryTiff mem;
        ErrorCapture capture;
        std::vector<uint8_t> out;
        ASSERT_TRUE(stripsRoundTrip(mem, capture, 1, 1, 8, 1, SAMPLEFORMAT_UINT,
                                    in, out, comp, PLANARCONFIG_SEPARATE));
        EXPECT_EQ(out, in);
        EXPECT_TRUE(capture.errors().empty());
    }
}

/*
 * #1217: the decoder decompressed a Deflate or ZSTD strile into a buffer
 * of 256 + size + size / 3 bytes, too small for a LERC blob larger than
 * the strile, so such strips could not be read back.
 */
TEST_F(Lerc, AdditionalCompressionOfLargeBlobRoundTrips)
{
    const std::vector<uint8_t> in = makeNoise(size_t{2} * 9 * 256, 7);
    for (const auto &[comp, name] : additionalCompressions())
    {
        SCOPED_TRACE(name);
        MemoryTiff mem;
        ErrorCapture capture;
        ASSERT_TRUE(
            writeNarrowWithAdditionalCompression(mem, capture, comp, in));
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        std::vector<uint8_t> out(512);
        for (uint32_t s = 0; s < 9; s++)
        {
            ASSERT_EQ(TIFFReadEncodedStrip(r, s, out.data(), 512), 512) << s;
            EXPECT_EQ(std::memcmp(out.data(), in.data() + size_t{512} * s, 512),
                      0)
                << s;
        }
        TIFFClose(r);
        EXPECT_TRUE(capture.errors().empty());
    }
}

/*
 * Growing the Deflate decompression buffer for a large blob counts
 * against the memory limit: the read fails with an error, rather than
 * decoding a truncated blob.  (ZSTD records the blob size, and its buffer
 * is allocated at that size directly.)
 */
TEST_F(Lerc, DecompressionGrowthRespectsMemoryLimit)
{
    const std::vector<uint8_t> in = makeNoise(size_t{2} * 9 * 256, 7);
    MemoryTiff mem;
    {
        ErrorCapture capture;
        ASSERT_TRUE(writeNarrowWithAdditionalCompression(
            mem, capture, LERC_ADD_COMPRESSION_DEFLATE, in));
    }
    {
        /* The blob of a strip is larger than the staging buffer of
         * 256 + 512 + 512 / 3 bytes, so the buffer doubles, to 1876
         * bytes; reading the directory needs about 1550 bytes. */
        ErrorCapture capture;
        TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), 1700);
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        std::vector<uint8_t> out(512);
        EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 512),
                  static_cast<tmsize_t>(-1));
        EXPECT_TRUE(
            std::any_of(capture.errors().begin(), capture.errors().end(),
                        [](const std::string &e)
                        { return e.find("1876") != std::string::npos; }));
        TIFFClose(r);
    }
    {
        ErrorCapture capture;
        TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), 1900);
        TIFF *r = mem.open("r", capture.options());
        ASSERT_NE(r, nullptr);
        std::vector<uint8_t> out(512);
        EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), 512), 512);
        EXPECT_EQ(std::memcmp(out.data(), in.data(), 512), 0);
        TIFFClose(r);
    }
}

namespace
{

/*
 * One-row LERC blobs of a 3x1 8-bit image holding 1, 2, 3, generated with
 * liblerc 4.3.1 as
 *   lerc_encodeForVersion(data, version, 1, 1, 3, 1, 1, 0, NULL, 0.0, ...)
 * with versions 4 and 3, which liblerc 2.0 and later read.
 */
const uint8_t kLercV4Blob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0xC7,
    0x39, 0x93, 0xC1, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00,
    0x00, 0x4C, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0xF0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x01, 0x01, 0x02, 0x03,
};
const uint8_t kLercV3Blob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x03, 0x00, 0x00, 0x00, 0xC4, 0x31,
    0xC9, 0xEE, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x46, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x40, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x03,
};

/*
 * Build a file of two directories, each a 3x2 8-bit image of two
 * one-row strips that both hold `blob`, recording LercParameters version
 * `lercVersion` when it is not 0.
 */
void buildTwoDirectoryFile(MemoryTiff &mem, const uint8_t *blob, size_t size,
                           uint32_t lercVersion = 0)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t data = static_cast<uint32_t>(raw.addData(blob, size));
    for (int d = 0; d < 2; d++)
    {
        std::vector<RawTiff::Entry> entries{
            raw.entryLong(TIFFTAG_IMAGEWIDTH, {3}),
            raw.entryLong(TIFFTAG_IMAGELENGTH, {2}),
            raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
            raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
            raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
            raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
            raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
            raw.entryLong(TIFFTAG_STRIPOFFSETS, {data, data}),
            raw.entryLong(
                TIFFTAG_STRIPBYTECOUNTS,
                {static_cast<uint32_t>(size), static_cast<uint32_t>(size)}),
        };
        if (lercVersion != 0)
        {
            entries.push_back(
                raw.entryLong(TIFFTAG_LERC_PARAMETERS, {lercVersion, 0}));
        }
        raw.addIfd(std::move(entries));
    }
    mem.data() = raw.bytes();
}

// Read every strip of every directory; return the version warnings.
size_t countVersionWarnings(MemoryTiff &mem)
{
    ErrorCapture capture;
    TIFF *r = mem.open("r", capture.options());
    EXPECT_NE(r, nullptr);
    if (r == nullptr)
    {
        return 0;
    }
    do
    {
        for (uint32_t s = 0; s < 2; s++)
        {
            uint8_t out[3] = {0, 0, 0};
            EXPECT_EQ(TIFFReadEncodedStrip(r, s, out, 3), 3);
            EXPECT_EQ(out[0], 1);
            EXPECT_EQ(out[2], 3);
        }
    } while (TIFFReadDirectory(r));
    TIFFClose(r);
    EXPECT_TRUE(capture.errors().empty());
    return static_cast<size_t>(
        std::count_if(capture.warnings().begin(), capture.warnings().end(),
                      [](const std::string &w)
                      { return w.find("version") != std::string::npos; }));
}

} // namespace

/*
 * #1219: the decoder warned "Unexpected version number" on every strile
 * whose blob version differed from LercParameters (4 by default), though
 * every version liblerc decodes is read correctly.  It now warns once per
 * directory, and only for a blob newer than LercParameters says.
 */
TEST_F(Lerc, NewerBlobVersionWarnsOncePerDirectory)
{
    /* A version 4 blob in a file whose LercParameters say version 3. */
    MemoryTiff v4;
    buildTwoDirectoryFile(v4, kLercV4Blob, sizeof(kLercV4Blob), 3);
    EXPECT_EQ(countVersionWarnings(v4), 2u);

    MemoryTiff v3;
    buildTwoDirectoryFile(v3, kLercV3Blob, sizeof(kLercV3Blob));
    EXPECT_EQ(countVersionWarnings(v3), 0u);
}

namespace
{

/*
 * LERC blobs of layouts that libtiff's encoder does not write, generated
 * with liblerc 4.3.1 as Lerc2 v4:
 *
 * kFloatSharedMaskBlob: float, 3x2, nDepth 1, nBands 3, one mask shared
 * by the bands; value (band * 6 + pixel) + 0.5; pixels 1 and 4 invalid.
 *   lerc_encodeForVersion(data, 4, 6, 1, 3, 2, 3, 1, mask, 0.0, ...)
 * kUint16BandsBlob: uint16, 3x2, nDepth 1, nBands 3, no mask; value
 * band * 6 + pixel.
 *   lerc_encodeForVersion(data, 4, 3, 1, 3, 2, 3, 0, NULL, 0.0, ...)
 * kUint16BandsTileBlob: uint16, 16x16, nDepth 1, nBands 3, no mask;
 * value (band * 256 + pixel) % 5.
 *   lerc_encodeForVersion(data, 4, 3, 1, 16, 16, 3, 0, NULL, 0.0, ...)
 */
const uint8_t kFloatSharedMaskBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x33, 0x60,
    0x09, 0x6E, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x64, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x16, 0x40, 0x05, 0x00, 0x00, 0x00, 0x01, 0x00,
    0xB7, 0x00, 0x80, 0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0xB0, 0x40, 0x01,
    0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x20, 0x40, 0x00, 0x00, 0x60, 0x40,
    0x00, 0x00, 0xB0, 0x40, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00,
    0x00, 0x00, 0x2B, 0xC6, 0x2D, 0x3F, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00,
    0x00, 0x00, 0x5F, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x1A, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x27, 0x40, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xD0, 0x40, 0x00, 0x00, 0x38, 0x41, 0x01, 0x00,
    0x00, 0xD0, 0x40, 0x00, 0x00, 0x08, 0x41, 0x00, 0x00, 0x18, 0x41, 0x00,
    0x00, 0x38, 0x41, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00,
    0x00, 0x38, 0xAD, 0xE0, 0x02, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00,
    0x00, 0x5F, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x29,
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x31, 0x40, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x48, 0x41, 0x00, 0x00, 0x8C, 0x41, 0x01, 0x00, 0x00,
    0x48, 0x41, 0x00, 0x00, 0x68, 0x41, 0x00, 0x00, 0x78, 0x41, 0x00, 0x00,
    0x8C, 0x41,
};
const uint8_t kUint16BandsBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0xCF, 0x2F,
    0x28, 0xB5, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x52, 0x00,
    0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x14, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x05, 0x00, 0x00, 0x41, 0x00, 0x83, 0x06, 0x88, 0xC6, 0x02, 0x4C, 0x65,
    0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x0F, 0x6C, 0x6A, 0xE6,
    0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x52, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x40, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x26, 0x40, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x0B, 0x00,
    0x00, 0x41, 0x06, 0x83, 0x06, 0x88, 0xC6, 0x02, 0x4C, 0x65, 0x72, 0x63,
    0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x0F, 0x99, 0x6C, 0x6D, 0x02, 0x00,
    0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00,
    0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x52, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x28, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x31, 0x40, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x11, 0x00, 0x00, 0x41,
    0x0C, 0x83, 0x06, 0x88, 0xC6, 0x02,
};
const uint8_t kUint16BandsTileBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0xEE, 0x74,
    0x4B, 0xC0, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0xBB, 0x00,
    0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x10, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x41, 0x00, 0x83, 0x40, 0x88, 0x46, 0x44, 0xD1, 0x88,
    0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46,
    0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x45, 0x00, 0x83, 0x40, 0x23,
    0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A,
    0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0x41,
    0x00, 0x83, 0x40, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44,
    0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22,
    0x88, 0x46, 0x44, 0x45, 0x00, 0x83, 0x40, 0xD1, 0x88, 0x68, 0x1A, 0x11,
    0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88,
    0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x4C, 0x65, 0x72, 0x63, 0x32,
    0x20, 0x04, 0x00, 0x00, 0x00, 0x05, 0xD1, 0x06, 0xDF, 0x10, 0x00, 0x00,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x08, 0x00, 0x00, 0x00, 0xBB, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x41, 0x00,
    0x83, 0x40, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44,
    0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23,
    0xA2, 0x11, 0x45, 0x00, 0x83, 0x40, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44,
    0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22,
    0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x41, 0x00, 0x83, 0x40, 0x44, 0x34,
    0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2,
    0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x45, 0x00,
    0x83, 0x40, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88,
    0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44,
    0x34, 0x22, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00,
    0x28, 0x1D, 0xB0, 0x2E, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0xBB, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x40, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x41, 0x00, 0x83, 0x40, 0x1A, 0x11, 0x8D,
    0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68,
    0x1A, 0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x45, 0x00, 0x83,
    0x40, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D, 0x23, 0xA2,
    0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11,
    0x8D, 0x41, 0x00, 0x83, 0x40, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A,
    0x11, 0x8D, 0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1,
    0x88, 0x68, 0x1A, 0x11, 0x8D, 0x45, 0x00, 0x83, 0x40, 0x23, 0xA2, 0x11,
    0x44, 0x34, 0x22, 0x88, 0x46, 0x44, 0xD1, 0x88, 0x68, 0x1A, 0x11, 0x8D,
    0x23, 0xA2, 0x11, 0x44, 0x34, 0x22, 0x88, 0x46, 0x44,
};

/*
 * Blobs written by libtiff's own encoder before the decoder accepted
 * other layouts, which must still read the same:
 *
 * kGoldenRgbaAlphaBlob: 4x2 RGBA, unassociated alpha 255 for even pixels
 * and 0 for odd ones, colour (pixel * 10 + sample + 1) when opaque and 0
 * when transparent: stored as nDepth 3 with the alpha as the mask.
 * kGoldenFloatPerBandNanBlob: 3x2 float RGB, value index * 1.5, with NaN
 * in sample 0 of pixel 1 and in every sample of pixel 4: stored as one
 * band per sample with one mask per band.
 */
const uint8_t kGoldenRgbaAlphaBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x59, 0xEF,
    0x84, 0x76, 0x02, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x5E, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x80, 0x4F, 0x40, 0x05, 0x00, 0x00, 0x00, 0x01, 0x00,
    0xAA, 0x00, 0x80, 0x01, 0x02, 0x03, 0x3D, 0x3E, 0x3F, 0x01, 0x01, 0x02,
    0x03, 0x15, 0x16, 0x17, 0x29, 0x2A, 0x2B, 0x3D, 0x3E, 0x3F,
};
const uint8_t kGoldenFloatPerBandNanBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x3B, 0x4E,
    0x83, 0x60, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x64, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x80, 0x36, 0x40, 0x05, 0x00, 0x00, 0x00, 0x01, 0x00,
    0xB7, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xB4, 0x41, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x41, 0x00, 0x00, 0x58, 0x41,
    0x00, 0x00, 0xB4, 0x41, 0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00,
    0x00, 0x00, 0x48, 0x89, 0x0C, 0xE8, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x08, 0x00,
    0x00, 0x00, 0x68, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xF8, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x38, 0x40, 0x05, 0x00,
    0x00, 0x00, 0x01, 0x00, 0xF7, 0x00, 0x80, 0x00, 0x00, 0xC0, 0x3F, 0x00,
    0x00, 0xC0, 0x41, 0x01, 0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0xC0, 0x40,
    0x00, 0x00, 0x28, 0x41, 0x00, 0x00, 0x70, 0x41, 0x00, 0x00, 0xC0, 0x41,
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x44, 0x11,
    0x5C, 0x85, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x63, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x40, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x80, 0x39, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x40, 0x40, 0x00, 0x00, 0xCC, 0x41, 0x01, 0x00, 0x00, 0x40, 0x40, 0x00,
    0x00, 0xF0, 0x40, 0x00, 0x00, 0x40, 0x41, 0x00, 0x00, 0x84, 0x41, 0x00,
    0x00, 0xCC, 0x41,
};

/*
 * Build a one-strip (or, with tileSize, one-tile) contiguous LERC file,
 * with at most one extra sample, of type lastExtra.
 */
void buildBlobFile(MemoryTiff &mem, const uint8_t *blob, size_t size,
                   uint32_t width, uint32_t length, uint16_t spp, uint16_t bits,
                   uint16_t sampleFormat, uint16_t photometric,
                   uint32_t tileSize = 0,
                   uint16_t lastExtra = EXTRASAMPLE_UNSPECIFIED)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t data = static_cast<uint32_t>(raw.addData(blob, size));
    std::vector<RawTiff::Entry> entries{
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {width}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {length}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {bits}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_LERC}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {photometric}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {spp}),
        raw.entryShort(TIFFTAG_PLANARCONFIG, {PLANARCONFIG_CONTIG}),
        raw.entryShort(TIFFTAG_SAMPLEFORMAT, {sampleFormat}),
    };
    if (tileSize != 0)
    {
        entries.push_back(raw.entryLong(TIFFTAG_TILEWIDTH, {tileSize}));
        entries.push_back(raw.entryLong(TIFFTAG_TILELENGTH, {tileSize}));
        entries.push_back(raw.entryLong(TIFFTAG_TILEOFFSETS, {data}));
        entries.push_back(raw.entryLong(TIFFTAG_TILEBYTECOUNTS,
                                        {static_cast<uint32_t>(size)}));
    }
    else
    {
        entries.push_back(raw.entryLong(TIFFTAG_ROWSPERSTRIP, {length}));
        entries.push_back(raw.entryLong(TIFFTAG_STRIPOFFSETS, {data}));
        entries.push_back(raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                                        {static_cast<uint32_t>(size)}));
    }
    const uint16_t colour = photometric == PHOTOMETRIC_RGB ? 3 : 1;
    if (spp == colour + 1)
    {
        entries.push_back(raw.entryShort(TIFFTAG_EXTRASAMPLES, {lastExtra}));
    }
    raw.addIfd(std::move(entries));
    mem.data() = raw.bytes();
}

// Read strip or tile 0 of `mem` as T; empty on failure.
template <typename T>
std::vector<T> readFirstStrile(MemoryTiff &mem, ErrorCapture &capture)
{
    std::vector<T> out;
    TIFF *r = mem.open("r", capture.options());
    if (r == nullptr)
    {
        return out;
    }
    const bool tiled = TIFFIsTiled(r);
    const tmsize_t size = tiled ? TIFFTileSize(r) : TIFFStripSize(r);
    out.assign(static_cast<size_t>(size) / sizeof(T), T{});
    const tmsize_t got = tiled ? TIFFReadEncodedTile(r, 0, out.data(), size)
                               : TIFFReadEncodedStrip(r, 0, out.data(), size);
    TIFFClose(r);
    if (got != size)
    {
        out.clear();
    }
    return out;
}

/*
 * Whether the read failed because libtiff was built with liblerc older
 * than 3.0, which cannot read a blob of one band per sample: the decoder
 * then expects nDim to be SamplesPerPixel only.
 */
bool bandBlobNeedsLiblerc3(ErrorCapture &capture)
{
    const std::vector<std::string> &errors = capture.errors();
    return std::any_of(errors.begin(), errors.end(),
                       [](const std::string &e)
                       {
                           return isDiag(e, "LERCPreDecode",
                                         {"Unexpected nDim: 1. Expected: "}) &&
                                  e.find("Expected: 1 or") == std::string::npos;
                       });
}
} // namespace

/*
 * #1219: a float blob of one band per sample with a single mask shared
 * by the bands was rejected ("Unexpected nFoundMasks: 1").  Invalid
 * pixels read as NaN in every sample.
 */
TEST_F(Lerc, FloatBandsBlobWithSharedMaskIsRead)
{
    MemoryTiff mem;
    buildBlobFile(mem, kFloatSharedMaskBlob, sizeof(kFloatSharedMaskBlob), 3, 2,
                  3, 32, SAMPLEFORMAT_IEEEFP, PHOTOMETRIC_RGB);
    ErrorCapture capture;
    const std::vector<float> out = readFirstStrile<float>(mem, capture);
    if (out.empty() && bandBlobNeedsLiblerc3(capture))
    {
        GTEST_SKIP() << "liblerc older than 3.0";
    }
    ASSERT_EQ(out.size(), 18u);
    for (size_t p = 0; p < 6; p++)
    {
        for (size_t b = 0; b < 3; b++)
        {
            if (p % 3 == 1)
            {
                EXPECT_TRUE(std::isnan(out[p * 3 + b])) << p << " " << b;
            }
            else
            {
                EXPECT_EQ(out[p * 3 + b], static_cast<float>(b * 6 + p) + 0.5f)
                    << p << " " << b;
            }
        }
    }
    EXPECT_TRUE(capture.errors().empty());
}

/*
 * #1219: only floating-point data was accepted as one band per sample;
 * an integer blob of that layout was rejected ("Unexpected nDim: 1").
 * It is read in pixel order, from a strip and from a partial edge tile.
 */
TEST_F(Lerc, Uint16BandsBlobIsRead)
{
    {
        MemoryTiff mem;
        buildBlobFile(mem, kUint16BandsBlob, sizeof(kUint16BandsBlob), 3, 2, 3,
                      16, SAMPLEFORMAT_UINT, PHOTOMETRIC_RGB);
        ErrorCapture capture;
        const std::vector<uint16_t> out =
            readFirstStrile<uint16_t>(mem, capture);
        if (out.empty() && bandBlobNeedsLiblerc3(capture))
        {
            GTEST_SKIP() << "liblerc older than 3.0";
        }
        ASSERT_EQ(out.size(), 18u);
        for (size_t p = 0; p < 6; p++)
        {
            for (size_t b = 0; b < 3; b++)
            {
                EXPECT_EQ(out[p * 3 + b], b * 6 + p) << p << " " << b;
            }
        }
        EXPECT_TRUE(capture.errors().empty());
    }
    {
        /* A 10x10 image in one 16x16 tile. */
        MemoryTiff mem;
        buildBlobFile(mem, kUint16BandsTileBlob, sizeof(kUint16BandsTileBlob),
                      10, 10, 3, 16, SAMPLEFORMAT_UINT, PHOTOMETRIC_RGB, 16);
        ErrorCapture capture;
        const std::vector<uint16_t> out =
            readFirstStrile<uint16_t>(mem, capture);
        if (out.empty() && bandBlobNeedsLiblerc3(capture))
        {
            GTEST_SKIP() << "liblerc older than 3.0";
        }
        ASSERT_EQ(out.size(), 16u * 16u * 3u);
        for (size_t p = 0; p < 256; p++)
        {
            for (size_t b = 0; b < 3; b++)
            {
                EXPECT_EQ(out[p * 3 + b], (b * 256 + p) % 5) << p << " " << b;
            }
        }
        EXPECT_TRUE(capture.errors().empty());
    }
}

namespace
{

/*
 * kUint8GrayAlphaBandsBlob: uint8, 3x2, nDepth 1, nBands 2, no mask;
 * value band * 6 + pixel.  Generated with liblerc 4.3.1 as
 *   lerc_encodeForVersion(data, 4, 1, 1, 3, 2, 2, 0, NULL, 0.0, ...)
 */
const uint8_t kUint8GrayAlphaBandsBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0x8B, 0x62,
    0x2F, 0x0C, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x4F, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x14, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05,
    0x01, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x4C, 0x65, 0x72, 0x63, 0x32,
    0x20, 0x04, 0x00, 0x00, 0x00, 0xE3, 0xA4, 0x85, 0x01, 0x02, 0x00, 0x00,
    0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00,
    0x00, 0x08, 0x00, 0x00, 0x00, 0x4F, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x18, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x26,
    0x40, 0x00, 0x00, 0x00, 0x00, 0x06, 0x0B, 0x01, 0x06, 0x07, 0x08, 0x09,
    0x0A, 0x0B,
};

} // namespace

/*
 * A band-sequential blob of a grey and alpha image is not libtiff's alpha
 * mask layout, though its nDim is SamplesPerPixel - 1: it is read as two
 * bands.
 */
TEST_F(Lerc, GrayAlphaBandsBlobIsRead)
{
    MemoryTiff mem;
    buildBlobFile(mem, kUint8GrayAlphaBandsBlob,
                  sizeof(kUint8GrayAlphaBandsBlob), 3, 2, 2, 8,
                  SAMPLEFORMAT_UINT, PHOTOMETRIC_MINISBLACK, 0,
                  EXTRASAMPLE_UNASSALPHA);
    ErrorCapture capture;
    const std::vector<uint8_t> out = readFirstStrile<uint8_t>(mem, capture);
    if (out.empty() && bandBlobNeedsLiblerc3(capture))
    {
        GTEST_SKIP() << "liblerc older than 3.0";
    }
    ASSERT_EQ(out.size(), 12u);
    for (size_t p = 0; p < 6; p++)
    {
        for (size_t b = 0; b < 2; b++)
        {
            EXPECT_EQ(out[p * 2 + b], b * 6 + p) << p << " " << b;
        }
    }
    EXPECT_TRUE(capture.errors().empty());
}

/* A blob written by libtiff's own encoder reads as it always has. */
TEST_F(Lerc, GoldenAlphaBlobStillReads)
{
    {
        MemoryTiff mem;
        buildBlobFile(mem, kGoldenRgbaAlphaBlob, sizeof(kGoldenRgbaAlphaBlob),
                      4, 2, 4, 8, SAMPLEFORMAT_UINT, PHOTOMETRIC_RGB, 0,
                      EXTRASAMPLE_UNASSALPHA);
        ErrorCapture capture;
        const std::vector<uint8_t> out = readFirstStrile<uint8_t>(mem, capture);
        ASSERT_EQ(out.size(), 32u);
        for (size_t i = 0; i < 8; i++)
        {
            const bool opaque = i % 2 == 0;
            for (size_t c = 0; c < 3; c++)
            {
                EXPECT_EQ(out[i * 4 + c], opaque ? i * 10 + c + 1 : 0)
                    << i << " " << c;
            }
            EXPECT_EQ(out[i * 4 + 3], opaque ? 255 : 0) << i;
        }
        EXPECT_TRUE(capture.errors().empty());
    }
}

/*
 * A blob of one mask per band, written by libtiff's own encoder with
 * liblerc 3.0 or later, reads as it always has.
 */
TEST_F(Lerc, GoldenPerBandNanBlobStillReads)
{
    if constexpr (!LERC_AT_LEAST_VERSION(3, 0, 0))
    {
        /* liblerc before 3.0 cannot read one mask per band at all. */
        GTEST_SKIP() << "libtiff built with liblerc older than 3.0";
    }
    {
        MemoryTiff mem;
        buildBlobFile(mem, kGoldenFloatPerBandNanBlob,
                      sizeof(kGoldenFloatPerBandNanBlob), 3, 2, 3, 32,
                      SAMPLEFORMAT_IEEEFP, PHOTOMETRIC_RGB);
        ErrorCapture capture;
        const std::vector<float> out = readFirstStrile<float>(mem, capture);
        ASSERT_EQ(out.size(), 18u);
        for (size_t i = 0; i < 18; i++)
        {
            if (i == 3 || (i >= 12 && i <= 14))
            {
                EXPECT_TRUE(std::isnan(out[i])) << i;
            }
            else
            {
                EXPECT_EQ(out[i], static_cast<float>(i) * 1.5f) << i;
            }
        }
        EXPECT_TRUE(capture.errors().empty());
    }
}

namespace
{

/*
 * kUint8MaskBlob: uint8, 3x2, one band, with a validity mask; value
 * pixel + 1, pixels 1 and 4 invalid.  Generated with liblerc 4.3.1 as
 *   lerc_encodeForVersion(data, 4, 1, 1, 3, 2, 1, 1, mask, 0.0, ...)
 */
const uint8_t kUint8MaskBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x04, 0x00, 0x00, 0x00, 0xCC, 0x95,
    0xE0, 0x92, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x52, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x18, 0x40, 0x05, 0x00, 0x00, 0x00, 0x01, 0x00,
    0xB7, 0x00, 0x80, 0x01, 0x06, 0x01, 0x01, 0x03, 0x04, 0x06,
};

} // namespace

/*
 * #1219: the decoder asked liblerc for no mask for integer data, which
 * liblerc refuses for a blob that has one ("lerc_decode() failed").
 * Invalid samples of integer data read as 0.
 */
TEST_F(Lerc, Uint8BlobWithMaskIsRead)
{
    MemoryTiff mem;
    buildBlobFile(mem, kUint8MaskBlob, sizeof(kUint8MaskBlob), 3, 2, 1, 8,
                  SAMPLEFORMAT_UINT, PHOTOMETRIC_MINISBLACK);
    ErrorCapture capture;
    const std::vector<uint8_t> out = readFirstStrile<uint8_t>(mem, capture);
    ASSERT_EQ(out.size(), 6u);
    for (size_t p = 0; p < 6; p++)
    {
        EXPECT_EQ(out[p], p % 3 == 1 ? 0 : p + 1) << p;
    }
    EXPECT_TRUE(capture.errors().empty());
}

namespace
{

/*
 * kFloatNoDataBlob: float, 3x2, nDepth 3, value index, with the noData
 * value -9999 in sample 1 of pixel 1 (index 4), so that the pixel is valid
 * in some samples only.  liblerc 4.3.1 writes it as Lerc2 v6:
 *   lerc_encode_4D(data, 6, 3, 3, 2, 1, 0, NULL, 0.0, ..., &usesNoData,
 *                  &noData) with usesNoData 1 and noData -9999.
 */
const uint8_t kFloatNoDataBlob[] = {
    0x4C, 0x65, 0x72, 0x63, 0x32, 0x20, 0x06, 0x00, 0x00, 0x00, 0xEF, 0x4A,
    0x63, 0x6C, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x8E, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x3F, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x31, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x00,
    0x00, 0x00, 0x80, 0x87, 0xC3, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00,
    0x70, 0x41, 0x00, 0x00, 0x80, 0x41, 0x00, 0x00, 0x88, 0x41, 0x00, 0x81,
    0x00, 0x84, 0x06, 0x30, 0x96, 0xFC, 0x41, 0xFE, 0xFF, 0x85, 0x06, 0x03,
    0x24, 0xF6, 0x24, 0x81, 0x02, 0x84, 0x06, 0x30, 0x96, 0xFC,
};

} // namespace

/*
 * #1219: a blob that uses a noData value, for a pixel valid in some of
 * its samples only, needs lerc_decode_4D(); lerc_decode() fails on it.
 * The noData samples of floating-point data read as NaN.  liblerc older
 * than 4.0 cannot read the blob at all.
 */
TEST_F(Lerc, FloatBlobWithNoDataValueIsRead)
{
    MemoryTiff mem;
    buildBlobFile(mem, kFloatNoDataBlob, sizeof(kFloatNoDataBlob), 3, 2, 3, 32,
                  SAMPLEFORMAT_IEEEFP, PHOTOMETRIC_RGB);
    ErrorCapture capture;
    const std::vector<float> out = readFirstStrile<float>(mem, capture);
    if (out.empty() &&
        std::any_of(capture.errors().begin(), capture.errors().end(),
                    [](const std::string &e)
                    {
                        return isDiag(e, "LERCPreDecode",
                                      {"lerc_getBlobInfo() failed"}) ||
                               isDiag(e, "LERCPreDecode",
                                      {"liblerc 4.0 or later"});
                    }))
    {
        GTEST_SKIP() << "liblerc older than 4.0";
    }
    ASSERT_EQ(out.size(), 18u);
    for (size_t i = 0; i < 18; i++)
    {
        if (i == 4)
        {
            EXPECT_TRUE(std::isnan(out[i]));
        }
        else
        {
            EXPECT_EQ(out[i], static_cast<float>(i)) << i;
        }
    }
    EXPECT_TRUE(capture.errors().empty());
}

/*
 * #1221: the codec had no seek method, so TIFFReadScanline() failed with
 * "Compression algorithm does not support random access" whenever it had
 * to skip rows within a strip.  The whole strip is decoded at once, so
 * skipping rows is an offset change.
 */
TEST_F(Lerc, ScanlineReadsCanSkipRows)
{
    constexpr uint32_t kWidth = 4;
    constexpr uint32_t kLength = 8;
    const std::vector<uint8_t> pixels =
        makePixels<uint8_t>(static_cast<size_t>(kWidth) * kLength);

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, kLength, 4, 8, SAMPLEFORMAT_UINT);
    std::vector<uint8_t> src = pixels;
    for (uint32_t s = 0; s < 2; s++)
    {
        const tmsize_t stripBytes = tmsize_t{4} * kWidth;
        ASSERT_EQ(TIFFWriteEncodedStrip(
                      w, s, src.data() + static_cast<size_t>(stripBytes) * s,
                      stripBytes),
                  stripBytes);
    }
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    for (const uint32_t row : {2u, 0u, 3u, 1u, 6u, 7u})
    {
        SCOPED_TRACE(row);
        uint8_t line[kWidth];
        ASSERT_EQ(TIFFReadScanline(r, line, row, 0), 1);
        EXPECT_EQ(
            std::memcmp(line, pixels.data() + size_t{kWidth} * row, kWidth), 0);
    }
    TIFFClose(r);
    EXPECT_TRUE(capture.errors().empty());
}

/*
 * The seek is for reading only.  TIFFWriteScanline() refuses a skipped row
 * before changing the image only when the codec has no seek method; with
 * one installed it grew the image first, and the strip it started could
 * not be completed, so the flush failed and the file kept the new height.
 */
TEST_F(Lerc, RejectedScanlineSkipLeavesImageUnchanged)
{
    constexpr uint32_t kWidth = 4;
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, 2, 2, 8, SAMPLEFORMAT_UINT);
    uint8_t line[kWidth] = {1, 2, 3, 4};
    ASSERT_EQ(TIFFWriteScanline(w, line, 0, 0), 1);
    ASSERT_EQ(TIFFWriteScanline(w, line, 1, 0), 1);
    EXPECT_EQ(TIFFWriteScanline(w, line, 3, 0), -1);
    uint32_t length = 0;
    ASSERT_EQ(TIFFGetField(w, TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 2u);
    EXPECT_EQ(TIFFNumberOfStrips(w), 1u);
    EXPECT_EQ(TIFFFlush(w), 1);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 2u);
    TIFFClose(r);
}

/*
 * A read-only handle has the seek, and keeps it when TIFFSetMode()
 * switches it to writing.  A skipped row is still refused before the image
 * changes.
 */
TEST_F(Lerc, SkippedScanlineAfterSetModeLeavesImageUnchanged)
{
    constexpr uint32_t kWidth = 4;
    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kWidth, 2, 2, 8, SAMPLEFORMAT_UINT);
    uint8_t line[kWidth] = {1, 2, 3, 4};
    ASSERT_EQ(TIFFWriteScanline(w, line, 0, 0), 1);
    ASSERT_EQ(TIFFWriteScanline(w, line, 1, 0), 1);
    TIFFClose(w);

    TIFF *rw = mem.open("r", capture.options());
    ASSERT_NE(rw, nullptr);
    TIFFSetMode(rw, O_RDWR);
    EXPECT_EQ(TIFFWriteScanline(rw, line, 3, 0), -1);
    uint32_t length = 0;
    ASSERT_EQ(TIFFGetField(rw, TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 2u);
    EXPECT_EQ(TIFFNumberOfStrips(rw), 1u);
    EXPECT_EQ(TIFFFlush(rw), 1);
    TIFFClose(rw);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 2u);
    TIFFClose(r);
}

/*
 * #1221: the decoder allocated its staging for the whole strile before
 * reading the blob header, so a strile whose blob does not match it was
 * reported as an allocation failure when the staging was over the memory
 * limit.  Without additional compression, the header is checked first.
 */
TEST_F(Lerc, MismatchedBlobIsRejectedBeforeStagingAllocation)
{
    MemoryTiff enc;
    const std::vector<uint8_t> blob =
        encodeLercStrip(enc, makePixels<uint8_t>(3), 3, 1);
    ASSERT_FALSE(blob.empty());

    /* A 4096x4096 8-bit strip, 16 MiB, whose blob is 3x1. */
    MemoryTiff mem;
    buildLercFile(mem, blob, 4096, 4096, 4096);
    ErrorCapture capture;
    TIFFOpenOptionsSetMaxSingleMemAlloc(capture.options(), 1 << 20);
    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    uint8_t out[16];
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out, sizeof(out)),
              static_cast<tmsize_t>(-1));
    ASSERT_EQ(capture.errors().size(), 1u);
    EXPECT_TRUE(isDiag(capture.errors()[0], "LERCPreDecode",
                       {"Unexpected nCols: 3", "Expected: 4096"}));
    TIFFClose(r);
}

namespace
{

struct AlphaCase
{
    const char *name;
    uint16_t photometric;
    uint16_t nextra;   // number of ExtraSamples
    uint16_t extra[2]; // ExtraSamples; the last is the alpha
};

/*
 * Write a 4x2 8-bit contiguous image of `c` whose last sample alternates
 * 255 and 0, with the other samples (pixel * 10 + sample + 1), or 0 under
 * alpha 0 when zeroUnderTransparent.  Read it back into `out`, and the
 * raw strip into `blob`.
 */
void alphaRoundTrip(const AlphaCase &c, bool zeroUnderTransparent,
                    std::vector<uint8_t> &in, std::vector<uint8_t> &out,
                    std::vector<uint8_t> &blob, ErrorCapture &capture)
{
    const uint16_t colour = c.photometric == PHOTOMETRIC_RGB ? 3 : 1;
    const uint16_t spp = static_cast<uint16_t>(colour + c.nextra);
    in.assign(size_t{8} * spp, 0);
    for (size_t i = 0; i < 8; i++)
    {
        const bool opaque = i % 2 == 0;
        for (size_t s = 0; s + 1 < spp; s++)
        {
            in[i * spp + s] = (opaque || !zeroUnderTransparent)
                                  ? static_cast<uint8_t>(i * 10 + s + 1)
                                  : 0;
        }
        in[i * spp + spp - 1] = opaque ? 255 : 0;
    }

    MemoryTiff mem;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, 4, 2, 2, 8, SAMPLEFORMAT_UINT, spp);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, c.photometric), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, c.nextra, c.extra), 1);
    if (c.photometric == PHOTOMETRIC_PALETTE)
    {
        std::vector<uint16_t> map(256);
        for (size_t i = 0; i < map.size(); i++)
        {
            map[i] = static_cast<uint16_t>(i * 257);
        }
        ASSERT_EQ(TIFFSetField(w, TIFFTAG_COLORMAP, map.data(), map.data(),
                               map.data()),
                  1);
    }
    std::vector<uint8_t> src = in;
    const tmsize_t n = static_cast<tmsize_t>(src.size());
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, src.data(), n), n);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    out.assign(in.size(), 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), n), n);
    const tmsize_t rawSize = TIFFRawStripSize(r, 0);
    blob.assign(static_cast<size_t>(rawSize), 0);
    EXPECT_EQ(TIFFReadRawStrip(r, 0, blob.data(), rawSize), rawSize);
    TIFFClose(r);
}

const AlphaCase kAlphaCases[] = {
    {"RGBA", PHOTOMETRIC_RGB, 1, {EXTRASAMPLE_UNASSALPHA, 0}},
    {"Gray+alpha", PHOTOMETRIC_MINISBLACK, 1, {EXTRASAMPLE_UNASSALPHA, 0}},
    {"Palette+alpha", PHOTOMETRIC_PALETTE, 1, {EXTRASAMPLE_UNASSALPHA, 0}},
    {"RGB+unspecified+alpha",
     PHOTOMETRIC_RGB,
     2,
     {EXTRASAMPLE_UNSPECIFIED, EXTRASAMPLE_UNASSALPHA}},
};

} // namespace

/*
 * #1220: an 8-bit contiguous image with unassociated alpha of only 0 and
 * 255 was stored with the alpha as the LERC mask, which discarded every
 * other sample of the fully transparent pixels, even at the default,
 * lossless, LercMaximumError: (11, 21, 31, 0) read back as (0, 0, 0, 0).
 * The mask is now used only when those samples are already 0, so
 * nothing is lost.
 */
TEST_F(Lerc, TransparentPixelsKeepTheirSamples)
{
    for (const AlphaCase &c : kAlphaCases)
    {
        SCOPED_TRACE(c.name);
        ErrorCapture capture;
        std::vector<uint8_t> in, out, blob;
        alphaRoundTrip(c, false, in, out, blob, capture);
        EXPECT_EQ(out, in);
        EXPECT_TRUE(capture.errors().empty());
    }
}

/*
 * When the samples under alpha 0 are 0, the alpha is still stored as the
 * mask: the blob holds SamplesPerPixel - 1 values per pixel (nDepth at
 * offset 22 of a Lerc2 v4 header) and counts only the opaque pixels as
 * valid (offset 26).
 */
TEST_F(Lerc, ZeroUnderTransparentAlphaStillUsesTheMask)
{
    for (const AlphaCase &c : kAlphaCases)
    {
        SCOPED_TRACE(c.name);
        ErrorCapture capture;
        std::vector<uint8_t> in, out, blob;
        alphaRoundTrip(c, true, in, out, blob, capture);
        EXPECT_EQ(out, in);
        ASSERT_GE(blob.size(), 30u);
        const uint32_t spp = static_cast<uint32_t>(in.size() / 8);
        EXPECT_EQ(lercHeaderInt(blob, 22), spp - 1);
        EXPECT_EQ(lercHeaderInt(blob, 26), 4u);
        EXPECT_TRUE(capture.errors().empty());
    }
}

/*
 * #1223: only Lerc2 version 2.4 could be written, and up to 2.5 lossless
 * float LERC is slightly larger than the raw data.  liblerc 4.0 and later
 * write 2.6, which compresses it.  Versions 2 to 6 are accepted when the
 * liblerc in use can write them; 4 stays the default.
 */
TEST_F(Lerc, VersionSixCompressesLosslessFloat)
{
    constexpr uint32_t kDim = 256;
    std::vector<float> in(static_cast<size_t>(kDim) * kDim);
    for (uint32_t y = 0; y < kDim; y++)
    {
        for (uint32_t x = 0; x < kDim; x++)
        {
            in[static_cast<size_t>(y) * kDim + x] = static_cast<float>(
                100.0 * std::sin(x / 20.0) * std::cos(y / 30.0) + 0.001 * x);
        }
    }

    MemoryTiff mem;
    ErrorCapture capture;
    TIFF *w = mem.open("w", capture.options());
    ASSERT_NE(w, nullptr);
    setFields(w, kDim, kDim, kDim, 32, SAMPLEFORMAT_IEEEFP);
    for (const int bad : {1, 7})
    {
        EXPECT_EQ(TIFFSetField(w, TIFFTAG_LERC_VERSION, bad), 0);
        ASSERT_FALSE(capture.errors().empty());
        EXPECT_TRUE(isDiag(capture.errors().back(), "LERCVSetField",
                           {"Invalid value for LercVersion"}));
    }
    if (TIFFSetField(w, TIFFTAG_LERC_VERSION, LERC_VERSION_2_6) != 1)
    {
        const bool unsupported =
            isDiag(capture.errors().back(), "LERCVSetField",
                   {"not supported by this liblerc"});
        TIFFClose(w);
        ASSERT_TRUE(unsupported);
        GTEST_SKIP() << "liblerc cannot write Lerc2 v2.6";
    }
    std::vector<float> src = in;
    const tmsize_t n =
        static_cast<tmsize_t>(in.size()) * static_cast<tmsize_t>(sizeof(float));
    ASSERT_EQ(TIFFWriteEncodedStrip(w, 0, src.data(), n), n);
    TIFFClose(w);

    TIFF *r = mem.open("r", capture.options());
    ASSERT_NE(r, nullptr);
    uint32_t count = 0;
    uint32_t *params = nullptr;
    ASSERT_EQ(TIFFGetField(r, TIFFTAG_LERC_PARAMETERS, &count, &params), 1);
    ASSERT_EQ(count, 2u);
    EXPECT_EQ(params[0], static_cast<uint32_t>(LERC_VERSION_2_6));
    EXPECT_LT(TIFFRawStripSize(r, 0), n * 7 / 10);
    std::vector<float> out(in.size());
    ASSERT_EQ(TIFFReadEncodedStrip(r, 0, out.data(), n), n);
    TIFFClose(r);
    EXPECT_EQ(std::memcmp(out.data(), in.data(), static_cast<size_t>(n)), 0);
    EXPECT_TRUE(capture.warnings().empty());
}

/*
 * Lerc2 v2.2 and v2.3 cannot store more than one value per pixel, so
 * with versions 2 and 3 a contiguous image of several samples is refused
 * when encoding is set up, naming the version.  It used to fail in
 * lerc_encode(), for some striles only, depending on their data.  One
 * sample per pixel, or separate planes, can be written.
 */
TEST_F(Lerc, OldVersionsRejectSeveralSamplesPerPixel)
{
    for (const int version : {2, 3})
    {
        SCOPED_TRACE(version);
        {
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open("w", capture.options());
            ASSERT_NE(w, nullptr);
            setFields(w, 4, 4, 4, 8, SAMPLEFORMAT_UINT, 3);
            if (TIFFSetField(w, TIFFTAG_LERC_VERSION, version) != 1)
            {
                TIFFClose(w);
                GTEST_SKIP() << "liblerc cannot write this version";
            }
            std::vector<uint8_t> px = makePixels<uint8_t>(48);
            EXPECT_EQ(TIFFWriteEncodedStrip(w, 0, px.data(), 48),
                      static_cast<tmsize_t>(-1));
            ASSERT_FALSE(capture.errors().empty());
            EXPECT_TRUE(isDiag(
                capture.errors()[0], "LERCSetupEncode",
                {"version " + std::to_string(version), "one value per pixel"}));
            TIFFClose(w);
        }
        for (const uint16_t planar :
             {PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE})
        {
            const uint16_t spp = planar == PLANARCONFIG_CONTIG ? 1 : 3;
            MemoryTiff mem;
            ErrorCapture capture;
            TIFF *w = mem.open("w", capture.options());
            ASSERT_NE(w, nullptr);
            setFields(w, 4, 4, 4, 8, SAMPLEFORMAT_UINT, spp, planar);
            ASSERT_EQ(TIFFSetField(w, TIFFTAG_LERC_VERSION, version), 1);
            std::vector<uint8_t> px = makePixels<uint8_t>(16);
            for (uint16_t s = 0; s < spp; s++)
            {
                EXPECT_EQ(TIFFWriteEncodedStrip(w, s, px.data(), 16), 16);
            }
            TIFFClose(w);
            EXPECT_TRUE(capture.errors().empty());
        }
    }
}
