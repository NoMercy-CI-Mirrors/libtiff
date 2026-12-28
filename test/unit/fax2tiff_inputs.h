/*
 * The raw fax inputs of the tests of fax2tiff.  Both the child-process tests
 * and the in-process tests can include this header.
 *
 * A row of pixels is a string of '.' (white) and '#' (black).  A stream of
 * code words is written as a string of '0' and '1', in the order in which the
 * decoder takes the bits, and packed with the first bit in the most
 * significant bit of the first byte: the order which fax2tiff reads with
 * "-M".  reverseEachByte() gives the same stream as the default, "-L", reads
 * it.
 *
 * The code words are those of ITU-T T.4 and T.6, so that the few short rows
 * below do not depend on the library's encoder.  libraryStream() gives the
 * strip which the library writes for any other rows.
 */
#ifndef TIFF_TEST_FAX2TIFF_INPUTS_H
#define TIFF_TEST_FAX2TIFF_INPUTS_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "tiff_test_support.h"
#include "tiffio.h"

namespace fax2tifftool
{

using Bytes = std::vector<uint8_t>;
using Rows = std::vector<std::string>;

/* The rows to which the decoder reads on when it loses its place: the
 * library's EOF_REACHED_COUNT_THRESHOLD (libtiff/tif_fax3.c), at which it
 * gives up.  A build of the library may set another. */
inline constexpr uint32_t kRecoveryLimit = 8192U;

/* Rows of 16 pixels. */
inline constexpr char kWhiteRow[] = "................";
inline constexpr char kBarRow[] = "....########....";
inline constexpr char kBlackRow[] = "################";
inline constexpr char kShiftedRow[] = ".....########...";

/* The end of line code word, and the one-dimensional code words of the rows
 * above: white 16; white 4, black 8, white 4; white 0, black 16. */
inline constexpr char kEol[] = "000000000001";
inline constexpr char kWhiteCodes[] = "101010";
inline constexpr char kBarCodes[] = "1011"
                                    "000101"
                                    "1011";
inline constexpr char kBlackCodes[] = "00110101"
                                      "0000010111";

/* The three rows of the hand-written streams. */
inline Rows handRows() { return {kWhiteRow, kBarRow, kBlackRow}; }

/* Horizontal mode with a white and a black run of no pixels, again and again:
 * the decoder gives up on the row when its array of runs is full.  In a row of
 * one-dimensional code words such a pair is dropped instead. */
inline std::string endlessRuns()
{
    std::string bits;
    for (int i = 0; i < 100; i++)
    {
        bits += "001"         /* horizontal mode */
                "00110101"    /* white 0 */
                "0000110111"; /* black 0 */
    }
    return bits;
}

/* The lines of a two-dimensional Group 3 stream, each after its tag bit, for
 * g3Lines(): a line of one-dimensional codes, and a line which fails. */
inline std::string good2DLine(const char *codes)
{
    return std::string("1") + codes;
}
inline std::string failing2DLine() { return "0" + endlessRuns(); }

/* The bytes of @p bits, the last byte padded with zeros. */
inline Bytes packBits(const std::string &bits)
{
    Bytes bytes((bits.size() + 7) / 8, 0);
    for (size_t i = 0; i < bits.size(); i++)
    {
        if (bits[i] == '1')
        {
            bytes[i / 8] =
                static_cast<uint8_t>(bytes[i / 8] | (0x80 >> (i % 8)));
        }
    }
    return bytes;
}

/* @p bytes with the order of the bits of each byte reversed. */
inline Bytes reverseEachByte(const Bytes &bytes)
{
    Bytes reversed(bytes.size());
    for (size_t i = 0; i < bytes.size(); i++)
    {
        unsigned value = 0;
        for (unsigned bit = 0; bit < 8; bit++)
        {
            value |= ((bytes[i] >> bit) & 1U) << (7 - bit);
        }
        reversed[i] = static_cast<uint8_t>(value);
    }
    return reversed;
}

/* A one-dimensional stream: each line's code words after an EOL. */
inline std::string g3Lines(const std::vector<std::string> &lines)
{
    std::string bits;
    for (const std::string &line : lines)
    {
        bits += kEol + line;
    }
    return bits;
}

/* The same with zero fill bits before each EOL, so that it ends at a byte
 * boundary. */
inline std::string g3AlignedLines(const std::vector<std::string> &lines)
{
    std::string bits;
    for (const std::string &line : lines)
    {
        bits +=
            std::string((8 - (bits.size() + sizeof(kEol) - 1) % 8) % 8, '0');
        bits += kEol + line;
    }
    return bits;
}

/* handRows() as a one-dimensional Group 3 stream with EOLs. */
inline Bytes handG3()
{
    return packBits(g3Lines({kWhiteCodes, kBarCodes, kBlackCodes}));
}

/* handRows() as code words alone, with no EOL. */
inline Bytes handG3WithoutEol()
{
    return packBits(std::string(kWhiteCodes) + kBarCodes + kBlackCodes);
}

/* The rows kBarRow, kBarRow and kShiftedRow in two-dimensional Group 3: a
 * one-dimensional line, then three V0 codes, then VR1, VR1, V0.  After each
 * EOL the tag bit says which: 1 for one-dimensional. */
inline Bytes handG32D()
{
    return packBits(std::string(kEol) + "1" + kBarCodes + kEol + "0" + "111" +
                    kEol + "0" +
                    "011"
                    "011"
                    "1");
}

/* The same rows in Group 4, coded against a white line first: horizontal
 * (001) with white 4 and black 8, then V0; V0 V0 V0; VR1 VR1 V0; EOFB. */
inline Bytes handG4()
{
    return packBits("001"
                    "1011"
                    "000101"
                    "1"
                    "111"
                    "011"
                    "011"
                    "1" +
                    std::string(kEol) + kEol);
}

/* The rows of handG32D() and handG4(). */
inline Rows handRows2D() { return {kBarRow, kBarRow, kShiftedRow}; }

/* The pixels of @p rows as the decoded scanlines of an image hold them: black
 * is 1, the first pixel in the most significant bit, each row padded to a
 * byte. */
inline Bytes pixelBytes(const Rows &rows)
{
    std::string bits;
    for (const std::string &row : rows)
    {
        for (const char pixel : row)
        {
            bits += pixel == '#' ? '1' : '0';
        }
        bits += std::string((8 - row.size() % 8) % 8, '0');
    }
    return packBits(bits);
}

/* Four rows of kBarRow, whose stream ends at a byte boundary, then four fill
 * bits and an EOL with no row after it: the decoder gives up on a fifth
 * row. */
inline Bytes barsThenALoneEol()
{
    return packBits(g3Lines({kBarCodes, kBarCodes, kBarCodes, kBarCodes}) +
                    "0000" + kEol);
}

/* handG3() followed by four zero bytes. */
inline Bytes handG3Padded()
{
    const Bytes page = handG3();
    Bytes padded(page.size() + 4, 0);
    std::copy(page.begin(), page.end(), padded.begin());
    return padded;
}

/* How libraryStream() codes its rows. */
struct Scheme
{
    uint16_t compression = COMPRESSION_CCITTFAX3;
    uint32_t options = 0; /* Group3Options; Group 4 has none */
    int faxMode = FAXMODE_CLASSF;
    uint16_t fillOrder = FILLORDER_MSB2LSB;
};

/* The one strip which the library writes for @p rows, all of one width;
 * empty when it cannot write it, as in a build without the codec. */
inline Bytes libraryStream(const Rows &rows, const Scheme &scheme)
{
    if (rows.empty() || !TIFFIsCODECConfigured(scheme.compression))
    {
        return {};
    }
    const auto width = static_cast<uint32_t>(rows.front().size());
    const auto length = static_cast<uint32_t>(rows.size());
    tifftest::MemoryTiff memory;
    TIFF *tif = memory.open("w");
    if (tif == nullptr)
    {
        return {};
    }
    bool ok =
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width) == 1 &&
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length) == 1 &&
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1) == 1 &&
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1) == 1 &&
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE) == 1 &&
        TIFFSetField(tif, TIFFTAG_COMPRESSION, scheme.compression) == 1 &&
        TIFFSetField(tif, TIFFTAG_FILLORDER, scheme.fillOrder) == 1 &&
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length) == 1 &&
        TIFFSetField(tif, TIFFTAG_FAXMODE, scheme.faxMode) == 1;
    if (ok && scheme.compression == COMPRESSION_CCITTFAX3)
    {
        ok = TIFFSetField(tif, TIFFTAG_GROUP3OPTIONS, scheme.options) == 1;
    }
    Bytes line = pixelBytes({rows.front()});
    for (uint32_t row = 0; ok && row < length; row++)
    {
        line = pixelBytes({rows[row]});
        ok = TIFFWriteScanline(tif, line.data(), row, 0) == 1;
    }
    TIFFClose(tif);
    if (!ok)
    {
        return {};
    }
    tif = memory.open("r");
    if (tif == nullptr)
    {
        return {};
    }
    const tmsize_t size = TIFFRawStripSize(tif, 0);
    Bytes bytes(static_cast<size_t>(size > 0 ? size : 0));
    if (size <= 0 || TIFFReadRawStrip(tif, 0, bytes.data(), size) != size)
    {
        bytes = Bytes();
    }
    TIFFClose(tif);
    return bytes;
}

} // namespace fax2tifftool

#endif /* TIFF_TEST_FAX2TIFF_INPUTS_H */
