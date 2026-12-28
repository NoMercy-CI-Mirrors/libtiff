/*
 * In-process tests of the ASCII85 encoding of tiff2ps (tools/tiff2ps/
 * ascii85.c): see test_tool_tiff2ps_internals.cpp.  The text is compared with
 * the encoding worked out by hand, and decoded with the decoder of
 * tool_postscript.h, which is written from the PostScript definition of the
 * filter.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"

using namespace tiff2psinternals;

namespace
{

/* The text written for @p bytes, put one at a time, and the end mark. */
std::string encoded(const Bytes &bytes)
{
    return writtenBy(
        [&](std::FILE *fd)
        {
            tiff2ps_Ascii85Init();
            for (const uint8_t byte : bytes)
            {
                tiff2ps_Ascii85Put(byte, fd);
            }
            tiff2ps_Ascii85Flush(fd);
        });
}

Bytes text(const std::string &characters)
{
    return Bytes(characters.begin(), characters.end());
}

void expectDecodes(const std::string &written, const Bytes &bytes)
{
    const std::optional<Bytes> decoded = pstool::decodeAscii85(written);
    ASSERT_TRUE(decoded) << written;
    EXPECT_EQ(*decoded, bytes) << written;
}

using Tiff2PsInternalsAscii85 = Tiff2psState;

/* "Man " is the number 0x4D616E20, which is "9jqo^" in base 85 from '!'. */
TEST_F(Tiff2PsInternalsAscii85, WholeGroups)
{
    EXPECT_EQ(encoded(text("Man ")), "9jqo^~>\n");
    EXPECT_EQ(encoded(text("Man Man ")), "9jqo^9jqo^~>\n");
    EXPECT_EQ(encoded(Bytes()), "~>\n");
}

TEST_F(Tiff2PsInternalsAscii85, AGroupOfZerosIsZ)
{
    EXPECT_EQ(encoded(Bytes(4)), "z~>\n");
    const Bytes man = text("Man ");
    Bytes bytes(8);
    std::copy(man.begin(), man.end(), bytes.begin());
    EXPECT_EQ(encoded(bytes), "9jqo^z~>\n");
}

/* n pending bytes are n + 1 characters, and never 'z'. */
TEST_F(Tiff2PsInternalsAscii85, OneToThreePendingBytes)
{
    EXPECT_EQ(encoded(text("M")), "9`~>\n");
    EXPECT_EQ(encoded(text("Ma")), "9jn~>\n");
    EXPECT_EQ(encoded(text("Man")), "9jqo~>\n");
    EXPECT_EQ(encoded(Bytes(1)), "!!~>\n");
    EXPECT_EQ(encoded(Bytes(2)), "!!!~>\n");
    EXPECT_EQ(encoded(Bytes(3)), "!!!!~>\n");
    for (size_t length = 1; length <= 7; length++)
    {
        const Bytes bytes = counted(static_cast<uint32_t>(length), 1).data;
        expectDecodes(encoded(bytes), bytes);
    }
}

/* A line is 72 characters; the count goes on from one group to the next, and a
 * 'z' is one character. */
TEST_F(Tiff2PsInternalsAscii85, LinesAreBrokenAfterSeventyTwoCharacters)
{
    const Bytes ones(80, 0xff);
    std::string groups;
    for (size_t i = 0; i < 20; i++)
    {
        groups += "s8W-!";
    }
    EXPECT_EQ(encoded(ones),
              groups.substr(0, 72) + '\n' + groups.substr(72) + "~>\n");

    const std::string zeros = encoded(Bytes(4 * 80));
    EXPECT_EQ(zeros,
              std::string(72, 'z') + '\n' + std::string(8, 'z') + "~>\n");
}

/* The block encoder writes into the caller's buffer, whose size its comment
 * gives as 6 * (n / 4) + 8. */
std::string block(const Bytes &bytes, bool end = true)
{
    std::vector<uint8_t> buffer(6 * (bytes.size() / 4) + 8 + 1, 0x55);
    const tsize_t length =
        tiff2ps_Ascii85EncodeBlock(buffer.data(), end ? 1U : 0U, bytes.data(),
                                   static_cast<tsize_t>(bytes.size()));
    EXPECT_GE(length, 0);
    EXPECT_LT(static_cast<size_t>(length), buffer.size());
    EXPECT_EQ(buffer.back(), 0x55);
    return std::string(buffer.begin(), buffer.begin() + length);
}

TEST_F(Tiff2PsInternalsAscii85, BlocksOfEveryLength)
{
    tiff2ps_Ascii85Init();
    EXPECT_EQ(block(text("Man ")), "9jqo^~>\n");
    EXPECT_EQ(block(text("Man Ma")), "9jqo^9jn~>\n");
    EXPECT_EQ(block(Bytes(4)), "z~>\n");
    EXPECT_EQ(block(Bytes(2)), "!!!~>\n");
    EXPECT_EQ(block(text("M"), false), "9`");
    EXPECT_EQ(block(text("Man"), false), "9jqo");
    for (size_t length = 1; length <= 12; length++)
    {
        tiff2ps_Ascii85Init();
        const Bytes bytes = counted(static_cast<uint32_t>(length), 1).data;
        expectDecodes(block(bytes), bytes);
    }
}

/* No data gives the end mark alone, or nothing. */
TEST_F(Tiff2PsInternalsAscii85, ABlockWithoutData)
{
    std::vector<uint8_t> buffer(8);
    EXPECT_EQ(tiff2ps_Ascii85EncodeBlock(buffer.data(), 1, nullptr, 0), 3);
    EXPECT_EQ(std::string(buffer.begin(), buffer.begin() + 3), "~>\n");
    EXPECT_EQ(tiff2ps_Ascii85EncodeBlock(buffer.data(), 0, nullptr, 0), 0);
}

/* The break follows the group which reaches the 72nd character, so a line may
 * be longer, and the count goes on from one call to the next. */
TEST_F(Tiff2PsInternalsAscii85, BlockLineBreaksGoOnAcrossCalls)
{
    std::string groups;
    for (size_t i = 0; i < 16; i++)
    {
        groups += "s8W-!";
    }
    tiff2ps_Ascii85Init();
    EXPECT_EQ(block(Bytes(32, 0xff), false), groups.substr(0, 40));
    EXPECT_EQ(block(Bytes(32, 0xff), false),
              groups.substr(40, 35) + '\n' + groups.substr(75));
}

} // namespace
