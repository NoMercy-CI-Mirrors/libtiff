/*
 * Tests of tool_postscript.h, with which the tests of fax2ps and tiff2ps read
 * what the tools write.  The PostScript here is written out in the test.
 */

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_postscript.h"

namespace
{

using Bytes = std::vector<uint8_t>;

Bytes bytes(std::initializer_list<uint8_t> values) { return Bytes(values); }

Bytes text(const std::string &value)
{
    return Bytes(value.begin(), value.end());
}

/* A two-page document with the line end @p eol. */
std::string document(const std::string &eol)
{
    const std::string lines[] = {"%!PS-Adobe-3.0",
                                 "%%Creator: fax2ps",
                                 "%%CreationDate: Mon Dec 28 12:00:00 2026",
                                 "%%BoundingBox: 0 0 612 792 ",
                                 "%%Pages: (atend)",
                                 "%%EndComments",
                                 "%%Page: 1 1",
                                 "10 20 translate",
                                 "%%Page: 2 2",
                                 "p",
                                 "%%Trailer",
                                 "%%Pages: 2",
                                 "%%EOF"};
    std::string result;
    for (const std::string &line : lines)
    {
        result += line + eol;
    }
    return result;
}

} // namespace

TEST(ToolPostScript, CommentsAreNamesAndValues)
{
    for (const char *eol : {"\n", "\r\n", "\r"})
    {
        const std::vector<pstool::Comment> comments =
            pstool::comments(document(eol));
        ASSERT_EQ(comments.size(), 10U) << eol;
        EXPECT_EQ(comments[0].name, "Creator");
        EXPECT_EQ(comments[0].value, "fax2ps");
        EXPECT_EQ(comments[2].name, "BoundingBox");
        EXPECT_EQ(comments[2].value, "0 0 612 792");
        EXPECT_EQ(comments[4].name, "EndComments");
        EXPECT_EQ(comments[4].value, "");
        EXPECT_EQ(comments[1].value, "Mon Dec 28 12:00:00 2026");
        EXPECT_EQ(pstool::commentValues(document(eol), "Pages"),
                  (std::vector<std::string>{"(atend)", "2"}));
        EXPECT_TRUE(pstool::commentValues(document(eol), "Title").empty());
    }
}

TEST(ToolPostScript, PagesEndAtTheNextPageOrTheTrailer)
{
    for (const std::string eol : {"\n", "\r\n", "\r"})
    {
        const std::vector<pstool::Page> pages = pstool::pages(document(eol));
        ASSERT_EQ(pages.size(), 2U);
        EXPECT_EQ(pages[0].label, "1 1");
        EXPECT_EQ(pages[0].body, "10 20 translate" + eol);
        EXPECT_EQ(pages[1].label, "2 2");
        EXPECT_EQ(pages[1].body, "p" + eol);
    }
    /* Without a trailer, and without a last line end. */
    const std::vector<pstool::Page> open =
        pstool::pages("%%Page: 1 1\nshowpage");
    ASSERT_EQ(open.size(), 1U);
    EXPECT_EQ(open[0].body, "showpage");
    EXPECT_TRUE(pstool::pages("showpage\n%%Trailer\n").empty());
    EXPECT_TRUE(pstool::pages("").empty());
}

TEST(ToolPostScript, NumbersOfALine)
{
    EXPECT_EQ(pstool::numbers("0 0 612 792"),
              (std::vector<double>{0, 0, 612, 792}));
    EXPECT_EQ(pstool::numbers("[4 0 0 -2 0 2] /a1 x 1.5 2e+06 0.25"),
              (std::vector<double>{4, 0, 0, -2, 0, 2, 1.5, 2e6, 0.25}));
    EXPECT_TRUE(pstool::numbers("(atend)").empty());
    EXPECT_TRUE(pstool::numbers("12px 1.2.3 % 5").empty());
    const std::vector<double> special = pstool::numbers("inf -inf nan");
    ASSERT_EQ(special.size(), 3U);
    EXPECT_TRUE(std::isinf(special[0]) && special[0] > 0);
    EXPECT_TRUE(std::isinf(special[1]) && special[1] < 0);
    EXPECT_TRUE(std::isnan(special[2]));
}

TEST(ToolPostScript, OperandsOfEveryOccurrence)
{
    const std::string program = "/translate {pop} def\r\n"
                                "0.000000 18.500000 translate\n"
                                "576 -5.5 scale\n1 0 translate 90 rotate\n"
                                "{ 7 scale } % 9 9 scale\n"
                                "gsave\nrotate\n"
                                "2\n3\nscale\n";
    using Operands = std::vector<std::vector<double>>;
    EXPECT_EQ(pstool::operands(program, "translate"),
              (Operands{{0, 18.5}, {1, 0}}));
    EXPECT_EQ(pstool::operands(program, "scale"),
              (Operands{{576, -5.5}, {7}, {2, 3}}));
    EXPECT_EQ(pstool::operands(program, "rotate"), (Operands{{90}, {}}));
    EXPECT_TRUE(pstool::operands(program, "moveto").empty());
}

TEST(ToolPostScript, TheTextAfterALine)
{
    const std::optional<std::string_view> rest =
        pstool::after("image\r\nexec\r\nAB\r\n", "exec");
    ASSERT_TRUE(rest.has_value());
    EXPECT_EQ(*rest, "AB\r\n");
    EXPECT_EQ(pstool::after("exec", "exec"), std::string_view());
    EXPECT_FALSE(pstool::after("/exec\n", "exec").has_value());
}

TEST(ToolPostScript, HexLinesStopAtTheFirstOtherText)
{
    EXPECT_EQ(pstool::hexLines("00fF\r\n12\r\nshowpage\r\n"), "00fF\r\n12\r\n");
    EXPECT_EQ(pstool::hexLines("0102>\nend\n"), "0102>");
    EXPECT_EQ(pstool::hexLines("0102\n"), "0102\n");
    EXPECT_EQ(pstool::hexLines("grestore\n"), "");
    EXPECT_EQ(pstool::hexLines(""), "");
}

TEST(ToolPostScript, HexData)
{
    EXPECT_EQ(pstool::decodeHex("00017f80FFff"),
              bytes({0x00, 0x01, 0x7F, 0x80, 0xFF, 0xFF}));
    EXPECT_EQ(pstool::decodeHex("A b\r\nc\tD\f>zz"), bytes({0xAB, 0xCD}));
    EXPECT_EQ(pstool::decodeHex("123>"), bytes({0x12, 0x30}));
    EXPECT_EQ(pstool::decodeHex(""), Bytes());
    EXPECT_EQ(pstool::decodeHex(">"), Bytes());
    EXPECT_FALSE(pstool::decodeHex("0g").has_value());
    EXPECT_FALSE(pstool::decodeHex("00~>").has_value());
}

TEST(ToolPostScript, Ascii85Groups)
{
    /* "Man " is 0x4D616E20 = 24*85^4 + 73*85^3 + 80*85^2 + 78*85 + 61. */
    EXPECT_EQ(pstool::decodeAscii85("9jqo^~>"), text("Man "));
    EXPECT_EQ(pstool::decodeAscii85("s8W-!~>"),
              bytes({0xFF, 0xFF, 0xFF, 0xFF}));
    EXPECT_EQ(pstool::decodeAscii85("!!!!!~>"), bytes({0, 0, 0, 0}));
    EXPECT_EQ(pstool::decodeAscii85("z9jqo^z~>"),
              text(std::string("\0\0\0\0Man \0\0\0\0", 12)));
    EXPECT_EQ(pstool::decodeAscii85("9j\r\n qo\t^\n~>rest"), text("Man "));
    EXPECT_EQ(pstool::decodeAscii85("~>"), Bytes());
}

TEST(ToolPostScript, Ascii85PartialGroups)
{
    EXPECT_EQ(pstool::decodeAscii85("F*2M7/c~>"), text("sure."));
    EXPECT_EQ(pstool::decodeAscii85("9`~>"), text("M"));
    EXPECT_EQ(pstool::decodeAscii85("9jn~>"), text("Ma"));
    EXPECT_EQ(pstool::decodeAscii85("9jqo~>"), text("Man"));
    EXPECT_EQ(pstool::decodeAscii85("!!~>"), bytes({0}));
    EXPECT_EQ(pstool::decodeAscii85("z!!!~>"), bytes({0, 0, 0, 0, 0, 0}));
}

TEST(ToolPostScript, Ascii85DataWhichTheFilterRefuses)
{
    for (const char *data : {
             "9jqo^",    /* no end mark */
             "9jqo^~",   /* half an end mark */
             "9jqo^~ >", /* broken end mark */
             "9jqo^9~>", /* a last group of one character */
             "9jzo^~>",  /* z inside a group */
             "9jqv^~>",  /* a character above 'u' */
             "s8W-\"~>", /* a group above 2^32 - 1 */
             "uu~>",     /* a partial group above it */
         })
    {
        EXPECT_FALSE(pstool::decodeAscii85(data).has_value()) << data;
    }
}

TEST(ToolPostScript, TheCreationDateIsBlanked)
{
    const std::string first = "%!PS\r\n%%CreationDate: Mon Dec 28 2026\r\n"
                              "%%Title: %%CreationDate: x\r\n";
    EXPECT_EQ(pstool::withoutCreationDate(first),
              "%!PS\r\n%%CreationDate:\r\n%%Title: %%CreationDate: x\r\n");
    EXPECT_EQ(pstool::withoutCreationDate("%%CreationDate: now\nshowpage"),
              "%%CreationDate:\nshowpage");
    EXPECT_EQ(pstool::withoutCreationDate(""), "");
}

TEST(ToolPostScript, TokensAreDividedAtThePostScriptDelimiters)
{
    const auto tokens = [](const std::string &program)
    { return pstool::tokens(program); };
    using Tokens = std::vector<std::string>;
    EXPECT_EQ(tokens("90 rotate/a 1 def"),
              (Tokens{"90", "rotate", "/a", "1", "def"}));
    EXPECT_EQ(tokens("/a/b //c"), (Tokens{"/a", "/b", "//c"}));
    EXPECT_EQ(tokens("a[1]b"), (Tokens{"a", "[", "1", "]", "b"}));
    EXPECT_EQ(tokens("x{y}z"), (Tokens{"x", "{", "y", "}", "z"}));
    EXPECT_EQ(tokens("d<</k 1>>e"), (Tokens{"d", "<<", "/k", "1", ">>", "e"}));
    EXPECT_EQ(tokens("s<0F>t"), (Tokens{"s", "<", "0F", ">", "t"}));
    EXPECT_EQ(tokens("m(a%b (c) \\) d)s"),
              (Tokens{"m", "(a%b (c) \\) d)", "s"}));
    EXPECT_EQ(tokens("1 %(2\n3%4\r\n5"), (Tokens{"1", "3", "5"}));
    /* Parentheses which do not pair on their line, as in ASCII85 data. */
    EXPECT_EQ(tokens("a(b\nc)d"), (Tokens{"a", "(", "b", "c", ")", "d"}));
    EXPECT_EQ(tokens("(\n%)\n2"), (Tokens{"(", "2"}));
    /* A backslash before a line end does not carry a string over it. */
    EXPECT_EQ(tokens("ab(c\\\n9 9 scale)d"),
              (Tokens{"ab", "(", "c\\", "9", "9", "scale", ")", "d"}));
    EXPECT_EQ(tokens("(\\\r)"), (Tokens{"(", "\\", ")"}));
    EXPECT_EQ(pstool::operands("90 rotate/a 1 def", "rotate"),
              (std::vector<std::vector<double>>{{90}}));
    EXPECT_TRUE(pstool::numbers("(12)").empty());
}

/* A token is a number only as a whole. */
TEST(ToolPostScript, TheNumberWhichATokenIs)
{
    EXPECT_EQ(pstool::number("-1.5"), std::optional<double>(-1.5));
    EXPECT_EQ(pstool::number("7.2e2"), std::optional<double>(720));
    for (const char *token : {"", "a", "1a", "[", "/1", "(1)"})
    {
        EXPECT_FALSE(pstool::number(token).has_value()) << token;
    }
}

TEST(ToolPostScript, CommentsOverAscii85Data)
{
    /* Lines of data may begin "%%". */
    const std::string program = "%%Page: 1 1\r\n"
                                "[ /Indexed /DeviceRGB 255\r\n"
                                "<~%%Pa\r\n"
                                "%%Trailer~>\r\n"
                                "%%BeginData\r\n"
                                "exec\r\n"
                                "%%Page: 9 9\r\n"
                                "abc~>\r\n"
                                "%%Trailer\r\n";
    const std::string text = pstool::withoutAscii85Data(program);
    EXPECT_EQ(text, "%%Page: 1 1\r\n"
                    "[ /Indexed /DeviceRGB 255\r\n"
                    "<~~>\r\n"
                    "%%BeginData\r\n"
                    "exec\r\n"
                    "~>\r\n"
                    "%%Trailer\r\n");
    EXPECT_EQ(pstool::comments(text).size(), 3U);
    EXPECT_EQ(pstool::pages(text).size(), 1U);
    EXPECT_EQ(pstool::comments(program).size(), 5U);
    /* Without an end mark, as before hexadecimal data, nothing goes. */
    const std::string hex = "exec\n00ff>\n%%Trailer\n";
    EXPECT_EQ(pstool::withoutAscii85Data(hex), hex);
    EXPECT_EQ(pstool::withoutAscii85Data(""), "");
}

TEST(ToolPostScript, Ascii85DataAfterItsStartMark)
{
    EXPECT_EQ(pstool::decodeAscii85("\n<~9jqo^~>"), text("Man "));
    EXPECT_EQ(pstool::decodeAscii85("<~~>"), Bytes());
    EXPECT_FALSE(pstool::decodeAscii85("9jqo^<~~>").has_value());
}
