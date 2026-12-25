/*
 * Black-box tests of the tiffcp command-line tool: separate planar
 * layouts.
 */

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"

using tiffcptool::runTiffcpOk;

namespace
{

/* ------------- separate-planar multi-byte copy regression ------------- */
/*
 * Ported from test/test_tiffcp_multibyte_separate.c (Doron Gal):
 * regression tests for tiffcp's separate-planar buffer paths, which
 * assumed bytes-per-sample == 1 and silently corrupted 16-bit
 * separate-planar images:
 *  - tiffcp_readSeparateStripsIntoBuffer()  (strips -> tiles)
 *  - tiffcp_writeBufferToSeparateStrips()   (tiles -> strips)
 *  - tiffcp_writeBufferToSeparateTiles()    (tiles -> differently sized tiles)
 * 8-bit cells are controls that passed before and after the fix.  With
 * SamplesPerPixel == 1 the separate and contiguous layouts are identical
 * and rows are copied whole, so sub-byte and 12-bit single-sample images
 * convert through the same path: covered at 1, 4 and 12 bits.
 */

constexpr uint32_t kMsWidth = 64;
constexpr uint32_t kMsHeight = 64;
constexpr uint16_t kMsSamples = 3;

/* Sample value at (sample, x, y): fits in both 8 and 16 bits. */
unsigned msPatternValue(unsigned s, uint32_t x, uint32_t y, unsigned bps)
{
    if (bps == 8)
    {
        return (s * 85 + y * 3 + x * 5) & 0xFF;
    }
    return (s + 1) * 1000 + y * kMsWidth + x;
}

/* Write a separate-planar uncompressed RGB image with the deterministic
 * pattern, as strips or 32x32 tiles. */
void msWriteReference(const std::string &path, bool tiled, unsigned bps,
                      uint32_t rowsPerStrip)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr) << path;
    const unsigned bytesPerSample = bps / 8;
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kMsWidth), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kMsHeight), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, kMsSamples), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT), 1);
    if (tiled)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, 32), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, 32), 1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
    }

    for (uint16_t s = 0; s < kMsSamples; s++)
    {
        std::vector<uint8_t> plane(static_cast<size_t>(kMsWidth) * kMsHeight *
                                   bytesPerSample);
        for (uint32_t y = 0; y < kMsHeight; y++)
        {
            for (uint32_t x = 0; x < kMsWidth; x++)
            {
                unsigned v = msPatternValue(s, x, y, bps);
                uint8_t *p =
                    plane.data() +
                    (static_cast<size_t>(y) * kMsWidth + x) * bytesPerSample;
                p[0] = static_cast<uint8_t>(v & 0xFF);
                if (bytesPerSample == 2)
                {
                    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
                }
            }
        }
        if (tiled)
        {
            for (uint32_t tiley = 0; tiley < kMsHeight; tiley += 32)
            {
                for (uint32_t tilex = 0; tilex < kMsWidth; tilex += 32)
                {
                    uint8_t tilebuf[32 * 32 * 2];
                    for (uint32_t ty = 0; ty < 32; ty++)
                    {
                        for (uint32_t tx = 0; tx < 32; tx++)
                        {
                            const uint8_t *src =
                                plane.data() +
                                (static_cast<size_t>(tiley + ty) * kMsWidth +
                                 tilex + tx) *
                                    bytesPerSample;
                            memcpy(tilebuf +
                                       (static_cast<size_t>(ty) * 32 + tx) *
                                           bytesPerSample,
                                   src, bytesPerSample);
                        }
                    }
                    ASSERT_GE(TIFFWriteTile(tif, tilebuf, tilex, tiley, 0, s),
                              0);
                }
            }
        }
        else
        {
            const size_t planeRowSize =
                static_cast<size_t>(kMsWidth) * bytesPerSample;
            for (uint32_t y = 0; y < kMsHeight; y++)
            {
                ASSERT_GE(
                    TIFFWriteScanline(tif,
                                      plane.data() +
                                          static_cast<size_t>(y) * planeRowSize,
                                      y, s),
                    0);
            }
        }
    }
    TIFFClose(tif);
}

/* Read back a separate-planar uncompressed image and verify every sample
 * against the deterministic pattern. */
testing::AssertionResult msCheckPattern(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    uint32_t w = 0, h = 0;
    uint16_t bps = 0, spp = 0, planar = 0, photometric = 0;
    (void)TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    (void)TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    (void)TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bps);
    (void)TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &spp);
    (void)TIFFGetField(tif, TIFFTAG_PLANARCONFIG, &planar);
    (void)TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric);
    if (w != kMsWidth || h != kMsHeight || spp != kMsSamples ||
        planar != PLANARCONFIG_SEPARATE || (bps != 8 && bps != 16))
    {
        TIFFClose(tif);
        return testing::AssertionFailure()
               << path << ": unexpected geometry w=" << w << " h=" << h
               << " bps=" << bps << " spp=" << spp << " planar=" << planar;
    }
    /* RGB inputs must round-trip as RGB (no photometric conversion). */
    if (photometric != PHOTOMETRIC_RGB)
    {
        TIFFClose(tif);
        return testing::AssertionFailure()
               << path << ": unexpected photometric " << photometric;
    }
    const bool tiled = TIFFIsTiled(tif) != 0;
    const unsigned bytesPerSample = bps / 8u;
    std::vector<uint8_t> rowbuf(static_cast<size_t>(kMsWidth) * bytesPerSample);
    for (uint16_t s = 0; s < kMsSamples; s++)
    {
        for (uint32_t y = 0; y < kMsHeight; y++)
        {
            if (tiled)
            {
                uint32_t tw = 0, th = 0;
                (void)TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tw);
                (void)TIFFGetField(tif, TIFFTAG_TILELENGTH, &th);
                if (tw == 0 || th == 0 || tw > kMsWidth || th > kMsHeight)
                {
                    TIFFClose(tif);
                    return testing::AssertionFailure()
                           << path << ": unexpected tile geometry " << tw << "x"
                           << th;
                }
                std::vector<uint8_t> tilebuf(static_cast<size_t>(tw) * th *
                                             bytesPerSample);
                for (uint32_t tilex = 0; tilex < kMsWidth; tilex += tw)
                {
                    const uint32_t ntx =
                        kMsWidth - tilex < tw ? kMsWidth - tilex : tw;
                    if (TIFFReadTile(tif, tilebuf.data(), tilex, y - (y % th),
                                     0, s) < 0)
                    {
                        TIFFClose(tif);
                        return testing::AssertionFailure()
                               << path << ": tile read failed at " << tilex
                               << "," << y;
                    }
                    for (uint32_t tx = 0; tx < ntx; tx++)
                    {
                        memcpy(rowbuf.data() +
                                   (static_cast<size_t>(tilex) + tx) *
                                       bytesPerSample,
                               tilebuf.data() +
                                   (static_cast<size_t>(y % th) * tw + tx) *
                                       bytesPerSample,
                               bytesPerSample);
                    }
                }
            }
            else if (TIFFReadScanline(tif, rowbuf.data(), y, s) < 0)
            {
                TIFFClose(tif);
                return testing::AssertionFailure()
                       << path << ": scanline read failed at " << y;
            }
            for (uint32_t x = 0; x < kMsWidth; x++)
            {
                const unsigned expect = msPatternValue(s, x, y, bps);
                const uint8_t *p =
                    rowbuf.data() + static_cast<size_t>(x) * bytesPerSample;
                const unsigned got =
                    bytesPerSample == 1
                        ? p[0]
                        : static_cast<unsigned>(p[0]) |
                              (static_cast<unsigned>(p[1]) << 8);
                if (got != expect)
                {
                    TIFFClose(tif);
                    return testing::AssertionFailure()
                           << path << ": pixel mismatch sample " << s
                           << " x=" << x << " y=" << y << ": got " << got
                           << " expected " << expect;
                }
            }
        }
    }
    TIFFClose(tif);
    return testing::AssertionSuccess();
}

/* Run one conversion cell: convert `in` with `args` and verify the
 * pattern survived. */
void msRunCell(const std::vector<std::string> &args, const std::string &in,
               const std::string &out)
{
    std::vector<std::string> full = args;
    full.push_back(in);
    full.push_back(out);
    runTiffcpOk(full);
    EXPECT_TRUE(msCheckPattern(out));
    (void)std::remove(out.c_str());
}

class TiffcpMultibyteSeparate : public testing::Test
{
  protected:
    void SetUp() override
    {
        /* Each test writes the reference inputs it needs and removes
         * them again; the pattern writer asserts internally. */
    }
    void writeAndCheck(const std::string &path, bool tiled, unsigned bps)
    {
        msWriteReference(path, tiled, bps, 21);
        if (!HasFatalFailure())
        {
            EXPECT_TRUE(msCheckPattern(path));
        }
    }
};

TEST_F(TiffcpMultibyteSeparate, SixteenBitStripsToTiles)
{
    /* tiffcp_readSeparateStripsIntoBuffer(): corrupt before the fix. */
    const std::string in = "tool_tiffcp_ms16_strips.tif";
    writeAndCheck(in, false, 16);
    msRunCell({"-c", "none", "-t", "-w", "32", "-l", "32"}, in,
              "tool_tiffcp_ms16_out_tiles.tif");
    (void)std::remove(in.c_str());
}

TEST_F(TiffcpMultibyteSeparate, SixteenBitTilesToStrips)
{
    /* tiffcp_writeBufferToSeparateStrips(): corrupt before the fix. */
    const std::string in = "tool_tiffcp_ms16_tiles.tif";
    writeAndCheck(in, true, 16);
    msRunCell({"-c", "none", "-s"}, in, "tool_tiffcp_ms16_out_strips.tif");
    (void)std::remove(in.c_str());
}

TEST_F(TiffcpMultibyteSeparate, SixteenBitTilesToResizedTiles)
{
    /* tiffcp_writeBufferToSeparateTiles(): corrupt before the fix. */
    const std::string in = "tool_tiffcp_ms16_tiles2.tif";
    writeAndCheck(in, true, 16);
    msRunCell({"-c", "none", "-t", "-w", "16", "-l", "16"}, in,
              "tool_tiffcp_ms16_out_tiles16.tif");
    (void)std::remove(in.c_str());
}

TEST_F(TiffcpMultibyteSeparate, EightBitControls)
{
    /* 8-bit cells pass before and after the fix. */
    const std::string strips = "tool_tiffcp_ms8_strips.tif";
    const std::string tiles = "tool_tiffcp_ms8_tiles.tif";
    writeAndCheck(strips, false, 8);
    writeAndCheck(tiles, true, 8);
    msRunCell({"-c", "none", "-t", "-w", "32", "-l", "32"}, strips,
              "tool_tiffcp_ms8_out_tiles.tif");
    msRunCell({"-c", "none", "-s"}, tiles, "tool_tiffcp_ms8_out_strips.tif");
    msRunCell({"-c", "none", "-t", "-w", "16", "-l", "16"}, tiles,
              "tool_tiffcp_ms8_out_tiles16.tif");
    (void)std::remove(strips.c_str());
    (void)std::remove(tiles.c_str());
}

/* Single-sample images with sub-byte or 12-bit samples: with spp == 1
 * the separate and contiguous layouts are identical, so tiffcp converts
 * them with a whole-row copy whatever the bit depth.  Samples are packed
 * MSB-first within each row, as FillOrder MSB2LSB requires. */

constexpr uint32_t kSbWidth = 37;
constexpr uint32_t kSbHeight = 29;

unsigned sbPattern(uint32_t x, uint32_t y, unsigned bps)
{
    return (x * 5u + y * 3u + 1u) & ((1u << bps) - 1u);
}

void sbPackRow(uint8_t *row, uint32_t y, unsigned bps)
{
    for (uint32_t x = 0; x < kSbWidth; x++)
    {
        const unsigned v = sbPattern(x, y, bps);
        for (unsigned b = 0; b < bps; b++)
        {
            if ((v >> (bps - 1u - b)) & 1u)
            {
                const size_t pos = static_cast<size_t>(x) * bps + b;
                row[pos >> 3] |= static_cast<uint8_t>(0x80u >> (pos & 7u));
            }
        }
    }
}

void sbWriteReference(const std::string &path, unsigned bps)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr) << path;
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kSbWidth), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kSbHeight), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 5), 1);
    const tmsize_t rowsize = TIFFScanlineSize(tif);
    ASSERT_GT(rowsize, 0);
    std::vector<uint8_t> row(static_cast<size_t>(rowsize));
    for (uint32_t y = 0; y < kSbHeight; y++)
    {
        std::fill(row.begin(), row.end(), 0);
        sbPackRow(row.data(), y, bps);
        ASSERT_GE(TIFFWriteScanline(tif, row.data(), y, 0), 0);
    }
    TIFFClose(tif);
}

/* Verify a contiguous tiled single-sample output against sbPattern(). */
testing::AssertionResult sbCheckTiles(const std::string &path, unsigned bps)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    uint32_t w = 0, h = 0, tw = 0, th = 0;
    uint16_t fbps = 0, spp = 0;
    (void)TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    (void)TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    (void)TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &fbps);
    (void)TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &spp);
    (void)TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tw);
    (void)TIFFGetField(tif, TIFFTAG_TILELENGTH, &th);
    if (w != kSbWidth || h != kSbHeight || fbps != bps || spp != 1 ||
        !TIFFIsTiled(tif) || tw == 0 || th == 0)
    {
        TIFFClose(tif);
        return testing::AssertionFailure()
               << path << ": unexpected geometry w=" << w << " h=" << h
               << " bps=" << fbps << " spp=" << spp << " tw=" << tw
               << " th=" << th;
    }
    const tmsize_t tileRowSize = TIFFTileRowSize(tif);
    const tmsize_t tileSize = TIFFTileSize(tif);
    if (tileRowSize <= 0 || tileSize <= 0)
    {
        TIFFClose(tif);
        return testing::AssertionFailure() << path << ": bad tile sizes";
    }
    std::vector<uint8_t> tilebuf(static_cast<size_t>(tileSize));
    for (uint32_t tiley = 0; tiley < h; tiley += th)
    {
        for (uint32_t tilex = 0; tilex < w; tilex += tw)
        {
            if (TIFFReadTile(tif, tilebuf.data(), tilex, tiley, 0, 0) < 0)
            {
                TIFFClose(tif);
                return testing::AssertionFailure()
                       << path << ": cannot read tile at " << tilex << ","
                       << tiley;
            }
            for (uint32_t y = tiley; y < tiley + th && y < h; y++)
            {
                const uint8_t *rowp =
                    tilebuf.data() + static_cast<size_t>(y - tiley) *
                                         static_cast<size_t>(tileRowSize);
                for (uint32_t x = tilex; x < tilex + tw && x < w; x++)
                {
                    const unsigned expect = sbPattern(x, y, bps);
                    unsigned got = 0;
                    for (unsigned b = 0; b < bps; b++)
                    {
                        const size_t pos =
                            static_cast<size_t>(x - tilex) * bps + b;
                        got = (got << 1) |
                              ((static_cast<unsigned>(rowp[pos >> 3]) >>
                                (7u - (pos & 7u))) &
                               1u);
                    }
                    if (got != expect)
                    {
                        TIFFClose(tif);
                        return testing::AssertionFailure()
                               << path << ": pixel mismatch x=" << x
                               << " y=" << y << ": got " << got << " expected "
                               << expect;
                    }
                }
            }
        }
    }
    TIFFClose(tif);
    return testing::AssertionSuccess();
}

class TiffcpSubByteSeparate : public testing::TestWithParam<unsigned>
{
};

TEST_P(TiffcpSubByteSeparate, SeparateStripsToContigTiles)
{
    const unsigned bps = GetParam();
    const std::string in =
        "tool_tiffcp_sb" + std::to_string(bps) + "_strips.tif";
    const std::string out =
        "tool_tiffcp_sb" + std::to_string(bps) + "_out_tiles.tif";
    sbWriteReference(in, bps);
    if (HasFatalFailure())
    {
        return;
    }
    runTiffcpOk(
        {"-c", "none", "-p", "contig", "-t", "-w", "16", "-l", "16", in, out});
    EXPECT_TRUE(sbCheckTiles(out, bps));
    (void)std::remove(in.c_str());
    (void)std::remove(out.c_str());
}

INSTANTIATE_TEST_SUITE_P(BitDepths, TiffcpSubByteSeparate,
                         testing::Values(1u, 4u, 12u),
                         [](const testing::TestParamInfo<unsigned> &info)
                         { return "bps" + std::to_string(info.param); });

} // namespace
