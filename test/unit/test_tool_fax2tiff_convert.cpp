/*
 * What fax2tiff (tools/fax2tiff.c) decodes: Group 3 one- and two-dimensional
 * and Group 4 input, with and without EOL codes and fill bits, in either bit
 * order, and the input options which choose between them.  The expected rows
 * are stated as pixels; the output is read back with the library.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_fax2tiff.h"

namespace
{

using namespace fax2tifftool;

/* The only page of the output of a run with @p options on @p bytes, which
 * succeeded without a message. */
Page converted(const Bytes &bytes, const std::vector<std::string> &options)
{
    Files files;
    EXPECT_TRUE(quiet(files.convert(bytes, options)));
    EXPECT_EQ(pages(files.out), 1);
    return page(files.out);
}

/* The pixels of the output of a run, whatever its status. */
Bytes pixelsOf(const Bytes &bytes, const std::vector<std::string> &options)
{
    Files files;
    const ToolResult r = files.convert(bytes, options);
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    return page(files.out).pixels;
}

TEST(Fax2TiffConvert, TheHandWrittenStreamIsTheBytesStated)
{
    EXPECT_EQ(handG3(), (Bytes{0x00, 0x1a, 0x80, 0x06, 0xc5, 0xb0, 0x01, 0x35,
                               0x05, 0xc0}));
    EXPECT_EQ(handG3WithoutEol(), (Bytes{0xaa, 0xc5, 0xb3, 0x50, 0x5c}));
    EXPECT_EQ(handG32D(),
              (Bytes{0x00, 0x1d, 0x8b, 0x60, 0x02, 0xe0, 0x02, 0x6e}));
    EXPECT_EQ(handG4(), (Bytes{0x36, 0x2f, 0xb7, 0x00, 0x10, 0x01}));
    EXPECT_EQ(pixelBytes(handRows()),
              (Bytes{0x00, 0x00, 0x0f, 0xf0, 0xff, 0xff}));
}

TEST(Fax2TiffConvert, HandWrittenGroup3RowsAreDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Page out = converted(handG3(), narrow());
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.width, 16U);
    EXPECT_EQ(out.length, 3U);
    EXPECT_EQ(out.pixels, pixelBytes(handRows()));
}

TEST(Fax2TiffConvert, RowsWithoutEolCodesAreDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    /* The library says so, and the tool silences its warnings without
     * "-v". */
    EXPECT_TRUE(quiet(files.convert(handG3WithoutEol(), narrow())));
    EXPECT_EQ(page(files.out).pixels, pixelBytes(handRows()));
}

/* "-L", the default, takes the first bit of each byte from its least
 * significant bit; "-M" from its most significant.  The later option
 * wins. */
TEST(Fax2TiffConvert, BitOrderOfTheInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Bytes msb = handG3();
    const Bytes lsb = reverseEachByte(msb);
    const Bytes expected = pixelBytes(handRows());
    EXPECT_EQ(pixelsOf(lsb, {"-X", "16"}), expected);
    EXPECT_EQ(pixelsOf(lsb, {"-L", "-X", "16"}), expected);
    EXPECT_EQ(pixelsOf(msb, {"-M", "-X", "16"}), expected);
    EXPECT_EQ(pixelsOf(msb, {"-L", "-M", "-X", "16"}), expected);
    EXPECT_EQ(pixelsOf(lsb, {"-M", "-L", "-X", "16"}), expected);
    EXPECT_NE(pixelsOf(msb, {"-X", "16"}), expected);
    EXPECT_NE(pixelsOf(msb, {"-M", "-L", "-X", "16"}), expected);
    EXPECT_NE(pixelsOf(lsb, {"-M", "-X", "16"}), expected);
}

/* The rows which the library's streams hold: the rows of the hand-written
 * streams and some with longer runs, over two widths' worth of bytes. */
Rows libraryRows()
{
    return {kWhiteRow,          kBarRow,
            kBlackRow,          kShiftedRow,
            "#.#.#.#.#.#.#.#.", "########........",
            "###.............", ".............###",
            "................", "################"};
}

struct StreamCase
{
    const char *name;
    Scheme scheme;
    std::vector<std::string> options;
};

class Fax2TiffStreams : public testing::TestWithParam<StreamCase>
{
};

/* Each is read with the bit order which it was written in. */
TEST_P(Fax2TiffStreams, TheRowsAreThoseWritten)
{
    const StreamCase &c = GetParam();
    SKIP_WITHOUT_CODEC(c.scheme.compression, "CCITT");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    for (const bool lsb : {false, true})
    {
        SCOPED_TRACE(lsb ? "-L" : "-M");
        Scheme scheme = c.scheme;
        scheme.fillOrder = lsb ? FILLORDER_LSB2MSB : FILLORDER_MSB2LSB;
        const Bytes stream = libraryStream(libraryRows(), scheme);
        ASSERT_FALSE(stream.empty());
        const std::vector<std::string> options =
            joined({lsb ? "-L" : "-M", "-X", "16"}, c.options);
        const Page out = converted(stream, options);
        ASSERT_TRUE(out.opened);
        EXPECT_EQ(out.length, libraryRows().size());
        EXPECT_EQ(out.pixels, pixelBytes(libraryRows()));
    }
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Fax2TiffStreams,
    testing::Values(
        StreamCase{"Group3", {COMPRESSION_CCITTFAX3, 0}, {}},
        StreamCase{"Group3Filled",
                   {COMPRESSION_CCITTFAX3, GROUP3OPT_FILLBITS},
                   {"-A"}},
        StreamCase{"Group3WithoutEol",
                   {COMPRESSION_CCITTFAX3, 0, FAXMODE_NORTC | FAXMODE_NOEOL},
                   {}},
        StreamCase{
            "Group32D", {COMPRESSION_CCITTFAX3, GROUP3OPT_2DENCODING}, {"-2"}},
        StreamCase{
            "Group32DFilled",
            {COMPRESSION_CCITTFAX3, GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS},
            {"-2", "-A"}},
        StreamCase{"Group4", {COMPRESSION_CCITTFAX4}, {"-4"}}),
    [](const testing::TestParamInfo<StreamCase> &param)
    { return param.param.name; });

TEST(Fax2TiffConvert, HandWrittenTwoDimensionalRowsAreDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Bytes expected = pixelBytes(handRows2D());
    EXPECT_EQ(pixelsOf(handG32D(), narrow({"-2"})), expected);
    /* The later of "-1" and "-2" wins. */
    EXPECT_EQ(pixelsOf(handG32D(), narrow({"-1", "-2"})), expected);
    EXPECT_NE(pixelsOf(handG32D(), narrow()), expected);
    EXPECT_NE(pixelsOf(handG32D(), narrow({"-2", "-1"})), expected);
}

TEST(Fax2TiffConvert, HandWrittenGroup4RowsAreDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Bytes expected = pixelBytes(handRows2D());
    EXPECT_EQ(pixelsOf(handG4(), narrow({"-4"})), expected);
    /* The later of "-3" and "-4" wins. */
    EXPECT_EQ(pixelsOf(handG4(), narrow({"-3", "-4"})), expected);
    EXPECT_NE(pixelsOf(handG4(), narrow()), expected);
    EXPECT_NE(pixelsOf(handG4(), narrow({"-4", "-3"})), expected);
    /* "-2" and "-A" are of Group 3 and change nothing here. */
    EXPECT_EQ(pixelsOf(handG4(), narrow({"-4", "-2", "-A"})), expected);
}

/* The decoder finds fill bits for itself, so "-A" and "-P" change nothing,
 * whether the input has fill bits or not. */
TEST(Fax2TiffConvert, FillBitOptionsChangeNothing)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Bytes aligned =
        packBits(g3AlignedLines({kWhiteCodes, kBarCodes, kBlackCodes}));
    ASSERT_NE(aligned, handG3());
    for (const Bytes &stream : {handG3(), aligned})
    {
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{}, std::vector<std::string>{"-A"},
              std::vector<std::string>{"-P"},
              std::vector<std::string>{"-A", "-P"},
              /* "-U" changes nothing, with or without "-A". */
              std::vector<std::string>{"-A", "-U"}})
        {
            EXPECT_EQ(pixelsOf(stream, narrow(options)),
                      pixelBytes(handRows()));
        }
    }
}

/* "-U" says that the input is uncompressed, which the library does not
 * support: it is accepted and changes nothing.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffConvert, UncompressedInputOptionChangesNothing)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files plain;
    Files uncompressed;
    EXPECT_TRUE(quiet(plain.convert(handG3(), narrow())));
    EXPECT_TRUE(quiet(uncompressed.convert(handG3(), narrow({"-U"}))));
    ASSERT_TRUE(fileExists(uncompressed.out));
    EXPECT_EQ(readFile(uncompressed.out), readFile(plain.out));
}

/* "-B" and "-W" say which value of the input is black, and are documented
 * so; the decoder takes no notice.  ("-W" is the default.)
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffConvert, InputPhotometricOptionsChangeNothing)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files plain;
    Files black;
    Files white;
    EXPECT_TRUE(quiet(plain.convert(handG3(), narrow())));
    EXPECT_TRUE(quiet(black.convert(handG3(), narrow({"-B"}))));
    EXPECT_TRUE(quiet(white.convert(handG3(), narrow({"-B", "-W"}))));
    ASSERT_TRUE(fileExists(black.out));
    EXPECT_EQ(page(black.out).photometric, PHOTOMETRIC_MINISWHITE);
    EXPECT_EQ(readFile(black.out), readFile(plain.out));
    EXPECT_EQ(readFile(white.out), readFile(plain.out));
}

/* The width of the input is that of "-X": the rows of the hand-written stream
 * are padded with white, or cut. */
TEST(Fax2TiffConvert, RowsArePaddedOrCutToTheWidth)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Page wide = converted(handG3(), {"-M", "-X", "24"});
    ASSERT_TRUE(wide.opened);
    EXPECT_EQ(wide.width, 24U);
    EXPECT_EQ(wide.pixels, pixelBytes({"........................",
                                       "....########............",
                                       "################........"}));
}

/* A row which is wider than "-X" loses the whole of the run which crosses the
 * edge, not only what is beyond it: cut to 8 pixels, the rows of 4 white and
 * 8 black and of 16 black are white.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffConvert, ARunWhichCrossesTheWidthIsLost)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Page cut = converted(handG3(), {"-M", "-X", "8"});
    ASSERT_TRUE(cut.opened);
    EXPECT_EQ(cut.width, 8U);
    EXPECT_EQ(cut.pixels, pixelBytes(Rows(3, "........")));
}

/* The default width is 1728. */
TEST(Fax2TiffConvert, TheDefaultWidthIs1728)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Page out = converted(handG3(), {"-M"});
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.width, 1728U);
    Rows rows(3, std::string(1728, '.'));
    for (size_t i = 0; i < 3; i++)
    {
        rows[i].replace(0, 16, handRows()[i]);
    }
    EXPECT_EQ(out.pixels, pixelBytes(rows));
}

} // namespace
