/*
 * Shared fixtures for the in-process tests of the tiffcp modules
 * (test_tool_tiffcp_internals*.cpp), which link the tool_tiffcp library.
 * Everything here is header-only; the program is one, and the test files
 * include it once each.
 *
 * The tool keeps its options in file-scope variables.  Every test uses a
 * fixture derived from TiffcpState, which gives each of them its start-up
 * value before and after the test.  The variables and their start-up values
 * are listed once, in TIFFCP_STATE; TiffcpInternalsState (in
 * test_tool_tiffcp_internals.cpp) checks the list against the tool.
 *
 * One variable is not in the list: "orientation" in directory.c is static,
 * and tiffcp_tiffcp() assigns it before each use, so no test can depend on
 * what an earlier one left in it.
 */

#ifndef TIFFCP_INTERNALS_H
#define TIFFCP_INTERNALS_H

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffcp.h"
#include "tiffio.h"

/* X(name, start-up value) for every variable which tiffcp.h declares. */
#define TIFFCP_STATE(X)                                                        \
    X(tiffcp_maxMalloc, static_cast<tmsize_t>(256) * 1024 * 1024)              \
    X(tiffcp_outtiled, -1)                                                     \
    X(tiffcp_tilewidth, uint32_t{0})                                           \
    X(tiffcp_tilelength, uint32_t{0})                                          \
    X(tiffcp_config, uint16_t{0})                                              \
    X(tiffcp_compression, uint16_t{0})                                         \
    X(tiffcp_max_z_error, 0.0)                                                 \
    X(tiffcp_jpeg2000_psnr, 0.0)                                               \
    X(tiffcp_jpeg2000_ratio, 0.0)                                              \
    X(tiffcp_lerc_version, -1)                                                 \
    X(tiffcp_predictor, uint16_t{0})                                           \
    X(tiffcp_preset, 0)                                                        \
    X(tiffcp_fillorder, uint16_t{0})                                           \
    X(tiffcp_rowsperstrip, uint32_t{0})                                        \
    X(tiffcp_g3opts, uint32_t{0})                                              \
    X(tiffcp_ignore, 0)                                                        \
    X(tiffcp_defg3opts, UINT32_MAX)                                            \
    X(tiffcp_quality, 75)                                                      \
    X(tiffcp_jpeg_photometric, static_cast<int>(PHOTOMETRIC_YCBCR))            \
    X(tiffcp_defcompression, UINT16_MAX)                                       \
    X(tiffcp_defpredictor, UINT16_MAX)                                         \
    X(tiffcp_defpreset, -1)                                                    \
    X(tiffcp_subcodec, -1)                                                     \
    X(tiffcp_jxl_effort, -1)                                                   \
    X(tiffcp_jxl_distance, -1.0)                                               \
    X(tiffcp_jxl_alpha_distance, -1.0)                                         \
    X(tiffcp_comma, ',')                                                       \
    X(tiffcp_bias, static_cast<TIFF *>(nullptr))                               \
    X(tiffcp_pageNum, 0)                                                       \
    X(tiffcp_pageInSeq, 0)

namespace tcptest
{

using tifftest::GlobalDiagnostics;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

inline void resetState()
{
#define TIFFCP_RESET(name, value) name = value;
    TIFFCP_STATE(TIFFCP_RESET)
#undef TIFFCP_RESET
}

inline bool contains(const std::string &text, const std::string &phrase)
{
    return text.find(phrase) != std::string::npos;
}

inline bool anyContains(const std::vector<std::string> &messages,
                        const std::string &phrase)
{
    for (const std::string &message : messages)
    {
        if (contains(message, phrase))
        {
            return true;
        }
    }
    return false;
}

/* The tool's start-up state, with the library's diagnostics captured. */
class TiffcpState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override
    {
        if (tiffcp_bias != nullptr)
        {
            TIFFClose(tiffcp_bias);
        }
        resetState();
    }

    static std::vector<std::string> &errors()
    {
        return GlobalDiagnostics::errors();
    }
    static std::vector<std::string> &warnings()
    {
        return GlobalDiagnostics::warnings();
    }

    GlobalDiagnostics diag_;
};

/* -------------------------------------------------------------------- */
/* Images                                                                */

/* The samples of an image, row by row and pixel by pixel, whatever the
 * layout of the file which holds them. */
struct Pixels
{
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t bps = 8;
    uint16_t spp = 1;
    std::vector<uint32_t> samples;

    uint32_t &at(uint32_t x, uint32_t y, uint16_t s)
    {
        return samples[(static_cast<size_t>(y) * width + x) * spp + s];
    }
    uint32_t at(uint32_t x, uint32_t y, uint16_t s) const
    {
        return samples[(static_cast<size_t>(y) * width + x) * spp + s];
    }
    bool operator==(const Pixels &other) const
    {
        return width == other.width && length == other.length &&
               bps == other.bps && spp == other.spp && samples == other.samples;
    }
};

inline uint32_t sampleMask(uint16_t bps)
{
    return bps >= 32 ? UINT32_MAX : (uint32_t{1} << bps) - 1;
}

/* An image in which neighbouring rows, columns and planes all differ. */
inline Pixels makePixels(uint32_t width, uint32_t length, uint16_t bps,
                         uint16_t spp, unsigned seed = 0)
{
    Pixels p;
    p.width = width;
    p.length = length;
    p.bps = bps;
    p.spp = spp;
    p.samples.assign(static_cast<size_t>(width) * length * spp, 0);
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            for (uint16_t s = 0; s < spp; s++)
            {
                uint32_t v = x * 7 + y * 31 + s * 97 + seed * 13 + 1;
                if (bps > 8)
                {
                    v = v * 257 + x;
                }
                if (bps > 16)
                {
                    v = v * 65537 + y;
                }
                p.at(x, y, s) = v & sampleMask(bps);
            }
        }
    }
    return p;
}

/* Store sample @p index of a row buffer: whole bytes in the host's order,
 * smaller depths packed from the high bit. */
inline void putSample(uint8_t *row, size_t index, uint16_t bps, uint32_t v)
{
    if (bps == 8)
    {
        row[index] = static_cast<uint8_t>(v);
    }
    else if (bps == 16)
    {
        const uint16_t v16 = static_cast<uint16_t>(v);
        std::memcpy(row + index * 2, &v16, 2);
    }
    else if (bps == 32)
    {
        std::memcpy(row + index * 4, &v, 4);
    }
    else
    {
        const size_t bit = index * bps;
        for (unsigned b = 0; b < bps; b++)
        {
            const size_t at = bit + b;
            const uint8_t mask = static_cast<uint8_t>(0x80u >> (at % 8));
            if ((v >> (bps - 1 - b)) & 1u)
            {
                row[at / 8] = static_cast<uint8_t>(row[at / 8] | mask);
            }
        }
    }
}

inline uint32_t getSample(const uint8_t *row, size_t index, uint16_t bps)
{
    if (bps == 8)
    {
        return row[index];
    }
    if (bps == 16)
    {
        uint16_t v16 = 0;
        std::memcpy(&v16, row + index * 2, 2);
        return v16;
    }
    if (bps == 32)
    {
        uint32_t v32 = 0;
        std::memcpy(&v32, row + index * 4, 4);
        return v32;
    }
    uint32_t v = 0;
    const size_t bit = index * bps;
    for (unsigned b = 0; b < bps; b++)
    {
        const size_t at = bit + b;
        v = (v << 1) | ((row[at / 8] >> (7 - at % 8)) & 1u);
    }
    return v;
}

/* How a file holds an image.  A tile width of zero makes strips. */
struct Layout
{
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint32_t rowsPerStrip = 5;
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    uint16_t compression = COMPRESSION_NONE;

    bool tiled() const { return tileWidth != 0; }
};

inline Layout strips(uint16_t planar = PLANARCONFIG_CONTIG, uint32_t rows = 5)
{
    Layout layout;
    layout.planar = planar;
    layout.rowsPerStrip = rows;
    return layout;
}

inline Layout tiles(uint16_t planar = PLANARCONFIG_CONTIG, uint32_t width = 16,
                    uint32_t length = 16)
{
    Layout layout;
    layout.planar = planar;
    layout.tileWidth = width;
    layout.tileLength = length;
    return layout;
}

inline void setTags(TIFF *tif, const Pixels &p, const Layout &layout)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, p.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, p.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, p.bps), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, p.spp), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                     p.spp >= 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK),
        1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, layout.compression), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, layout.planar), 1);
    if (layout.tiled())
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, layout.tileWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, layout.tileLength), 1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, layout.rowsPerStrip),
                  1);
    }
}

/* Write the data of @p p to a handle whose tags are set. */
inline void writeData(TIFF *tif, const Pixels &p, const Layout &layout)
{
    const bool separate = layout.planar == PLANARCONFIG_SEPARATE;
    const uint16_t planes = separate ? p.spp : uint16_t{1};
    const uint16_t perPixel = separate ? uint16_t{1} : p.spp;
    for (uint16_t plane = 0; plane < planes; plane++)
    {
        if (!layout.tiled())
        {
            std::vector<uint8_t> row(
                static_cast<size_t>(TIFFScanlineSize(tif)));
            for (uint32_t y = 0; y < p.length; y++)
            {
                std::fill(row.begin(), row.end(), uint8_t{0});
                for (uint32_t x = 0; x < p.width; x++)
                {
                    for (uint16_t s = 0; s < perPixel; s++)
                    {
                        putSample(row.data(),
                                  static_cast<size_t>(x) * perPixel + s, p.bps,
                                  p.at(x, y, static_cast<uint16_t>(plane + s)));
                    }
                }
                ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, plane), 1);
            }
            continue;
        }
        const tmsize_t size = TIFFTileSize(tif);
        const size_t rowSize = static_cast<size_t>(TIFFTileRowSize(tif));
        std::vector<uint8_t> tile(static_cast<size_t>(size));
        for (uint32_t ty = 0; ty < p.length; ty += layout.tileLength)
        {
            for (uint32_t tx = 0; tx < p.width; tx += layout.tileWidth)
            {
                std::fill(tile.begin(), tile.end(), uint8_t{0});
                for (uint32_t y = ty;
                     y < p.length && y < ty + layout.tileLength; y++)
                {
                    for (uint32_t x = tx;
                         x < p.width && x < tx + layout.tileWidth; x++)
                    {
                        for (uint16_t s = 0; s < perPixel; s++)
                        {
                            putSample(
                                tile.data() + (y - ty) * rowSize,
                                static_cast<size_t>(x - tx) * perPixel + s,
                                p.bps,
                                p.at(x, y, static_cast<uint16_t>(plane + s)));
                        }
                    }
                }
                ASSERT_EQ(TIFFWriteEncodedTile(
                              tif, TIFFComputeTile(tif, tx, ty, 0, plane),
                              tile.data(), size),
                          size);
            }
        }
    }
}

/* Write one directory holding @p p, after @p tags has set further tags. */
template <typename Tags>
void writeDirectory(TIFF *tif, const Pixels &p, const Layout &layout,
                    const Tags &tags)
{
    setTags(tif, p, layout);
    tags(tif);
    writeData(tif, p, layout);
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
}

inline void noTags(TIFF *) {}

template <typename Tags>
void makeFile(MemoryTiff &file, const Pixels &p, const Layout &layout,
              const Tags &tags)
{
    TIFF *tif = file.open("w");
    ASSERT_NE(tif, nullptr);
    writeDirectory(tif, p, layout, tags);
    TIFFClose(tif);
}

inline void makeFile(MemoryTiff &file, const Pixels &p, const Layout &layout)
{
    makeFile(file, p, layout, noTags);
}

/* Decode the current directory of @p tif. */
inline void readPixels(TIFF *tif, Pixels &p)
{
    uint16_t planar = 0;
    uint16_t compression = 0;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &p.width), 1);
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &p.length), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &p.bps), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &p.spp), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_COMPRESSION, &compression), 1);
    p.samples.assign(static_cast<size_t>(p.width) * p.length * p.spp, 0);
    const bool separate = planar == PLANARCONFIG_SEPARATE;
    const uint16_t planes = separate ? p.spp : uint16_t{1};
    const uint16_t perPixel = separate ? uint16_t{1} : p.spp;
    for (uint16_t plane = 0; plane < planes; plane++)
    {
        if (!TIFFIsTiled(tif))
        {
            std::vector<uint8_t> row(
                static_cast<size_t>(TIFFScanlineSize(tif)));
            for (uint32_t y = 0; y < p.length; y++)
            {
                ASSERT_EQ(TIFFReadScanline(tif, row.data(), y, plane), 1);
                for (uint32_t x = 0; x < p.width; x++)
                {
                    for (uint16_t s = 0; s < perPixel; s++)
                    {
                        p.at(x, y, static_cast<uint16_t>(plane + s)) =
                            getSample(row.data(),
                                      static_cast<size_t>(x) * perPixel + s,
                                      p.bps);
                    }
                }
            }
            continue;
        }
        uint32_t tw = 0;
        uint32_t tl = 0;
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tw), 1);
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_TILELENGTH, &tl), 1);
        const size_t rowSize = static_cast<size_t>(TIFFTileRowSize(tif));
        std::vector<uint8_t> tile(static_cast<size_t>(TIFFTileSize(tif)));
        for (uint32_t ty = 0; ty < p.length; ty += tl)
        {
            for (uint32_t tx = 0; tx < p.width; tx += tw)
            {
                ASSERT_GE(TIFFReadTile(tif, tile.data(), tx, ty, 0, plane), 0);
                for (uint32_t y = ty; y < p.length && y < ty + tl; y++)
                {
                    for (uint32_t x = tx; x < p.width && x < tx + tw; x++)
                    {
                        for (uint16_t s = 0; s < perPixel; s++)
                        {
                            p.at(x, y, static_cast<uint16_t>(plane + s)) =
                                getSample(
                                    tile.data() + (y - ty) * rowSize,
                                    static_cast<size_t>(x - tx) * perPixel + s,
                                    p.bps);
                        }
                    }
                }
            }
        }
    }
}

/* Decode the first directory of @p file. */
inline void readFile(MemoryTiff &file, Pixels &p)
{
    TIFF *tif = file.open("r");
    ASSERT_NE(tif, nullptr);
    readPixels(tif, p);
    TIFFClose(tif);
}

/* -------------------------------------------------------------------- */
/* EXIF                                                                  */

/* A file of one image with an EXIF directory, filled by @p exif. */
template <typename Exif> void makeExifFile(MemoryTiff &file, const Exif &exif)
{
    TIFF *tif = file.open("w");
    ASSERT_NE(tif, nullptr);
    writeDirectory(
        tif, makePixels(8, 6, 8, 1), strips(), [](TIFF *t)
        { ASSERT_EQ(TIFFSetField(t, TIFFTAG_EXIFIFD, uint64_t{0}), 1); });
    ASSERT_EQ(TIFFCreateEXIFDirectory(tif), 0);
    exif(tif);
    uint64_t offset = 0;
    ASSERT_EQ(TIFFWriteCustomDirectory(tif, &offset), 1);
    ASSERT_EQ(TIFFSetDirectory(tif, 0), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXIFIFD, offset), 1);
    ASSERT_EQ(TIFFRewriteDirectory(tif), 1);
    TIFFClose(tif);
}

/* Position @p tif, on its first directory, in that directory's EXIF
 * directory. */
inline void readExif(TIFF *tif)
{
    uint64_t offset = 0;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_EXIFIFD, &offset), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif, offset), 1);
}

/* -------------------------------------------------------------------- */
/* Files with a name, for the functions which open one                   */

/* A file in the current directory which is removed with the object.  The
 * project's ScratchFiles (tool_cli.h) is not used: its header includes
 * tool_runner.h, which needs the location of the tools
 * (TIFFTEST_TOOLS_DIR), and these tests run none.  Unlike ScratchFiles the
 * names are unique to the process, so they can be chosen here. */
class ScratchFile
{
  public:
    ScratchFile()
    {
        static int counter = 0;
#ifdef _WIN32
        const long pid = static_cast<long>(_getpid());
#else
        const long pid = static_cast<long>(getpid());
#endif
        path_ = "tiffcp-internals-" + std::to_string(pid) + "-" +
                std::to_string(++counter) + ".tif";
    }
    ~ScratchFile() { (void)std::remove(path_.c_str()); }
    ScratchFile(const ScratchFile &) = delete;
    ScratchFile &operator=(const ScratchFile &) = delete;

    const std::string &path() const { return path_; }

    bool exists() const { return std::ifstream(path_).good(); }

    /* A file of @p pages images, page n made with seed n. */
    void write(unsigned pages, uint32_t width = 8, uint32_t length = 6) const
    {
        TIFF *tif = TIFFOpen(path_.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        for (unsigned n = 0; n < pages; n++)
        {
            writeDirectory(tif, makePixels(width, length, 8, 1, n), strips(),
                           noTags);
        }
        TIFFClose(tif);
    }

  private:
    std::string path_;
};

} // namespace tcptest

#endif /* TIFFCP_INTERNALS_H */
