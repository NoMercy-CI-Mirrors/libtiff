/*
 * In-process tests of tools/tiffdump/print.c: the text of tags, types and
 * values.  The values are given in the host's types, as ReadDirectory()
 * gives them after swapping, so nothing here depends on the byte order.
 */

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffdump_internals.h"

using tiffdumptool::sbyteText;
using tiffdumptool::TiffdumpState;
using tiffdumptool::written;

namespace
{

using TiffdumpInternalsPrint = TiffdumpState;

std::string tagText(uint16_t tag)
{
    return written([tag](FILE *out) { tiffdump_PrintTag(out, tag); });
}

std::string typeText(uint16_t type)
{
    return written([type](FILE *out) { tiffdump_PrintType(out, type); });
}

std::string asciiText(const std::string &bytes, uint32_t count)
{
    return written(
        [&bytes, count](FILE *out)
        {
            tiffdump_PrintASCII(
                out, count,
                reinterpret_cast<const unsigned char *>(bytes.data()));
        });
}

/* What tiffdump_PrintData() writes of the first @p count of @p values. */
template <typename T>
std::string dataText(uint16_t type, std::vector<T> values, uint32_t count)
{
    return written(
        [type, count, &values](FILE *out)
        {
            tiffdump_PrintData(
                out, type, count,
                reinterpret_cast<unsigned char *>(values.data()));
        });
}

/* Check the values of one type: with no -h and with it, none of them, the
 * first alone and all of them.  A value takes @p perValue elements. */
template <typename T>
void checkType(uint16_t type, const std::vector<T> &values,
               const std::vector<std::string> &decimal,
               const std::vector<std::string> &hex, size_t perValue = 1)
{
    ASSERT_EQ(decimal.size() * perValue, values.size());
    ASSERT_EQ(hex.size() * perValue, values.size());
    for (const unsigned int mode : {0U, 1U})
    {
        tiffdump_hex_mode = mode;
        const std::vector<std::string> &text = mode ? hex : decimal;
        SCOPED_TRACE(mode ? "-h" : "no -h");
        EXPECT_EQ(dataText(type, values, 0), "");
        std::string all;
        for (size_t i = 0; i < text.size(); i++)
        {
            all += (i != 0 ? " " : "") + text[i];
            EXPECT_EQ(dataText(type, values, static_cast<uint32_t>(i) + 1),
                      all);
        }
    }
}

template <typename T>
void checkType(uint16_t type, const std::vector<T> &values,
               const std::vector<std::string> &text, size_t perValue = 1)
{
    checkType(type, values, text, text, perValue);
}

TEST_F(TiffdumpInternalsPrint, ATagInTheTableIsPrintedByName)
{
    EXPECT_EQ(tagText(254), "SubFileType (254)");
    EXPECT_EQ(tagText(256), "ImageWidth (256)");
    EXPECT_EQ(tagText(32768), "OLD BOGUS Matteing tag (32768)");
    EXPECT_EQ(tagText(42113), "GDALNoDataValue (42113)");
}

TEST_F(TiffdumpInternalsPrint, OtherTagsArePrintedByNumber)
{
    EXPECT_EQ(tagText(0), "0 (0)");
    EXPECT_EQ(tagText(253), "253 (0xfd)");
    EXPECT_EQ(tagText(65535), "65535 (0xffff)");
}

TEST_F(TiffdumpInternalsPrint, EveryTypeName)
{
    const std::vector<std::string> names = {
        "0",         "BYTE",  "ASCII",     "SHORT",  "LONG",
        "RATIONAL",  "SBYTE", "UNDEFINED", "SSHORT", "SLONG",
        "SRATIONAL", "FLOAT", "DOUBLE",    "IFD",    "14",
        "15",        "LONG8", "SLONG8",    "IFD8"};
    for (size_t type = 0; type < names.size(); type++)
    {
        EXPECT_EQ(typeText(static_cast<uint16_t>(type)),
                  names[type] + " (" + std::to_string(type) + ")");
    }
    EXPECT_EQ(typeText(19), "19 (0x13)");
    EXPECT_EQ(typeText(65535), "65535 (0xffff)");
}

TEST_F(TiffdumpInternalsPrint, AsciiEscapes)
{
    const std::string bytes("a ~\t\b\r\n\v\f\x01\x7f\x80\xff\\\0z", 16);
    EXPECT_EQ(asciiText(bytes, 16),
              "a ~\\t\\b\\r\\n\\v\\014\\001\\177\\200\\377\\\\0z");
}

/* In the "C" locale, which the tool does not change. */
TEST_F(TiffdumpInternalsPrint, EveryByteOfAnAsciiValue)
{
    for (int byte = 1; byte < 256; byte++)
    {
        SCOPED_TRACE(byte);
        const std::string value(1, static_cast<char>(byte));
        char octal[8];
        std::snprintf(octal, sizeof(octal), "\\%03o", byte);
        std::string expected = std::isprint(byte) ? value : std::string(octal);
        for (const auto &named : {std::pair<char, const char *>{'\t', "\\t"},
                                  {'\b', "\\b"},
                                  {'\r', "\\r"},
                                  {'\n', "\\n"},
                                  {'\v', "\\v"}})
        {
            if (byte == named.first)
            {
                expected = named.second;
            }
        }
        EXPECT_EQ(asciiText(value, 1), expected);
    }
    EXPECT_EQ(asciiText(std::string(1, '\0'), 1), "\\0");
}

TEST_F(TiffdumpInternalsPrint, TheCountBoundsAnAsciiValue)
{
    EXPECT_EQ(asciiText("abc", 0), "");
    EXPECT_EQ(asciiText("abc", 2), "ab");
    EXPECT_EQ(dataText<char>(2, {'a', 'b', '\0'}, 3), "ab\\0");
}

/* BYTE and UNDEFINED are in hexadecimal with and without -h. */
TEST_F(TiffdumpInternalsPrint, BytesAndUndefined)
{
    for (const uint16_t type : {uint16_t{1}, uint16_t{7}})
    {
        SCOPED_TRACE(type);
        ASSERT_NO_FATAL_FAILURE(checkType<uint8_t>(
            type, {0, 1, 16, 255}, {"00", "0x1", "0x10", "0xff"}));
    }
}

/* See issue #1326.  SBYTE values above
 * 127 are printed differently on different platforms, and -h is ignored. */
TEST_F(TiffdumpInternalsPrint, SignedBytes)
{
    ASSERT_NO_FATAL_FAILURE(checkType<uint8_t>(
        6, {0, 127, 128, 255},
        {sbyteText(0), sbyteText(127), sbyteText(128), sbyteText(255)}));
}

TEST_F(TiffdumpInternalsPrint, Shorts)
{
    ASSERT_NO_FATAL_FAILURE(checkType<uint16_t>(
        3, {0, 157, 65535}, {"0", "157", "65535"}, {"0", "0x9d", "0xffff"}));
}

/* See issue #1326.  With -h a negative
 * SSHORT is widened to 32 bits, printing eight digits. */
TEST_F(TiffdumpInternalsPrint, SignedShorts)
{
    ASSERT_NO_FATAL_FAILURE(checkType<int16_t>(
        8, {0, -1, -32768, 32767}, {"0", "-1", "-32768", "32767"},
        {"0", "0xffffffff", "0xffff8000", "0x7fff"}));
}

TEST_F(TiffdumpInternalsPrint, Longs)
{
    ASSERT_NO_FATAL_FAILURE(checkType<uint32_t>(4, {0, 157, 4294967295U},
                                                {"0", "157", "4294967295"},
                                                {"0", "0x9d", "0xffffffff"}));
}

TEST_F(TiffdumpInternalsPrint, SignedLongs)
{
    ASSERT_NO_FATAL_FAILURE(checkType<int32_t>(
        9, {0, -1, std::numeric_limits<int32_t>::min()},
        {"0", "-1", "-2147483648"}, {"0", "0xffffffff", "0x80000000"}));
}

/* IFD offsets are in hexadecimal with and without -h. */
TEST_F(TiffdumpInternalsPrint, DirectoryOffsets)
{
    ASSERT_NO_FATAL_FAILURE(
        checkType<uint32_t>(13, {0, 8, 0x12345}, {"0000", "0x08", "0x12345"}));
    ASSERT_NO_FATAL_FAILURE(checkType<uint64_t>(
        18, {0, 8, 0x123456789ULL}, {"00000000", "0x000008", "0x123456789"}));
}

/* See issue #1326.  LONG8 and SLONG8 are
 * in decimal even with -h, unlike SHORT and LONG. */
TEST_F(TiffdumpInternalsPrint, EightByteIntegers)
{
    ASSERT_NO_FATAL_FAILURE(checkType<uint64_t>(
        16, {0, 1099511627776ULL, std::numeric_limits<uint64_t>::max()},
        {"0", "1099511627776", "18446744073709551615"}));
    ASSERT_NO_FATAL_FAILURE(
        checkType<int64_t>(17, {0, -1, std::numeric_limits<int64_t>::min()},
                           {"0", "-1", "-9223372036854775808"}));
}

TEST_F(TiffdumpInternalsPrint, Rationals)
{
    ASSERT_NO_FATAL_FAILURE(checkType<uint32_t>(
        5, {1, 2, 0, 0, 5, 0, 4294967295U, 1},
        {"0.5", "Nan (0/0)", "Inf (5/0)", "4.29497e+09"}, 2));
}

/* See issue #1326.  A zero denominator
 * gives "Nan" whatever the numerator, unlike RATIONAL. */
TEST_F(TiffdumpInternalsPrint, SignedRationals)
{
    ASSERT_NO_FATAL_FAILURE(
        checkType<int32_t>(10, {-1, 2, 3, 0, 0, 0, 1, -4},
                           {"-0.5", "Nan (3/0)", "Nan (0/0)", "-0.25"}, 2));
}

TEST_F(TiffdumpInternalsPrint, FloatsAndDoubles)
{
    ASSERT_NO_FATAL_FAILURE(checkType<float>(
        11, {1.5F, -0.25F, 1e10F, std::numeric_limits<float>::infinity()},
        {"1.5", "-0.25", "1e+10", "inf"}));
    ASSERT_NO_FATAL_FAILURE(
        checkType<double>(12, {0.1, -1.5, 1e300}, {"0.1", "-1.5", "1e+300"}));
}

TEST_F(TiffdumpInternalsPrint, AnUnknownTypePrintsNothing)
{
    for (const uint16_t type :
         {uint16_t{0}, uint16_t{14}, uint16_t{19}, uint16_t{65535}})
    {
        SCOPED_TRACE(type);
        EXPECT_EQ(dataText<uint32_t>(type, {1, 2}, 2), "");
    }
}

} // namespace
