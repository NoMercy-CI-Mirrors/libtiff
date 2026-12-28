/*
 * What fax2tiff (tools/fax2tiff.c) writes: the tags of a page and the bytes of
 * its strips for each output option.  The strips are stated with the first
 * bit of each byte in its most significant bit, as "-m" writes them; without
 * it the file holds each byte reversed.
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

/* The output of a run on handG3() with "-m" and @p more, which succeeds
 * without a message. */
class Written
{
  public:
    explicit Written(const std::vector<std::string> &more,
                     const Bytes &bytes = handG3())
    {
        EXPECT_TRUE(quiet(files.convert(bytes, joined(narrow({"-m"}), more))));
        page = fax2tifftool::page(files.out);
        data = strip(files.out);
    }

    Files files;
    Page page;
    Bytes data;
};

/* The strips of handRows() in the forms of the output. */
Bytes oneDimensional() { return handG3(); }
Bytes eolAligned()
{
    return {0x00, 0x01, 0xa8, 0x00, 0x01, 0xb1,
            0x6c, 0x00, 0x01, 0x35, 0x05, 0xc0};
}
Bytes twoDimensional()
{
    return {0x00, 0x1d, 0x40, 0x02, 0x36, 0x2c, 0x00, 0x44, 0xd4, 0x17};
}
Bytes group4() { return {0x9b, 0x16, 0x4d, 0x41, 0x70, 0x01, 0x00, 0x10}; }

TEST(Fax2TiffTags, EveryTagOfADefaultPage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    EXPECT_TRUE(quiet(files.convert(handG3(), narrow())));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.width, 16U);
    EXPECT_EQ(out.length, 3U);
    EXPECT_EQ(out.compression, COMPRESSION_CCITTFAX3);
    EXPECT_EQ(out.photometric, PHOTOMETRIC_MINISWHITE);
    EXPECT_EQ(out.fillOrder, FILLORDER_LSB2MSB);
    EXPECT_EQ(out.rowsPerStrip, 0xFFFFFFFFU);
    EXPECT_EQ(out.strips, 1U);
    EXPECT_EQ(out.group3Options, 0U);
    EXPECT_EQ(out.badFaxLines, 0U);
    EXPECT_EQ(out.cleanFaxData, CLEANFAXDATA_CLEAN);
    EXPECT_EQ(out.badFaxRun, 0U);
    EXPECT_EQ(out.pageNumber, (std::pair<uint16_t, uint16_t>{0, 1}));
    EXPECT_EQ(out.xResolution, 204.0F);
    EXPECT_EQ(out.yResolution, 196.0F);
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_RESOLUTIONUNIT), RESUNIT_INCH);
    const char *software = nullptr;
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_SOFTWARE, &software), 1);
    EXPECT_STREQ(software, "fax2tiff");
    /* The default output is one-dimensional and not EOL-aligned, although
     * the usage text says that "-6" and "-a" are the defaults.
     * TODO(maintainer): cite the issue number once filed. */
    EXPECT_EQ(strip(files.out), reverseEachByte(oneDimensional()));
}

TEST(Fax2TiffTags, FillOrderOfTheOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Written msb({});
    EXPECT_EQ(msb.page.fillOrder, FILLORDER_MSB2LSB);
    EXPECT_EQ(msb.data, oneDimensional());
    /* The later of "-m" and "-l" wins. */
    const Written lsb({"-l"});
    EXPECT_EQ(lsb.page.fillOrder, FILLORDER_LSB2MSB);
    EXPECT_EQ(lsb.data, reverseEachByte(oneDimensional()));
    const Written again({"-l", "-m"});
    EXPECT_EQ(again.data, oneDimensional());
}

TEST(Fax2TiffTags, EolAlignmentAndDimensions)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    ASSERT_EQ(eolAligned(),
              packBits(g3AlignedLines({kWhiteCodes, kBarCodes, kBlackCodes})));
    const Written filled({"-a"});
    EXPECT_EQ(filled.page.group3Options, GROUP3OPT_FILLBITS);
    EXPECT_EQ(filled.data, eolAligned());
    const Written unfilled({"-a", "-p"});
    EXPECT_EQ(unfilled.page.group3Options, 0U);
    EXPECT_EQ(unfilled.data, oneDimensional());
    const Written two({"-6"});
    EXPECT_EQ(two.page.group3Options, GROUP3OPT_2DENCODING);
    EXPECT_EQ(two.data, twoDimensional());
    const Written one({"-6", "-5"});
    EXPECT_EQ(one.page.group3Options, 0U);
    EXPECT_EQ(one.data, oneDimensional());
    const Written both({"-6", "-a"});
    EXPECT_EQ(both.page.group3Options,
              GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS);
    EXPECT_EQ(both.data, (Bytes{0x00, 0x01, 0xd4, 0x00, 0x01, 0x1b, 0x16, 0x00,
                                0x01, 0x13, 0x50, 0x5c}));
    for (const Written *out : {&filled, &two, &both})
    {
        EXPECT_EQ(out->page.pixels, pixelBytes(handRows()));
    }
}

/* In two-dimensional output, the line coded alone recurs every fourth line
 * above 150 lines/inch and every second line otherwise, so "-R" changes the
 * data. */
TEST(Fax2TiffTags, TheResolutionSetsTheTwoDimensionalSchedule)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Bytes six = packBits(g3Lines(
        {kBarCodes, kBarCodes, kBarCodes, kBarCodes, kBarCodes, kBarCodes}));
    const Bytes four = {0x00, 0x1d, 0x8b, 0x60, 0x02, 0xe0, 0x02, 0xe0,
                        0x02, 0xe0, 0x03, 0xb1, 0x6c, 0x00, 0x5c};
    const Bytes two = {0x00, 0x1d, 0x8b, 0x60, 0x02, 0xe0, 0x03, 0xb1, 0x6c,
                       0x00, 0x5c, 0x00, 0x76, 0x2d, 0x80, 0x0b, 0x80};
    EXPECT_EQ(Written({"-6"}, six).data, four);
    EXPECT_EQ(Written({"-6", "-R", "151"}, six).data, four);
    EXPECT_EQ(Written({"-6", "-R", "150"}, six).data, two);
    EXPECT_EQ(Written({"-6", "-R", "98"}, six).data, two);
    EXPECT_EQ(Written({"-6", "-R", "98"}, six).page.yResolution, 98.0F);
}

/* "-u" asks for uncompressed output, which the library does not write: the
 * tag claims it and the data is coded as without it.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffTags, UncompressedOutputIsOnlyATag)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Written three({"-u"});
    EXPECT_EQ(three.page.group3Options, GROUP3OPT_UNCOMPRESSED);
    EXPECT_EQ(three.data, oneDimensional());
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const Written four({"-8", "-u"});
    EXPECT_EQ(four.page.group4Options, GROUP4OPT_UNCOMPRESSED);
    EXPECT_EQ(four.data, group4());
}

TEST(Fax2TiffTags, Group4Output)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const Written out({"-8"});
    EXPECT_EQ(out.page.compression, COMPRESSION_CCITTFAX4);
    EXPECT_EQ(out.page.group4Options, 0U);
    EXPECT_EQ(out.page.rowsPerStrip, 0xFFFFFFFFU);
    EXPECT_EQ(out.data, group4());
    EXPECT_EQ(out.page.pixels, pixelBytes(handRows()));
    /* The bad line tags are not written. */
    const Output output(out.files.out);
    ASSERT_NE(output.tif, nullptr);
    uint32_t count = 0;
    EXPECT_NE(TIFFGetField(output.tif, TIFFTAG_BADFAXLINES, &count), 1);
    /* The later of "-7" and "-8" wins. */
    const Written three({"-8", "-7"});
    EXPECT_EQ(three.page.compression, COMPRESSION_CCITTFAX3);
    EXPECT_EQ(three.data, oneDimensional());
}

/* "-c" ends a strip with the six EOL codes of RTC and writes no bad line
 * tags; "-f", the default, does neither. */
TEST(Fax2TiffTags, ClassicAndClassF)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Written classic({"-c"});
    EXPECT_EQ(classic.data, (Bytes{0x00, 0x1a, 0x80, 0x06, 0xc5, 0xb0, 0x01,
                                   0x35, 0x05, 0xc0, 0x00, 0x10, 0x01, 0x00,
                                   0x10, 0x01, 0x00, 0x10, 0x01, 0x00}));
    EXPECT_FALSE(classic.page.badFaxLines.has_value());
    EXPECT_FALSE(classic.page.cleanFaxData.has_value());
    EXPECT_FALSE(classic.page.badFaxRun.has_value());
    const Written classF({"-c", "-f"});
    EXPECT_EQ(classF.data, oneDimensional());
    EXPECT_EQ(classF.page.badFaxLines, 0U);
}

/* "-c" applies to Group 4 output too: the Group 3 RTC follows its EOFB.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffTags, ClassicGroup4HasTheGroup3RtcAfterItsEndOfBlock)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const Written out({"-8", "-c"});
    const Bytes plain = group4();
    ASSERT_GT(out.data.size(), plain.size());
    EXPECT_EQ(Bytes(out.data.begin(), out.data.begin() + 6),
              Bytes(plain.begin(), plain.begin() + 6));
    EXPECT_EQ(out.data,
              (Bytes{0x9b, 0x16, 0x4d, 0x41, 0x70, 0x01, 0x00, 0x10, 0x00, 0x10,
                     0x01, 0x00, 0x10, 0x01, 0x00, 0x10, 0x01, 0x00}));
}

TEST(Fax2TiffTags, RowsPerStripSplitsTheData)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    EXPECT_TRUE(quiet(files.convert(handG3(), narrow({"-m", "-r", "1"}))));
    EXPECT_EQ(strips(files.out),
              (std::vector<Bytes>{packBits(g3Lines({kWhiteCodes})),
                                  packBits(g3Lines({kBarCodes})),
                                  packBits(g3Lines({kBlackCodes}))}));
}

/* "-s" writes each row twice and states 196 lines/inch, whatever "-R" says.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffTags, StretchDoublesTheRows)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Rows rows = {kWhiteRow, kWhiteRow, kBarRow,
                       kBarRow,   kBlackRow, kBlackRow};
    for (const char *resolution : {"98", "196", "200", "0"})
    {
        SCOPED_TRACE(resolution);
        const Written out({"-s", "-R", resolution});
        EXPECT_EQ(out.page.length, 6U);
        EXPECT_EQ(out.page.pixels, pixelBytes(rows));
        EXPECT_EQ(out.page.yResolution, 196.0F);
    }
    const Written plain({"-R", "200"});
    EXPECT_EQ(plain.page.yResolution, 200.0F);
    EXPECT_EQ(plain.page.length, 3U);
}

/* "-b" and "-w" set the photometric interpretation of the output, and not,
 * as the usage text says, the input's: the data is the same.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffTags, LowerCaseBlackAndWhiteSetTheOutputPhotometric)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Written black({"-b"});
    EXPECT_EQ(black.page.photometric, PHOTOMETRIC_MINISBLACK);
    EXPECT_EQ(black.data, oneDimensional());
    EXPECT_EQ(black.page.pixels, pixelBytes(handRows()));
    const Written white({"-b", "-w"});
    EXPECT_EQ(white.page.photometric, PHOTOMETRIC_MINISWHITE);
}

TEST(Fax2TiffTags, LzwOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Written out({"-z"});
    EXPECT_EQ(out.page.compression, COMPRESSION_LZW);
    EXPECT_EQ(out.page.pixels, pixelBytes(handRows()));
    /* The default strip size: 8 kB of rows of 2 bytes. */
    EXPECT_EQ(out.page.rowsPerStrip, 4096U);
    EXPECT_FALSE(out.page.badFaxLines.has_value());
    const Written zero({"-z", "-r", "0"});
    EXPECT_EQ(zero.page.rowsPerStrip, 4096U);
    Files files;
    EXPECT_TRUE(quiet(files.convert(handG3(), narrow({"-z", "-r", "2"}))));
    EXPECT_EQ(page(files.out).rowsPerStrip, 2U);
    EXPECT_EQ(page(files.out).strips, 2U);
    /* The later of "-z" and "-7" wins. */
    const Written fax({"-z", "-7"});
    EXPECT_EQ(fax.page.compression, COMPRESSION_CCITTFAX3);
}

/* A strip holds whole bytes: the decoder clears the bits of a row's last
 * byte which are beyond the width. */
TEST(Fax2TiffTags, LzwOutputOfAWidthWhichIsNotAWholeNumberOfBytes)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    Files files;
    EXPECT_TRUE(quiet(files.convert(handG3(), {"-M", "-X", "17", "-z"})));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.width, 17U);
    EXPECT_EQ(out.pixels, pixelBytes({".................", "....########.....",
                                      "################."}));
}

TEST(Fax2TiffTags, VerboseReportsEachInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(handG3(), "first.fax");
    const std::string second = files.input(handG3(), "second.fax");
    EXPECT_TRUE(tifftest::ranExactly(
        files.run(narrow({"-v", "-s"}), {first, second}), 0, "",
        verboseReport(first, 6, 0, 0) + verboseReport(second, 6, 0, 0)));
}

} // namespace
