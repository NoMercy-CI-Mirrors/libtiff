/*
 * Inputs for the tests of the tools which convert one image into another
 * (tiff2bw, pal2rgb, tiff2rgba and tiffdither): RGB, RGBA, grey, YCbCr and
 * palette images, tiled and oriented ones, and an image carrying the tags
 * which those tools copy.
 *
 * The files are built with RawTiff through tool_inputs.h, so that each
 * holds exactly the tags which a test gives it, whatever codecs the build
 * has and whatever the host's byte order.  Both the child-process tests and
 * the in-process tests can include this header.
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_INPUTS_H
#define TIFF_TEST_TOOL_CONVERTER_INPUTS_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#include "tiffio.h"
#include "tool_inputs.h"

namespace convertertool
{

using tifftest::RawTiff;
using toolinputs::arrayEntry;
using toolinputs::asciiEntry;
using toolinputs::Bytes;
using toolinputs::Entry;
using toolinputs::fileBytes;
using toolinputs::Image;
using toolinputs::littleEndian;
using toolinputs::longEntry;
using toolinputs::shortEntry;

/* The three tables of a colour map, as a ColorMap tag holds them. */
struct ColourMap
{
    std::vector<uint32_t> red;
    std::vector<uint32_t> green;
    std::vector<uint32_t> blue;
};

/* A map of @p entries entries whose entry i is
 * (i * redStep, i * greenStep, i * blueStep), each modulo @p modulus.
 * With a modulus of 256 or less it is an old-style 8-bit map. */
inline ColourMap rampMap(uint32_t redStep, uint32_t greenStep,
                         uint32_t blueStep, uint32_t modulus,
                         size_t entries = 256)
{
    ColourMap map{std::vector<uint32_t>(entries),
                  std::vector<uint32_t>(entries),
                  std::vector<uint32_t>(entries)};
    for (size_t i = 0; i < entries; i++)
    {
        const auto n = static_cast<uint32_t>(i);
        map.red[i] = (n * redStep) % modulus;
        map.green[i] = (n * greenStep) % modulus;
        map.blue[i] = (n * blueStep) % modulus;
    }
    return map;
}

inline Entry colourMapEntry(const ColourMap &map)
{
    const size_t n = map.red.size();
    std::vector<uint32_t> values(3 * n);
    std::copy(map.red.begin(), map.red.end(), values.begin());
    std::copy(map.green.begin(), map.green.end(),
              values.begin() + static_cast<std::ptrdiff_t>(n));
    std::copy(map.blue.begin(), map.blue.end(),
              values.begin() + static_cast<std::ptrdiff_t>(2 * n));
    return arrayEntry(TIFFTAG_COLORMAP, TIFF_SHORT, values);
}

/* An 8-bit palette image of @p width by @p length with one byte of
 * @p indices for each pixel. */
inline Image paletteImage(uint32_t width, uint32_t length, const ColourMap &map,
                          const Bytes &indices)
{
    Image image;
    image.width = width;
    image.length = length;
    image.photometric = PHOTOMETRIC_PALETTE;
    image.data = indices;
    image.entries = {colourMapEntry(map)};
    return image;
}

/* @p interleaved samples, @p samples to a pixel, as one plane after
 * another. */
inline Bytes toPlanes(const Bytes &interleaved, size_t samples)
{
    const size_t pixels = interleaved.size() / samples;
    Bytes planes(pixels * samples);
    for (size_t p = 0; p < pixels; p++)
    {
        for (size_t s = 0; s < samples; s++)
        {
            planes[s * pixels + p] = interleaved[p * samples + s];
        }
    }
    return planes;
}

/* An 8-bit RGB image of the interleaved samples @p rgb, stored as
 * @p planar says. */
inline Image rgbImage(uint32_t width, uint32_t length, const Bytes &rgb,
                      uint16_t planar = PLANARCONFIG_CONTIG)
{
    Image image;
    image.width = width;
    image.length = length;
    image.samples = 3;
    image.photometric = PHOTOMETRIC_RGB;
    image.planar = planar;
    image.data = planar == PLANARCONFIG_SEPARATE ? toPlanes(rgb, 3) : rgb;
    return image;
}

/* @p image as one tile of its width by its length. */
inline Image tiled(Image image)
{
    image.tiled = true;
    return image;
}

/* @p from with one row to a strip, the offset of the strip @p bad being past
 * the end of the file. */
inline Image truncated(const Image &from, int bad)
{
    Image image = from;
    image.rowsPerStrip = 1;
    image.badStrip = bad;
    return image;
}

/* A grey image of @p photometric, of @p bits to a sample.  @p data holds
 * the packed rows (packSamples()). */
inline Image greyImage(uint32_t width, uint32_t length, const Bytes &data,
                       uint16_t photometric = PHOTOMETRIC_MINISBLACK,
                       uint16_t bits = 8)
{
    Image image;
    image.width = width;
    image.length = length;
    image.bits = bits;
    image.photometric = photometric;
    image.data = data;
    return image;
}

/* An RGB image with a fourth sample to a pixel, of the meaning @p extra,
 * from the interleaved samples @p rgba. */
inline Image rgbaImage(uint32_t width, uint32_t length, const Bytes &rgba,
                       uint16_t extra)
{
    Image image = rgbImage(width, length, rgba);
    image.samples = 4;
    image.entries = {shortEntry(TIFFTAG_EXTRASAMPLES, {extra})};
    return image;
}

/* An 8-bit YCbCr image without subsampling, from the interleaved samples
 * @p ycbcr. */
inline Image ycbcrImage(uint32_t width, uint32_t length, const Bytes &ycbcr)
{
    Image image = rgbImage(width, length, ycbcr);
    image.photometric = PHOTOMETRIC_YCBCR;
    image.entries = {shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1})};
    return image;
}

/* The interleaved RGB samples @p rgb with an opaque alpha sample after each
 * pixel. */
inline Bytes opaque(const Bytes &rgb)
{
    Bytes rgba(rgb.size() / 3 * 4);
    for (size_t i = 0; i < rgb.size() / 3; i++)
    {
        for (size_t s = 0; s < 3; s++)
        {
            rgba[4 * i + s] = rgb[3 * i + s];
        }
        rgba[4 * i + 3] = 255;
    }
    return rgba;
}

/* The rows of @p values, @p perRow samples to a row, each of @p bits (1, 8
 * or 16) bits, as a little-endian file holds them. */
inline Bytes packSamples(const std::vector<uint32_t> &values, size_t perRow,
                         uint16_t bits)
{
    const size_t rows = values.size() / perRow;
    const size_t rowSize = (perRow * bits + 7) / 8;
    Bytes data(rows * rowSize);
    for (size_t row = 0; row < rows; row++)
    {
        for (size_t i = 0; i < perRow; i++)
        {
            const uint32_t value = values[row * perRow + i];
            uint8_t *const at = data.data() + row * rowSize;
            if (bits == 16)
            {
                at[2 * i] = static_cast<uint8_t>(value);
                at[2 * i + 1] = static_cast<uint8_t>(value >> 8);
            }
            else if (bits == 8)
            {
                at[i] = static_cast<uint8_t>(value);
            }
            else if (value != 0)
            {
                at[i / 8] =
                    static_cast<uint8_t>(at[i / 8] | (0x80U >> (i % 8)));
            }
        }
    }
    return data;
}

/* @p image with the Orientation tag @p orientation. */
inline Image oriented(Image image, uint16_t orientation)
{
    image.entries.push_back(shortEntry(TIFFTAG_ORIENTATION, {orientation}));
    return image;
}

/* A file of one image, the contiguous image of whole bytes to a sample
 * @p image, in tiles of @p tileWidth by @p tileLength padded with zeros.
 * The offset of the tile @p badTile is past the end of the file. */
inline Bytes tiledFileBytes(const Image &image, uint32_t tileWidth,
                            uint32_t tileLength, int badTile = -1)
{
    const size_t pixel = size_t{image.samples} * (image.bits / 8U);
    const size_t rowSize = size_t{image.width} * pixel;
    const size_t tileRow = size_t{tileWidth} * pixel;
    const uint32_t across = (image.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (image.length + tileLength - 1) / tileLength;
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    std::vector<uint32_t> offsets(size_t{across} * down);
    std::vector<uint32_t> counts(offsets.size(),
                                 static_cast<uint32_t>(tileRow * tileLength));
    for (size_t t = 0; t < offsets.size(); t++)
    {
        const size_t left = (t % across) * tileRow;
        const size_t top = (t / across) * tileLength;
        Bytes tile(tileRow * tileLength);
        for (size_t y = 0; y < tileLength && top + y < image.length; y++)
        {
            if (!image.data.empty())
            {
                std::memcpy(tile.data() + y * tileRow,
                            image.data.data() + (top + y) * rowSize + left,
                            (std::min)(tileRow, rowSize - left));
            }
        }
        offsets[t] =
            static_cast<uint32_t>(raw.addData(tile.data(), tile.size()));
        if (badTile >= 0 && t == static_cast<size_t>(badTile))
        {
            offsets[t] = 0x7FFFFFF0U;
        }
    }
    std::vector<Entry> entries = {
        longEntry(TIFFTAG_IMAGEWIDTH, {image.width}),
        longEntry(TIFFTAG_IMAGELENGTH, {image.length}),
        arrayEntry(TIFFTAG_BITSPERSAMPLE, TIFF_SHORT,
                   std::vector<uint32_t>(image.samples, image.bits)),
        shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        shortEntry(TIFFTAG_PHOTOMETRIC, {image.photometric}),
        shortEntry(TIFFTAG_SAMPLESPERPIXEL, {image.samples}),
        shortEntry(TIFFTAG_PLANARCONFIG, {PLANARCONFIG_CONTIG}),
        longEntry(TIFFTAG_TILEWIDTH, {tileWidth}),
        longEntry(TIFFTAG_TILELENGTH, {tileLength}),
        arrayEntry(TIFFTAG_TILEOFFSETS, TIFF_LONG, offsets),
        arrayEntry(TIFFTAG_TILEBYTECOUNTS, TIFF_LONG, counts)};
    std::vector<Entry> all(entries.size() + image.entries.size());
    std::copy(entries.begin(), entries.end(), all.begin());
    std::copy(image.entries.begin(), image.entries.end(),
              all.begin() + static_cast<std::ptrdiff_t>(entries.size()));
    raw.addIfd(std::move(all));
    return raw.bytes();
}

/* A file of @p image whose directory links to a second one which is past the
 * end of the file. */
inline Bytes unreadableSecondDirectory(const Image &image)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    toolinputs::addImage(raw, image);
    /* The offset of the one directory, from the header. */
    uint32_t first = 0;
    for (size_t i = 0; i < 4; i++)
    {
        first |= uint32_t{raw.bytes()[4 + i]} << (8 * i);
    }
    raw.setNextIfd(first, 0x7FFFFFF0U);
    return raw.bytes();
}

/* A RATIONAL entry of the fractions @p parts, given as numerator and
 * denominator in turn. */
inline Entry rationalsEntry(uint16_t tag, const std::vector<uint32_t> &parts)
{
    return RawTiff::entryRaw(tag, static_cast<uint16_t>(TIFF_RATIONAL),
                             parts.size() / 2, littleEndian(parts, 4));
}

/* A DOUBLE entry. */
inline Entry doublesEntry(uint16_t tag, const std::vector<double> &values)
{
    Bytes bytes(values.size() * 8);
    for (size_t i = 0; i < values.size(); i++)
    {
        uint64_t pattern = 0;
        std::memcpy(&pattern, &values[i], sizeof(pattern));
        for (size_t b = 0; b < 8; b++)
        {
            bytes[i * 8 + b] = static_cast<uint8_t>(pattern >> (8 * b));
        }
    }
    return RawTiff::entryRaw(tag, static_cast<uint16_t>(TIFF_DOUBLE),
                             values.size(), bytes);
}

/* How a tag's value is read back. */
enum class Kind
{
    u16,
    u32,
    u16Pair,
    extraSamples,
    real,
    realArray2,
    realArray3,
    realArray6,
    ascii,
    doubleValue
};

/* One tag of an input: its entry, how to read it, and its value as
 * tagText() gives it. */
struct TagValue
{
    const char *name;
    uint16_t tag;
    Kind kind;
    Entry entry;
    std::string text;
};

/* GoogleTest prints a parameter with this. */
inline void PrintTo(const TagValue &what, std::ostream *out)
{
    *out << what.name;
}

/*
 * Tags which tiff2bw or pal2rgb lists in its cpTag table (not all are in
 * both), for an image of @p perPixel samples (three for RGB, one for a
 * palette image).  Numbers are chosen to be exact in binary.  Left out are
 * the tags which describe the image's own layout (among them FillOrder), and
 * the fax tags, which the library reads only from a fax-compressed file.
 */
inline std::vector<TagValue> copyableTags(size_t perPixel = 3)
{
    const auto text = [](const char *name, uint16_t tag, const char *value)
    { return TagValue{name, tag, Kind::ascii, asciiEntry(tag, value), value}; };
    const auto u16 = [](const char *name, uint16_t tag, uint16_t value)
    {
        return TagValue{name, tag, Kind::u16, shortEntry(tag, {value}),
                        std::to_string(value)};
    };
    const auto u32 = [](const char *name, uint16_t tag, uint32_t value)
    {
        return TagValue{name, tag, Kind::u32, longEntry(tag, {value}),
                        std::to_string(value)};
    };
    const auto pair = [](const char *name, uint16_t tag, uint16_t a, uint16_t b)
    {
        return TagValue{name, tag, Kind::u16Pair, shortEntry(tag, {a, b}),
                        std::to_string(a) + " " + std::to_string(b)};
    };
    const auto rational = [](const char *name, uint16_t tag, Kind kind,
                             const std::vector<uint32_t> &parts,
                             const char *value)
    { return TagValue{name, tag, kind, rationalsEntry(tag, parts), value}; };
    const auto samples = [perPixel](const char *name, uint16_t tag,
                                    uint16_t value, const char *read)
    {
        const std::vector<uint32_t> values(perPixel, value);
        return TagValue{name, tag, Kind::u16,
                        arrayEntry(tag, TIFF_SHORT, values), read};
    };
    /* One double to a sample: @p rgb gives those of an RGB image, and
     * @p one that of a single sample. */
    const auto doubles = [perPixel](const std::vector<double> &rgb, double one)
    { return perPixel == 1 ? std::vector<double>{one} : rgb; };
    return {
        u32("SubfileType", TIFFTAG_SUBFILETYPE, FILETYPE_REDUCEDIMAGE),
        u16("Threshholding", TIFFTAG_THRESHHOLDING, 2),
        text("DocumentName", TIFFTAG_DOCUMENTNAME, "a document"),
        text("ImageDescription", TIFFTAG_IMAGEDESCRIPTION, "a picture"),
        text("Make", TIFFTAG_MAKE, "a make"),
        text("Model", TIFFTAG_MODEL, "a model"),
        u16("Orientation", TIFFTAG_ORIENTATION, ORIENTATION_BOTRIGHT),
        samples("MinSampleValue", TIFFTAG_MINSAMPLEVALUE, 3, "3"),
        samples("MaxSampleValue", TIFFTAG_MAXSAMPLEVALUE, 200, "200"),
        rational("XResolution", TIFFTAG_XRESOLUTION, Kind::real, {600, 2},
                 "300"),
        rational("YResolution", TIFFTAG_YRESOLUTION, Kind::real, {145, 2},
                 "72.5"),
        text("PageName", TIFFTAG_PAGENAME, "a page"),
        rational("XPosition", TIFFTAG_XPOSITION, Kind::real, {5, 4}, "1.25"),
        rational("YPosition", TIFFTAG_YPOSITION, Kind::real, {5, 2}, "2.5"),
        u16("ResolutionUnit", TIFFTAG_RESOLUTIONUNIT, RESUNIT_CENTIMETER),
        pair("PageNumber", TIFFTAG_PAGENUMBER, 2, 5),
        text("Software", TIFFTAG_SOFTWARE, "a program"),
        text("DateTime", TIFFTAG_DATETIME, "2001:02:03 04:05:06"),
        text("Artist", TIFFTAG_ARTIST, "an artist"),
        text("HostComputer", TIFFTAG_HOSTCOMPUTER, "a host"),
        rational("WhitePoint", TIFFTAG_WHITEPOINT, Kind::realArray2,
                 {1, 4, 1, 2}, "0.25 0.5"),
        rational("PrimaryChromaticities", TIFFTAG_PRIMARYCHROMATICITIES,
                 Kind::realArray6, {1, 2, 1, 4, 1, 8, 3, 4, 1, 16, 5, 8},
                 "0.5 0.25 0.125 0.75 0.0625 0.625"),
        pair("HalftoneHints", TIFFTAG_HALFTONEHINTS, 16, 240),
        u16("InkSet", TIFFTAG_INKSET, INKSET_MULTIINK),
        pair("DotRange", TIFFTAG_DOTRANGE, 4, 250),
        text("TargetPrinter", TIFFTAG_TARGETPRINTER, "a printer"),
        samples("SampleFormat", TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT, "2"),
        rational("YCbCrCoefficients", TIFFTAG_YCBCRCOEFFICIENTS,
                 Kind::realArray3, {1, 4, 1, 2, 1, 4}, "0.25 0.5 0.25"),
        pair("YCbCrSubsampling", TIFFTAG_YCBCRSUBSAMPLING, 2, 1),
        u16("YCbCrPositioning", TIFFTAG_YCBCRPOSITIONING,
            YCBCRPOSITION_COSITED),
        rational("ReferenceBlackWhite", TIFFTAG_REFERENCEBLACKWHITE,
                 Kind::realArray6,
                 {0, 1, 255, 1, 128, 1, 255, 1, 128, 1, 255, 1},
                 "0 255 128 255 128 255"),
        {"ExtraSamples", TIFFTAG_EXTRASAMPLES, Kind::extraSamples,
         shortEntry(TIFFTAG_EXTRASAMPLES, {EXTRASAMPLE_UNASSALPHA}), "1: 2"},
        {"SMinSampleValue", TIFFTAG_SMINSAMPLEVALUE, Kind::doubleValue,
         doublesEntry(TIFFTAG_SMINSAMPLEVALUE, doubles({5.0, 3.0, 9.0}, 3.0)),
         "3"},
        {"SMaxSampleValue", TIFFTAG_SMAXSAMPLEVALUE, Kind::doubleValue,
         doublesEntry(TIFFTAG_SMAXSAMPLEVALUE,
                      doubles({100.0, 250.0, 9.0}, 250.0)),
         "250"},
        {"StoNits", TIFFTAG_STONITS, Kind::doubleValue,
         doublesEntry(TIFFTAG_STONITS, {1.5}), "1.5"},
    };
}

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_INPUTS_H */
