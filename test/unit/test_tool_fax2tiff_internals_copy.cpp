/*
 * In-process tests of fax2tiff_copyFaxFile() (tools/fax2tiff/copy.c): the
 * rows it writes, the counts of bad rows, "-s", and its failures to write, to
 * read and to allocate.  The input handle is made as main() makes it (see
 * fax2tiff_internals.h).
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <filesystem>
#include <sys/stat.h>
#endif

#include "fax2tiff_internals.h"
#include "tool_allocation_refusal.h"
#include "tool_codecs.h"

using namespace fax2tiffinternals;
using namespace fax2tifftool;

namespace
{

InputSettings twoDimensional()
{
    InputSettings settings = msbFirst();
    settings.options = GROUP3OPT_2DENCODING;
    return settings;
}

class Fax2TiffInternalsCopy : public Fax2tiffInput
{
  protected:
    void SetUp() override
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
        Fax2tiffInput::SetUp();
    }

    /* Decode the input of the handle to @p out, with the library's and the
     * tool's messages kept. */
    int copy(RowOutput &out)
    {
        int rows = 0;
        messages_ = tifftest::capture(
            [&] { rows = fax2tiff_copyFaxFile(fax2tiff_faxTIFF, out.get()); });
        return rows;
    }

    /* Whether a library message so far contains @p text. */
    static bool reported(const char *text)
    {
        return tifftest::GlobalDiagnostics::errorsContain(text);
    }

    const std::string &standardError() const { return messages_.err; }

  private:
    tifftest::GlobalDiagnostics diagnostics_;
    tifftest::Output messages_;
};

/* -------------------------------------------------------------------- */
/* The rows                                                               */

TEST_F(Fax2TiffInternalsCopy, TheRowsOfTheInputAreWritten)
{
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attach(handG3()));
    RowOutput out;
    ASSERT_EQ(copy(out), 3);
    EXPECT_EQ(out.rows(3), pixelBytes(handRows()));
    EXPECT_EQ(fax2tiff_badfaxlines, 0U);
    EXPECT_EQ(fax2tiff_badfaxrun, 0);
    EXPECT_EQ(standardError(), "");
}

/* Without "-M" the first bit of a byte is its least significant. */
TEST_F(Fax2TiffInternalsCopy, TheBitOrderOfTheHandleIsUsed)
{
    ASSERT_TRUE(openInput(InputSettings()));
    ASSERT_TRUE(attach(reverseEachByte(handG3())));
    RowOutput out;
    ASSERT_EQ(copy(out), 3);
    EXPECT_EQ(out.rows(3), pixelBytes(handRows()));
}

TEST_F(Fax2TiffInternalsCopy, TwoDimensionalRowsAreDecoded)
{
    ASSERT_TRUE(openInput(twoDimensional()));
    ASSERT_TRUE(attach(handG32D()));
    RowOutput out;
    ASSERT_EQ(copy(out), 3);
    EXPECT_EQ(out.rows(3), pixelBytes(handRows2D()));
}

TEST_F(Fax2TiffInternalsCopy, Group4RowsAreDecoded)
{
    InputSettings settings = msbFirst();
    settings.compression = COMPRESSION_CCITTFAX4;
    ASSERT_TRUE(openInput(settings));
    ASSERT_TRUE(attach(handG4()));
    RowOutput out;
    ASSERT_EQ(copy(out), 3);
    EXPECT_EQ(out.rows(3), pixelBytes(handRows2D()));
    EXPECT_EQ(fax2tiff_badfaxlines, 0U);
}

/* The rows have the width of "-X", here 24 for rows of 16 pixels. */
TEST_F(Fax2TiffInternalsCopy, TheRowsHaveTheWidthOfTheOption)
{
    InputSettings settings = msbFirst();
    settings.width = 24;
    ASSERT_TRUE(openInput(settings));
    ASSERT_TRUE(attach(handG3()));
    RowOutput out(24);
    ASSERT_EQ(copy(out), 3);
    EXPECT_EQ(out.rows(3), pixelBytes({"........................",
                                       "....########............",
                                       "################........"}));
}

TEST_F(Fax2TiffInternalsCopy, StretchWritesEachRowTwice)
{
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attach(handG3()));
    fax2tiff_stretch = 1;
    RowOutput out;
    ASSERT_EQ(copy(out), 6);
    EXPECT_EQ(out.rows(6), pixelBytes({kWhiteRow, kWhiteRow, kBarRow, kBarRow,
                                       kBlackRow, kBlackRow}));
}

/* -------------------------------------------------------------------- */
/* Bad rows                                                               */

/* A row which fails is replaced by the last good row and counted; the count
 * of the longest run is that of the two, not of the last one. */
TEST_F(Fax2TiffInternalsCopy, ARowWhichFailsIsTheLastGoodRowAgain)
{
    ASSERT_TRUE(openInput(twoDimensional()));
    ASSERT_TRUE(attach(packBits(g3Lines(
        {good2DLine(kBarCodes), failing2DLine(), failing2DLine(),
         good2DLine(kBlackCodes), failing2DLine(), good2DLine(kWhiteCodes)}))));
    RowOutput out;
    ASSERT_EQ(copy(out), 6);
    EXPECT_EQ(out.rows(6), pixelBytes({kBarRow, kBarRow, kBarRow, kBlackRow,
                                       kBlackRow, kWhiteRow}));
    EXPECT_EQ(fax2tiff_badfaxlines, 3U);
    EXPECT_EQ(fax2tiff_badfaxrun, 2);
    EXPECT_TRUE(reported("Buffer overflow"));
}

/* A run of bad rows which ends the input is counted too. */
TEST_F(Fax2TiffInternalsCopy, ABadRowAtTheEndIsCounted)
{
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attach(barsThenALoneEol()));
    RowOutput out;
    ASSERT_EQ(copy(out), 5);
    EXPECT_EQ(out.rows(5), pixelBytes(Rows(5, kBarRow)));
    EXPECT_EQ(fax2tiff_badfaxlines, 1U);
    EXPECT_EQ(fax2tiff_badfaxrun, 1);
}

/* Before the first good row the last one is a white row, whatever an input
 * before left in the buffer. */
TEST_F(Fax2TiffInternalsCopy, ABadFirstRowIsWhite)
{
    ASSERT_TRUE(openInput(twoDimensional()));
    std::memset(fax2tiff_refbuf, 0xFF, 2);
    ASSERT_TRUE(
        attach(packBits(g3Lines({failing2DLine(), good2DLine(kBarCodes)}))));
    RowOutput out;
    ASSERT_EQ(copy(out), 2);
    EXPECT_EQ(out.rows(2), pixelBytes({kWhiteRow, kBarRow}));
    EXPECT_EQ(fax2tiff_badfaxlines, 1U);
}

/* A Group 4 input ends at the first row which fails: the rows after it
 * cannot be decoded without it. */
TEST_F(Fax2TiffInternalsCopy, AGroup4InputEndsAtABadRow)
{
    InputSettings settings = msbFirst();
    settings.compression = COMPRESSION_CCITTFAX4;
    ASSERT_TRUE(openInput(settings));
    /* handG4()'s first row, then horizontal mode with runs of no pixels. */
    std::string bits = "001"
                       "1011"
                       "000101"
                       "1";
    for (int i = 0; i < 100; i++)
    {
        bits += "001"
                "00110101"
                "0000110111";
    }
    ASSERT_TRUE(attach(packBits(bits)));
    RowOutput out;
    ASSERT_EQ(copy(out), 1);
    EXPECT_EQ(out.rows(1), pixelBytes({kBarRow}));
    EXPECT_EQ(fax2tiff_badfaxlines, 0U);
    EXPECT_TRUE(reported("Buffer overflow"));
}

/* -------------------------------------------------------------------- */
/* Several inputs on the one handle                                       */

TEST_F(Fax2TiffInternalsCopy, TheCountsStartAgainForEachInput)
{
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attach(barsThenALoneEol()));
    RowOutput first;
    ASSERT_EQ(copy(first), 5);
    ASSERT_EQ(fax2tiff_badfaxlines, 1U);
    ASSERT_TRUE(attach(handG3()));
    RowOutput second;
    ASSERT_EQ(copy(second), 3);
    EXPECT_EQ(fax2tiff_badfaxlines, 0U);
    EXPECT_EQ(fax2tiff_badfaxrun, 0);
}

/* An empty input gives no rows and leaves the counts of the one before, which
 * main() writes to its page.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(Fax2TiffInternalsCopy, AnEmptyInputLeavesTheCounts)
{
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attach(barsThenALoneEol()));
    RowOutput first;
    ASSERT_EQ(copy(first), 5);
    ASSERT_TRUE(attach(Bytes()));
    RowOutput second;
    EXPECT_EQ(copy(second), 0);
    EXPECT_TRUE(reported("Empty input file"));
    EXPECT_EQ(fax2tiff_badfaxlines, 1U);
    EXPECT_EQ(fax2tiff_badfaxrun, 1);
}

/* An input without EOL codes makes the library expect none from then on: an
 * input which has them, decoded after it on the same handle, is read wrongly,
 * to kRecoveryLimit rows, none of them counted as bad.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(Fax2TiffInternalsCopy, AnInputWithoutEolCodesSpoilsTheNext)
{
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attach(handG3WithoutEol()));
    RowOutput first;
    ASSERT_EQ(copy(first), 3);
    EXPECT_EQ(first.rows(3), pixelBytes(handRows()));
    ASSERT_TRUE(attach(handG3()));
    RowOutput second;
    ASSERT_EQ(copy(second), static_cast<int>(kRecoveryLimit));
    const Bytes written = second.rows(kRecoveryLimit);
    const Bytes expected = pixelBytes(handRows());
    ASSERT_EQ(written.size(), size_t{2} * kRecoveryLimit);
    EXPECT_FALSE(std::equal(expected.begin(), expected.end(), written.begin()));
    EXPECT_EQ(fax2tiff_badfaxlines, 0U);
}

/* -------------------------------------------------------------------- */
/* Failures                                                               */

/* Every write which can fail ends the copy with -1 and the row whose call
 * failed.  A row is written to the file by the call for the next one, so the
 * calls which can fail are those for rows 1 and on; with "-s" they are by
 * turns for the repeat of a row and for a row itself. */
TEST_F(Fax2TiffInternalsCopy, AWriteErrorEndsTheCopy)
{
    for (const int stretch : {0, 1})
    {
        SCOPED_TRACE(stretch);
        fax2tiff_stretch = stretch;
        const int rows = stretch ? 6 : 3;
        for (int allowed = 0; allowed < rows - 1; allowed++)
        {
            SCOPED_TRACE(allowed);
            /* A new handle: main() decodes nothing more on the handle of a
             * copy which failed. */
            closeInput();
            ASSERT_TRUE(openInput(msbFirst()));
            ASSERT_TRUE(attach(handG3()));
            RowOutput out;
            out.memory().failWritesAfter(static_cast<uint64_t>(allowed));
            EXPECT_EQ(copy(out), -1);
            EXPECT_EQ(standardError(), "memory.tif: Write error at row " +
                                           std::to_string(allowed + 1) + ".\n");
        }
    }
}

#ifndef _WIN32
/* A directory opens and has a size, and cannot be read.  The copy gives no
 * rows rather than -1, so main() writes the page.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(Fax2TiffInternalsCopy, AReadErrorGivesNoRows)
{
    const toolscratch::ScratchFile directory("tool_fax2tiff_dir-");
    ASSERT_TRUE(std::filesystem::create_directory(directory.path()));
    /* A file in it, as an empty directory has no size on some file
     * systems.  It is removed first. */
    const toolscratch::ScratchFile entry(directory.path() + "/entry-");
    ASSERT_TRUE(entry.write("x"));
    struct stat status = {};
    ASSERT_EQ(::stat(directory.path().c_str(), &status), 0);
    if (status.st_size == 0)
    {
        GTEST_SKIP() << "the size of the directory is " << status.st_size;
    }
    ASSERT_TRUE(openInput(msbFirst()));
    ASSERT_TRUE(attachFile(directory.path()));
    RowOutput out;
    EXPECT_EQ(copy(out), 0);
    EXPECT_TRUE(reported("Read error at scanline 0"));
}
#endif

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
/* The buffer for the whole of the input: without it the copy gives no rows
 * rather than -1.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(Fax2TiffInternalsCopy, ARefusedInputBufferGivesNoRows)
{
    ASSERT_TRUE(openInput(msbFirst()));
    const auto size = static_cast<tmsize_t>(handG3().size());
    ASSERT_TRUE(attach(handG3()));
    RowOutput probe;
    int rows = 0;
    const int requests =
        toolalloc::requestsIn(size, [&] { rows = copy(probe); });
    SKIP_UNLESS_REFUSABLE(requests, 1);
    ASSERT_EQ(rows, 3);
    ASSERT_TRUE(attach(handG3()));
    RowOutput out;
    toolalloc::refuse(size);
    rows = copy(out);
    toolalloc::allowAll();
    EXPECT_EQ(rows, 0);
    EXPECT_TRUE(reported("Not enough memory"));
}
#endif

} // namespace
