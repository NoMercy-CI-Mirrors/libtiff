/*
 * Helpers shared by the command-line suites of tiff2pdf
 * (test_tool_tiff2pdf*.cpp; the in-process tests have their own header,
 * tiff2pdf_internals.h).  Everything here is inline, as the files are all
 * part of unit_tools.
 */

#ifndef TOOL_TIFF2PDF_H
#define TOOL_TIFF2PDF_H

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_test_images.h"

namespace tiff2pdftool
{

using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::imagePath;
using tifftest::runTool;
using tifftest::runToolRaw;
using tifftest::ToolImage;
using tifftest::ToolResult;

/* GTEST_SKIP() only returns from the function it appears in, so the
 * guard must be a macro used directly in the test body. */
#define SKIP_WITHOUT_CODEC(compression, name)                                  \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << (name) << " support is not configured";            \
    } while (0)

inline std::string slurpFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/* ------------------------- PDF image streams ------------------------- */

/* The byte offsets of the data of the image XObject streams in @p pdf, in
 * the order tiff2pdf writes them: one per tile, or one for an untiled
 * page. */
inline std::vector<size_t> imageStreamOffsets(const std::string &pdf)
{
    std::vector<size_t> offsets;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        size_t i = pdf.find("stream", at);
        if (i == std::string::npos)
        {
            break;
        }
        i += 6;
        if (i < pdf.size() && pdf[i] == '\r')
        {
            i++;
        }
        if (i < pdf.size() && pdf[i] == '\n')
        {
            i++;
        }
        offsets.push_back(i);
    }
    return offsets;
}

/* The data of the image XObject streams in @p pdf, as imageStreamOffsets()
 * finds them, each up to its endstream keyword (so possibly with the end
 * of line that precedes it). */
inline std::vector<std::string> imageStreams(const std::string &pdf)
{
    std::vector<std::string> streams;
    for (const size_t offset : imageStreamOffsets(pdf))
    {
        const size_t end = pdf.find("endstream", offset);
        if (end == std::string::npos)
        {
            break;
        }
        streams.push_back(pdf.substr(offset, end - offset));
    }
    return streams;
}

/* ------------------- page contents and image data -------------------- */

/* The image placements of the uncompressed page content streams of
 * @p pdf, in order: the "q ... cm /Im... Do Q" lines, each giving the
 * transformation that places an image or a tile on the page. */
inline std::vector<std::string> pagePlacements(const std::string &pdf)
{
    static const std::string kDo = " Do Q";
    std::vector<std::string> placements;
    for (size_t at = pdf.find("\nq "); at != std::string::npos;
         at = pdf.find("\nq ", at + 1))
    {
        const size_t end = pdf.find('\n', at + 1);
        if (end == std::string::npos)
        {
            break;
        }
        const std::string line = pdf.substr(at + 1, end - at - 1);
        if (tifftest::contains(line, " cm /Im") && line.size() > kDo.size() &&
            line.compare(line.size() - kDo.size(), kDo.size(), kDo) == 0)
        {
            placements.push_back(line);
        }
    }
    return placements;
}

/* Inflate the zlib stream @p data, which must hold at least @p size bytes,
 * by reading it back as the one strip of a Deflate TIFF written to
 * @p path: the unit tests do not link zlib themselves. */
inline std::optional<std::string> inflatePdfStream(const std::string &path,
                                                   const std::string &data,
                                                   uint32_t size)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, size);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE);
    std::string raw = data;
    const bool written =
        TIFFWriteRawStrip(tif, 0, raw.data(),
                          static_cast<tmsize_t>(raw.size())) >= 0;
    TIFFClose(tif);
    if (!written)
    {
        return std::nullopt;
    }
    tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    std::string inflated(size, '\0');
    const tmsize_t read = TIFFReadEncodedStrip(tif, 0, inflated.data(),
                                               static_cast<tmsize_t>(size));
    TIFFClose(tif);
    if (read != static_cast<tmsize_t>(size))
    {
        return std::nullopt;
    }
    return inflated;
}

/* Read the raw data of strip or tile @p index of @p path. */
inline std::string readRawStrile(const std::string &path, uint32_t index)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::string();
    }
    std::string raw(static_cast<size_t>(TIFFGetStrileByteCount(tif, index)),
                    '\0');
    const tmsize_t size = static_cast<tmsize_t>(raw.size());
    const tmsize_t read = TIFFIsTiled(tif)
                              ? TIFFReadRawTile(tif, index, raw.data(), size)
                              : TIFFReadRawStrip(tif, index, raw.data(), size);
    TIFFClose(tif);
    return read == size ? raw : std::string();
}

/* The usage line of tiff2pdf. */
inline const char *const kCliUsage = "usage:  tiff2pdf [options] input.tiff";

/* ------------------------------------------------------------------------
 * Input images written by the tests, their conversion, and what is read
 * back from the PDF.
 * ------------------------------------------------------------------------ */

/* The layout of a test image.  The samples are a fixed byte pattern. */
struct Img
{
    uint32_t width = 16;
    uint32_t length = 12;
    uint16_t bps = 8;
    uint16_t spp = 1;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint32_t tileWidth = 0; /* 0 for strips */
    uint32_t tileLength = 0;
    uint32_t rowsPerStrip = 0; /* 0 for a single strip */
    uint16_t compression = COMPRESSION_NONE;
    bool smooth = false; /* gentle gradients, for lossy compression */
};

using TagSetup = std::function<void(TIFF *)>;

inline size_t rowBytes(uint32_t width, uint16_t spp, uint16_t bps)
{
    return (static_cast<size_t>(width) * spp * bps + 7) / 8;
}

/* The contiguous, byte-aligned rows of @p image. */
inline std::vector<uint8_t> patternSamples(const Img &image)
{
    std::vector<uint8_t> data(rowBytes(image.width, image.spp, image.bps) *
                              image.length);
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = static_cast<uint8_t>(i * 7 + 3);
    }
    if (image.smooth)
    {
        /* For 8-bit samples only.  Each channel is a gradient of its own,
         * 20 above the previous one, and stays below 128, so that a changed
         * sign bit or channel order shows clearly. */
        for (size_t i = 0; i < data.size(); i++)
        {
            const size_t channel = i % image.spp;
            const size_t pixel = i / image.spp;
            data[i] = static_cast<uint8_t>(
                40 + 20 * channel + pixel % image.width + pixel / image.width);
        }
    }
    return data;
}

/* Write the current directory of @p tif, which must have been opened for
 * writing.  Separate planes are only supported for 8-bit strips, tiles only
 * for tile widths that fall on byte boundaries. */
inline testing::AssertionResult writeDirectoryImage(TIFF *tif, const Img &image,
                                                    const TagSetup &setup)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, image.bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, image.spp);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, image.planar);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression);
    if (setup)
    {
        setup(tif);
    }
    const std::vector<uint8_t> data = patternSamples(image);
    const size_t row = rowBytes(image.width, image.spp, image.bps);
    bool ok = true;
    if (image.tileWidth != 0)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tileWidth);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tileLength);
        const uint16_t planes =
            image.planar == PLANARCONFIG_SEPARATE ? image.spp : 1;
        const uint16_t perTile = static_cast<uint16_t>(image.spp / planes);
        const size_t tileRow = rowBytes(image.tileWidth, perTile, image.bps);
        uint32_t index = 0;
        for (uint16_t plane = 0; plane < planes; plane++)
        {
            for (uint32_t ty = 0; ty < image.length; ty += image.tileLength)
            {
                for (uint32_t tx = 0; tx < image.width; tx += image.tileWidth)
                {
                    std::vector<uint8_t> tile(tileRow * image.tileLength, 0);
                    for (uint32_t y = 0;
                         y < image.tileLength && ty + y < image.length; y++)
                    {
                        const uint8_t *src = data.data() + (ty + y) * row;
                        uint8_t *dst = tile.data() + y * tileRow;
                        if (planes == 1)
                        {
                            const size_t x0 =
                                rowBytes(tx, image.spp, image.bps);
                            std::copy_n(src + x0, std::min(tileRow, row - x0),
                                        dst);
                        }
                        else
                        {
                            for (uint32_t x = 0;
                                 x < image.tileWidth && tx + x < image.width;
                                 x++)
                            {
                                dst[x] = src[static_cast<size_t>(tx + x) *
                                                 image.spp +
                                             plane];
                            }
                        }
                    }
                    ok = ok && TIFFWriteEncodedTile(
                                   tif, index++, tile.data(),
                                   static_cast<tmsize_t>(tile.size())) >= 0;
                }
            }
        }
    }
    else
    {
        const uint32_t rps =
            image.rowsPerStrip != 0 ? image.rowsPerStrip : image.length;
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rps);
        uint32_t index = 0;
        const uint16_t planes =
            image.planar == PLANARCONFIG_SEPARATE ? image.spp : 1;
        for (uint16_t plane = 0; plane < planes; plane++)
        {
            for (uint32_t y0 = 0; y0 < image.length; y0 += rps)
            {
                const uint32_t rows = std::min(rps, image.length - y0);
                std::vector<uint8_t> strip;
                if (planes == 1)
                {
                    strip.assign(
                        data.begin() + static_cast<std::ptrdiff_t>(y0 * row),
                        data.begin() +
                            static_cast<std::ptrdiff_t>((y0 + rows) * row));
                }
                else
                {
                    std::vector<uint8_t> one(
                        static_cast<size_t>(rows) *
                        rowBytes(image.width, 1, image.bps));
                    for (size_t i = 0; i < one.size(); i++)
                    {
                        /* Only 8-bit planes hold the samples of the pattern;
                         * other depths are for images that are refused. */
                        one[i] = data[(y0 * row + i * image.spp + plane) %
                                      data.size()];
                    }
                    strip = std::move(one);
                }
                ok = ok && TIFFWriteEncodedStrip(
                               tif, index++, strip.data(),
                               static_cast<tmsize_t>(strip.size())) >= 0;
            }
        }
    }
    if (!ok)
    {
        return testing::AssertionFailure() << "cannot write image data";
    }
    return testing::AssertionSuccess();
}

/* A directory of a multi-page file. */
struct Page
{
    Img image;
    TagSetup setup;
};

inline testing::AssertionResult writePages(const std::string &path,
                                           const std::vector<Page> &pages)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    testing::AssertionResult result = testing::AssertionSuccess();
    for (const Page &page : pages)
    {
        result = writeDirectoryImage(tif, page.image, page.setup);
        if (result && TIFFWriteDirectory(tif) != 1)
        {
            result = testing::AssertionFailure() << "cannot write directory";
        }
        if (!result)
        {
            break;
        }
    }
    TIFFClose(tif);
    return result;
}

inline testing::AssertionResult writeImage(const std::string &path,
                                           const Img &image,
                                           const TagSetup &setup = TagSetup())
{
    return writePages(path, {{image, setup}});
}

/* One tiff2pdf run: the result and the PDF it left, if any. */
struct Conversion
{
    ToolResult result;
    std::string pdf;
};

/* Run tiff2pdf with @p options on @p input, writing to a scratch PDF. */
inline Conversion convert(tifftest::ScratchFiles &scratch,
                          const std::string &prefix,
                          const std::vector<std::string> &options,
                          const std::string &input)
{
    const std::string out = scratch.add(prefix + ".pdf");
    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(out);
    args.push_back(input);
    Conversion conversion;
    conversion.result = runTool("tiff2pdf", args);
    conversion.pdf = slurpFile(out);
    return conversion;
}

/* Write @p image and convert it, expecting success. */
inline Conversion convertImage(tifftest::ScratchFiles &scratch,
                               const std::string &prefix, const Img &image,
                               const std::vector<std::string> &options,
                               const TagSetup &setup = TagSetup())
{
    const std::string in = scratch.add(prefix + ".tiff");
    const testing::AssertionResult written = writeImage(in, image, setup);
    EXPECT_TRUE(written);
    Conversion conversion = convert(scratch, prefix, options, in);
    EXPECT_FALSE(conversion.result.signalled) << conversion.result.errors;
    return conversion;
}

/* Every text following @p key in @p pdf up to the next newline. */
inline std::vector<std::string> pdfValues(const std::string &pdf,
                                          const std::string &key)
{
    std::vector<std::string> values;
    for (size_t at = pdf.find(key); at != std::string::npos;
         at = pdf.find(key, at + 1))
    {
        const size_t begin = at + key.size();
        values.push_back(pdf.substr(begin, pdf.find('\n', begin) - begin));
    }
    return values;
}

inline std::string pdfValue(const std::string &pdf, const std::string &key)
{
    const std::vector<std::string> values = pdfValues(pdf, key);
    return values.empty() ? std::string("(absent)") : values.front();
}

/* The MediaBox of each page. */
inline std::vector<std::string> mediaBoxes(const std::string &pdf)
{
    return pdfValues(pdf, "/MediaBox ");
}

/* The data of the stream whose dictionary contains @p marker, or of the
 * stream of the object after it, without the trailing newline. */
inline std::string streamAfter(const std::string &pdf,
                               const std::string &marker)
{
    size_t at = pdf.find(marker);
    if (at == std::string::npos)
    {
        return "(absent)";
    }
    at = pdf.find("stream\n", at);
    const size_t end = pdf.find("\nendstream", at);
    if (at == std::string::npos || end == std::string::npos)
    {
        return "(absent)";
    }
    return pdf.substr(at + 7, end - at - 7);
}

/* The uncompressed data of every image XObject. */
inline std::vector<std::string> imageData(const std::string &pdf)
{
    std::vector<std::string> data = imageStreams(pdf);
    for (std::string &stream : data)
    {
        if (!stream.empty() && stream.back() == '\n')
        {
            stream.pop_back();
        }
    }
    return data;
}

inline std::string asString(const std::vector<uint8_t> &bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

/* -------------------------- image classes --------------------------- */

/* What the tool does to the samples of an image when it decodes it. */
enum class Convert
{
    None,
    DropAlpha,       /* the first three samples */
    AddInverseAlpha, /* each colour plus 255 - alpha, modulo 256 */
    FlipLabSigns     /* a* and b* from signed to offset binary */
};

inline std::vector<uint8_t> converted(const std::vector<uint8_t> &data,
                                      Convert conversion)
{
    if (conversion == Convert::None)
    {
        return data;
    }
    const size_t in = conversion == Convert::FlipLabSigns ? 3 : 4;
    std::vector<uint8_t> out(data.size() / in * 3);
    for (size_t p = 0; p < data.size() / in; p++)
    {
        for (size_t c = 0; c < 3; c++)
        {
            uint8_t value = data[p * in + c];
            if (conversion == Convert::AddInverseAlpha)
            {
                value = static_cast<uint8_t>(value + 255 - data[p * in + 3]);
            }
            else if (conversion == Convert::FlipLabSigns && c != 0)
            {
                value = static_cast<uint8_t>(value ^ 0x80);
            }
            out[p * 3 + c] = value;
        }
    }
    return out;
}

/* A palette whose entry i is (i, 255 - i, 3i), stored as 16-bit values
 * (scaled by 257) or as 8-bit ones. */
inline void setColorMap(TIFF *tif, uint16_t bps, uint16_t scale)
{
    const size_t count = static_cast<size_t>(1) << bps;
    std::vector<uint16_t> r(count);
    std::vector<uint16_t> g(count);
    std::vector<uint16_t> b(count);
    for (size_t i = 0; i < count; i++)
    {
        r[i] = static_cast<uint16_t>((i & 0xff) * scale);
        g[i] = static_cast<uint16_t>((255 - (i & 0xff)) * scale);
        b[i] = static_cast<uint16_t>(((i * 3) & 0xff) * scale);
    }
    TIFFSetField(tif, TIFFTAG_COLORMAP, r.data(), g.data(), b.data());
}

inline std::string paletteTable(uint16_t bps)
{
    std::string table;
    for (size_t i = 0; i < (static_cast<size_t>(1) << bps); i++)
    {
        table += static_cast<char>(i & 0xff);
        table += static_cast<char>(255 - (i & 0xff));
        table += static_cast<char>((i * 3) & 0xff);
    }
    return table;
}

/* Check the bilevel Group 4 stream by decoding it again. */
inline testing::AssertionResult g4Holds(tifftest::ScratchFiles &scratch,
                                        const std::string &prefix,
                                        const std::string &stream,
                                        const Img &image,
                                        const std::vector<uint8_t> &expected)
{
    const std::string path = scratch.add(prefix + "-g4.tiff");
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, image.length);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
    std::string raw = stream;
    const bool written =
        TIFFWriteRawStrip(tif, 0, raw.data(),
                          static_cast<tmsize_t>(raw.size())) >= 0;
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    std::vector<uint8_t> actual(expected.size());
    const tmsize_t read = TIFFReadEncodedStrip(
        tif, 0, actual.data(), static_cast<tmsize_t>(actual.size()));
    TIFFClose(tif);
    if (read != static_cast<tmsize_t>(actual.size()))
    {
        return testing::AssertionFailure() << "cannot decode the stream";
    }
    /* The bits past the image width are not defined. */
    const size_t row = rowBytes(image.width, 1, 1);
    for (size_t i = 0; i < actual.size(); i++)
    {
        const uint32_t tail = image.width % 8;
        const unsigned mask = (i % row == row - 1 && tail != 0)
                                  ? (0xffU << (8 - tail)) & 0xffU
                                  : 0xffU;
        if ((actual[i] & mask) != (expected[i] & mask))
        {
            return testing::AssertionFailure() << "byte " << i << " differs";
        }
    }
    return testing::AssertionSuccess();
}

/* -------------------------- colour metadata -------------------------- */

/* The numbers in a PDF array such as "[0.9505 1.0000 1.0891] ". */
inline std::vector<double> pdfNumbers(const std::string &text)
{
    std::istringstream in(text);
    std::vector<double> numbers;
    std::string word;
    while (in >> word)
    {
        const size_t begin = word.find_first_not_of('[');
        const size_t end = word.find_last_not_of(']');
        if (begin == std::string::npos || end == std::string::npos ||
            begin > end)
        {
            continue;
        }
        numbers.push_back(
            std::strtod(word.substr(begin, end - begin + 1).c_str(), nullptr));
    }
    return numbers;
}

inline Img rgbImage()
{
    Img image;
    image.photometric = PHOTOMETRIC_RGB;
    image.spp = 3;
    return image;
}

inline void associatedAlpha(TIFF *tif)
{
    const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
    TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
}

inline void unassociatedAlpha(TIFF *tif)
{
    const uint16_t extra = EXTRASAMPLE_UNASSALPHA;
    TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
}

} // namespace tiff2pdftool

#endif /* TOOL_TIFF2PDF_H */
