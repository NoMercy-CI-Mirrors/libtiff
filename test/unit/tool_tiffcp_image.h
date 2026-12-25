/*
 * Images of a chosen layout, with a known value for every sample, for the
 * black-box tests of tiffcp: written through libtiff as tiffcp input, and
 * read back from its output.
 */
#ifndef TIFF_TEST_TOOL_TIFFCP_IMAGE_H
#define TIFF_TEST_TOOL_TIFFCP_IMAGE_H

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"

namespace tiffcptool
{

using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

inline TiffPtr openTiff(const std::string &path, const char *mode = "r")
{
    return TiffPtr(TIFFOpen(path.c_str(), mode), TIFFClose);
}

inline std::string readFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

struct Image
{
    uint32_t width = 40;
    uint32_t length = 37;
    uint16_t bps = 8;
    uint16_t spp = 1;
    uint16_t planar = PLANARCONFIG_CONTIG;
    bool tiled = false;
    uint32_t tileWidth = 16;
    uint32_t tileLength = 16;
    uint32_t rowsPerStrip = 8;
};

/* The value of one sample: different in every direction, and using all the
 * bytes of 16 and 32 bit samples. */
inline uint32_t sampleValue(uint32_t x, uint32_t y, uint32_t s, unsigned bps)
{
    const uint32_t v = (x * 7U + y * 13U + s * 61U + 5U) * 16843009U + x * y;
    const uint32_t low = x * 7U + y * 13U + s * 61U + 5U;
    if (bps >= 32)
    {
        return v;
    }
    if (bps == 16)
    {
        return (v >> 8) & 0xFFFFU;
    }
    return low & ((1U << bps) - 1U);
}

/* Store sample @p index of @p row; bits of less than a byte are packed
 * most significant first. */
inline void putSample(uint8_t *row, size_t index, unsigned bps, uint32_t value)
{
    if (bps == 8)
    {
        row[index] = static_cast<uint8_t>(value);
    }
    else if (bps == 16)
    {
        const uint16_t v = static_cast<uint16_t>(value);
        std::memcpy(row + index * 2, &v, sizeof(v));
    }
    else if (bps == 32)
    {
        std::memcpy(row + index * 4, &value, sizeof(value));
    }
    else
    {
        for (unsigned b = 0; b < bps; b++)
        {
            const size_t pos = index * bps + b;
            if ((value >> (bps - 1U - b)) & 1U)
            {
                row[pos >> 3] |= static_cast<uint8_t>(0x80U >> (pos & 7U));
            }
        }
    }
}

inline uint32_t getSample(const uint8_t *row, size_t index, unsigned bps)
{
    if (bps == 8)
    {
        return row[index];
    }
    if (bps == 16)
    {
        uint16_t v = 0;
        std::memcpy(&v, row + index * 2, sizeof(v));
        return v;
    }
    if (bps == 32)
    {
        uint32_t v = 0;
        std::memcpy(&v, row + index * 4, sizeof(v));
        return v;
    }
    uint32_t v = 0;
    for (unsigned b = 0; b < bps; b++)
    {
        const size_t pos = index * bps + b;
        v = (v << 1) |
            ((static_cast<uint32_t>(row[pos >> 3]) >> (7U - (pos & 7U))) & 1U);
    }
    return v;
}

/* Set the tags which describe the layout of @p img. */
inline void setImageTags(TIFF *tif, const Image &img)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, img.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, img.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, img.bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, img.spp);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                 img.spp == 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, img.planar);
    if (img.tiled)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, img.tileWidth);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, img.tileLength);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, img.rowsPerStrip);
    }
}

/* Write the pixels of @p img to the current directory of @p tif, whose
 * tags are already set.  Strip or tile @p missingStrile, if not negative,
 * is not written, so that reading it fails. */
inline void writePixels(TIFF *tif, const Image &img, int missingStrile = -1)
{
    const bool separate = img.planar == PLANARCONFIG_SEPARATE;
    const uint32_t planes = separate ? img.spp : 1U;
    const uint32_t samples = separate ? 1U : img.spp;
    const uint32_t unitWidth = img.tiled ? img.tileWidth : img.width;
    const uint32_t unitLength = img.tiled ? img.tileLength : img.rowsPerStrip;
    const size_t rowBytes =
        (static_cast<size_t>(unitWidth) * samples * img.bps + 7) / 8;
    uint32_t strile = 0;
    for (uint32_t p = 0; p < planes; p++)
    {
        for (uint32_t y0 = 0; y0 < img.length; y0 += unitLength)
        {
            for (uint32_t x0 = 0; x0 < img.width; x0 += unitWidth)
            {
                const uint32_t rows = img.tiled || unitLength < img.length - y0
                                          ? unitLength
                                          : img.length - y0;
                std::vector<uint8_t> buf(rowBytes * rows);
                for (uint32_t j = 0; j < rows && y0 + j < img.length; j++)
                {
                    for (uint32_t i = 0; i < unitWidth && x0 + i < img.width;
                         i++)
                    {
                        for (uint32_t s = 0; s < samples; s++)
                        {
                            putSample(buf.data() + rowBytes * j,
                                      static_cast<size_t>(i) * samples + s,
                                      img.bps,
                                      sampleValue(x0 + i, y0 + j,
                                                  separate ? p : s, img.bps));
                        }
                    }
                }
                const tmsize_t size = static_cast<tmsize_t>(buf.size());
                if (missingStrile == static_cast<int>(strile))
                {
                    /* Not written: its offset and byte count stay 0. */
                }
                else if (img.tiled)
                {
                    ASSERT_EQ(
                        TIFFWriteEncodedTile(tif, strile, buf.data(), size),
                        size);
                }
                else
                {
                    ASSERT_EQ(
                        TIFFWriteEncodedStrip(tif, strile, buf.data(), size),
                        size);
                }
                strile++;
            }
        }
    }
}

inline void writeImage(const std::string &path, const Image &img,
                       int missingStrile = -1)
{
    TiffPtr tif = openTiff(path, "w");
    ASSERT_NE(tif, nullptr) << path;
    setImageTags(tif.get(), img);
    writePixels(tif.get(), img, missingStrile);
}

/* Point strip or tile @p strile of the first directory of the classic TIFF
 * file @p path, smaller than 64 KiB, past its end.  A strile which
 * writeImage() left out has offset and byte count 0, and a build without
 * mmap reads it, when uncompressed, from the start of the file. */
inline void pointPastEnd(const std::string &path, size_t strile)
{
    std::string file = readFile(path);
    ASSERT_GE(file.size(), 8U) << path;
    ASSERT_LT(file.size(), 0xFFFFU) << path;
    const bool little = file[0] == 'I';
    const auto value = [&file, little](size_t at, size_t width)
    {
        uint32_t result = 0;
        for (size_t i = 0; i < width; i++)
        {
            const size_t byte = little ? width - 1 - i : i;
            result = (result << 8) | static_cast<uint8_t>(file.at(at + byte));
        }
        return result;
    };
    const size_t directory = value(4, 4);
    const uint32_t entries = value(directory, 2);
    for (uint32_t i = 0; i < entries; i++)
    {
        const size_t entry = directory + 2 + size_t{12} * i;
        const uint32_t tag = value(entry, 2);
        if (tag != TIFFTAG_STRIPOFFSETS && tag != TIFFTAG_TILEOFFSETS)
        {
            continue;
        }
        const size_t width = value(entry + 2, 2) == TIFF_SHORT ? 2 : 4;
        const size_t count = value(entry + 4, 4);
        ASSERT_LT(strile, count) << path;
        const size_t array =
            count * width <= 4 ? entry + 8 : value(entry + 8, 4);
        /* 0xFFFF fits a SHORT, and reads the same in either width. */
        for (size_t b = 0; b < width; b++)
        {
            const size_t byte = little ? b : width - 1 - b;
            file.at(array + strile * width + byte) =
                static_cast<char>(b < 2 ? 0xFF : 0);
        }
        ASSERT_TRUE(tifftest::writeTextFile(path, file)) << path;
        return;
    }
    FAIL() << "no strip or tile offsets in " << path;
}

/* The samples of one directory, row by row and pixel by pixel. */
struct Pixels
{
    Image layout;
    std::vector<uint32_t> values;

    uint32_t at(uint32_t x, uint32_t y, uint32_t s) const
    {
        return values[(static_cast<size_t>(y) * layout.width + x) * layout.spp +
                      s];
    }
};

/* Read every sample of the current directory of @p tif. */
inline void readPixels(TIFF *tif, Pixels &out)
{
    Image &img = out.layout;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &img.width), 1);
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &img.length), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &img.bps), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &img.spp), 1);
    ASSERT_EQ(TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &img.planar), 1);
    img.tiled = TIFFIsTiled(tif) != 0;
    if (img.tiled)
    {
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_TILEWIDTH, &img.tileWidth), 1);
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_TILELENGTH, &img.tileLength), 1);
    }
    else
    {
        ASSERT_EQ(
            TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &img.rowsPerStrip),
            1);
    }
    const bool separate = img.planar == PLANARCONFIG_SEPARATE;
    const uint32_t planes = separate ? img.spp : 1U;
    const uint32_t samples = separate ? 1U : img.spp;
    out.values.assign(static_cast<size_t>(img.width) * img.length * img.spp, 0);
    const uint32_t unitWidth = img.tiled ? img.tileWidth : img.width;
    const uint32_t unitLength =
        img.tiled
            ? img.tileLength
            : (img.rowsPerStrip < img.length ? img.rowsPerStrip : img.length);
    const tmsize_t rowBytes =
        img.tiled ? TIFFTileRowSize(tif) : TIFFScanlineSize(tif);
    const tmsize_t size = img.tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    ASSERT_GT(rowBytes, 0);
    ASSERT_GE(size, rowBytes);
    std::vector<uint8_t> buf(static_cast<size_t>(size));
    uint32_t strile = 0;
    for (uint32_t p = 0; p < planes; p++)
    {
        for (uint32_t y0 = 0; y0 < img.length; y0 += unitLength)
        {
            for (uint32_t x0 = 0; x0 < img.width; x0 += unitWidth, strile++)
            {
                /* Whole strips and tiles: not every codec reads rows. */
                if (img.tiled)
                {
                    ASSERT_GE(
                        TIFFReadEncodedTile(tif, strile, buf.data(), size), 0);
                }
                else
                {
                    ASSERT_GE(
                        TIFFReadEncodedStrip(tif, strile, buf.data(), size), 0);
                }
                const uint32_t rows = unitLength;
                for (uint32_t j = 0; j < rows && y0 + j < img.length; j++)
                {
                    for (uint32_t i = 0; i < unitWidth && x0 + i < img.width;
                         i++)
                    {
                        for (uint32_t s = 0; s < samples; s++)
                        {
                            out.values[(static_cast<size_t>(y0 + j) *
                                            img.width +
                                        x0 + i) *
                                           img.spp +
                                       (separate ? p : s)] =
                                getSample(buf.data() +
                                              static_cast<size_t>(rowBytes) * j,
                                          static_cast<size_t>(i) * samples + s,
                                          img.bps);
                        }
                    }
                }
            }
        }
    }
}

inline void readImage(const std::string &path, Pixels &out,
                      tdir_t directory = 0)
{
    TiffPtr tif = openTiff(path);
    ASSERT_NE(tif, nullptr) << path;
    ASSERT_EQ(TIFFSetDirectory(tif.get(), directory), 1) << path;
    readPixels(tif.get(), out);
}

/* The directory holds the values which writePixels() stores, each less
 * @p bias(x, y) and no lower than 0, but for samples @p skip accepts. */
template <typename Bias, typename Skip>
testing::AssertionResult samplesAre(const Pixels &got, const Image &source,
                                    Bias bias, Skip skip)
{
    const Image &img = got.layout;
    if (img.width != source.width || img.length != source.length ||
        img.bps != source.bps || img.spp != source.spp)
    {
        return testing::AssertionFailure()
               << "the output is " << img.width << "x" << img.length << ", "
               << img.bps << " bits, " << img.spp << " samples";
    }
    for (uint32_t y = 0; y < img.length; y++)
    {
        for (uint32_t x = 0; x < img.width; x++)
        {
            for (uint32_t s = 0; s < img.spp; s++)
            {
                if (skip(x, y, s))
                {
                    continue;
                }
                const uint32_t value = sampleValue(x, y, s, img.bps);
                const uint32_t less = bias(x, y);
                const uint32_t want = value > less ? value - less : 0;
                if (got.at(x, y, s) != want)
                {
                    return testing::AssertionFailure()
                           << "sample " << s << " at (" << x << ", " << y
                           << ") is " << got.at(x, y, s) << ", not " << want;
                }
            }
        }
    }
    return testing::AssertionSuccess();
}

inline testing::AssertionResult samplesAre(const Pixels &got,
                                           const Image &source)
{
    return samplesAre(
        got, source, [](uint32_t, uint32_t) { return 0U; },
        [](uint32_t, uint32_t, uint32_t) { return false; });
}

/* The first directory of @p path holds the pixels of @p source. */
inline testing::AssertionResult
holdsImage(const std::string &path, const Image &source, tdir_t directory = 0)
{
    Pixels got;
    readImage(path, got, directory);
    if (testing::Test::HasFatalFailure())
    {
        return testing::AssertionFailure() << "cannot read " << path;
    }
    return samplesAre(got, source);
}

} // namespace tiffcptool

#endif /* TIFF_TEST_TOOL_TIFFCP_IMAGE_H */
