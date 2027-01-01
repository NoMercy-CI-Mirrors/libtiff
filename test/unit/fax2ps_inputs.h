/*
 * The fax TIFF inputs of the tests of fax2ps.  Both the child-process tests
 * and the in-process tests can include this header.
 *
 * Each image is a hand-built little-endian TIFF (tool_inputs.h) whose strips
 * hold fax data: code words of ITU-T T.4 and T.6 (fax2tiff_inputs.h), or a
 * strip which the library writes for stated rows.
 */
#ifndef TIFF_TEST_FAX2PS_INPUTS_H
#define TIFF_TEST_FAX2PS_INPUTS_H

#ifdef _WIN32
/* tif_config.h lets tiffio.h include windows.h, which is to define no min or
 * max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "fax2tiff_inputs.h"
#include "tiff.h"
#include "tool_inputs.h"

namespace fax2psinputs
{

using fax2tifftool::Rows;
using toolinputs::Bytes;
using toolinputs::Image;

/* The strips of @p strips one after another, each padded with zero bytes to
 * the length of the longest, as addImage() divides the data evenly.  The
 * padding follows the last row of a strip, which the decoder does not
 * read. */
inline Bytes padded(const std::vector<Bytes> &strips)
{
    size_t longest = 0;
    for (const Bytes &strip : strips)
    {
        longest = std::max(longest, strip.size());
    }
    Bytes data(longest * strips.size(), 0);
    for (size_t i = 0; i < strips.size(); i++)
    {
        std::copy(strips[i].begin(), strips[i].end(),
                  data.begin() + static_cast<std::ptrdiff_t>(i * longest));
    }
    return data;
}

/* A white-is-zero fax image of @p width by @p length whose strips are
 * @p strips, of @p compression, at 72 by 72 pixels per inch, so that one
 * pixel is one PostScript point.  All strips hold the same number of
 * rows. */
inline Image faxImage(uint32_t width, uint32_t length,
                      const std::vector<Bytes> &strips,
                      uint16_t compression = COMPRESSION_CCITTFAX3)
{
    using namespace toolinputs;
    Image image;
    image.width = width;
    image.length = length;
    image.bits = 1;
    image.photometric = PHOTOMETRIC_MINISWHITE;
    image.rowsPerStrip = length / static_cast<uint32_t>(strips.size());
    image.data = padded(strips);
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {compression}),
                     rationalEntry(TIFFTAG_XRESOLUTION, 72),
                     rationalEntry(TIFFTAG_YRESOLUTION, 72)};
    return image;
}

/* Add the resolutions @p x and @p y, each a numerator over a denominator, in
 * place of those of faxImage(). */
inline Image withResolution(Image image, uint32_t x, uint32_t xDenominator,
                            uint32_t y, uint32_t yDenominator)
{
    using namespace toolinputs;
    image.entries.push_back(
        rationalEntry(TIFFTAG_XRESOLUTION, x, xDenominator));
    image.entries.push_back(
        rationalEntry(TIFFTAG_YRESOLUTION, y, yDenominator));
    return image;
}

inline Image withoutResolution(Image image)
{
    image.omit = {TIFFTAG_XRESOLUTION, TIFFTAG_YRESOLUTION};
    return image;
}

inline Image withShort(Image image, uint16_t tag, uint16_t value)
{
    image.entries.push_back(toolinputs::shortEntry(tag, {value}));
    return image;
}

/* The PageNumber tag, @p page of @p total. */
inline Image withPageNumber(Image image, uint16_t page, uint16_t total)
{
    image.entries.push_back(
        toolinputs::shortEntry(TIFFTAG_PAGENUMBER, {page, total}));
    return image;
}

/* One strip of modified Huffman data, each row's code words padded to a
 * byte, as TIFF Compression 2 holds it. */
inline Bytes rleStrip(const std::vector<std::string> &rows)
{
    Bytes bytes;
    size_t size = 0;
    for (const std::string &row : rows)
    {
        size += (row.size() + 7) / 8;
    }
    bytes = Bytes(size, 0);
    size_t at = 0;
    for (const std::string &row : rows)
    {
        const Bytes packed = fax2tifftool::packBits(row);
        std::copy(packed.begin(), packed.end(),
                  bytes.begin() + static_cast<std::ptrdiff_t>(at));
        at += packed.size();
    }
    return bytes;
}

/* 16 by 3 pixels: a white row, fax2tiff_inputs.h's kBarRow (four white, eight
 * black, four white) and a black row, as a one-dimensional Group 3 strip. */
inline Image handPage() { return faxImage(16, 3, {fax2tifftool::handG3()}); }

/* Three kBarRow rows. */
inline Image barPage()
{
    using fax2tifftool::kBarCodes;
    return faxImage(16, 3,
                    {fax2tifftool::packBits(fax2tifftool::g3Lines(
                        {kBarCodes, kBarCodes, kBarCodes}))});
}

/* Three black rows. */
inline Image blackPage()
{
    using fax2tifftool::kBlackCodes;
    return faxImage(16, 3,
                    {fax2tifftool::packBits(fax2tifftool::g3Lines(
                        {kBlackCodes, kBlackCodes, kBlackCodes}))});
}

/* A one-dimensional Group 3 strip of @p rows, all of one width, as the
 * library writes it. */
inline Image encodedPage(const Rows &rows)
{
    return faxImage(static_cast<uint32_t>(rows.front().size()),
                    static_cast<uint32_t>(rows.size()),
                    {fax2tifftool::libraryStream(rows, {})});
}

} // namespace fax2psinputs

#endif /* TIFF_TEST_FAX2PS_INPUTS_H */
