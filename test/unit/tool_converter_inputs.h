/*
 * Inputs for the tests of the tools which convert one colour image into
 * another (tiff2bw and pal2rgb): RGB and palette images, and an image
 * carrying the tags which those tools copy.
 *
 * The files are built with RawTiff through tiffcmp_inputs.h, so that each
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

#include "tiffcmp_inputs.h"
#include "tiffio.h"

namespace convertertool
{

using tiffcmptool::arrayEntry;
using tiffcmptool::asciiEntry;
using tiffcmptool::Bytes;
using tiffcmptool::Entry;
using tiffcmptool::fileBytes;
using tiffcmptool::Image;
using tiffcmptool::littleEndian;
using tiffcmptool::longEntry;
using tiffcmptool::shortEntry;
using tifftest::RawTiff;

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
