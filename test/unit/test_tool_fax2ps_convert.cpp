/*
 * The rows which fax2ps draws: the run-length data of stated rows for each
 * fax scheme, for strips and bit orders, and for runs of every width; and the
 * reader of that data itself (tool_fax2ps.h).
 */

#include <cstddef>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tool_fax2ps.h"

using fax2psinputs::encodedPage;
using fax2psinputs::faxImage;
using fax2psinputs::handPage;
using fax2psinputs::Image;
using fax2psinputs::rleStrip;
using fax2psinputs::Rows;
using fax2psinputs::withShort;
using fax2pstool::fax2ps;
using fax2pstool::Files;
using fax2pstool::handPixels;
using fax2pstool::onlyPage;
using fax2pstool::pagePixels;
using fax2pstool::pixelsOf;
using fax2pstool::rowData;
using fax2pstool::trimmedRows;
using fax2tifftool::kBarCodes;
using fax2tifftool::kBlackCodes;
using fax2tifftool::kWhiteCodes;

#define SKIP_WITHOUT_G3() SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT")

namespace
{

/* The data of the rows of the only page of @p image. */
std::vector<std::string> converted(const Image &image)
{
    Files files;
    return rowData(onlyPage(fax2ps({}, {files.write({image})})));
}

/* A row of @p width pixels, white and black alternately in runs of
 * @p white and @p black. */
std::string striped(size_t width, size_t white, size_t black)
{
    std::string row(width, '.');
    for (size_t i = 0; i < width; i++)
    {
        row[i] = i % (white + black) < white ? '.' : '#';
    }
    return row;
}

} // namespace

/* ------------------------------ the reader ------------------------------- */

TEST(Fax2PsReader, TheSixtyFourPatternCharacters)
{
    const std::string all = fax2pstool::patternCharacters();
    ASSERT_EQ(all.size(), 64U);
    EXPECT_EQ(all.substr(0, 8), " !\"#$&'*");
    EXPECT_EQ(all.substr(58), "^_`abc");
}

TEST(Fax2PsReader, PatternsRunsAndLineBreaks)
{
    /* '#' is 3, "000011"; 'c' is 63. */
    EXPECT_EQ(pixelsOf("#"), "....##");
    EXPECT_EQ(pixelsOf("c"), "######");
    EXPECT_EQ(pixelsOf("k\nu"), "....####");
    EXPECT_EQ(pixelsOf("jt j"), std::string(8, '.') + std::string(8, '#'));
    EXPECT_EQ(pixelsOf("nd"), std::string(512, '#'));
    EXPECT_EQ(pixelsOf("#%"), "?");
}

TEST(Fax2PsReader, RowsAreNumberedFromZero)
{
    EXPECT_EQ(rowData("0 m(a)s\n1 m(b\nc)s\n"),
              (std::vector<std::string>{"a", "b\nc"}));
    EXPECT_EQ(rowData("1 m(a)s\n"), std::vector<std::string>{"number?"});
    EXPECT_TRUE(rowData("").empty());
}

/* ------------------------------- schemes --------------------------------- */

/* The rows of handPage(): white; four white, eight black, four white; black.
 * The first run of a row is white, the last white one is not written. */
TEST(Fax2PsRuns, GroupThreeOneDimensional)
{
    SKIP_WITHOUT_G3();
    const std::vector<std::string> data = converted(handPage());
    EXPECT_EQ(data, (std::vector<std::string>{"", "#c", "s"}));
    Files files;
    EXPECT_EQ(pagePixels(onlyPage(fax2ps({}, {files.write({handPage()})}))),
              handPixels());
}

/* The rows of handG32D(): kBarRow twice, and the same moved one pixel to the
 * right. */
TEST(Fax2PsRuns, GroupThreeTwoDimensional)
{
    SKIP_WITHOUT_G3();
    Image image = faxImage(16, 3, {fax2tifftool::handG32D()});
    image.entries.push_back(
        toolinputs::longEntry(TIFFTAG_GROUP3OPTIONS, {GROUP3OPT_2DENCODING}));
    const std::vector<std::string> data = converted(image);
    ASSERT_EQ(data.size(), 3U);
    EXPECT_EQ(data[0], "#c");
    EXPECT_EQ(data[1], "#c");
    const std::vector<std::string> expected =
        trimmedRows(fax2tifftool::handRows2D());
    EXPECT_EQ(pixelsOf(data[2]), expected[2]);
    /* Five white, then eight black: one pattern ending in black, a run of 4
     * black, then three black and three white. */
    EXPECT_EQ(data[2], "!u[");
}

TEST(Fax2PsRuns, GroupFour)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const std::vector<std::string> data = converted(
        faxImage(16, 3, {fax2tifftool::handG4()}, COMPRESSION_CCITTFAX4));
    EXPECT_EQ(data, (std::vector<std::string>{"#c", "#c", "!u["}));
}

/* Compression 2: each row's code words end at a byte boundary. */
TEST(Fax2PsRuns, ModifiedHuffman)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTRLE, "CCITT modified Huffman");
    const std::vector<std::string> data = converted(
        faxImage(16, 3, {rleStrip({kWhiteCodes, kBarCodes, kBlackCodes})},
                 COMPRESSION_CCITTRLE));
    EXPECT_EQ(data, (std::vector<std::string>{"", "#c", "s"}));
}

/* -------------------------- strips and bit order -------------------------- */

/* The rows of the strips are numbered on, from 0. */
TEST(Fax2PsRuns, RowsOfSeveralStrips)
{
    SKIP_WITHOUT_G3();
    const Image image = faxImage(
        16, 6,
        {fax2tifftool::handG3(), fax2tifftool::packBits(fax2tifftool::g3Lines(
                                     {kBlackCodes, kBlackCodes, kBarCodes}))});
    EXPECT_EQ(converted(image),
              (std::vector<std::string>{"", "#c", "s", "s", "s", "#c"}));
}

/* The bytes of a strip of FillOrder 2 are taken with the least significant
 * bit first. */
TEST(Fax2PsRuns, FillOrderTwo)
{
    SKIP_WITHOUT_G3();
    const toolinputs::Bytes reversed =
        fax2tifftool::reverseEachByte(fax2tifftool::handG3());
    const Image image = withShort(faxImage(16, 3, {reversed}),
                                  TIFFTAG_FILLORDER, FILLORDER_LSB2MSB);
    EXPECT_EQ(converted(image), (std::vector<std::string>{"", "#c", "s"}));
}

/* A MinIsBlack image is drawn as a MinIsWhite one: the runs which the data
 * calls black are painted, though 0 is black here and the image is white where
 * it is painted.
 * See issue #1311. */
TEST(Fax2PsRuns, MinIsBlackIsNotInverted)
{
    SKIP_WITHOUT_G3();
    Image image = handPage();
    image.photometric = PHOTOMETRIC_MINISBLACK;
    EXPECT_EQ(converted(image), (std::vector<std::string>{"", "#c", "s"}));
}

/* ------------------------------ run widths ------------------------------- */

/* A run of each width which has a character of its own, and runs which are
 * split into several. */
TEST(Fax2PsRuns, LongRunsAreOneCharacterForEachPowerOfTwo)
{
    SKIP_WITHOUT_G3();
    const struct
    {
        size_t white;
        size_t black;
        const char *data;
    } cases[] = {
        {0, 1728, "nnnpq"}, {0, 512, "n"},       {0, 256, "o"},
        {0, 128, "p"},      {0, 64, "q"},        {0, 32, "r"},
        {0, 16, "s"},       {0, 8, "t"},         {8, 8, "jt"},
        {16, 16, "is"},     {32, 32, "hr"},      {64, 64, "gq"},
        {128, 128, "fp"},   {256, 256, "eo"},    {512, 512, "dn"},
        {1024, 24, "ddst"}, {1728, 1, "dddfgC"},
    };
    for (const auto &item : cases)
    {
        const size_t width = item.white + item.black;
        const std::string row =
            std::string(item.white, '.') + std::string(item.black, '#');
        ASSERT_EQ(row.size(), width);
        const std::vector<std::string> data = converted(encodedPage({row}));
        ASSERT_EQ(data.size(), 1U) << width;
        EXPECT_EQ(data[0], item.data) << item.white << " " << item.black;
        EXPECT_EQ(pixelsOf(data[0]), row) << data[0];
    }
}

/* Runs of 6 pixels or less are packed into patterns of six, and runs of 7 and
 * more are written in the largest widths first. */
TEST(Fax2PsRuns, PixelsOfShortAndMixedRuns)
{
    SKIP_WITHOUT_G3();
    const Rows rows = {striped(40, 1, 1),   striped(40, 6, 1),
                       striped(40, 7, 7),   striped(40, 3, 9),
                       striped(40, 13, 2),  std::string(39, '#') + ".",
                       std::string(40, '.')};
    Files files;
    EXPECT_EQ(
        pagePixels(onlyPage(fax2ps({}, {files.write({encodedPage(rows)})}))),
        trimmedRows(rows));
}

/* The last run of a row is lost beyond the six pixels of a pattern when it is
 * black, the pattern before it has taken some of it and more than six pixels
 * are left: a row of one white and fifteen black pixels is drawn as one white
 * and five black.  A whole black run, or one with six pixels or less left, is
 * drawn.
 * See issue #1311. */
TEST(Fax2PsRuns, ABlackRunAtTheEndOfARowIsCutShort)
{
    SKIP_WITHOUT_G3();
    const struct
    {
        size_t white;
        const char *data;
        size_t drawn; /* black pixels drawn */
    } cases[] = {{1, "B", 5},
                 {4, "#", 2},
                 {6, " tS", 10},
                 {9, "jBS", 7},
                 {10, "j2S", 6}};
    for (const auto &item : cases)
    {
        const std::string row =
            std::string(item.white, '.') + std::string(16 - item.white, '#');
        const std::vector<std::string> data = converted(encodedPage({row}));
        ASSERT_EQ(data.size(), 1U) << item.white;
        EXPECT_EQ(data[0], item.data) << item.white;
        EXPECT_EQ(pixelsOf(data[0]),
                  std::string(item.white, '.') + std::string(item.drawn, '#'))
            << item.white;
    }
}

/* The same in a longer row, of one white and 39 black pixels: five black are
 * drawn.
 * See issue #1311. */
TEST(Fax2PsRuns, ABlackRunAfterAShortWhiteOneIsCutShort)
{
    SKIP_WITHOUT_G3();
    const std::vector<std::string> data =
        converted(encodedPage({"." + std::string(39, '#')}));
    ASSERT_EQ(data.size(), 1U);
    EXPECT_EQ(pixelsOf(data[0]), ".#####");
}

/* A final pattern is filled with white. */
TEST(Fax2PsRuns, APatternEndsWithWhite)
{
    SKIP_WITHOUT_G3();
    EXPECT_EQ(converted(encodedPage({"#..............."})),
              std::vector<std::string>{"C"});
    EXPECT_EQ(converted(encodedPage({".#.............."})),
              std::vector<std::string>{"3"});
}

/* ---------------------------- the test image ----------------------------- */

TEST(Fax2PsRuns, TheTestImage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const fax2pstool::ToolResult result =
        fax2ps({}, {tifftest::imagePath("testfax4.tiff")});
    const std::string body = onlyPage(result);
    /* 2453 by 3369 pixels at 300 per inch. */
    EXPECT_EQ(fax2pstool::boundingBox(result.output), "0 0 588 808");
    EXPECT_TRUE(fax2pstool::placedAt(body, 0, 808.56, 0.24, -0.24));
    const std::vector<std::string> pixels = pagePixels(body);
    ASSERT_EQ(pixels.size(), 3369U);
    size_t black = 0;
    for (const std::string &row : pixels)
    {
        EXPECT_LE(row.size(), 2453U);
        black += row.find('#') != std::string::npos ? 1 : 0;
    }
    EXPECT_GT(black, 0U);
}
