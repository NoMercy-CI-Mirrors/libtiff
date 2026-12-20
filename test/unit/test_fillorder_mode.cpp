/*
 * Black-box tests for the bit order of image data crossing the public API:
 * the 'L'/'B' open-mode flags against the FillOrder tag, across codecs
 * (#1179).
 *
 * Three bit orders are involved.  The FillOrder tag names the stored order
 * of the raw strile bytes in the file.  The codecs consume and produce
 * MSB-first data.  The open-mode flag ('B', the default, or 'L') names the
 * order of the image data in the caller's buffer, and only that: the file's
 * contents do not depend on it.  For uncompressed data the raw bytes are the
 * image bytes, so one conversion serves both; the stored order still follows
 * the tag alone.
 *
 * The matrix tests write a diagonal bilevel pattern under every combination
 * of write mode, FillOrder tag and read mode, through the strip, scanline
 * and tile paths, and check the decoded pixels and the stored bytes.  Mode
 * 'L' reverses the bits of each image byte only for data packed more than
 * one pixel to the byte (BitsPerSample < 8); byte-aligned samples are not
 * touched, except for the long-standing uncompressed behaviour, which
 * reverses every data byte and is pinned as legacy.
 *
 * Codecs not configured in the build are skipped at run time.  The JPEG
 * interaction with FillOrder lives with the codec's own tests in
 * test_codec_jpeg.cpp; the JBIG stored order, which the codec handles
 * itself, has its own test in test_codec_jbig.cpp.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffio.h"

namespace
{

using tifftest::ErrorCapture;
using tifftest::MemoryTiff;

constexpr uint32_t kWidth = 32;
constexpr uint32_t kHeight = 32;

/* The capabilities exercised for one compression scheme. */
struct ModeCodec
{
    const char *name;
    uint16_t scheme;
    bool bilevelOnly; /* cannot carry 8-bit samples */
    bool scanlines;   /* has a row encoder for TIFFWriteScanline() */
    bool tiles;       /* exercised through the tile paths */
};

const ModeCodec kModeCodecs[] = {
    {"None", COMPRESSION_NONE, false, true, true},
    {"PackBits", COMPRESSION_PACKBITS, false, true, true},
    {"LZW", COMPRESSION_LZW, false, true, true},
    {"AdobeDeflate", COMPRESSION_ADOBE_DEFLATE, false, true, true},
    {"Zstd", COMPRESSION_ZSTD, false, true, true},
    {"Lzma", COMPRESSION_LZMA, false, true, true},
    {"CcittRle", COMPRESSION_CCITTRLE, true, true, false},
    {"CcittFax3", COMPRESSION_CCITTFAX3, true, true, false},
    {"CcittFax4", COMPRESSION_CCITTFAX4, true, true, true},
    {"Jbig", COMPRESSION_JBIG, true, false, false},
};

/*
 * A bilevel diagonal (pixel set where x == y within the given region),
 * packed MSB-first, rows padded to whole bytes.  Every non-zero byte has a
 * single bit set, so reversing its bits always moves the bit.
 */
std::vector<uint8_t> diagonal(uint32_t x0, uint32_t y0, uint32_t width,
                              uint32_t height)
{
    const size_t rowbytes = ((size_t)width + 7) / 8;
    std::vector<uint8_t> out(rowbytes * height, 0);
    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            if (x0 + x == y0 + y)
            {
                out[y * rowbytes + x / 8] |= (uint8_t)(0x80 >> (x % 8));
            }
        }
    }
    return out;
}

std::vector<uint8_t> reversed(std::vector<uint8_t> v)
{
    TIFFReverseBits(v.data(), (tmsize_t)v.size());
    return v;
}

bool lsbMode(const char *mode) { return std::string(mode).back() == 'L'; }

/* The diagonal as the caller of the given open mode sees it. */
std::vector<uint8_t> callerDiagonal(const char *mode)
{
    std::vector<uint8_t> pixels = diagonal(0, 0, kWidth, kHeight);
    return lsbMode(mode) ? reversed(std::move(pixels)) : pixels;
}

void setBilevelFields(TIFF *tif, uint16_t scheme, uint16_t fillOrder)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kHeight), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, scheme), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_FILLORDER, fillOrder), 1);
}

/* Write the diagonal as one strip in the caller order of `mode`. */
void writeStrip(MemoryTiff &mem, const char *mode, uint16_t scheme,
                uint16_t fillOrder)
{
    ErrorCapture cap;
    TIFF *tif = mem.open(mode, cap.options());
    ASSERT_NE(tif, nullptr);
    setBilevelFields(tif, scheme, fillOrder);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kHeight), 1);
    std::vector<uint8_t> in = callerDiagonal(mode);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, in.data(), (tmsize_t)in.size()),
              (tmsize_t)in.size());
    TIFFClose(tif);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/* Decode strip 0 under the given read mode, expecting no diagnostics. */
std::vector<uint8_t> readStrip(MemoryTiff &mem, const char *mode)
{
    ErrorCapture cap;
    TIFF *tif = mem.open(mode, cap.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    std::vector<uint8_t> buf((size_t)TIFFStripSize(tif), 0xEE);
    const tmsize_t n =
        TIFFReadEncodedStrip(tif, 0, buf.data(), (tmsize_t)buf.size());
    EXPECT_EQ(n, (tmsize_t)buf.size());
    TIFFClose(tif);
    for (const auto &e : cap.errors())
    {
        ADD_FAILURE() << "unexpected error: " << e;
    }
    for (const auto &w : cap.warnings())
    {
        ADD_FAILURE() << "unexpected warning: " << w;
    }
    return buf;
}

/* The stored strip bytes, which TIFFReadRawStrip() returns unconverted. */
std::vector<uint8_t> rawStrip(MemoryTiff &mem)
{
    ErrorCapture cap;
    TIFF *tif = mem.open("r", cap.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    const tmsize_t size = TIFFRawStripSize(tif, 0);
    EXPECT_GT(size, 0);
    std::vector<uint8_t> raw(size > 0 ? (size_t)size : 0);
    if (size > 0)
    {
        EXPECT_EQ(TIFFReadRawStrip(tif, 0, raw.data(), size), size);
    }
    TIFFClose(tif);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
    return raw;
}

/* The RGBA raster under the given read mode, top-left oriented. */
std::vector<uint32_t> rgbaRaster(MemoryTiff &mem, const char *mode)
{
    ErrorCapture cap;
    TIFF *tif = mem.open(mode, cap.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    std::vector<uint32_t> raster((size_t)kWidth * kHeight, 0xDEADBEEFu);
    EXPECT_EQ(TIFFReadRGBAImageOriented(tif, kWidth, kHeight, raster.data(),
                                        ORIENTATION_TOPLEFT, 0),
              1);
    TIFFClose(tif);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
    return raster;
}

/*
 * The RGBA raster of a width x height image under the given read mode,
 * top-left oriented.  With `stopOnError` false the getters carry on past a
 * failed strile read; the diagnostics it raises are then returned in
 * `errors` instead of being checked.
 */
std::vector<uint32_t> rgbaRasterOf(MemoryTiff &mem, const char *mode,
                                   uint32_t width, uint32_t height,
                                   bool stopOnError = true,
                                   std::vector<std::string> *errors = nullptr)
{
    ErrorCapture cap;
    TIFF *tif = mem.open(mode, cap.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    std::vector<uint32_t> raster((size_t)width * height, 0xDEADBEEFu);
    EXPECT_EQ(TIFFReadRGBAImageOriented(tif, width, height, raster.data(),
                                        ORIENTATION_TOPLEFT,
                                        stopOnError ? 1 : 0),
              1);
    TIFFClose(tif);
    if (stopOnError)
    {
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    else if (errors != nullptr)
    {
        *errors = cap.errors();
    }
    return raster;
}

/*
 * Whether row y of a top-left oriented RGBA raster of the bilevel diagonal
 * (MinIsWhite) is exactly the diagonal: black at x == y, white elsewhere.
 */
bool isDiagonalRow(const std::vector<uint32_t> &raster, uint32_t width,
                   uint32_t y)
{
    for (uint32_t x = 0; x < width; x++)
    {
        const uint32_t rgb = raster[(size_t)y * width + x] & 0xFFFFFFu;
        if (rgb != (x == y ? 0u : 0xFFFFFFu))
        {
            return false;
        }
    }
    return true;
}

/* Each RGBA strip of the image, read with TIFFReadRGBAStrip(). */
std::vector<uint32_t> rgbaStrips(MemoryTiff &mem, const char *mode,
                                 uint32_t width, uint32_t height,
                                 uint32_t rowsPerStrip)
{
    ErrorCapture cap;
    TIFF *tif = mem.open(mode, cap.options());
    EXPECT_NE(tif, nullptr);
    if (tif == nullptr)
    {
        return {};
    }
    const size_t stripPixels = (size_t)width * rowsPerStrip;
    const size_t strips = (height + rowsPerStrip - 1) / rowsPerStrip;
    std::vector<uint32_t> out(stripPixels * strips, 0xDEADBEEFu);
    for (size_t strip = 0; strip < strips; strip++)
    {
        EXPECT_EQ(TIFFReadRGBAStrip(tif, (uint32_t)(strip * rowsPerStrip),
                                    out.data() + strip * stripPixels),
                  1);
    }
    TIFFClose(tif);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
    return out;
}

class FillOrderMode : public ::testing::TestWithParam<ModeCodec>
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(GetParam().scheme))
        {
            GTEST_SKIP() << GetParam().name << " codec not configured";
        }
    }
};

/*
 * The image data is in the open mode's bit order on both sides, whatever
 * the FillOrder tag says about the file, for every codec.
 */
TEST_P(FillOrderMode, StripDataFollowsTheOpenModeOrder)
{
    for (const char *wmode : {"w", "wL"})
    {
        for (const uint16_t fillOrder :
             {(uint16_t)FILLORDER_MSB2LSB, (uint16_t)FILLORDER_LSB2MSB})
        {
            MemoryTiff mem;
            SCOPED_TRACE(std::string("write ") + wmode + ", FillOrder " +
                         std::to_string(fillOrder));
            ASSERT_NO_FATAL_FAILURE(
                writeStrip(mem, wmode, GetParam().scheme, fillOrder));
            for (const char *rmode : {"r", "rL"})
            {
                SCOPED_TRACE(std::string("read ") + rmode);
                EXPECT_EQ(readStrip(mem, rmode), callerDiagonal(rmode));
            }
        }
    }
}

/*
 * The stored bytes and the FillOrder tag do not depend on the open mode:
 * a 'wL' writer produces the identical file to a 'w' writer given the same
 * image, and FillOrder = LSB2MSB stores the same bytes bit-reversed.
 */
TEST_P(FillOrderMode, StoredBytesIgnoreTheOpenModeOrder)
{
    MemoryTiff msb;
    ASSERT_NO_FATAL_FAILURE(
        writeStrip(msb, "w", GetParam().scheme, FILLORDER_MSB2LSB));
    const std::vector<uint8_t> stored = rawStrip(msb);
    ASSERT_FALSE(stored.empty());

    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(
        writeStrip(mem, "wL", GetParam().scheme, FILLORDER_MSB2LSB));
    EXPECT_EQ(rawStrip(mem), stored) << "wL, FillOrder 1";

    ASSERT_NO_FATAL_FAILURE(
        writeStrip(mem, "w", GetParam().scheme, FILLORDER_LSB2MSB));
    EXPECT_EQ(rawStrip(mem), reversed(stored)) << "w, FillOrder 2";

    ASSERT_NO_FATAL_FAILURE(
        writeStrip(mem, "wL", GetParam().scheme, FILLORDER_LSB2MSB));
    EXPECT_EQ(rawStrip(mem), reversed(stored)) << "wL, FillOrder 2";
}

/*
 * The scanline paths convert like the strip paths: data crosses the API in
 * the open mode's order.
 */
TEST_P(FillOrderMode, ScanlineDataFollowsTheOpenModeOrder)
{
    if (!GetParam().scanlines)
    {
        GTEST_SKIP() << GetParam().name << " has no row encoder";
    }
    const size_t rowbytes = ((size_t)kWidth + 7) / 8;
    MemoryTiff mem;
    {
        ErrorCapture cap;
        TIFF *tif = mem.open("wL", cap.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            setBilevelFields(tif, GetParam().scheme, FILLORDER_MSB2LSB));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kHeight), 1);
        const std::vector<uint8_t> image = callerDiagonal("wL");
        for (uint32_t y = 0; y < kHeight; y++)
        {
            const std::ptrdiff_t off = (std::ptrdiff_t)((size_t)y * rowbytes);
            std::vector<uint8_t> row(image.begin() + off,
                                     image.begin() + off +
                                         (std::ptrdiff_t)rowbytes);
            ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1) << y;
        }
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    for (const char *rmode : {"r", "rL"})
    {
        SCOPED_TRACE(std::string("read ") + rmode);
        ErrorCapture cap;
        TIFF *tif = mem.open(rmode, cap.options());
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> image((size_t)kHeight * rowbytes);
        for (uint32_t y = 0; y < kHeight; y++)
        {
            ASSERT_EQ(TIFFReadScanline(tif, &image[(size_t)y * rowbytes], y, 0),
                      1)
                << y;
        }
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
        EXPECT_EQ(image, callerDiagonal(rmode));
    }
}

/* The tile paths convert like the strip paths. */
TEST_P(FillOrderMode, TileDataFollowsTheOpenModeOrder)
{
    if (!GetParam().tiles)
    {
        GTEST_SKIP() << GetParam().name << " not exercised with tiles";
    }
    constexpr uint32_t kTile = 16;
    MemoryTiff mem;
    {
        ErrorCapture cap;
        TIFF *tif = mem.open("wL", cap.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            setBilevelFields(tif, GetParam().scheme, FILLORDER_MSB2LSB));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, kTile), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, kTile), 1);
        for (uint32_t ty = 0; ty < kHeight; ty += kTile)
        {
            for (uint32_t tx = 0; tx < kWidth; tx += kTile)
            {
                std::vector<uint8_t> in = reversed(diagonal(
                    tx, ty, kTile, kTile)); /* the caller order of 'wL' */
                ASSERT_GE(TIFFWriteTile(tif, in.data(), tx, ty, 0, 0), 1);
            }
        }
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    for (const char *rmode : {"r", "rL"})
    {
        SCOPED_TRACE(std::string("read ") + rmode);
        ErrorCapture cap;
        TIFF *tif = mem.open(rmode, cap.options());
        ASSERT_NE(tif, nullptr);
        for (uint32_t ty = 0; ty < kHeight; ty += kTile)
        {
            for (uint32_t tx = 0; tx < kWidth; tx += kTile)
            {
                std::vector<uint8_t> buf((size_t)TIFFTileSize(tif), 0xEE);
                ASSERT_GT(TIFFReadTile(tif, buf.data(), tx, ty, 0, 0), 0);
                std::vector<uint8_t> want = diagonal(tx, ty, kTile, kTile);
                if (lsbMode(rmode))
                {
                    want = reversed(std::move(want));
                }
                EXPECT_EQ(buf, want) << "tile " << tx << "," << ty;
            }
        }
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
}

/*
 * The built-in RGBA converters consume MSB-first packed samples: the
 * raster does not depend on the open mode's bit order, which names the
 * order of the caller's packed byte buffers only.
 */
TEST_P(FillOrderMode, RgbaRasterIgnoresTheModeOrder)
{
    constexpr uint32_t kTile = 16;
    for (const bool tiled : {false, true})
    {
        if (tiled && !GetParam().tiles)
        {
            continue;
        }
        SCOPED_TRACE(tiled ? "tiles" : "strips");
        MemoryTiff mem;
        {
            ErrorCapture cap;
            TIFF *tif = mem.open("w", cap.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setBilevelFields(tif, GetParam().scheme, FILLORDER_MSB2LSB));
            if (tiled)
            {
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, kTile), 1);
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, kTile), 1);
                for (uint32_t ty = 0; ty < kHeight; ty += kTile)
                {
                    for (uint32_t tx = 0; tx < kWidth; tx += kTile)
                    {
                        std::vector<uint8_t> in =
                            diagonal(tx, ty, kTile, kTile);
                        ASSERT_GE(TIFFWriteTile(tif, in.data(), tx, ty, 0, 0),
                                  1);
                    }
                }
            }
            else
            {
                ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kHeight), 1);
                std::vector<uint8_t> in = diagonal(0, 0, kWidth, kHeight);
                ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, in.data(),
                                                (tmsize_t)in.size()),
                          (tmsize_t)in.size());
            }
            TIFFClose(tif);
            EXPECT_TRUE(cap.errors().empty());
            EXPECT_TRUE(cap.warnings().empty());
        }
        const std::vector<uint32_t> expected = rgbaRaster(mem, "r");
        ASSERT_EQ(expected.size(), (size_t)kWidth * kHeight);
        /* (0, 0) is on the diagonal: black under MinIsWhite; (1, 0) white. */
        EXPECT_EQ(expected[0] & 0xFFFFFFu, 0u);
        EXPECT_EQ(expected[1] & 0xFFFFFFu, 0xFFFFFFu);
        EXPECT_EQ(rgbaRaster(mem, "rL"), expected);
    }
}

/*
 * The RGBA strip getter asks for whole subsampling blocks, two rows by
 * default, so for an odd number of rows it asks for more than the strip
 * holds.  The bit reversal for an 'rL' handle covers only the bytes the
 * read delivered (#1201).  Run under AddressSanitizer, this caught a heap
 * overflow past the strip buffer.
 */
TEST_P(FillOrderMode, RgbaOddStripRowCountsIgnoreTheModeOrder)
{
    struct Shape
    {
        uint32_t height;
        uint32_t rowsPerStrip;
    };
    for (const Shape shape : {Shape{1, 1}, Shape{3, 3}, Shape{5, 2}})
    {
        /* The JBIG encoder writes the whole image as one strip. */
        if (GetParam().scheme == COMPRESSION_JBIG &&
            shape.rowsPerStrip < shape.height)
        {
            continue;
        }
        SCOPED_TRACE("height " + std::to_string(shape.height) +
                     ", rows per strip " + std::to_string(shape.rowsPerStrip));
        MemoryTiff mem;
        {
            ErrorCapture cap;
            TIFF *tif = mem.open("w", cap.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setBilevelFields(tif, GetParam().scheme, FILLORDER_MSB2LSB));
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, shape.height), 1);
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, shape.rowsPerStrip), 1);
            const std::vector<uint8_t> image =
                diagonal(0, 0, kWidth, shape.height);
            const size_t rowbytes = ((size_t)kWidth + 7) / 8;
            uint32_t strip = 0;
            for (uint32_t row = 0; row < shape.height;
                 row += shape.rowsPerStrip, strip++)
            {
                const uint32_t rows =
                    std::min(shape.rowsPerStrip, shape.height - row);
                std::vector<uint8_t> in(
                    image.begin() + (std::ptrdiff_t)(row * rowbytes),
                    image.begin() + (std::ptrdiff_t)((row + rows) * rowbytes));
                ASSERT_EQ(TIFFWriteEncodedStrip(tif, strip, in.data(),
                                                (tmsize_t)in.size()),
                          (tmsize_t)in.size());
            }
            TIFFClose(tif);
            EXPECT_TRUE(cap.errors().empty());
            EXPECT_TRUE(cap.warnings().empty());
        }
        const std::vector<uint32_t> expected =
            rgbaRasterOf(mem, "r", kWidth, shape.height);
        ASSERT_EQ(expected.size(), (size_t)kWidth * shape.height);
        /* (0, 0) is on the diagonal: black under MinIsWhite; (1, 0) white. */
        EXPECT_EQ(expected[0] & 0xFFFFFFu, 0u);
        EXPECT_EQ(expected[1] & 0xFFFFFFu, 0xFFFFFFu);
        EXPECT_EQ(rgbaRasterOf(mem, "rL", kWidth, shape.height), expected);
        EXPECT_EQ(
            rgbaStrips(mem, "rL", kWidth, shape.height, shape.rowsPerStrip),
            rgbaStrips(mem, "r", kWidth, shape.height, shape.rowsPerStrip));
    }
}

/*
 * An RGBA read must not disturb the handle: a scanline read returns the
 * same bytes before and after an RGBA get on the same 'rL' handle, for
 * either FillOrder tag (the strile cache keeps the handle's order).
 */
TEST_P(FillOrderMode, ScanlineReadsSurviveAnRgbaRead)
{
    if (!GetParam().scanlines)
    {
        GTEST_SKIP() << GetParam().name << " has no row decoder";
    }
    const size_t rowbytes = ((size_t)kWidth + 7) / 8;
    const std::vector<uint8_t> image = callerDiagonal("rL");
    const std::vector<uint8_t> want(image.begin(),
                                    image.begin() + (std::ptrdiff_t)rowbytes);
    for (const uint16_t fillOrder :
         {(uint16_t)FILLORDER_MSB2LSB, (uint16_t)FILLORDER_LSB2MSB})
    {
        SCOPED_TRACE(std::string("FillOrder ") + std::to_string(fillOrder));
        MemoryTiff mem;
        ASSERT_NO_FATAL_FAILURE(
            writeStrip(mem, "w", GetParam().scheme, fillOrder));
        ErrorCapture cap;
        TIFF *tif = mem.open("rL", cap.options());
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> before(rowbytes, 0xEE);
        ASSERT_EQ(TIFFReadScanline(tif, before.data(), 0, 0), 1);
        std::vector<uint32_t> raster((size_t)kWidth * kHeight, 0xDEADBEEFu);
        ASSERT_EQ(TIFFReadRGBAImageOriented(tif, kWidth, kHeight, raster.data(),
                                            ORIENTATION_TOPLEFT, 0),
                  1);
        EXPECT_EQ(raster[0] & 0xFFFFFFu, 0u);
        std::vector<uint8_t> after(rowbytes, 0xEE);
        ASSERT_EQ(TIFFReadScanline(tif, after.data(), 0, 0), 1);
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
        EXPECT_EQ(before, want);
        EXPECT_EQ(after, want);
    }
}

namespace
{

int g_getterOrder = -1;

/* A replacement getter, as TIFFRGBAImage documents: it records the bit
 * order the handle reports while it runs. */
int recordingGetter(TIFFRGBAImage *img, uint32_t *raster, uint32_t w,
                    uint32_t h)
{
    (void)raster;
    (void)w;
    (void)h;
    g_getterOrder = TIFFIsMSB2LSB(img->tif);
    return 1;
}

} // namespace

/* A custom getter sees the open mode the caller selected. */
TEST(FillOrderModeRgba, CustomGetterSeesTheModeOrder)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(
        writeStrip(mem, "w", COMPRESSION_LZW, FILLORDER_MSB2LSB));
    ErrorCapture cap;
    TIFF *tif = mem.open("rL", cap.options());
    ASSERT_NE(tif, nullptr);
    char emsg[1024] = "";
    TIFFRGBAImage img;
    ASSERT_EQ(TIFFRGBAImageBegin(&img, tif, 0, emsg), 1) << emsg;
    img.get = recordingGetter;
    g_getterOrder = -1;
    std::vector<uint32_t> raster((size_t)kWidth * kHeight, 0);
    EXPECT_EQ(TIFFRGBAImageGet(&img, raster.data(), kWidth, kHeight), 1);
    TIFFRGBAImageEnd(&img);
    EXPECT_EQ(g_getterOrder, 0);
    EXPECT_EQ(TIFFIsMSB2LSB(tif), 0);
    TIFFClose(tif);
    EXPECT_TRUE(cap.errors().empty());
    EXPECT_TRUE(cap.warnings().empty());
}

/*
 * Byte-aligned samples have no fill order: the mode flag does not touch
 * them when a codec is in use.  (The uncompressed paths do reverse them,
 * the library's behaviour since inception; pinned below.)
 */
TEST_P(FillOrderMode, ByteSamplesIgnoreTheModeOrder)
{
    if (GetParam().bilevelOnly || GetParam().scheme == COMPRESSION_NONE)
    {
        GTEST_SKIP() << GetParam().name << " not applicable";
    }
    std::vector<uint8_t> gray((size_t)kWidth * kHeight);
    for (size_t i = 0; i < gray.size(); i++)
    {
        gray[i] = (uint8_t)(i & 0xFF);
    }
    for (const char *wmode : {"w", "wL"})
    {
        SCOPED_TRACE(std::string("write ") + wmode);
        MemoryTiff mem;
        {
            ErrorCapture cap;
            TIFF *tif = mem.open(wmode, cap.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kHeight), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, GetParam().scheme),
                      1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kHeight), 1);
            std::vector<uint8_t> in = gray;
            ASSERT_EQ(
                TIFFWriteEncodedStrip(tif, 0, in.data(), (tmsize_t)in.size()),
                (tmsize_t)in.size());
            TIFFClose(tif);
            EXPECT_TRUE(cap.errors().empty());
            EXPECT_TRUE(cap.warnings().empty());
        }
        for (const char *rmode : {"r", "rL"})
        {
            SCOPED_TRACE(std::string("read ") + rmode);
            EXPECT_EQ(readStrip(mem, rmode), gray);
        }
    }
}

/*
 * Pinned legacy behaviour: uncompressed data is reversed byte-blind, even
 * byte-aligned samples, when the tag and mode orders differ.
 */
TEST(FillOrderModeNone, UncompressedByteSamplesFollowTheModeOrder)
{
    std::vector<uint8_t> gray((size_t)kWidth * kHeight);
    for (size_t i = 0; i < gray.size(); i++)
    {
        gray[i] = (uint8_t)(i & 0xFF);
    }
    MemoryTiff mem;
    {
        ErrorCapture cap;
        TIFF *tif = mem.open("w", cap.options());
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kHeight), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        ASSERT_EQ(
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kHeight), 1);
        std::vector<uint8_t> in = gray;
        ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, in.data(), (tmsize_t)in.size()),
                  (tmsize_t)in.size());
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
    }
    EXPECT_EQ(readStrip(mem, "r"), gray);
    EXPECT_EQ(readStrip(mem, "rL"), reversed(gray));
}

/*
 * Uncompressed 8-bit RGB and RGBA, which an 'rL' handle reverses
 * byte-blind, read through every RGBA getter with an odd number of rows:
 * contiguous and separate planes, in strips and in tiles.  The rasters of
 * both modes hold exactly the written samples (#1201).  The alpha values
 * change under bit reversal (0x80 and 0x01, 0x7F and 0xFE), so a separate
 * alpha plane that is not converted, or converted twice, shows.
 */
TEST(FillOrderModeNone, RgbaByteSamplesWithOddRowCountsIgnoreTheModeOrder)
{
    constexpr uint32_t kW = 17;
    constexpr uint32_t kH = 5;
    constexpr uint32_t kTile = 16;
    auto sample = [](uint32_t x, uint32_t y, uint32_t s)
    {
        static const uint8_t kAlpha[4] = {0x80, 0x01, 0x7F, 0xFE};
        return s == 3
                   ? kAlpha[(x + y) % 4]
                   : (uint8_t)(((x * 13u + y * 37u + s * 53u) ^ 0xA5u) & 0xFFu);
    };
    for (const uint16_t channels : {(uint16_t)3, (uint16_t)4})
    {
        for (const uint16_t planar :
             {(uint16_t)PLANARCONFIG_CONTIG, (uint16_t)PLANARCONFIG_SEPARATE})
        {
            for (const bool tiled : {false, true})
            {
                SCOPED_TRACE(std::string(channels == 4 ? "RGBA " : "RGB ") +
                             (planar == PLANARCONFIG_CONTIG ? "contiguous"
                                                            : "separate") +
                             (tiled ? " tiles" : " strips"));
                MemoryTiff mem;
                {
                    ErrorCapture cap;
                    TIFF *tif = mem.open("w", cap.options());
                    ASSERT_NE(tif, nullptr);
                    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kW), 1);
                    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kH), 1);
                    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
                    ASSERT_EQ(
                        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, channels),
                        1);
                    ASSERT_EQ(
                        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB),
                        1);
                    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, planar),
                              1);
                    if (channels == 4)
                    {
                        /* Associated alpha passes through the getters as is. */
                        const uint16_t extra[1] = {EXTRASAMPLE_ASSOCALPHA};
                        ASSERT_EQ(
                            TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, extra),
                            1);
                    }
                    const uint16_t planes =
                        planar == PLANARCONFIG_SEPARATE ? channels : 1;
                    const uint32_t spp =
                        planar == PLANARCONFIG_SEPARATE ? 1 : channels;
                    if (tiled)
                    {
                        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, kTile),
                                  1);
                        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, kTile),
                                  1);
                        std::vector<uint8_t> tile((size_t)kTile * kTile * spp);
                        for (uint16_t p = 0; p < planes; p++)
                        {
                            for (uint32_t tx = 0; tx < kW; tx += kTile)
                            {
                                for (uint32_t y = 0; y < kTile; y++)
                                {
                                    for (uint32_t x = 0; x < kTile; x++)
                                    {
                                        for (uint32_t s = 0; s < spp; s++)
                                        {
                                            tile[((size_t)y * kTile + x) * spp +
                                                 s] = sample(tx + x, y, p + s);
                                        }
                                    }
                                }
                                ASSERT_GE(TIFFWriteTile(tif, tile.data(), tx, 0,
                                                        0, p),
                                          1);
                            }
                        }
                    }
                    else
                    {
                        /* Strips of 3 rows, then 2: the getter asks for 4. */
                        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 3),
                                  1);
                        std::vector<uint8_t> row((size_t)kW * spp);
                        for (uint16_t p = 0; p < planes; p++)
                        {
                            for (uint32_t y = 0; y < kH; y++)
                            {
                                for (uint32_t x = 0; x < kW; x++)
                                {
                                    for (uint32_t s = 0; s < spp; s++)
                                    {
                                        row[(size_t)x * spp + s] =
                                            sample(x, y, p + s);
                                    }
                                }
                                ASSERT_EQ(
                                    TIFFWriteScanline(tif, row.data(), y, p),
                                    1);
                            }
                        }
                    }
                    TIFFClose(tif);
                    EXPECT_TRUE(cap.errors().empty());
                    EXPECT_TRUE(cap.warnings().empty());
                }
                for (const char *mode : {"r", "rL"})
                {
                    SCOPED_TRACE(std::string("mode ") + mode);
                    const std::vector<uint32_t> raster =
                        rgbaRasterOf(mem, mode, kW, kH);
                    ASSERT_EQ(raster.size(), (size_t)kW * kH);
                    for (uint32_t y = 0; y < kH; y++)
                    {
                        for (uint32_t x = 0; x < kW; x++)
                        {
                            const uint32_t px = raster[(size_t)y * kW + x];
                            ASSERT_EQ(TIFFGetR(px), sample(x, y, 0));
                            ASSERT_EQ(TIFFGetG(px), sample(x, y, 1));
                            ASSERT_EQ(TIFFGetB(px), sample(x, y, 2));
                            ASSERT_EQ(TIFFGetA(px),
                                      channels == 4 ? sample(x, y, 3) : 0xFFu)
                                << "x " << x << ", y " << y;
                        }
                    }
                }
            }
        }
    }
}

/*
 * When a strip read fails and the getter carries on (stop on error off),
 * the reader has not put the data in the open mode's order, so an 'rL'
 * handle must not reverse it.  Strip 1 is truncated: PackBits and LZW
 * decode its first rows and then fail, and those rows, like every row of
 * the intact strips, come out as written in both modes.  (Deflate is not
 * used: it clears the whole strip on failure, which reverses to itself.)
 */
TEST(FillOrderModeRgba, FailedStripReadIsNotReversed)
{
    constexpr uint32_t kRows = 8;
    for (const uint16_t scheme :
         {(uint16_t)COMPRESSION_PACKBITS, (uint16_t)COMPRESSION_LZW})
    {
        if (!TIFFIsCODECConfigured(scheme))
        {
            continue;
        }
        SCOPED_TRACE("compression " + std::to_string(scheme));
        /* Encode the strips, then write them raw with strip 1 truncated. */
        std::vector<std::vector<uint8_t>> strips;
        {
            MemoryTiff enc;
            ErrorCapture cap;
            TIFF *tif = enc.open("w", cap.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setBilevelFields(tif, scheme, FILLORDER_MSB2LSB));
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kRows), 1);
            const std::vector<uint8_t> image = diagonal(0, 0, kWidth, kHeight);
            const size_t stripBytes = ((size_t)kWidth + 7) / 8 * kRows;
            for (uint32_t strip = 0; strip < kHeight / kRows; strip++)
            {
                std::vector<uint8_t> in(
                    image.begin() + (std::ptrdiff_t)(strip * stripBytes),
                    image.begin() + (std::ptrdiff_t)((strip + 1) * stripBytes));
                ASSERT_EQ(TIFFWriteEncodedStrip(tif, strip, in.data(),
                                                (tmsize_t)in.size()),
                          (tmsize_t)in.size());
            }
            TIFFClose(tif);
            tif = enc.open("r", cap.options());
            ASSERT_NE(tif, nullptr);
            for (uint32_t strip = 0; strip < kHeight / kRows; strip++)
            {
                std::vector<uint8_t> raw(
                    (size_t)TIFFGetStrileByteCount(tif, strip));
                ASSERT_EQ(TIFFReadRawStrip(tif, strip, raw.data(),
                                           (tmsize_t)raw.size()),
                          (tmsize_t)raw.size());
                strips.push_back(raw);
            }
            TIFFClose(tif);
            EXPECT_TRUE(cap.errors().empty());
        }
        MemoryTiff mem;
        {
            ErrorCapture cap;
            TIFF *tif = mem.open("w", cap.options());
            ASSERT_NE(tif, nullptr);
            ASSERT_NO_FATAL_FAILURE(
                setBilevelFields(tif, scheme, FILLORDER_MSB2LSB));
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kRows), 1);
            for (uint32_t strip = 0; strip < strips.size(); strip++)
            {
                const tmsize_t size = strip == 1
                                          ? (tmsize_t)strips[strip].size() / 2
                                          : (tmsize_t)strips[strip].size();
                ASSERT_EQ(
                    TIFFWriteRawStrip(tif, strip, strips[strip].data(), size),
                    size);
            }
            TIFFClose(tif);
            EXPECT_TRUE(cap.errors().empty());
        }
        size_t decodedRows[2] = {0, 0};
        int m = 0;
        for (const char *mode : {"r", "rL"})
        {
            SCOPED_TRACE(std::string("mode ") + mode);
            std::vector<std::string> errors;
            const std::vector<uint32_t> raster =
                rgbaRasterOf(mem, mode, kWidth, kHeight, false, &errors);
            ASSERT_EQ(raster.size(), (size_t)kWidth * kHeight);
            /* The truncated strip was read, and its read failed. */
            EXPECT_FALSE(errors.empty());
            /* Every row of the intact strips is converted. */
            for (uint32_t y = 0; y < kHeight; y++)
            {
                if (y / kRows != 1)
                {
                    EXPECT_TRUE(isDiagonalRow(raster, kWidth, y))
                        << "row " << y;
                }
            }
            /* The rows the failed read delivered are converted too. */
            size_t rows = 0;
            while (rows < kRows &&
                   isDiagonalRow(raster, kWidth, kRows + (uint32_t)rows))
            {
                rows++;
            }
            EXPECT_GT(rows, 0u);
            EXPECT_LT(rows, kRows);
            decodedRows[m++] = rows;
        }
        EXPECT_EQ(decodedRows[0], decodedRows[1]);
    }
}

/* TIFFReadFromUserBuffer() converts to the mode order like the strip path. */
TEST(FillOrderModeLzw, ReadFromUserBufferFollowsTheModeOrder)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(
        writeStrip(mem, "w", COMPRESSION_LZW, FILLORDER_MSB2LSB));
    std::vector<uint8_t> stored = rawStrip(mem);
    ASSERT_FALSE(stored.empty());
    for (const char *rmode : {"r", "rL"})
    {
        SCOPED_TRACE(std::string("read ") + rmode);
        ErrorCapture cap;
        TIFF *tif = mem.open(rmode, cap.options());
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> in = stored;
        std::vector<uint8_t> out((size_t)TIFFStripSize(tif), 0xEE);
        ASSERT_EQ(TIFFReadFromUserBuffer(tif, 0, in.data(), (tmsize_t)in.size(),
                                         out.data(), (tmsize_t)out.size()),
                  1);
        TIFFClose(tif);
        EXPECT_TRUE(cap.errors().empty());
        EXPECT_TRUE(cap.warnings().empty());
        EXPECT_EQ(out, callerDiagonal(rmode));
    }
}

std::string modeCodecName(const ::testing::TestParamInfo<ModeCodec> &info)
{
    return info.param.name;
}

INSTANTIATE_TEST_SUITE_P(Codecs, FillOrderMode,
                         ::testing::ValuesIn(kModeCodecs), modeCodecName);

} // namespace
