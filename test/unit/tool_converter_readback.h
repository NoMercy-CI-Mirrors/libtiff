/*
 * The reading of what the tools which convert one image into another
 * (tiff2bw, pal2rgb, tiff2rgba, tiffdither and tiffmedian) wrote: the samples
 * of an output file, and the values of the tags which tool_converter_inputs.h
 * writes.  Both the child-process tests and the in-process tests can include
 * this header.
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_READBACK_H
#define TIFF_TEST_TOOL_CONVERTER_READBACK_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "tiffio.h"
#include "tool_converter_inputs.h"

namespace convertertool
{

/* An open output, closed when it goes out of scope.  Strip chopping is
 * off, so that the strips read are those in the file. */
class Output
{
  public:
    explicit Output(const std::string &path) : tif(TIFFOpen(path.c_str(), "rc"))
    {
    }
    Output(const Output &) = delete;
    Output &operator=(const Output &) = delete;
    ~Output()
    {
        if (tif != nullptr)
        {
            TIFFClose(tif);
        }
    }

    TIFF *const tif;
};

/* The 8-bit samples of the current directory of @p tif, row by row, the
 * samples of a pixel together; for separate planes, one plane after
 * another.  A tiled image (contiguous only) is read tile by tile, the
 * padding left out.  Empty when a row or tile cannot be read. */
inline Bytes samples(TIFF *tif)
{
    if (tif == nullptr)
    {
        return {};
    }
    uint32_t width = 0;
    uint32_t length = 0;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    uint16_t perPixel = 1;
    uint16_t planar = PLANARCONFIG_CONTIG;
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &perPixel);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar);
    const bool separate = planar == PLANARCONFIG_SEPARATE;
    const size_t planes = separate ? perPixel : 1;
    const size_t rowSize = size_t{width} * (separate ? 1 : perPixel);
    if (TIFFIsTiled(tif))
    {
        uint32_t tileWidth = 0;
        uint32_t tileLength = 0;
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
        const size_t tileRow = size_t{tileWidth} * perPixel;
        const size_t tileSize = tileRow * tileLength;
        if (separate || tileRow == 0 || tileLength == 0 ||
            TIFFTileSize(tif) != static_cast<tmsize_t>(tileSize))
        {
            return {};
        }
        Bytes tile(tileSize);
        Bytes image(rowSize * length);
        for (uint32_t top = 0; top < length; top += tileLength)
        {
            for (uint32_t left = 0; left < width; left += tileWidth)
            {
                if (TIFFReadTile(tif, tile.data(), left, top, 0, 0) < 0)
                {
                    return {};
                }
                for (uint32_t y = 0; y < tileLength && top + y < length; y++)
                {
                    std::memcpy(
                        image.data() + (top + y) * rowSize +
                            size_t{left} * perPixel,
                        tile.data() + y * tileRow,
                        (std::min)(tileRow, rowSize - size_t{left} * perPixel));
                }
            }
        }
        return image;
    }
    if (TIFFScanlineSize(tif) != static_cast<tmsize_t>(rowSize))
    {
        return {};
    }
    Bytes all(rowSize * length * planes);
    for (size_t plane = 0; plane < planes; plane++)
    {
        for (uint32_t row = 0; row < length; row++)
        {
            if (TIFFReadScanline(tif,
                                 all.data() + (plane * length + row) * rowSize,
                                 row, static_cast<uint16_t>(plane)) != 1)
            {
                return {};
            }
        }
    }
    return all;
}

/* The same for the file @p path. */
inline Bytes samples(const std::string &path)
{
    const Output output(path);
    return samples(output.tif);
}

/* The scanlines of the current directory of @p tif, one after another, each
 * as the library decodes it: for samples of fewer than 8 bits they are packed,
 * the first in the most significant bit whatever the FillOrder of the file.
 * Empty when a row cannot be read. */
inline Bytes scanlines(TIFF *tif)
{
    uint32_t length = 0;
    if (tif == nullptr || TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length) != 1)
    {
        return {};
    }
    const auto rowSize = static_cast<size_t>(TIFFScanlineSize(tif));
    Bytes all(rowSize * length);
    for (uint32_t row = 0; row < length; row++)
    {
        if (TIFFReadScanline(tif, all.data() + row * rowSize, row, 0) != 1)
        {
            return {};
        }
    }
    return all;
}

/* The decoded strips of the current directory of @p tif, one after another,
 * for the codecs which do not decode scanlines and for subsampled images;
 * for separate planes, the strips of one plane after those of another.
 * Empty when a strip cannot be read. */
inline Bytes decodedStrips(TIFF *tif)
{
    uint32_t length = 0;
    uint32_t rows = 0;
    if (tif == nullptr ||
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length) != 1 ||
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &rows) != 1 ||
        rows == 0)
    {
        return {};
    }
    const uint32_t strips = TIFFNumberOfStrips(tif);
    /* The strips of each plane start again at the first row. */
    const uint32_t perPlane = length == 0 ? 1 : (length - 1) / rows + 1;
    const auto sizeOf = [tif, length, rows, perPlane](uint32_t strip)
    {
        return TIFFVStripSize(
            tif, (std::min)(rows, length - (strip % perPlane) * rows));
    };
    size_t total = 0;
    for (uint32_t strip = 0; strip < strips; strip++)
    {
        total += static_cast<size_t>(sizeOf(strip));
    }
    Bytes all(total);
    size_t at = 0;
    for (uint32_t strip = 0; strip < strips; strip++)
    {
        const tmsize_t size = sizeOf(strip);
        if (TIFFReadEncodedStrip(tif, strip, all.data() + at, size) != size)
        {
            return {};
        }
        at += static_cast<size_t>(size);
    }
    return all;
}

/* The bytes of the first strip of @p path as they are in the file. */
inline Bytes rawStrip(const std::string &path)
{
    const Output output(path);
    if (output.tif == nullptr)
    {
        return {};
    }
    const auto size = TIFFRawStripSize(output.tif, 0);
    Bytes bytes(static_cast<size_t>(size > 0 ? size : 0));
    if (size <= 0 ||
        TIFFReadRawStrip(output.tif, 0, bytes.data(), size) != size)
    {
        return {};
    }
    return bytes;
}

/* The strips of the current directory of @p tif as they are in the
 * file. */
inline std::vector<Bytes> rawStrips(TIFF *tif)
{
    std::vector<Bytes> strips(tif == nullptr ? 0 : TIFFNumberOfStrips(tif));
    for (uint32_t i = 0; i < strips.size(); i++)
    {
        const auto size = static_cast<tmsize_t>(TIFFGetStrileByteCount(tif, i));
        Bytes bytes(static_cast<size_t>(size));
        if (TIFFReadRawStrip(tif, i, bytes.data(), size) != size)
        {
            return {};
        }
        strips[i] = bytes;
    }
    return strips;
}

/* A 16-bit tag of @p tif, or 0xFFFF when it lacks it. */
inline uint16_t tag16(TIFF *tif, uint32_t tag)
{
    uint16_t value = 0;
    if (tif == nullptr || TIFFGetField(tif, tag, &value) != 1)
    {
        return 0xFFFF;
    }
    return value;
}

/* The same for the file @p path. */
inline uint16_t tag16(const std::string &path, uint32_t tag)
{
    const Output output(path);
    return tag16(output.tif, tag);
}

/* A 32-bit tag of @p tif, or 0 when it lacks it. */
inline uint32_t tag32(TIFF *tif, uint32_t tag)
{
    uint32_t value = 0;
    if (tif == nullptr || TIFFGetField(tif, tag, &value) != 1)
    {
        return 0;
    }
    return value;
}

/* The colour map of the current directory of @p tif; empty tables when it has
 * none.  For a map of 8-bit indices, 256 entries to a table. */
inline ColourMap colourMap(TIFF *tif)
{
    uint16_t bits = 0;
    uint16_t *red = nullptr;
    uint16_t *green = nullptr;
    uint16_t *blue = nullptr;
    if (tif == nullptr ||
        TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bits) != 1 ||
        bits > 16 ||
        TIFFGetField(tif, TIFFTAG_COLORMAP, &red, &green, &blue) != 1)
    {
        return {};
    }
    const size_t entries = size_t{1} << bits;
    return {std::vector<uint32_t>(red, red + entries),
            std::vector<uint32_t>(green, green + entries),
            std::vector<uint32_t>(blue, blue + entries)};
}

/* The value of the tag @p what of the open file @p tif; empty when it
 * lacks the tag. */
inline std::string tagText(TIFF *tif, const TagValue &what)
{
    std::ostringstream text;
    switch (what.kind)
    {
        case Kind::u16:
        {
            uint16_t value = 0;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::u32:
        {
            uint32_t value = 0;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::u16Pair:
        {
            uint16_t first = 0;
            uint16_t second = 0;
            if (TIFFGetField(tif, what.tag, &first, &second) == 1)
            {
                text << first << ' ' << second;
            }
            break;
        }
        case Kind::extraSamples:
        {
            uint16_t count = 0;
            uint16_t *values = nullptr;
            if (TIFFGetField(tif, what.tag, &count, &values) == 1 && count != 0)
            {
                text << count << ':';
                for (uint16_t i = 0; i < count; i++)
                {
                    text << ' ' << values[i];
                }
            }
            break;
        }
        case Kind::real:
        {
            float value = 0.0F;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::realArray2:
        case Kind::realArray3:
        case Kind::realArray6:
        {
            const int count = what.kind == Kind::realArray2   ? 2
                              : what.kind == Kind::realArray3 ? 3
                                                              : 6;
            float *values = nullptr;
            if (TIFFGetField(tif, what.tag, &values) == 1)
            {
                for (int i = 0; i < count; i++)
                {
                    text << (i == 0 ? "" : " ") << values[i];
                }
            }
            break;
        }
        case Kind::ascii:
        {
            char *value = nullptr;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
        case Kind::doubleValue:
        {
            double value = 0.0;
            if (TIFFGetField(tif, what.tag, &value) == 1)
            {
                text << value;
            }
            break;
        }
    }
    return text.str();
}

/* The number of @p width bytes at @p at of @p bytes, a TIFF file whose
 * header gives its byte order.  Throws std::out_of_range past the end. */
inline uint32_t storedNumber(const std::string &bytes, size_t at, size_t width)
{
    const bool little = bytes.at(0) == 'I';
    uint32_t result = 0;
    for (size_t i = 0; i < width; i++)
    {
        const size_t byte = little ? width - 1 - i : i;
        result = (result << 8) | static_cast<uint8_t>(bytes.at(at + byte));
    }
    return result;
}

/* The tags of the directory @p directory of the ClassicTIFF file @p bytes,
 * as the file holds them, each with its first value, for a SHORT or LONG
 * which the entry holds itself; for a value held elsewhere, the offset of it.
 * Of two entries of one tag, the first.  Empty when there is no such
 * directory.  The library is not asked: it corrects some values when it reads
 * them, and does not read a page without rows. */
inline std::map<uint16_t, uint32_t> storedTags(const std::string &bytes,
                                               int directory)
{
    if (bytes.size() < 8)
    {
        return {};
    }
    size_t offset = storedNumber(bytes, 4, 4);
    for (int i = 0; offset != 0; i++)
    {
        const uint32_t count = storedNumber(bytes, offset, 2);
        if (i == directory)
        {
            std::map<uint16_t, uint32_t> tags;
            for (uint32_t entry = 0; entry < count; entry++)
            {
                const size_t at = offset + 2 + size_t{12} * entry;
                const size_t width =
                    storedNumber(bytes, at + 2, 2) == TIFF_SHORT ? 2 : 4;
                tags.emplace(static_cast<uint16_t>(storedNumber(bytes, at, 2)),
                             storedNumber(bytes, at + 8, width));
            }
            return tags;
        }
        offset = storedNumber(bytes, offset + 2 + size_t{12} * count, 4);
    }
    return {};
}

/* The value of the tag @p tag in the first directory of @p bytes, as
 * storedTags() reads it.  0xFFFFFFFF when the tag is not there. */
inline uint32_t storedValue(const std::string &bytes, uint16_t tag)
{
    const std::map<uint16_t, uint32_t> tags = storedTags(bytes, 0);
    const auto found = tags.find(tag);
    return found == tags.end() ? 0xFFFFFFFFU : found->second;
}

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_READBACK_H */
