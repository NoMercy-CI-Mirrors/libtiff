/*
 * Black-box tests of how tiffdump prints tags, types and values: every
 * field type, in every byte order and file variant, inline and at an
 * offset, with -h and -m.
 */

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdump.h"

using namespace tiffdumptool;

namespace
{

/* The values of one field type: each is perValue units of width bytes. */
struct TypeCase
{
    uint16_t type;
    const char *name;
    size_t width;
    size_t perValue;
    std::vector<uint64_t> units;
    std::vector<std::string> decimal; /* as printed without -h */
    std::vector<std::string> hex;     /* as printed with -h */
};

uint64_t s(int64_t value) { return static_cast<uint64_t>(value); }

uint64_t floatBits(float value)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

uint64_t doubleBits(double value)
{
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

TypeCase same(uint16_t type, const char *name, size_t width, size_t perValue,
              std::vector<uint64_t> units, const std::vector<std::string> &text)
{
    return TypeCase{type, name, width, perValue, std::move(units), text, text};
}

/* A byte of an SBYTE value as the tool prints it: a plain char given to
 * PRId8.  Where PRId8 is "d" (glibc, musl) and char is unsigned (Linux on
 * ARM, PowerPC, s390x and RISC-V), 128 is printed as "128"; where char is
 * signed, or PRId8 is "hhd", as "-128". */
std::string sbyteText(uint8_t byte)
{
    char text[8];
    std::snprintf(text, sizeof(text), "%" PRId8, static_cast<char>(byte));
    return text;
}

std::vector<TypeCase> typeCases()
{
    return {
        /* BYTE and UNDEFINED are in hexadecimal with and without -h. */
        same(1, "BYTE", 1, 1, {0, 1, 15, 16, 255},
             {"00", "0x1", "0xf", "0x10", "0xff"}),
        /* TODO(maintainer): cite the issue number once filed.  SBYTE values
         * above 127 are printed differently on different platforms. */
        same(6, "SBYTE", 1, 1, {0, 127, 128, 255, 1},
             {sbyteText(0), sbyteText(127), sbyteText(128), sbyteText(255),
              sbyteText(1)}),
        same(7, "UNDEFINED", 1, 1, {0, 1, 2, 254, 255},
             {"00", "0x1", "0x2", "0xfe", "0xff"}),
        TypeCase{3,
                 "SHORT",
                 2,
                 1,
                 {0, 157, 65535, 1, 2},
                 {"0", "157", "65535", "1", "2"},
                 {"0", "0x9d", "0xffff", "0x1", "0x2"}},
        /* TODO(maintainer): cite the issue number once filed.  With -h a
         * negative SSHORT is widened to 32 bits, printing eight digits. */
        TypeCase{8,
                 "SSHORT",
                 2,
                 1,
                 {0, 1, s(-1), s(-32768), 32767},
                 {"0", "1", "-1", "-32768", "32767"},
                 {"0", "0x1", "0xffffffff", "0xffff8000", "0x7fff"}},
        TypeCase{4,
                 "LONG",
                 4,
                 1,
                 {0, 157, 4294967295U},
                 {"0", "157", "4294967295"},
                 {"0", "0x9d", "0xffffffff"}},
        TypeCase{9,
                 "SLONG",
                 4,
                 1,
                 {0, s(-1), s(-2147483647 - 1)},
                 {"0", "-1", "-2147483648"},
                 {"0", "0xffffffff", "0x80000000"}},
        /* IFD offsets are in hexadecimal with and without -h. */
        same(13, "IFD", 4, 1, {0, 8, 0x12345}, {"0000", "0x08", "0x12345"}),
        /* TODO(maintainer): cite the issue number once filed.  SBYTE, LONG8
         * and SLONG8 are in decimal even with -h, unlike SHORT and LONG. */
        same(16, "LONG8", 8, 1,
             {0, 1099511627776ULL, std::numeric_limits<uint64_t>::max()},
             {"0", "1099511627776", "18446744073709551615"}),
        same(17, "SLONG8", 8, 1,
             {0, s(-1), s(std::numeric_limits<int64_t>::min())},
             {"0", "-1", "-9223372036854775808"}),
        same(18, "IFD8", 8, 1, {0, 8, 0x123456789ULL},
             {"00000000", "0x000008", "0x123456789"}),
        same(5, "RATIONAL", 4, 2, {1, 2, 0, 0, 5, 0, 4294967295U, 1},
             {"0.5", "Nan (0/0)", "Inf (5/0)", "4.29497e+09"}),
        /* TODO(maintainer): cite the issue number once filed.  A zero
         * denominator gives "Nan" whatever the numerator, unlike RATIONAL,
         * which prints "Inf" for a non-zero numerator. */
        same(10, "SRATIONAL", 4, 2, {s(-1), 2, 3, 0, 0, 0, 1, s(-4)},
             {"-0.5", "Nan (3/0)", "Nan (0/0)", "-0.25"}),
        same(11, "FLOAT", 4, 1,
             {floatBits(1.5F), floatBits(-0.25F), floatBits(1e10F),
              floatBits(std::numeric_limits<float>::infinity())},
             {"1.5", "-0.25", "1e+10", "inf"}),
        same(12, "DOUBLE", 8, 1,
             {doubleBits(0.1), doubleBits(-1.5), doubleBits(1e300)},
             {"0.1", "-1.5", "1e+300"}),
    };
}

std::string typeText(const TypeCase &c)
{
    return std::string(c.name) + " (" + std::to_string(c.type) + ")";
}

std::string tagText(uint16_t tag)
{
    return std::to_string(tag) + " (" + altHex(tag) + ")";
}

/* The entry of tag @p tag holding the first @p count values of @p c. */
RawTiff::Entry entryOf(Order order, uint16_t tag, const TypeCase &c,
                       size_t count)
{
    const std::vector<uint64_t> units(
        c.units.begin(),
        c.units.begin() + static_cast<std::ptrdiff_t>(count * c.perValue));
    return RawTiff::entryRaw(tag, c.type, count, encode(order, c.width, units));
}

std::string lineOf(uint16_t tag, const TypeCase &c, size_t count,
                   const std::vector<std::string> &text, size_t shown)
{
    std::string line =
        tagText(tag) + " " + typeText(c) + " " + std::to_string(count) + "<";
    for (size_t i = 0; i < shown; i++)
    {
        line += (i != 0 ? " " : "") + text[i];
    }
    if (shown < count && shown != 0)
    {
        line += " ...";
    }
    return line + ">\n";
}

/* Every count from none to all of the values of @p c: in classic TIFF and
 * in BigTIFF these pass the largest value held in the entry. */
void checkEveryCount(const Format &format, const TypeCase &c, bool hex)
{
    const std::vector<std::string> &text = hex ? c.hex : c.decimal;
    const size_t values = c.units.size() / c.perValue;
    ASSERT_EQ(text.size(), values);

    std::vector<RawTiff::Entry> entries(values + 1);
    std::string lines;
    for (size_t count = 0; count <= values; count++)
    {
        const uint16_t tag = static_cast<uint16_t>(65000 + count);
        entries[count] = entryOf(format.order, tag, c, count);
        lines += lineOf(tag, c, count, text, count);
    }
    Files files;
    const std::string path = files.write(
        "matrix", oneDirectory(format.order, format.variant, entries));
    ASSERT_FALSE(path.empty());

    /* Made at its final size: GCC reports false array bounds warnings in
     * libstdc++ where a vector of strings grows. */
    const std::vector<std::string> args =
        hex ? std::vector<std::string>{"-h", path}
            : std::vector<std::string>{path};
    /* TODO(maintainer): cite the issue number once filed.  An entry with
     * no values is reported as a lack of space, with exit status 0. */
    EXPECT_TRUE(
        dumps(runTiffdump(args), 0,
              oneDirectoryText(path, format.order, format.variant, lines),
              errorText(path, "No space for data for tag 65000")));
}

TEST(TiffdumpTypes, EveryTypeCountOrderAndVariant)
{
    for (const Format &format : allFormats())
    {
        for (const TypeCase &c : typeCases())
        {
            for (const bool hex : {false, true})
            {
                SCOPED_TRACE(std::string(format.name) + ", " + c.name +
                             (hex ? ", -h" : ""));
                ASSERT_NO_FATAL_FAILURE(checkEveryCount(format, c, hex));
            }
        }
    }
}

/* -m 2: two values are printed whole, and a third is cut off, whether the
 * values are held in the entry or at an offset. */
void checkCutAtTwo(const Format &format, const TypeCase &c, bool hex)
{
    const std::vector<std::string> &text = hex ? c.hex : c.decimal;
    std::vector<RawTiff::Entry> entries(2);
    std::string lines;
    for (size_t count = 2; count <= 3; count++)
    {
        const uint16_t tag = static_cast<uint16_t>(65000 + count);
        entries[count - 2] = entryOf(format.order, tag, c, count);
        lines += lineOf(tag, c, count, text, 2);
    }
    Files files;
    const std::string path =
        files.write("max", oneDirectory(format.order, format.variant, entries));
    ASSERT_FALSE(path.empty());
    const std::vector<std::string> args =
        hex ? std::vector<std::string>{"-h", "-m", "2", path}
            : std::vector<std::string>{"-m", "2", path};
    EXPECT_TRUE(
        dumps(runTiffdump(args), 0,
              oneDirectoryText(path, format.order, format.variant, lines)));
}

TEST(TiffdumpTypes, MaxItemsCutsEveryType)
{
    for (const Format &format : allFormats())
    {
        for (const TypeCase &c : typeCases())
        {
            for (const bool hex : {false, true})
            {
                SCOPED_TRACE(std::string(format.name) + ", " + c.name +
                             (hex ? ", -h" : ""));
                ASSERT_NO_FATAL_FAILURE(checkCutAtTwo(format, c, hex));
            }
        }
    }
}

/* "0 1 2 ... count-1" */
std::string counting(size_t count)
{
    std::string text;
    for (size_t i = 0; i < count; i++)
    {
        text += (i != 0 ? " " : "") + std::to_string(i);
    }
    return text;
}

RawTiff::Entry countingShorts(Order order, uint16_t tag, size_t count)
{
    std::vector<uint64_t> values(count);
    for (size_t i = 0; i < count; i++)
    {
        values[i] = i;
    }
    return shorts(order, tag, values);
}

TEST(TiffdumpTypes, DefaultMaxItemsIsTwentyFour)
{
    Files files;
    const std::string path = files.write(
        "default", oneDirectory(Order::little, Variant::classic,
                                {countingShorts(Order::little, 65001, 23),
                                 countingShorts(Order::little, 65002, 24),
                                 countingShorts(Order::little, 65003, 25)}));
    ASSERT_FALSE(path.empty());
    const std::string lines =
        "65001 (0xfde9) SHORT (3) 23<" + counting(23) + ">\n" +
        "65002 (0xfdea) SHORT (3) 24<" + counting(24) + ">\n" +
        "65003 (0xfdeb) SHORT (3) 25<" + counting(24) + " ...>\n";
    EXPECT_TRUE(
        dumps(runTiffdump({path}), 0,
              oneDirectoryText(path, Order::little, Variant::classic, lines)));
}

/* -m takes the forms of strtol() with base 0; the last -m wins. */
TEST(TiffdumpTypes, MaxItemsForms)
{
    Files files;
    const std::string path = files.write(
        "forms", oneDirectory(Order::big, Variant::classic,
                              {countingShorts(Order::big, 65001, 10)}));
    ASSERT_FALSE(path.empty());
    const std::vector<std::pair<std::vector<std::string>, size_t>> cases = {
        {{"-m", "1"}, 1},  {{"-m", "0x3"}, 3},         {{"-m", "010"}, 8},
        {{"-m", "5x"}, 5}, {{"-m", "10"}, 10},         {{"-m", "100"}, 10},
        {{"-m3"}, 3},      {{"-m", "2", "-m", "4"}, 4}};
    for (const auto &[options, shown] : cases)
    {
        SCOPED_TRACE(options.back());
        std::vector<std::string> args = options;
        args.push_back(path);
        const std::string lines = "65001 (0xfde9) SHORT (3) 10<" +
                                  counting(shown) + (shown < 10 ? " ..." : "") +
                                  ">\n";
        EXPECT_TRUE(
            dumps(runTiffdump(args), 0,
                  oneDirectoryText(path, Order::big, Variant::classic, lines)));
    }
}

/* TODO(maintainer): cite the issue number once filed.  -m 0, and a value
 * of -m which is not a number, report every entry as a lack of space and
 * print no values, with exit status 0. */
TEST(TiffdumpTypes, ZeroMaxItemsReportsNoSpaceForEveryEntry)
{
    Files files;
    const std::string path = files.write(
        "zero", oneDirectory(Order::little, Variant::classic,
                             {shorts(Order::little, 65001, {1}),
                              shorts(Order::little, 65002, {1, 2, 3})}));
    ASSERT_FALSE(path.empty());
    const std::string lines = "65001 (0xfde9) SHORT (3) 1<>\n"
                              "65002 (0xfdea) SHORT (3) 3<>\n";
    for (const char *items : {"0", "abc", ""})
    {
        SCOPED_TRACE(items);
        EXPECT_TRUE(dumps(
            runTiffdump({"-m", items, path}), 0,
            oneDirectoryText(path, Order::little, Variant::classic, lines),
            errorText(path, "No space for data for tag 65001") +
                errorText(path, "No space for data for tag 65002")));
    }
}

/* TODO(maintainer): cite the issue number once filed.  -m is stored in 32
 * bits, so that 2^32 + 2 means 2. */
TEST(TiffdumpTypes, MaxItemsIsTruncatedToThirtyTwoBits)
{
    if (sizeof(long) < 8)
    {
        GTEST_SKIP() << "long holds no value above 32 bits";
    }
    Files files;
    const std::string path = files.write(
        "wide", oneDirectory(Order::little, Variant::classic,
                             {countingShorts(Order::little, 65001, 3)}));
    ASSERT_FALSE(path.empty());
    EXPECT_TRUE(dumps(runTiffdump({"-m", "4294967298", path}), 0,
                      oneDirectoryText(path, Order::little, Variant::classic,
                                       "65001 (0xfde9) SHORT (3) 3<0 1 "
                                       "...>\n")));
}

/* At most 65536 bytes of one entry are read, whatever -m allows. */
TEST(TiffdumpTypes, AtMostSixtyFourKibibytesOfOneEntry)
{
    Files files;
    RawTiff tiff(Order::little, Variant::classic);
    const std::string exact(65536, 'a');
    const std::string over(65537, 'b');
    std::vector<uint64_t> longs(16385, 7);
    tiff.addIfd({RawTiff::entryRaw(65001, 2, exact.size(),
                                   Bytes(exact.begin(), exact.end())),
                 RawTiff::entryRaw(65002, 2, over.size(),
                                   Bytes(over.begin(), over.end())),
                 RawTiff::entryRaw(65003, 4, longs.size(),
                                   encode(Order::little, 4, longs))});
    const std::string path = files.write("cap", tiff.bytes());
    ASSERT_FALSE(path.empty());
    std::string sevens = "7";
    for (size_t i = 1; i < 16384; i++)
    {
        sevens += " 7";
    }
    const std::string lines =
        "65001 (0xfde9) ASCII (2) 65536<" + exact + ">\n" +
        "65002 (0xfdea) ASCII (2) 65537<" + std::string(65536, 'b') +
        " ...>\n" + "65003 (0xfdeb) LONG (4) 16385<" + sevens + " ...>\n";
    EXPECT_TRUE(
        dumps(runTiffdump({"-m", "100000", path}), 0,
              oneDirectoryText(path, Order::little, Variant::classic, lines)));
}

/* Each byte of an ASCII value: printable ones as they are, five control
 * characters by letter, NUL as "\0" and the others in octal. */
TEST(TiffdumpTypes, AsciiEscapes)
{
    const Bytes text = {'A',  ' ',  '~',  '<',  '>',  '\\', '\t', '\b', '\r',
                        '\n', '\v', '\f', 0x01, 0x1f, 0x7f, 0x80, 0xff, 0};
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const std::string path = files.write(
            "escapes",
            oneDirectory(format.order, format.variant,
                         {RawTiff::entryRaw(270, 2, text.size(), text)}));
        ASSERT_FALSE(path.empty());
        const std::string lines =
            "ImageDescription (270) ASCII (2) 18<A ~<>\\\\t\\b\\r\\n\\v"
            "\\014\\001\\037\\177\\200\\377\\0>\n";
        EXPECT_TRUE(
            dumps(runTiffdump({"-h", "-m", "100", path}), 0,
                  oneDirectoryText(path, format.order, format.variant, lines)));
    }
}

/* The count of an ASCII value bounds what is printed: a missing terminator
 * is no matter, and NULs within the value are printed. */
TEST(TiffdumpTypes, AsciiWithoutTerminatorAndWithEmbeddedNuls)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const std::string path = files.write(
            "nul",
            oneDirectory(
                format.order, format.variant,
                {RawTiff::entryRaw(65001, 2, 3, {'a', 'b', 'c'}),
                 RawTiff::entryRaw(65002, 2, 9,
                                   {'o', 'n', 'e', 0, 't', 'w', 'o', 0, 0}),
                 RawTiff::entryRaw(65003, 2, 1, {0})}));
        ASSERT_FALSE(path.empty());
        const std::string lines = "65001 (0xfde9) ASCII (2) 3<abc>\n"
                                  "65002 (0xfdea) ASCII (2) 9<one\\0two\\0\\0>"
                                  "\n"
                                  "65003 (0xfdeb) ASCII (2) 1<\\0>\n";
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  oneDirectoryText(path, format.order, format.variant, lines)));
    }
}

/* The first @p count letters of the alphabet, repeated. */
std::string letters(size_t count)
{
    std::string text;
    for (size_t i = 0; i < count; i++)
    {
        text += static_cast<char>('a' + i % 26);
    }
    return text;
}

/* A file of one ASCII entry for each of @p counts, without terminators,
 * dumped with @p options: at most @p maxItems characters of each. */
void checkAsciiCounts(const Format &format, const std::vector<size_t> &counts,
                      std::vector<std::string> options, size_t maxItems)
{
    std::vector<RawTiff::Entry> entries(counts.size());
    std::string lines;
    for (size_t i = 0; i < counts.size(); i++)
    {
        const size_t count = counts[i];
        const uint16_t tag = static_cast<uint16_t>(65000 + count);
        const std::string text = letters(count);
        entries[i] =
            RawTiff::entryRaw(tag, 2, count, Bytes(text.begin(), text.end()));
        lines += tagText(tag) + " ASCII (2) " + std::to_string(count) + "<" +
                 text.substr(0, maxItems) + (count > maxItems ? " ..." : "") +
                 ">\n";
    }
    Files files;
    const std::string path = files.write(
        "ascii", oneDirectory(format.order, format.variant, entries));
    ASSERT_FALSE(path.empty());
    const std::string errors =
        counts.front() == 0 ? errorText(path, "No space for data for tag 65000")
                            : std::string();
    options.push_back(path);
    EXPECT_TRUE(dumps(
        runTiffdump(options), 0,
        oneDirectoryText(path, format.order, format.variant, lines), errors));
}

/* ASCII values of no characters, one, and either side of -m.  Up to 4
 * characters in classic TIFF, and 8 in BigTIFF, are held in the entry. */
TEST(TiffdumpTypes, AsciiCountsAndMaxItems)
{
    const std::vector<size_t> counts = {0, 1, 2, 3, 4, 5, 8, 9};
    for (const Format &format : allFormats())
    {
        for (const bool hex : {false, true})
        {
            SCOPED_TRACE(std::string(format.name) + (hex ? ", -h" : ""));
            const std::vector<std::string> base =
                hex ? std::vector<std::string>{"-h"}
                    : std::vector<std::string>{};
            /* The default of 24 prints each of these whole. */
            ASSERT_NO_FATAL_FAILURE(checkAsciiCounts(format, counts, base, 24));
            for (const size_t maxItems : {size_t{1}, size_t{2}, size_t{8}})
            {
                SCOPED_TRACE(maxItems);
                std::vector<std::string> options = base;
                options.push_back("-m");
                options.push_back(std::to_string(maxItems));
                ASSERT_NO_FATAL_FAILURE(
                    checkAsciiCounts(format, counts, options, maxItems));
            }
        }
    }
}

/* Above the default of 24 an ASCII value is always at an offset. */
TEST(TiffdumpTypes, AsciiAboveTheDefaultMaxItems)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        ASSERT_NO_FATAL_FAILURE(
            checkAsciiCounts(format, {23, 24, 25, 40}, {}, 24));
    }
}

/* TODO(maintainer): cite the issue number once filed.  A type which the
 * tool does not know has no size, so its values are reported as a lack of
 * space, with exit status 0. */
TEST(TiffdumpTypes, UnknownTypes)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        std::string lines;
        std::string errors;
        const std::vector<std::pair<uint16_t, const char *>> types = {
            {0, "0 (0)"},
            {14, "14 (14)"},
            {15, "15 (15)"},
            {19, "19 (0x13)"},
            {65535, "65535 (0xffff)"}};
        std::vector<RawTiff::Entry> entries(types.size());
        uint16_t tag = 65001;
        for (const auto &[type, name] : types)
        {
            entries[static_cast<size_t>(tag - 65001)] =
                RawTiff::entryRaw(tag, type, 100, {1, 2, 3, 4});
            lines += std::to_string(tag) + " (" + altHex(tag) + ") " + name +
                     " 100<>\n";
            tag++;
        }
        const std::string path = files.write(
            "unknown", oneDirectory(format.order, format.variant, entries));
        ASSERT_FALSE(path.empty());
        for (tag = 65001; tag < 65006; tag++)
        {
            errors += errorText(path, "No space for data for tag " +
                                          std::to_string(tag));
        }
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  oneDirectoryText(path, format.order, format.variant, lines),
                  errors));
    }
}

/* Every tag which the tool knows by name, and tags either side which it
 * does not. */
TEST(TiffdumpTypes, TagNames)
{
    const std::vector<std::pair<uint16_t, const char *>> tags = {
        {254, "SubFileType"},
        {255, "OldSubFileType"},
        {256, "ImageWidth"},
        {257, "ImageLength"},
        {258, "BitsPerSample"},
        {259, "Compression"},
        {262, "Photometric"},
        {263, "Threshholding"},
        {264, "CellWidth"},
        {265, "CellLength"},
        {266, "FillOrder"},
        {269, "DocumentName"},
        {270, "ImageDescription"},
        {271, "Make"},
        {272, "Model"},
        {273, "StripOffsets"},
        {274, "Orientation"},
        {277, "SamplesPerPixel"},
        {278, "RowsPerStrip"},
        {279, "StripByteCounts"},
        {280, "MinSampleValue"},
        {281, "MaxSampleValue"},
        {282, "XResolution"},
        {283, "YResolution"},
        {284, "PlanarConfig"},
        {285, "PageName"},
        {286, "XPosition"},
        {287, "YPosition"},
        {288, "FreeOffsets"},
        {289, "FreeByteCounts"},
        {290, "GrayResponseUnit"},
        {291, "GrayResponseCurve"},
        {292, "Group3Options"},
        {293, "Group4Options"},
        {296, "ResolutionUnit"},
        {297, "PageNumber"},
        {300, "ColorResponseUnit"},
        {301, "TransferFunction"},
        {305, "Software"},
        {306, "DateTime"},
        {315, "Artist"},
        {316, "HostComputer"},
        {317, "Predictor"},
        {318, "Whitepoint"},
        {319, "PrimaryChromaticities"},
        {320, "Colormap"},
        {321, "HalftoneHints"},
        {322, "TileWidth"},
        {323, "TileLength"},
        {324, "TileOffsets"},
        {325, "TileByteCounts"},
        {326, "BadFaxLines"},
        {327, "CleanFaxData"},
        {328, "ConsecutiveBadFaxLines"},
        {330, "SubIFD"},
        {332, "InkSet"},
        {333, "InkNames"},
        {334, "NumberOfInks"},
        {336, "DotRange"},
        {337, "TargetPrinter"},
        {338, "ExtraSamples"},
        {339, "SampleFormat"},
        {340, "SMinSampleValue"},
        {341, "SMaxSampleValue"},
        {347, "JPEGTables"},
        {512, "JPEGProcessingMode"},
        {513, "JPEGInterchangeFormat"},
        {514, "JPEGInterchangeFormatLength"},
        {515, "JPEGRestartInterval"},
        {517, "JPEGLosslessPredictors"},
        {518, "JPEGPointTransform"},
        {519, "JPEGQTables"},
        {520, "JPEGDCTables"},
        {521, "JPEGACTables"},
        {529, "YCbCrCoefficients"},
        {530, "YCbCrSubsampling"},
        {531, "YCbCrPositioning"},
        {532, "ReferenceBlackWhite"},
        {32768, "OLD BOGUS Matteing tag"},
        {32953, "IgReferencePoints (Island Graphics)"},
        {32954, "IgRegionTackPoint (Island Graphics)"},
        {32955, "IgRegionWarpCorners (Island Graphics)"},
        {32956, "IgRegionAffine (Island Graphics)"},
        {32995, "OBSOLETE Matteing (Silicon Graphics)"},
        {32996, "OBSOLETE DataType (Silicon Graphics)"},
        {32997, "ImageDepth (Silicon Graphics)"},
        {32998, "TileDepth (Silicon Graphics)"},
        {33432, "Copyright"},
        {34675, "ICC Profile"},
        {34750, "JBIG Options"},
        {37439, "StoNits"},
        {42112, "GDALMetadata"},
        {42113, "GDALNoDataValue"}};
    const std::vector<uint16_t> unnamed = {0,     1,     253,   260,  516,
                                           34665, 34853, 65000, 65535};

    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        std::vector<RawTiff::Entry> entries(std::size(tags) + unnamed.size());
        size_t next = 0;
        std::string lines;
        for (const auto &[tag, name] : tags)
        {
            entries[next++] = shorts(format.order, tag, {1});
            lines += std::string(name) + " (" + std::to_string(tag) +
                     ") SHORT (3) 1<1>\n";
        }
        for (const uint16_t tag : unnamed)
        {
            entries[next++] = shorts(format.order, tag, {1});
            lines +=
                std::to_string(tag) + " (" + altHex(tag) + ") SHORT (3) 1<1>\n";
        }
        const std::string path = files.write(
            "names", oneDirectory(format.order, format.variant, entries));
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  oneDirectoryText(path, format.order, format.variant, lines)));
    }
}

} // namespace
