/*
 * Black-box tests for strip I/O (tif_read.c, tif_write.c, tif_dirread.c,
 * tif_open.c): TIFFReadEncodedStrip, TIFFWriteEncodedStrip,
 * TIFFReadRawStrip, TIFFWriteRawStrip, TIFFReadBufferSetup,
 * TIFFWriteBufferSetup, TIFFSetupStrips, TIFFReadFromUserBuffer,
 * TIFFGetStrileOffset[WithErr], TIFFGetStrileByteCount[WithErr] and
 * TIFFCurrentStrip.
 *
 * These tests characterise the current behaviour of the public API before
 * any internal refactoring.  Where the behaviour is surprising, the test
 * records it with a comment rather than asserting what might be preferable.
 *
 * Every pixel holds a value computed from its (row, column, sample)
 * position, so that a misplaced strip, row or plane is detected exactly.
 * The images are 8-bit, so no byte swapping is involved.  All images are
 * uncompressed except for the cases gated on the Deflate codec being
 * configured.  Only stripped files are used; strip calls on tiled files are
 * covered by the tile I/O tests.
 *
 * All I/O goes through the in-memory MemoryTiff fixture, and every handle is
 * opened with an ErrorCapture so that no diagnostic reaches stderr.
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numeric>
#include <ostream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiff_test_support.h"
#include "tiffio.h"

/* For the tif_rawdata/tif_rawdatasize/TIFF_MYBUFFER checks of the ported
 * test_read_buffer_setup.c, under the batch's internal-header ruling. */
#include "tiffiop.h"

namespace
{

using tifftest::ErrorCapture;
using tifftest::isDiag;
using tifftest::MemoryTiff;

/* Owns a TIFF handle so that a failed ASSERT cannot leak it. */
using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

TiffPtr adopt(TIFF *tif) { return TiffPtr(tif, &TIFFClose); }

/* The value TIFFCurrentStrip() reports when no strip is current. */
constexpr uint32_t kNoStrip = static_cast<uint32_t>(-1);

/* The size argument that asks TIFFRead{Encoded,Raw}Strip for everything. */
constexpr tmsize_t kWholeStrip = static_cast<tmsize_t>(-1);

/* A position in the captured diagnostics, to look only at newer ones. */
struct Mark
{
    size_t errors;
    size_t warnings;
};

Mark mark(ErrorCapture &cap)
{
    return {cap.errors().size(), cap.warnings().size()};
}

std::vector<std::string> errorsSince(ErrorCapture &cap, const Mark &m)
{
    return {cap.errors().begin() + static_cast<std::ptrdiff_t>(m.errors),
            cap.errors().end()};
}

size_t warningsSince(ErrorCapture &cap, const Mark &m)
{
    return cap.warnings().size() - m.warnings;
}

bool anyContains(const std::vector<std::string> &v, const char *substr)
{
    for (const auto &s : v)
    {
        if (s.find(substr) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

/* ===================================================================
 * Image configurations and pixel patterns
 * =================================================================== */

struct Config
{
    const char *label;
    uint32_t width;
    uint32_t length;
    uint16_t spp;
    uint16_t planar;
    uint32_t rowsPerStrip;
};

/*
 * 6x10 pixels with 4 rows per strip: strips of 4, 4 and 2 rows, so the
 * final strip of each plane is short.
 */
const Config kGrey = {"Grey", 6, 10, 1, PLANARCONFIG_CONTIG, 4};
const Config kRgbContig = {"RgbContig", 6, 10, 3, PLANARCONFIG_CONTIG, 4};
const Config kRgbSeparate = {"RgbSeparate", 6, 10, 3, PLANARCONFIG_SEPARATE, 4};

void PrintTo(const Config &c, std::ostream *os) { *os << c.label; }

uint16_t planes(const Config &c)
{
    return c.planar == PLANARCONFIG_SEPARATE ? c.spp : uint16_t{1};
}

uint32_t stripsPerPlane(const Config &c)
{
    return (c.length + c.rowsPerStrip - 1) / c.rowsPerStrip;
}

uint32_t numStrips(const Config &c) { return stripsPerPlane(c) * planes(c); }

/* Bytes in one row of one strip (all samples, or one plane). */
size_t rowBytes(const Config &c)
{
    return c.planar == PLANARCONFIG_CONTIG ? size_t{c.width} * c.spp
                                           : size_t{c.width};
}

/* Rows held by the given (raw) strip number. */
uint32_t stripRows(const Config &c, uint32_t strip)
{
    const uint32_t first = (strip % stripsPerPlane(c)) * c.rowsPerStrip;
    return std::min(c.rowsPerStrip, c.length - first);
}

/* Size of a full-height strip, as TIFFStripSize() reports it. */
size_t fullStripBytes(const Config &c) { return rowBytes(c) * c.rowsPerStrip; }

/* The value of one sample: distinct per row, column and sample. */
uint8_t pixel(uint32_t row, uint32_t col, uint16_t sample)
{
    return static_cast<uint8_t>((row * 37u + col * 11u + sample * 79u + 5u) &
                                0xFFu);
}

/* The decoded contents of the given (raw) strip number. */
std::vector<uint8_t> expectedStrip(const Config &c, uint32_t strip)
{
    const uint32_t first = (strip % stripsPerPlane(c)) * c.rowsPerStrip;
    const uint16_t plane = static_cast<uint16_t>(strip / stripsPerPlane(c));
    std::vector<uint8_t> buf;
    buf.reserve(rowBytes(c) * stripRows(c, strip));
    for (uint32_t row = first; row < first + stripRows(c, strip); row++)
    {
        for (uint32_t col = 0; col < c.width; col++)
        {
            if (c.planar == PLANARCONFIG_CONTIG)
            {
                for (uint16_t s = 0; s < c.spp; s++)
                {
                    buf.push_back(pixel(row, col, s));
                }
            }
            else
            {
                buf.push_back(pixel(row, col, plane));
            }
        }
    }
    return buf;
}

/* Set the tags for a stripped 8-bit image. */
void setImage(TIFF *tif, const Config &c,
              uint16_t compression = COMPRESSION_NONE)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, c.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, c.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, c.spp), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, uint16_t{8}), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                           static_cast<uint16_t>(c.spp == 3
                                                     ? PHOTOMETRIC_RGB
                                                     : PHOTOMETRIC_MINISBLACK)),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, c.planar), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, c.rowsPerStrip), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, compression), 1);
}

/* Write every strip, in order, with TIFFWriteEncodedStrip. */
void writeStrips(TIFF *tif, const Config &c)
{
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        auto buf = expectedStrip(c, s);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif, s, buf.data(),
                                        static_cast<tmsize_t>(buf.size())),
                  static_cast<tmsize_t>(buf.size()))
            << "strip " << s;
    }
}

/* Create a complete image in mt with TIFFWriteEncodedStrip. */
void writeImage(MemoryTiff &mt, const char *mode, const Config &c,
                uint16_t compression = COMPRESSION_NONE)
{
    ErrorCapture cap;
    auto tif = adopt(mt.open(mode, cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c, compression));
    ASSERT_NO_FATAL_FAILURE(writeStrips(tif.get(), c));
    tif.reset();
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* Read strip with TIFFReadEncodedStrip(size -1) and compare. */
void expectStrip(TIFF *tif, const Config &c, uint32_t strip)
{
    const auto expected = expectedStrip(c, strip);
    std::vector<uint8_t> buf(fullStripBytes(c), 0xEE);
    ASSERT_EQ(TIFFReadEncodedStrip(tif, strip, buf.data(), kWholeStrip),
              static_cast<tmsize_t>(expected.size()))
        << "strip " << strip;
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), buf.begin()))
        << "strip " << strip;
    /* Nothing is written past the strip's own data. */
    EXPECT_TRUE(
        std::all_of(buf.begin() + static_cast<std::ptrdiff_t>(expected.size()),
                    buf.end(), [](uint8_t b) { return b == 0xEE; }))
        << "strip " << strip;
}

/* Read every strip and compare. */
void expectImage(MemoryTiff &mt, const Config &c)
{
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFNumberOfStrips(tif.get()), numStrips(c));
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, s));
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* Read the raw bytes of a strip, which must succeed. */
std::vector<uint8_t> readRaw(TIFF *tif, uint32_t strip)
{
    const uint64_t count = TIFFGetStrileByteCount(tif, strip);
    std::vector<uint8_t> raw(static_cast<size_t>(count));
    const tmsize_t n = TIFFReadRawStrip(tif, strip, raw.data(), kWholeStrip);
    EXPECT_EQ(n, static_cast<tmsize_t>(count)) << "strip " << strip;
    if (n < 0)
    {
        raw.clear();
    }
    return raw;
}

/* ===================================================================
 * Encoded round trip
 * =================================================================== */

struct Variant
{
    const char *name;
    const char *mode;
};

/* A vector rather than an array: Coverity misreads ValuesIn() over several
 * arrays in one file as an overrun. */
std::vector<Variant> variants()
{
    return {
        {"ClassicLE", "wl"},
        {"ClassicBE", "wb"},
        {"BigTiffLE", "w8l"},
        {"BigTiffBE", "w8b"},
    };
}

void PrintTo(const Variant &v, std::ostream *os) { *os << v.name; }

class EncodedRoundTrip
    : public ::testing::TestWithParam<std::tuple<Config, Variant>>
{
};

/*
 * TIFFWriteEncodedStrip returns the byte count it was given, and
 * TIFFReadEncodedStrip with size -1 returns each strip in full, including
 * the short final strip of each plane.
 */
TEST_P(EncodedRoundTrip, EveryStripReadsBack)
{
    const Config &c = std::get<0>(GetParam());
    const Variant &v = std::get<1>(GetParam());
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, v.mode, c));
    ASSERT_NO_FATAL_FAILURE(expectImage(mt, c));
}

INSTANTIATE_TEST_SUITE_P(
    StripIO, EncodedRoundTrip,
    ::testing::Combine(::testing::Values(kGrey, kRgbContig, kRgbSeparate),
                       ::testing::ValuesIn(variants())),
    [](const ::testing::TestParamInfo<EncodedRoundTrip::ParamType> &info)
    {
        return std::string(std::get<0>(info.param).label) + "_" +
               std::get<1>(info.param).name;
    });

/* ===================================================================
 * Encoder failures
 * =================================================================== */

/*
 * A compression scheme with no registered codec is accepted by
 * TIFFSetField(), but has no encoder.  The write fails with -1 rather than
 * returning the input byte count with nothing stored (issue #974).
 */
TEST(StripIOEncoderFailure, UnregisteredSchemeFails)
{
    const uint16_t scheme = 65000;
    ASSERT_EQ(TIFFFindCODEC(scheme), nullptr);
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(
        TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
        1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION, scheme), 1);

    std::vector<uint8_t> buf(256, 0x5A);
    const Mark m = mark(cap);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, buf.data(),
                                    static_cast<tmsize_t>(buf.size())),
              -1);
    EXPECT_TRUE(
        anyContains(errorsSince(cap, m), "strip encoding is not implemented"));
    EXPECT_EQ(TIFFGetStrileByteCount(tif.get(), 0), 0u);
}

/* ===================================================================
 * TIFFReadEncodedStrip size handling
 * =================================================================== */

/*
 * An explicit size smaller than the strip returns that many bytes, which
 * are the start of the strip; the rest of the buffer is untouched.
 */
TEST(StripIOReadEncoded, ShortSizeTruncates)
{
    const Config c = kRgbContig;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    const auto expected = expectedStrip(c, 1);
    const tmsize_t want = 7;
    std::vector<uint8_t> buf(fullStripBytes(c), 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 1, buf.data(), want), want);
    EXPECT_TRUE(
        std::equal(expected.begin(), expected.begin() + want, buf.begin()));
    EXPECT_TRUE(std::all_of(buf.begin() + want, buf.end(),
                            [](uint8_t b) { return b == 0xEE; }));
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * An explicit size larger than the strip returns just the strip's size:
 * for the short final strip, the bytes past its data are untouched.
 */
TEST(StripIOReadEncoded, OversizeReturnsStripSize)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    const uint32_t last = numStrips(c) - 1;
    const auto expected = expectedStrip(c, last);
    ASSERT_LT(expected.size(), fullStripBytes(c));
    EXPECT_EQ(TIFFStripSize(tif.get()),
              static_cast<tmsize_t>(fullStripBytes(c)));

    std::vector<uint8_t> buf(fullStripBytes(c) + 16, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), last, buf.data(),
                                   static_cast<tmsize_t>(buf.size())),
              static_cast<tmsize_t>(expected.size()));
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), buf.begin()));
    EXPECT_TRUE(
        std::all_of(buf.begin() + static_cast<std::ptrdiff_t>(expected.size()),
                    buf.end(), [](uint8_t b) { return b == 0xEE; }));
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* Issue #990: an uncompressed strip that runs past the end of the file is
 * read straight into the caller's buffer when the handle is not mapped.  The
 * short read must not leave the buffer partly written: it is zeroed, as it
 * is when the strip is loaded through the mapping (or the raw buffer) and
 * that fails. */
TEST(StripIOReadEncoded, ShortReadZeroesTheBuffer)
{
    constexpr uint32_t kWidth = 64;
    constexpr uint32_t kLength = 8;
    constexpr size_t kStripSize = static_cast<size_t>(kWidth) * kLength;
    /* Only 100 of the 512 bytes are present; the IFD follows them, and the
     * file ends well before the strip would. */
    const std::vector<uint8_t> partial(100, 0x5C);

    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::classic);
    const uint64_t offset = raw.addData(partial.data(), partial.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {kWidth}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {kLength}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {(uint32_t)offset}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {kLength}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {(uint32_t)kStripSize}),
    });
    ASSERT_LT(raw.bytes().size(), offset + kStripSize);

    for (const bool mapped : {false, true})
    {
        SCOPED_TRACE(mapped ? "mapped" : "not mapped");
        MemoryTiff mem;
        mem.data() = raw.bytes();
        mem.enableMap(mapped);
        ErrorCapture cap;
        TiffPtr tif = adopt(mem.open(mapped ? "r" : "rm", cap.options()));
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(mem.mapCalls() > 0, mapped);
        std::vector<uint8_t> buf(kStripSize, 0xAA);
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, buf.data(),
                                       (tmsize_t)buf.size()),
                  (tmsize_t)-1);
        EXPECT_EQ(buf, std::vector<uint8_t>(kStripSize, 0))
            << "the failed read left the buffer partly written";
        EXPECT_FALSE(cap.errors().empty());
    }
}

/* Issue #984: with the file memory-mapped, a strip that needs no bit
 * reversal is served straight from the mapping.  A later, larger strip that
 * must be copied (here, FillOrder=LSB2MSB in the next IFD) was refused with
 * "Data buffer too small", because the borrowed mapped view was taken for a
 * buffer supplied by the caller. */
TEST(StripIOMapped, LargerCopiedAfterMappedReads)
{
    struct Ifd
    {
        uint32_t side;
        uint16_t fillOrder;
    };
    const Ifd ifds[] = {{16, FILLORDER_MSB2LSB}, {64, FILLORDER_LSB2MSB}};
    std::vector<std::vector<uint8_t>> images;
    for (const Ifd &d : ifds)
    {
        std::vector<uint8_t> image((size_t)d.side * d.side);
        for (size_t i = 0; i < image.size(); i++)
        {
            image[i] = (uint8_t)(i * 7 + d.side);
        }
        images.push_back(std::move(image));
    }

    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        for (size_t n = 0; n < 2; n++)
        {
            const uint32_t side = ifds[n].side;
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, side), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, side), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
            ASSERT_EQ(
                TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_FILLORDER, ifds[n].fillOrder), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, side), 1);
            std::vector<uint8_t> copy = images[n];
            ASSERT_EQ(
                TIFFWriteEncodedStrip(t, 0, copy.data(), (tmsize_t)copy.size()),
                (tmsize_t)copy.size());
            ASSERT_EQ(TIFFWriteDirectory(t), 1);
        }
    }

    for (const char *mode : {"r", "rm"})
    {
        SCOPED_TRACE(mode);
        mem.enableMap(true);
        TiffPtr tif = adopt(mem.open(mode, cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        for (size_t n = 0; n < 2; n++)
        {
            SCOPED_TRACE(n);
            ASSERT_EQ(TIFFSetDirectory(t, (tdir_t)n), 1);
            std::vector<uint8_t> buf(images[n].size(), 0);
            ASSERT_EQ(
                TIFFReadEncodedStrip(t, 0, buf.data(), (tmsize_t)buf.size()),
                (tmsize_t)buf.size());
            EXPECT_EQ(buf, images[n]);
        }
    }
    EXPECT_TRUE(cap.errors().empty())
        << "unexpected error: " << cap.errors()[0];
}

/* A strip number at or past the end fails with a diagnostic. */
TEST(StripIOReadEncoded, StripOutOfRangeFails)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(fullStripBytes(c), 0xEE);
    const Mark m = mark(cap);
    EXPECT_EQ(
        TIFFReadEncodedStrip(tif.get(), numStrips(c), buf.data(), kWholeStrip),
        -1);
    EXPECT_TRUE(anyContains(errorsSince(cap, m), "Strip out of range"));
    EXPECT_EQ(warningsSince(cap, m), 0u);
    /* The buffer is not touched. */
    EXPECT_EQ(buf, std::vector<uint8_t>(fullStripBytes(c), 0xEE));
    /* The handle remains usable. */
    ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, 0));
}

/* ===================================================================
 * TIFFWriteEncodedStrip
 * =================================================================== */

/*
 * Strips may be written in any order, and rewriting a strip replaces its
 * data (here with the same size, so it is rewritten in place).
 */
TEST(StripIOWriteEncoded, OutOfOrderAndRewrittenStripsReadBack)
{
    const Config c = kRgbSeparate;
    MemoryTiff mt;
    {
        ErrorCapture cap;
        auto tif = adopt(mt.open("wl", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
        /* Write strip 4 first with the wrong (strip 0) content. */
        auto wrong = expectedStrip(c, 0);
        ASSERT_EQ(expectedStrip(c, 4).size(), wrong.size());
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 4, wrong.data(),
                                        static_cast<tmsize_t>(wrong.size())),
                  static_cast<tmsize_t>(wrong.size()));
        for (uint32_t s = numStrips(c); s-- > 0;)
        {
            auto buf = expectedStrip(c, s);
            ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), s, buf.data(),
                                            static_cast<tmsize_t>(buf.size())),
                      static_cast<tmsize_t>(buf.size()))
                << "strip " << s;
        }
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    ASSERT_NO_FATAL_FAILURE(expectImage(mt, c));
}

/*
 * A strip number more than one past the end fails with a diagnostic (one
 * past the end would grow a contiguous image).
 */
TEST(StripIOWriteEncoded, StripOutOfRangeFails)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("wl", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
    auto buf = expectedStrip(c, 0);
    const Mark m = mark(cap);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), numStrips(c) + 1, buf.data(),
                                    static_cast<tmsize_t>(buf.size())),
              -1);
    EXPECT_TRUE(anyContains(errorsSince(cap, m), "Strip out of range"));
    EXPECT_EQ(warningsSince(cap, m), 0u);
    EXPECT_EQ(TIFFNumberOfStrips(tif.get()), numStrips(c));
}

/* Writing to a read handle fails and leaves the file unchanged. */
TEST(StripIOWriteEncoded, ReadHandleFails)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));
    const std::vector<uint8_t> before = mt.data();

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    auto buf = expectedStrip(c, 1);
    Mark m = mark(cap);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, buf.data(),
                                    static_cast<tmsize_t>(buf.size())),
              -1);
    EXPECT_TRUE(anyContains(errorsSince(cap, m), "File not open for writing"));
    EXPECT_EQ(warningsSince(cap, m), 0u);
    m = mark(cap);
    EXPECT_EQ(TIFFWriteRawStrip(tif.get(), 0, buf.data(),
                                static_cast<tmsize_t>(buf.size())),
              -1);
    EXPECT_TRUE(anyContains(errorsSince(cap, m), "File not open for writing"));
    EXPECT_EQ(warningsSince(cap, m), 0u);
    tif.reset();
    EXPECT_EQ(mt.data(), before);
}

/* ===================================================================
 * Raw strips
 * =================================================================== */

/*
 * For uncompressed data the raw bytes are the encoded bytes: TIFFReadRawStrip
 * returns what TIFFWriteEncodedStrip wrote, and those are the bytes at the
 * strip's offset in the file.
 */
TEST(StripIORaw, RawReadOfEncodedWriteMatches)
{
    const Config c = kRgbSeparate;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        const auto expected = expectedStrip(c, s);
        ASSERT_EQ(TIFFGetStrileByteCount(tif.get(), s), expected.size());
        EXPECT_EQ(readRaw(tif.get(), s), expected) << "strip " << s;
        const uint64_t off = TIFFGetStrileOffset(tif.get(), s);
        ASSERT_LE(off + expected.size(), mt.data().size());
        EXPECT_TRUE(
            std::equal(expected.begin(), expected.end(),
                       mt.data().begin() + static_cast<std::ptrdiff_t>(off)))
            << "strip " << s;
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * An explicit size smaller than the strip reads that many bytes; a larger
 * one reads just the strip's byte count, leaving the rest untouched.
 */
TEST(StripIORaw, ReadSizeLimits)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    const uint32_t last = numStrips(c) - 1;
    const auto expected = expectedStrip(c, last);

    std::vector<uint8_t> buf(fullStripBytes(c) + 8, 0xEE);
    EXPECT_EQ(TIFFReadRawStrip(tif.get(), last, buf.data(), 5), 5);
    EXPECT_TRUE(
        std::equal(expected.begin(), expected.begin() + 5, buf.begin()));
    EXPECT_TRUE(std::all_of(buf.begin() + 5, buf.end(),
                            [](uint8_t b) { return b == 0xEE; }));

    std::fill(buf.begin(), buf.end(), uint8_t{0xEE});
    EXPECT_EQ(TIFFReadRawStrip(tif.get(), last, buf.data(),
                               static_cast<tmsize_t>(buf.size())),
              static_cast<tmsize_t>(expected.size()));
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), buf.begin()));
    EXPECT_TRUE(
        std::all_of(buf.begin() + static_cast<std::ptrdiff_t>(expected.size()),
                    buf.end(), [](uint8_t b) { return b == 0xEE; }));
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* A strip number at or past the end fails with a diagnostic. */
TEST(StripIORaw, ReadStripOutOfRangeFails)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(fullStripBytes(c), 0xEE);
    for (uint32_t strip : {numStrips(c), 0xFFFFFFFFu})
    {
        const Mark m = mark(cap);
        EXPECT_EQ(TIFFReadRawStrip(tif.get(), strip, buf.data(), kWholeStrip),
                  -1)
            << "strip " << strip;
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Strip out of range"))
            << "strip " << strip;
        EXPECT_EQ(warningsSince(cap, m), 0u);
    }
    EXPECT_EQ(buf, std::vector<uint8_t>(fullStripBytes(c), 0xEE));
}

/*
 * TIFFWriteRawStrip writes the bytes verbatim and returns the count; for
 * uncompressed data TIFFReadEncodedStrip decodes them as the image.
 * Successive calls for the same strip append to it, as documented.
 */
TEST(StripIORaw, WriteRawAppendsAndReadsBack)
{
    const Config c = kRgbContig;
    MemoryTiff mt;
    {
        ErrorCapture cap;
        auto tif = adopt(mt.open("wb", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
        for (uint32_t s = 0; s < numStrips(c); s++)
        {
            auto buf = expectedStrip(c, s);
            /* Each strip in two pieces of unequal size. */
            const tmsize_t first = static_cast<tmsize_t>(buf.size() / 3);
            const tmsize_t rest = static_cast<tmsize_t>(buf.size()) - first;
            EXPECT_EQ(TIFFWriteRawStrip(tif.get(), s, buf.data(), first), first)
                << "strip " << s;
            EXPECT_EQ(TIFFWriteRawStrip(tif.get(), s, buf.data() + first, rest),
                      rest)
                << "strip " << s;
            EXPECT_EQ(TIFFGetStrileByteCount(tif.get(), s), buf.size())
                << "strip " << s;
        }
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    ASSERT_NO_FATAL_FAILURE(expectImage(mt, c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        EXPECT_EQ(readRaw(tif.get(), s), expectedStrip(c, s)) << "strip " << s;
    }
    EXPECT_TRUE(cap.errors().empty());
}

/* ===================================================================
 * TIFFCurrentStrip
 * =================================================================== */

/* On a write handle the current strip is the last one written. */
TEST(StripIOCurrentStrip, TracksWrites)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("wl", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), kNoStrip);
    for (uint32_t s : {2u, 0u, 1u})
    {
        auto buf = expectedStrip(c, s);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), s, buf.data(),
                                        static_cast<tmsize_t>(buf.size())),
                  static_cast<tmsize_t>(buf.size()));
        EXPECT_EQ(TIFFCurrentStrip(tif.get()), s);
    }
    auto buf = expectedStrip(c, 2);
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 2, buf.data(), 1), 1);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), 2u);
    EXPECT_TRUE(cap.errors().empty());
}

/*
 * On a read handle, TIFFReadEncodedStrip makes the strip it decodes
 * current.
 *
 * Surprise: not every read does.  For uncompressed data, a
 * TIFFReadEncodedStrip with an explicit size of at least the strip size
 * reads straight into the caller's buffer and leaves the current strip
 * unchanged, as does TIFFReadRawStrip.  Only reads through the library's
 * raw data buffer (size -1, or a short size) update it.
 */
TEST(StripIOCurrentStrip, TracksBufferedReadsOnly)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), kNoStrip);

    std::vector<uint8_t> buf(fullStripBytes(c));
    ASSERT_GT(TIFFReadEncodedStrip(tif.get(), 1, buf.data(), kWholeStrip), 0);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), 1u);

    ASSERT_GT(TIFFReadEncodedStrip(tif.get(), 2, buf.data(),
                                   static_cast<tmsize_t>(buf.size())),
              0);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), 1u);

    ASSERT_GT(TIFFReadRawStrip(tif.get(), 0, buf.data(), kWholeStrip), 0);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), 1u);

    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, buf.data(), 3), 3);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), 0u);

    ASSERT_GT(TIFFReadEncodedStrip(tif.get(), 2, buf.data(), kWholeStrip), 0);
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), 2u);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* ===================================================================
 * TIFFReadBufferSetup
 * =================================================================== */

/*
 * With a caller-supplied buffer large enough for any strip, reads work.
 * The library reads each strip's raw data into that buffer, so after a
 * buffered read it holds the strip's (here uncompressed) bytes.
 */
TEST(StripIOReadBuffer, CallerBufferIsUsed)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    /* Declared before the handle so that it outlives it. */
    std::vector<uint8_t> rawbuf(fullStripBytes(c) + 8, 0xCC);
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, 0));
    EXPECT_EQ(TIFFReadBufferSetup(tif.get(), rawbuf.data(),
                                  static_cast<tmsize_t>(rawbuf.size())),
              1);
    /* Setting up the buffer forgets the current strip. */
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), kNoStrip);
    for (uint32_t s : {1u, 0u, 2u})
    {
        ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, s));
        const auto expected = expectedStrip(c, s);
        EXPECT_TRUE(
            std::equal(expected.begin(), expected.end(), rawbuf.begin()))
            << "strip " << s;
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * With a NULL buffer the library allocates one; a size smaller than a
 * strip is fine, since the library grows its own buffer as needed.
 */
TEST(StripIOReadBuffer, LibraryBufferWorks)
{
    const Config c = kRgbSeparate;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (tmsize_t size : {tmsize_t{1}, static_cast<tmsize_t>(4096)})
    {
        EXPECT_EQ(TIFFReadBufferSetup(tif.get(), nullptr, size), 1)
            << "size " << size;
        for (uint32_t s = 0; s < numStrips(c); s++)
        {
            ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, s));
        }
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * Divergence: the documentation says a NULL buffer is allocated at "the
 * appropriate size", but a NULL buffer with size 0 fails with "Invalid
 * buffer size".  The handle is still usable: the library allocates a
 * buffer on the next read.
 */
TEST(StripIOReadBuffer, LibraryBufferOfSizeZeroFails)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    const Mark m = mark(cap);
    EXPECT_EQ(TIFFReadBufferSetup(tif.get(), nullptr, 0), 0);
    EXPECT_TRUE(anyContains(errorsSince(cap, m), "Invalid buffer size"));
    EXPECT_EQ(warningsSince(cap, m), 0u);
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, s));
    }
    EXPECT_EQ(cap.errors().size(), m.errors + 1);
}

/*
 * A NULL buffer is allocated at the size rounded up to a multiple of 1024.
 * A negative size, or one too large to round up within tmsize_t, fails
 * with "Invalid buffer size" before the old buffer is released (#1036: the
 * rounded size used to become negative, and the allocation then failed
 * with a misleading "No space" error).  The handle stays usable.
 */
TEST(StripIOReadBuffer, LibraryBufferOfUnroundableSizeFails)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (tmsize_t size :
         {tmsize_t{-1}, TIFF_TMSIZE_T_MAX - 1022, TIFF_TMSIZE_T_MAX})
    {
        const Mark m = mark(cap);
        EXPECT_EQ(TIFFReadBufferSetup(tif.get(), nullptr, size), 0)
            << "size " << size;
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Invalid buffer size"))
            << "size " << size;
        EXPECT_EQ(cap.errors().size(), m.errors + 1) << "size " << size;
    }
    const Mark m = mark(cap);
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, s));
    }
    EXPECT_EQ(cap.errors().size(), m.errors);
}

/*
 * A caller buffer smaller than a strip is not grown: a read through the
 * buffer fails with "Data buffer too small to hold strip" and zero-fills
 * the destination.
 *
 * Surprise: reads that bypass the buffer still succeed.  For uncompressed
 * data, TIFFReadEncodedStrip with an explicit size of at least the strip
 * size, and TIFFReadRawStrip, read straight into the caller's destination.
 */
TEST(StripIOReadBuffer, TooSmallCallerBuffer)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    std::vector<uint8_t> rawbuf(8, 0xCC);
    ASSERT_LT(rawbuf.size(), expectedStrip(c, numStrips(c) - 1).size());
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFReadBufferSetup(tif.get(), rawbuf.data(),
                                  static_cast<tmsize_t>(rawbuf.size())),
              1);

    const auto expected = expectedStrip(c, 1);
    std::vector<uint8_t> buf(fullStripBytes(c), 0xEE);
    Mark m = mark(cap);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 1, buf.data(), kWholeStrip), -1);
    EXPECT_TRUE(anyContains(errorsSince(cap, m),
                            "Data buffer too small to hold strip 1"));
    EXPECT_EQ(warningsSince(cap, m), 0u);
    EXPECT_EQ(buf, std::vector<uint8_t>(fullStripBytes(c), 0));
    EXPECT_EQ(TIFFCurrentStrip(tif.get()), kNoStrip);
    EXPECT_EQ(rawbuf, std::vector<uint8_t>(8, 0xCC));

    m = mark(cap);
    std::fill(buf.begin(), buf.end(), uint8_t{0xEE});
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 1, buf.data(),
                                   static_cast<tmsize_t>(buf.size())),
              static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(buf, expected);

    std::fill(buf.begin(), buf.end(), uint8_t{0xEE});
    EXPECT_EQ(TIFFReadRawStrip(tif.get(), 1, buf.data(), kWholeStrip),
              static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(buf, expected);
    EXPECT_EQ(cap.errors().size(), m.errors);
    EXPECT_EQ(warningsSince(cap, m), 0u);
}

/* ===================================================================
 * TIFFWriteBufferSetup
 * =================================================================== */

struct WriteBufferCase
{
    const char *label;
    bool caller; /* supply a caller buffer of the given size */
    tmsize_t size;
};

/*
 * For uncompressed data TIFFWriteEncodedStrip writes the caller's data
 * directly, so the write buffer is not involved: even a 4-byte caller
 * buffer (smaller than any strip) works silently.
 */
const WriteBufferCase kWriteBufferCases[] = {
    {"CallerBuffer", true, 4096},
    {"TooSmallCallerBuffer", true, 4},
    {"LibraryDefault", false, -1},
    {"LibraryExplicitSize", false, 16},
};

void PrintTo(const WriteBufferCase &w, std::ostream *os) { *os << w.label; }

class WriteBuffer : public ::testing::TestWithParam<WriteBufferCase>
{
};

TEST_P(WriteBuffer, SetupSucceedsAndImageRoundTrips)
{
    const WriteBufferCase &w = GetParam();
    const Config c = kRgbContig;
    MemoryTiff mt;
    {
        std::vector<uint8_t> rawbuf(w.caller ? static_cast<size_t>(w.size) : 0,
                                    0xCC);
        ErrorCapture cap;
        auto tif = adopt(mt.open("wl", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
        EXPECT_EQ(TIFFWriteBufferSetup(
                      tif.get(), w.caller ? rawbuf.data() : nullptr, w.size),
                  1);
        ASSERT_NO_FATAL_FAILURE(writeStrips(tif.get(), c));
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
        if (w.caller)
        {
            EXPECT_EQ(rawbuf,
                      std::vector<uint8_t>(static_cast<size_t>(w.size), 0xCC));
        }
    }
    ASSERT_NO_FATAL_FAILURE(expectImage(mt, c));
}

INSTANTIATE_TEST_SUITE_P(StripIO, WriteBuffer,
                         ::testing::ValuesIn(kWriteBufferCases),
                         [](const ::testing::TestParamInfo<WriteBufferCase> &i)
                         { return std::string(i.param.label); });

/* ===================================================================
 * TIFFSetupStrips
 * =================================================================== */

/* Whether strile is within the handle's current strip arrays. */
bool strileInArrays(TIFF *tif, uint32_t strile)
{
    int err = -1;
    (void)TIFFGetStrileOffsetWithErr(tif, strile, &err);
    return err == 0;
}

/*
 * On a fresh write handle there are no strip arrays until TIFFSetupStrips
 * (or the first write) creates them, sized from the current tags with all
 * offsets and byte counts zero.  Changing RowsPerStrip afterwards changes
 * TIFFNumberOfStrips (computed from the tags) but not the arrays;
 * calling TIFFSetupStrips again resizes them, and the image is then
 * written and read back with the new layout.
 */
TEST(StripIOSetupStrips, RecomputesArraysAfterRowsPerStripChange)
{
    Config c = kGrey;
    MemoryTiff mt;
    {
        ErrorCapture cap;
        auto tif = adopt(mt.open("wl", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
        EXPECT_FALSE(strileInArrays(tif.get(), 0));

        EXPECT_EQ(TIFFSetupStrips(tif.get()), 1);
        EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 3u);
        EXPECT_TRUE(strileInArrays(tif.get(), 2));
        EXPECT_FALSE(strileInArrays(tif.get(), 3));
        for (uint32_t s = 0; s < 3; s++)
        {
            EXPECT_EQ(TIFFGetStrileOffset(tif.get(), s), 0u);
            EXPECT_EQ(TIFFGetStrileByteCount(tif.get(), s), 0u);
        }

        c.rowsPerStrip = 2;
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, c.rowsPerStrip),
                  1);
        EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 5u);
        EXPECT_FALSE(strileInArrays(tif.get(), 3));

        EXPECT_EQ(TIFFSetupStrips(tif.get()), 1);
        EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 5u);
        EXPECT_TRUE(strileInArrays(tif.get(), 4));
        EXPECT_FALSE(strileInArrays(tif.get(), 5));

        ASSERT_NO_FATAL_FAILURE(writeStrips(tif.get(), c));
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    ASSERT_NO_FATAL_FAILURE(expectImage(mt, c));
}

/* For separate planes the arrays hold one strip per plane per band. */
TEST(StripIOSetupStrips, SeparatePlanes)
{
    const Config c = kRgbSeparate;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("wl", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
    EXPECT_EQ(TIFFSetupStrips(tif.get()), 1);
    EXPECT_TRUE(strileInArrays(tif.get(), numStrips(c) - 1));
    EXPECT_FALSE(strileInArrays(tif.get(), numStrips(c)));
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* ===================================================================
 * TIFFGetStrileOffset / TIFFGetStrileByteCount
 * =================================================================== */

struct StrileOpen
{
    const char *label;
    const char *mode;
};

/* Normal, deferred ('D') and on-demand ('O') strile loading. */
const StrileOpen kStrileOpens[] = {
    {"Normal", "r"},
    {"Deferred", "rD"},
    {"OnDemand", "rO"},
};

void PrintTo(const StrileOpen &o, std::ostream *os) { *os << o.label; }

class StrileQuery
    : public ::testing::TestWithParam<std::tuple<StrileOpen, Variant>>
{
};

/*
 * The per-strile queries agree with the StripOffsets and StripByteCounts
 * arrays and with the data in the file.  They are made before the arrays
 * are fetched, so that deferred and on-demand loading is exercised.  The
 * image has one row per strip, so there are more strips than fit in a
 * directory entry.
 */
TEST_P(StrileQuery, AgreesWithTagArrays)
{
    const StrileOpen &o = std::get<0>(GetParam());
    const Variant &v = std::get<1>(GetParam());
    Config c = kGrey;
    c.rowsPerStrip = 1;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, v.mode, c));

    ErrorCapture cap;
    auto tif = adopt(mt.open(o.mode, cap.options()));
    ASSERT_NE(tif, nullptr);
    const uint32_t n = numStrips(c);
    ASSERT_EQ(TIFFNumberOfStrips(tif.get()), n);
    std::vector<uint64_t> offsets, counts;
    for (uint32_t s = 0; s < n; s++)
    {
        int err = -1;
        offsets.push_back(TIFFGetStrileOffsetWithErr(tif.get(), s, &err));
        EXPECT_EQ(err, 0) << "strip " << s;
        err = -1;
        counts.push_back(TIFFGetStrileByteCountWithErr(tif.get(), s, &err));
        EXPECT_EQ(err, 0) << "strip " << s;
        EXPECT_EQ(TIFFGetStrileOffset(tif.get(), s), offsets.back());
        EXPECT_EQ(TIFFGetStrileByteCount(tif.get(), s), counts.back());

        const auto expected = expectedStrip(c, s);
        EXPECT_EQ(counts.back(), expected.size()) << "strip " << s;
        ASSERT_LE(offsets.back() + counts.back(), mt.data().size());
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(),
                               mt.data().begin() +
                                   static_cast<std::ptrdiff_t>(offsets.back())))
            << "strip " << s;
    }

    uint64_t *tagOffsets = nullptr;
    uint64_t *tagCounts = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_STRIPOFFSETS, &tagOffsets), 1);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_STRIPBYTECOUNTS, &tagCounts), 1);
    ASSERT_NE(tagOffsets, nullptr);
    ASSERT_NE(tagCounts, nullptr);
    EXPECT_EQ(std::vector<uint64_t>(tagOffsets, tagOffsets + n), offsets);
    EXPECT_EQ(std::vector<uint64_t>(tagCounts, tagCounts + n), counts);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * An index at or past the number of strips returns 0 and, for the WithErr
 * variants, sets *pbErr to 1.  No diagnostic is emitted.
 */
TEST_P(StrileQuery, OutOfRangeReturnsZeroWithError)
{
    const StrileOpen &o = std::get<0>(GetParam());
    const Variant &v = std::get<1>(GetParam());
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, v.mode, c));

    ErrorCapture cap;
    auto tif = adopt(mt.open(o.mode, cap.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t s : {numStrips(c), numStrips(c) + 1, 0xFFFFFFFFu})
    {
        int err = -1;
        EXPECT_EQ(TIFFGetStrileOffsetWithErr(tif.get(), s, &err), 0u);
        EXPECT_EQ(err, 1) << "strip " << s;
        err = -1;
        EXPECT_EQ(TIFFGetStrileByteCountWithErr(tif.get(), s, &err), 0u);
        EXPECT_EQ(err, 1) << "strip " << s;
        EXPECT_EQ(TIFFGetStrileOffset(tif.get(), s), 0u);
        EXPECT_EQ(TIFFGetStrileByteCount(tif.get(), s), 0u);
    }
    /* A valid index afterwards clears *pbErr. */
    int err = -1;
    EXPECT_NE(TIFFGetStrileByteCountWithErr(tif.get(), 0, &err), 0u);
    EXPECT_EQ(err, 0);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

INSTANTIATE_TEST_SUITE_P(
    StripIO, StrileQuery,
    ::testing::Combine(::testing::ValuesIn(kStrileOpens),
                       ::testing::ValuesIn(variants())),
    [](const ::testing::TestParamInfo<StrileQuery::ParamType> &info)
    {
        return std::string(std::get<0>(info.param).label) + "_" +
               std::get<1>(info.param).name;
    });

/*
 * On a write handle the queries see the arrays as they are filled in:
 * a strip's byte count becomes non-zero, and its offset is set, once it
 * has been written.
 */
TEST(StripIOStrile, WriteHandleSeesWrittenStrips)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("wl", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setImage(tif.get(), c));
    auto buf = expectedStrip(c, 1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 1, buf.data(),
                                    static_cast<tmsize_t>(buf.size())),
              static_cast<tmsize_t>(buf.size()));
    int err = -1;
    EXPECT_EQ(TIFFGetStrileByteCountWithErr(tif.get(), 1, &err), buf.size());
    EXPECT_EQ(err, 0);
    const uint64_t off = TIFFGetStrileOffset(tif.get(), 1);
    EXPECT_NE(off, 0u);
    ASSERT_LE(off + buf.size(), mt.data().size());
    EXPECT_TRUE(
        std::equal(buf.begin(), buf.end(),
                   mt.data().begin() + static_cast<std::ptrdiff_t>(off)));
    for (uint32_t s : {0u, 2u})
    {
        err = -1;
        EXPECT_EQ(TIFFGetStrileByteCountWithErr(tif.get(), s, &err), 0u);
        EXPECT_EQ(err, 0);
        EXPECT_EQ(TIFFGetStrileOffset(tif.get(), s), 0u);
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* ===================================================================
 * TIFFReadFromUserBuffer
 * =================================================================== */

/*
 * The raw bytes of each strip, handed over in caller memory, decode to
 * the same data as TIFFReadEncodedStrip.  Afterwards no strip is current,
 * and the handle's own reads still work.
 */
TEST(StripIOUserBuffer, DecodesRawStrips)
{
    const Config c = kRgbSeparate;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        auto raw = readRaw(tif.get(), s);
        ASSERT_FALSE(raw.empty());
        const auto expected = expectedStrip(c, s);
        std::vector<uint8_t> out(expected.size(), 0xEE);
        EXPECT_EQ(TIFFReadFromUserBuffer(tif.get(), s, raw.data(),
                                         static_cast<tmsize_t>(raw.size()),
                                         out.data(),
                                         static_cast<tmsize_t>(out.size())),
                  1)
            << "strip " << s;
        EXPECT_EQ(out, expected) << "strip " << s;
        EXPECT_EQ(TIFFCurrentStrip(tif.get()), kNoStrip);
        ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, s));
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * It decodes the supplied bytes, not the file's: strip 0's number with
 * strip 1's bytes yields strip 1's data.
 */
TEST(StripIOUserBuffer, DecodesSuppliedBytesNotFile)
{
    const Config c = kGrey;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    auto in = expectedStrip(c, 1);
    const auto expected = in;
    ASSERT_NE(expected, expectedStrip(c, 0));
    std::vector<uint8_t> out(expected.size(), 0xEE);
    EXPECT_EQ(TIFFReadFromUserBuffer(
                  tif.get(), 0, in.data(), static_cast<tmsize_t>(in.size()),
                  out.data(), static_cast<tmsize_t>(out.size())),
              1);
    EXPECT_EQ(out, expected);
    /* The input is unchanged (no bit reversal is needed). */
    EXPECT_EQ(in, expected);
    ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, 0));
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* ===================================================================
 * Deflate (only when the codec is configured)
 * =================================================================== */

/*
 * An encoded round trip under Adobe Deflate: the raw bytes differ from the
 * decoded data, and TIFFReadFromUserBuffer decodes them with the handle's
 * codec.
 */
TEST(StripIODeflate, EncodedRoundTripAndUserBuffer)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        GTEST_SKIP() << "Deflate codec not configured";
    }

    const Config c = kRgbContig;
    MemoryTiff mt;
    ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c, COMPRESSION_ADOBE_DEFLATE));
    ASSERT_NO_FATAL_FAILURE(expectImage(mt, c));

    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    uint16_t compression = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_COMPRESSION, &compression), 1);
    EXPECT_EQ(compression, COMPRESSION_ADOBE_DEFLATE);
    for (uint32_t s = 0; s < numStrips(c); s++)
    {
        auto raw = readRaw(tif.get(), s);
        ASSERT_FALSE(raw.empty());
        const auto expected = expectedStrip(c, s);
        EXPECT_NE(raw, expected) << "strip " << s;
        std::vector<uint8_t> out(expected.size(), 0xEE);
        EXPECT_EQ(TIFFReadFromUserBuffer(tif.get(), s, raw.data(),
                                         static_cast<tmsize_t>(raw.size()),
                                         out.data(),
                                         static_cast<tmsize_t>(out.size())),
                  1)
            << "strip " << s;
        EXPECT_EQ(out, expected) << "strip " << s;
    }
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* ===================================================================== */
/* Ported plain-C strip write-path programs (gtest consolidation batch   */
/* 5).                                                                   */
/* ===================================================================== */

/* ported from test/strip_rw.c (with the strip.c loop helpers and the one
 * live array of test_arrays.c)
 *
 * Uncompressed single-sample strip round trips for four geometries: a
 * single-line image, a single-column image, and a 37x23 image with one
 * row and with all rows per strip. */

/* The 851-byte (37*23) deterministic pattern standing in for the retired
 * test_arrays.c byte_array1. */
constexpr uint32_t kStripXSize = 37;
constexpr uint32_t kStripYSize = 23;

std::vector<uint8_t> stripPattern()
{
    std::vector<uint8_t> data(static_cast<size_t>(kStripXSize) * kStripYSize);
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = static_cast<uint8_t>(i * 7u + 3u);
    }
    return data;
}

/* The write/read/verify cycle of create_image_striped() and
 * read_image_striped(): write the array as encoded strips, reopen, check
 * the tags and compare every strip (reading with size -1). */
void stripRoundTrip(uint32_t width, uint32_t length, uint32_t rowsPerStrip)
{
    const std::vector<uint8_t> array = stripPattern();
    const tmsize_t size = (tmsize_t)array.size();
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, width), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, length), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);

        const tmsize_t stripsize = TIFFStripSize(t);
        ASSERT_NE(stripsize, 0);
        const tstrip_t nstrips = TIFFNumberOfStrips(t);
        tstrip_t strip = 0;
        for (tmsize_t offset = 0; offset < size && strip < nstrips;
             offset += stripsize, strip++)
        {
            const tmsize_t bufsize = std::min(size - offset, stripsize);
            ASSERT_EQ(TIFFWriteEncodedStrip(
                          t, strip,
                          const_cast<uint8_t *>(array.data()) + offset,
                          bufsize),
                      bufsize)
                << "strip " << strip;
        }
    }

    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    EXPECT_EQ(TIFFIsTiled(t), 0);
    uint32_t u32 = 0;
    uint16_t u16 = 0;
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &u32), 1);
    EXPECT_EQ(u32, width);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGELENGTH, &u32), 1);
    EXPECT_EQ(u32, length);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_BITSPERSAMPLE, &u16), 1);
    EXPECT_EQ(u16, 8);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_PHOTOMETRIC, &u16), 1);
    EXPECT_EQ(u16, PHOTOMETRIC_MINISBLACK);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_SAMPLESPERPIXEL, &u16), 1);
    EXPECT_EQ(u16, 1);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_ROWSPERSTRIP, &u32), 1);
    EXPECT_EQ(u32, rowsPerStrip);
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_PLANARCONFIG, &u16), 1);
    EXPECT_EQ(u16, PLANARCONFIG_CONTIG);

    const tmsize_t stripsize = TIFFStripSize(t);
    ASSERT_NE(stripsize, 0);
    const tstrip_t nstrips = TIFFNumberOfStrips(t);
    std::vector<uint8_t> buf((size_t)stripsize);
    tstrip_t strip = 0;
    for (tmsize_t offset = 0; offset < size && strip < nstrips;
         offset += stripsize, strip++)
    {
        const tmsize_t bufsize = std::min(size - offset, stripsize);
        ASSERT_EQ(TIFFReadEncodedStrip(t, strip, buf.data(), -1), bufsize)
            << "strip " << strip;
        ASSERT_EQ(memcmp(buf.data(), array.data() + offset, (size_t)bufsize), 0)
            << "wrong data read for strip " << strip;
    }
}

TEST(StripRw, RoundTripGeometries)
{
    struct Geometry
    {
        const char *name;
        uint32_t width;
        uint32_t length;
        uint32_t rowsPerStrip;
    };
    const Geometry kGeometries[] = {
        {"single line", kStripXSize * kStripYSize, 1, 1},
        {"single column", 1, kStripXSize * kStripYSize, 1},
        {"one row per strip", kStripXSize, kStripYSize, 1},
        {"all rows in one strip", kStripXSize, kStripYSize, kStripYSize},
    };
    for (const Geometry &g : kGeometries)
    {
        SCOPED_TRACE(g.name);
        ASSERT_NO_FATAL_FAILURE(
            stripRoundTrip(g.width, g.length, g.rowsPerStrip));
    }
}

/* ported from test/test_append_to_strip.c
 *
 * TIFFAppendToStrip() through TIFFWriteRawStrip() (issue #489): raw
 * one-byte writes append to the open strip, and the strip byte counts
 * come out as {5, 4} for 9 rows at 5 rows per strip. */
TEST(AppendToStrip, RawWritesAppendToTheOpenStrip)
{
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 9), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 5), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        for (int row = 0; row < 9; ++row)
        {
            char c = (char)row;
            const int strip = row < 5 ? 0 : 1;
            ASSERT_EQ(TIFFWriteRawStrip(t, (uint32_t)strip, &c, 1), 1)
                << "row " << row;
        }
    }
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    toff_t *byteCounts = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_STRIPBYTECOUNTS, &byteCounts), 1);
    ASSERT_NE(byteCounts, nullptr);
    EXPECT_EQ(byteCounts[0], 5u);
    EXPECT_EQ(byteCounts[1], 4u);
    for (int row = 0; row < 9; ++row)
    {
        char c = -1;
        ASSERT_EQ(TIFFReadScanline(tif.get(), &c, (uint32_t)row, 0), 1);
        EXPECT_EQ(c, (char)row) << "scanline " << row;
    }
}

/* ported from test/test_write_after_read_same_strip.c
 *
 * Write scanlines of a strip, read that strip back, then write to it
 * again on the same handle.  Reading tears down the encoder state of the
 * WebP, ZSTD, Deflate, LZMA and LERC codecs.  The second write used to
 * crash or hit an assertion, and then failed cleanly; since #955,
 * TIFFWriteScanline() starts the strip again after a read, so rewriting
 * the strip works and the new rows read back. */
struct WarsCodec
{
    uint16_t compression;
    const char *name;
};

/* One parameter instance per codec, so a codec missing from the build
 * reports SKIPPED instead of silently passing. */
class WriteAfterReadSameStrip : public ::testing::TestWithParam<WarsCodec>
{
};

TEST_P(WriteAfterReadSameStrip, SecondWriteRestartsTheStrip)
{
    constexpr int kW = 16;
    constexpr int kH = 16;
    constexpr int kRps = 8;
    constexpr int kSpp = 4;
    const WarsCodec &c = GetParam();
    if (!TIFFIsCODECConfigured(c.compression))
    {
        GTEST_SKIP() << c.name << " codec not configured";
    }
    MemoryTiff mem;
    ErrorCapture cap;
    unsigned char line[kW * kSpp];
    unsigned char strip[kW * kRps * kSpp];
    TiffPtr tif = adopt(mem.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kW), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kH), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, kSpp), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kRps), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, c.compression), 1);
    if (c.compression == COMPRESSION_WEBP)
    {
        /* Lossless, so that the rows read back exactly. */
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_WEBP_LOSSLESS, 1), 1);
    }
    memset(line, 0xAB, sizeof(line));
    /* Strip 0, then strip 1 in full: starting strip 1 flushes strip
     * 0, and the read below flushes strip 1 (LERC can only encode a
     * complete strip). */
    for (int row = 0; row < kH; row++)
    {
        ASSERT_EQ(TIFFWriteScanline(t, line, (uint32_t)row, 0), 1)
            << "row " << row;
    }
    ASSERT_EQ(TIFFReadEncodedStrip(t, 0, strip, sizeof(strip)),
              (tmsize_t)sizeof(strip));
    /* Used to crash (NULL buffer) or hit an assertion. */
    for (int row = 0; row < kRps; row++)
    {
        memset(line, 0x10 + row, sizeof(line));
        ASSERT_EQ(TIFFWriteScanline(t, line, (uint32_t)row, 0), 1)
            << "row " << row;
    }
    tif.reset();
    EXPECT_TRUE(cap.errors().empty()) << cap.errors()[0];
    tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (int row = 0; row < kRps; row++)
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), line, (uint32_t)row, 0), 1)
            << "row " << row;
        EXPECT_EQ(line[0], 0x10 + row) << "row " << row;
        EXPECT_EQ(line[sizeof(line) - 1], 0x10 + row) << "row " << row;
    }
}

INSTANTIATE_TEST_SUITE_P(Codecs, WriteAfterReadSameStrip,
                         ::testing::Values(WarsCodec{COMPRESSION_WEBP, "WebP"},
                                           WarsCodec{COMPRESSION_ZSTD, "ZSTD"},
                                           WarsCodec{COMPRESSION_ADOBE_DEFLATE,
                                                     "Deflate"},
                                           WarsCodec{COMPRESSION_LZMA, "LZMA"},
                                           WarsCodec{COMPRESSION_LERC, "LERC"}),
                         [](const ::testing::TestParamInfo<WarsCodec> &info)
                         { return std::string(info.param.name); });

/* ported from test/test_mixed_read_write.c
 *
 * TIFFReadScanline() after TIFFWriteScanline() on an "r+" handle: the
 * write leaves its strip pending in the raw buffer, the next strip read
 * is larger than that buffer and reallocates it, and the pending strip
 * must be written out first - both when the read succeeds and when it
 * fails because the file is truncated. */

namespace
{

constexpr int kMixedWidth = 16384;

/* Patch the second StripByteCounts value in the classic IFD to 60000, so
 * that the second strip extends past the end of the file. */
void truncateSecondStrip(std::vector<uint8_t> &data, uint64_t diroff)
{
    const bool bigEndian = data[0] == 'M';
    auto get16 = [&](size_t off)
    {
        return bigEndian ? (uint16_t)((data[off] << 8) | data[off + 1])
                         : (uint16_t)((data[off + 1] << 8) | data[off]);
    };
    auto get32 = [&](size_t off)
    {
        return bigEndian
                   ? ((uint32_t)data[off] << 24 |
                      (uint32_t)data[off + 1] << 16 |
                      (uint32_t)data[off + 2] << 8 | (uint32_t)data[off + 3])
                   : ((uint32_t)data[off + 3] << 24 |
                      (uint32_t)data[off + 2] << 16 |
                      (uint32_t)data[off + 1] << 8 | (uint32_t)data[off]);
    };
    auto put32 = [&](size_t off, uint32_t v)
    {
        if (bigEndian)
        {
            data[off] = (uint8_t)(v >> 24);
            data[off + 1] = (uint8_t)(v >> 16);
            data[off + 2] = (uint8_t)(v >> 8);
            data[off + 3] = (uint8_t)v;
        }
        else
        {
            data[off] = (uint8_t)v;
            data[off + 1] = (uint8_t)(v >> 8);
            data[off + 2] = (uint8_t)(v >> 16);
            data[off + 3] = (uint8_t)(v >> 24);
        }
    };
    const uint16_t count = get16((size_t)diroff);
    for (uint16_t i = 0; i < count; i++)
    {
        const size_t entry = (size_t)diroff + 2 + (size_t)i * 12;
        if (get16(entry) != TIFFTAG_STRIPBYTECOUNTS)
        {
            continue;
        }
        ASSERT_EQ(get16(entry + 2), TIFF_LONG);
        const uint32_t offset = get32(entry + 8);
        put32(offset + 4, 60000);
        return;
    }
    FAIL() << "StripByteCounts entry not found";
}

void runMixedReadWrite(bool truncated)
{
    std::vector<uint8_t> row0(kMixedWidth, 0x20);
    std::vector<uint8_t> newRow0(kMixedWidth, 0xA5);
    std::vector<uint8_t> row1(kMixedWidth);
    std::vector<uint8_t> buf(kMixedWidth);
    uint32_t seed = 1;
    /* Random data does not compress, so the encoded second strip is
     * larger than the raw buffer TIFFWriteScanline() sets up. */
    for (int i = 0; i < kMixedWidth; i++)
    {
        seed = static_cast<uint32_t>(uint64_t{seed} * 1664525U + 1013904223U);
        row1[(size_t)i] = (uint8_t)(seed >> 24);
    }

    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kMixedWidth), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW), 1);
        ASSERT_EQ(TIFFWriteScanline(t, row0.data(), 0, 0), 1);
        ASSERT_EQ(TIFFWriteScanline(t, row1.data(), 1, 0), 1);
    }

    if (truncated)
    {
        uint64_t diroff;
        {
            TiffPtr tif = adopt(mem.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            diroff = TIFFCurrentDirOffset(tif.get());
        }
        ASSERT_NO_FATAL_FAILURE(truncateSecondStrip(mem.data(), diroff));
    }

    {
        TiffPtr tif = adopt(mem.open("r+", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFWriteScanline(t, newRow0.data(), 0, 0), 1);
        if (truncated)
        {
            EXPECT_EQ(TIFFReadScanline(t, buf.data(), 1, 0), -1)
                << "the truncated second strip should not read";
        }
        else
        {
            ASSERT_EQ(TIFFReadScanline(t, buf.data(), 1, 0), 1);
            EXPECT_EQ(memcmp(buf.data(), row1.data(), kMixedWidth), 0)
                << "row 1 has unexpected content";
        }
    }

    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFReadScanline(tif.get(), buf.data(), 0, 0), 1);
    EXPECT_EQ(memcmp(buf.data(), newRow0.data(), kMixedWidth), 0)
        << "the pending strip 0 was not written out";
}

} // namespace

TEST(MixedReadWrite, PendingStripIsFlushedBeforeTheRead)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    {
        SCOPED_TRACE("truncated");
        ASSERT_NO_FATAL_FAILURE(runMixedReadWrite(true));
    }
    SCOPED_TRACE("intact");
    ASSERT_NO_FATAL_FAILURE(runMixedReadWrite(false));
}

/* Issue #988: TIFFReadBufferSetup() and TIFFReadFromUserBuffer() replace or
 * borrow the raw data buffer without going through TIFFCheckRead(), so they
 * must flush a pending TIFFWriteScanline() themselves.  Without the flush,
 * LZW's postencode at close wrote into the freed buffer (a use-after-free
 * under ASan), and with either codec the pending row was lost. */

namespace
{

constexpr int kPendingWidth = 256;

enum class PendingCall
{
    ReadBufferSetup,
    ReadFromUserBuffer
};

void runPendingWrite(uint16_t compression, PendingCall call)
{
    std::vector<uint8_t> row0(kPendingWidth, 0x10);
    std::vector<uint8_t> row1(kPendingWidth, 0x20);
    const std::vector<uint8_t> newRow0(kPendingWidth, 0xA5);

    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kPendingWidth), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, compression), 1);
        ASSERT_EQ(TIFFWriteScanline(t, row0.data(), 0, 0), 1);
        ASSERT_EQ(TIFFWriteScanline(t, row1.data(), 1, 0), 1);
    }

    /* The raw bytes of strip 1, for TIFFReadFromUserBuffer(). */
    std::vector<uint8_t> raw1;
    {
        TiffPtr tif = adopt(mem.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        const uint64_t count = TIFFGetStrileByteCount(tif.get(), 1);
        ASSERT_GT(count, 0u);
        raw1.resize((size_t)count);
        ASSERT_EQ(
            TIFFReadRawStrip(tif.get(), 1, raw1.data(), (tmsize_t)raw1.size()),
            (tmsize_t)raw1.size());
    }

    {
        TiffPtr tif = adopt(mem.open("r+", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        /* Stays pending in the raw buffer until the strip is flushed. */
        ASSERT_EQ(
            TIFFWriteScanline(t, const_cast<uint8_t *>(newRow0.data()), 0, 0),
            1);
        if (call == PendingCall::ReadBufferSetup)
        {
            ASSERT_EQ(TIFFReadBufferSetup(t, nullptr, 64 * 1024), 1);
        }
        else
        {
            std::vector<uint8_t> out(kPendingWidth, 0);
            ASSERT_EQ(TIFFReadFromUserBuffer(t, 1, raw1.data(),
                                             (tmsize_t)raw1.size(), out.data(),
                                             (tmsize_t)out.size()),
                      1);
            EXPECT_EQ(out, row1) << "strip 1 decoded wrongly";
        }
        EXPECT_EQ(TIFFFlush(t), 1);
    }
    EXPECT_TRUE(cap.errors().empty())
        << "unexpected error: " << cap.errors()[0];

    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(kPendingWidth, 0);
    ASSERT_EQ(TIFFReadScanline(tif.get(), buf.data(), 0, 0), 1);
    EXPECT_EQ(buf, newRow0) << "the pending row 0 was not written out";
    ASSERT_EQ(TIFFReadScanline(tif.get(), buf.data(), 1, 0), 1);
    EXPECT_EQ(buf, row1) << "row 1 was changed";
}

} // namespace

TEST(MixedReadWrite, BufferCallsFlushThePendingWrite)
{
    std::vector<uint16_t> schemes = {COMPRESSION_NONE};
    if (TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        schemes.push_back(COMPRESSION_LZW);
    }
    for (const uint16_t scheme : schemes)
    {
        SCOPED_TRACE(scheme == COMPRESSION_LZW ? "LZW" : "none");
        {
            SCOPED_TRACE("TIFFReadBufferSetup");
            ASSERT_NO_FATAL_FAILURE(
                runPendingWrite(scheme, PendingCall::ReadBufferSetup));
        }
        SCOPED_TRACE("TIFFReadFromUserBuffer");
        ASSERT_NO_FATAL_FAILURE(
            runPendingWrite(scheme, PendingCall::ReadFromUserBuffer));
    }
}

/* ported from test/test_write_buffer_size.c
 *
 * Caller-supplied raw data buffers for TIFFWriteBufferSetup().  The setup
 * refuses a size of zero or less, other than -1 (the library default).
 * LZW refuses a buffer of fewer than 5 bytes when it starts a strip, and
 * the refused write must not touch memory past the buffer.  LZW with 5
 * bytes or more, and ZIP with a 1-byte buffer, give the same file as the
 * library default buffer. */

namespace
{

constexpr int kWbWidth = 4096;
constexpr int kWbLength = 16;
constexpr int kWbGuard = 16;

std::vector<uint8_t> writeBufferImage()
{
    std::vector<uint8_t> image((size_t)kWbWidth * kWbLength);
    uint32_t x = 12345u;
    for (size_t i = 0; i < image.size(); i++)
    {
        x = static_cast<uint32_t>(uint64_t{x} * 1103515245u + 12345u);
        image[i] = (uint8_t)(x >> 16);
    }
    return image;
}

/* Writes the test image; with useDefault the library allocates the raw
 * buffer, otherwise a bufsize-byte caller buffer with guard bytes is
 * installed.  Sets *writeOk and *guardOk. */
void writeBufferedImage(MemoryTiff &mem, uint16_t compression, bool useDefault,
                        tmsize_t bufsize, bool *writeOk, bool *guardOk)
{
    const std::vector<uint8_t> image = writeBufferImage();
    *writeOk = true;
    *guardOk = true;
    ErrorCapture cap;
    std::vector<uint8_t> raw;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, (uint32_t)kWbWidth);
        TIFFSetField(t, TIFFTAG_IMAGELENGTH, (uint32_t)kWbLength);
        TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, (uint16_t)1);
        TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, (uint16_t)8);
        TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
        TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, (uint32_t)kWbLength);
        TIFFSetField(t, TIFFTAG_COMPRESSION, compression);
        if (!useDefault)
        {
            raw.resize((size_t)bufsize + kWbGuard);
            memset(raw.data() + bufsize, 0xA5, kWbGuard);
            if (!TIFFWriteBufferSetup(t, raw.data(), bufsize))
            {
                *writeOk = false;
            }
        }
        for (uint32_t row = 0; *writeOk && row < kWbLength; row++)
        {
            if (TIFFWriteScanline(t,
                                  const_cast<uint8_t *>(image.data()) +
                                      (size_t)row * kWbWidth,
                                  row, 0) < 0)
            {
                *writeOk = false;
            }
        }
    }
    if (!raw.empty())
    {
        for (int i = 0; i < kWbGuard; i++)
        {
            if (raw[(size_t)bufsize + (size_t)i] != 0xA5)
            {
                *guardOk = false;
            }
        }
    }
}

} // namespace

TEST(WriteBufferSize, NonPositiveSizesAreRefused)
{
    for (const tmsize_t bad : {(tmsize_t)0, (tmsize_t)-2})
    {
        SCOPED_TRACE((long)bad);
        MemoryTiff mem;
        ErrorCapture cap;
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        unsigned char buf[16];
        EXPECT_EQ(TIFFWriteBufferSetup(tif.get(), buf, bad), 0)
            << "TIFFWriteBufferSetup accepted size " << (long)bad;
    }
}

TEST(WriteBufferSize, LzwRefusesTinyBuffersWithoutOverrun)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    for (const tmsize_t size : {1, 2, 3, 4})
    {
        SCOPED_TRACE((long)size);
        MemoryTiff mem;
        bool writeOk = false;
        bool guardOk = false;
        ASSERT_NO_FATAL_FAILURE(writeBufferedImage(mem, COMPRESSION_LZW, false,
                                                   size, &writeOk, &guardOk));
        EXPECT_FALSE(writeOk)
            << "LZW accepted a " << (long)size << "-byte raw buffer";
        EXPECT_TRUE(guardOk) << "the refused write overran the buffer";
    }
}

TEST(WriteBufferSize, LzwMatchesTheDefaultBuffer)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    MemoryTiff ref;
    bool writeOk = false;
    bool guardOk = false;
    ASSERT_NO_FATAL_FAILURE(
        writeBufferedImage(ref, COMPRESSION_LZW, true, 0, &writeOk, &guardOk));
    ASSERT_TRUE(writeOk);
    for (const tmsize_t size : {5, 8, 4096})
    {
        SCOPED_TRACE((long)size);
        MemoryTiff mem;
        ASSERT_NO_FATAL_FAILURE(writeBufferedImage(mem, COMPRESSION_LZW, false,
                                                   size, &writeOk, &guardOk));
        EXPECT_TRUE(writeOk);
        EXPECT_TRUE(guardOk);
        EXPECT_EQ(mem.data(), ref.data())
            << "the file differs from the default-buffer output";
    }
}

TEST(WriteBufferSize, ZipMatchesTheDefaultBufferWithOneByte)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        GTEST_SKIP() << "Deflate codec not configured";
    }
    MemoryTiff ref;
    bool writeOk = false;
    bool guardOk = false;
    ASSERT_NO_FATAL_FAILURE(writeBufferedImage(ref, COMPRESSION_ADOBE_DEFLATE,
                                               true, 0, &writeOk, &guardOk));
    ASSERT_TRUE(writeOk);
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeBufferedImage(mem, COMPRESSION_ADOBE_DEFLATE,
                                               false, 1, &writeOk, &guardOk));
    EXPECT_TRUE(writeOk);
    EXPECT_TRUE(guardOk);
    EXPECT_EQ(mem.data(), ref.data())
        << "the file differs from the default-buffer output";
}

/* ported from test/test_read_buffer_setup.c
 *
 * TIFFReadBufferSetup() between two TIFFReadScanline() calls on the same
 * strip makes the next read load the strip into the new buffer, and a
 * failed setup leaves the handle without a buffer but owning the next
 * one.  The tif_rawdata/tif_rawdatasize/TIFF_MYBUFFER reads fall under
 * the internal-header ruling. */

namespace
{

constexpr int kRbWidth = 8;
constexpr int kRbHeight = 4;

void writeReadBufferFile(MemoryTiff &mem, ErrorCapture &cap)
{
    TiffPtr tif = adopt(mem.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kRbWidth);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, kRbHeight);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kRbHeight);
    unsigned char row[kRbWidth];
    for (uint32_t y = 0; y < kRbHeight; y++)
    {
        for (int i = 0; i < kRbWidth; i++)
        {
            row[i] = (unsigned char)(y * kRbWidth + (uint32_t)i);
        }
        ASSERT_EQ(TIFFWriteScanline(t, row, y, 0), 1) << "row " << y;
    }
}

::testing::AssertionResult rowReadsBack(TIFF *tif, uint32_t row)
{
    unsigned char buf[kRbWidth];
    if (TIFFReadScanline(tif, buf, row, 0) != 1)
    {
        return ::testing::AssertionFailure()
               << "reading row " << row << " failed";
    }
    for (int i = 0; i < kRbWidth; i++)
    {
        if (buf[i] != (unsigned char)(row * kRbWidth + (uint32_t)i))
        {
            return ::testing::AssertionFailure() << "wrong data in row " << row;
        }
    }
    return ::testing::AssertionSuccess();
}

} // namespace

TEST(ReadBufferSetup, ReplacementBuffersAreUsedByTheNextRead)
{
    MemoryTiff mem;
    ErrorCapture cap;
    ASSERT_NO_FATAL_FAILURE(writeReadBufferFile(mem, cap));

    static unsigned char userBuffer[16384];
    /* "m": no memory mapping, so the strip is read into tif_rawdata. */
    TiffPtr tif = adopt(mem.open("rm", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    EXPECT_TRUE(rowReadsBack(t, 0));

    /* Library-owned buffer. */
    ASSERT_EQ(TIFFReadBufferSetup(t, nullptr, kRbWidth * kRbHeight), 1);
    EXPECT_TRUE(rowReadsBack(t, 1));

    /* A rejected replacement frees the owned buffer and returns 0. */
    EXPECT_EQ(TIFFReadBufferSetup(t, nullptr, 0), 0);
    EXPECT_TRUE(rowReadsBack(t, 2));

    /* A caller-supplied buffer: the strip must be loaded into it. */
    ASSERT_EQ(TIFFReadBufferSetup(t, userBuffer, sizeof(userBuffer)), 1);
    EXPECT_TRUE(rowReadsBack(t, 3));
    for (int i = 0; i < kRbWidth * kRbHeight; i++)
    {
        ASSERT_EQ(userBuffer[i], (unsigned char)i)
            << "the strip was not loaded into the user buffer";
    }
}

TEST(ReadBufferSetup, FailedSetupLeavesTheHandleOwningTheNextBuffer)
{
    MemoryTiff mem;
    {
        ErrorCapture cap;
        ASSERT_NO_FATAL_FAILURE(writeReadBufferFile(mem, cap));
    }

    static unsigned char userBuffer[16384];
    ErrorCapture cap;
    /* Small enough to refuse a 1 MiB buffer, large enough for the
     * strip. */
    TIFFOpenOptionsSetMaxSingleMemAlloc(cap.options(), 4096);
    TiffPtr tif = adopt(mem.open("rm", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();

    ASSERT_EQ(TIFFReadBufferSetup(t, userBuffer, sizeof(userBuffer)), 1);
    EXPECT_TRUE(rowReadsBack(t, 0));

    const size_t errorsBefore = cap.errors().size();
    EXPECT_EQ(TIFFReadBufferSetup(t, nullptr, 1 << 20), 0)
        << "a buffer over the memory limit was accepted";
    EXPECT_GT(cap.errors().size(), errorsBefore)
        << "the failed TIFFReadBufferSetup reported no error";
    /* The user buffer is dropped and a later read has to allocate. */
    EXPECT_EQ(t->tif_rawdata, nullptr);
    EXPECT_EQ(t->tif_rawdatasize, 0);
    EXPECT_NE(t->tif_flags & TIFF_MYBUFFER, 0u);

    const size_t errorsAfterSetup = cap.errors().size();
    EXPECT_TRUE(rowReadsBack(t, 1));
    /* A size of -1 skips the direct read of uncompressed data into buf,
     * so the strip is loaded into the raw data buffer. */
    unsigned char buf[kRbWidth * kRbHeight];
    memset(buf, 0, sizeof(buf));
    ASSERT_EQ(TIFFReadEncodedStrip(t, 0, buf, (tmsize_t)-1),
              (tmsize_t)sizeof(buf));
    for (int i = 0; i < kRbWidth * kRbHeight; i++)
    {
        ASSERT_EQ(buf[i], (unsigned char)i);
    }
    EXPECT_NE(t->tif_rawdata, userBuffer)
        << "the strip was loaded into the dropped user buffer";
    EXPECT_EQ(cap.errors().size(), errorsAfterSetup)
        << "reading after the failed setup reported an error";
}

/* ===================================================================== */
/* Ported plain-C user-buffer and postdecode read programs (gtest        */
/* consolidation batch 5).                                               */
/* ===================================================================== */

/* ported from test/read_from_user_buffer.c
 *
 * TIFFReadFromUserBuffer() decodes from caller-owned input, and must not
 * leave subsequent normal reads dependent on that temporary buffer. */
TEST(ReadFromUserBuffer, StaleInputBufferIsNotReused)
{
    /* Not const: TIFFWriteEncodedStrip() may byte-swap the caller's buffer. */
    uint8_t pixels[8] = {0x11, 0x12, 0x13, 0x14, 0x21, 0x22, 0x23, 0x24};
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 4), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 2), 1);
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, pixels, (tmsize_t)sizeof(pixels)),
                  (tmsize_t)sizeof(pixels));
    }

    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();

    /* Decode only the first half of the caller-owned input; the decoder
     * leaves its raw cursor at inbuf + 4. */
    uint8_t inbuf[8] = {0xA1, 0xA2, 0xA3, 0xA4, 0xB1, 0xB2, 0xB3, 0xB4};
    uint8_t partial[4] = {0};
    ASSERT_EQ(TIFFReadFromUserBuffer(t, 0, inbuf, sizeof(inbuf), partial,
                                     sizeof(partial)),
              1);
    const uint8_t kExpectedPartial[4] = {0xA1, 0xA2, 0xA3, 0xA4};
    EXPECT_EQ(memcmp(partial, kExpectedPartial, sizeof(partial)), 0);

    /* Overwrite the remaining caller-owned input: the next normal read
     * must come from the file, not from the stale temporary buffer. */
    memset(inbuf + 4, 0xCC, 4);
    uint8_t row[4] = {0};
    ASSERT_EQ(TIFFReadScanline(t, row, 0, 0), 1);
    const uint8_t kExpectedRow[4] = {0x11, 0x12, 0x13, 0x14};
    EXPECT_EQ(memcmp(row, kExpectedRow, sizeof(row)), 0)
        << "the read reused TIFFReadFromUserBuffer() state";
}

/* ported from test/test_user_buffer_decode_failure.c
 *
 * TIFFReadFromUserBuffer() reports a failed decode in the same cases as
 * TIFFReadEncodedStrip().  The compressed data of a CCITT fax strip or
 * tile is cut at every length; TIFFReadEncodedStrip() on a file holding
 * the cut data is the reference, and TIFFReadFromUserBuffer(),
 * TIFFReadEncodedTile() and TIFFReadRGBATileExt() must agree with it at
 * every cut.  Every read uses a newly opened file: for cut data the 2D
 * decoder's result can depend on an earlier decode on the same handle. */

namespace
{

constexpr int kUdfWidth = 64;
constexpr int kUdfHeight = 32;
constexpr int kUdfDecodedSize = (kUdfWidth / 8) * kUdfHeight;

struct FaxCase
{
    const char *name;
    uint16_t compression;
    uint32_t group3options;
};

constexpr FaxCase kFaxCases[] = {
    {"G4", COMPRESSION_CCITTFAX4, 0},
    {"G3 1D", COMPRESSION_CCITTFAX3, 0},
    {"G3 2D", COMPRESSION_CCITTFAX3, GROUP3OPT_2DENCODING},
    {"RLE", COMPRESSION_CCITTRLE, 0},
};

/* Runs of black and white of varying length, and some mixed bytes. */
void fillFaxImage(unsigned char *data)
{
    uint32_t state = 12345;
    for (int i = 0; i < kUdfDecodedSize; i++)
    {
        state = static_cast<uint32_t>(uint64_t{state} * 1664525u + 1013904223u);
        if ((state & 0x300) != 0)
        {
            data[i] = (state & 0x400) ? 0xFF : 0x00;
        }
        else
        {
            data[i] = (unsigned char)(state >> 24);
        }
    }
}

TiffPtr createFaxFile(MemoryTiff &mem, ErrorCapture &cap, const FaxCase &tc,
                      bool tiled)
{
    TiffPtr tif = adopt(mem.open("w", cap.options()));
    EXPECT_NE(tif, nullptr);
    if (!tif)
    {
        return tif;
    }
    TIFF *t = tif.get();
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kUdfWidth), 1);
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kUdfHeight), 1);
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 1), 1);
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE), 1);
    EXPECT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, tc.compression), 1);
    if (tc.group3options)
    {
        EXPECT_EQ(TIFFSetField(t, TIFFTAG_GROUP3OPTIONS, tc.group3options), 1);
    }
    if (tiled)
    {
        EXPECT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, kUdfWidth), 1);
        EXPECT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, kUdfHeight), 1);
    }
    else
    {
        EXPECT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kUdfHeight), 1);
    }
    return tif;
}

/* Writes the first `keep` bytes of raw as the only strip of a file and
 * reads it back with TIFFReadEncodedStrip(): 1 on success, 0 on failure. */
int readCutAsStrip(const FaxCase &tc, unsigned char *raw, tmsize_t keep,
                   ErrorCapture &cap)
{
    MemoryTiff mem;
    {
        TiffPtr tif = createFaxFile(mem, cap, tc, false);
        if (!tif)
        {
            return -1;
        }
        if (TIFFWriteRawStrip(tif.get(), 0, raw, keep) != keep)
        {
            return -1;
        }
    }
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    if (!tif)
    {
        return -1;
    }
    unsigned char decoded[kUdfDecodedSize];
    const tmsize_t ret =
        TIFFReadEncodedStrip(tif.get(), 0, decoded, kUdfDecodedSize);
    return ret < 0 ? 0 : 1;
}

/* The same cut as the only tile, read with TIFFReadEncodedTile() and
 * TIFFReadRGBATileExt(). */
int readCutAsTile(const FaxCase &tc, unsigned char *raw, tmsize_t keep,
                  ErrorCapture &cap, int *encoded, int *rgba)
{
    MemoryTiff mem;
    {
        TiffPtr tif = createFaxFile(mem, cap, tc, true);
        if (!tif)
        {
            return -1;
        }
        if (TIFFWriteRawTile(tif.get(), 0, raw, keep) != keep)
        {
            return -1;
        }
    }
    {
        TiffPtr tif = adopt(mem.open("r", cap.options()));
        if (!tif)
        {
            return -1;
        }
        unsigned char decoded[kUdfDecodedSize];
        *encoded =
            TIFFReadEncodedTile(tif.get(), 0, decoded, kUdfDecodedSize) < 0 ? 0
                                                                            : 1;
    }
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    if (!tif)
    {
        return -1;
    }
    /* stop_on_error, so that a failed decode is reported as a zero return
     * and can be compared with the reference. */
    std::vector<uint32_t> raster((size_t)kUdfWidth * kUdfHeight);
    *rgba = TIFFReadRGBATileExt(tif.get(), 0, 0, raster.data(), 1) ? 1 : 0;
    return 0;
}

/* Returns the number of cuts the reference rejected and adds the tile
 * rejections to *tileRejected; fails the test on any mismatch. */
void runFaxLayout(const FaxCase &tc, bool tiled, int *rejected,
                  int *tileRejected)
{
    SCOPED_TRACE(tiled ? "tile" : "strip");
    ErrorCapture cap;
    unsigned char image[kUdfDecodedSize];
    unsigned char decoded[kUdfDecodedSize];
    fillFaxImage(image);

    MemoryTiff full;
    {
        TiffPtr tif = createFaxFile(full, cap, tc, tiled);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(
            tiled ? TIFFWriteEncodedTile(tif.get(), 0, image, kUdfDecodedSize)
                  : TIFFWriteEncodedStrip(tif.get(), 0, image, kUdfDecodedSize),
            kUdfDecodedSize);
    }

    tmsize_t rawsize;
    std::vector<unsigned char> raw;
    {
        TiffPtr tif = adopt(full.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        rawsize = (tmsize_t)TIFFGetStrileByteCount(tif.get(), 0);
        raw.resize((size_t)rawsize);
        ASSERT_EQ(tiled ? TIFFReadRawTile(tif.get(), 0, raw.data(), rawsize)
                        : TIFFReadRawStrip(tif.get(), 0, raw.data(), rawsize),
                  rawsize);

        /* The intact data has to decode to the image that was written. */
        memset(decoded, 0xAA, sizeof(decoded));
        ASSERT_EQ(TIFFReadFromUserBuffer(tif.get(), 0, raw.data(), rawsize,
                                         decoded, kUdfDecodedSize),
                  1);
        ASSERT_EQ(memcmp(decoded, image, kUdfDecodedSize), 0);
    }

    for (tmsize_t keep = 1; keep < rawsize; keep++)
    {
        const int reference = readCutAsStrip(tc, raw.data(), keep, cap);
        int encodedTile = -1;
        int rgbaTile = -1;
        ASSERT_GE(reference, 0) << "cut " << keep << ": setup failed";
        ASSERT_EQ(
            readCutAsTile(tc, raw.data(), keep, cap, &encodedTile, &rgbaTile),
            0)
            << "cut " << keep << ": tile setup failed";

        /* The intact file only supplies the tags here. */
        int fromBuffer;
        {
            TiffPtr tif = adopt(full.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            fromBuffer = TIFFReadFromUserBuffer(tif.get(), 0, raw.data(), keep,
                                                decoded, kUdfDecodedSize);
        }

        if (!reference)
        {
            (*rejected)++;
        }
        ASSERT_EQ(fromBuffer != 0, reference != 0)
            << "cut to " << keep << " of " << rawsize
            << " bytes: TIFFReadFromUserBuffer() disagrees with "
               "TIFFReadEncodedStrip()";
        if (!encodedTile)
        {
            (*tileRejected)++;
        }
        ASSERT_EQ(encodedTile, reference)
            << "cut to " << keep << " of " << rawsize
            << " bytes: TIFFReadEncodedTile() disagrees";
        ASSERT_EQ(rgbaTile, reference)
            << "cut to " << keep << " of " << rawsize
            << " bytes: TIFFReadRGBATileExt() disagrees";
    }
}

} // namespace

TEST(UserBufferDecodeFailure, AgreesWithTheEncodedReadsAtEveryCut)
{
    bool tested = false;
    int rejected = 0;
    int tileRejected = 0;
    for (const FaxCase &tc : kFaxCases)
    {
        if (!TIFFIsCODECConfigured(tc.compression))
        {
            continue;
        }
        tested = true;
        SCOPED_TRACE(tc.name);
        for (const bool tiled : {false, true})
        {
            ASSERT_NO_FATAL_FAILURE(
                runFaxLayout(tc, tiled, &rejected, &tileRejected));
        }
    }
    if (!tested)
    {
        GTEST_SKIP() << "no CCITT codec configured";
    }
    /* Without a failing decode the comparisons above say nothing. */
    EXPECT_GT(rejected, 0) << "no cut made a decoder fail";
    EXPECT_GT(tileRejected, 0) << "no cut made TIFFReadEncodedTile() fail";
}

/* ported from test/test_user_buffer_input_size.c
 *
 * TIFFReadFromUserBuffer() must reject a nonpositive input size (it used
 * to decode with the byte count declared in the file, reading beyond the
 * caller's input).  A rejected call must not write to the output buffer
 * and must leave the handle usable, on "r" and unmapped "rm" handles. */

namespace
{

constexpr uint8_t kUbisFill = 0xAA;
constexpr int kUbisTileSize = 16;

/* TIFFReadFromUserBuffer() with insize 0 and -1 must return 0 and leave
 * the output untouched. */
void expectNonPositiveInputRejected(TIFF *tif)
{
    for (const tmsize_t insize : {(tmsize_t)0, (tmsize_t)-1})
    {
        unsigned char input[64] = {0};
        unsigned char output[64];
        memset(output, kUbisFill, sizeof(output));
        EXPECT_EQ(TIFFReadFromUserBuffer(tif, 0, input, insize, output,
                                         sizeof(output)),
                  0)
            << "insize " << (long)insize << " was accepted";
        for (size_t j = 0; j < sizeof(output); j++)
        {
            ASSERT_EQ(output[j], kUbisFill)
                << "insize " << (long)insize
                << " wrote to the output buffer at " << j;
        }
    }
}

unsigned char ubisTilePixel(uint32_t tile, uint32_t i)
{
    return (unsigned char)(tile * 64 + i * 7);
}

} // namespace

TEST(UserBufferInputSize, StrippedFileRejectsNonPositiveSizes)
{
    for (const char *mode : {"r", "rm"})
    {
        SCOPED_TRACE(mode);
        ErrorCapture cap;
        TiffPtr tif = adopt(
            TIFFOpenExt(tifftest::imagePath("minisblack-1c-8b.tiff").c_str(),
                        mode, cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        const tmsize_t stripsize = TIFFStripSize(t);
        std::vector<unsigned char> expected((size_t)stripsize);
        {
            ErrorCapture refCap;
            TiffPtr ref = adopt(TIFFOpenExt(
                tifftest::imagePath("minisblack-1c-8b.tiff").c_str(), "r",
                refCap.options()));
            ASSERT_NE(ref, nullptr);
            ASSERT_EQ(
                TIFFReadEncodedStrip(ref.get(), 0, expected.data(), stripsize),
                stripsize);
        }
        /* Pass 0 starts on the newly opened handle, pass 1 after a read.
         * The reads pass size -1, which bypasses the direct read of
         * uncompressed data, so the data goes through the raw buffer. */
        std::vector<unsigned char> buf((size_t)stripsize);
        for (int pass = 0; pass < 2; pass++)
        {
            SCOPED_TRACE(pass);
            ASSERT_NO_FATAL_FAILURE(expectNonPositiveInputRejected(t));
            memset(buf.data(), 0, (size_t)stripsize);
            ASSERT_EQ(TIFFReadEncodedStrip(t, 0, buf.data(), (tmsize_t)-1),
                      stripsize)
                << "the read after a rejected call failed";
            ASSERT_EQ(memcmp(buf.data(), expected.data(), (size_t)stripsize),
                      0);
        }
    }
}

TEST(UserBufferInputSize, TiledFileRejectsNonPositiveSizes)
{
    /* An 8-bit image of 2x2 uncompressed tiles. */
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 2 * kUbisTileSize), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2 * kUbisTileSize), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, kUbisTileSize), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, kUbisTileSize), 1);
        unsigned char tilebuf[kUbisTileSize * kUbisTileSize];
        for (uint32_t tile = 0; tile < 4; tile++)
        {
            for (uint32_t i = 0; i < sizeof(tilebuf); i++)
            {
                tilebuf[i] = ubisTilePixel(tile, i);
            }
            ASSERT_EQ(TIFFWriteEncodedTile(t, tile, tilebuf, sizeof(tilebuf)),
                      (tmsize_t)sizeof(tilebuf));
        }
    }

    for (const char *mode : {"r", "rm"})
    {
        SCOPED_TRACE(mode);
        TiffPtr tif = adopt(mem.open(mode, cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        /* Tile 0 starts on the newly opened handle; the rest follow a
         * read. */
        unsigned char buf[kUbisTileSize * kUbisTileSize];
        for (uint32_t tile = 0; tile < 4; tile++)
        {
            SCOPED_TRACE(tile);
            ASSERT_NO_FATAL_FAILURE(expectNonPositiveInputRejected(t));
            memset(buf, 0, sizeof(buf));
            ASSERT_EQ(TIFFReadEncodedTile(t, tile, buf, (tmsize_t)-1),
                      (tmsize_t)sizeof(buf))
                << "the read after a rejected call failed";
            for (uint32_t i = 0; i < sizeof(buf); i++)
            {
                ASSERT_EQ(buf[i], ubisTilePixel(tile, i))
                    << "wrong data at " << i;
            }
        }
    }
}

/* ported from test/test_postdecode_length.c
 *
 * The postdecode byte-swap length checks (issue #669): a byte count that
 * is not a multiple of the sample size on a byte-swapped file must fail
 * cleanly instead of triggering an assertion, and must leave the handle
 * usable.  TIFFReadFromUserBuffer() must restore its temporary input
 * state on this failure path. */

namespace
{

/* Write mode producing a file whose byte order is opposite to the host,
 * so that reads and writes go through the byte-swapping postdecode
 * routines. */
const char *swappedWriteMode()
{
    union
    {
        uint16_t value;
        uint8_t bytes[2];
    } probe;
    probe.value = 1;
    return probe.bytes[0] == 1 ? "wb" : "wl";
}

void setPostdecodeFields(TIFF *tif, uint32_t width, uint32_t length,
                         uint16_t bitspersample)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bitspersample), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1), 1);
}

} // namespace

TEST(PostdecodeLength, OddReadSizesFailCleanlyOn16BitData)
{
    static const uint16_t kRow0[4] = {0x0102, 0x0304, 0x0506, 0x0708};
    static const uint16_t kRow1[4] = {0x1112, 0x1314, 0x1516, 0x1718};
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open(swappedWriteMode(), cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(setPostdecodeFields(t, 4, 2, 16));
        /* TIFFWriteEncodedStrip() byte-swaps the source in place, so pass
         * copies. */
        uint16_t strip[4];
        memcpy(strip, kRow0, 8);
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, strip, 8), 8);
        memcpy(strip, kRow1, 8);
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 1, strip, 8), 8);
    }

    /* No memory mapping, so the uncompressed read shortcut (raw read then
     * postdecode) is also exercised. */
    TiffPtr tif = adopt(mem.open("rm", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();

    uint16_t buffer[4];
    /* An odd byte count is rejected... */
    EXPECT_EQ(TIFFReadEncodedStrip(t, 0, buffer, 7), (tmsize_t)-1)
        << "an odd size on byte-swapped 16-bit data was accepted";
    /* ...without breaking subsequent full reads. */
    ASSERT_EQ(TIFFReadEncodedStrip(t, 0, buffer, 8), 8);
    ASSERT_EQ(memcmp(buffer, kRow0, 8), 0);

    uint8_t rawstrip[8];
    ASSERT_EQ(TIFFReadRawStrip(t, 0, rawstrip, 8), 8);

    /* An odd output size makes TIFFReadFromUserBuffer() report failure
     * (zero), not a truthy -1. */
    uint8_t inbuf[8];
    uint16_t outbuf[4];
    memcpy(inbuf, rawstrip, 8);
    EXPECT_EQ(TIFFReadFromUserBuffer(t, 0, inbuf, 8, outbuf, 7), 0)
        << "an odd output size was not reported as failure";

    /* The failure restores the library-owned buffer state: a subsequent
     * normal read must not touch the caller's input buffer. */
    memset(inbuf, 0xCC, sizeof(inbuf));
    ASSERT_EQ(TIFFReadEncodedStrip(t, 1, buffer, 8), 8);
    ASSERT_EQ(memcmp(buffer, kRow1, 8), 0)
        << "the failure corrupted the handle state";

    /* A valid TIFFReadFromUserBuffer() call still succeeds. */
    memcpy(inbuf, rawstrip, 8);
    ASSERT_EQ(TIFFReadFromUserBuffer(t, 0, inbuf, 8, outbuf, 8), 1);
    EXPECT_EQ(memcmp(outbuf, kRow0, 8), 0);
}

/* The byte-swapping postdecode routines work on the caller's buffer, which
 * need not be aligned for the sample type: read swapped 16-, 32- and 64-bit
 * samples into a buffer at an odd address. */
TEST(PostdecodeSwap, UnalignedCallerBufferIsSwapped)
{
    constexpr tmsize_t kBytes = 16;
    for (const uint16_t bitspersample : {16, 32, 64})
    {
        SCOPED_TRACE(bitspersample);
        const size_t sampleBytes = bitspersample / 8U;
        uint8_t native[kBytes];
        for (size_t i = 0; i < sizeof(native); i++)
        {
            native[i] = (uint8_t)(i + 1);
        }
        MemoryTiff mem;
        ErrorCapture cap;
        {
            TiffPtr tif = adopt(mem.open(swappedWriteMode(), cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setPostdecodeFields(
                t, (uint32_t)(kBytes / (tmsize_t)sampleBytes), 1,
                bitspersample));
            /* TIFFWriteEncodedStrip() byte-swaps the source in place. */
            uint8_t strip[kBytes];
            memcpy(strip, native, sizeof(strip));
            ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, strip, kBytes), kBytes);
        }

        /* "r" maps the file; "rm" reads into the caller's buffer and then
         * swaps it there. */
        for (const char *mode : {"r", "rm"})
        {
            SCOPED_TRACE(mode);
            TiffPtr tif = adopt(mem.open(mode, cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();

            uint8_t raw[kBytes];
            ASSERT_EQ(TIFFReadRawStrip(t, 0, raw, kBytes), kBytes);
            ASSERT_EQ(raw[0], native[sampleBytes - 1])
                << "the file is not in the opposite byte order";

            uint64_t storage[(kBytes / 8) + 1];
            uint8_t *odd = reinterpret_cast<uint8_t *>(storage) + 1;
            memset(storage, 0, sizeof(storage));
            ASSERT_EQ(TIFFReadEncodedStrip(t, 0, odd, kBytes), kBytes);
            EXPECT_EQ(memcmp(odd, native, sizeof(native)), 0);

            uint8_t input[kBytes];
            memcpy(input, raw, sizeof(input));
            memset(storage, 0, sizeof(storage));
            ASSERT_EQ(TIFFReadFromUserBuffer(t, 0, input, kBytes, odd, kBytes),
                      1);
            EXPECT_EQ(memcmp(odd, native, sizeof(native)), 0);
        }
    }
}

TEST(PostdecodeLength, EveryPartialSampleLengthIsRejected)
{
    /* Every nonzero remainder for the 24-, 32- and 64-bit swap widths,
     * including recovery after rejected reads and writes. */
    for (const uint16_t bitspersample : {24, 32, 64})
    {
        SCOPED_TRACE(bitspersample);
        const uint64_t kRow[2] = {UINT64_C(0x0102030405060708),
                                  UINT64_C(0x1112131415161718)};
        const tmsize_t samplebytes = bitspersample / 8;
        const tmsize_t size = 2 * samplebytes;
        MemoryTiff mem;
        ErrorCapture cap;
        {
            TiffPtr tif = adopt(mem.open(swappedWriteMode(), cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                setPostdecodeFields(t, 2, 1, bitspersample));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT),
                      1);
            uint64_t strip[2];
            for (tmsize_t remainder = 1; remainder < samplebytes; ++remainder)
            {
                memcpy(strip, kRow, sizeof(strip));
                ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, strip, size - remainder),
                          -1)
                    << "a partial-sample write was accepted";
                ASSERT_EQ(memcmp(strip, kRow, sizeof(strip)), 0)
                    << "the rejected write swapped the source";
            }
            memcpy(strip, kRow, sizeof(strip));
            ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, strip, size), size)
                << "the full-sample write failed after a rejection";
        }

        TiffPtr tif = adopt(mem.open("rm", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NE(TIFFIsByteSwapped(t), 0);
        uint64_t buffer[2];
        for (tmsize_t remainder = 1; remainder < samplebytes; ++remainder)
        {
            ASSERT_EQ(TIFFReadEncodedStrip(t, 0, buffer, size - remainder), -1)
                << "a partial-sample read was accepted";
            ASSERT_EQ(TIFFReadEncodedStrip(t, 0, buffer, size), size)
                << "the full-sample read failed after a rejection";
            ASSERT_EQ(memcmp(buffer, kRow, (size_t)size), 0);
        }
    }
}

TEST(PostdecodeLength, Issue669SwabLengthErrorIsReported)
{
    /* The geometry and old-style LZW payload of the 152-byte issue #669
     * reproducer.  Current strip sizing rounds up to a whole subsampling
     * block (18 bytes); the original four-byte output request exercises
     * the 24-bit length rejection, whose exact diagnostic is pinned. */
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open(swappedWriteMode(), cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        uint8_t rawstrip[] = {0, 1, 0, 0, 0, 0};
        ASSERT_NO_FATAL_FAILURE(setPostdecodeFields(t, 1, 2, 24));
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, 1, 4), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW), 1);
        ASSERT_EQ(TIFFWriteRawStrip(t, 0, rawstrip, sizeof(rawstrip)),
                  (tmsize_t)sizeof(rawstrip));
        ASSERT_EQ(TIFFWriteDirectory(t), 1);
    }

    TiffPtr tif = adopt(mem.open("rm", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NE(TIFFIsByteSwapped(t), 0);
    ASSERT_EQ(TIFFStripSize(t), 18);
    uint64_t buffer[2];
    const size_t errorsBefore = cap.errors().size();
    EXPECT_EQ(TIFFReadEncodedStrip(t, 0, buffer, 4), -1);
    ASSERT_GT(cap.errors().size(), errorsBefore);
    EXPECT_TRUE(isDiag(cap.errors().back(), "TIFFReadEncodedStrip",
                       {"_TIFFSwab24BitData", "not a multiple of 3"}));
}

TEST(PostdecodeLength, OddWriteSizesFailBeforeSwappingTheSource)
{
    static const uint16_t kRow0[4] = {0x0102, 0x0304, 0x0506, 0x0708};
    MemoryTiff mem;
    ErrorCapture cap;
    {
        TiffPtr tif = adopt(mem.open(swappedWriteMode(), cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(setPostdecodeFields(t, 4, 1, 16));
        /* An odd byte count is rejected before the source buffer is
         * byte-swapped in place. */
        uint16_t strip[4];
        memcpy(strip, kRow0, 8);
        EXPECT_EQ(TIFFWriteEncodedStrip(t, 0, strip, 7), (tmsize_t)-1)
            << "an odd size on a byte-swapped 16-bit file was accepted";
        EXPECT_EQ(memcmp(strip, kRow0, 8), 0)
            << "the rejected write altered the source buffer";
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, strip, 8), 8)
            << "the write failed after a rejection";
    }
    TiffPtr tif = adopt(mem.open("rm", cap.options()));
    ASSERT_NE(tif, nullptr);
    uint16_t buffer[4];
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, buffer, 8), 8);
    EXPECT_EQ(memcmp(buffer, kRow0, 8), 0)
        << "the 16-bit write did not round-trip";
}

/* ported from test/test_clear_unwritten_buffer.c
 *
 * The decoders clear the part of the caller buffer they did not write
 * when the strip is truncated.  The compressed first strip is cut at
 * every length and read into buffers pre-filled with 0xAA and 0x55: a
 * byte the decoder did not write keeps its fill, so the two results
 * differ in exactly those bytes.  The result is also compared with the
 * decoding of the intact strip: after the first row that differs,
 * nothing but zeros may follow. */

namespace
{

struct ClearCase
{
    const char *name;
    uint16_t compression;
    uint16_t photometric;
    uint16_t bps;
    uint16_t spp;
    uint32_t width;
    uint32_t length;
    uint32_t rowsperstrip;
    uint32_t group3options; /* 0 when not used */
    uint32_t faxmode;       /* 0 when not used */
    int datafmt;            /* SGILOGDATAFMT_*, or -1 when not used */
    size_t bytesPerRow;     /* size of a row in the caller's buffer */
    const char *src; /* image to take the compressed strip from, or null */
};

const ClearCase kClearCases[] = {
    /* Two strips: a single uncompressed strip with a short byte count is
     * corrected when the directory is read. */
    {"none", COMPRESSION_NONE, PHOTOMETRIC_MINISBLACK, 8, 1, 64, 16, 8, 0, 0,
     -1, 64, nullptr},
    {"fax4", COMPRESSION_CCITTFAX4, PHOTOMETRIC_MINISWHITE, 1, 1, 64, 32, 32, 0,
     0, -1, 8, nullptr},
    {"fax3-1d", COMPRESSION_CCITTFAX3, PHOTOMETRIC_MINISWHITE, 1, 1, 64, 32, 32,
     0, 0, -1, 8, nullptr},
    {"fax3-1d-noeol", COMPRESSION_CCITTFAX3, PHOTOMETRIC_MINISWHITE, 1, 1, 64,
     32, 32, 0, FAXMODE_NOEOL, -1, 8, nullptr},
    {"fax3-2d", COMPRESSION_CCITTFAX3, PHOTOMETRIC_MINISWHITE, 1, 1, 64, 32, 32,
     GROUP3OPT_2DENCODING, 0, -1, 8, nullptr},
    {"fax3-2d-noeol", COMPRESSION_CCITTFAX3, PHOTOMETRIC_MINISWHITE, 1, 1, 64,
     32, 32, GROUP3OPT_2DENCODING, FAXMODE_NOEOL, -1, 8, nullptr},
    {"fax-rle", COMPRESSION_CCITTRLE, PHOTOMETRIC_MINISWHITE, 1, 1, 64, 32, 32,
     0, 0, -1, 8, nullptr},
    {"logl16", COMPRESSION_SGILOG, PHOTOMETRIC_LOGL, 16, 1, 32, 16, 16, 0, 0,
     SGILOGDATAFMT_16BIT, 64, nullptr},
    {"logluv24", COMPRESSION_SGILOG24, PHOTOMETRIC_LOGLUV, 16, 3, 32, 16, 16, 0,
     0, SGILOGDATAFMT_RAW, 128, nullptr},
    {"logluv32", COMPRESSION_SGILOG, PHOTOMETRIC_LOGLUV, 16, 3, 32, 16, 16, 0,
     0, SGILOGDATAFMT_RAW, 128, nullptr},
    /* The first strip of this file is LZW in the old bit order, decoded
     * by LZWDecodeCompat(). */
    {"lzw-compat", COMPRESSION_LZW, PHOTOMETRIC_RGB, 8, 3, 512, 5, 5, 0, 0, -1,
     512 * 3, "quad-lzw-compat.tiff"},
};

/* The exact tag-set order matters: the codec-specific pseudo-tags have
 * to follow the compression. */
void setClearTags(TIFF *tif, const ClearCase &c)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, c.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, c.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, c.bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, c.spp);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, c.rowsperstrip);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, c.compression);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, c.photometric);
    if (c.group3options)
    {
        TIFFSetField(tif, TIFFTAG_GROUP3OPTIONS, c.group3options);
    }
    if (c.faxmode)
    {
        TIFFSetField(tif, TIFFTAG_FAXMODE, c.faxmode);
    }
    if (c.datafmt >= 0)
    {
        TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, c.datafmt);
    }
}

/* The compressed first strip of the case's source. */
void getRawStrip(const ClearCase &c, ErrorCapture &cap,
                 std::vector<uint8_t> *raw)
{
    MemoryTiff generated;
    /* The retired program read its files through TIFFOpen(), whose default
     * is memory mapping; the uncompressed read path differs between the
     * mapped and unmapped cases. */
    generated.enableMap(true);
    if (c.src == nullptr)
    {
        /* Pseudo-random content: it does not compress well, so the
         * compressed strip is long enough to be cut at several places. */
        const size_t n = c.bytesPerRow * c.rowsperstrip;
        std::vector<uint8_t> data(n);
        uint32_t state = 12345;
        for (size_t i = 0; i < n; i++)
        {
            state =
                static_cast<uint32_t>(uint64_t{state} * 1664525u + 1013904223u);
            data[i] = (uint8_t)(state >> 24);
            /* Runs of black and white bytes for the bilevel codecs. */
            if (c.bps == 1 && (state & 0x300) != 0)
            {
                data[i] = (state & 0x400) ? 0xFF : 0x00;
            }
        }
        TiffPtr tif = adopt(generated.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        setClearTags(tif.get(), c);
        ASSERT_GE(TIFFWriteEncodedStrip(tif.get(), 0, data.data(), (tmsize_t)n),
                  0)
            << "cannot encode the test strip";
    }

    TiffPtr tif = c.src != nullptr
                      ? adopt(TIFFOpenExt(tifftest::imagePath(c.src).c_str(),
                                          "r", cap.options()))
                      : adopt(generated.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    const tmsize_t size = (tmsize_t)TIFFGetStrileByteCount(tif.get(), 0);
    raw->resize((size_t)size);
    ASSERT_EQ(TIFFReadRawStrip(tif.get(), 0, raw->data(), size), size)
        << "cannot read the compressed strip";
}

/* Writes the first `keep` bytes of the compressed strip. */
void writeTruncated(MemoryTiff &mem, ErrorCapture &cap, const ClearCase &c,
                    uint8_t *raw, tmsize_t keep)
{
    TiffPtr tif = adopt(mem.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    setClearTags(tif.get(), c);
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw, keep), keep);
}

/* Reads the strip into a buffer filled with poison first. */
void readPoisonedStrip(MemoryTiff &mem, ErrorCapture &cap, const ClearCase &c,
                       uint8_t poison, tmsize_t request,
                       std::vector<uint8_t> *buf, tmsize_t *ret)
{
    TiffPtr tif = adopt(mem.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    if (c.faxmode)
    {
        TIFFSetField(tif.get(), TIFFTAG_FAXMODE, c.faxmode);
    }
    if (c.datafmt >= 0)
    {
        TIFFSetField(tif.get(), TIFFTAG_SGILOGDATAFMT, c.datafmt);
    }
    const tmsize_t size = request ? request : TIFFStripSize(tif.get());
    buf->assign((size_t)size, poison);
    *ret = TIFFReadEncodedStrip(tif.get(), 0, buf->data(), size);
}

void runClearCase(const ClearCase &c)
{
    ErrorCapture cap;
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(getRawStrip(c, cap, &raw));
    const tmsize_t rawsize = (tmsize_t)raw.size();

    /* The decoding of the intact strip. */
    MemoryTiff trunc;
    trunc.enableMap(true);
    std::vector<uint8_t> full;
    tmsize_t fullret = 0;
    ASSERT_NO_FATAL_FAILURE(writeTruncated(trunc, cap, c, raw.data(), rawsize));
    ASSERT_NO_FATAL_FAILURE(
        readPoisonedStrip(trunc, cap, c, 0xAA, 0, &full, &fullret));
    const tmsize_t fullsize = (tmsize_t)full.size();
    ASSERT_EQ(fullret, fullsize) << "cannot decode the intact strip";

    /* Every length, so the decoder gives up at every position of the
     * compressed data. */
    for (tmsize_t keep = 2; keep < rawsize; keep++)
    {
        std::vector<uint8_t> a;
        std::vector<uint8_t> b;
        tmsize_t retA = 0;
        tmsize_t retB = 0;
        ASSERT_NO_FATAL_FAILURE(
            writeTruncated(trunc, cap, c, raw.data(), keep));
        ASSERT_NO_FATAL_FAILURE(
            readPoisonedStrip(trunc, cap, c, 0xAA, 0, &a, &retA));
        ASSERT_NO_FATAL_FAILURE(
            readPoisonedStrip(trunc, cap, c, 0x55, 0, &b, &retB));
        ASSERT_EQ((tmsize_t)a.size(), fullsize);
        ASSERT_EQ((tmsize_t)b.size(), fullsize);

        tmsize_t notWritten = 0;
        for (tmsize_t i = 0; i < fullsize; i++)
        {
            notWritten += a[(size_t)i] != b[(size_t)i];
        }
        ASSERT_EQ(retA, retB) << "cut to " << keep << " of " << rawsize;
        ASSERT_EQ(notWritten, 0)
            << "cut to " << keep << " of " << rawsize << " bytes: read " << retA
            << ", " << notWritten << " of " << fullsize
            << " buffer bytes were not written";

        /* The first row differing from the intact decoding is the last
         * one that can hold decoded data; after it, everything must be
         * zero.  The G3 decoders carry on after a bad code, and the rows
         * they then write are not part of the image. */
        if (c.compression != COMPRESSION_CCITTFAX3)
        {
            tmsize_t first = 0;
            while (first < fullsize && a[(size_t)first] == full[(size_t)first])
            {
                first++;
            }
            tmsize_t notZero = 0;
            for (tmsize_t i = first + (tmsize_t)c.bytesPerRow; i < fullsize;
                 i++)
            {
                notZero += a[(size_t)i] != 0;
            }
            ASSERT_EQ(notZero, 0)
                << "cut to " << keep << " of " << rawsize
                << " bytes: " << notZero
                << " bytes after the decoded rows are not zero";
        }
    }

    /* The CCITT and SGILog decoders refuse a request that is not a whole
     * number of rows; nothing of the buffer is written then. */
    if (c.bps == 1 || c.datafmt >= 0)
    {
        ASSERT_NO_FATAL_FAILURE(
            writeTruncated(trunc, cap, c, raw.data(), rawsize));
        std::vector<uint8_t> a;
        tmsize_t retA = 0;
        const tmsize_t request = fullsize - 1;
        ASSERT_NO_FATAL_FAILURE(
            readPoisonedStrip(trunc, cap, c, 0xAA, request, &a, &retA));
        ASSERT_EQ((tmsize_t)a.size(), request);
        tmsize_t bad = 0;
        for (tmsize_t i = 0; i < request; i++)
        {
            bad += a[(size_t)i] != 0;
        }
        ASSERT_EQ(bad, 0)
            << "request of " << request
            << " bytes (not a whole number of rows): read returned " << retA
            << ", " << bad << " buffer bytes are not zero";
    }
}

} // namespace

/* One parameter instance per table entry, so a codec missing from the
 * build reports its cases SKIPPED instead of silently passing. */
class ClearUnwrittenBuffer : public ::testing::TestWithParam<ClearCase>
{
};

TEST_P(ClearUnwrittenBuffer, TruncatedStripsClearTheUnwrittenTail)
{
    const ClearCase &c = GetParam();
    if (!TIFFIsCODECConfigured(c.compression))
    {
        GTEST_SKIP() << c.name << ": codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(runClearCase(c));
}

INSTANTIATE_TEST_SUITE_P(Cases, ClearUnwrittenBuffer,
                         ::testing::ValuesIn(kClearCases),
                         [](const ::testing::TestParamInfo<ClearCase> &info)
                         {
                             std::string name = info.param.name;
                             for (char &ch : name)
                             {
                                 if (ch == '-')
                                 {
                                     ch = '_';
                                 }
                             }
                             return name;
                         });

struct VirtualStripSource
{
    std::vector<uint8_t> head;
    uint64_t virtualSize = 0;
    uint64_t pos = 0;
};

tmsize_t virtualStripRead(thandle_t h, void *buf, tmsize_t size)
{
    auto *src = static_cast<VirtualStripSource *>(h);
    if (size < 0 || src->pos >= src->virtualSize)
    {
        return 0;
    }
    const uint64_t avail = src->virtualSize - src->pos;
    const uint64_t req = static_cast<uint64_t>(size);
    const uint64_t n = std::min(req, avail);
    auto *dst = static_cast<uint8_t *>(buf);
    if (src->pos < src->head.size())
    {
        const uint64_t fromHead =
            std::min<uint64_t>(n, src->head.size() - src->pos);
        std::memcpy(dst, src->head.data() + static_cast<size_t>(src->pos),
                    static_cast<size_t>(fromHead));
        if (n > fromHead)
        {
            std::memset(dst + static_cast<size_t>(fromHead), 0,
                        static_cast<size_t>(n - fromHead));
        }
    }
    else
    {
        std::memset(dst, 0, static_cast<size_t>(n));
    }
    src->pos += n;
    return static_cast<tmsize_t>(n);
}

tmsize_t virtualStripWrite(thandle_t, void *, tmsize_t) { return -1; }

toff_t virtualStripSeek(thandle_t h, toff_t off, int whence)
{
    auto *src = static_cast<VirtualStripSource *>(h);
    uint64_t next;
    if (whence == SEEK_SET)
    {
        next = off;
    }
    else if (whence == SEEK_CUR)
    {
        next = src->pos + off;
    }
    else if (whence == SEEK_END)
    {
        next = src->virtualSize + off;
    }
    else
    {
        return static_cast<toff_t>(-1);
    }
    src->pos = next;
    return next;
}

int virtualStripClose(thandle_t) { return 0; }

toff_t virtualStripSize(thandle_t h)
{
    return static_cast<VirtualStripSource *>(h)->virtualSize;
}

int virtualStripMap(thandle_t, void **, toff_t *) { return 0; }

void virtualStripUnmap(thandle_t, void *, toff_t) {}

TEST(StripRead, OversizedRawBufferRoundupRejected)
{
    /* Single-strip PackBits Classic TIFF whose StripByteCounts (0x7FFFFD00)
     * rounds up to 0x80000000 in TIFFReadAndRealloc() on 32-bit platforms,
     * overflowing signed tmsize_t after tif_rawdata has already been allocated.
     */
    constexpr uint32_t kStripWidth = 268435456U;
    constexpr uint32_t kOversizedStripBytes = 0x7FFFFD00U;

    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::classic);
    const std::vector<uint8_t> stripData(16, 0);
    const uint64_t stripOff = raw.addData(stripData.data(), stripData.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {kStripWidth}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(stripOff)}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {kOversizedStripBytes}),
    });

    VirtualStripSource src;
    src.head = raw.bytes();
    src.virtualSize = uint64_t{3} << 30;

    ErrorCapture cap;
    TiffPtr tif = adopt(TIFFClientOpenExt(
        "virtual-strip-roundup", "rm", &src, virtualStripRead,
        virtualStripWrite, virtualStripSeek, virtualStripClose,
        virtualStripSize, virtualStripMap, virtualStripUnmap, cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFStripSize(tif.get()), static_cast<tmsize_t>(kStripWidth));
    ASSERT_EQ(TIFFReadBufferSetup(tif.get(), nullptr, 1024), 1);
    ASSERT_NE(tif->tif_rawdata, nullptr);

    if (static_cast<uint64_t>(kOversizedStripBytes) <=
        static_cast<uint64_t>(TIFF_TMSIZE_T_MAX) - 1023U)
    {
        GTEST_SKIP() << "rounded strip size fits in tmsize_t on this platform";
    }

    /* TIFFFillStrip() is not exported; reading the strip reaches it. */
    std::vector<uint8_t> out(16);
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(),
                                   static_cast<tmsize_t>(out.size())),
              -1);
    bool foundInvalidSize = false;
    for (const auto &msg : cap.errors())
    {
        if (isDiag(msg, "TIFFFillStrip", {"Invalid buffer size"}))
        {
            foundInvalidSize = true;
            break;
        }
    }
    EXPECT_TRUE(foundInvalidSize);
}

} // namespace

/* ===================================================================
 * TIFFWriteBufferSetup while a strip is open (libtiff issue 1110)
 * =================================================================== */

/*
 * While a strip is open the encoder can keep pointers into the raw data
 * buffer, and some bytes may not have reached the file.  A replacement
 * buffer is then refused with an error, and the image written afterwards must
 * be identical to one written without the call.
 */
namespace
{

class WriteBufferMidStrip : public ::testing::TestWithParam<uint16_t>
{
};

constexpr uint32_t kMidWidth = 64;
constexpr uint32_t kMidRows = 8;

uint8_t midPixel(uint32_t row, uint32_t col)
{
    return static_cast<uint8_t>(row * 31u + col * 7u + 3u);
}

void setMidImage(TIFF *t, uint16_t compression)
{
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kMidWidth);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, kMidRows);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, (uint16_t)8);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, (uint16_t)1);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kMidRows);
    TIFFSetField(t, TIFFTAG_COMPRESSION, compression);
}

bool writeMidRow(TIFF *t, uint32_t row)
{
    std::vector<uint8_t> line(kMidWidth);
    for (uint32_t c = 0; c < kMidWidth; c++)
    {
        line[c] = midPixel(row, c);
    }
    return TIFFWriteScanline(t, line.data(), row, 0) == 1;
}

} // namespace

TEST_P(WriteBufferMidStrip, RefusedReplacementLeavesImageUnchanged)
{
    const uint16_t compression = GetParam();
    if (!TIFFIsCODECConfigured(compression))
    {
        GTEST_SKIP() << "codec not configured";
    }

    /* Reference: the image written with no buffer call at all. */
    std::vector<uint8_t> reference;
    {
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        setMidImage(tif.get(), compression);
        for (uint32_t r = 0; r < kMidRows; r++)
        {
            ASSERT_TRUE(writeMidRow(tif.get(), r)) << "row " << r;
        }
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
        reference = mt.data();
    }

    /* The same image, with the buffer replaced while the strip is open. */
    std::vector<uint8_t> interrupted;
    {
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        setMidImage(tif.get(), compression);
        for (uint32_t r = 0; r < kMidRows / 2; r++)
        {
            ASSERT_TRUE(writeMidRow(tif.get(), r)) << "row " << r;
        }
        EXPECT_EQ(TIFFWriteBufferSetup(tif.get(), nullptr, 8192), 0);
        EXPECT_TRUE(cap.errorsContain("is open"));
        for (uint32_t r = kMidRows / 2; r < kMidRows; r++)
        {
            ASSERT_TRUE(writeMidRow(tif.get(), r)) << "row " << r;
        }
        tif.reset();
        interrupted = mt.data();
    }
    EXPECT_EQ(interrupted, reference);

    /* The file reads back exactly. */
    MemoryTiff mt;
    mt.data() = interrupted;
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> line(kMidWidth);
    for (uint32_t r = 0; r < kMidRows; r++)
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), r, 0), 1)
            << "row " << r;
        for (uint32_t c = 0; c < kMidWidth; c++)
        {
            ASSERT_EQ(line[c], midPixel(r, c)) << "row " << r << " col " << c;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(StripIO, WriteBufferMidStrip,
                         ::testing::Values<uint16_t>(COMPRESSION_NONE,
                                                     COMPRESSION_LZW,
                                                     COMPRESSION_ADOBE_DEFLATE,
                                                     COMPRESSION_PACKBITS));

/* ===================================================================
 * Encoder sample for a contiguous image that grows by strips (#955)
 * =================================================================== */

/*
 * A contiguous image can grow by strips, so that the strip index passes
 * td_stripsperimage.  TIFFWriteEncodedStrip() computed the sample passed
 * to the encoder as strip / td_stripsperimage, which is then not 0, and
 * the SGILog encoder failed its assert(s == 0).  The sample only has a
 * meaning for separate planes.
 */
TEST(StripWriteGrowing, ContiguousImageGrowingByStripsPassesSampleZero)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_SGILOG))
    {
        GTEST_SKIP() << "SGILog codec not configured";
    }
    constexpr uint32_t kWidth = 16;
    MemoryTiff mt;
    ErrorCapture cap;
    {
        auto tif = adopt(mt.open("wl", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_SGILOG), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 1u), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 1u), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 16), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_LOGL), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT),
                  1);
        std::vector<int16_t> pixels(kWidth, 0);
        const auto size = static_cast<tmsize_t>(pixels.size()) *
                          static_cast<tmsize_t>(sizeof(int16_t));
        for (uint32_t strip = 0; strip < 3; strip++)
        {
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, strip + 1), 1);
            ASSERT_EQ(TIFFWriteEncodedStrip(t, strip, pixels.data(), size),
                      size)
                << "strip " << strip;
        }
    }
    EXPECT_TRUE(cap.errors().empty()) << cap.errors()[0];
}

/* ===================================================================
 * Rewriting a strip in update mode, then the directory (#949)
 * =================================================================== */

/*
 * A directory that ends at the end of the file may be rewritten in place
 * at any size.  Rewriting a strip with data that compresses worse moves
 * the strip to the end of the file, directly after the directory; the
 * directory, grown by a new tag, was then rewritten in place over the
 * start of the strip.  Every call succeeded, and the strip could no longer
 * be decoded.
 */
TEST(StripRewriteUpdate, DirectoryDoesNotOverwriteAppendedStrip)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    std::vector<uint8_t> flat(256, 0);
    std::vector<uint8_t> ramp(256);
    for (size_t i = 0; i < ramp.size(); i++)
    {
        ramp[i] = static_cast<uint8_t>(i);
    }
    const auto size = static_cast<tmsize_t>(ramp.size());
    MemoryTiff mt;
    ErrorCapture cap;
    {
        auto tif = adopt(mt.open("wl", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 256u), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 1u), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                  1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW), 1);
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, flat.data(), size), size);
    }
    {
        auto tif = adopt(mt.open("r+", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        /* Larger once compressed: moved to the end of the file. */
        ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, ramp.data(), size), size);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COPYRIGHT,
                               "a new tag, so that the directory grows"),
                  1);
        ASSERT_EQ(TIFFWriteDirectory(t), 1);
    }
    ASSERT_TRUE(cap.errors().empty()) << cap.errors()[0];
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> back(ramp.size());
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, back.data(), size), size);
    EXPECT_EQ(back, ramp);
    EXPECT_TRUE(cap.errors().empty()) << cap.errors()[0];
}

/*
 * Decoding writes to the caller's buffer, so a NULL buffer is refused
 * with an error rather than dereferenced (issue #940). Only a CCITT codec
 * with a custom TIFFTAG_FAXFILLFUNC accepts one (see test_codec_fax.cpp).
 * Uncompressed data is checked both through the direct-read shortcut
 * (size at least the strip size) and through the decoder (size -1).
 */
TEST(StripIONullBuffer, DecodeFunctionsRefuseIt)
{
    std::vector<uint16_t> schemes = {COMPRESSION_NONE};
    if (TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        schemes.push_back(COMPRESSION_LZW);
    }
    if (TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        schemes.push_back(COMPRESSION_ADOBE_DEFLATE);
    }
    const Config c = kGrey;
    for (const uint16_t scheme : schemes)
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        MemoryTiff mt;
        ASSERT_NO_FATAL_FAILURE(writeImage(mt, "wl", c, scheme));

        ErrorCapture cap;
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        const tmsize_t stripSize = TIFFStripSize(tif.get());

        Mark m = mark(cap);
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, nullptr, -1), -1);
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Output buffer is NULL"));

        m = mark(cap);
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, nullptr, stripSize), -1);
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Output buffer is NULL"));

        auto raw = readRaw(tif.get(), 0);
        ASSERT_FALSE(raw.empty());
        std::vector<uint8_t> out(static_cast<size_t>(stripSize));
        m = mark(cap);
        EXPECT_EQ(TIFFReadFromUserBuffer(tif.get(), 0, raw.data(),
                                         static_cast<tmsize_t>(raw.size()),
                                         nullptr, stripSize),
                  0);
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Output buffer is NULL"));

        m = mark(cap);
        EXPECT_EQ(TIFFReadFromUserBuffer(tif.get(), 0, nullptr,
                                         static_cast<tmsize_t>(raw.size()),
                                         out.data(), stripSize),
                  0);
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Input buffer is NULL"));

        /* The handle is still usable afterwards. */
        ASSERT_NO_FATAL_FAILURE(expectStrip(tif.get(), c, 0));
        EXPECT_EQ(TIFFReadFromUserBuffer(tif.get(), 0, raw.data(),
                                         static_cast<tmsize_t>(raw.size()),
                                         out.data(), stripSize),
                  1);
        EXPECT_EQ(out, expectedStrip(c, 0));
        EXPECT_TRUE(cap.warnings().empty());

        auto scan = adopt(mt.open("r", cap.options()));
        ASSERT_NE(scan, nullptr);
        m = mark(cap);
        EXPECT_EQ(TIFFReadScanline(scan.get(), nullptr, 0, 0), -1);
        EXPECT_TRUE(anyContains(errorsSince(cap, m), "Output buffer is NULL"));
        std::vector<uint8_t> row(rowBytes(c));
        EXPECT_EQ(TIFFReadScanline(scan.get(), row.data(), 0, 0), 1);
        const auto strip0 = expectedStrip(c, 0);
        EXPECT_TRUE(std::equal(row.begin(), row.end(), strip0.begin()));
    }
}

/*
 * A negative data size is refused, as TIFFWriteRawStrip() refuses it, rather
 * than passed to the encoder, which read that many bytes from the caller's
 * buffer (#1205).
 */
TEST(StripIOWriteEncoded, NegativeSizeIsRejected)
{
    for (const uint16_t scheme :
         {static_cast<uint16_t>(COMPRESSION_NONE),
          static_cast<uint16_t>(COMPRESSION_ADOBE_DEFLATE)})
    {
        if (!TIFFIsCODECConfigured(scheme))
        {
            continue;
        }
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        MemoryTiff mt;
        ErrorCapture cap;
        TIFF *tif = mt.open("w", cap.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 4), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, scheme), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 4), 1);
        std::vector<uint8_t> data(64, 0x42);
        EXPECT_EQ(TIFFWriteEncodedStrip(tif, 0, data.data(), -2),
                  static_cast<tmsize_t>(-1));
        EXPECT_TRUE(cap.errorsContain("Invalid data size -2"));
        TIFFClose(tif);
    }
}

/*
 * ImageLength can be reduced after strips are allocated.  A strip that then
 * starts past the end of the image is refused: the codecs count its rows as
 * ImageLength minus its first row, which wrapped (#1186).
 */
TEST(StripIOWriteEncoded, StripPastAReducedImageLengthIsRejected)
{
    for (const uint16_t scheme :
         {static_cast<uint16_t>(COMPRESSION_NONE),
          static_cast<uint16_t>(COMPRESSION_ADOBE_DEFLATE)})
    {
        if (!TIFFIsCODECConfigured(scheme))
        {
            continue;
        }
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        MemoryTiff mt;
        ErrorCapture cap;
        TIFF *tif = mt.open("w", cap.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 72), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, scheme), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8), 1);
        std::vector<uint8_t> data(16 * 8, 0x42);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, data.data(),
                                        static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
        /* Strip 8 started at row 64 of 72; the image now has 2 rows. */
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2), 1);
        EXPECT_EQ(TIFFWriteEncodedStrip(tif, 8, data.data(),
                                        static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(-1));
        EXPECT_TRUE(cap.errorsContain(
            "Strip 8 starts at row 64, past the image length of 2 rows"));
        TIFFClose(tif);
    }
}

namespace
{

/* The schemes whose encoders behave differently when a strip is flushed:
 * uncompressed data can be continued, an LZW or Deflate stream cannot. */
std::vector<uint16_t> pendingStripSchemes()
{
    std::vector<uint16_t> schemes;
    schemes.reserve(3);
    for (const int scheme :
         {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_ADOBE_DEFLATE})
    {
        if (TIFFIsCODECConfigured(static_cast<uint16_t>(scheme)))
        {
            schemes.push_back(static_cast<uint16_t>(scheme));
        }
    }
    return schemes;
}

constexpr uint32_t kGrowWidth = 16;
constexpr uint32_t kGrowRows = 8; /* rows per strip */
constexpr tmsize_t kGrowStrip = tmsize_t{kGrowWidth} * kGrowRows;

/* Distinct bytes for one strip of kGrowRows rows. */
std::vector<uint8_t> growStrip(unsigned seed)
{
    std::vector<uint8_t> data(static_cast<size_t>(kGrowStrip));
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = static_cast<uint8_t>((i * 7U + seed) & 0xFFU);
    }
    return data;
}

/* Set the tags of an 8-bit image of kGrowWidth columns; ImageLength is set
 * only if it is not 0. */
void setGrowTags(TIFF *tif, uint16_t scheme, uint32_t length,
                 uint32_t rowsPerStrip = kGrowRows)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kGrowWidth), 1);
    if (length != 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    }
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, scheme), 1);
    if (rowsPerStrip != 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
    }
}

/* Write strip, which may be modified in place, from a copy of data. */
tmsize_t writeStripCopy(TIFF *tif, uint32_t strip, std::vector<uint8_t> data)
{
    return TIFFWriteEncodedStrip(tif, strip, data.data(),
                                 static_cast<tmsize_t>(data.size()));
}

/* Check the decoded contents of a strip of the current directory. */
void expectStripData(TIFF *tif, uint32_t strip,
                     const std::vector<uint8_t> &expected)
{
    std::vector<uint8_t> actual(expected.size());
    ASSERT_EQ(TIFFReadEncodedStrip(tif, strip, actual.data(),
                                   static_cast<tmsize_t>(actual.size())),
              static_cast<tmsize_t>(actual.size()))
        << "strip " << strip;
    EXPECT_EQ(actual, expected) << "strip " << strip;
}

} // namespace

/*
 * A contiguous image grows by strips only after ImageLength is increased.
 * The first strip past the end was accepted: growing the strip arrays left
 * the strips per image at the count for the old length, so that the strip
 * was taken to start at row 0 (review of #1186).
 */
TEST(StripIOWriteEncoded, StripPastImageLengthIsRefusedUntilItIsIncreased)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        const auto first = growStrip(1);
        const auto second = growStrip(2);
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, kGrowRows));
            ASSERT_EQ(writeStripCopy(t, 0, first), kGrowStrip);
            EXPECT_EQ(writeStripCopy(t, 1, second), -1);
            EXPECT_TRUE(cap.errorsContain(
                "Strip 1 starts at row 8, past the image length of 8 rows"));
            EXPECT_EQ(t->tif_dir.td_nstrips, 1U);
            /* The last strip can be short. */
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows + 1), 1);
            EXPECT_EQ(writeStripCopy(t, 1, second), kGrowStrip);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2 * kGrowRows), 1);
            EXPECT_EQ(writeStripCopy(t, 1, second), kGrowStrip);
            EXPECT_EQ(t->tif_dir.td_row, kGrowRows);
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 2U);
        expectStripData(tif.get(), 0, first);
        expectStripData(tif.get(), 1, second);
    }
}

/*
 * TIFFWriteRawStrip() does not count rows, and can still store a strip past
 * ImageLength.  Such a strip starts at its own row, not at row 0, when it is
 * then encoded.
 */
TEST(StripIOWriteEncoded, StripGrownByARawWriteStartsAtItsOwnRow)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, kGrowRows));
    auto raw = growStrip(1);
    ASSERT_EQ(TIFFWriteRawStrip(t, 0, raw.data(), kGrowStrip), kGrowStrip);
    ASSERT_EQ(TIFFWriteRawStrip(t, 1, raw.data(), kGrowStrip), kGrowStrip);
    EXPECT_EQ(writeStripCopy(t, 1, raw), -1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2 * kGrowRows), 1);
    EXPECT_EQ(writeStripCopy(t, 1, raw), kGrowStrip);
    EXPECT_EQ(t->tif_dir.td_row, kGrowRows);
    EXPECT_EQ(t->tif_dir.td_stripsperimage, 2U);
}

/*
 * The first strip can be written before ImageLength is set: it starts at row
 * 0, which no length can put past the end.
 */
TEST(StripIOWriteEncoded, FirstStripIsAcceptedBeforeImageLengthIsSet)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        const auto data = growStrip(3);
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(setGrowTags(tif.get(), scheme, 0));
            EXPECT_EQ(writeStripCopy(tif.get(), 0, data), kGrowStrip);
            EXPECT_EQ(writeStripCopy(tif.get(), 1, data), -1);
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, kGrowRows),
                      1);
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        expectStripData(tif.get(), 0, data);
    }
}

/* Separate planes: a strip starts at its row within its own plane. */
TEST(StripIOWriteEncoded, SeparatePlaneStripsAreCheckedWithinTheirPlane)
{
    const auto data = growStrip(4);
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 2 * kGrowRows));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
    EXPECT_EQ(writeStripCopy(t, 5, data), kGrowStrip);
    EXPECT_EQ(t->tif_dir.td_row, kGrowRows);
    EXPECT_EQ(writeStripCopy(t, 6, data), -1);
    EXPECT_TRUE(cap.errorsContain(
        "Can not grow image by strips when using separate planes"));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
    EXPECT_EQ(writeStripCopy(t, 4, data), kGrowStrip);
    EXPECT_EQ(writeStripCopy(t, 5, data), -1);
    EXPECT_TRUE(cap.errorsContain(
        "Strip 5 starts at row 8, past the image length of 8 rows"));
}

/*
 * A refused strip number leaves a strip that TIFFWriteScanline() is writing
 * as it was.  The strip was flushed first, which ends an LZW or Deflate
 * stream, and past ImageLength the current strip and the write buffer were
 * replaced too, so that the next row could not be written.
 */
TEST(StripIOWriteEncoded, RefusedStripKeepsThePendingScanlineStrip)
{
    static const struct
    {
        const char *name;
        uint32_t length; /* ImageLength for the refused write */
        uint32_t strip;
        bool raw;
    } kRefusals[] = {{"past ImageLength", kGrowRows, 1, false},
                     {"out of range", 2 * kGrowRows, 9, false},
                     {"raw, out of range", 2 * kGrowRows, 9, true}};
    for (const uint16_t scheme : pendingStripSchemes())
    {
        for (const auto &refusal : kRefusals)
        {
            SCOPED_TRACE(::testing::Message()
                         << "compression " << scheme << ", " << refusal.name);
            const auto data = growStrip(5);
            MemoryTiff mt;
            ErrorCapture cap;
            {
                auto tif = adopt(mt.open("w", cap.options()));
                ASSERT_NE(tif, nullptr);
                TIFF *t = tif.get();
                ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 2 * kGrowRows));
                auto rows = data;
                ASSERT_EQ(TIFFWriteScanline(t, rows.data(), 0, 0), 1);
                ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, refusal.length),
                          1);
                auto other = growStrip(6);
                EXPECT_EQ(refusal.raw
                              ? TIFFWriteRawStrip(t, refusal.strip,
                                                  other.data(), kGrowStrip)
                              : TIFFWriteEncodedStrip(t, refusal.strip,
                                                      other.data(), kGrowStrip),
                          -1);
                for (uint32_t row = 1; row < kGrowRows; row++)
                {
                    ASSERT_EQ(
                        TIFFWriteScanline(
                            t, rows.data() + size_t{row} * kGrowWidth, row, 0),
                        1)
                        << "row " << row;
                }
            }
            auto tif = adopt(mt.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            expectStripData(tif.get(), 0, data);
        }
    }
}

/* ===================================================================
 * Writing again after TIFFWriteDirectory() failed (#1227)
 * =================================================================== */

namespace
{

/* Make TIFFWriteDirectory() fail while it writes the directory, after the
 * image data has reached the file. */
void failDirectoryWrite(TIFF *tif, MemoryTiff &mt)
{
    ASSERT_EQ(TIFFFlushData(tif), 1);
    mt.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteDirectory(tif), 0);
    mt.resetFaults();
}

} // namespace

/*
 * The strips written before the failure belong to the image as it was then.
 * With the layout changed, they were kept, and the directory described them
 * with the new tags.
 */
TEST(StripWriteAfterFailedDirectory, ChangedLayoutDropsTheOldStrips)
{
    static const struct
    {
        const char *name;
        uint32_t tag;
        uint32_t value;
    } kChanges[] = {
        {"ImageWidth", TIFFTAG_IMAGEWIDTH, 8},
        {"BitsPerSample", TIFFTAG_BITSPERSAMPLE, 4},
        {"SamplesPerPixel", TIFFTAG_SAMPLESPERPIXEL, 2},
        {"RowsPerStrip", TIFFTAG_ROWSPERSTRIP, 4},
        {"Photometric", TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE},
        {"FillOrder", TIFFTAG_FILLORDER, FILLORDER_LSB2MSB},
        {"SampleFormat", TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT},
        {"ImageDepth", TIFFTAG_IMAGEDEPTH, 2},
        {"PlanarConfiguration", TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE},
        {"Compression", TIFFTAG_COMPRESSION, COMPRESSION_PACKBITS}};
    for (const auto &change : kChanges)
    {
        if (change.tag == TIFFTAG_COMPRESSION &&
            !TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
        {
            continue;
        }
        SCOPED_TRACE(change.name);
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(
            setGrowTags(t, COMPRESSION_NONE, 3 * kGrowRows));
        for (uint32_t strip = 0; strip < 3; strip++)
        {
            ASSERT_EQ(writeStripCopy(t, strip, growStrip(strip)), kGrowStrip);
        }
        ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
        ASSERT_NE(TIFFGetStrileByteCount(t, 1), 0U);

        ASSERT_EQ(TIFFSetField(t, change.tag, change.value), 1);
        const tmsize_t size = TIFFStripSize(t);
        ASSERT_GT(size, 0);
        std::vector<uint8_t> data(static_cast<size_t>(size), 0x5A);
        EXPECT_EQ(TIFFWriteEncodedStrip(t, 0, data.data(), size), size);
        EXPECT_EQ(t->tif_dir.td_nstrips, TIFFNumberOfStrips(t));
        EXPECT_NE(TIFFGetStrileByteCount(t, 0), 0U);
        EXPECT_EQ(TIFFGetStrileByteCount(t, 1), 0U);
        EXPECT_EQ(TIFFGetStrileByteCount(t, 2), 0U);
    }
}

namespace
{

/* Codec settings which decide how a strip is decoded. */
struct CodecSetting
{
    const char *name;
    uint16_t scheme;
    uint16_t bits;
    uint32_t tag;
    int before;
    int after;
};

const CodecSetting kCodecSettings[] = {
    {"LZW Predictor", COMPRESSION_LZW, 8, TIFFTAG_PREDICTOR, PREDICTOR_NONE,
     PREDICTOR_HORIZONTAL},
    {"Deflate Predictor", COMPRESSION_ADOBE_DEFLATE, 8, TIFFTAG_PREDICTOR,
     PREDICTOR_HORIZONTAL, PREDICTOR_NONE},
    {"ZSTD Predictor", COMPRESSION_ZSTD, 8, TIFFTAG_PREDICTOR, PREDICTOR_NONE,
     PREDICTOR_HORIZONTAL},
    {"LZMA Predictor", COMPRESSION_LZMA, 8, TIFFTAG_PREDICTOR, PREDICTOR_NONE,
     PREDICTOR_HORIZONTAL},
    {"Group3Options", COMPRESSION_CCITTFAX3, 1, TIFFTAG_GROUP3OPTIONS, 0,
     GROUP3OPT_2DENCODING},
    /* The 1-D encoder does not use the reference line of the 2-D one, which
     * must still be released. */
    {"Group3Options 1-D", COMPRESSION_CCITTFAX3, 1, TIFFTAG_GROUP3OPTIONS,
     GROUP3OPT_2DENCODING, 0},
    {"FaxMode", COMPRESSION_CCITTFAX4, 1, TIFFTAG_FAXMODE, FAXMODE_NORTC,
     FAXMODE_NORTC | FAXMODE_BYTEALIGN},
    {"LercParameters", COMPRESSION_LERC, 8, TIFFTAG_LERC_ADD_COMPRESSION,
     LERC_ADD_COMPRESSION_NONE, LERC_ADD_COMPRESSION_DEFLATE},
    {"JPEGTablesMode", COMPRESSION_JPEG, 8, TIFFTAG_JPEGTABLESMODE,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF, 0}};

} // namespace

/* Codec settings change how the old strips decode just as the layout tags
 * do; setting the same value again does not. */
TEST(StripWriteAfterFailedDirectory, ChangedCodecSettingDropsTheOldStrips)
{
    for (const auto &setting : kCodecSettings)
    {
        if (!TIFFIsCODECConfigured(setting.scheme))
        {
            continue;
        }
        for (const bool change : {false, true})
        {
            SCOPED_TRACE(::testing::Message()
                         << setting.name << ", change " << change);
            MemoryTiff mt;
            ErrorCapture cap;
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                setGrowTags(t, setting.scheme, 2 * kGrowRows));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, setting.bits), 1);
            ASSERT_EQ(TIFFSetField(t, setting.tag, setting.before), 1);
            const tmsize_t size = TIFFStripSize(t);
            ASSERT_GT(size, 0);
            std::vector<uint8_t> data(static_cast<size_t>(size), 0x11);
            for (uint32_t strip = 0; strip < 2; strip++)
            {
                auto copy = data;
                ASSERT_EQ(TIFFWriteEncodedStrip(t, strip, copy.data(), size),
                          size);
            }
            ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
            const uint64_t stored = TIFFGetStrileByteCount(t, 1);
            ASSERT_NE(stored, 0U);
            ASSERT_EQ(TIFFSetField(t, setting.tag,
                                   change ? setting.after : setting.before),
                      1);
            auto copy = data;
            EXPECT_EQ(TIFFWriteEncodedStrip(t, 0, copy.data(), size), size);
            EXPECT_EQ(TIFFGetStrileByteCount(t, 1), change ? 0U : stored);
            ASSERT_EQ(TIFFWriteDirectory(t), 1);
            tif.reset();

            tif = adopt(mt.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            if (setting.tag == TIFFTAG_FAXMODE)
            {
                /* FaxMode is not stored in the file. */
                ASSERT_EQ(TIFFSetField(tif.get(), setting.tag,
                                       change ? setting.after : setting.before),
                          1);
            }
            expectStripData(tif.get(), 0, data);
            if (!change)
            {
                expectStripData(tif.get(), 1, data);
            }
        }
    }
}

/* Turning the predictor off also restores the byte swapping of the samples,
 * which the predictor does itself. */
TEST(StripWriteAfterFailedDirectory, PredictorTurnedOffSwapsTheSamples)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW not configured";
    }
    for (const char *mode : {"wl", "wb"})
    {
        SCOPED_TRACE(mode);
        const std::vector<uint16_t> data(size_t{kGrowWidth} * kGrowRows,
                                         0x1234);
        const tmsize_t size = kGrowStrip * tmsize_t{2};
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open(mode, cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_LZW, kGrowRows));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 16), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL),
                      1);
            auto copy = data;
            ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, copy.data(), size), size);
            ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_NONE), 1);
            copy = data;
            ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, copy.data(), size), size);
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        std::vector<uint16_t> actual(data.size());
        ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, actual.data(), size),
                  size);
        EXPECT_EQ(actual, data);
    }
}

/* Only a failed directory write starts another image.  A flush that succeeds
 * in update mode also allows tags to be changed, but the strips that the
 * application does not write again are still wanted. */
TEST(StripWriteAfterFlush, ChangedTagKeepsTheUntouchedStrips)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW not configured";
    }
    for (const char *mode : {"w", "w8"})
    {
        SCOPED_TRACE(mode);
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open(mode, cap.options()));
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setGrowTags(tif.get(), COMPRESSION_LZW, 2 * kGrowRows));
            /* A short strip 0, so that writing it again moves it. */
            ASSERT_EQ(writeStripCopy(tif.get(), 0,
                                     std::vector<uint8_t>(kGrowStrip, 1)),
                      kGrowStrip);
            ASSERT_EQ(writeStripCopy(tif.get(), 1, growStrip(1)), kGrowStrip);
        }
        {
            auto tif = adopt(mt.open("r+", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_EQ(writeStripCopy(t, 0, growStrip(2)), kGrowStrip);
            ASSERT_EQ(TIFFFlush(t), 1);
            ASSERT_EQ(
                TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE),
                1);
            ASSERT_EQ(writeStripCopy(t, 0, growStrip(3)), kGrowStrip);
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        expectStripData(tif.get(), 0, growStrip(3));
        expectStripData(tif.get(), 1, growStrip(1));
    }
}

/* The same after a directory write that failed, if a flush then writes the
 * strip arrays.  The checkpoint lets the directory be written in place, so
 * that the failure leaves it attached to the file. */
TEST(StripWriteAfterFlush, FlushAfterAFailedDirectoryKeepsTheStrips)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW not configured";
    }
    MemoryTiff mt;
    ErrorCapture cap;
    {
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            setGrowTags(tif.get(), COMPRESSION_LZW, 2 * kGrowRows));
        ASSERT_EQ(
            writeStripCopy(tif.get(), 0, std::vector<uint8_t>(kGrowStrip, 1)),
            kGrowStrip);
        ASSERT_EQ(writeStripCopy(tif.get(), 1, growStrip(1)), kGrowStrip);
    }
    {
        auto tif = adopt(mt.open("r+", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFCheckpointDirectory(t), 1);
        ASSERT_EQ(writeStripCopy(t, 0, growStrip(2)), kGrowStrip);
        ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
        ASSERT_NE(t->tif_dir.td_dirwritefailed, 0);
        ASSERT_EQ(TIFFFlush(t), 1);
        EXPECT_EQ(t->tif_dir.td_dirwritefailed, 0);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE),
                  1);
        ASSERT_EQ(writeStripCopy(t, 0, growStrip(3)), kGrowStrip);
    }
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    expectStripData(tif.get(), 0, growStrip(3));
    expectStripData(tif.get(), 1, growStrip(1));
}

/* A failed write of image data discards the rows that were buffered.  The
 * directory can then be written, but the strip has to be written again. */
TEST(StripWriteAfterFailedDirectory, StripLostByAFailedFlushCanBeWrittenAgain)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        for (const bool again : {false, true})
        {
            SCOPED_TRACE(::testing::Message()
                         << "compression " << scheme << ", again " << again);
            MemoryTiff mt;
            ErrorCapture cap;
            {
                auto tif = adopt(mt.open("w", cap.options()));
                ASSERT_NE(tif, nullptr);
                TIFF *t = tif.get();
                ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 2 * kGrowRows));
                ASSERT_EQ(writeStripCopy(t, 0, growStrip(0)), kGrowStrip);
                auto rows = growStrip(1);
                for (uint32_t row = 0; row < kGrowRows; row++)
                {
                    ASSERT_EQ(TIFFWriteScanline(
                                  t, rows.data() + size_t{row} * kGrowWidth,
                                  kGrowRows + row, 0),
                              1);
                }
                mt.failWritesAfter(0);
                EXPECT_EQ(TIFFWriteDirectory(t), 0);
                mt.resetFaults();
                EXPECT_TRUE(cap.errorsContain("before directory write"));
                if (again)
                {
                    EXPECT_EQ(writeStripCopy(t, 1, growStrip(1)), kGrowStrip);
                }
                EXPECT_EQ(TIFFWriteDirectory(t), 1);
            }
            auto tif = adopt(mt.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            expectStripData(tif.get(), 0, growStrip(0));
            if (again)
            {
                expectStripData(tif.get(), 1, growStrip(1));
            }
            else
            {
                EXPECT_EQ(TIFFGetStrileByteCount(tif.get(), 1), 0U);
            }
        }
    }
}

/* With the same layout the strips are still the image's: the application can
 * write the missing or damaged ones again and retry the directory. */
TEST(StripWriteAfterFailedDirectory, SameLayoutKeepsTheOldStrips)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 2 * kGrowRows));
            ASSERT_EQ(writeStripCopy(t, 0, growStrip(0)), kGrowStrip);
            ASSERT_EQ(writeStripCopy(t, 1, growStrip(1)), kGrowStrip);
            ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
            /* The same values again, and a longer image. */
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 3 * kGrowRows));
            EXPECT_EQ(writeStripCopy(t, 1, growStrip(7)), kGrowStrip);
            EXPECT_EQ(writeStripCopy(t, 2, growStrip(2)), kGrowStrip);
            EXPECT_EQ(TIFFWriteDirectory(t), 1);
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        expectStripData(tif.get(), 0, growStrip(0));
        expectStripData(tif.get(), 1, growStrip(7));
        expectStripData(tif.get(), 2, growStrip(2));
    }
}

/* A new layout written by scanline starts its first strip afresh. */
TEST(StripWriteAfterFailedDirectory, ChangedLayoutCanBeWrittenByScanline)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        const auto data = growStrip(8);
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, kGrowRows));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 16), 1);
            std::vector<uint16_t> wide(kGrowWidth, 0x1234);
            for (uint32_t row = 0; row < kGrowRows; row++)
            {
                ASSERT_EQ(TIFFWriteScanline(t, wide.data(), row, 0), 1);
            }
            ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, kGrowRows));
            auto rows = data;
            for (uint32_t row = 0; row < kGrowRows; row++)
            {
                ASSERT_EQ(
                    TIFFWriteScanline(t, rows.data() + size_t{row} * kGrowWidth,
                                      row, 0),
                    1)
                    << "row " << row;
            }
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        EXPECT_GT(TIFFRawStripSize(tif.get(), 0), 0);
        expectStripData(tif.get(), 0, data);
    }
}

/* Tiles are dropped in the same way when their size changes. */
TEST(StripWriteAfterFailedDirectory, ChangedTileSizeDropsTheOldTiles)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 32), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 32), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, 16), 1);
    std::vector<uint8_t> tile(size_t{32} * 16, 0x33);
    for (uint32_t i = 0; i < 4; i++)
    {
        ASSERT_EQ(TIFFWriteEncodedTile(t, i, tile.data(), 256), 256);
    }
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 32), 1);
    EXPECT_EQ(TIFFWriteEncodedTile(t, 1, tile.data(), 512), 512);
    EXPECT_EQ(t->tif_dir.td_nstrips, 2U);
    EXPECT_EQ(TIFFGetStrileByteCount(t, 0), 0U);
    EXPECT_EQ(TIFFGetStrileByteCount(t, 1), 512U);
}

/* A tile lost by a failed flush can be written again too. */
TEST(StripWriteAfterFailedDirectory, TileLostByAFailedFlushCanBeWrittenAgain)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        const std::vector<uint8_t> data(size_t{16} * 16, 0x33);
        const tmsize_t size = 256;
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 16));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 16), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 16), 1);
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, 16), 1);
            auto copy = data;
            mt.failWritesAfter(0);
            EXPECT_EQ(TIFFWriteEncodedTile(t, 0, copy.data(), size), -1);
            mt.resetFaults();
            copy = data;
            EXPECT_EQ(TIFFWriteEncodedTile(t, 0, copy.data(), size), size);
            EXPECT_EQ(TIFFWriteDirectory(t), 1);
        }
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> actual(data.size());
        ASSERT_EQ(TIFFReadEncodedTile(tif.get(), 0, actual.data(), size), size);
        EXPECT_EQ(actual, data);
    }
}

/*
 * PixarLog and SGILog store one format whatever the data format of the
 * application, and BitsPerSample and SampleFormat describe it in the file.
 * Setting the application's values again is not a change of layout.
 */
TEST(StripWriteAfterFailedDirectory, CodecsThatRewriteTheirTagsKeepTheStrips)
{
    static const struct
    {
        uint16_t scheme;
        uint16_t photometric;
        uint32_t formatTag;
        int format;
    } kCodecs[] = {{COMPRESSION_PIXARLOG, PHOTOMETRIC_MINISBLACK,
                    TIFFTAG_PIXARLOGDATAFMT, PIXARLOGDATAFMT_FLOAT},
                   {COMPRESSION_SGILOG, PHOTOMETRIC_LOGL, TIFFTAG_SGILOGDATAFMT,
                    SGILOGDATAFMT_FLOAT}};
    for (const auto &codec : kCodecs)
    {
        for (const bool setAgain : {false, true})
        {
            if (!TIFFIsCODECConfigured(codec.scheme))
            {
                continue;
            }
            SCOPED_TRACE(::testing::Message() << "compression " << codec.scheme
                                              << ", set again " << setAgain);
            MemoryTiff mt;
            ErrorCapture cap;
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                setGrowTags(t, codec.scheme, 2 * kGrowRows));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, codec.photometric),
                      1);
            ASSERT_EQ(TIFFSetField(t, codec.formatTag, codec.format), 1);
            std::vector<float> data(size_t{kGrowWidth} * kGrowRows, 0.5F);
            const tmsize_t size =
                kGrowStrip * static_cast<tmsize_t>(sizeof(float));
            ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, data.data(), size), size);
            ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
            const uint64_t stored = TIFFGetStrileByteCount(t, 0);
            ASSERT_NE(stored, 0U);
            if (setAgain)
            {
                ASSERT_EQ(TIFFSetField(t, codec.formatTag, codec.format), 1);
            }
            EXPECT_EQ(TIFFWriteEncodedStrip(t, 1, data.data(), size), size);
            EXPECT_EQ(TIFFGetStrileByteCount(t, 0), stored);
        }
    }
}

namespace
{

/* The BitsPerSample and SampleFormat of the application's samples. */
struct SampleType
{
    uint16_t bits;
    uint16_t format;
};

/* A PixarLog or SGILog image, for which the codec guesses the data format of
 * the application from its tags. */
struct GuessedImage
{
    uint16_t scheme;
    uint16_t photometric;
    uint16_t samples;
    uint32_t formatTag;
};

const GuessedImage kPixarLogImage = {
    COMPRESSION_PIXARLOG, PHOTOMETRIC_MINISBLACK, 1, TIFFTAG_PIXARLOGDATAFMT};
const GuessedImage kLogLImage = {COMPRESSION_SGILOG, PHOTOMETRIC_LOGL, 1,
                                 TIFFTAG_SGILOGDATAFMT};
const GuessedImage kLogLuvImage = {COMPRESSION_SGILOG, PHOTOMETRIC_LOGLUV, 3,
                                   TIFFTAG_SGILOGDATAFMT};

void setSampleType(TIFF *tif, const SampleType &type)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, type.bits), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, type.format), 1);
}

void setGuessedTags(TIFF *tif, const GuessedImage &image,
                    const SampleType &type)
{
    ASSERT_NO_FATAL_FAILURE(setGrowTags(tif, image.scheme, 2 * kGrowRows));
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, image.samples), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_NO_FATAL_FAILURE(setSampleType(tif, type));
}

/* The bytes of rows of samples of a type. */
std::vector<uint8_t> typedSamples(const GuessedImage &image,
                                  const SampleType &type, uint32_t rows)
{
    const size_t count = size_t{kGrowWidth} * rows * image.samples;
    const size_t width = type.bits / 8U;
    std::vector<uint8_t> data(count * width);
    for (size_t i = 0; i < count; i++)
    {
        const auto step = static_cast<unsigned int>((i % 7) + 1);
        uint8_t *sample = data.data() + (i * width);
        if (type.bits == 32)
        {
            const float value = 0.125F * static_cast<float>(step);
            std::memcpy(sample, &value, sizeof(value));
        }
        else if (type.bits == 16)
        {
            const auto value = static_cast<uint16_t>(step * 4000);
            std::memcpy(sample, &value, sizeof(value));
        }
        else
        {
            *sample = static_cast<uint8_t>(step * 30);
        }
    }
    return data;
}

/* Write a strip of samples of a type; the size does not depend on the
 * tags. */
tmsize_t writeTypedStrip(TIFF *tif, uint32_t strip, const GuessedImage &image,
                         const SampleType &type, tmsize_t &size)
{
    std::vector<uint8_t> data = typedSamples(image, type, kGrowRows);
    size = static_cast<tmsize_t>(data.size());
    return TIFFWriteEncodedStrip(tif, strip, data.data(), size);
}

/* The stored bytes of a strip or tile of the first directory of a file. */
std::vector<uint8_t> storedStrip(MemoryTiff &mt, uint32_t strip)
{
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    if (tif == nullptr)
    {
        return {};
    }
    std::vector<uint8_t> raw(
        static_cast<size_t>(TIFFGetStrileByteCount(tif.get(), strip)));
    const auto size = static_cast<tmsize_t>(raw.size());
    if (raw.empty() ||
        (TIFFIsTiled(tif.get())
             ? TIFFReadRawTile(tif.get(), strip, raw.data(), size)
             : TIFFReadRawStrip(tif.get(), strip, raw.data(), size)) != size)
    {
        return {};
    }
    return raw;
}

/* The stored bytes of a strip written on a new handle. */
std::vector<uint8_t> freshStrip(const GuessedImage &image,
                                const SampleType &type)
{
    MemoryTiff mt;
    ErrorCapture cap;
    {
        auto tif = adopt(mt.open("w", cap.options()));
        if (tif == nullptr)
        {
            return {};
        }
        setGuessedTags(tif.get(), image, type);
        tmsize_t size = 0;
        const tmsize_t written =
            writeTypedStrip(tif.get(), 0, image, type, size);
        EXPECT_EQ(written, size);
    }
    return storedStrip(mt, 0);
}

} // namespace

/*
 * PixarLog and SGILog guess the data format of the application from
 * BitsPerSample and SampleFormat, unless it sets the format itself.  The
 * guess was kept when those tags were changed after the failure, so that the
 * new samples were encoded as if they were of the old type.  Each strip must
 * be stored as on a new handle.
 */
TEST(StripWriteAfterFailedDirectory, ChangedSampleTypeIsGuessedAgain)
{
    const SampleType u8 = {8, SAMPLEFORMAT_UINT};
    const SampleType u16 = {16, SAMPLEFORMAT_UINT};
    const SampleType i16 = {16, SAMPLEFORMAT_INT};
    const SampleType f32 = {32, SAMPLEFORMAT_IEEEFP};
    const struct
    {
        const char *name;
        GuessedImage image;
        SampleType before;
        SampleType after;
    } kChanges[] = {{"PixarLog 8 to 16 bits", kPixarLogImage, u8, u16},
                    {"PixarLog 8 bits to float", kPixarLogImage, u8, f32},
                    {"PixarLog 16 to 8 bits", kPixarLogImage, u16, u8},
                    {"PixarLog 16 bits to float", kPixarLogImage, u16, f32},
                    {"PixarLog float to 8 bits", kPixarLogImage, f32, u8},
                    {"PixarLog float to 16 bits", kPixarLogImage, f32, u16},
                    {"PixarLog float again", kPixarLogImage, f32, f32},
                    {"LogL 16 bits to float", kLogLImage, i16, f32},
                    {"LogL float to 16 bits", kLogLImage, f32, i16},
                    {"LogL float again", kLogLImage, f32, f32},
                    {"LogLuv 16 bits to float", kLogLuvImage, i16, f32},
                    {"LogLuv float to 16 bits", kLogLuvImage, f32, i16},
                    {"LogLuv float again", kLogLuvImage, f32, f32}};
    for (const auto &change : kChanges)
    {
        if (!TIFFIsCODECConfigured(change.image.scheme))
        {
            continue;
        }
        SCOPED_TRACE(change.name);
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                setGuessedTags(t, change.image, change.before));
            tmsize_t size = 0;
            for (uint32_t strip = 0; strip < 2; strip++)
            {
                const tmsize_t written = writeTypedStrip(t, strip, change.image,
                                                         change.before, size);
                ASSERT_EQ(written, size);
            }
            ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
            ASSERT_NO_FATAL_FAILURE(setSampleType(t, change.after));
            const tmsize_t written =
                writeTypedStrip(t, 0, change.image, change.after, size);
            EXPECT_EQ(written, size);
        }
        const auto expected = freshStrip(change.image, change.after);
        ASSERT_FALSE(expected.empty());
        EXPECT_EQ(storedStrip(mt, 0), expected);
        /* The stored format does not depend on the sample type, so the strip
         * that was not written again is still valid. */
        EXPECT_EQ(storedStrip(mt, 1), freshStrip(change.image, change.before));
    }
}

/*
 * The guess is kept if the application does not set BitsPerSample and
 * SampleFormat, or sets one of them to the value that it has.
 */
TEST(StripWriteAfterFailedDirectory, UnchangedSampleTypeKeepsTheGuess)
{
    const SampleType f32 = {32, SAMPLEFORMAT_IEEEFP};
    for (const auto &image : {kPixarLogImage, kLogLImage, kLogLuvImage})
    {
        if (!TIFFIsCODECConfigured(image.scheme))
        {
            continue;
        }
        const auto expected = freshStrip(image, f32);
        ASSERT_FALSE(expected.empty());
        for (const uint32_t tag : {uint32_t{0}, uint32_t{TIFFTAG_BITSPERSAMPLE},
                                   uint32_t{TIFFTAG_SAMPLEFORMAT}})
        {
            SCOPED_TRACE(::testing::Message()
                         << "compression " << image.scheme << ", photometric "
                         << image.photometric << ", tag " << tag);
            MemoryTiff mt;
            ErrorCapture cap;
            {
                auto tif = adopt(mt.open("w", cap.options()));
                ASSERT_NE(tif, nullptr);
                TIFF *t = tif.get();
                ASSERT_NO_FATAL_FAILURE(setGuessedTags(t, image, f32));
                tmsize_t size = 0;
                tmsize_t written = writeTypedStrip(t, 0, image, f32, size);
                ASSERT_EQ(written, size);
                ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
                int before = 0;
                ASSERT_EQ(TIFFGetField(t, image.formatTag, &before), 1);
                if (tag != 0)
                {
                    ASSERT_EQ(TIFFSetField(t, tag,
                                           tag == TIFFTAG_BITSPERSAMPLE
                                               ? f32.bits
                                               : f32.format),
                              1);
                }
                int after = 0;
                ASSERT_EQ(TIFFGetField(t, image.formatTag, &after), 1);
                EXPECT_EQ(after, before);
                written = writeTypedStrip(t, 1, image, f32, size);
                EXPECT_EQ(written, size);
            }
            EXPECT_EQ(storedStrip(mt, 0), expected);
            EXPECT_EQ(storedStrip(mt, 1), expected);
        }
    }
}

namespace
{

/* How a test writes the image. */
enum class WriteUnit : std::uint8_t
{
    Strip,
    Tile,
    Scanline
};

/* A data format of a codec that describes its stored data with other values
 * of BitsPerSample, SampleFormat and SamplesPerPixel than the application's,
 * and those values. */
struct RewrittenFormat
{
    const char *name;
    GuessedImage image;
    SampleType type;
    int dataFormat;
    SampleType fileType;
    uint16_t fileSamples;
};

const SampleType kLogFileType = {16, SAMPLEFORMAT_INT};
const SampleType kPixarFileType = {8, SAMPLEFORMAT_UINT};

const RewrittenFormat kRewrittenFormats[] = {
    {"LogL float", kLogLImage, SampleType{32, SAMPLEFORMAT_IEEEFP},
     SGILOGDATAFMT_FLOAT, kLogFileType, 1},
    {"LogL 16 bits", kLogLImage, SampleType{16, SAMPLEFORMAT_INT},
     SGILOGDATAFMT_16BIT, kLogFileType, 1},
    {"LogLuv float", kLogLuvImage, SampleType{32, SAMPLEFORMAT_IEEEFP},
     SGILOGDATAFMT_FLOAT, kLogFileType, 3},
    {"LogLuv 16 bits", kLogLuvImage, SampleType{16, SAMPLEFORMAT_INT},
     SGILOGDATAFMT_16BIT, kLogFileType, 3},
    {"LogLuv raw",
     GuessedImage{COMPRESSION_SGILOG, PHOTOMETRIC_LOGLUV, 1,
                  TIFFTAG_SGILOGDATAFMT},
     SampleType{32, SAMPLEFORMAT_UINT}, SGILOGDATAFMT_RAW, kLogFileType, 3},
    {"LogLuv24 float",
     GuessedImage{COMPRESSION_SGILOG24, PHOTOMETRIC_LOGLUV, 3,
                  TIFFTAG_SGILOGDATAFMT},
     SampleType{32, SAMPLEFORMAT_IEEEFP}, SGILOGDATAFMT_FLOAT, kLogFileType, 3},
    {"LogLuv24 raw",
     GuessedImage{COMPRESSION_SGILOG24, PHOTOMETRIC_LOGLUV, 1,
                  TIFFTAG_SGILOGDATAFMT},
     SampleType{32, SAMPLEFORMAT_UINT}, SGILOGDATAFMT_RAW, kLogFileType, 3},
    {"PixarLog float", kPixarLogImage, SampleType{32, SAMPLEFORMAT_IEEEFP},
     PIXARLOGDATAFMT_FLOAT, kPixarFileType, 1},
    {"PixarLog 16 bits", kPixarLogImage, SampleType{16, SAMPLEFORMAT_UINT},
     PIXARLOGDATAFMT_16BIT, kPixarFileType, 1},
    {"PixarLog 8 bits", kPixarLogImage, SampleType{8, SAMPLEFORMAT_UINT},
     PIXARLOGDATAFMT_8BIT, kPixarFileType, 1}};

constexpr uint32_t kRewrittenRows = 2 * kGrowRows; /* one tile, two strips */

size_t rewrittenRowSize(const RewrittenFormat &format)
{
    return size_t{kGrowWidth} * format.image.samples * (format.type.bits / 8U);
}

/* Set the tags of an image; the data format is set, or left to the guess. */
void setRewrittenTags(TIFF *tif, const RewrittenFormat &format, WriteUnit unit,
                      bool setFormat)
{
    ASSERT_NO_FATAL_FAILURE(setGuessedTags(tif, format.image, format.type));
    if (format.image.scheme == COMPRESSION_SGILOG24)
    {
        /* The default is random. */
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_SGILOGENCODE, SGILOGENCODE_NODITHER), 1);
    }
    if (unit == WriteUnit::Tile)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, kGrowWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, kRewrittenRows), 1);
    }
    if (setFormat)
    {
        ASSERT_EQ(TIFFSetField(tif, format.image.formatTag, format.dataFormat),
                  1);
    }
}

/* Write the whole image from a buffer of exactly its size. */
void writeRewrittenImage(TIFF *tif, const RewrittenFormat &format,
                         WriteUnit unit)
{
    const size_t row = rewrittenRowSize(format);
    std::vector<uint8_t> data =
        typedSamples(format.image, format.type, kRewrittenRows);
    ASSERT_EQ(data.size(), row * kRewrittenRows);
    const tmsize_t strip = static_cast<tmsize_t>(row) * kGrowRows;
    switch (unit)
    {
        case WriteUnit::Strip:
            ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, data.data(), strip), strip);
            ASSERT_EQ(TIFFWriteEncodedStrip(tif, 1, data.data() + strip, strip),
                      strip);
            break;
        case WriteUnit::Tile:
            /* The size of the tile is left to the library. */
            ASSERT_EQ(TIFFWriteEncodedTile(tif, 0, data.data(), -1), 2 * strip);
            break;
        case WriteUnit::Scanline:
            for (uint32_t y = 0; y < kRewrittenRows; y++)
            {
                ASSERT_EQ(TIFFWriteScanline(tif, data.data() + (y * row), y, 0),
                          1);
            }
            break;
    }
}

void expectSampleTags(TIFF *tif, const SampleType &type, uint16_t samples)
{
    uint16_t value = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &value), 1);
    EXPECT_EQ(value, type.bits);
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_SAMPLEFORMAT, &value), 1);
    EXPECT_EQ(value, type.format);
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &value), 1);
    EXPECT_EQ(value, samples);
}

/* The handle describes the samples of the application. */
void expectApplicationTags(TIFF *tif, const RewrittenFormat &format)
{
    ASSERT_NO_FATAL_FAILURE(
        expectSampleTags(tif, format.type, format.image.samples));
    const auto row = static_cast<tmsize_t>(rewrittenRowSize(format));
    EXPECT_EQ(TIFFScanlineSize(tif), row);
    if (TIFFIsTiled(tif))
    {
        EXPECT_EQ(TIFFTileSize(tif), row * kRewrittenRows);
    }
    else
    {
        EXPECT_EQ(TIFFStripSize(tif), row * kGrowRows);
    }
}

/* The file describes the stored data, and holds the same as another one. */
void expectSameImage(MemoryTiff &mt, MemoryTiff &fresh,
                     const RewrittenFormat &format, WriteUnit unit)
{
    {
        ErrorCapture cap;
        auto tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            expectSampleTags(tif.get(), format.fileType, format.fileSamples));
    }
    for (uint32_t strile = 0; strile < (unit == WriteUnit::Tile ? 1U : 2U);
         strile++)
    {
        const auto expected = storedStrip(fresh, strile);
        ASSERT_FALSE(expected.empty());
        EXPECT_EQ(storedStrip(mt, strile), expected);
    }
}

} // namespace

/*
 * PixarLog and SGILog change BitsPerSample, SampleFormat and SamplesPerPixel
 * for the file when the directory is written.  The changes were kept when
 * that failed, although the application goes on passing samples of the old
 * type.  The sizes of rows, strips and tiles were then wrong: they were stored
 * as garbage or in part, or read past the end of the buffer.  Try each write
 * that can fail, from that of the pending data on.
 */
TEST(StripWriteAfterFailedDirectory, CodecsThatRewriteTheirTagsRestoreThem)
{
    for (const auto &format : kRewrittenFormats)
    {
        if (!TIFFIsCODECConfigured(format.image.scheme))
        {
            continue;
        }
        for (const WriteUnit unit :
             {WriteUnit::Strip, WriteUnit::Tile, WriteUnit::Scanline})
        {
            for (const bool setFormat : {false, true})
            {
                SCOPED_TRACE(::testing::Message()
                             << format.name << ", unit "
                             << static_cast<int>(unit) << ", set format "
                             << setFormat);
                MemoryTiff fresh;
                {
                    auto tif = adopt(fresh.open("w"));
                    ASSERT_NE(tif, nullptr);
                    ASSERT_NO_FATAL_FAILURE(
                        setRewrittenTags(tif.get(), format, unit, setFormat));
                    ASSERT_NO_FATAL_FAILURE(
                        writeRewrittenImage(tif.get(), format, unit));
                }
                int failed = 1;
                uint64_t writes = 0;
                for (; failed != 0; writes++)
                {
                    ASSERT_LT(writes, 100U);
                    SCOPED_TRACE(::testing::Message()
                                 << "failing after " << writes << " writes");
                    MemoryTiff mt;
                    ErrorCapture cap;
                    {
                        auto tif = adopt(mt.open("w", cap.options()));
                        ASSERT_NE(tif, nullptr);
                        TIFF *t = tif.get();
                        ASSERT_NO_FATAL_FAILURE(
                            setRewrittenTags(t, format, unit, setFormat));
                        ASSERT_NO_FATAL_FAILURE(
                            writeRewrittenImage(t, format, unit));
                        mt.failWritesAfter(writes);
                        failed = TIFFWriteDirectory(t) == 0 ? 1 : 0;
                        mt.resetFaults();
                        if (failed != 0)
                        {
                            ASSERT_NO_FATAL_FAILURE(
                                expectApplicationTags(t, format));
                            ASSERT_NO_FATAL_FAILURE(
                                writeRewrittenImage(t, format, unit));
                            ASSERT_EQ(TIFFWriteDirectory(t), 1);
                        }
                    }
                    ASSERT_NO_FATAL_FAILURE(
                        expectSameImage(mt, fresh, format, unit));
                }
                EXPECT_GT(writes, 1U);
            }
        }
    }
}

/* Restoring the tags does not change what a repeated call writes. */
TEST(StripWriteAfterFailedDirectory, RetryStoresTheTagsOfTheFile)
{
    for (const auto &format : kRewrittenFormats)
    {
        if (!TIFFIsCODECConfigured(format.image.scheme))
        {
            continue;
        }
        SCOPED_TRACE(format.name);
        MemoryTiff fresh;
        {
            auto tif = adopt(fresh.open("w"));
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setRewrittenTags(tif.get(), format, WriteUnit::Strip, false));
            ASSERT_NO_FATAL_FAILURE(
                writeRewrittenImage(tif.get(), format, WriteUnit::Strip));
        }
        MemoryTiff mt;
        ErrorCapture cap;
        {
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                setRewrittenTags(t, format, WriteUnit::Strip, false));
            ASSERT_NO_FATAL_FAILURE(
                writeRewrittenImage(t, format, WriteUnit::Strip));
            for (int attempt = 0; attempt < 2; attempt++)
            {
                ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
                ASSERT_NO_FATAL_FAILURE(expectApplicationTags(t, format));
            }
            ASSERT_EQ(TIFFWriteDirectory(t), 1);
        }
        ASSERT_NO_FATAL_FAILURE(
            expectSameImage(mt, fresh, format, WriteUnit::Strip));
    }
}

/* A directory that no longer fits in its place is moved, by a nested call that
 * closes the encoder again. */
TEST(StripWriteAfterFailedDirectory, TagsAreRestoredWhenMovingADirectoryFails)
{
    const std::string description(200, 'x');
    for (const auto &format : kRewrittenFormats)
    {
        if (!TIFFIsCODECConfigured(format.image.scheme))
        {
            continue;
        }
        SCOPED_TRACE(format.name);
        MemoryTiff fresh;
        {
            auto tif = adopt(fresh.open("w"));
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setRewrittenTags(tif.get(), format, WriteUnit::Strip, true));
            ASSERT_NO_FATAL_FAILURE(
                writeRewrittenImage(tif.get(), format, WriteUnit::Strip));
        }
        int failed = 1;
        uint64_t writes = 0;
        for (; failed != 0; writes++)
        {
            ASSERT_LT(writes, 100U);
            SCOPED_TRACE(::testing::Message()
                         << "failing after " << writes << " writes");
            MemoryTiff mt;
            ErrorCapture cap;
            {
                auto tif = adopt(mt.open("w", cap.options()));
                ASSERT_NE(tif, nullptr);
                ASSERT_NO_FATAL_FAILURE(setRewrittenTags(
                    tif.get(), format, WriteUnit::Strip, true));
                ASSERT_NO_FATAL_FAILURE(
                    writeRewrittenImage(tif.get(), format, WriteUnit::Strip));
            }
            auto tif = adopt(mt.open("r+", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_EQ(
                TIFFSetField(t, format.image.formatTag, format.dataFormat), 1);
            ASSERT_EQ(
                TIFFSetField(t, TIFFTAG_IMAGEDESCRIPTION, description.c_str()),
                1);
            ASSERT_NO_FATAL_FAILURE(
                writeRewrittenImage(t, format, WriteUnit::Strip));
            mt.failWritesAfter(writes);
            failed = TIFFWriteDirectory(t) == 0 ? 1 : 0;
            mt.resetFaults();
            if (failed != 0)
            {
                ASSERT_NO_FATAL_FAILURE(expectApplicationTags(t, format));
            }
        }
        EXPECT_GT(writes, 2U);
    }
}

/* A data format set by the application is not a guess, and a guess is not
 * dropped while the codec is set up. */
TEST(StripWriteAfterFailedDirectory, SetOrActiveDataFormatIsKept)
{
    const SampleType f32 = {32, SAMPLEFORMAT_IEEEFP};
    const SampleType i16 = {16, SAMPLEFORMAT_INT};
    const struct
    {
        GuessedImage image;
        int floatFormat;
    } kCodecs[] = {{kPixarLogImage, PIXARLOGDATAFMT_FLOAT},
                   {kLogLImage, SGILOGDATAFMT_FLOAT}};
    /* What both codecs report when they have no data format. */
    const int unknown = -1;
    for (const auto &codec : kCodecs)
    {
        if (!TIFFIsCODECConfigured(codec.image.scheme))
        {
            continue;
        }
        for (const bool set : {false, true})
        {
            SCOPED_TRACE(::testing::Message()
                         << "compression " << codec.image.scheme << ", set "
                         << set);
            MemoryTiff mt;
            ErrorCapture cap;
            {
                auto tif = adopt(mt.open("w", cap.options()));
                ASSERT_NE(tif, nullptr);
                TIFF *t = tif.get();
                ASSERT_NO_FATAL_FAILURE(setGuessedTags(t, codec.image, f32));
                if (set)
                {
                    ASSERT_EQ(TIFFSetField(t, codec.image.formatTag,
                                           codec.floatFormat),
                              1);
                }
                tmsize_t size = 0;
                const tmsize_t written =
                    writeTypedStrip(t, 0, codec.image, f32, size);
                ASSERT_EQ(written, size);
                ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
                ASSERT_NO_FATAL_FAILURE(setSampleType(t, i16));
                int format = 0;
                ASSERT_EQ(TIFFGetField(t, codec.image.formatTag, &format), 1);
                EXPECT_EQ(format, set ? codec.floatFormat : unknown);
                ASSERT_NO_FATAL_FAILURE(setSampleType(t, f32));
            }
            /* The decoder guesses too. */
            auto tif = adopt(mt.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            std::vector<uint8_t> pixels(static_cast<size_t>(TIFFStripSize(t)));
            ASSERT_EQ(
                TIFFReadEncodedStrip(t, 0, pixels.data(),
                                     static_cast<tmsize_t>(pixels.size())),
                static_cast<tmsize_t>(pixels.size()));
            int before = 0;
            ASSERT_EQ(TIFFGetField(t, codec.image.formatTag, &before), 1);
            EXPECT_NE(before, unknown);
            ASSERT_NO_FATAL_FAILURE(setSampleType(t, f32));
            int after = 0;
            ASSERT_EQ(TIFFGetField(t, codec.image.formatTag, &after), 1);
            EXPECT_EQ(after, before);
        }
    }
}

namespace
{

/* A tag change after a failed directory write, for strips stored with one
 * compression scheme. */
struct RetryChange
{
    const char *name;
    uint16_t scheme;
    uint16_t bits;
    uint32_t tag;
    int before;
    int after;
};

/* Start a file with two strips of data, whose directory write fails. */
void startFailedImage(TIFF *t, MemoryTiff &mt, uint16_t scheme, uint16_t bits,
                      uint32_t tag, int value, std::vector<uint8_t> &data)
{
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 2 * kGrowRows));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, bits), 1);
    if (tag != 0)
    {
        ASSERT_EQ(TIFFSetField(t, tag, value), 1);
    }
    const tmsize_t size = TIFFStripSize(t);
    ASSERT_GT(size, 0);
    data.assign(static_cast<size_t>(size), 0x11);
    for (uint32_t strip = 0; strip < 2; strip++)
    {
        auto copy = data;
        ASSERT_EQ(TIFFWriteEncodedStrip(t, strip, copy.data(), size), size);
    }
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
}

/* The strips of the only directory of a file hold data. */
void expectFileStrips(MemoryTiff &mt, const std::vector<uint8_t> &data)
{
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    expectStripData(tif.get(), 0, data);
    expectStripData(tif.get(), 1, data);
}

const char kRetryRefused[] = "no longer match the strips or tiles";

} // namespace

/*
 * Repeating the directory write alone keeps the strips, so it is refused if
 * the tags have changed in a way that makes them decode differently.  With
 * the tags restored it succeeds.
 */
TEST(StripWriteAfterFailedDirectory, RetryThatWouldMisdescribeStripsIsRefused)
{
    static const RetryChange kChanges[] = {
        {"LZW Predictor on", COMPRESSION_LZW, 8, TIFFTAG_PREDICTOR,
         PREDICTOR_NONE, PREDICTOR_HORIZONTAL},
        {"Deflate Predictor off", COMPRESSION_ADOBE_DEFLATE, 8,
         TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL, PREDICTOR_NONE},
        {"Group3Options", COMPRESSION_CCITTFAX3, 1, TIFFTAG_GROUP3OPTIONS, 0,
         GROUP3OPT_2DENCODING},
        {"LercParameters", COMPRESSION_LERC, 8, TIFFTAG_LERC_ADD_COMPRESSION,
         LERC_ADD_COMPRESSION_NONE, LERC_ADD_COMPRESSION_DEFLATE},
        {"LERC SampleFormat", COMPRESSION_LERC, 8, TIFFTAG_SAMPLEFORMAT,
         SAMPLEFORMAT_UINT, SAMPLEFORMAT_INT},
        {"JPEG Photometric", COMPRESSION_JPEG, 8, TIFFTAG_PHOTOMETRIC,
         PHOTOMETRIC_MINISBLACK, PHOTOMETRIC_YCBCR},
        {"FillOrder", COMPRESSION_LZW, 8, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB,
         FILLORDER_LSB2MSB},
        {"Compression", COMPRESSION_LZW, 8, TIFFTAG_COMPRESSION,
         COMPRESSION_LZW, COMPRESSION_NONE},
        {"BitsPerSample", COMPRESSION_NONE, 8, TIFFTAG_BITSPERSAMPLE, 8, 4},
        {"SamplesPerPixel", COMPRESSION_NONE, 8, TIFFTAG_SAMPLESPERPIXEL, 1, 2},
        {"ImageWidth", COMPRESSION_NONE, 8, TIFFTAG_IMAGEWIDTH, kGrowWidth, 8},
        {"RowsPerStrip", COMPRESSION_NONE, 8, TIFFTAG_ROWSPERSTRIP, kGrowRows,
         4}};
    for (const auto &change : kChanges)
    {
        if (!TIFFIsCODECConfigured(change.scheme))
        {
            continue;
        }
        SCOPED_TRACE(change.name);
        std::vector<uint8_t> data;
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(startFailedImage(t, mt, change.scheme,
                                                 change.bits, change.tag,
                                                 change.before, data));
        const uint64_t stored = TIFFGetStrileByteCount(t, 1);
        ASSERT_NE(stored, 0U);

        ASSERT_EQ(TIFFSetField(t, change.tag, change.after), 1);
        EXPECT_FALSE(cap.errorsContain(kRetryRefused));
        EXPECT_EQ(TIFFWriteDirectory(t), 0);
        EXPECT_TRUE(cap.errorsContain(kRetryRefused));
        EXPECT_EQ(TIFFCheckpointDirectory(t), 0);
        EXPECT_EQ(TIFFRewriteDirectory(t), 0);
        EXPECT_EQ(TIFFFlush(t), 0);
        EXPECT_EQ(TIFFGetStrileByteCount(t, 1), stored);

        ASSERT_EQ(TIFFSetField(t, change.tag, change.before), 1);
        EXPECT_EQ(TIFFWriteDirectory(t), 1);
        tif.reset();
        expectFileStrips(mt, data);
    }
}

/* A change that does not affect decoding can be made before the retry, to
 * correct a tag. */
TEST(StripWriteAfterFailedDirectory, RetryWithAHarmlessChangeSucceeds)
{
    static const RetryChange kChanges[] = {
        {"Photometric", COMPRESSION_NONE, 8, TIFFTAG_PHOTOMETRIC,
         PHOTOMETRIC_MINISBLACK, PHOTOMETRIC_MINISWHITE},
        {"LZW Photometric", COMPRESSION_LZW, 8, TIFFTAG_PHOTOMETRIC,
         PHOTOMETRIC_MINISBLACK, PHOTOMETRIC_MINISWHITE},
        {"JPEG Photometric", COMPRESSION_JPEG, 8, TIFFTAG_PHOTOMETRIC,
         PHOTOMETRIC_MINISBLACK, PHOTOMETRIC_MINISWHITE},
        {"LERC Photometric", COMPRESSION_LERC, 8, TIFFTAG_PHOTOMETRIC,
         PHOTOMETRIC_MINISBLACK, PHOTOMETRIC_MINISWHITE},
        {"SampleFormat", COMPRESSION_LZW, 8, TIFFTAG_SAMPLEFORMAT,
         SAMPLEFORMAT_UINT, SAMPLEFORMAT_INT},
        {"PlanarConfiguration of one sample", COMPRESSION_LZW, 8,
         TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE},
        {"Group3Options fill bits", COMPRESSION_CCITTFAX3, 1,
         TIFFTAG_GROUP3OPTIONS, 0, GROUP3OPT_FILLBITS},
        /* These two are not stored in the file. */
        {"FaxMode", COMPRESSION_CCITTFAX4, 1, TIFFTAG_FAXMODE, FAXMODE_NORTC,
         FAXMODE_CLASSIC},
        {"JPEGTablesMode", COMPRESSION_JPEG, 8, TIFFTAG_JPEGTABLESMODE,
         JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF, 0}};
    for (const auto &change : kChanges)
    {
        if (!TIFFIsCODECConfigured(change.scheme))
        {
            continue;
        }
        SCOPED_TRACE(change.name);
        std::vector<uint8_t> data;
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(startFailedImage(t, mt, change.scheme,
                                                 change.bits, change.tag,
                                                 change.before, data));
        ASSERT_EQ(TIFFSetField(t, change.tag, change.after), 1);
        EXPECT_EQ(TIFFWriteDirectory(t), 1);
        tif.reset();
        expectFileStrips(mt, data);
    }
}

/* Replacing the JPEG tables that abbreviated strips refer to is refused. */
TEST(StripWriteAfterFailedDirectory, RetryWithOtherJPEGTablesIsRefused)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG not configured";
    }
    std::vector<uint8_t> data;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(
        startFailedImage(t, mt, COMPRESSION_JPEG, 8, 0, 0, data));
    uint32_t count = 0;
    const void *value = nullptr;
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_JPEGTABLES, &count, &value), 1);
    ASSERT_GT(count, 30U);
    const auto *bytes = static_cast<const uint8_t *>(value);
    const std::vector<uint8_t> tables(bytes, bytes + count);
    auto other = tables;
    other[20] ^= 1U; /* in the first quantisation table */
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_JPEGTABLES, count, other.data()), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 0);
    EXPECT_TRUE(cap.errorsContain(kRetryRefused));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_JPEGTABLES, count, tables.data()), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
    tif.reset();
    expectFileStrips(mt, data);
}

/* The number of strips in each plane decides which plane a strip belongs to,
 * so with separate planes ImageLength matters too. */
TEST(StripWriteAfterFailedDirectory, RetryWithOtherStripsPerPlaneIsRefused)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 2 * kGrowRows));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 2), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
    for (uint32_t strip = 0; strip < 4; strip++)
    {
        ASSERT_EQ(writeStripCopy(t, strip, growStrip(strip)), kGrowStrip);
    }
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 0);
    EXPECT_TRUE(cap.errorsContain(kRetryRefused));
    /* A shorter last strip in each plane changes nothing. */
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2 * kGrowRows - 1), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
    tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    expectStripData(tif.get(), 2, growStrip(2));
}

/* The last extra sample decides whether LERC stores alpha as a mask. */
TEST(StripWriteAfterFailedDirectory, RetryWithOtherLERCAlphaIsRefused)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LERC))
    {
        GTEST_SKIP() << "LERC not configured";
    }
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_LERC, kGrowRows));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 2), 1);
    const uint16_t unassociated = EXTRASAMPLE_UNASSALPHA;
    const uint16_t unspecified = EXTRASAMPLE_UNSPECIFIED;
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &unassociated), 1);
    std::vector<uint8_t> data(static_cast<size_t>(TIFFStripSize(t)), 0xFF);
    ASSERT_GT(writeStripCopy(t, 0, data), 0);
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &unspecified), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 0);
    EXPECT_TRUE(cap.errorsContain(kRetryRefused));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &unassociated), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
}

/* Without image data there is nothing for the tags to disagree with. */
TEST(StripWriteAfterFailedDirectory, RetryWithoutStripsAcceptsAnyChange)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, kGrowRows));
    ASSERT_EQ(TIFFWriteCheck(t, 0, "test"), 1);
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_NE(t->tif_dir.td_dirwritefailed, 0);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 16), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
}

/* In update mode the refusal comes before the directory in the file is
 * detached, so the file keeps it. */
TEST(StripWriteAfterFailedDirectory, RefusedRetryKeepsTheDirectoryInTheFile)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW not configured";
    }
    MemoryTiff mt;
    ErrorCapture cap;
    {
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            setGrowTags(tif.get(), COMPRESSION_LZW, 2 * kGrowRows));
        ASSERT_EQ(writeStripCopy(tif.get(), 0, growStrip(0)), kGrowStrip);
        ASSERT_EQ(writeStripCopy(tif.get(), 1, growStrip(1)), kGrowStrip);
    }
    {
        auto tif = adopt(mt.open("r+", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        /* Lets the directory be written in place. */
        ASSERT_EQ(TIFFCheckpointDirectory(t), 1);
        ASSERT_EQ(writeStripCopy(t, 1, growStrip(1)), kGrowStrip);
        ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
        const uint64_t diroff = t->tif_diroff;
        ASSERT_NE(diroff, 0U);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL), 1);
        EXPECT_EQ(TIFFRewriteDirectory(t), 0);
        EXPECT_TRUE(cap.errorsContain(kRetryRefused));
        EXPECT_EQ(t->tif_diroff, diroff);
    }
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    expectStripData(tif.get(), 0, growStrip(0));
    expectStripData(tif.get(), 1, growStrip(1));
}

/* A checkpoint that succeeds ends the recovery, as a flush does: tags changed
 * after it do not make a later write drop the strips. */
TEST(StripWriteAfterFailedDirectory, CheckpointEndsTheRecovery)
{
    std::vector<uint8_t> data;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(
        startFailedImage(t, mt, COMPRESSION_NONE, 8, 0, 0, data));
    ASSERT_NE(t->tif_dir.td_dirwritefailed, 0);
    ASSERT_EQ(TIFFCheckpointDirectory(t), 1);
    EXPECT_EQ(t->tif_dir.td_dirwritefailed, 0);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE), 1);
    ASSERT_EQ(writeStripCopy(t, 0, data), kGrowStrip);
    tif.reset();
    expectFileStrips(mt, data);
}

/*
 * The old strips are dropped only once the first write of the new image has
 * succeeded.  A write that fails, for whatever reason, leaves them, so that
 * the tags can be restored and the directory written.
 */
TEST(StripWriteAfterFailedDirectory, FailedReplacementKeepsTheOldStrips)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW not configured";
    }
    static const struct
    {
        const char *name;
        /* Makes a write that must fail. */
        tmsize_t (*write)(TIFF *, MemoryTiff &, uint8_t *);
    } kFailures[] = {
        {"strip out of range", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return TIFFWriteEncodedStrip(t, 9, buf, kGrowStrip); }},
        {"strip past ImageLength", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return TIFFWriteEncodedStrip(t, 2, buf, kGrowStrip); }},
        {"negative size", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return TIFFWriteEncodedStrip(t, 0, buf, -1); }},
        {"raw strip out of range", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return TIFFWriteRawStrip(t, 9, buf, kGrowStrip); }},
        {"scanline after a gap", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return tmsize_t{TIFFWriteScanline(t, buf, 3, 0)}; }},
        {"tile of a striped image", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return TIFFWriteEncodedTile(t, 0, buf, kGrowStrip); }},
        {"raw tile of a striped image", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         { return TIFFWriteRawTile(t, 0, buf, kGrowStrip); }},
        {"write error",
         [](TIFF *t, MemoryTiff &mt, uint8_t *buf)
         {
             mt.failWritesAfter(0);
             const tmsize_t n = TIFFWriteEncodedStrip(t, 0, buf, kGrowStrip);
             mt.resetFaults();
             return n;
         }},
        {"raw write error",
         [](TIFF *t, MemoryTiff &mt, uint8_t *buf)
         {
             mt.failWritesAfter(0);
             const tmsize_t n = TIFFWriteRawStrip(t, 0, buf, kGrowStrip);
             mt.resetFaults();
             return n;
         }},
        {"encoder setup",
         [](TIFF *t, MemoryTiff &, uint8_t *buf)
         {
             /* No predictor for 4 bits. */
             EXPECT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 4), 1);
             return TIFFWriteEncodedStrip(t, 0, buf, kGrowStrip / 2);
         }},
        {"encoder setup by a scanline past the end",
         [](TIFF *t, MemoryTiff &, uint8_t *buf)
         {
             EXPECT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 4), 1);
             return tmsize_t{TIFFWriteScanline(t, buf, 2 * kGrowRows, 0)};
         }},
        {"too many strips", [](TIFF *t, MemoryTiff &, uint8_t *buf)
         {
             EXPECT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 1), 1);
             EXPECT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 0x7FFFFFFF), 1);
             const tmsize_t n = TIFFWriteEncodedStrip(t, 0, buf, kGrowWidth);
             EXPECT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2 * kGrowRows), 1);
             return n;
         }}};
    for (const auto &failure : kFailures)
    {
        SCOPED_TRACE(failure.name);
        std::vector<uint8_t> data;
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(startFailedImage(t, mt, COMPRESSION_LZW, 8,
                                                 TIFFTAG_PREDICTOR,
                                                 PREDICTOR_NONE, data));
        const uint64_t offset = TIFFGetStrileOffset(t, 1);
        const uint64_t stored = TIFFGetStrileByteCount(t, 1);
        ASSERT_NE(stored, 0U);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL), 1);

        auto buf = growStrip(9);
        EXPECT_EQ(failure.write(t, mt, buf.data()), -1);
        EXPECT_EQ(t->tif_dir.td_nstrips, 2U);
        EXPECT_EQ(t->tif_dir.td_imagelength, 2 * kGrowRows);
        EXPECT_EQ(TIFFGetStrileOffset(t, 1), offset);
        EXPECT_EQ(TIFFGetStrileByteCount(t, 1), stored);
        EXPECT_EQ(TIFFWriteDirectory(t), 0);

        /* The tags are not frozen by the failure. */
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_NONE), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, kGrowRows), 1);
        /* The old image can also be continued. */
        EXPECT_EQ(writeStripCopy(t, 0, data), kGrowStrip);
        EXPECT_EQ(TIFFGetStrileByteCount(t, 1), stored);
        EXPECT_EQ(TIFFWriteDirectory(t), 1);
        tif.reset();
        expectFileStrips(mt, data);
    }
}

/* After a refused write the replacement can still be written. */
TEST(StripWriteAfterFailedDirectory, ReplacementCanFollowARefusedWrite)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW not configured";
    }
    for (const bool scanline : {false, true})
    {
        SCOPED_TRACE(::testing::Message() << "scanline " << scanline);
        std::vector<uint8_t> data;
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(startFailedImage(t, mt, COMPRESSION_LZW, 8,
                                                 TIFFTAG_PREDICTOR,
                                                 PREDICTOR_NONE, data));
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL), 1);
        EXPECT_EQ(writeStripCopy(t, 9, data), -1);
        auto rows = growStrip(3);
        if (scanline)
        {
            for (uint32_t row = 0; row < kGrowRows; row++)
            {
                ASSERT_EQ(
                    TIFFWriteScanline(t, rows.data() + size_t{row} * kGrowWidth,
                                      row, 0),
                    1);
            }
        }
        else
        {
            ASSERT_EQ(writeStripCopy(t, 0, rows), kGrowStrip);
        }
        EXPECT_EQ(TIFFGetStrileByteCount(t, 1), 0U);
        EXPECT_EQ(TIFFWriteDirectory(t), 1);
        tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        expectStripData(tif.get(), 0, growStrip(3));
    }
}

/* The same for tiles. */
TEST(StripWriteAfterFailedDirectory, FailedReplacementKeepsTheOldTiles)
{
    const std::vector<uint8_t> data(256, 0x33);
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 16));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 32), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, 16), 1);
    std::vector<uint8_t> buf = data;
    ASSERT_EQ(TIFFWriteEncodedTile(t, 0, buf.data(), 256), 256);
    ASSERT_EQ(TIFFWriteEncodedTile(t, 1, buf.data(), 256), 256);
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 32), 1);

    buf.resize(512);
    EXPECT_EQ(TIFFWriteEncodedTile(t, 1, buf.data(), 512), -1);
    EXPECT_EQ(TIFFWriteRawTile(t, 1, buf.data(), 512), -1);
    EXPECT_EQ(TIFFWriteTile(t, buf.data(), 0, 16, 0, 0), -1);
    EXPECT_EQ(TIFFWriteEncodedStrip(t, 0, buf.data(), 512), -1);
    mt.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteTile(t, buf.data(), 0, 0, 0, 0), -1);
    EXPECT_EQ(TIFFWriteRawTile(t, 0, buf.data(), 512), -1);
    mt.resetFaults();
    EXPECT_EQ(t->tif_dir.td_nstrips, 2U);
    EXPECT_EQ(TIFFGetStrileByteCount(t, 0), 256U);
    EXPECT_EQ(TIFFGetStrileByteCount(t, 1), 256U);
    EXPECT_EQ(TIFFWriteDirectory(t), 0);
    EXPECT_TRUE(cap.errorsContain(kRetryRefused));

    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 16), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
    tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t tile = 0; tile < 2; tile++)
    {
        std::vector<uint8_t> actual(data.size());
        ASSERT_EQ(TIFFReadEncodedTile(tif.get(), tile, actual.data(), 256),
                  256);
        EXPECT_EQ(actual, data);
    }
}

/* TIFFWriteCheck() starts the new image when the application calls it. */
TEST(StripWriteAfterFailedDirectory, WriteCheckDropsTheStripsOnlyOnSuccess)
{
    std::vector<uint8_t> data;
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(
        startFailedImage(t, mt, COMPRESSION_NONE, 8, 0, 0, data));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 16), 1);
    EXPECT_EQ(TIFFWriteCheck(t, 1, "test"), 0);
    EXPECT_NE(TIFFGetStrileByteCount(t, 0), 0U);
    EXPECT_EQ(TIFFWriteCheck(t, 0, "test"), 1);
    EXPECT_EQ(TIFFGetStrileByteCount(t, 0), 0U);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
}

namespace
{

/* A codec for the ImageLength tests, with the format it needs. */
struct LengthCodec
{
    const char *name;
    uint16_t scheme;
    uint16_t bits;
    uint16_t samples;
    /* The strips record how many rows they hold. */
    bool storesHeight;
};

const LengthCodec kLengthCodecs[] = {
    {"none", COMPRESSION_NONE, 8, 1, false},
    {"LZW", COMPRESSION_LZW, 8, 1, false},
    {"PackBits", COMPRESSION_PACKBITS, 8, 1, false},
    {"Deflate", COMPRESSION_ADOBE_DEFLATE, 8, 1, false},
    {"ZSTD", COMPRESSION_ZSTD, 8, 1, false},
    {"LZMA", COMPRESSION_LZMA, 8, 1, false},
    {"CCITT RLE", COMPRESSION_CCITTRLE, 1, 1, false},
    {"Group 3", COMPRESSION_CCITTFAX3, 1, 1, false},
    {"Group 4", COMPRESSION_CCITTFAX4, 1, 1, false},
    {"JPEG", COMPRESSION_JPEG, 8, 1, false},
    {"LERC", COMPRESSION_LERC, 8, 1, true},
    {"WebP", COMPRESSION_WEBP, 8, 3, true},
    {"JPEG 2000", COMPRESSION_JP2000, 8, 1, true},
    {"JBIG", COMPRESSION_JBIG, 1, 1, true}};

/* Data for one strip of rows rows. */
std::vector<uint8_t> lengthStrip(TIFF *t, uint32_t rows)
{
    return std::vector<uint8_t>(static_cast<size_t>(TIFFVStripSize(t, rows)),
                                0x11);
}

/* Write an image of length rows, with kGrowRows rows in each strip, whose
 * directory write then fails.  RowsPerStrip is not set if it is zero, for an
 * image of one strip. */
void startFailedLength(TIFF *t, MemoryTiff &mt, const LengthCodec &codec,
                       uint32_t length, uint32_t rowsPerStrip = kGrowRows)
{
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, codec.scheme, length, rowsPerStrip));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, codec.bits), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, codec.samples), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    if (codec.samples == 3)
    {
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
    }
    for (uint32_t row = 0; row < length; row += kGrowRows)
    {
        auto data = lengthStrip(t, std::min(kGrowRows, length - row));
        const auto size = static_cast<tmsize_t>(data.size());
        ASSERT_EQ(TIFFWriteEncodedStrip(t, row / kGrowRows, data.data(), size),
                  size);
    }
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
}

/* Every strip of the file decodes to all the rows that ImageLength gives it.
 * JPEG and WebP are not exact. */
void expectWholeStrips(MemoryTiff &mt, uint32_t length)
{
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    uint32_t stored = 0;
    ASSERT_EQ(TIFFGetField(t, TIFFTAG_IMAGELENGTH, &stored), 1);
    EXPECT_EQ(stored, length);
    for (uint32_t row = 0; row < length; row += kGrowRows)
    {
        SCOPED_TRACE(::testing::Message() << "row " << row);
        const auto expected = lengthStrip(t, std::min(kGrowRows, length - row));
        const auto size = static_cast<tmsize_t>(expected.size());
        std::vector<uint8_t> actual(expected.size());
        ASSERT_EQ(TIFFReadEncodedStrip(t, row / kGrowRows, actual.data(), size),
                  size);
        for (size_t i = 0; i < actual.size(); i++)
        {
            ASSERT_NEAR(actual[i], expected[i], 6) << "byte " << i;
        }
    }
}

const char kLengthRefused[] = "Cannot write the directory: ImageLength";

} // namespace

/*
 * Strips do not follow ImageLength once they are written.  Repeating the
 * directory write after increasing it is refused if a kept strip would then be
 * short of rows.
 */
TEST(StripWriteAfterFailedDirectory, RetryThatLeavesAStripShortIsRefused)
{
    static const struct
    {
        uint32_t before;
        uint32_t after;
        const char *message;
    } kLengths[] = {{4, 8, "strip 0 was written with 4 rows, not 8"},
                    {4, 6, "strip 0 was written with 4 rows, not 6"},
                    {4, 16, "strip 0 was written with 4 rows, not 8"},
                    {12, 16, "strip 1 was written with 4 rows, not 8"}};
    for (const auto &codec : kLengthCodecs)
    {
        if (!TIFFIsCODECConfigured(codec.scheme))
        {
            continue;
        }
        for (const auto &length : kLengths)
        {
            if (codec.scheme == COMPRESSION_JBIG && length.before > kGrowRows)
            {
                continue; /* one strip only */
            }
            SCOPED_TRACE(::testing::Message()
                         << codec.name << ", " << length.before << " to "
                         << length.after);
            MemoryTiff mt;
            ErrorCapture cap;
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                startFailedLength(t, mt, codec, length.before));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, length.after), 1);
            EXPECT_EQ(TIFFWriteDirectory(t), 0);
            EXPECT_TRUE(cap.errorsContain(kLengthRefused));
            EXPECT_TRUE(cap.errorsContain(length.message));
            EXPECT_EQ(TIFFCheckpointDirectory(t), 0);
            EXPECT_EQ(TIFFRewriteDirectory(t), 0);
            EXPECT_EQ(TIFFFlush(t), 0);

            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, length.before), 1);
            EXPECT_EQ(TIFFWriteDirectory(t), 1);
            tif.reset();
            expectWholeStrips(mt, length.before);
        }
    }
}

namespace
{

/* Tags for an image of two strips, or of two tiles, in the codec's format. */
void setTwoStriles(TIFF *t, const LengthCodec &codec, bool tiled)
{
    ASSERT_NO_FATAL_FAILURE(
        setGrowTags(t, codec.scheme, 2 * kGrowRows, tiled ? 0 : kGrowRows));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, codec.bits), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, codec.samples), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    if (codec.samples == 3)
    {
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
    }
    if (tiled)
    {
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 32), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 16), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, 16), 1);
    }
}

/* Write rows from to to - 1 of strip 1, until one is refused. */
bool writeSecondStripRows(TIFF *t, uint32_t from, uint32_t to)
{
    const auto size = static_cast<size_t>(TIFFScanlineSize(t));
    for (uint32_t row = from; row < to; row++)
    {
        std::vector<uint8_t> data(size, static_cast<uint8_t>(0x11 * (row + 1)));
        if (TIFFWriteScanline(t, data.data(), kGrowRows + row, 0) != 1)
        {
            return false;
        }
    }
    return true;
}

/* The decoded strips of the file. */
void readTwoStrips(MemoryTiff &mt, std::vector<uint8_t> &data)
{
    ErrorCapture cap;
    auto tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    const tmsize_t size = TIFFStripSize(tif.get());
    ASSERT_GT(size, 0);
    data.assign(2 * static_cast<size_t>(size), 0);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, data.data(), size), size);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 1, data.data() + size, size),
              size);
}

} // namespace

/*
 * The rows that are buffered when a write fails are lost.  A strip begun with
 * TIFFWriteScanline() accepted its next row all the same, which stored a strip
 * with rows missing or crashed the WebP encoder, but not its first row, which
 * starts it again.  Only uncompressed rows that have reached the file can be
 * followed by the next one.  Fail each write in turn.
 */
TEST(StripWriteAfterFailedDirectory, UnfinishedStripMustBeStartedAgain)
{
    constexpr uint32_t kHalf = kGrowRows / 2;
    for (const auto &codec : kLengthCodecs)
    {
        if (!TIFFIsCODECConfigured(codec.scheme) ||
            codec.scheme == COMPRESSION_JBIG /* no scanlines */)
        {
            continue;
        }
        SCOPED_TRACE(codec.name);
        MemoryTiff fresh;
        {
            auto tif = adopt(fresh.open("w"));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(setTwoStriles(t, codec, false));
            auto first = lengthStrip(t, kGrowRows);
            const auto size = static_cast<tmsize_t>(first.size());
            ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, first.data(), size), size);
            ASSERT_TRUE(writeSecondStripRows(t, 0, kGrowRows));
        }
        std::vector<uint8_t> expected;
        ASSERT_NO_FATAL_FAILURE(readTwoStrips(fresh, expected));
        /* These codecs refuse to end a strip that lacks rows, without any
         * write failing. */
        const bool needsAllRows = codec.scheme == COMPRESSION_JPEG ||
                                  codec.scheme == COMPRESSION_LERC ||
                                  codec.scheme == COMPRESSION_JP2000;

        for (const bool flushOnly : {false, true})
        {
            bool failed = true;
            for (uint64_t writes = 0; failed && !(needsAllRows && writes > 0);
                 writes++)
            {
                ASSERT_LT(writes, 100U);
                SCOPED_TRACE(::testing::Message()
                             << (flushOnly ? "flush" : "directory")
                             << " failing after " << writes << " writes");
                MemoryTiff mt;
                ErrorCapture cap;
                {
                    auto tif = adopt(mt.open("w", cap.options()));
                    ASSERT_NE(tif, nullptr);
                    TIFF *t = tif.get();
                    ASSERT_NO_FATAL_FAILURE(setTwoStriles(t, codec, false));
                    auto first = lengthStrip(t, kGrowRows);
                    const auto size = static_cast<tmsize_t>(first.size());
                    ASSERT_EQ(TIFFWriteEncodedStrip(t, 0, first.data(), size),
                              size);
                    ASSERT_TRUE(writeSecondStripRows(t, 0, kHalf));
                    mt.failWritesAfter(writes);
                    failed = (flushOnly ? TIFFFlushData(t)
                                        : TIFFWriteDirectory(t)) == 0;
                    mt.resetFaults();
                    if (!failed)
                    {
                        break;
                    }
                    const bool goesOn =
                        codec.scheme == COMPRESSION_NONE && writes > 0;
                    ASSERT_EQ(writeSecondStripRows(t, kHalf, kGrowRows),
                              goesOn);
                    if (!goesOn)
                    {
                        ASSERT_TRUE(writeSecondStripRows(t, 0, kGrowRows));
                    }
                    EXPECT_EQ(TIFFWriteDirectory(t), 1);
                }
                std::vector<uint8_t> actual;
                ASSERT_NO_FATAL_FAILURE(readTwoStrips(mt, actual));
                EXPECT_EQ(actual, expected);
            }
        }
    }
}

/* A strip or tile that TIFFWriteRawStrip() or TIFFWriteRawTile() writes in
 * pieces can go on after the directory write has failed: the next piece must
 * not be written where that left the file position. */
TEST(StripWriteAfterFailedDirectory, RawPiecesGoOn)
{
    const LengthCodec none = {"none", COMPRESSION_NONE, 8, 1, false};
    for (const bool tiled : {false, true})
    {
        const auto writeRaw = tiled ? TIFFWriteRawTile : TIFFWriteRawStrip;
        bool failed = true;
        uint64_t writes = 0;
        for (; failed; writes++)
        {
            ASSERT_LT(writes, 100U);
            SCOPED_TRACE(::testing::Message()
                         << (tiled ? "tile" : "strip") << ", failing after "
                         << writes << " writes");
            MemoryTiff mt;
            ErrorCapture cap;
            std::vector<uint8_t> data;
            {
                auto tif = adopt(mt.open("w", cap.options()));
                ASSERT_NE(tif, nullptr);
                TIFF *t = tif.get();
                ASSERT_NO_FATAL_FAILURE(setTwoStriles(t, none, tiled));
                const tmsize_t size =
                    tiled ? TIFFTileSize(t) : TIFFStripSize(t);
                ASSERT_GT(size, 0);
                data.resize(static_cast<size_t>(size));
                std::iota(data.begin(), data.end(), uint8_t{1});
                const tmsize_t half = size / 2;
                ASSERT_EQ(writeRaw(t, 0, data.data(), size), size);
                ASSERT_EQ(writeRaw(t, 1, data.data(), half), half);
                mt.failWritesAfter(writes);
                failed = TIFFWriteDirectory(t) == 0;
                mt.resetFaults();
                if (!failed)
                {
                    break;
                }
                ASSERT_EQ(writeRaw(t, 1, data.data() + half, size - half),
                          size - half);
                EXPECT_EQ(TIFFWriteDirectory(t), 1);
            }
            auto tif = adopt(mt.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            const auto readEncoded =
                tiled ? TIFFReadEncodedTile : TIFFReadEncodedStrip;
            for (const uint32_t strile : {0U, 1U})
            {
                std::vector<uint8_t> actual(data.size());
                ASSERT_EQ(readEncoded(tif.get(), strile, actual.data(),
                                      static_cast<tmsize_t>(actual.size())),
                          static_cast<tmsize_t>(actual.size()));
                EXPECT_EQ(actual, data) << "strip or tile " << strile;
            }
        }
        EXPECT_GT(writes, 1U);
    }
}

/* A shorter image only needs part of the last strip, which most codecs can
 * decode.  Those whose strips record their height cannot.  The JPEG decoder
 * accepts a strip of up to RowsPerStrip rows, or of ImageLength rows if
 * RowsPerStrip has its default value. */
TEST(StripWriteAfterFailedDirectory, RetryWithAShorterImageDependsOnTheCodec)
{
    for (const auto &codec : kLengthCodecs)
    {
        if (!TIFFIsCODECConfigured(codec.scheme))
        {
            continue;
        }
        for (const uint32_t rowsPerStrip :
             {kGrowRows, 2 * kGrowRows, uint32_t{0}, UINT32_MAX})
        {
            SCOPED_TRACE(::testing::Message()
                         << codec.name << ", RowsPerStrip " << rowsPerStrip);
            const bool refused =
                codec.storesHeight ||
                (codec.scheme == COMPRESSION_JPEG &&
                 (rowsPerStrip == 0 || rowsPerStrip == UINT32_MAX));
            MemoryTiff mt;
            ErrorCapture cap;
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            ASSERT_NO_FATAL_FAILURE(
                startFailedLength(t, mt, codec, kGrowRows, rowsPerStrip));
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 5), 1);
            EXPECT_EQ(TIFFWriteDirectory(t), refused ? 0 : 1);
            EXPECT_EQ(
                cap.errorsContain("strip 0 was written with 8 rows, not 5"),
                refused);
            if (refused)
            {
                ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
                EXPECT_EQ(TIFFWriteDirectory(t), 1);
            }
            tif.reset();
            expectWholeStrips(mt, refused ? kGrowRows : 5);
        }
    }
}

/* The JPEG decoder does not accept a chroma strip that is too tall in a
 * separate plane with vertical subsampling, whatever RowsPerStrip is. */
TEST(StripWriteAfterFailedDirectory, RetryWithAShorterYCbCrJPEGImage)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG not configured";
    }
    constexpr uint32_t kRows = 16;
    static const struct
    {
        uint16_t planar;
        uint16_t vertical;
        bool refused;
    } kCases[] = {{PLANARCONFIG_CONTIG, 1, false},
                  {PLANARCONFIG_CONTIG, 2, false},
                  {PLANARCONFIG_SEPARATE, 1, false},
                  {PLANARCONFIG_SEPARATE, 2, true}};
    for (const auto &tc : kCases)
    {
        SCOPED_TRACE(::testing::Message()
                     << "PlanarConfiguration " << tc.planar
                     << ", vertical subsampling " << tc.vertical);
        /* The size of a strip of rows rows of the image. */
        const auto stripSize = [&tc](TIFF *t, uint32_t strip, uint32_t rows)
        {
            return strip == 0 ? TIFFVStripSize(t, rows)
                              : TIFFScanlineSize(t) *
                                    static_cast<tmsize_t>(rows / tc.vertical);
        };
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_JPEG, kRows, kRows));
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, tc.planar), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, 2, tc.vertical), 1);
        const uint32_t strips = TIFFNumberOfStrips(t);
        for (uint32_t strip = 0; strip < strips; strip++)
        {
            const tmsize_t size = stripSize(t, strip, kRows);
            std::vector<uint8_t> data(static_cast<size_t>(size), 0x11);
            ASSERT_EQ(TIFFWriteEncodedStrip(t, strip, data.data(), size), size);
        }
        ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kRows / 2), 1);
        EXPECT_EQ(TIFFWriteDirectory(t), tc.refused ? 0 : 1);
        EXPECT_EQ(cap.errorsContain(kLengthRefused), tc.refused);
        if (tc.refused)
        {
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kRows), 1);
            EXPECT_EQ(TIFFWriteDirectory(t), 1);
        }
        tif.reset();

        tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        for (uint32_t strip = 0; strip < strips; strip++)
        {
            const tmsize_t size =
                stripSize(tif.get(), strip, tc.refused ? kRows : kRows / 2);
            std::vector<uint8_t> actual(static_cast<size_t>(size));
            EXPECT_EQ(
                TIFFReadEncodedStrip(tif.get(), strip, actual.data(), size),
                size);
        }
    }
}

/* Whole strips are not affected by a change of ImageLength, and strips that
 * fall outside the image are not decoded. */
TEST(StripWriteAfterFailedDirectory, RetryThatKeepsStripsWholeSucceeds)
{
    for (const auto &codec : kLengthCodecs)
    {
        if (!TIFFIsCODECConfigured(codec.scheme) ||
            codec.scheme == COMPRESSION_JBIG)
        {
            continue;
        }
        SCOPED_TRACE(codec.name);
        {
            MemoryTiff mt;
            ErrorCapture cap;
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                startFailedLength(tif.get(), mt, codec, 2 * kGrowRows));
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, kGrowRows),
                      1);
            EXPECT_EQ(TIFFWriteDirectory(tif.get()), 1);
            tif.reset();
            expectWholeStrips(mt, kGrowRows);
        }
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            startFailedLength(tif.get(), mt, codec, kGrowRows));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, 2 * kGrowRows),
                  1);
        /* The missing strip is not a damaged one. */
        EXPECT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
}

/* Writing image data can still make the image longer. */
TEST(StripWriteAfterFailedDirectory, LongerImageCanBeWritten)
{
    for (const auto &codec : kLengthCodecs)
    {
        if (!TIFFIsCODECConfigured(codec.scheme) ||
            codec.scheme == COMPRESSION_JBIG)
        {
            continue;
        }
        SCOPED_TRACE(codec.name);
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(startFailedLength(t, mt, codec, 4));
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 2 * kGrowRows), 1);
        for (uint32_t strip = 0; strip < 2; strip++)
        {
            auto data = lengthStrip(t, kGrowRows);
            const auto size = static_cast<tmsize_t>(data.size());
            EXPECT_EQ(TIFFWriteEncodedStrip(t, strip, data.data(), size), size);
        }
        EXPECT_EQ(TIFFWriteDirectory(t), 1);
        tif.reset();
        expectWholeStrips(mt, 2 * kGrowRows);
    }
}

/* The size of an uncompressed strip shows how many rows it holds, whatever
 * ImageLength was when it was written. */
TEST(StripWriteAfterFailedDirectory, UncompressedStripWithEnoughDataIsKept)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 4));
    ASSERT_EQ(writeStripCopy(t, 0, growStrip(1)), kGrowStrip);
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
    tif = adopt(mt.open("r", cap.options()));
    ASSERT_NE(tif, nullptr);
    expectStripData(tif.get(), 0, growStrip(1));
}

/* The first strip can be written, and the directory write fail, before
 * ImageLength is set. */
TEST(StripWriteAfterFailedDirectory, ImageLengthCanBeSetBeforeTheRetry)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        SCOPED_TRACE(::testing::Message() << "compression " << scheme);
        MemoryTiff mt;
        ErrorCapture cap;
        auto tif = adopt(mt.open("w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_NO_FATAL_FAILURE(setGrowTags(t, scheme, 0));
        ASSERT_EQ(writeStripCopy(t, 0, growStrip(1)), kGrowStrip);
        ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
        EXPECT_EQ(TIFFWriteDirectory(t), 1);
        tif = adopt(mt.open("r", cap.options()));
        ASSERT_NE(tif, nullptr);
        expectStripData(tif.get(), 0, growStrip(1));
    }
}

/* Each separate plane has its own last strip. */
TEST(StripWriteAfterFailedDirectory, RetryChecksTheStripsOfEveryPlane)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 12));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 2), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
    /* Only the short strip of the second plane. */
    std::vector<uint8_t> data(size_t{kGrowWidth} * 4, 0x22);
    ASSERT_EQ(writeStripCopy(t, 3, data), kGrowWidth * 4);
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 16), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 0);
    EXPECT_TRUE(cap.errorsContain("strip 3 was written with 4 rows, not 8"));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 12), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
}

/* A tile is always whole, so ImageLength does not affect it. */
TEST(StripWriteAfterFailedDirectory, RetryWithALongerTiledImageSucceeds)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 4));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_TILELENGTH, 16), 1);
    std::vector<uint8_t> tile(256, 0x33);
    ASSERT_EQ(TIFFWriteEncodedTile(t, 0, tile.data(), 256), 256);
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, 16), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 1);
}

/*
 * Only a write of image data that succeeds ends the recovery.  A refused one,
 * or TIFFWriteCheck(), with the tags unchanged left nothing to check the next
 * directory write against.
 */
TEST(StripWriteAfterFailedDirectory, RefusedWriteDoesNotEndTheRecovery)
{
    for (const uint16_t scheme : pendingStripSchemes())
    {
        for (const bool check : {false, true})
        {
            SCOPED_TRACE(::testing::Message()
                         << "compression " << scheme << ", check " << check);
            MemoryTiff mt;
            ErrorCapture cap;
            auto tif = adopt(mt.open("w", cap.options()));
            ASSERT_NE(tif, nullptr);
            TIFF *t = tif.get();
            const LengthCodec codec = {"", scheme, 8, 1, false};
            ASSERT_NO_FATAL_FAILURE(startFailedLength(t, mt, codec, 4));
            if (check)
            {
                ASSERT_EQ(TIFFWriteCheck(t, 0, "test"), 1);
            }
            else
            {
                EXPECT_EQ(writeStripCopy(t, 9, growStrip(1)), -1);
            }
            ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
            EXPECT_EQ(TIFFWriteDirectory(t), 0);
            EXPECT_TRUE(cap.errorsContain(kLengthRefused));
            /* A write that succeeds does end it. */
            EXPECT_EQ(writeStripCopy(t, 0, growStrip(1)), kGrowStrip);
            EXPECT_EQ(t->tif_dir.td_dirwritefailed, 0);
            EXPECT_EQ(TIFFWriteDirectory(t), 1);
            tif = adopt(mt.open("r", cap.options()));
            ASSERT_NE(tif, nullptr);
            expectStripData(tif.get(), 0, growStrip(1));
        }
    }
}

/* With separate planes, ImageLength can also change the strips in each plane
 * after such a refused write, when the tags are fixed again. */
TEST(StripWriteAfterFailedDirectory, LengthChangedAfterARefusedWriteIsSafe)
{
    MemoryTiff mt;
    ErrorCapture cap;
    auto tif = adopt(mt.open("w", cap.options()));
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    ASSERT_NO_FATAL_FAILURE(setGrowTags(t, COMPRESSION_NONE, 2 * kGrowRows));
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 2), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
    for (uint32_t strip = 0; strip < 4; strip++)
    {
        ASSERT_EQ(writeStripCopy(t, strip, growStrip(strip)), kGrowStrip);
    }
    ASSERT_NO_FATAL_FAILURE(failDirectoryWrite(t, mt));
    EXPECT_EQ(writeStripCopy(t, 9, growStrip(1)), -1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, kGrowRows), 1);
    EXPECT_EQ(TIFFWriteDirectory(t), 0);
    EXPECT_EQ(writeStripCopy(t, 0, growStrip(5)), kGrowStrip);
    EXPECT_EQ(t->tif_dir.td_nstrips, 4U);
    EXPECT_NE(TIFFGetStrileByteCount(t, 3), 0U);
}

/* ===================================================================
 * TIFF-FX strip layouts
 * =================================================================== */

/* A LONG array entry with the given values, for a little-endian file. */
static tifftest::RawTiff::Entry longArrayEntry(uint16_t tag,
                                               const std::vector<uint32_t> &v)
{
    std::vector<uint8_t> bytes(4 * v.size());
    for (size_t i = 0; i < bytes.size(); i++)
    {
        bytes[i] = static_cast<uint8_t>(v[i / 4] >> (8 * (i % 4)));
    }
    return tifftest::RawTiff::entryRaw(tag, 4 /* LONG */, v.size(),
                                       std::move(bytes));
}

/* A 4x3 8-bit grey image whose strips hold the given rows, uncompressed,
 * with RowsPerStrip if it is not zero and StripRowCounts if `stripRows`
 * is not empty. */
static void buildFxStrips(MemoryTiff &mt, uint32_t rowsPerStrip,
                          const std::vector<uint32_t> &stripRows,
                          const std::vector<std::vector<uint8_t>> &strips)
{
    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::classic);
    std::vector<uint8_t> offsets;
    std::vector<uint8_t> counts;
    for (const auto &strip : strips)
    {
        const uint32_t off = static_cast<uint32_t>(
            strip.empty() ? 0 : raw.addData(strip.data(), strip.size()));
        const uint32_t cnt = static_cast<uint32_t>(strip.size());
        for (int i = 0; i < 4; i++)
        {
            offsets.push_back(static_cast<uint8_t>(off >> (8 * i)));
            counts.push_back(static_cast<uint8_t>(cnt >> (8 * i)));
        }
    }
    std::vector<tifftest::RawTiff::Entry> entries = {
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {3}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        tifftest::RawTiff::entryRaw(TIFFTAG_STRIPOFFSETS, 4 /* LONG */,
                                    strips.size(), std::move(offsets)),
        tifftest::RawTiff::entryRaw(TIFFTAG_STRIPBYTECOUNTS, 4 /* LONG */,
                                    strips.size(), std::move(counts)),
    };
    if (rowsPerStrip != 0)
    {
        entries.push_back(raw.entryLong(TIFFTAG_ROWSPERSTRIP, {rowsPerStrip}));
    }
    if (!stripRows.empty())
    {
        entries.push_back(longArrayEntry(TIFFTAG_STRIPROWCOUNTS, stripRows));
    }
    raw.addIfd(std::move(entries));
    mt.data() = raw.bytes();
}

/*
 * TIFF-FX StripRowCounts can give strips of different heights, which
 * libtiff cannot lay out: the strips were decoded as if RowsPerStrip (here
 * absent, so the whole image) applied, and the read reported success with
 * rows it had not decoded (#1235).  Decoding is refused.
 */
TEST(StripIOTiffFx, VariableStripRowCountsAreRefused)
{
    MemoryTiff mt;
    buildFxStrips(
        mt, 0, {1, 2},
        {std::vector<uint8_t>(4, 0x11), std::vector<uint8_t>(8, 0x22)});
    ErrorCapture cap;
    TIFF *tif = mt.open("r", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(12, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    EXPECT_TRUE(
        cap.errorsContain("strips of variable height are not supported"));
    EXPECT_EQ(TIFFReadScanline(tif, buf.data(), 0, 0), -1);
    TIFFClose(tif);
}

/* StripRowCounts that give the RowsPerStrip layout are read as before. */
TEST(StripIOTiffFx, StripRowCountsMatchingRowsPerStripAreRead)
{
    MemoryTiff mt;
    buildFxStrips(
        mt, 2, {2, 1},
        {std::vector<uint8_t>(8, 0x11), std::vector<uint8_t>(4, 0x22)});
    ErrorCapture cap;
    TIFF *tif = mt.open("r", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(8, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 1, buf.data(), -1), 4);
    EXPECT_EQ(buf[0], 0x22);
    TIFFClose(tif);
    EXPECT_TRUE(cap.errors().empty());
}

/* The entries of StripRowCounts are read when it is set, not again for each
 * row or strip: the reads use what was recorded then. */
TEST(StripIOTiffFx, StripRowCountsAreReadOnce)
{
    for (const bool matching : {true, false})
    {
        SCOPED_TRACE(matching);
        MemoryTiff mt;
        buildFxStrips(
            mt, 2,
            matching ? std::vector<uint32_t>{2, 1}
                     : std::vector<uint32_t>{1, 2},
            {std::vector<uint8_t>(8, 0x11), std::vector<uint8_t>(4, 0x22)});
        ErrorCapture cap;
        TIFF *tif = mt.open("r", cap.options());
        ASSERT_NE(tif, nullptr);
        TIFFStripRowCounts &recorded = tif->tif_dir.td_striprowcounts;
        EXPECT_EQ(recorded.count, 2U);
        EXPECT_EQ(recorded.uniform, 1);
        EXPECT_EQ(recorded.rows, matching ? 2U : 1U);
        EXPECT_EQ(recorded.lastrows, matching ? 1U : 2U);
        std::vector<uint8_t> buf(8, 0xEE);
        const int expected = matching ? 1 : -1;
        for (uint32_t row = 0; row < 3; row++)
        {
            EXPECT_EQ(TIFFReadScanline(tif, buf.data(), row, 0), expected);
        }
        /* Every refused read reports why. */
        EXPECT_EQ(cap.errors().size(), matching ? 0U : 3U);

        /* The record is used: replacing it changes the outcome. */
        recorded.rows = matching ? 1U : 2U;
        recorded.lastrows = matching ? 2U : 1U;
        EXPECT_EQ(TIFFReadScanline(tif, buf.data(), 2, 0), -expected);
        TIFFClose(tif);
    }
}

/* A StripRowCounts that differs from the RowsPerStrip layout in any one way
 * is refused; the one that agrees with it is read. */
TEST(StripIOTiffFx, EveryStripRowCountIsCompared)
{
    const std::vector<std::vector<uint32_t>> layouts = {
        {2, 2, 1}, {2, 1, 1},    {1, 1, 1}, {1, 2, 1}, {1, 1, 2},
        {1, 1, 0}, {1, 1, 1, 0}, {1, 1},    {3}};
    MemoryTiff mt;
    buildFxStrips(mt, 1, {1, 1, 1},
                  {std::vector<uint8_t>(4, 0x11), std::vector<uint8_t>(4, 0x22),
                   std::vector<uint8_t>(4, 0x33)});
    ErrorCapture cap;
    TIFF *tif = mt.open("r+", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(12, 0xEE);
    for (const std::vector<uint32_t> &rows : layouts)
    {
        SCOPED_TRACE(testing::PrintToString(rows));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS,
                               static_cast<int>(rows.size()), rows.data()),
                  1);
        const bool matching = rows == std::vector<uint32_t>{1, 1, 1};
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 2, buf.data(), -1),
                  matching ? 4 : -1);
    }
    TIFFClose(tif);
}

/* `strips` strips of two rows, the last of one row. */
static std::vector<uint32_t> manyStripRows(size_t strips)
{
    std::vector<uint32_t> rows(strips, 2U);
    rows.back() = 1U;
    return rows;
}

/* An 8-bit grey image, four pixels wide, with RowsPerStrip 2 and the given
 * StripRowCounts, whose strips all have the same data. */
static void buildManyFxStrips(
    MemoryTiff &mt, const std::vector<uint32_t> &rows,
    tifftest::RawTiff::Variant variant = tifftest::RawTiff::Variant::classic)
{
    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little, variant);
    const std::vector<uint8_t> data(8, 0x11);
    const uint32_t off =
        static_cast<uint32_t>(raw.addData(data.data(), data.size()));
    const uint32_t strips = static_cast<uint32_t>(rows.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {2U * strips - 1U}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {2}),
        longArrayEntry(TIFFTAG_STRIPOFFSETS,
                       std::vector<uint32_t>(strips, off)),
        longArrayEntry(TIFFTAG_STRIPBYTECOUNTS,
                       std::vector<uint32_t>(strips, 8U)),
        longArrayEntry(TIFFTAG_STRIPROWCOUNTS, rows),
    });
    mt.data() = raw.bytes();
}

namespace
{
class StripIOTiffFxFile
    : public testing::TestWithParam<tifftest::RawTiff::Variant>
{
};
} // namespace

/*
 * TIFFGetField() gives the count of StripRowCounts as 16 bits, so a longer
 * array is dropped when a directory is read.  It is compared with the strip
 * layout all the same: strips of other heights were read with the wrong rows.
 */
TEST_P(StripIOTiffFxFile, ManyStripRowCountsAreChecked)
{
    for (const size_t strips : {size_t{65535}, size_t{65536}, size_t{70000}})
    {
        for (const bool matching : {true, false})
        {
            SCOPED_TRACE(testing::Message()
                         << strips << " strips, matching " << matching);
            std::vector<uint32_t> rows = manyStripRows(strips);
            if (!matching)
            {
                rows[strips / 2] = 1U;
            }
            MemoryTiff mt;
            buildManyFxStrips(mt, rows, GetParam());
            ErrorCapture cap;
            TIFF *tif = mt.open("r", cap.options());
            ASSERT_NE(tif, nullptr);
            EXPECT_EQ(TIFFIsBigTIFF(tif) != 0,
                      GetParam() == tifftest::RawTiff::Variant::bigtiff);
            ASSERT_EQ(TIFFNumberOfStrips(tif), strips);
            std::vector<uint8_t> buf(8, 0xEE);
            EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1),
                      matching ? 8 : -1);
            EXPECT_EQ(TIFFReadScanline(tif, buf.data(), 0, 0),
                      matching ? 1 : -1);
            EXPECT_EQ(cap.errors().size(), matching ? 0U : 2U);

            /* The tag can be fetched only if its count fits. */
            uint16_t count = 0;
            const uint32_t *fetched = nullptr;
            EXPECT_EQ(
                TIFFGetField(tif, TIFFTAG_STRIPROWCOUNTS, &count, &fetched),
                strips <= 65535 ? 1 : 0);
            TIFFClose(tif);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Variants, StripIOTiffFxFile,
    testing::Values(tifftest::RawTiff::Variant::classic,
                    tifftest::RawTiff::Variant::bigtiff),
    [](const testing::TestParamInfo<tifftest::RawTiff::Variant> &info)
    {
        return info.param == tifftest::RawTiff::Variant::bigtiff ? "BigTiff"
                                                                 : "Classic";
    });

/* A BigTIFF count is 64 bits. One of 2^32 + 3 is not taken for 3 entries: the
 * array cannot be read, and the tag is ignored like any other such tag. */
TEST(StripIOTiffFx, StripRowCountsCountOf64BitsIsNotTruncated)
{
    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::bigtiff);
    const std::vector<uint8_t> data(12, 0x11);
    const uint32_t off =
        static_cast<uint32_t>(raw.addData(data.data(), data.size()));
    const uint32_t rows[3] = {1, 1, 2};
    const uint64_t rowsOff = raw.addData(rows, sizeof(rows));
    std::vector<uint8_t> rowsOffBytes(8);
    for (size_t i = 0; i < rowsOffBytes.size(); i++)
    {
        rowsOffBytes[i] = static_cast<uint8_t>(rowsOff >> (8 * i));
    }
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {3}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        longArrayEntry(TIFFTAG_STRIPOFFSETS, {off, off + 4U, off + 8U}),
        longArrayEntry(TIFFTAG_STRIPBYTECOUNTS, {4, 4, 4}),
        tifftest::RawTiff::entryRaw(TIFFTAG_STRIPROWCOUNTS, 4 /* LONG */,
                                    (uint64_t{1} << 32) + 3U,
                                    std::move(rowsOffBytes)),
    });
    MemoryTiff mt;
    mt.data() = raw.bytes();
    ErrorCapture cap;
    TIFF *tif = mt.open("r", cap.options());
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(tif->tif_dir.td_striprowcounts.count, 0U);
    ASSERT_EQ(cap.warnings().size(), 1U);
    EXPECT_NE(cap.warnings()[0].find("StripRowCounts"), std::string::npos);
    std::vector<uint8_t> buf(4, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 4);
    TIFFClose(tif);
}

/* TIFFSetField() takes a longer array, whose count TIFFGetField() truncates:
 * 65536 looked like no entries and 70000 like 4464. */
TEST(StripIOTiffFx, ManyStripRowCountsSetOnAHandleAreChecked)
{
    for (const size_t strips : {size_t{65535}, size_t{65536}, size_t{70000}})
    {
        SCOPED_TRACE(strips);
        std::vector<uint32_t> rows = manyStripRows(strips);
        MemoryTiff mt;
        buildManyFxStrips(mt, rows);
        ErrorCapture cap;
        TIFF *tif = mt.open("r+", cap.options());
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> buf(8, 0xEE);
        const int count = static_cast<int>(strips);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, count, rows.data()),
                  1);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
        rows[strips - 2] = 1U;
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, count, rows.data()),
                  1);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
        ASSERT_EQ(TIFFUnsetField(tif, TIFFTAG_STRIPROWCOUNTS), 1);
        EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
        TIFFClose(tif);
    }
}

/* Unsetting a StripRowCounts that was dropped for its length lifts the
 * refusal, as for one that was kept. */
TEST(StripIOTiffFx, DroppedStripRowCountsCanBeUnset)
{
    std::vector<uint32_t> rows = manyStripRows(65536);
    rows[0] = 1U;
    MemoryTiff mt;
    buildManyFxStrips(mt, rows);
    ErrorCapture cap;
    TIFF *tif = mt.open("r", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(8, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    ASSERT_EQ(TIFFUnsetField(tif, TIFFTAG_STRIPROWCOUNTS), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
    TIFFClose(tif);
}

/* Setting StripRowCounts to no entries lifts the refusal, as unsetting it
 * does: there is nothing left that the strips could disagree with. */
TEST(StripIOTiffFx, EmptyStripRowCountsReplaceThePreviousOnes)
{
    MemoryTiff mt;
    buildFxStrips(
        mt, 2, {1, 2},
        {std::vector<uint8_t>(8, 0x11), std::vector<uint8_t>(4, 0x22)});
    ErrorCapture cap;
    TIFF *tif = mt.open("r+", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(12, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    const uint32_t none = 0;
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 0, &none), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);

    /* The tag can be set again. */
    const uint32_t mismatch[2] = {1, 2};
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, mismatch), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    TIFFClose(tif);
}

/* A StripRowCounts that cannot be set leaves the previous one in force. */
TEST(StripIOTiffFx, FailedStripRowCountsKeepThePreviousOnes)
{
    MemoryTiff mt;
    buildFxStrips(
        mt, 2, {1, 2},
        {std::vector<uint8_t>(8, 0x11), std::vector<uint8_t>(4, 0x22)});
    ErrorCapture cap;
    TIFFOpenOptionsSetMaxSingleMemAlloc(cap.options(), 100000);
    TIFF *tif = mt.open("r+", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(12, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    const std::vector<uint32_t> tooLong = manyStripRows(70000);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 70000, tooLong.data()),
              0);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    const uint32_t match[2] = {2, 1};
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, match), 1);
    EXPECT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 70000, tooLong.data()),
              0);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
    TIFFClose(tif);
}

/* A change of StripRowCounts, or of the layout it is compared with, between
 * reads is noticed. */
TEST(StripIOTiffFx, ChangedStripRowCountsAreCheckedAgain)
{
    MemoryTiff mt;
    buildFxStrips(
        mt, 2, {2, 1},
        {std::vector<uint8_t>(8, 0x11), std::vector<uint8_t>(4, 0x22)});
    ErrorCapture cap;
    TIFF *tif = mt.open("r+", cap.options());
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buf(12, 0xEE);
    const uint32_t mismatch[2] = {1, 2};
    const uint32_t match[2] = {2, 1};

    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, mismatch), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, match), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, mismatch), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    ASSERT_EQ(TIFFUnsetField(tif, TIFFTAG_STRIPROWCOUNTS), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);

    /* A tag set where there was none is checked too. */
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, mismatch), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_STRIPROWCOUNTS, 2, match), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);

    /* The layout that the counts are compared with can change instead. */
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1U), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 2U), 1);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), 8);
    TIFFClose(tif);
}

/*
 * A TIFF-FX layer given by its ImageBaseColor alone has an empty strip.
 * Its zero byte count was taken for a bogus value and replaced by an
 * estimate, so that the read returned unrelated file bytes as pixels
 * (#1236).  The count is kept, and the strip cannot be decoded.
 */
TEST(StripIOTiffFx, EmptyImageBaseColorLayerKeepsItsByteCount)
{
    tifftest::RawTiff raw(tifftest::RawTiff::ByteOrder::little,
                          tifftest::RawTiff::Variant::classic);
    const uint8_t sentinel[6] = {1, 2, 3, 4, 5, 6};
    const uint32_t data = static_cast<uint32_t>(raw.addData(sentinel, 6));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {2}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8, 8, 8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_ITULAB}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {3}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {data}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {0}),
        raw.entryShort(TIFFTAG_IMAGEBASECOLOR, {255, 128, 96}),
    });
    MemoryTiff mt;
    mt.data() = raw.bytes();
    ErrorCapture cap;
    TIFF *tif = mt.open("r", cap.options());
    ASSERT_NE(tif, nullptr);
    for (const std::string &w : cap.warnings())
    {
        EXPECT_EQ(w.find("Bogus"), std::string::npos) << w;
    }
    EXPECT_EQ(TIFFGetStrileByteCount(tif, 0), 0u);
    std::vector<uint8_t> buf(6, 0xEE);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, buf.data(), -1), -1);
    EXPECT_NE(buf, std::vector<uint8_t>(sentinel, sentinel + 6))
        << "the bytes after the empty strip were read as its pixels";
    TIFFClose(tif);
}
