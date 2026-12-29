/*
 * References for the tests of the tools which move samples about: an image
 * held as one integer to a sample, its packed form, the TIFF files which
 * hold it, and cropping, rotating, mirroring, inverting and composing it.
 * Everything is written from its definition and uses no code of any tool, so
 * that a tool's output can be compared with it.  Both the child-process
 * tests and the in-process tests can include this header.
 *
 * Packed rows.  The samples of a row follow one another, the samples of a
 * pixel together (or one component alone, for a separate plane), each most
 * significant bit first, filling each byte from its most significant bit.
 * Each row starts on a byte; the bits left over at its end are zero when
 * packed here and ignored when unpacked.  Samples of 16, 24 and 32 bits are
 * instead whole bytes in a stated byte order.  Samples of every other depth,
 * 9 to 15, 17 to 23 and 25 to 31 bits among them, are the same stream of
 * bits whatever the byte order.
 *
 * In a file.  The byte order of 16-, 24- and 32-bit samples is that of the
 * file.  FillOrder is not written, so it is 1 (most significant bit first),
 * unless the layout states one.
 *
 * As the library decodes it.  TIFFReadEncodedStrip() and
 * TIFFReadEncodedTile() give 16-, 24- and 32-bit samples in the byte order
 * of the host, having swapped those of a file of the other order, and give
 * every other depth as the stream above.  decodedChunks() returns those
 * bytes; readImage() unpacks them with hostOrder() and so returns the same
 * values on every host, for files of either byte order.
 *
 * Every function throws (std::invalid_argument, std::out_of_range,
 * std::length_error or std::runtime_error, which GoogleTest reports as a
 * failure) rather than return part of an image.
 */
#ifndef TIFF_TEST_TOOL_SAMPLES_H
#define TIFF_TEST_TOOL_SAMPLES_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_bits.h"
#include "tool_converter_readback.h"
#include "tool_inputs.h"

namespace toolsamples
{

using tifftest::RawTiff;
using toolinputs::Bytes;
using toolinputs::Entry;
using ByteOrder = RawTiff::ByteOrder;

inline ByteOrder hostOrder()
{
    return tifftest::hostIsBigEndian() ? ByteOrder::big : ByteOrder::little;
}

/* The product of @p a and @p b as a size. */
inline size_t sizeProduct(uint64_t a, uint64_t b)
{
    if (b != 0 && a > (std::numeric_limits<size_t>::max)() / b)
    {
        throw std::length_error("image too large");
    }
    return static_cast<size_t>(a * b);
}

/* The largest value of a sample of @p bits bits, 1 to 32. */
inline uint32_t maxValue(uint16_t bits)
{
    if (bits < 1 || bits > 32)
    {
        throw std::invalid_argument("bits a sample must be 1 to 32");
    }
    return static_cast<uint32_t>((uint64_t{1} << bits) - 1);
}

/* An image as one integer to a sample: row by row from the top, the pixels
 * of a row from the left, the samples of a pixel together. */
struct Raster
{
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t samples = 1;
    uint16_t bits = 8;
    std::vector<uint32_t> values;

    /* Where sample @p s of the pixel in column @p x of row @p y is. */
    size_t index(uint32_t x, uint32_t y, uint16_t s) const
    {
        if (x >= width || y >= length || s >= samples)
        {
            throw std::out_of_range("no such sample");
        }
        return (size_t{y} * width + x) * samples + s;
    }
    uint32_t at(uint32_t x, uint32_t y, uint16_t s = 0) const
    {
        return values.at(index(x, y, s));
    }
    uint32_t &at(uint32_t x, uint32_t y, uint16_t s = 0)
    {
        return values.at(index(x, y, s));
    }

    bool operator==(const Raster &) const = default;
};

/* GoogleTest prints a Raster with this. */
inline void PrintTo(const Raster &image, std::ostream *out)
{
    *out << image.width << 'x' << image.length << ", " << image.samples
         << " samples of " << image.bits << " bits:";
    const size_t row = size_t{image.width} * image.samples;
    for (size_t i = 0; i < image.values.size(); i++)
    {
        if (row != 0 && i % row == 0)
        {
            *out << "\n ";
        }
        *out << ' ' << image.values[i];
    }
}

/* The number of samples of an image of these dimensions. */
inline size_t sampleCount(uint32_t width, uint32_t length, uint16_t samples)
{
    return sizeProduct(sizeProduct(width, length), samples);
}

/* An image of zeros. */
inline Raster blank(uint32_t width, uint32_t length, uint16_t samples,
                    uint16_t bits)
{
    (void)maxValue(bits);
    if (samples == 0)
    {
        throw std::invalid_argument("no samples");
    }
    return {width, length, samples, bits,
            std::vector<uint32_t>(sampleCount(width, length, samples))};
}

/* Throws unless @p image has one value for each sample, each within the
 * range of its depth. */
inline void check(const Raster &image)
{
    const uint32_t top = maxValue(image.bits);
    if (image.samples == 0 ||
        image.values.size() !=
            sampleCount(image.width, image.length, image.samples))
    {
        throw std::invalid_argument("values do not match the dimensions");
    }
    for (const uint32_t value : image.values)
    {
        if (value > top)
        {
            throw std::invalid_argument("value out of range");
        }
    }
}

/* The bytes of a packed row of @p width pixels of @p samples samples. */
inline size_t rowBytes(uint32_t width, uint16_t samples, uint16_t bits)
{
    /* At most 2^53 bits. */
    const uint64_t rowBits = uint64_t{width} * samples * bits;
    return sizeProduct((rowBits + 7) / 8, 1);
}

/* Whether samples of @p bits bits are whole bytes in a byte order. */
inline bool hasByteOrder(uint16_t bits)
{
    return bits == 16 || bits == 24 || bits == 32;
}

/* The place of the bit @p bit of the @p i th sample of a row, counted in bits
 * from the start of the row; bit 0 is the least significant.  A sample of 16,
 * 24 or 32 bits in little-endian order has its bytes reversed. */
inline size_t bitPlace(size_t i, unsigned bit, uint16_t bits, ByteOrder order)
{
    unsigned fromTop = bits - 1U - bit;
    if (hasByteOrder(bits) && order == ByteOrder::little)
    {
        fromTop = (bit / 8U) * 8U + 7U - bit % 8U;
    }
    return i * bits + fromTop;
}

/* The packed rows of @p image, the samples of a pixel together. */
inline Bytes pack(const Raster &image, ByteOrder order)
{
    check(image);
    const size_t perRow = size_t{image.width} * image.samples;
    const size_t stride = rowBytes(image.width, image.samples, image.bits);
    const size_t total = sizeProduct(stride, image.length);
    Bytes data(total);
    for (size_t row = 0; row < image.length; row++)
    {
        for (size_t i = 0; i < perRow; i++)
        {
            const uint32_t value = image.values[row * perRow + i];
            for (unsigned bit = 0; bit < image.bits; bit++)
            {
                const size_t place = bitPlace(i, bit, image.bits, order);
                const size_t at = row * stride + place / 8;
                if (((value >> bit) & 1U) != 0)
                {
                    data[at] =
                        static_cast<uint8_t>(data[at] | (0x80U >> (place % 8)));
                }
            }
        }
    }
    return data;
}

/* The image whose packed rows are @p data, which must be of exactly the
 * right size. */
inline Raster unpack(const Bytes &data, uint32_t width, uint32_t length,
                     uint16_t samples, uint16_t bits, ByteOrder order)
{
    Raster image = blank(width, length, samples, bits);
    const size_t perRow = size_t{width} * samples;
    const size_t stride = rowBytes(width, samples, bits);
    if (data.size() != sizeProduct(stride, length))
    {
        throw std::invalid_argument("packed data of the wrong size");
    }
    for (size_t row = 0; row < length; row++)
    {
        for (size_t i = 0; i < perRow; i++)
        {
            uint32_t value = 0;
            for (unsigned bit = 0; bit < bits; bit++)
            {
                const size_t place = bitPlace(i, bit, bits, order);
                if ((data[row * stride + place / 8] & (0x80U >> (place % 8))) !=
                    0)
                {
                    value |= uint32_t{1} << bit;
                }
            }
            image.values[row * perRow + i] = value;
        }
    }
    return image;
}

/* The component @p s of @p image alone. */
inline Raster plane(const Raster &image, uint16_t s)
{
    check(image);
    Raster one = blank(image.width, image.length, 1, image.bits);
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (uint32_t x = 0; x < image.width; x++)
        {
            one.at(x, y) = image.at(x, y, s);
        }
    }
    return one;
}

/* The separate planes of @p image, one after another, each packed. */
inline Bytes packPlanes(const Raster &image, ByteOrder order)
{
    check(image);
    const size_t size =
        sizeProduct(rowBytes(image.width, 1, image.bits), image.length);
    Bytes data(sizeProduct(size, image.samples));
    for (uint16_t s = 0; s < image.samples; s++)
    {
        const Bytes one = pack(plane(image, s), order);
        std::copy(one.begin(), one.end(),
                  data.begin() + static_cast<std::ptrdiff_t>(size * s));
    }
    return data;
}

/* The image whose separate planes, one after another, are @p data. */
inline Raster unpackPlanes(const Bytes &data, uint32_t width, uint32_t length,
                           uint16_t samples, uint16_t bits, ByteOrder order)
{
    Raster image = blank(width, length, samples, bits);
    const size_t size = sizeProduct(rowBytes(width, 1, bits), length);
    if (data.size() != sizeProduct(size, samples))
    {
        throw std::invalid_argument("packed data of the wrong size");
    }
    for (uint16_t s = 0; s < samples; s++)
    {
        const auto from = data.begin() + static_cast<std::ptrdiff_t>(size * s);
        const Raster one =
            unpack(Bytes(from, from + static_cast<std::ptrdiff_t>(size)), width,
                   length, 1, bits, order);
        for (uint32_t y = 0; y < length; y++)
        {
            for (uint32_t x = 0; x < width; x++)
            {
                image.at(x, y, s) = one.at(x, y);
            }
        }
    }
    return image;
}

/* The rectangle of @p width by @p length pixels of @p image whose top left
 * pixel is in column @p left of row @p top.  It must be within the image and
 * not empty. */
inline Raster crop(const Raster &image, uint32_t left, uint32_t top,
                   uint32_t width, uint32_t length)
{
    check(image);
    if (width == 0 || length == 0 || uint64_t{left} + width > image.width ||
        uint64_t{top} + length > image.length)
    {
        throw std::out_of_range("rectangle not within the image");
    }
    Raster out = blank(width, length, image.samples, image.bits);
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            for (uint16_t s = 0; s < image.samples; s++)
            {
                out.at(x, y, s) = image.at(left + x, top + y, s);
            }
        }
    }
    return out;
}

/* @p image turned clockwise by @p degrees, which is 90, 180 or 270. */
inline Raster rotate(const Raster &image, int degrees)
{
    check(image);
    if (degrees != 90 && degrees != 180 && degrees != 270)
    {
        throw std::invalid_argument("rotation not 90, 180 or 270");
    }
    const bool turned = degrees != 180;
    Raster out =
        blank(turned ? image.length : image.width,
              turned ? image.width : image.length, image.samples, image.bits);
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (uint32_t x = 0; x < image.width; x++)
        {
            /* Where the pixel (x, y) goes.  A quarter turn clockwise makes
             * the top row the right column; three make it the left one. */
            uint32_t toX = image.width - 1 - x;
            uint32_t toY = image.length - 1 - y;
            if (degrees == 90)
            {
                toX = image.length - 1 - y;
                toY = x;
            }
            else if (degrees == 270)
            {
                toX = y;
                toY = image.width - 1 - x;
            }
            for (uint16_t s = 0; s < image.samples; s++)
            {
                out.at(toX, toY, s) = image.at(x, y, s);
            }
        }
    }
    return out;
}

/* @p image with its left and right exchanged. */
inline Raster mirrorHorizontally(const Raster &image)
{
    check(image);
    Raster out = image;
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (uint32_t x = 0; x < image.width; x++)
        {
            for (uint16_t s = 0; s < image.samples; s++)
            {
                out.at(image.width - 1 - x, y, s) = image.at(x, y, s);
            }
        }
    }
    return out;
}

/* @p image with its top and bottom exchanged. */
inline Raster mirrorVertically(const Raster &image)
{
    check(image);
    Raster out = image;
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (uint32_t x = 0; x < image.width; x++)
        {
            for (uint16_t s = 0; s < image.samples; s++)
            {
                out.at(x, image.length - 1 - y, s) = image.at(x, y, s);
            }
        }
    }
    return out;
}

/* @p image with every sample v replaced by the largest value less v. */
inline Raster invert(const Raster &image)
{
    check(image);
    Raster out = image;
    const uint32_t top = maxValue(image.bits);
    for (uint32_t &value : out.values)
    {
        value = top - value;
    }
    return out;
}

/* @p canvas with @p part laid over it, its top left pixel in column @p left
 * of row @p top.  The part must be within the canvas, and have its samples
 * and bits. */
inline Raster paste(const Raster &canvas, const Raster &part, uint32_t left,
                    uint32_t top)
{
    check(canvas);
    check(part);
    if (part.samples != canvas.samples || part.bits != canvas.bits)
    {
        throw std::invalid_argument("parts of different kinds");
    }
    if (uint64_t{left} + part.width > canvas.width ||
        uint64_t{top} + part.length > canvas.length)
    {
        throw std::out_of_range("part not within the canvas");
    }
    Raster out = canvas;
    for (uint32_t y = 0; y < part.length; y++)
    {
        for (uint32_t x = 0; x < part.width; x++)
        {
            for (uint16_t s = 0; s < part.samples; s++)
            {
                out.at(left + x, top + y, s) = part.at(x, y, s);
            }
        }
    }
    return out;
}

/* @p parts, of one length, from left to right. */
inline Raster sideBySide(const std::vector<Raster> &parts)
{
    uint64_t width = 0;
    for (const Raster &part : parts)
    {
        if (part.length != parts.front().length)
        {
            throw std::invalid_argument("parts of different lengths");
        }
        width += part.width;
    }
    if (parts.empty() || width > (std::numeric_limits<uint32_t>::max)())
    {
        throw std::invalid_argument("no parts, or too wide");
    }
    Raster out = blank(static_cast<uint32_t>(width), parts.front().length,
                       parts.front().samples, parts.front().bits);
    uint32_t left = 0;
    for (const Raster &part : parts)
    {
        out = paste(out, part, left, 0);
        left += part.width;
    }
    return out;
}

/* @p parts, of one width, from top to bottom. */
inline Raster oneAboveAnother(const std::vector<Raster> &parts)
{
    uint64_t length = 0;
    for (const Raster &part : parts)
    {
        if (part.width != parts.front().width)
        {
            throw std::invalid_argument("parts of different widths");
        }
        length += part.length;
    }
    if (parts.empty() || length > (std::numeric_limits<uint32_t>::max)())
    {
        throw std::invalid_argument("no parts, or too long");
    }
    Raster out = blank(parts.front().width, static_cast<uint32_t>(length),
                       parts.front().samples, parts.front().bits);
    uint32_t top = 0;
    for (const Raster &part : parts)
    {
        out = paste(out, part, 0, top);
        top += part.length;
    }
    return out;
}

/* How a file holds an image. */
struct Layout
{
    ByteOrder order = ByteOrder::little;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint32_t rowsPerStrip = 0; /* 0 means the whole image */
    uint32_t tileWidth = 0;    /* tiles when not 0 */
    uint32_t tileLength = 0;
    uint16_t compression = COMPRESSION_NONE;
    /* 0xFFFF: RGB for three samples or more, else MinIsBlack.  Samples past
     * those of the colour are named as extra samples of no stated meaning. */
    uint16_t photometric = 0xFFFF;
    /* When not -1, the number of a strip or tile which cannot be read,
     * counted as the file numbers them (all of the first plane, then all of
     * the second, and so on).  Its offset is past the end of the file and its
     * byte count is left as it was, so that reading it fails and reading the
     * others does not.  TIFFReadEncodedStrip() and TIFFReadEncodedTile()
     * then return -1 and report "Read error" with "got 0 bytes, expected N".
     * Where the file is mapped (the library's default when it has mmap) that
     * is "TIFFFillStrip: Read error on strip 3; ..." or "TIFFFillTile: Read
     * error on tile 4; ...".  Where it is not (a build without mmap, or an
     * "m" in the mode) an uncompressed image gives "TIFFReadEncodedStrip:
     * Read error at scanline 4294967295; ..." or "TIFFReadEncodedTile: Read
     * error at row 4294967295, col 4294967295; ...", and a compressed one
     * "TIFFFillStrip: Read error at scanline 14; ..." or "TIFFFillTile: Read
     * error at row 16, col 16, tile 4; ...". */
    int badStrip = -1;
    /* Entries added to, or replacing, those made here; encoded in the file's
     * byte order, as maker(order) makes them.  Do not add a Predictor or a
     * fax options entry to a compressed image this way: its strips were
     * encoded without it, so the file would not decode to the image.  Use the
     * members below for those. */
    std::vector<Entry> entries;
    /* When not 0, the FillOrder tag, and the order of the bits in each byte of
     * the strips or tiles: FILLORDER_LSB2MSB holds them reversed. */
    uint16_t fillOrder = 0;
    /* When not 0, the Predictor tag, with which a compressed image is
     * encoded; the codec must take one. */
    uint16_t predictor = 0;
    /* When not 0, the Group3Options tag of a CCITT Group 3 image, which is
     * encoded with them. */
    uint32_t group3Options = 0;
};

/* Makes entries in the byte order @p order. */
inline RawTiff maker(ByteOrder order)
{
    return {order, RawTiff::Variant::classic};
}

/* A SHORT or LONG entry of any number of values, in the order @p order. */
inline Entry valuesEntry(uint16_t tag, TIFFDataType type,
                         const std::vector<uint32_t> &values, ByteOrder order)
{
    if (type != TIFF_SHORT && type != TIFF_LONG)
    {
        throw std::invalid_argument("only SHORT and LONG entries are made");
    }
    const size_t width = type == TIFF_SHORT ? 2 : 4;
    Bytes bytes = toolinputs::littleEndian(values, width);
    if (order == ByteOrder::big)
    {
        for (size_t i = 0; i < values.size(); i++)
        {
            const auto from =
                bytes.begin() + static_cast<std::ptrdiff_t>(i * width);
            std::reverse(from, from + static_cast<std::ptrdiff_t>(width));
        }
    }
    return RawTiff::entryRaw(tag, static_cast<uint16_t>(type), values.size(),
                             bytes);
}

inline uint16_t photometricOf(const Raster &image, const Layout &layout)
{
    if (layout.photometric != 0xFFFF)
    {
        return layout.photometric;
    }
    return image.samples >= 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK;
}

inline uint16_t extraSampleCount(const Raster &image, const Layout &layout)
{
    const uint16_t photometric = photometricOf(image, layout);
    uint16_t colour = 1;
    if (photometric == PHOTOMETRIC_RGB || photometric == PHOTOMETRIC_YCBCR ||
        photometric == PHOTOMETRIC_CIELAB ||
        photometric == PHOTOMETRIC_ICCLAB || photometric == PHOTOMETRIC_ITULAB)
    {
        colour = 3;
    }
    else if (photometric == PHOTOMETRIC_SEPARATED)
    {
        colour = 4;
    }
    return image.samples > colour
               ? static_cast<uint16_t>(image.samples - colour)
               : uint16_t{0};
}

/* The strips or tiles of @p image, in the order of their numbers, packed in
 * the byte order @p order.  Tiles are padded with zeros. */
inline std::vector<Bytes> chunks(const Raster &image, const Layout &layout,
                                 ByteOrder order)
{
    check(image);
    if (image.width == 0 || image.length == 0 ||
        (layout.tileWidth == 0) != (layout.tileLength == 0))
    {
        throw std::invalid_argument("an empty image, or half a tile size");
    }
    const bool tiled = layout.tileWidth != 0;
    const bool separate = layout.planar == PLANARCONFIG_SEPARATE;
    const uint32_t width = tiled ? layout.tileWidth : image.width;
    const uint32_t rows = tiled                      ? layout.tileLength
                          : layout.rowsPerStrip != 0 ? layout.rowsPerStrip
                                                     : image.length;
    const uint64_t across = (uint64_t{image.width} + width - 1) / width;
    const uint64_t down = (uint64_t{image.length} + rows - 1) / rows;
    const uint16_t planes = separate ? image.samples : uint16_t{1};
    const size_t perPlane = sizeProduct(across, down);
    std::vector<Bytes> all(sizeProduct(perPlane, planes));
    for (uint16_t p = 0; p < planes; p++)
    {
        const Raster source = separate ? plane(image, p) : image;
        for (size_t c = 0; c < perPlane; c++)
        {
            const auto left = static_cast<uint32_t>((c % across) * width);
            const auto top = static_cast<uint32_t>((c / across) * rows);
            const uint32_t seenLength = (std::min)(rows, image.length - top);
            Raster part =
                crop(source, left, top, (std::min)(width, image.width - left),
                     seenLength);
            if (tiled)
            {
                part = paste(blank(width, rows, source.samples, source.bits),
                             part, 0, 0);
            }
            all[perPlane * p + c] = pack(part, order);
        }
    }
    return all;
}

/* The strips or tiles of the current directory of @p tif, which has
 * @p count of them, as the file holds them.  Empty when one cannot be
 * read. */
inline std::vector<Bytes> storedChunks(TIFF *tif, size_t count)
{
    const bool tiled = TIFFIsTiled(tif) != 0;
    std::vector<Bytes> all(count);
    for (size_t i = 0; i < count; i++)
    {
        const auto number = static_cast<uint32_t>(i);
        const auto size =
            static_cast<tmsize_t>(TIFFGetStrileByteCount(tif, number));
        Bytes bytes(static_cast<size_t>(size));
        const tmsize_t got =
            tiled ? TIFFReadRawTile(tif, number, bytes.data(), size)
                  : TIFFReadRawStrip(tif, number, bytes.data(), size);
        if (size <= 0 || got != size)
        {
            return {};
        }
        all[i] = bytes;
    }
    return all;
}

/* The strips or tiles @p plain, of samples in the host's order, encoded by
 * the library's codec of @p layout. */
inline std::vector<Bytes> encoded(const Raster &image, const Layout &layout,
                                  const std::vector<Bytes> &plain)
{
    tifftest::MemoryTiff memory;
    tifftest::ErrorCapture capture;
    TIFF *tif = memory.open(layout.order == ByteOrder::big ? "wb" : "wl",
                            capture.options());
    if (tif == nullptr)
    {
        throw std::runtime_error("cannot open a TIFF in memory");
    }
    bool good =
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width) == 1 &&
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length) == 1 &&
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, image.bits) == 1 &&
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, image.samples) == 1 &&
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, layout.planar) == 1 &&
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photometricOf(image, layout)) ==
            1 &&
        TIFFSetField(tif, TIFFTAG_COMPRESSION, layout.compression) == 1;
    const uint16_t extra = extraSampleCount(image, layout);
    if (good && extra != 0)
    {
        const std::vector<uint16_t> meanings(extra, EXTRASAMPLE_UNSPECIFIED);
        good = TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, extra,
                            meanings.data()) == 1;
    }
    /* Each strip or tile carries its own tables. */
    if (good && layout.compression == COMPRESSION_JPEG)
    {
        good = TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, 0) == 1;
    }
    if (good && layout.fillOrder != 0)
    {
        good = TIFFSetField(tif, TIFFTAG_FILLORDER, layout.fillOrder) == 1;
    }
    if (good && layout.predictor != 0)
    {
        good = TIFFSetField(tif, TIFFTAG_PREDICTOR, layout.predictor) == 1;
    }
    if (good && layout.group3Options != 0)
    {
        good =
            TIFFSetField(tif, TIFFTAG_GROUP3OPTIONS, layout.group3Options) == 1;
    }
    const bool tiled = layout.tileWidth != 0;
    if (good)
    {
        good =
            tiled
                ? TIFFSetField(tif, TIFFTAG_TILEWIDTH, layout.tileWidth) == 1 &&
                      TIFFSetField(tif, TIFFTAG_TILELENGTH,
                                   layout.tileLength) == 1
                : TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP,
                               layout.rowsPerStrip != 0 ? layout.rowsPerStrip
                                                        : image.length) == 1;
    }
    for (size_t i = 0; good && i < plain.size(); i++)
    {
        /* The library may alter the buffer which it is given. */
        Bytes data = plain[i];
        const auto size = static_cast<tmsize_t>(data.size());
        const auto number = static_cast<uint32_t>(i);
        good = (tiled ? TIFFWriteEncodedTile(tif, number, data.data(), size)
                      : TIFFWriteEncodedStrip(tif, number, data.data(),
                                              size)) == size;
    }
    good = good && TIFFWriteDirectory(tif) == 1;
    TIFFClose(tif);
    std::vector<Bytes> raw;
    if (good)
    {
        TIFF *read = memory.open("rc", capture.options());
        if (read != nullptr)
        {
            raw = storedChunks(read, plain.size());
            TIFFClose(read);
        }
    }
    if (raw.size() != plain.size())
    {
        throw std::runtime_error("the library did not encode the image: " +
                                 (capture.errors().empty()
                                      ? std::string("no message")
                                      : capture.errors().front()));
    }
    return raw;
}

/* Append @p image to @p raw, which is of the byte order of @p layout, as the
 * next directory. */
inline void addImage(RawTiff &raw, const Raster &image,
                     const Layout &layout = {})
{
    const ByteOrder order = layout.order;
    std::vector<Bytes> data =
        layout.compression == COMPRESSION_NONE
            ? chunks(image, layout, order)
            : encoded(image, layout, chunks(image, layout, hostOrder()));
    /* The library reverses the bits of what it encodes itself. */
    if (layout.compression == COMPRESSION_NONE &&
        layout.fillOrder == FILLORDER_LSB2MSB)
    {
        for (Bytes &chunk : data)
        {
            chunk = toolbits::reverseEachByte(chunk);
        }
    }
    if (layout.badStrip < -1 ||
        (layout.badStrip >= 0 &&
         static_cast<size_t>(layout.badStrip) >= data.size()))
    {
        throw std::invalid_argument("no strip or tile of that number");
    }
    std::vector<uint32_t> offsets(data.size());
    std::vector<uint32_t> counts(data.size());
    for (size_t i = 0; i < data.size(); i++)
    {
        offsets[i] =
            static_cast<uint32_t>(raw.addData(data[i].data(), data[i].size()));
        counts[i] = static_cast<uint32_t>(data[i].size());
    }
    if (layout.badStrip >= 0)
    {
        offsets[static_cast<size_t>(layout.badStrip)] = 0x7FFFFFF0U;
    }

    std::map<uint16_t, Entry> tags;
    const auto put = [&tags](const Entry &entry) { tags[entry.tag] = entry; };
    const auto number =
        [&put, order](uint16_t tag, TIFFDataType type, uint32_t value)
    { put(valuesEntry(tag, type, {value}, order)); };
    number(TIFFTAG_IMAGEWIDTH, TIFF_LONG, image.width);
    number(TIFFTAG_IMAGELENGTH, TIFF_LONG, image.length);
    put(valuesEntry(TIFFTAG_BITSPERSAMPLE, TIFF_SHORT,
                    std::vector<uint32_t>(image.samples, image.bits), order));
    number(TIFFTAG_COMPRESSION, TIFF_SHORT, layout.compression);
    number(TIFFTAG_PHOTOMETRIC, TIFF_SHORT, photometricOf(image, layout));
    number(TIFFTAG_SAMPLESPERPIXEL, TIFF_SHORT, image.samples);
    number(TIFFTAG_PLANARCONFIG, TIFF_SHORT, layout.planar);
    const uint16_t extra = extraSampleCount(image, layout);
    if (extra != 0)
    {
        put(valuesEntry(TIFFTAG_EXTRASAMPLES, TIFF_SHORT,
                        std::vector<uint32_t>(extra, EXTRASAMPLE_UNSPECIFIED),
                        order));
    }
    if (layout.tileWidth != 0)
    {
        number(TIFFTAG_TILEWIDTH, TIFF_LONG, layout.tileWidth);
        number(TIFFTAG_TILELENGTH, TIFF_LONG, layout.tileLength);
        put(valuesEntry(TIFFTAG_TILEOFFSETS, TIFF_LONG, offsets, order));
        put(valuesEntry(TIFFTAG_TILEBYTECOUNTS, TIFF_LONG, counts, order));
    }
    else
    {
        number(TIFFTAG_ROWSPERSTRIP, TIFF_LONG,
               layout.rowsPerStrip != 0 ? layout.rowsPerStrip : image.length);
        put(valuesEntry(TIFFTAG_STRIPOFFSETS, TIFF_LONG, offsets, order));
        put(valuesEntry(TIFFTAG_STRIPBYTECOUNTS, TIFF_LONG, counts, order));
    }
    if (layout.fillOrder != 0)
    {
        number(TIFFTAG_FILLORDER, TIFF_SHORT, layout.fillOrder);
    }
    if (layout.predictor != 0)
    {
        number(TIFFTAG_PREDICTOR, TIFF_SHORT, layout.predictor);
    }
    if (layout.group3Options != 0)
    {
        number(TIFFTAG_GROUP3OPTIONS, TIFF_LONG, layout.group3Options);
    }
    for (const Entry &entry : layout.entries)
    {
        put(entry);
    }
    std::vector<Entry> directory(tags.size());
    std::transform(tags.begin(), tags.end(), directory.begin(),
                   [](const auto &tag) { return tag.second; });
    raw.addIfd(std::move(directory));
}

/* The bytes of a file holding @p image. */
inline Bytes tiffBytes(const Raster &image, const Layout &layout = {})
{
    RawTiff raw = maker(layout.order);
    addImage(raw, image, layout);
    return raw.bytes();
}

/* The strips or tiles of the current directory of @p tif, in the order of
 * their numbers, each as the library decodes it (see the top of this
 * file). */
inline std::vector<Bytes> decodedChunks(TIFF *tif)
{
    if (tif == nullptr)
    {
        throw std::runtime_error("the file did not open");
    }
    const bool tiled = TIFFIsTiled(tif) != 0;
    const tmsize_t largest = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    if (largest <= 0)
    {
        throw std::runtime_error("no size for a strip or tile");
    }
    Bytes buffer(static_cast<size_t>(largest));
    std::vector<Bytes> all(tiled ? TIFFNumberOfTiles(tif)
                                 : TIFFNumberOfStrips(tif));
    for (size_t i = 0; i < all.size(); i++)
    {
        const auto number = static_cast<uint32_t>(i);
        const tmsize_t got =
            tiled ? TIFFReadEncodedTile(tif, number, buffer.data(), largest)
                  : TIFFReadEncodedStrip(tif, number, buffer.data(), largest);
        if (got < 0)
        {
            throw std::runtime_error("a strip or tile cannot be read");
        }
        all[i] = Bytes(buffer.begin(), buffer.begin() + got);
    }
    return all;
}

/* The image of the current directory of @p tif, of 1 to 32 bits a sample of
 * unsigned integers, in strips or tiles, contiguous or in separate planes,
 * without subsampling.  Orientation is ignored: the image is returned in the
 * order in which it is stored.
 * Open the file with convertertool::Output, which leaves its strips as they
 * are. */
inline Raster readImage(TIFF *tif)
{
    const std::vector<Bytes> data = decodedChunks(tif);
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t bits = 0;
    uint16_t samples = 0;
    uint16_t planar = 0;
    uint16_t photometric = 0;
    uint16_t horizontal = 1;
    uint16_t vertical = 1;
    if (TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width) != 1 ||
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length) != 1)
    {
        throw std::runtime_error("no dimensions");
    }
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &samples);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar);
    uint16_t format = 0;
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLEFORMAT, &format);
    if (format != SAMPLEFORMAT_UINT)
    {
        throw std::runtime_error("only unsigned integer samples are read");
    }
    if (TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric) == 1 &&
        photometric == PHOTOMETRIC_YCBCR)
    {
        TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING, &horizontal,
                              &vertical);
    }
    if (horizontal != 1 || vertical != 1)
    {
        throw std::runtime_error("subsampled images are not read");
    }

    const bool tiled = TIFFIsTiled(tif) != 0;
    uint32_t chunkWidth = width;
    uint32_t chunkLength = 0;
    if (tiled)
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &chunkWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &chunkLength);
    }
    else
    {
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &chunkLength);
        chunkLength = (std::min)(chunkLength, length);
    }
    if (width == 0 || length == 0 || chunkWidth == 0 || chunkLength == 0)
    {
        throw std::runtime_error("an empty image, strip or tile");
    }
    const bool separate = planar == PLANARCONFIG_SEPARATE;
    const uint16_t perChunk = separate ? uint16_t{1} : samples;
    const uint64_t across = (uint64_t{width} + chunkWidth - 1) / chunkWidth;
    const uint64_t down = (uint64_t{length} + chunkLength - 1) / chunkLength;
    const size_t perPlane = sizeProduct(across, down);
    if (perPlane == 0 ||
        data.size() != sizeProduct(perPlane, separate ? samples : 1U))
    {
        throw std::runtime_error("an unexpected number of strips or tiles");
    }

    Raster image = blank(width, length, samples, bits);
    for (size_t c = 0; c < data.size(); c++)
    {
        const size_t within = c % perPlane;
        const auto firstSample =
            static_cast<uint16_t>(separate ? c / perPlane : 0);
        const auto left = static_cast<uint32_t>((within % across) * chunkWidth);
        const auto top = static_cast<uint32_t>((within / across) * chunkLength);
        const uint32_t seenWidth = (std::min)(chunkWidth, width - left);
        const uint32_t seenLength = (std::min)(chunkLength, length - top);
        /* A tile is whole; the last strip of a plane holds only its rows. */
        const Raster part =
            unpack(data[c], chunkWidth, tiled ? chunkLength : seenLength,
                   perChunk, bits, hostOrder());
        for (uint32_t y = 0; y < seenLength; y++)
        {
            for (uint32_t x = 0; x < seenWidth; x++)
            {
                for (uint16_t s = 0; s < perChunk; s++)
                {
                    image.at(left + x, top + y,
                             static_cast<uint16_t>(firstSample + s)) =
                        part.at(x, y, s);
                }
            }
        }
    }
    return image;
}

/* The image of directory @p directory of the file @p path. */
inline Raster readImage(const std::string &path, uint16_t directory = 0)
{
    const convertertool::Output file(path);
    if (file.tif == nullptr ||
        (directory != 0 && TIFFSetDirectory(file.tif, directory) != 1))
    {
        throw std::runtime_error("no such image: " + path);
    }
    return readImage(file.tif);
}

} // namespace toolsamples

#endif /* TIFF_TEST_TOOL_SAMPLES_H */
