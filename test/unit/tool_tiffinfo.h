/*
 * Helpers shared by the files of the black-box tests of the tiffinfo
 * command-line tool (test_tool_tiffinfo*.cpp).
 */
#ifndef TIFF_TEST_TOOL_TIFFINFO_H
#define TIFF_TEST_TOOL_TIFFINFO_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_runner.h"

namespace tiffinfotool
{

using tifftest::ErrorCapture;
using tifftest::RawTiff;
using tifftest::ToolResult;

inline ToolResult runTiffinfo(const std::vector<std::string> &args)
{
    return tifftest::runTool("tiffinfo", args);
}

/* Removes the named file on destruction, so that each test cleans up its
 * input files even when an assertion fails. */
class TempFile
{
  public:
    explicit TempFile(std::string path) : path_(std::move(path)) {}
    ~TempFile() { (void)std::remove(path_.c_str()); }
    TempFile(const TempFile &) = delete;
    TempFile &operator=(const TempFile &) = delete;
    const std::string &path() const { return path_; }

  private:
    std::string path_;
};

struct TiffCloser
{
    void operator()(TIFF *tif) const
    {
        if (tif != nullptr)
        {
            TIFFClose(tif);
        }
    }
};
using TiffPtr = std::unique_ptr<TIFF, TiffCloser>;

/* Whether `line` occurs in `text` as a complete line. */
inline bool hasLine(const std::string &text, const std::string &line)
{
    const std::string padded = "\n" + text;
    return padded.find("\n" + line + "\n") != std::string::npos;
}

/* Expect each of `lines` to occur as a complete line, in the given order. */
inline void expectLinesInOrder(const std::string &text,
                               const std::vector<std::string> &lines)
{
    const std::string padded = "\n" + text;
    size_t pos = 0;
    for (const std::string &line : lines)
    {
        const std::string needle = "\n" + line + "\n";
        const size_t at = padded.find(needle, pos);
        EXPECT_NE(at, std::string::npos)
            << "complete line not found in order: \"" << line << "\"\noutput:\n"
            << text;
        if (at == std::string::npos)
        {
            return;
        }
        pos = at + 1;
    }
}

/* Expect each of `pieces` to occur as a substring, in the given order. */
inline void expectInOrder(const std::string &text,
                          const std::vector<std::string> &pieces)
{
    size_t pos = 0;
    for (const std::string &piece : pieces)
    {
        const size_t at = text.find(piece, pos);
        EXPECT_NE(at, std::string::npos)
            << "substring not found in order: \"" << piece << "\"\noutput:\n"
            << text;
        if (at == std::string::npos)
        {
            return;
        }
        pos = at + piece.size();
    }
}

inline size_t countOf(const std::string &text, const std::string &piece)
{
    size_t count = 0;
    for (size_t pos = text.find(piece); pos != std::string::npos;
         pos = text.find(piece, pos + piece.size()))
    {
        count++;
    }
    return count;
}

/* Set the tags of an 8-bit single-sample greyscale image. */
inline void setGreyFields(TIFF *tif, uint32_t width, uint32_t length,
                          uint32_t rowsPerStrip)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, uint16_t{8}), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, uint16_t{1}), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                           uint16_t{PHOTOMETRIC_MINISBLACK}),
              1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_COMPRESSION, uint16_t{COMPRESSION_NONE}), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, uint16_t{PLANARCONFIG_CONTIG}),
        1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
}

/*
 * Write a width x length 8-bit greyscale image, one byte per pixel.
 * `extra` may set further fields before the pixel data is written.
 */
inline void writeGreyFile(const std::string &path, uint32_t width,
                          uint32_t length, uint32_t rowsPerStrip,
                          const std::vector<uint8_t> &pixels,
                          const std::function<void(TIFF *)> &extra = nullptr)
{
    ASSERT_EQ(pixels.size(), size_t{width} * length);
    ErrorCapture cap;
    TiffPtr tif(TIFFOpenExt(path.c_str(), "w", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        setGreyFields(tif.get(), width, length, rowsPerStrip));
    if (extra)
    {
        extra(tif.get());
    }
    std::vector<uint8_t> row(width);
    for (uint32_t y = 0; y < length; y++)
    {
        std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(y) * width,
                    width, row.begin());
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1);
    }
    tif.reset();
    EXPECT_TRUE(cap.errors().empty());
}

/* Write arbitrary bytes (a RawTiff image, or a non-TIFF file). */
inline void writeBytes(const std::string &path,
                       const std::vector<uint8_t> &bytes)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.good());
    out.write(reinterpret_cast<const char *>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.close();
    ASSERT_FALSE(out.fail());
}

/* Write a two-pixel-wide SubIFD below a four-pixel-wide main directory,
 * uncompressed, so that no codec need be configured. */
inline void writeSubIfdFile(const std::string &path)
{
    ErrorCapture cap;
    TiffPtr tif(TIFFOpenExt(path.c_str(), "w", cap.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), 4, 1, 1));
    uint64_t subOffsets[1] = {0};
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SUBIFD, uint16_t{1}, subOffsets),
              1);
    uint8_t mainPixels[4] = {1, 2, 3, 4};
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, mainPixels, 4), 4);
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    /* The next directory written becomes the SubIFD, and the library
     * patches the main directory's SubIFD offset. */
    ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), 2, 1, 1));
    uint8_t subPixels[2] = {9, 8};
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, subPixels, 2), 2);
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    EXPECT_TRUE(cap.errors().empty());
}

/* The layout of an image which addImage() assembles. */
struct Layout
{
    uint32_t width = 4;
    uint32_t length = 2;
    uint16_t bps = 8;
    uint16_t spp = 1;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint32_t tileWidth = 0; /* 0 for strips */
    uint32_t tileLength = 0;
    uint32_t rowsPerStrip = 0; /* 0 for the whole image */
    uint16_t compression = COMPRESSION_NONE;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t fillOrder = 0; /* 0 for no FillOrder tag */
};

using Bytes = std::vector<uint8_t>;

/* A chunk whose offset addImage() puts far past the end of the file, so
 * that reading its `size` bytes fails. */
inline Bytes missingChunk(size_t size) { return Bytes(size, 0); }

/* A little-endian SHORT or LONG entry with any number of values. */
inline RawTiff::Entry arrayEntry(uint16_t tag, uint16_t type,
                                 const std::vector<uint32_t> &values)
{
    const size_t width = type == TIFF_SHORT ? 2 : 4;
    Bytes bytes(values.size() * width);
    for (size_t i = 0; i < values.size(); i++)
    {
        for (size_t b = 0; b < width; b++)
        {
            bytes[i * width + b] =
                static_cast<uint8_t>((values[i] >> (8 * b)) & 0xFFU);
        }
    }
    return RawTiff::entryRaw(tag, type, values.size(), bytes);
}

/*
 * Append to `raw`, which must be little-endian ClassicTIFF, the strips or
 * tiles `chunks` and a directory describing them.  The chunks whose index
 * is in `missing` are not stored: see missingChunk().  `extra` entries
 * are added to the directory.  Returns the directory's offset.
 */
inline uint64_t addImage(RawTiff &raw, const Layout &layout,
                         const std::vector<Bytes> &chunks,
                         const std::vector<size_t> &missing = {},
                         const std::vector<RawTiff::Entry> &extra = {},
                         const RawTiff::IfdOptions &options = {})
{
    std::vector<uint32_t> offsets(chunks.size());
    std::vector<uint32_t> counts(chunks.size());
    for (size_t i = 0; i < chunks.size(); i++)
    {
        counts[i] = static_cast<uint32_t>(chunks[i].size());
        if (std::find(missing.begin(), missing.end(), i) != missing.end())
        {
            offsets[i] = 1000000U + static_cast<uint32_t>(i);
        }
        else
        {
            offsets[i] = static_cast<uint32_t>(
                raw.addData(chunks[i].data(), chunks[i].size()));
        }
    }
    const bool tiled = layout.tileWidth != 0;
    const std::vector<RawTiff::Entry> common = {
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {layout.width}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {layout.length}),
        arrayEntry(TIFFTAG_BITSPERSAMPLE, TIFF_SHORT,
                   std::vector<uint32_t>(layout.spp, layout.bps)),
        raw.entryShort(TIFFTAG_COMPRESSION, {layout.compression}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {layout.photometric}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {layout.spp}),
        raw.entryShort(TIFFTAG_PLANARCONFIG, {layout.planar}),
        arrayEntry(tiled ? TIFFTAG_TILEOFFSETS : TIFFTAG_STRIPOFFSETS,
                   TIFF_LONG, offsets),
        arrayEntry(tiled ? TIFFTAG_TILEBYTECOUNTS : TIFFTAG_STRIPBYTECOUNTS,
                   TIFF_LONG, counts),
    };
    const std::vector<RawTiff::Entry> size =
        tiled ? std::vector<RawTiff::Entry>{raw.entryLong(TIFFTAG_TILEWIDTH,
                                                          {layout.tileWidth}),
                                            raw.entryLong(TIFFTAG_TILELENGTH,
                                                          {layout.tileLength})}
              : std::vector<RawTiff::Entry>{raw.entryLong(
                    TIFFTAG_ROWSPERSTRIP,
                    {layout.rowsPerStrip != 0 ? layout.rowsPerStrip
                                              : layout.length})};
    std::vector<RawTiff::Entry> samples;
    if (layout.spp > 1 && layout.photometric == PHOTOMETRIC_MINISBLACK)
    {
        samples = {arrayEntry(TIFFTAG_EXTRASAMPLES, TIFF_SHORT,
                              std::vector<uint32_t>(layout.spp - 1U, 0))};
    }
    std::vector<RawTiff::Entry> fill;
    if (layout.fillOrder != 0)
    {
        fill = {raw.entryShort(TIFFTAG_FILLORDER, {layout.fillOrder})};
    }
    std::vector<RawTiff::Entry> entries(common.size() + size.size() +
                                        samples.size() + fill.size() +
                                        extra.size());
    auto next = std::copy(common.begin(), common.end(), entries.begin());
    const std::vector<RawTiff::Entry> *const parts[] = {&size, &samples, &fill,
                                                        &extra};
    for (const auto *part : parts)
    {
        next = std::copy(part->begin(), part->end(), next);
    }
    return raw.addIfd(entries, options);
}

/* Write a file holding the one image. */
inline void writeImage(const std::string &path, const Layout &layout,
                       const std::vector<Bytes> &chunks,
                       const std::vector<size_t> &missing = {})
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    addImage(raw, layout, chunks, missing);
    writeBytes(path, raw.bytes());
}

/*
 * What `options` add to the listing of the first directory of `path`: the
 * data dump, which follows the listing.  `-0` selects the directory, so
 * that no banner or blank line surrounds it.
 */
inline std::string dumpOf(const std::vector<std::string> &options,
                          const std::string &path, ToolResult *result = nullptr)
{
    const ToolResult listing = runTiffinfo({"-0", path});
    std::vector<std::string> args = {"-0"};
    args.insert(args.end(), options.begin(), options.end());
    args.push_back(path);
    const ToolResult dumped = runTiffinfo(args);
    if (result != nullptr)
    {
        *result = dumped;
    }
    if (listing.output.empty() ||
        dumped.output.compare(0, listing.output.size(), listing.output) != 0)
    {
        ADD_FAILURE() << "the output does not begin with the listing:\n"
                      << dumped.output << dumped.errors;
        return std::string();
    }
    return dumped.output.substr(listing.output.size());
}

/* The usage text which follows the library's version. */
inline std::string usageText()
{
    return std::string(TIFFGetVersion()) +
           "\n\n"
           "Display information about TIFF files\n\n"
           "usage: tiffinfo [options] input...\n"
           "where options are:\n"
           " -D\t\tread data\n"
           " -i\t\tignore read errors\n"
           " -c\t\tdisplay data for grey/color response curve or colormap\n"
           " -d\t\tdisplay raw/decoded image data\n"
           " -f lsb2msb\tforce lsb-to-msb FillOrder for input\n"
           " -f msb2lsb\tforce msb-to-lsb FillOrder for input\n"
           " -h\t\tdisplay this help and exit\n"
           " -j\t\tshow JPEG tables\n"
           " -o offset\tdisplay only the directory at offset\n"
           " -r\t\tread/display raw image data instead of decoded data\n"
           " -s\t\tdisplay strip offsets and byte counts\n"
           " -w\t\tdisplay raw data in words rather than bytes\n"
           " -z\t\tenable strip chopping\n"
           " -A size\tset the cumulative checked allocation limit per TIFF in "
           "MiB\n"
           " -M size\tset the memory allocation limit in MiB. 0 to disable "
           "limit\n"
           " -<number>\tdisplay only directory <number> (the first is 0)\n"
           " -W\t\twarn about unknown tags\n";
}

} // namespace tiffinfotool

#endif /* TIFF_TEST_TOOL_TIFFINFO_H */
