/*
 * What fax2tiff (tools/fax2tiff/) does with damaged, truncated, empty and
 * unreadable inputs, and with the end of a fax transmission: which rows are
 * counted as bad, which are added, and what is left behind.
 */

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_fax2tiff.h"

namespace
{

using namespace fax2tifftool;

/* A bad row is one which the decoder gives up on.  It is replaced by the row
 * before, and counted. */
TEST(Fax2TiffDamaged, AGivenUpRowIsARepeatOfTheLastAndIsCounted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string input = files.input(barsThenALoneEol());
    const ToolResult r = files.run(narrow({"-v"}), {input});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(contains(r.errors, "Premature EOF at line 4")) << r.errors;
    EXPECT_TRUE(contains(r.errors, verboseReport(input, 5, 1, 1))) << r.errors;
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.pixels, pixelBytes(Rows(5, kBarRow)));
    EXPECT_EQ(out.badFaxLines, 1U);
    EXPECT_EQ(out.cleanFaxData, CLEANFAXDATA_REGENERATED);
    EXPECT_EQ(out.badFaxRun, 1U);
}

/* A row which fails between rows which do not: each is replaced by the last
 * good row, and the run of bad rows is the longest one, not the last.  Only a
 * two-dimensional row can fail before the end of the data here (see
 * endlessRuns()). */
TEST(Fax2TiffDamaged, GoodRowsAfterGivenUpRowsAreDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string input = files.input(packBits(g3Lines(
        {good2DLine(kBarCodes), failing2DLine(), failing2DLine(),
         good2DLine(kBlackCodes), failing2DLine(), good2DLine(kWhiteCodes)})));
    const ToolResult r = files.run(narrow({"-2", "-v"}), {input});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(contains(r.errors, "Buffer overflow at line 1 ")) << r.errors;
    EXPECT_TRUE(contains(r.errors, verboseReport(input, 6, 3, 2))) << r.errors;
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.pixels, pixelBytes({kBarRow, kBarRow, kBarRow, kBlackRow,
                                      kBlackRow, kWhiteRow}));
    EXPECT_EQ(out.badFaxLines, 3U);
    EXPECT_EQ(out.cleanFaxData, CLEANFAXDATA_REGENERATED);
    EXPECT_EQ(out.badFaxRun, 2U);
}

/* Without "-v" the library's warnings are not shown; the counts are the
 * same.  "-c" and "-8" write no bad line tags, and "-s" counts the row
 * once. */
TEST(Fax2TiffDamaged, TheCountsAndTheOutputOptions)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files plain;
    EXPECT_TRUE(quiet(plain.convert(barsThenALoneEol(), narrow())));
    EXPECT_EQ(page(plain.out).badFaxLines, 1U);
    Files stretched;
    EXPECT_TRUE(quiet(stretched.convert(barsThenALoneEol(), narrow({"-s"}))));
    EXPECT_EQ(page(stretched.out).length, 10U);
    EXPECT_EQ(page(stretched.out).badFaxLines, 1U);
    Files classic;
    EXPECT_TRUE(quiet(classic.convert(barsThenALoneEol(), narrow({"-c"}))));
    ASSERT_TRUE(page(classic.out).opened);
    EXPECT_FALSE(page(classic.out).badFaxLines.has_value());
    EXPECT_EQ(page(classic.out).length, 5U);
}

/* A row with a bad code word, and a row which ends too soon, are written as
 * far as they were decoded and padded with white.  The library reports
 * them and says that it decoded them, so they are not counted: the page
 * claims to be clean.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, ABadCodeWordIsNotCounted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string input = files.input(
        packBits(g3Lines({kWhiteCodes, "0000000010000000", kBlackCodes})));
    const ToolResult r = files.run(narrow({"-v"}), {input});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    /* The messages name a strip number of -1: the handle which the tool
     * decodes on has no current strip.
     * TODO(maintainer): cite the issue number once filed. */
    EXPECT_TRUE(
        contains(r.errors, "Bad code word at line 1 of strip 4294967295 "))
        << r.errors;
    EXPECT_TRUE(contains(r.errors, verboseReport(input, 3, 0, 0))) << r.errors;
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.pixels, pixelBytes({kWhiteRow, kWhiteRow, kBlackRow}));
    EXPECT_EQ(out.badFaxLines, 0U);
    EXPECT_EQ(out.cleanFaxData, CLEANFAXDATA_CLEAN);
    /* Without "-v", nothing but the error. */
    Files silent;
    const ToolResult q = silent.convert(
        packBits(g3Lines({kWhiteCodes, "0000000010000000", kBlackCodes})),
        narrow());
    EXPECT_EQ(q.exitCode, 0);
    EXPECT_TRUE(contains(q.errors, "Bad code word at line 1")) << q.errors;
    EXPECT_FALSE(contains(q.errors, "Warning")) << q.errors;
}

/* TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, AShortRowIsNotCounted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    EXPECT_TRUE(quiet(files.convert(packBits(g3Lines({"1011"
                                                      "000101",
                                                      kBarCodes})),
                                    narrow())));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.pixels, pixelBytes(Rows(2, kBarRow)));
    EXPECT_EQ(out.badFaxLines, 0U);
}

/* The return to control which ends a fax transmission, six EOL codes, is
 * read as five white rows.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, ReturnToControlAddsWhiteRows)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    EXPECT_TRUE(quiet(
        files.convert(packBits(g3Lines({kWhiteCodes, kBarCodes, kBlackCodes}) +
                               kEol + kEol + kEol + kEol + kEol + kEol),
                      narrow())));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    Rows rows = handRows();
    const Rows all = {rows[0],   rows[1],   rows[2],   kWhiteRow,
                      kWhiteRow, kWhiteRow, kWhiteRow, kWhiteRow};
    EXPECT_EQ(out.pixels, pixelBytes(all));
    EXPECT_EQ(out.badFaxLines, 0U);
}

/* The distributed raw page is 1728 lines followed by seven EOL codes, one
 * more than RTC has: the last six rows of the output come of them.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, TheDistributedPageHasSixRowsFromItsEnd)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const ToolResult r =
        files.run({"-M", "-v"}, {tifftest::imagePath("miniswhite-1c-1b.g3")});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(contains(r.errors, "Premature EOL at line 1728 ")) << r.errors;
    EXPECT_FALSE(contains(r.errors, "at line 1727 ")) << r.errors;
    EXPECT_TRUE(contains(r.errors, "1734 rows in input\n0 total bad rows\n"))
        << r.errors;
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.width, 1728U);
    ASSERT_EQ(out.pixels.size(), size_t{1734} * 216);
    EXPECT_EQ(Bytes(out.pixels.end() - 6 * 216, out.pixels.end()),
              Bytes(6 * 216, 0));
}

/* Zero bytes after the last row, as padding to a block, are read as white
 * rows.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, TrailingZeroBytesAddWhiteRows)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    EXPECT_TRUE(quiet(files.convert(handG3Padded(), narrow())));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.length, 6U);
    EXPECT_EQ(out.pixels, pixelBytes({kWhiteRow, kBarRow, kBlackRow, kWhiteRow,
                                      kWhiteRow, kWhiteRow}));
    EXPECT_EQ(out.badFaxLines, 0U);
}

/* The tool stops when the decoder has taken the last byte into its bit
 * buffer, although rows may remain in the buffer.  In Group 4 a white row
 * after a white row is the one bit "1": of 16 rows in two bytes 3 are
 * written, with no message even with "-v".  After an EOFB, which pushes the
 * rows out of the buffer's reach, all 16 are.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, Group4RowsInTheLastBytesAreLost)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    const std::string rows(16, '1');
    Files files;
    const std::string input = files.input(packBits(rows));
    EXPECT_TRUE(tifftest::ranExactly(files.run(narrow({"-4", "-v"}), {input}),
                                     0, "", verboseReport(input, 3, 0, 0)));
    const Page out = page(files.out);
    ASSERT_TRUE(out.opened);
    EXPECT_EQ(out.pixels, pixelBytes(Rows(3, kWhiteRow)));
    EXPECT_EQ(out.badFaxLines, 0U);
    Files ended;
    EXPECT_TRUE(
        quiet(ended.convert(packBits(rows + kEol + kEol), narrow({"-4"}))));
    EXPECT_EQ(page(ended.out).pixels, pixelBytes(Rows(16, kWhiteRow)));
}

/* The first directory of @p path states a page of 16 x 0 without strips,
 * which the library itself will not open. */
void expectAnEmptyPage(const std::string &path)
{
    ASSERT_TRUE(fileExists(path));
    const std::map<uint16_t, uint32_t> tags = storedTags(readFile(path), 0);
    ASSERT_FALSE(tags.empty());
    EXPECT_EQ(tags.at(TIFFTAG_IMAGEWIDTH), 16U);
    EXPECT_EQ(tags.at(TIFFTAG_IMAGELENGTH), 0U);
    EXPECT_EQ(tags.count(TIFFTAG_STRIPOFFSETS), 0U);
    EXPECT_FALSE(opens(path));
}

/* TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, AGroup3InputReadAsGroup4GivesAnEmptyPage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    Files files;
    EXPECT_TRUE(quiet(files.convert(handG3(), narrow({"-4"}))));
    expectAnEmptyPage(files.out);
}

/* TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, AnEmptyInputGivesAnEmptyPage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string input = files.input({});
    EXPECT_TRUE(tifftest::ranExactly(files.run(narrow(), {input}), 0, "",
                                     input + ": Empty input file.\n"));
    expectAnEmptyPage(files.out);
}

#ifndef _WIN32
/* A directory opens as a file and cannot be read: the run reports it and
 * succeeds.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2TiffDamaged, AReadErrorGivesAnEmptyPageAndSuccess)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    Files files;
    const std::string directory = files.other("directory");
    /* Some file systems give an empty directory the size 0, and some, as
     * Cygwin, every directory. */
    std::filesystem::create_directory(directory);
    for (int i = 0; i < 8; i++)
    {
        tifftest::writeBytes(directory + "/" + std::to_string(i), {0});
    }
    std::error_code ec;
    const off_t size = tifftest::directorySize(directory);
    if (size == 0)
    {
        std::filesystem::remove_all(directory, ec);
        GTEST_SKIP() << "the size of the directory is " << size;
    }
    const ToolResult r = files.run(narrow(), {directory});
    std::filesystem::remove_all(directory, ec);
    EXPECT_TRUE(tifftest::ranExactly(
        r, 0, "", directory + ": Read error at scanline 0.\n"));
    expectAnEmptyPage(files.out);
}

TEST(Fax2TiffDamaged, AnUnreadableInputFailsAndRemovesTheOutput)
{
    Files files;
    const std::string input = files.input(handG3());
    ASSERT_EQ(::chmod(input.c_str(), 0), 0);
    if (tifftest::canBeRead(input))
    {
        GTEST_SKIP() << "the file can still be read";
    }
    const ToolResult r = files.run(narrow(), {input});
    ASSERT_EQ(::chmod(input.c_str(), 0600), 0);
    EXPECT_TRUE(tifftest::failsWith(r, 1, ": " + input + ": Can not open\n"));
    EXPECT_FALSE(fileExists(files.out));
}
#endif

/* A write which fails at the second of the two copies which "-s" writes of
 * a row.  With one row to a strip, a strip is written to the file by the call
 * for the next row, so the call for row 199, the copy of input row 99, writes
 * strip 198.  A white row is 3 bytes after the 8 of the header: the limit of
 * 602 bytes takes 198 strips and not the next.  The messages fit within the
 * limit, which cuts them short too.  Without "-s" there is no row 199: the
 * 150 strips stay below the limit and only the directory fails.  Were the
 * failure of the copy not seen, the message would not name row 199. */
TEST(Fax2TiffDamaged, AWriteErrorAtTheRepeatedRowFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    std::string bits;
    for (int i = 0; i < 150; i++)
    {
        bits += std::string(kEol) + kWhiteCodes;
    }
    Files files;
    const std::string input = files.input(packBits(bits));
    const ToolResult r = tifftest::runToolWithFileSizeLimit(
        "fax2tiff", {"-M", "-X", "16", "-s", "-r", "1", "-o", files.out, input},
        602);
    EXPECT_TRUE(
        tifftest::failsWith(r, 1, files.out + ": Write error at row 199.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

} // namespace
