/*
 * In-process tests of the text of the DSC comments of tiff2ps (tools/tiff2ps/
 * dsc.c): see test_tool_tiff2ps_internals.cpp.  The header and trailer are
 * tested by running the program, but for a title which ends in a UTF-8
 * character cut short, which is here.
 */

#include <array>
#include <cstddef>
#include <string>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"

using namespace tiff2psinternals;

namespace
{

/* The formatted text of @p value, at most @p avail bytes, and whether it has a
 * byte of 0x80 or above. */
struct Formatted
{
    std::string text;
    int has8bit;
};

Formatted format(const char *value, size_t avail, bool quoted = false)
{
    std::array<char, 64> out{};
    out.fill('#');
    int has8bit = -1;
    const size_t length = tiff2ps_PSFormatDSCText(out.data(), avail, value,
                                                  quoted ? 1 : 0, &has8bit);
    EXPECT_LE(length, avail);
    for (size_t i = length; i < out.size(); i++)
    {
        EXPECT_EQ(out[i], '#') << i;
    }
    return {std::string(out.data(), length), has8bit};
}

#define EXPECT_FORMAT(expected, high, ...)                                     \
    do                                                                         \
    {                                                                          \
        const Formatted found = format(__VA_ARGS__);                           \
        EXPECT_EQ(found.text, expected);                                       \
        EXPECT_EQ(found.has8bit, high);                                        \
    } while (0)

using Tiff2PsInternalsDsc = Tiff2psState;

/* Control characters other than TAB are dropped; all else is kept. */
TEST_F(Tiff2PsInternalsDsc, TheBytesWhichAreKept)
{
    for (int c = 0; c < 256; c++)
    {
        const bool control = c < ' ' || c == 127;
        EXPECT_EQ(tiff2ps_PSDSCTextByteKept(static_cast<unsigned char>(c)) != 0,
                  c == '\t' || !control)
            << c;
    }
}

TEST_F(Tiff2PsInternalsDsc, DroppedBytesAndEscapes)
{
    EXPECT_FORMAT("", 0, "", 32);
    EXPECT_FORMAT("ab\tc", 0,
                  "a\x01"
                  "b\tc\x7f\n",
                  32);
    EXPECT_FORMAT("a(b)\\c", 0, "a(b)\\c", 32);
    EXPECT_FORMAT("a\\(b\\)\\\\c", 0, "a(b)\\c", 32, true);
}

/* Neither an escape nor a character of two, three or four bytes is cut at the
 * limit. */
TEST_F(Tiff2PsInternalsDsc, TheLengthLimit)
{
    EXPECT_FORMAT("abc", 0, "abcd", 3);
    EXPECT_FORMAT("a", 0, "a(", 2, true);
    EXPECT_FORMAT("a\\(", 0, "a(", 3, true);
    for (const char *character :
         {"\xc3\xa9", "\xe2\x82\xac", "\xf0\x9d\x84\x9e"})
    {
        const std::string value = std::string("ab") + character;
        EXPECT_FORMAT("ab", 0, value.c_str(), value.size() - 1);
        EXPECT_FORMAT(value, 1, value.c_str(), value.size());
    }
}

/* A lead byte without all its continuation bytes, at the end of the text or
 * before another byte, is copied on its own, as is a lone continuation. */
TEST_F(Tiff2PsInternalsDsc, ACharacterCutShort)
{
    EXPECT_FORMAT("ab\xc3", 1, "ab\xc3", 32);
    EXPECT_FORMAT("ab\xe2\x82", 1, "ab\xe2\x82", 32);
    EXPECT_FORMAT("ab\xe2", 1, "ab\xe2\x82", 3);
    EXPECT_FORMAT("\xc3x", 1, "\xc3x", 32);
    EXPECT_FORMAT("\x80", 1, "\x80", 32);
    EXPECT_FORMAT("\xe2", 1,
                  "\xe2"
                  "A",
                  1);
}

/* The header takes such a title as it is. */
TEST_F(Tiff2PsInternalsDsc, TheHeaderKeepsATitleWhichEndsCutShort)
{
    static char title[] = "page \xe2\x82";
    tiff2ps_title = title;
    const std::string header =
        writtenBy([](std::FILE *fd) { tiff2ps_PSHead(fd, 72, 72, 0, 0); });
    EXPECT_NE(header.find("\n%%Title: page \xe2\x82\n"), std::string::npos)
        << header;
    EXPECT_NE(header.find("\n%%DocumentData: Clean8Bit\n"), std::string::npos)
        << header;
}

} // namespace
