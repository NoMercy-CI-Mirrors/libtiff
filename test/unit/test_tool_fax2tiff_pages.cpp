/*
 * Several inputs to one output of fax2tiff (tools/fax2tiff.c): a page for
 * each, the tags of each, and what one input leaves behind for the next.
 */

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_fax2tiff.h"

namespace
{

using namespace fax2tifftool;

using Number = std::pair<uint16_t, uint16_t>;

/* The rows to which the decoder reads on when it loses its place: the
 * library's EOF_REACHED_COUNT_THRESHOLD (libtiff/tif_fax3.c), at which it
 * gives up.  A build of the library may set another. */
constexpr uint32_t kRecoveryLimit = 8192U;

TEST(Fax2TiffPages, EachInputIsAPage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(handG3(), "first.fax");
    const std::string second =
        files.input(packBits(g3Lines({kBlackCodes, kBarCodes})), "second.fax");
    const std::string third = files.input(barsThenALoneEol(), "third.fax");
    EXPECT_TRUE(quiet(files.run(narrow({"-R", "98"}), {first, second, third})));
    ASSERT_EQ(pages(files.out), 3);
    const Rows expected[3] = {
        handRows(), {kBlackRow, kBarRow}, Rows(5, kBarRow)};
    const uint32_t bad[3] = {0, 0, 1};
    for (int i = 0; i < 3; i++)
    {
        SCOPED_TRACE(i);
        const Page out = page(files.out, i);
        ASSERT_TRUE(out.opened);
        EXPECT_EQ(out.pageNumber, (Number{static_cast<uint16_t>(i), 3}));
        EXPECT_EQ(out.width, 16U);
        EXPECT_EQ(out.length, expected[i].size());
        EXPECT_EQ(out.pixels, pixelBytes(expected[i]));
        EXPECT_EQ(out.xResolution, 204.0F);
        EXPECT_EQ(out.yResolution, 98.0F);
        EXPECT_EQ(out.badFaxLines, bad[i]);
        EXPECT_EQ(out.badFaxRun, bad[i]);
        EXPECT_EQ(out.cleanFaxData,
                  bad[i] ? CLEANFAXDATA_REGENERATED : CLEANFAXDATA_CLEAN);
    }
}

TEST(Fax2TiffPages, TheCountsOfADamagedInputDoNotReachTheNext)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(barsThenALoneEol(), "first.fax");
    const std::string second = files.input(handG3(), "second.fax");
    EXPECT_TRUE(quiet(files.run(narrow(), {first, second})));
    EXPECT_EQ(page(files.out, 0).badFaxLines, 1U);
    const Page out = page(files.out, 1);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.badFaxLines, 0U);
    EXPECT_EQ(out.badFaxRun, 0U);
    EXPECT_EQ(out.cleanFaxData, CLEANFAXDATA_CLEAN);
    EXPECT_EQ(out.pixels, pixelBytes(handRows()));
}

/* An input which is not decoded at all leaves the counts of the one before,
 * so its page claims to have bad lines.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffPages, AnEmptyInputTakesTheCountsOfTheOneBefore)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(barsThenALoneEol(), "first.fax");
    const std::string second = files.input({}, "second.fax");
    const ToolResult r = files.run(narrow(), {first, second});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    /* The library will not read the empty page, so its entries are read from
     * the file. */
    const std::map<uint16_t, uint32_t> tags =
        storedTags(readFile(files.out), 1);
    ASSERT_FALSE(tags.empty());
    EXPECT_EQ(tags.at(TIFFTAG_IMAGELENGTH), 0U);
    EXPECT_EQ(tags.at(TIFFTAG_BADFAXLINES), 1U);
    EXPECT_EQ(tags.at(TIFFTAG_CONSECUTIVEBADFAXLINES), 1U);
    EXPECT_EQ(tags.at(TIFFTAG_CLEANFAXDATA), CLEANFAXDATA_REGENERATED);
}

/* An input without EOL codes makes the library expect none from then on: an
 * input which has them, decoded after it, is read wrongly, to kRecoveryLimit
 * rows, and the run succeeds with a page which claims to be clean.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffPages, AnInputWithoutEolCodesSpoilsTheNext)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(handG3WithoutEol(), "first.fax");
    const std::string second = files.input(handG3(), "second.fax");
    const ToolResult r = files.run(narrow(), {first, second});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(page(files.out, 0).pixels, pixelBytes(handRows()));
    const Page out = page(files.out, 1);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.length, kRecoveryLimit);
    EXPECT_NE(out.pixels, pixelBytes(handRows()));
    EXPECT_EQ(out.badFaxLines, 0U);
    EXPECT_EQ(out.cleanFaxData, CLEANFAXDATA_CLEAN);
    /* In the other order, and alone, it is read. */
    Files other;
    EXPECT_TRUE(quiet(other.run(narrow(), {second, first})));
    EXPECT_EQ(page(other.out, 0).pixels, pixelBytes(handRows()));
    EXPECT_EQ(page(other.out, 1).pixels, pixelBytes(handRows()));
}

/* Trailing zero bytes do the same, as the decoder looks for a further row in
 * them.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffPages, TrailingZeroBytesSpoilTheNextInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(handG3Padded(), "first.fax");
    const std::string second = files.input(handG3(), "second.fax");
    const ToolResult r = files.run(narrow(), {first, second});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    const Page out = page(files.out, 1);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.length, kRecoveryLimit);
}

/* "-X" is one width for every input; rows of another width are cut or padded
 * with white, and not counted as bad.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffPages, InputsOfOtherWidthsAreCutOrPadded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string full = files.input(handG3(), "full.fax");
    /* Two rows of 8 pixels, white 4 (1011) and black 4 (011), and two of
     * 24: white 4, black 8 (000101), white 4, black 8.  The last run starts
     * at the 16th pixel, so none crosses that edge: see
     * ARunWhichCrossesTheWidthIsLost for one which does. */
    const std::string narrower = files.input(packBits(g3Lines({"1011"
                                                               "011",
                                                               "1011"
                                                               "011"})),
                                             "narrow.fax");
    const std::string wideCodes = std::string(kBarCodes) + "000101";
    const Bytes wide = packBits(g3Lines({wideCodes, wideCodes}));
    const std::string wider = files.input(wide, "wide.fax");
    /* Read at their own width, the rows are whole. */
    Files whole;
    EXPECT_TRUE(quiet(whole.convert(wide, {"-M", "-X", "24"})));
    EXPECT_EQ(page(whole.out).pixels,
              pixelBytes(Rows(2, "....########....########")));
    EXPECT_TRUE(quiet(files.run(narrow(), {full, narrower, wider, full})));
    ASSERT_EQ(pages(files.out), 4);
    const Rows expected[4] = {handRows(), Rows(2, "....####........"),
                              Rows(2, kBarRow), handRows()};
    for (int i = 0; i < 4; i++)
    {
        SCOPED_TRACE(i);
        const Page out = page(files.out, i);
        ASSERT_TRUE(out.opened);
        EXPECT_EQ(out.width, 16U);
        EXPECT_EQ(out.pixels, pixelBytes(expected[i]));
        EXPECT_EQ(out.badFaxLines, 0U);
    }
}

/* A missing input ends the run; the output, with the pages before, is
 * removed, as is a file which was there before. */
TEST(Fax2TiffPages, AMissingInputAfterAGoodOneRemovesTheOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(handG3());
    const std::string missing = files.other("missing.fax");
    tifftest::writeBytes(files.out, {'o', 'l', 'd'});
    EXPECT_TRUE(tifftest::failsWith(files.run(narrow(), {first, missing}), 1,
                                    ": " + missing + ": Can not open\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* The options which choose the input's form apply to every input. */
TEST(Fax2TiffPages, TheOptionsApplyToEveryInput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string first = files.input(handG32D(), "first.fax");
    const std::string second = files.input(handG32D(), "second.fax");
    EXPECT_TRUE(quiet(files.run(narrow({"-2"}), {first, second})));
    EXPECT_EQ(page(files.out, 0).pixels, pixelBytes(handRows2D()));
    EXPECT_EQ(page(files.out, 1).pixels, pixelBytes(handRows2D()));
}

} // namespace
