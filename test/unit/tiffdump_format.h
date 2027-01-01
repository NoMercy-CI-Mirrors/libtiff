/*
 * The bytes tiffdump reads and the text it prints, for both the black-box
 * tests of the command-line tool (tool_tiffdump.h) and the in-process tests
 * of its modules (tiffdump_internals.h).
 */
#ifndef TIFF_TEST_TIFFDUMP_FORMAT_H
#define TIFF_TEST_TIFFDUMP_FORMAT_H

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "raw_tiff.h"

namespace tiffdumptool
{

using tifftest::RawTiff;
using Order = RawTiff::ByteOrder;
using Variant = RawTiff::Variant;
using Bytes = std::vector<uint8_t>;

struct Format
{
    Order order;
    Variant variant;
    const char *name;
};

inline const std::vector<Format> &allFormats()
{
    static const std::vector<Format> formats = {
        {Order::little, Variant::classic, "little-endian classic"},
        {Order::big, Variant::classic, "big-endian classic"},
        {Order::little, Variant::bigtiff, "little-endian BigTIFF"},
        {Order::big, Variant::bigtiff, "big-endian BigTIFF"}};
    return formats;
}

/* Where RawTiff puts the first directory when nothing precedes it. */
inline uint64_t firstDirectory(Variant variant)
{
    return variant == Variant::bigtiff ? 16 : 8;
}

/* What printf("%#x") prints: zero has no prefix. */
inline std::string altHex(uint64_t value)
{
    if (value == 0)
    {
        return "0";
    }
    char text[24];
    std::snprintf(text, sizeof(text), "%llx",
                  static_cast<unsigned long long>(value));
    return std::string("0x") + text;
}

/* The line, or for BigTIFF the two lines, which describe the header. */
inline std::string headerText(Order order, Variant variant)
{
    std::string text = order == Order::big ? "Magic: 0x4d4d <big-endian>"
                                           : "Magic: 0x4949 <little-endian>";
    if (variant == Variant::bigtiff)
    {
        return text + " Version: 0x2b <BigTIFF>\nOffsetSize: 0x8 Unused: 0\n";
    }
    return text + " Version: 0x2a <ClassicTIFF>\n";
}

inline std::string directoryText(unsigned index, uint64_t offset,
                                 uint64_t next = 0)
{
    return "Directory " + std::to_string(index) + ": offset " +
           std::to_string(offset) + " (" + altHex(offset) + ") next " +
           std::to_string(next) + " (" + altHex(next) + ")\n";
}

/* The diagnostic which the tool writes about the file @p path. */
inline std::string errorText(const std::string &path,
                             const std::string &message)
{
    return path + ": " + message + ".\n";
}

/* A byte of an SBYTE value as the tool prints it: a plain char given to
 * PRId8.  Where PRId8 is "d" (glibc, musl) and char is unsigned (Linux on
 * ARM, PowerPC, s390x and RISC-V), 128 is printed as "128"; where char is
 * signed, or PRId8 is "hhd", as "-128". */
inline std::string sbyteText(uint8_t byte)
{
    char text[8];
    std::snprintf(text, sizeof(text), "%" PRId8, static_cast<char>(byte));
    return text;
}

/* @p values, each as @p width bytes in the order @p order. */
inline Bytes encode(Order order, size_t width,
                    const std::vector<uint64_t> &values)
{
    Bytes out(width * values.size());
    for (size_t n = 0; n < values.size(); n++)
    {
        for (size_t i = 0; i < width; i++)
        {
            const size_t shift =
                order == Order::little ? 8 * i : 8 * (width - 1 - i);
            out[n * width + i] = static_cast<uint8_t>(values[n] >> shift);
        }
    }
    return out;
}

/* A SHORT entry holding @p values. */
inline RawTiff::Entry shorts(Order order, uint16_t tag,
                             const std::vector<uint64_t> &values)
{
    return RawTiff::entryRaw(tag, 3, values.size(), encode(order, 2, values));
}

/* A file whose one directory holds @p entries in the order given. */
inline Bytes oneDirectory(Order order, Variant variant,
                          const std::vector<RawTiff::Entry> &entries)
{
    RawTiff tiff(order, variant);
    RawTiff::IfdOptions options;
    options.sortEntries = false;
    tiff.addIfd(entries, options);
    return tiff.bytes();
}

} // namespace tiffdumptool

#endif /* TIFF_TEST_TIFFDUMP_FORMAT_H */
