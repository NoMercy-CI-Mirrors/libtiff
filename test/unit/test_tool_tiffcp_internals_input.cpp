/*
 * In-process tests of input.c of tiffcp: -o offsets, the image numbers
 * after a file name, and the opening of an input.  See
 * test_tool_tiffcp_internals.cpp.
 */

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::MemoryTiff;
using tcptest::ScratchFile;
using tcptest::TiffcpState;

namespace
{

using TiffcpInternalsOffset = TiffcpState;

TEST_F(TiffcpInternalsOffset, NumbersInCSyntax)
{
    struct
    {
        const char *text;
        uint64_t value;
    } const cases[] = {
        {"0", 0},   {"8", 8},      {"0x10", 16},
        {"010", 8}, {" \t42", 42}, {"18446744073709551615", UINT64_MAX},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.text);
        uint64_t value = 7777;
        EXPECT_EQ(tiffcp_ParseOffset(c.text, &value), 1);
        EXPECT_EQ(value, c.value);
    }
}

TEST_F(TiffcpInternalsOffset, AnythingElseIsRefused)
{
    for (const char *text : {"", "   ", "-1", "+1", " -1", "x", "0x", "1x",
                             "1 ", "08", "1,2", "18446744073709551616"})
    {
        SCOPED_TRACE(text);
        uint64_t value = 7777;
        EXPECT_EQ(tiffcp_ParseOffset(text, &value), 0);
        EXPECT_EQ(value, 7777u);
    }
}

/* -------------------------------------------------------------------- */
/* tiffcp_nextSrcImage()                                                 */

/* A file of five directories, the n th of width n + 1. */
class TiffcpInternalsNextImage : public TiffcpState
{
  protected:
    void SetUp() override
    {
        TiffcpState::SetUp();
        TIFF *tif = file_.open("w");
        ASSERT_NE(tif, nullptr);
        for (uint32_t n = 0; n < 5; n++)
        {
            tcptest::writeDirectory(tif, tcptest::makePixels(n + 1, 2, 8, 1),
                                    tcptest::strips(), tcptest::noTags);
        }
        TIFFClose(tif);
        in_ = file_.open("r");
        ASSERT_NE(in_, nullptr);
    }

    void TearDown() override
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
        }
        TiffcpState::TearDown();
    }

    /* Call with @p spec; on return rest_ is the remaining text, or "(null)",
     * and message_ what was written to standard error. */
    int next(const std::string &spec)
    {
        buffer_.assign(spec.begin(), spec.end());
        buffer_.push_back('\0');
        char *cursor = buffer_.data();
        testing::internal::CaptureStderr();
        const int result = tiffcp_nextSrcImage(in_, &cursor);
        message_ = testing::internal::GetCapturedStderr();
        rest_ = cursor == nullptr ? "(null)" : cursor;
        return result;
    }

    uint32_t directory() { return TIFFCurrentDirectory(in_); }

    MemoryTiff file_;
    TIFF *in_ = nullptr;
    std::vector<char> buffer_;
    std::string rest_;
    std::string message_;
};

TEST_F(TiffcpInternalsNextImage, SeeksToTheNumberAndKeepsTheRest)
{
    EXPECT_EQ(next(",3,1"), 1);
    EXPECT_EQ(directory(), 3u);
    EXPECT_EQ(rest_, ",1");
    EXPECT_EQ(next(rest_), 1);
    EXPECT_EQ(directory(), 1u);
    EXPECT_EQ(rest_, "");
    /* The end of the list. */
    EXPECT_EQ(next(rest_), 0);
    EXPECT_EQ(directory(), 1u);
    EXPECT_EQ(message_, "");
}

TEST_F(TiffcpInternalsNextImage, ATextWithoutTheSeparatorEndsTheList)
{
    EXPECT_EQ(next("3"), 0);
    EXPECT_EQ(directory(), 0u);
    EXPECT_EQ(rest_, "3");
    EXPECT_EQ(message_, "");
}

TEST_F(TiffcpInternalsNextImage, NumbersInCSyntax)
{
    EXPECT_EQ(next(",0x2"), 1);
    EXPECT_EQ(directory(), 2u);
    EXPECT_EQ(next(", 4"), 1);
    EXPECT_EQ(directory(), 4u);
}

TEST_F(TiffcpInternalsNextImage, ATrailingSeparatorAsksForTheRest)
{
    EXPECT_EQ(next(",2,"), 1);
    EXPECT_EQ(directory(), 2u);
    EXPECT_EQ(rest_, "(null)");
}

TEST_F(TiffcpInternalsNextImage, AnEmptyNumberIsTheCurrentImage)
{
    ASSERT_EQ(TIFFSetDirectory(in_, 3), 1);
    EXPECT_EQ(next(",,1"), 1);
    EXPECT_EQ(directory(), 3u);
    EXPECT_EQ(rest_, ",1");
    EXPECT_EQ(next(",,"), 1);
    EXPECT_EQ(directory(), 3u);
    EXPECT_EQ(rest_, "(null)");
}

/* See issue #1323.  A missing image ends
 * the list: the caller cannot tell it from the end, and exits with success. */
TEST_F(TiffcpInternalsNextImage, AMissingImage)
{
    EXPECT_EQ(next(",5,0"), 0);
    EXPECT_EQ(message_, std::string(TIFFFileName(in_)) + ",5 not found!\n");
    EXPECT_EQ(rest_, ",0");
}

TEST_F(TiffcpInternalsNextImage, AnotherSeparator)
{
    tiffcp_comma = '%';
    EXPECT_EQ(next(",3"), 0);
    EXPECT_EQ(directory(), 0u);
    EXPECT_EQ(next("%3%1"), 1);
    EXPECT_EQ(directory(), 3u);
    EXPECT_EQ(rest_, "%1");
    EXPECT_EQ(next("%9"), 0);
    EXPECT_EQ(message_, std::string(TIFFFileName(in_)) + "%9 not found!\n");
}

#ifdef GTEST_HAS_DEATH_TEST

using TiffcpInternalsNextImageDeathTest = TiffcpInternalsNextImage;

TEST_F(TiffcpInternalsNextImageDeathTest, AMalformedListExits)
{
    for (const char *spec : {",1x", ",x", ",1;2"})
    {
        SCOPED_TRACE(spec);
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                std::vector<char> text(spec, spec + std::strlen(spec) + 1);
                char *cursor = text.data();
                (void)tiffcp_nextSrcImage(in_, &cursor);
                std::exit(2);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nExpected a , separated image # list after ");
    }
}

#endif /* GTEST_HAS_DEATH_TEST */

/* -------------------------------------------------------------------- */
/* tiffcp_openSrcImage()                                                 */

/* A file of three images of 6, 7 and 8 rows. */
class TiffcpInternalsOpenImage : public TiffcpState
{
  protected:
    void SetUp() override
    {
        TiffcpState::SetUp();
        TIFF *tif = TIFFOpen(file_.path().c_str(), "w");
        ASSERT_NE(tif, nullptr);
        for (uint32_t n = 0; n < 3; n++)
        {
            tcptest::writeDirectory(tif, tcptest::makePixels(8, 6 + n, 8, 1, n),
                                    tcptest::strips(), tcptest::noTags);
        }
        TIFFClose(tif);
    }

    void TearDown() override
    {
        close();
        TiffcpState::TearDown();
    }

    void close()
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
            in_ = nullptr;
        }
    }

    /* Open the file with @p suffix after its name. */
    void open(const std::string &suffix) { openName(file_.path() + suffix); }

    void openName(const std::string &name)
    {
        close();
        buffer_.assign(name.begin(), name.end());
        buffer_.push_back('\0');
        char *cursor = buffer_.data();
        testing::internal::CaptureStderr();
        in_ = tiffcp_openSrcImage(&cursor);
        message_ = testing::internal::GetCapturedStderr();
        rest_ = cursor == nullptr ? "(null)" : cursor;
    }

    uint32_t length()
    {
        uint32_t value = 0;
        TIFFGetField(in_, TIFFTAG_IMAGELENGTH, &value);
        return value;
    }

    ScratchFile file_;
    /* For a test which makes a second file.  A member, so that the file is
     * removed only after TearDown() has closed in_. */
    ScratchFile large_;
    TIFF *in_ = nullptr;
    std::vector<char> buffer_;
    std::string rest_;
    std::string message_;
};

TEST_F(TiffcpInternalsOpenImage, APlainName)
{
    open("");
    ASSERT_NE(in_, nullptr);
    EXPECT_EQ(length(), 6u);
    EXPECT_EQ(rest_, "(null)");
    EXPECT_EQ(std::string(TIFFFileName(in_)), file_.path());
}

TEST_F(TiffcpInternalsOpenImage, AnImageNumber)
{
    open(",2,0");
    ASSERT_NE(in_, nullptr);
    EXPECT_EQ(length(), 8u);
    EXPECT_EQ(rest_, ",0");
    /* The separator is cut from the name of the file. */
    EXPECT_EQ(std::string(TIFFFileName(in_)), file_.path());
}

TEST_F(TiffcpInternalsOpenImage, ASingleTrailingSeparatorIsIgnored)
{
    open(",");
    ASSERT_NE(in_, nullptr);
    EXPECT_EQ(length(), 6u);
    EXPECT_EQ(rest_, "(null)");
}

TEST_F(TiffcpInternalsOpenImage, AMissingImageClosesTheFile)
{
    open(",3");
    EXPECT_EQ(in_, nullptr);
    EXPECT_EQ(message_, file_.path() + ",3 not found!\n");
}

TEST_F(TiffcpInternalsOpenImage, AMissingFile)
{
    for (const char *suffix : {".absent", ".absent,", ".absent,1"})
    {
        SCOPED_TRACE(suffix);
        errors().clear();
        open(suffix);
        EXPECT_EQ(in_, nullptr);
        EXPECT_FALSE(errors().empty());
    }
}

TEST_F(TiffcpInternalsOpenImage, AnotherSeparator)
{
    tiffcp_comma = '%';
    open("%1");
    ASSERT_NE(in_, nullptr);
    EXPECT_EQ(length(), 7u);
    open(",1");
    EXPECT_EQ(in_, nullptr); /* part of the name */
}

TEST_F(TiffcpInternalsOpenImage, TheAllocationLimitAppliesToTheLibrary)
{
    tiffcp_maxMalloc = 16;
    open("");
    EXPECT_EQ(in_, nullptr);
    EXPECT_TRUE(tcptest::anyContains(errors(), "beyond the 16 byte limit"))
        << (errors().empty() ? std::string() : errors().front());
}

/* JBIG output is asked for: strips are not chopped on reading. */
TEST_F(TiffcpInternalsOpenImage, StripsAreNotChoppedForJbigOutput)
{
    TIFF *tif = TIFFOpen(large_.path().c_str(), "w");
    ASSERT_NE(tif, nullptr);
    tcptest::writeDirectory(tif, tcptest::makePixels(1024, 64, 8, 1),
                            tcptest::strips(PLANARCONFIG_CONTIG, 64),
                            tcptest::noTags);
    TIFFClose(tif);

    /* Otherwise the file is read as the library reads it by default, which
     * is in more than one strip unless it was built without strip
     * chopping. */
    tif = TIFFOpen(large_.path().c_str(), "r");
    ASSERT_NE(tif, nullptr);
    const uint32_t byDefault = TIFFNumberOfStrips(tif);
    TIFFClose(tif);
#ifdef STRIPCHOP_DEFAULT
    ASSERT_GT(byDefault, 1u);
#endif
    openName(large_.path());
    ASSERT_NE(in_, nullptr);
    EXPECT_EQ(TIFFNumberOfStrips(in_), byDefault);

    tiffcp_defcompression = COMPRESSION_JBIG;
    openName(large_.path());
    ASSERT_NE(in_, nullptr);
    EXPECT_EQ(TIFFNumberOfStrips(in_), 1u);
}

} // namespace
