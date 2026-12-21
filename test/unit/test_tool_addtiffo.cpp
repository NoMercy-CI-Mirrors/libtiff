/*
 * Black-box tests of the addtiffo contrib tool (contrib/addtiffo), run
 * as a child process through tool_runner.h.
 *
 * addtiffo opens a TIFF file for update and appends one reduced-resolution
 * directory (SubFileType FILETYPE_REDUCEDIMAGE) per requested reduction
 * factor, each ceil(width / factor) by ceil(height / factor) with the
 * same sample layout and block organisation as the full-resolution image.
 *
 * The cases write a small image whose pixel values encode their
 * coordinates and sample index, run addtiffo on it, and check the
 * directories it appended: their count, dimensions and layout, and their
 * pixels (each nearest-resampled overview pixel must be the top-left
 * source pixel of the factor x factor cell it covers, and each
 * average-resampled pixel the mean of the cell's pixels).  The
 * failure cases check that bad arguments, unreadable files, unsupported
 * images and image data that fails to read give a non-zero exit status.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

using tifftest::directoryCount;
using tifftest::RawTiff;
using tifftest::runTool;
using tifftest::ToolResult;

namespace
{

/* The layout of a generated input image. */
struct Layout
{
    uint32_t width = 64;
    uint32_t height = 48;
    uint16_t spp = 1;
    uint16_t planar = PLANARCONFIG_CONTIG;
    bool tiled = false;
    uint32_t rowsPerStrip = 8;
    uint32_t tileSize = 16;
    uint16_t photometric = 0;
    bool setSubsampling = false;
    uint16_t hSub = 1;
    uint16_t vSub = 1;
};

/* The value of sample s of source pixel (x, y). */
unsigned char sourceValue(uint32_t x, uint32_t y, uint32_t s)
{
    return static_cast<unsigned char>((x * 3 + y * 7 + s * 85) & 0xff);
}

/* Decoded 8-bit samples, indexed [(s * height + y) * width + x]. */
struct Samples
{
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t spp = 0;
    std::vector<unsigned char> data;

    unsigned char at(uint32_t x, uint32_t y, uint32_t s) const
    {
        return data[(static_cast<size_t>(s) * height + y) * width + x];
    }
};

bool writeInput(const std::string &path, const Layout &l)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, l.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, l.height);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, l.spp);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, l.planar);
    const uint16_t photo =
        l.photometric != 0
            ? l.photometric
            : (l.spp == 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photo);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    if (l.setSubsampling)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, l.hSub, l.vSub);
    }
    bool ok = true;
    const bool separate = l.planar == PLANARCONFIG_SEPARATE;
    const uint32_t planes = separate ? l.spp : 1;
    const uint32_t perPixel = separate ? 1 : l.spp;
    if (l.tiled)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, l.tileSize);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, l.tileSize);
        std::vector<unsigned char> tile(static_cast<size_t>(TIFFTileSize(tif)));
        for (uint32_t p = 0; ok && p < planes; p++)
        {
            for (uint32_t ty = 0; ok && ty < l.height; ty += l.tileSize)
            {
                for (uint32_t tx = 0; ok && tx < l.width; tx += l.tileSize)
                {
                    std::fill(tile.begin(), tile.end(), 0);
                    for (uint32_t y = ty; y < ty + l.tileSize && y < l.height;
                         y++)
                    {
                        for (uint32_t x = tx;
                             x < tx + l.tileSize && x < l.width; x++)
                        {
                            for (uint32_t s = 0; s < perPixel; s++)
                            {
                                tile[((static_cast<size_t>(y - ty) *
                                           l.tileSize +
                                       (x - tx)) *
                                      perPixel) +
                                     s] = sourceValue(x, y, p + s);
                            }
                        }
                    }
                    ok = TIFFWriteTile(tif, tile.data(), tx, ty, 0,
                                       static_cast<tsample_t>(p)) >= 0;
                }
            }
        }
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, l.rowsPerStrip);
        std::vector<unsigned char> row(static_cast<size_t>(l.width) * perPixel);
        for (uint32_t p = 0; ok && p < planes; p++)
        {
            for (uint32_t y = 0; ok && y < l.height; y++)
            {
                for (uint32_t x = 0; x < l.width; x++)
                {
                    for (uint32_t s = 0; s < perPixel; s++)
                    {
                        row[static_cast<size_t>(x) * perPixel + s] =
                            sourceValue(x, y, p + s);
                    }
                }
                ok = TIFFWriteScanline(tif, row.data(), y,
                                       static_cast<tsample_t>(p)) >= 0;
            }
        }
    }
    TIFFClose(tif);
    return ok;
}

/* Decode the current directory of tif, a strip or tile organised image
 * with 8-bit samples, into s. */
testing::AssertionResult readSamples(TIFF *tif, Samples &out)
{
    uint16_t bps = 0;
    uint16_t planar = PLANARCONFIG_CONTIG;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &out.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &out.height);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &out.spp);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar);
    if (bps != 8)
    {
        return testing::AssertionFailure() << "BitsPerSample " << bps;
    }
    out.data.assign(static_cast<size_t>(out.width) * out.height * out.spp, 0);
    const bool separate = planar == PLANARCONFIG_SEPARATE;
    const uint32_t planes = separate ? out.spp : 1;
    const uint32_t perPixel = separate ? 1 : out.spp;

    uint32_t bw = out.width;
    uint32_t bh = 0;
    tmsize_t blockSize = 0;
    if (TIFFIsTiled(tif))
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &bw);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &bh);
        blockSize = TIFFTileSize(tif);
    }
    else
    {
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &bh);
        if (bh > out.height)
        {
            bh = out.height;
        }
        blockSize = TIFFStripSize(tif);
    }
    if (bw == 0 || bh == 0 || blockSize <= 0)
    {
        return testing::AssertionFailure() << "invalid block size";
    }
    std::vector<unsigned char> block(static_cast<size_t>(blockSize));
    for (uint32_t p = 0; p < planes; p++)
    {
        for (uint32_t by = 0; by < out.height; by += bh)
        {
            for (uint32_t bx = 0; bx < out.width; bx += bw)
            {
                tmsize_t got;
                if (TIFFIsTiled(tif))
                {
                    got = TIFFReadEncodedTile(
                        tif,
                        TIFFComputeTile(tif, bx, by, 0,
                                        static_cast<tsample_t>(p)),
                        block.data(), blockSize);
                }
                else
                {
                    got = TIFFReadEncodedStrip(
                        tif,
                        TIFFComputeStrip(tif, by, static_cast<tsample_t>(p)),
                        block.data(), blockSize);
                }
                if (got < 0)
                {
                    return testing::AssertionFailure()
                           << "can not read block at (" << bx << "," << by
                           << ") plane " << p;
                }
                for (uint32_t y = by; y < by + bh && y < out.height; y++)
                {
                    for (uint32_t x = bx; x < bx + bw && x < out.width; x++)
                    {
                        for (uint32_t s = 0; s < perPixel; s++)
                        {
                            out.data[(static_cast<size_t>(p + s) * out.height +
                                      y) *
                                         out.width +
                                     x] =
                                block[(static_cast<size_t>(y - by) * bw +
                                       (x - bx)) *
                                          perPixel +
                                      s];
                        }
                    }
                }
            }
        }
    }
    return testing::AssertionSuccess();
}

enum class Resampling
{
    nearest,
    average
};

/* The expected value of sample s of overview pixel (x, y) at factor f.
 * Nearest resampling takes the top-left source pixel of the f x f cell
 * that the overview pixel covers.  Average resampling takes the mean of
 * the cell's source pixels that lie within the image, truncated.  Both
 * hold whether or not the cell spans several source strips or tiles
 * (issue #1054). */
unsigned char expectedValue(uint32_t x, uint32_t y, uint32_t s, uint32_t f,
                            const Layout &l, Resampling r)
{
    if (r == Resampling::nearest)
    {
        return sourceValue(x * f, y * f, s);
    }
    unsigned sum = 0;
    unsigned count = 0;
    for (uint32_t sy = y * f; sy < (y + 1) * f && sy < l.height; sy++)
    {
        for (uint32_t sx = x * f; sx < (x + 1) * f && sx < l.width; sx++)
        {
            sum += sourceValue(sx, sy, s);
            count++;
        }
    }
    if (count == 0)
    {
        ADD_FAILURE() << "overview pixel (" << x << ", " << y
                      << ") covers no source pixel";
        return 0;
    }
    return static_cast<unsigned char>(sum / count);
}

/* Check that path holds the full-resolution image described by l,
 * unchanged, followed by one overview directory per factor, with the
 * pixels that resampling r gives (see expectedValue()). */
testing::AssertionResult hasOverviews(const std::string &path, const Layout &l,
                                      const std::vector<uint32_t> &factors,
                                      Resampling r = Resampling::nearest)
{
    const unsigned dirs = directoryCount(path);
    if (dirs != factors.size() + 1)
    {
        return testing::AssertionFailure()
               << path << " has " << dirs << " directories, expected "
               << factors.size() + 1;
    }
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "can not open " << path;
    }
    for (size_t i = 0; i <= factors.size(); i++)
    {
        const uint32_t f = i == 0 ? 1 : factors[i - 1];
        if (!TIFFSetDirectory(tif, static_cast<tdir_t>(i)))
        {
            TIFFClose(tif);
            return testing::AssertionFailure()
                   << "can not read directory " << i;
        }
        uint32_t subfiletype = 0;
        uint16_t planar = 0;
        TIFFGetFieldDefaulted(tif, TIFFTAG_SUBFILETYPE, &subfiletype);
        TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar);
        Samples got;
        testing::AssertionResult read = readSamples(tif, got);
        const bool tiled = TIFFIsTiled(tif) != 0;
        if (!read)
        {
            TIFFClose(tif);
            return read << " (directory " << i << ")";
        }
        const uint32_t ew = (l.width + f - 1) / f;
        const uint32_t eh = (l.height + f - 1) / f;
        const uint32_t et = i == 0 ? 0 : FILETYPE_REDUCEDIMAGE;
        if (got.width != ew || got.height != eh || got.spp != l.spp ||
            subfiletype != et || tiled != l.tiled ||
            (l.spp > 1 && planar != l.planar))
        {
            TIFFClose(tif);
            return testing::AssertionFailure()
                   << "directory " << i << " (factor " << f << ") is "
                   << got.width << "x" << got.height << " spp " << got.spp
                   << " planar " << planar << " tiled " << tiled
                   << " subfiletype " << subfiletype << ", expected " << ew
                   << "x" << eh << " spp " << l.spp << " planar " << l.planar
                   << " tiled " << l.tiled << " subfiletype " << et;
        }
        for (uint32_t s = 0; s < got.spp; s++)
        {
            for (uint32_t y = 0; y < got.height; y++)
            {
                for (uint32_t x = 0; x < got.width; x++)
                {
                    const unsigned char want = expectedValue(
                        x, y, s, f, l, i == 0 ? Resampling::nearest : r);
                    if (got.at(x, y, s) != want)
                    {
                        TIFFClose(tif);
                        return testing::AssertionFailure()
                               << "directory " << i << " (factor " << f
                               << ") sample " << s << " at (" << x << "," << y
                               << ") is " << int(got.at(x, y, s))
                               << ", expected " << int(want);
                    }
                }
            }
        }
    }
    TIFFClose(tif);
    return testing::AssertionSuccess();
}

std::vector<std::string> overviewArgs(const std::string &path,
                                      const std::vector<uint32_t> &factors)
{
    std::vector<std::string> args{path};
    for (uint32_t f : factors)
    {
        args.push_back(std::to_string(f));
    }
    return args;
}

/* Write an image with layout l, add overviews at the given factors with
 * resampling r, and check the result. */
void expectOverviews(const char *name, const Layout &l,
                     const std::vector<uint32_t> &factors,
                     Resampling r = Resampling::nearest)
{
    const std::string path = std::string("tool_addtiffo_") + name + ".tif";
    ASSERT_TRUE(writeInput(path, l));

    std::vector<std::string> args;
    if (r == Resampling::average)
    {
        args = {"-r", "average"};
    }
    const std::vector<std::string> rest = overviewArgs(path, factors);
    args.insert(args.end(), rest.begin(), rest.end());
    ToolResult result = runTool("addtiffo", args);
    EXPECT_EQ(result.exitCode, 0) << "addtiffo failed; stderr:\n"
                                  << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(hasOverviews(path, l, factors, r));

    (void)std::remove(path.c_str());
}

TEST(AddtiffoOverviews, StripGray)
{
    Layout l;
    expectOverviews("strip_gray", l, {2, 4, 8});
}

TEST(AddtiffoOverviews, StripGrayOddSize)
{
    /* Dimensions that are not multiples of the factors or the strip
     * height give partial overview pixels and a partial last strip.  With
     * 7-row strips, factor cells span two source strips; they used to be
     * sampled from the wrong rows, and the last overview rows were left
     * unwritten (issue #1054). */
    Layout l;
    l.width = 67;
    l.height = 45;
    l.rowsPerStrip = 7;
    expectOverviews("strip_gray_odd", l, {2, 4, 8});
}

/* Issue #1054: the reproducer, 67x45 with 7-row strips, checked against
 * exact pixel values.  Before the fix, factor 2 row 3 held source row 7
 * rather than 6, and factor 4 row 11 held a value of source row 39. */
TEST(AddtiffoOverviews, StripCellsSpanStripsExactPixels)
{
    Layout l;
    l.width = 67;
    l.height = 45;
    l.rowsPerStrip = 7;
    const std::string path = "tool_addtiffo_span_exact.tif";
    ASSERT_TRUE(writeInput(path, l));
    ToolResult result = runTool("addtiffo", {path, "2", "4", "8"});
    ASSERT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;

    TIFF *tif = TIFFOpen(path.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    Samples got;
    ASSERT_TRUE(TIFFSetDirectory(tif, 1));
    ASSERT_TRUE(readSamples(tif, got));
    EXPECT_EQ(got.at(0, 3, 0), sourceValue(0, 6, 0));
    EXPECT_EQ(got.at(5, 22, 0), sourceValue(10, 44, 0));
    ASSERT_TRUE(TIFFSetDirectory(tif, 2));
    ASSERT_TRUE(readSamples(tif, got));
    EXPECT_EQ(got.height, 12u);
    EXPECT_EQ(got.at(0, 11, 0), sourceValue(0, 44, 0));
    EXPECT_EQ(got.at(16, 11, 0), sourceValue(64, 44, 0));
    ASSERT_TRUE(TIFFSetDirectory(tif, 3));
    ASSERT_TRUE(readSamples(tif, got));
    EXPECT_EQ(got.at(8, 5, 0), sourceValue(64, 40, 0));
    TIFFClose(tif);
    (void)std::remove(path.c_str());
}

TEST(AddtiffoOverviews, StripCellsSpanStripsAverage)
{
    Layout l;
    l.width = 67;
    l.height = 45;
    l.rowsPerStrip = 7;
    expectOverviews("strip_span_avg", l, {2, 4, 8}, Resampling::average);
}

TEST(AddtiffoOverviews, StripCellsSpanStripsRgbSeparate)
{
    Layout l;
    l.width = 67;
    l.height = 45;
    l.rowsPerStrip = 7;
    l.spp = 3;
    l.planar = PLANARCONFIG_SEPARATE;
    expectOverviews("strip_span_rgb_sep", l, {3, 5});
    expectOverviews("strip_span_rgb_sep_avg", l, {3, 5}, Resampling::average);
}

TEST(AddtiffoOverviews, StripFactorLargerThanStrip)
{
    /* Cells taller than a strip, and a factor larger than the image. */
    Layout l;
    l.width = 37;
    l.height = 29;
    l.rowsPerStrip = 3;
    expectOverviews("strip_tall_cells", l, {5, 16, 64});
    expectOverviews("strip_tall_cells_avg", l, {5, 16, 64},
                    Resampling::average);
}

TEST(AddtiffoOverviews, StripSingleStrip)
{
    Layout l;
    l.rowsPerStrip = l.height;
    expectOverviews("strip_single", l, {2, 4, 8});
}

TEST(AddtiffoOverviews, TiledGray)
{
    Layout l;
    l.tiled = true;
    expectOverviews("tiled_gray", l, {2, 4, 8});
}

TEST(AddtiffoOverviews, TiledGrayOddSize)
{
    Layout l;
    l.tiled = true;
    l.width = 75;
    l.height = 53;
    expectOverviews("tiled_gray_odd", l, {2, 4, 8});
}

/* Issue #1054: with factors that do not divide the 16x16 tile size, cells
 * span tiles horizontally and vertically. */
TEST(AddtiffoOverviews, TiledCellsSpanTiles)
{
    Layout l;
    l.tiled = true;
    l.width = 75;
    l.height = 53;
    expectOverviews("tiled_span", l, {3, 5, 6, 24});
    expectOverviews("tiled_span_avg", l, {3, 5, 6, 24}, Resampling::average);
}

TEST(AddtiffoOverviews, TiledCellsSpanTilesRgb)
{
    Layout l;
    l.tiled = true;
    l.width = 75;
    l.height = 53;
    l.spp = 3;
    expectOverviews("tiled_span_rgb", l, {3, 5});
    expectOverviews("tiled_span_rgb_avg", l, {3, 5}, Resampling::average);
    l.planar = PLANARCONFIG_SEPARATE;
    expectOverviews("tiled_span_rgb_sep", l, {3, 5});
}

TEST(AddtiffoOverviews, StripRgbContig)
{
    Layout l;
    l.spp = 3;
    expectOverviews("strip_rgb", l, {2, 4, 8});
}

TEST(AddtiffoOverviews, StripRgbSeparate)
{
    Layout l;
    l.spp = 3;
    l.planar = PLANARCONFIG_SEPARATE;
    expectOverviews("strip_rgb_sep", l, {2, 4, 8});
}

TEST(AddtiffoOverviews, TiledRgbContig)
{
    Layout l;
    l.spp = 3;
    l.tiled = true;
    expectOverviews("tiled_rgb", l, {2, 4, 8});
}

TEST(AddtiffoOverviews, TiledRgbSeparate)
{
    Layout l;
    l.spp = 3;
    l.planar = PLANARCONFIG_SEPARATE;
    l.tiled = true;
    expectOverviews("tiled_rgb_sep", l, {2, 4, 8});
}

/* Issue #1043: PHOTOMETRIC_ITULAB uses unsubsampled strile sizing in
 * libtiff, so addtiffo must not treat it as YCbCr-subsampled even when
 * YCbCrSubsampling is present or omitted. */
TEST(AddtiffoOverviews, StripItulabWithSubsampling)
{
    Layout l;
    l.spp = 3;
    l.photometric = PHOTOMETRIC_ITULAB;
    l.setSubsampling = true;
    l.hSub = 16;
    l.vSub = 16;
    expectOverviews("strip_itulab_sub", l, {2, 4});
    expectOverviews("strip_itulab_sub_avg", l, {2, 4}, Resampling::average);
}

TEST(AddtiffoOverviews, StripItulabWithoutSubsampling)
{
    Layout l;
    l.spp = 3;
    l.photometric = PHOTOMETRIC_ITULAB;
    expectOverviews("strip_itulab_def", l, {2, 4});
    expectOverviews("strip_itulab_def_avg", l, {2, 4}, Resampling::average);
}

TEST(AddtiffoOverviews, TiledItulabWithSubsampling)
{
    Layout l;
    l.spp = 3;
    l.tiled = true;
    l.photometric = PHOTOMETRIC_ITULAB;
    l.setSubsampling = true;
    l.hSub = 8;
    l.vSub = 8;
    expectOverviews("tiled_itulab_sub", l, {2, 4});
}

/* Issue #1043: when TIFFTAG_YCBCRSUBSAMPLING is omitted on a YCbCr
 * image, addtiffo must use TIFFGetFieldDefaulted() (2x2) rather than
 * reading uninitialized subsampling factors. */
TEST(AddtiffoOverviews, StripYCbCrDefaultSubsampling)
{
    const std::string path = "tool_addtiffo_ycbcr_def.tif";
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 32);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 32);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 32);
    const tmsize_t stripBytes = TIFFStripSize(tif);
    ASSERT_GT(stripBytes, 0);
    std::vector<unsigned char> strip(static_cast<size_t>(stripBytes), 0x42);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, strip.data(), stripBytes),
              stripBytes);
    TIFFClose(tif);

    ToolResult result = runTool("addtiffo", {path, "2"});
    EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_EQ(directoryCount(path), 2u);

    tif = TIFFOpen(path.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    ASSERT_TRUE(TIFFSetDirectory(tif, 1));
    uint16_t hSub = 0;
    uint16_t vSub = 0;
    TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING, &hSub, &vSub);
    EXPECT_EQ(hSub, 2u);
    EXPECT_EQ(vSub, 2u);
    /* The overview is a 16x16 block of the same packed 2,2 data. */
    uint32_t w = 0;
    uint32_t h = 0;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    EXPECT_EQ(w, 16u);
    EXPECT_EQ(h, 16u);
    const tmsize_t ovBytes = TIFFStripSize(tif);
    ASSERT_GT(ovBytes, 0);
    std::vector<unsigned char> ov(static_cast<size_t>(ovBytes), 0);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, ov.data(), ovBytes), ovBytes);
    EXPECT_EQ(std::count(ov.begin(), ov.end(), 0x42),
              static_cast<std::ptrdiff_t>(ovBytes));
    TIFFClose(tif);

    (void)std::remove(path.c_str());
}

/* Issue #1043: subsampling factors far larger than the image, on an image
 * that libtiff stores unsubsampled, must still give correct overviews. */
TEST(AddtiffoOverviews, StripItulabLargeSubsampling)
{
    Layout l;
    l.width = 8;
    l.height = 8;
    l.rowsPerStrip = 8;
    l.spp = 3;
    l.photometric = PHOTOMETRIC_ITULAB;
    l.setSubsampling = true;
    l.hSub = 256;
    l.vSub = 256;
    expectOverviews("itulab_sub256", l, {2});
    expectOverviews("itulab_sub256_avg", l, {2, 4}, Resampling::average);
}

TEST(AddtiffoOverviews, StripItulabSubsampled)
{
    Layout l;
    l.spp = 3;
    l.photometric = PHOTOMETRIC_ITULAB;
    l.setSubsampling = true;
    l.hSub = 2;
    l.vSub = 2;
    expectOverviews("itulab_sub2", l, {2, 4, 8});
    expectOverviews("itulab_sub2_avg", l, {2, 4, 8}, Resampling::average);
}

/* The YCbCrSubSampling of overview directory 1 of path: true with the
 * factors if the tag is set, false if it is absent. */
bool overviewSubsampling(const std::string &path, uint16_t &h, uint16_t &v)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        ADD_FAILURE() << "can not open " << path;
        return false;
    }
    bool set = false;
    if (!TIFFSetDirectory(tif, 1))
    {
        ADD_FAILURE() << "can not read directory 1 of " << path;
    }
    else
    {
        set = TIFFGetField(tif, TIFFTAG_YCBCRSUBSAMPLING, &h, &v) == 1;
    }
    TIFFClose(tif);
    return set;
}

/* An ITU L*a*b* image's valid explicit YCbCrSubSampling is copied to its
 * overviews, so that a TIFF-FX JPEG overview is encoded subsampled; an
 * invalid or absent YCbCrSubSampling is not. */
TEST(AddtiffoOverviews, ItulabOverviewKeepsSubsampling)
{
    struct Case
    {
        const char *name;
        bool set;
        uint16_t h;
        uint16_t v;
        bool copied;
    };
    const Case cases[] = {
        {"itulab_keep_2_2", true, 2, 2, true},
        {"itulab_keep_4_1", true, 4, 1, true},
        {"itulab_keep_256", true, 256, 256, false},
        {"itulab_keep_3_3", true, 3, 3, false},
        {"itulab_keep_none", false, 1, 1, false},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.name);
        const std::string path =
            std::string("tool_addtiffo_") + c.name + ".tif";
        Layout l;
        l.spp = 3;
        l.photometric = PHOTOMETRIC_ITULAB;
        l.setSubsampling = c.set;
        l.hSub = c.h;
        l.vSub = c.v;
        ASSERT_TRUE(writeInput(path, l));
        ToolResult result = runTool("addtiffo", {path, "2"});
        EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
        EXPECT_FALSE(result.signalled);
        EXPECT_TRUE(hasOverviews(path, l, {2}));
        uint16_t h = 0;
        uint16_t v = 0;
        EXPECT_EQ(overviewSubsampling(path, h, v), c.copied);
        if (c.copied)
        {
            EXPECT_EQ(h, c.h);
            EXPECT_EQ(v, c.v);
        }
        (void)std::remove(path.c_str());
    }
}

/* Write a size x size three-sample 8-bit JPEG image of photometric photo in
 * tiles of tileSize (one tile if 0), with YCbCrSubSampling h,v if h is not
 * zero.  The image is made of 16x16 cells of one colour each, so that the
 * overviews' chroma is not blurred across cells by subsampling.  YCbCr is
 * written from RGB. */
bool writeJpegTiled(const std::string &path, uint16_t photo, uint16_t h,
                    uint16_t v, uint32_t size = 32, uint32_t tileSize = 0)
{
    if (tileSize == 0)
    {
        tileSize = size;
    }
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, size);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, size);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photo);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    if (photo == PHOTOMETRIC_YCBCR)
    {
        TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    if (h != 0)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, h, v);
    }
    TIFFSetField(tif, TIFFTAG_TILEWIDTH, tileSize);
    TIFFSetField(tif, TIFFTAG_TILELENGTH, tileSize);
    std::vector<unsigned char> tile(static_cast<size_t>(tileSize) * tileSize *
                                    3);
    bool ok = true;
    for (uint32_t ty = 0; ok && ty < size; ty += tileSize)
    {
        for (uint32_t tx = 0; ok && tx < size; tx += tileSize)
        {
            for (uint32_t y = 0; y < tileSize; y++)
            {
                for (uint32_t x = 0; x < tileSize; x++)
                {
                    unsigned char *p =
                        &tile[(static_cast<size_t>(y) * tileSize + x) * 3];
                    const uint32_t cell =
                        ((ty + y) / 16) * (size / 16) + (tx + x) / 16;
                    p[0] = static_cast<unsigned char>(80 + (cell % 4) * 30);
                    p[1] = static_cast<unsigned char>(150 - (cell % 4) * 20);
                    p[2] = static_cast<unsigned char>(110 + (cell % 2) * 40);
                }
            }
            ok = TIFFWriteTile(tif, tile.data(), tx, ty, 0, 0) >= 0;
        }
    }
    TIFFClose(tif);
    return ok;
}

/* Decode directory dir of tif, a tiled three-sample 8-bit image, into
 * packed pixels; YCbCr JPEG is decoded as RGB. */
testing::AssertionResult readJpegTiles(TIFF *tif, tdir_t dir,
                                       std::vector<unsigned char> &out,
                                       uint32_t &width, uint32_t &height)
{
    if (!TIFFSetDirectory(tif, dir))
    {
        return testing::AssertionFailure() << "can not read directory " << dir;
    }
    uint16_t photo = 0;
    uint32_t tw = 0;
    uint32_t tl = 0;
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photo);
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &height);
    if (!TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tw) ||
        !TIFFGetField(tif, TIFFTAG_TILELENGTH, &tl) || tw == 0 || tl == 0)
    {
        return testing::AssertionFailure()
               << "directory " << dir << " is not tiled";
    }
    if (photo == PHOTOMETRIC_YCBCR)
    {
        TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    const tmsize_t tileBytes = TIFFTileSize(tif);
    if (tileBytes != static_cast<tmsize_t>(tw) * tl * 3)
    {
        return testing::AssertionFailure()
               << "directory " << dir << " tile size " << tileBytes;
    }
    std::vector<unsigned char> tile(static_cast<size_t>(tileBytes));
    out.assign(static_cast<size_t>(width) * height * 3, 0);
    for (uint32_t ty = 0; ty < height; ty += tl)
    {
        for (uint32_t tx = 0; tx < width; tx += tw)
        {
            if (TIFFReadTile(tif, tile.data(), tx, ty, 0, 0) != tileBytes)
            {
                return testing::AssertionFailure()
                       << "can not read tile (" << tx << "," << ty
                       << ") of directory " << dir;
            }
            for (uint32_t y = ty; y < ty + tl && y < height; y++)
            {
                for (uint32_t x = tx; x < tx + tw && x < width; x++)
                {
                    for (uint32_t s = 0; s < 3; s++)
                    {
                        out[(static_cast<size_t>(y) * width + x) * 3 + s] =
                            tile[(static_cast<size_t>(y - ty) * tw + (x - tx)) *
                                     3 +
                                 s];
                    }
                }
            }
        }
    }
    return testing::AssertionSuccess();
}

/* The first component's sampling factors byte ((h << 4) | v) in the
 * start-of-frame marker of raw tile 0 of the current directory, or -1. */
int firstTileLumaSampling(TIFF *tif)
{
    uint64_t *counts = nullptr;
    if (!TIFFGetField(tif, TIFFTAG_TILEBYTECOUNTS, &counts) ||
        counts == nullptr || counts[0] == 0 || counts[0] > 1000000)
    {
        return -1;
    }
    std::vector<unsigned char> raw(static_cast<size_t>(counts[0]));
    const tmsize_t got =
        TIFFReadRawTile(tif, 0, raw.data(), static_cast<tmsize_t>(raw.size()));
    for (tmsize_t i = 0; i + 11 < got; i++)
    {
        if (raw[static_cast<size_t>(i)] == 0xff &&
            (raw[static_cast<size_t>(i) + 1] == 0xc0 ||
             raw[static_cast<size_t>(i) + 1] == 0xc1))
        {
            return raw[static_cast<size_t>(i) + 11];
        }
    }
    return -1;
}

/* Add overviews at factors 2 and 4 to a 32x32 JPEG image (see
 * writeJpegTiled()) and check them.  A JPEG overview's tiles must be
 * multiples of 8 times its sampling factors (32 for a factor of 4), not
 * only of 16, or the JPEG encoder refuses them.
 *
 * Every overview level here fits in one row of tiles: addtiffo fails on
 * JPEG images with more than one row of overview blocks (a stale directory
 * offset in tif_ovrcache.c after TIFFFlush() moves the grown JPEG
 * directory), which is a separate, pre-existing bug.
 *
 * Each decoded overview pixel is compared with the decoded source pixel it
 * was sampled from, and the mean difference of each sample must be at most
 * maxMean.  The bound is loose for subsampled images: an overview smaller
 * than its tile is encoded with the rest of the tile blank, and chroma
 * blocks that span the blank area ring. */
void expectJpegOverviews(uint16_t photo, uint16_t h, uint16_t v, int maxMean,
                         uint32_t size = 32, uint32_t tileSize = 0)
{
    const std::string path = "tool_addtiffo_jpeg_" + std::to_string(photo) +
                             "_" + std::to_string(h) + "_" + std::to_string(v) +
                             "_" + std::to_string(size) + ".tif";
    ASSERT_TRUE(writeJpegTiled(path, photo, h, v, size, tileSize));

    ToolResult result = runTool("addtiffo", {path, "2", "4"});
    EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);
    ASSERT_EQ(directoryCount(path), 3u);

    /* The tile sizes the overviews need: RGB is not subsampled. */
    const uint16_t wantH = h != 0 ? h : 1;
    const uint16_t wantV = v != 0 ? v : 1;
    const uint32_t wantTW = std::max<uint32_t>(16, 8U * wantH);
    const uint32_t wantTL = std::max<uint32_t>(16, 8U * wantV);

    TIFF *tif = TIFFOpen(path.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    std::vector<unsigned char> src;
    uint32_t sw = 0;
    uint32_t sh = 0;
    ASSERT_TRUE(readJpegTiles(tif, 0, src, sw, sh));
    const uint32_t factors[] = {2, 4};
    for (tdir_t d = 1; d <= 2; d++)
    {
        const uint32_t f = factors[d - 1];
        SCOPED_TRACE("factor " + std::to_string(f));
        ASSERT_TRUE(TIFFSetDirectory(tif, d));
        uint32_t subfile = 0;
        EXPECT_TRUE(TIFFGetField(tif, TIFFTAG_SUBFILETYPE, &subfile));
        EXPECT_EQ(subfile, static_cast<uint32_t>(FILETYPE_REDUCEDIMAGE));
        uint32_t tw = 0;
        uint32_t tl = 0;
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tw);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tl);
        EXPECT_EQ(tw, wantTW);
        EXPECT_EQ(tl, wantTL);
        uint16_t oh = 0;
        uint16_t ov = 0;
        if (h != 0)
        {
            EXPECT_TRUE(TIFFGetField(tif, TIFFTAG_YCBCRSUBSAMPLING, &oh, &ov) ==
                        1);
            EXPECT_EQ(oh, h);
            EXPECT_EQ(ov, v);
        }
        /* The overview's JPEG stream really is subsampled so. */
        EXPECT_EQ(firstTileLumaSampling(tif), (wantH << 4) | wantV);

        std::vector<unsigned char> got;
        uint32_t ow = 0;
        uint32_t oht = 0;
        ASSERT_TRUE(readJpegTiles(tif, d, got, ow, oht));
        ASSERT_EQ(ow, sw / f);
        ASSERT_EQ(oht, sh / f);
        int worst[3] = {0, 0, 0};
        long total[3] = {0, 0, 0};
        for (uint32_t y = 0; y < oht; y++)
        {
            for (uint32_t x = 0; x < ow; x++)
            {
                for (uint32_t s = 0; s < 3; s++)
                {
                    const int a = src[(static_cast<size_t>(y) * f * sw +
                                       static_cast<size_t>(x) * f) *
                                          3 +
                                      s];
                    const int b =
                        got[(static_cast<size_t>(y) * ow + x) * 3 + s];
                    worst[s] = std::max(worst[s], std::abs(a - b));
                    total[s] += std::abs(a - b);
                }
            }
        }
        for (uint32_t s = 0; s < 3; s++)
        {
            EXPECT_LE(total[s], static_cast<long>(maxMean) * ow * oht)
                << "sample " << s << ": mean error "
                << static_cast<double>(total[s]) / (ow * oht) << ", worst "
                << worst[s];
        }
    }
    TIFFClose(tif);
    (void)std::remove(path.c_str());
}

/* Whether this build writes 8-bit JPEG (not only 12-bit or lossless). */
bool canWriteJpeg8()
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        return false;
    }
    const std::string path = "tool_addtiffo_jpeg_probe.tif";
    const bool ok = writeJpegTiled(path, PHOTOMETRIC_RGB, 0, 0);
    (void)std::remove(path.c_str());
    return ok;
}

TEST(AddtiffoOverviews, TiledJpegItulabSubsampledOverviews)
{
    if (!canWriteJpeg8())
    {
        GTEST_SKIP() << "8-bit JPEG support is not configured";
    }
    const std::pair<uint16_t, uint16_t> cases[] = {
        {4, 2}, {2, 4}, {4, 1}, {1, 4}, {2, 2}};
    for (const auto &c : cases)
    {
        SCOPED_TRACE("ITULAB " + std::to_string(c.first) + "," +
                     std::to_string(c.second));
        expectJpegOverviews(PHOTOMETRIC_ITULAB, c.first, c.second, 16);
    }
}

/* The same alignment lets tiled YCbCr JPEG images with a subsampling
 * factor of 4 have overviews, which they could not before. */
TEST(AddtiffoOverviews, TiledJpegYCbCrSubsampledOverviews)
{
    if (!canWriteJpeg8())
    {
        GTEST_SKIP() << "8-bit JPEG support is not configured";
    }
    const std::pair<uint16_t, uint16_t> cases[] = {
        {4, 2}, {2, 4}, {4, 1}, {1, 4}, {2, 2}};
    for (const auto &c : cases)
    {
        SCOPED_TRACE("YCbCr " + std::to_string(c.first) + "," +
                     std::to_string(c.second));
        expectJpegOverviews(PHOTOMETRIC_YCBCR, c.first, c.second, 24);
    }
}

/* Unsubsampled JPEG overview tiles stay 16x16. */
TEST(AddtiffoOverviews, TiledJpegRgbOverviews)
{
    if (!canWriteJpeg8())
    {
        GTEST_SKIP() << "8-bit JPEG support is not configured";
    }
    expectJpegOverviews(PHOTOMETRIC_RGB, 0, 0, 4);
}

/* A 64x64 image in 16x16 tiles has a 32x32 overview of two rows of 16x16
 * tiles.  Each row written rewrites the overview directory, which grows for
 * JPEG and moves: the next row reopened the stale copy, addtiffo failed with
 * "IFD loop detected", and the file was left unreadable (#1200). */
TEST(AddtiffoOverviews, TiledJpegOverviewsWithSeveralTileRows)
{
    if (!canWriteJpeg8())
    {
        GTEST_SKIP() << "8-bit JPEG support is not configured";
    }
    {
        SCOPED_TRACE("RGB");
        expectJpegOverviews(PHOTOMETRIC_RGB, 0, 0, 4, 64, 16);
    }
    {
        SCOPED_TRACE("YCbCr 2,2");
        expectJpegOverviews(PHOTOMETRIC_YCBCR, 2, 2, 24, 64, 16);
    }
}

TEST(AddtiffoOverviews, DefaultFactors)
{
    /* With no factors given, addtiffo builds 2, 4, 8 and 16. */
    const std::string path = "tool_addtiffo_default.tif";
    Layout l;
    ASSERT_TRUE(writeInput(path, l));

    ToolResult result = runTool("addtiffo", {path});
    EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_TRUE(hasOverviews(path, l, {2, 4, 8, 16}));

    (void)std::remove(path.c_str());
}

/* Issue #1054: -subifd is accepted, but overviews are still appended to
 * the main IFD chain, and addtiffo says so. */
TEST(AddtiffoOverviews, SubifdIsIgnoredWithWarning)
{
    const std::string path = "tool_addtiffo_subifd.tif";
    Layout l;
    ASSERT_TRUE(writeInput(path, l));

    ToolResult result = runTool("addtiffo", {"-subifd", path, "2", "4"});
    EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_NE(result.errors.find("-subifd is not supported"), std::string::npos)
        << "stderr:\n"
        << result.errors;
    EXPECT_TRUE(hasOverviews(path, l, {2, 4}));

    (void)std::remove(path.c_str());
}

TEST(AddtiffoOverviews, AverageResampling)
{
    /* Averaging over cells of identical pixels must reproduce them: use
     * an image of uniform 8x8 cells, which every factor up to 8 tiles
     * exactly, and compare against the nearest-resampled values. */
    const std::string path = "tool_addtiffo_average.tif";
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    const uint32_t w = 64;
    const uint32_t h = 48;
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, w);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, h);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8);
    std::vector<unsigned char> row(w);
    for (uint32_t y = 0; y < h; y++)
    {
        for (uint32_t x = 0; x < w; x++)
        {
            row[x] = static_cast<unsigned char>((x / 8) * 20 + (y / 8) * 15);
        }
        ASSERT_GE(TIFFWriteScanline(tif, row.data(), y, 0), 0);
    }
    TIFFClose(tif);

    ToolResult result =
        runTool("addtiffo", {"-r", "average", path, "2", "4", "8"});
    EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_EQ(directoryCount(path), 4u);

    tif = TIFFOpen(path.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    const uint32_t factors[] = {2, 4, 8};
    for (tdir_t d = 1; d <= 3; d++)
    {
        const uint32_t f = factors[d - 1];
        ASSERT_TRUE(TIFFSetDirectory(tif, d));
        Samples got;
        ASSERT_TRUE(readSamples(tif, got));
        ASSERT_EQ(got.width, w / f);
        ASSERT_EQ(got.height, h / f);
        for (uint32_t y = 0; y < got.height; y++)
        {
            for (uint32_t x = 0; x < got.width; x++)
            {
                const unsigned want = (x * f / 8) * 20 + (y * f / 8) * 15;
                ASSERT_EQ(got.at(x, y, 0), want)
                    << "factor " << f << " at (" << x << "," << y << ")";
            }
        }
    }
    TIFFClose(tif);
    (void)std::remove(path.c_str());
}

TEST(AddtiffoErrors, NoArguments)
{
    ToolResult result = runTool("addtiffo", {});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_NE(result.output.find("Usage"), std::string::npos) << "stdout:\n"
                                                              << result.output;
}

TEST(AddtiffoErrors, MissingFile)
{
    ToolResult result =
        runTool("addtiffo", {"tool_addtiffo_does_not_exist.tif", "2"});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
}

TEST(AddtiffoErrors, NotATiffFile)
{
    const std::string path = "tool_addtiffo_not_tiff.tif";
    ASSERT_TRUE(tifftest::writeTextFile(path, "this is not a TIFF file\n"));
    ToolResult result = runTool("addtiffo", {path, "2"});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    (void)std::remove(path.c_str());
}

/* Invalid arguments must be refused before the file is modified. */
void expectRefused(const char *name, const std::vector<std::string> &before,
                   const std::vector<std::string> &after)
{
    const std::string path = std::string("tool_addtiffo_") + name + ".tif";
    Layout l;
    ASSERT_TRUE(writeInput(path, l));
    std::vector<std::string> args = before;
    args.push_back(path);
    args.insert(args.end(), after.begin(), after.end());

    ToolResult result = runTool("addtiffo", args);
    EXPECT_NE(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_EQ(directoryCount(path), 1u);

    (void)std::remove(path.c_str());
}

TEST(AddtiffoErrors, UnknownOption) { expectRefused("badopt", {"-x"}, {"2"}); }

/* Issue #1054: options with nothing after them read past the end of argv
 * (a crash, or an environment string used as the file name). */
void expectArgvRefused(const std::vector<std::string> &args)
{
    ToolResult result = runTool("addtiffo", args);
    EXPECT_NE(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_EQ(result.errors.find("TIFFOpen"), std::string::npos)
        << "stderr:\n"
        << result.errors;
}

TEST(AddtiffoErrors, SubifdWithoutFile) { expectArgvRefused({"-subifd"}); }

TEST(AddtiffoErrors, ResamplingWithoutMethod) { expectArgvRefused({"-r"}); }

TEST(AddtiffoErrors, ResamplingWithoutFile)
{
    expectArgvRefused({"-r", "nearest"});
}

TEST(AddtiffoErrors, SubifdAndResamplingWithoutFile)
{
    expectArgvRefused({"-subifd", "-r", "average"});
}

TEST(AddtiffoErrors, ZeroFactor) { expectRefused("zero", {}, {"2", "0"}); }

TEST(AddtiffoErrors, NegativeFactor) { expectRefused("negative", {}, {"-2"}); }

TEST(AddtiffoErrors, NonNumericFactor)
{
    expectRefused("nonnumeric", {}, {"two"});
}

TEST(AddtiffoErrors, FactorTooLarge)
{
    expectRefused("toolarge", {}, {"1025"});
}

TEST(AddtiffoErrors, UnsupportedBitsPerSample)
{
    /* Samples of less than 8 bits are refused by TIFFBuildOverviews(),
     * which must be reported as a failure. */
    const std::string path = "tool_addtiffo_bilevel.tif";
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 16);
    std::vector<unsigned char> row(2, 0x5a);
    for (uint32_t y = 0; y < 16; y++)
    {
        ASSERT_GE(TIFFWriteScanline(tif, row.data(), y, 0), 0);
    }
    TIFFClose(tif);

    ToolResult result = runTool("addtiffo", {path, "2"});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_NE(result.errors.find("not supported"), std::string::npos)
        << "stderr:\n"
        << result.errors;

    (void)std::remove(path.c_str());
}

/* Write the file that raw describes to path. */
bool writeRawTiff(const std::string &path, const RawTiff &raw)
{
    std::FILE *fp = std::fopen(path.c_str(), "wb");
    if (fp == nullptr)
    {
        return false;
    }
    const std::vector<uint8_t> &bytes = raw.bytes();
    const bool ok =
        std::fwrite(bytes.data(), 1, bytes.size(), fp) == bytes.size();
    return std::fclose(fp) == 0 && ok;
}

/* Read the whole of path into bytes. */
bool readBytes(const std::string &path, std::vector<uint8_t> &bytes)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(in),
                 std::istreambuf_iterator<char>());
    return !in.bad();
}

/* Write a 32x32 three-sample image with bps bits per sample as one 32x32
 * tile.  An ITU L*a*b* image is given 2,2 YCbCrSubSampling.  Returns
 * false if this build can not write it (12-bit JPEG needs libjpeg 12-bit
 * support). */
bool writeDeepInput(const std::string &path, uint16_t photo, uint16_t bps,
                    uint16_t compression)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 32);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 32);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photo);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, compression);
    if (photo == PHOTOMETRIC_ITULAB)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2);
    }
    TIFFSetField(tif, TIFFTAG_TILEWIDTH, 32);
    TIFFSetField(tif, TIFFTAG_TILELENGTH, 32);
    const tmsize_t size = TIFFTileSize(tif);
    bool ok = size > 0;
    if (ok)
    {
        std::vector<unsigned char> tile(static_cast<size_t>(size));
        for (size_t i = 0; i < tile.size(); i++)
        {
            tile[i] = static_cast<unsigned char>(0x40 + (i % 64));
        }
        ok = TIFFWriteEncodedTile(tif, 0, tile.data(), size) == size;
    }
    TIFFClose(tif);
    if (!ok)
    {
        (void)std::remove(path.c_str());
    }
    return ok;
}

/* Samples that are not a whole number of bytes are refused before any
 * overview directory is written, so that the file is left unchanged. */
void expectDeepInputRefused(const char *name, uint16_t photo, uint16_t bps,
                            uint16_t compression)
{
    const std::string path = std::string("tool_addtiffo_") + name + ".tif";
    if (!writeDeepInput(path, photo, bps, compression))
    {
        GTEST_SKIP() << name << ": this build can not write the input";
    }
    std::vector<uint8_t> before;
    ASSERT_TRUE(readBytes(path, before));

    ToolResult result = runTool("addtiffo", {path, "2"});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_NE(result.errors.find("not supported"), std::string::npos)
        << "stderr:\n"
        << result.errors;
    std::vector<uint8_t> after;
    ASSERT_TRUE(readBytes(path, after));
    EXPECT_TRUE(after == before)
        << "the file was modified: " << before.size() << " bytes before, "
        << after.size() << " after";

    (void)std::remove(path.c_str());
}

TEST(AddtiffoErrors, Itulab12BitJpegLeftUnchanged)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is not configured";
    }
    expectDeepInputRefused("lab12_jpeg", PHOTOMETRIC_ITULAB, 12,
                           COMPRESSION_JPEG);
}

TEST(AddtiffoErrors, Itulab12BitLeftUnchanged)
{
    expectDeepInputRefused("lab12", PHOTOMETRIC_ITULAB, 12, COMPRESSION_NONE);
}

TEST(AddtiffoErrors, Rgb12BitLeftUnchanged)
{
    expectDeepInputRefused("rgb12", PHOTOMETRIC_RGB, 12, COMPRESSION_NONE);
}

/* The control for the cases above: the same images with 8-bit samples
 * do have overviews built. */
TEST(AddtiffoOverviews, DeepInputControl8Bit)
{
    struct Case
    {
        const char *name;
        uint16_t photo;
        uint16_t compression;
    };
    const Case cases[] = {
        {"lab8_jpeg", PHOTOMETRIC_ITULAB, COMPRESSION_JPEG},
        {"lab8", PHOTOMETRIC_ITULAB, COMPRESSION_NONE},
        {"rgb8", PHOTOMETRIC_RGB, COMPRESSION_NONE},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.name);
        if (!TIFFIsCODECConfigured(c.compression))
        {
            continue;
        }
        const std::string path =
            std::string("tool_addtiffo_") + c.name + ".tif";
        if (!writeDeepInput(path, c.photo, 8, c.compression))
        {
            /* A 12-bit-only JPEG build. */
            continue;
        }
        ToolResult result = runTool("addtiffo", {path, "2"});
        EXPECT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
        EXPECT_FALSE(result.signalled);
        EXPECT_EQ(directoryCount(path), 2u);
        (void)std::remove(path.c_str());
    }
}

/* Write a 32x32 8-bit grey image of four 8-row strips, or four 16x16
 * tiles, whose third block's offset points past the end of the file, so
 * that reading it fails part way through the image. */
bool writeTruncatedInput(const std::string &path, bool tiled)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t blockBytes = tiled ? 16 * 16 : 32 * 8;
    std::vector<unsigned char> block(blockBytes, 0x40);
    std::vector<uint32_t> offsets;
    offsets.reserve(4);
    for (int i = 0; i < 4; i++)
    {
        offsets.push_back(
            static_cast<uint32_t>(raw.addData(block.data(), block.size())));
    }
    offsets[2] = 0x7ff00000;
    std::vector<RawTiff::Entry> entries = {
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {32}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {32}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryShort(TIFFTAG_PLANARCONFIG, {PLANARCONFIG_CONTIG}),
    };
    if (tiled)
    {
        entries.push_back(raw.entryLong(TIFFTAG_TILEWIDTH, {16}));
        entries.push_back(raw.entryLong(TIFFTAG_TILELENGTH, {16}));
        entries.push_back(
            raw.entryLong(TIFFTAG_TILEOFFSETS,
                          {offsets[0], offsets[1], offsets[2], offsets[3]}));
        entries.push_back(
            raw.entryLong(TIFFTAG_TILEBYTECOUNTS,
                          {blockBytes, blockBytes, blockBytes, blockBytes}));
    }
    else
    {
        entries.push_back(raw.entryLong(TIFFTAG_ROWSPERSTRIP, {8}));
        entries.push_back(
            raw.entryLong(TIFFTAG_STRIPOFFSETS,
                          {offsets[0], offsets[1], offsets[2], offsets[3]}));
        entries.push_back(
            raw.entryLong(TIFFTAG_STRIPBYTECOUNTS,
                          {blockBytes, blockBytes, blockBytes, blockBytes}));
    }
    raw.addIfd(std::move(entries));
    return writeRawTiff(path, raw);
}

/* A block that fails to read must stop addtiffo with a non-zero exit
 * status, rather than building the overviews from stale buffer
 * contents. */
void expectReadFailure(const char *name, bool tiled)
{
    const std::string path = std::string("tool_addtiffo_") + name + ".tif";
    ASSERT_TRUE(writeTruncatedInput(path, tiled));

    ToolResult result = runTool("addtiffo", {path, "2", "4"});
    EXPECT_NE(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_NE(result.errors.find("Read error"), std::string::npos)
        << "stderr:\n"
        << result.errors;

    (void)std::remove(path.c_str());
}

TEST(AddtiffoErrors, StripReadFailure)
{
    expectReadFailure("bad_strip", false);
}

TEST(AddtiffoErrors, TileReadFailure) { expectReadFailure("bad_tile", true); }

/* Issue #1043: YCbCr subsampling factors other than 1, 2 and 4 are
 * refused without modifying the file.  libtiff itself refuses to open
 * such a file, so this guards the outcome rather than addtiffo's own
 * check of the factors.  The file is built directly, as libtiff will not
 * size the strips of a 3,3 image for writing. */
TEST(AddtiffoErrors, YCbCrInvalidSubsampling)
{
    const std::string path = "tool_addtiffo_ycbcr_3_3.tif";
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t stripBytes = 32 * 32 * 3;
    std::vector<unsigned char> strip(stripBytes, 0x80);
    const uint32_t offset =
        static_cast<uint32_t>(raw.addData(strip.data(), strip.size()));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {32}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {32}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8, 8, 8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_YCBCR}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {3}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {32}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {stripBytes}),
        raw.entryShort(TIFFTAG_PLANARCONFIG, {PLANARCONFIG_CONTIG}),
        raw.entryShort(TIFFTAG_YCBCRSUBSAMPLING, {3, 3}),
    });
    ASSERT_TRUE(writeRawTiff(path, raw));

    ToolResult result = runTool("addtiffo", {path, "2"});
    EXPECT_NE(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);
    std::vector<uint8_t> after;
    ASSERT_TRUE(readBytes(path, after));
    EXPECT_EQ(after, raw.bytes());

    (void)std::remove(path.c_str());
}

} /* namespace */
