/*
 * Helpers shared by the files of the black-box tests of the tiffcmp
 * command-line tool (test_tool_tiffcmp_*.cpp).
 *
 * The inputs are built with RawTiff as little-endian ClassicTIFF files, so
 * that each holds exactly the tags which a test gives it, whatever codecs
 * the build has and whatever the host's byte order.
 */
#ifndef TIFF_TEST_TOOL_TIFFCMP_H
#define TIFF_TEST_TOOL_TIFFCMP_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

namespace tiffcmptool
{

using tifftest::RawTiff;
using tifftest::ToolResult;
using Bytes = std::vector<uint8_t>;
using Entry = RawTiff::Entry;

/* Makes the entries of the files; only its byte order and variant are used
 * by the entry makers. */
inline const RawTiff &maker()
{
    static const RawTiff raw(RawTiff::ByteOrder::little,
                             RawTiff::Variant::classic);
    return raw;
}

/* The values as little-endian bytes, @p width bytes each. */
inline Bytes littleEndian(const std::vector<uint32_t> &values, size_t width)
{
    Bytes bytes(values.size() * width);
    for (size_t i = 0; i < values.size(); i++)
    {
        for (size_t b = 0; b < width; b++)
        {
            bytes[i * width + b] = static_cast<uint8_t>(values[i] >> (8 * b));
        }
    }
    return bytes;
}

inline Bytes le16(std::initializer_list<uint32_t> values)
{
    return littleEndian(values, 2);
}

inline Bytes le32(std::initializer_list<uint32_t> values)
{
    return littleEndian(values, 4);
}

/* The bit patterns of @p values as little-endian bytes. */
inline Bytes leFloat(std::initializer_list<float> values)
{
    std::vector<uint32_t> patterns(values.size());
    size_t i = 0;
    for (const float value : values)
    {
        std::memcpy(&patterns[i++], &value, sizeof(value));
    }
    return littleEndian(patterns, 4);
}

/* A SHORT or LONG entry with any number of values. */
inline Entry arrayEntry(uint16_t tag, TIFFDataType type,
                        const std::vector<uint32_t> &values)
{
    const size_t width = type == TIFF_SHORT ? 2 : 4;
    return RawTiff::entryRaw(tag, static_cast<uint16_t>(type), values.size(),
                             littleEndian(values, width));
}

inline Entry shortEntry(uint16_t tag, std::initializer_list<uint16_t> values)
{
    return maker().entryShort(tag, values);
}

inline Entry longEntry(uint16_t tag, std::initializer_list<uint32_t> values)
{
    return maker().entryLong(tag, values);
}

inline Entry asciiEntry(uint16_t tag, const std::string &text)
{
    return maker().entryAscii(tag, text);
}

inline Entry rationalEntry(uint16_t tag, uint32_t numerator,
                           uint32_t denominator = 1)
{
    return maker().entryRational(tag, numerator, denominator);
}

/* One image of a file. */
struct Image
{
    uint32_t width = 4;
    uint32_t length = 2;
    uint16_t bits = 8;
    uint16_t samples = 1;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint16_t format = 0;       /* SampleFormat; 0 leaves the tag out */
    uint32_t rowsPerStrip = 0; /* 0 means the whole image */
    bool tiled = false;        /* one tile of width by length */
    int badStrip = -1; /* this strip's offset is past the end of the file */
    /* The strips' bytes, one after another; zeros when empty. */
    Bytes data;
    /* Entries added to, or replacing, those made from the members above. */
    std::vector<Entry> entries;
    /* Tags left out of the directory. */
    std::vector<uint16_t> omit;
};

/* The bytes of one row of one strip of @p image. */
inline size_t rowBytes(const Image &image)
{
    const size_t samples =
        image.planar == PLANARCONFIG_SEPARATE ? 1 : image.samples;
    return (size_t{image.width} * samples * image.bits + 7) / 8;
}

/* The bytes of all the strips of @p image. */
inline size_t imageBytes(const Image &image)
{
    const size_t planes =
        image.planar == PLANARCONFIG_SEPARATE ? image.samples : 1;
    return planes * rowBytes(image) * image.length;
}

/* Append @p image to @p raw as the next directory. */
inline void addImage(RawTiff &raw, const Image &image)
{
    const uint32_t rows =
        image.rowsPerStrip != 0 ? image.rowsPerStrip : image.length;
    const size_t planes =
        image.planar == PLANARCONFIG_SEPARATE ? image.samples : 1;
    const size_t perPlane = (image.length + rows - 1) / rows;
    /* Where data is given, its size sets that of the strips. */
    const size_t total =
        image.data.empty() ? imageBytes(image) : image.data.size();
    const Bytes data = image.data.empty() ? Bytes(total) : image.data;
    const size_t strips = planes * perPlane;
    const size_t stripSize = total / strips;
    std::vector<uint32_t> offsets(strips);
    std::vector<uint32_t> counts(strips);
    for (size_t i = 0; i < strips; i++)
    {
        offsets[i] = static_cast<uint32_t>(
            raw.addData(data.data() + i * stripSize, stripSize));
        counts[i] = static_cast<uint32_t>(stripSize);
    }
    if (image.badStrip >= 0)
    {
        offsets[static_cast<size_t>(image.badStrip)] = 0x7ffffff0U;
    }

    std::map<uint16_t, Entry> tags;
    const auto put = [&tags](const Entry &entry) { tags[entry.tag] = entry; };
    put(longEntry(TIFFTAG_IMAGEWIDTH, {image.width}));
    put(longEntry(TIFFTAG_IMAGELENGTH, {image.length}));
    put(arrayEntry(TIFFTAG_BITSPERSAMPLE, TIFF_SHORT,
                   std::vector<uint32_t>(image.samples, image.bits)));
    put(shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}));
    put(shortEntry(TIFFTAG_PHOTOMETRIC, {image.photometric}));
    put(shortEntry(TIFFTAG_SAMPLESPERPIXEL, {image.samples}));
    put(shortEntry(TIFFTAG_PLANARCONFIG, {image.planar}));
    if (image.format != 0)
    {
        put(arrayEntry(TIFFTAG_SAMPLEFORMAT, TIFF_SHORT,
                       std::vector<uint32_t>(image.samples, image.format)));
    }
    if (image.tiled)
    {
        put(longEntry(TIFFTAG_TILEWIDTH, {image.width}));
        put(longEntry(TIFFTAG_TILELENGTH, {image.length}));
        put(arrayEntry(TIFFTAG_TILEOFFSETS, TIFF_LONG, offsets));
        put(arrayEntry(TIFFTAG_TILEBYTECOUNTS, TIFF_LONG, counts));
    }
    else
    {
        put(longEntry(TIFFTAG_ROWSPERSTRIP, {rows}));
        put(arrayEntry(TIFFTAG_STRIPOFFSETS, TIFF_LONG, offsets));
        put(arrayEntry(TIFFTAG_STRIPBYTECOUNTS, TIFF_LONG, counts));
    }
    for (const Entry &entry : image.entries)
    {
        put(entry);
    }
    for (const uint16_t tag : image.omit)
    {
        tags.erase(tag);
    }
    std::vector<Entry> directory(tags.size());
    std::transform(tags.begin(), tags.end(), directory.begin(),
                   [](const auto &tag) { return tag.second; });
    raw.addIfd(std::move(directory));
}

/* The bytes of a file holding @p images. */
inline Bytes fileBytes(const std::vector<Image> &images)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    for (const Image &image : images)
    {
        addImage(raw, image);
    }
    return raw.bytes();
}

inline void writeBytes(const std::string &path, const Bytes &bytes)
{
    ASSERT_TRUE(
        tifftest::writeTextFile(path, std::string(bytes.begin(), bytes.end())))
        << path;
}

/* The two files of one test, removed when it ends.  Their names carry the
 * suite and test name, so that no two tests share one. */
class Pair
{
  public:
    Pair() : a(scratch_.add(name("a"))), b(scratch_.add(name("b"))) {}

    /* Write @p first to a and @p second to b. */
    void write(const std::vector<Image> &first,
               const std::vector<Image> &second) const
    {
        writeBytes(a, fileBytes(first));
        writeBytes(b, fileBytes(second));
    }

    /* Run tiffcmp with @p options on the two files. */
    ToolResult run(const std::vector<std::string> &options = {}) const
    {
        std::vector<std::string> args(options.size() + 2);
        std::copy(options.begin(), options.end(), args.begin());
        args[options.size()] = a;
        args[options.size() + 1] = b;
        return tifftest::runTool("tiffcmp", args);
    }

    /* Write the two files and run tiffcmp on them. */
    ToolResult compare(const std::vector<Image> &first,
                       const std::vector<Image> &second,
                       const std::vector<std::string> &options = {}) const
    {
        write(first, second);
        return run(options);
    }

  private:
    static std::string name(const char *which)
    {
        const testing::TestInfo *info =
            testing::UnitTest::GetInstance()->current_test_info();
        std::string test =
            std::string(info->test_suite_name()) + "_" + info->name();
        /* A parameterized test's names hold slashes. */
        std::replace(test.begin(), test.end(), '/', '_');
        return "tool_tiffcmp_" + test + "_" + which + ".tif";
    }

    tifftest::ScratchFiles scratch_;

  public:
    const std::string a;
    const std::string b;
};

/* The whole of a run: the exit status and both streams. */
inline testing::AssertionResult says(const ToolResult &result, int exitCode,
                                     const std::string &output = "",
                                     const std::string &errors = "")
{
    if (result.signalled || result.exitCode != exitCode ||
        result.output != output || result.errors != errors)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n--- stdout ---\n"
               << output << "\n--- stderr ---\n"
               << errors << "\n=== got "
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

/* The exit status and the whole of standard output, and a part of standard
 * error: for a run in which the library reports, in text which is not the
 * tool's. */
inline testing::AssertionResult reports(const ToolResult &result, int exitCode,
                                        const std::string &output,
                                        const std::string &errorPart)
{
    if (result.signalled || result.exitCode != exitCode ||
        result.output != output ||
        !tifftest::contains(result.errors, errorPart))
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n--- stdout ---\n"
               << output << "\n--- stderr containing ---\n"
               << errorPart << "\n=== got "
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

/* The line tiffcmp prints for a differing sample, with the values as it
 * formats them. */
inline std::string differs(uint32_t row, uint32_t pixel, unsigned sample,
                           const std::string &first, const std::string &second)
{
    return "Scanline " + std::to_string(row) + ", pixel " +
           std::to_string(pixel) + ", sample " + std::to_string(sample) + ": " +
           first + " " + second + "\n";
}

} // namespace tiffcmptool

#endif /* TIFF_TEST_TOOL_TIFFCMP_H */
