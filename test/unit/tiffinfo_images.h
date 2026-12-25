/*
 * Assembly of small images for the tiffinfo tests, both those which run the
 * program (tool_tiffinfo.h) and the in-process ones
 * (tiffinfo_internals.h).
 */
#ifndef TIFF_TEST_TIFFINFO_IMAGES_H
#define TIFF_TEST_TIFFINFO_IMAGES_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "raw_tiff.h"
#include "tiffio.h"

namespace tiffinfoimages
{

using tifftest::RawTiff;

/* A compression scheme which no build decodes, so that only the raw data
 * can be read and the bytes of a strip or tile may be anything. */
constexpr uint16_t kOpaque = 60000;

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

} // namespace tiffinfoimages

#endif /* TIFF_TEST_TIFFINFO_IMAGES_H */
