/*
 * In-process tests of header.c of ppm2tiff: the reading of a header value from
 * a file opened as the tool opens it, the refusal of an input which is not PPM
 * and the checked multiplication.
 */

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <gtest/gtest.h>

#include "ppm2tiff_internals.h"
#include "tool_scratch_file.h"

using namespace ppm2tiffinternals;

namespace
{

/* A scratch file, opened as main() opens its input. */
class Ppm2TiffInternalsHeader : public Ppm2tiffState
{
  protected:
    void TearDown() override
    {
        close();
        Ppm2tiffState::TearDown();
    }

    /* Make a file of @p content, open for reading. */
    void open(const std::string &content)
    {
        close();
        ASSERT_TRUE(input_.write(content)) << input_.path();
        file_ = std::fopen(input_.path().c_str(), "rb");
        ASSERT_NE(file_, nullptr) << input_.path();
    }

    /* The rest of the file. */
    std::string rest()
    {
        std::string text;
        for (int c = std::fgetc(file_); c != EOF; c = std::fgetc(file_))
        {
            text += static_cast<char>(c);
        }
        return text;
    }

    void close()
    {
        if (file_ != nullptr)
        {
            std::fclose(file_);
            file_ = nullptr;
        }
    }

    std::FILE *file_ = nullptr;

  private:
    toolscratch::ScratchFile input_{"ppm2tiff-internals-"};
};

/* A value which is read, and what is left of the file after it. */
struct Read
{
    std::string content;
    unsigned int value;
    std::string left;
};

TEST_F(Ppm2TiffInternalsHeader, DigitsAreReadUpToTheNextCharacter)
{
    const Read reads[] = {
        {"0", 0, ""},
        {"7\n", 7, "\n"},
        {"123 456", 123, " 456"},
        {"0007x", 7, "x"},
        {"42#c", 42, "#c"},
        {" \t\n\v\f\r42x", 42, "x"},
        {"4294967295", UINT_MAX, ""},
    };
    for (const Read &read : reads)
    {
        SCOPED_TRACE(read.content);
        open(read.content);
        ASSERT_NE(file_, nullptr);
        unsigned int value = 99;
        EXPECT_EQ(ppm2tiff_ReadHeaderValue(file_, &value), 1);
        EXPECT_EQ(value, read.value);
        EXPECT_EQ(rest(), read.left);
    }
}

TEST_F(Ppm2TiffInternalsHeader, TwoValuesAreReadInTurn)
{
    open("3 4\n");
    ASSERT_NE(file_, nullptr);
    unsigned int first = 0;
    unsigned int second = 0;
    EXPECT_EQ(ppm2tiff_ReadHeaderValue(file_, &first), 1);
    EXPECT_EQ(ppm2tiff_ReadHeaderValue(file_, &second), 1);
    EXPECT_EQ(first, 3U);
    EXPECT_EQ(second, 4U);
    EXPECT_EQ(rest(), "\n");
}

/* Without a digit the value is not set, and the character which is not one is
 * left to be read.  A comment, a sign and a NUL are not skipped. */
TEST_F(Ppm2TiffInternalsHeader, WithoutADigitTheValueIsNotSet)
{
    const Read reads[] = {
        {"", 0, ""},
        {" \n\t ", 0, ""},
        {"x1", 0, "x1"},
        {" -1", 0, "-1"},
        {"+1", 0, "+1"},
        {"# c\n5", 0, "# c\n5"},
        {std::string("\0", 1) + "2", 0, std::string("\0", 1) + "2"},
    };
    for (const Read &read : reads)
    {
        SCOPED_TRACE(read.content);
        open(read.content);
        ASSERT_NE(file_, nullptr);
        unsigned int value = 99;
        EXPECT_EQ(ppm2tiff_ReadHeaderValue(file_, &value), 0);
        EXPECT_EQ(value, 99U);
        EXPECT_EQ(rest(), read.left);
    }
}

/* The read stops at the digit with which the value no longer fits. */
TEST_F(Ppm2TiffInternalsHeader, AValueWhichDoesNotFitIsRefused)
{
    const Read reads[] = {
        {"4294967296 7", 0, " 7"},
        {"42949672950", 0, ""},
        {"99999999999 ", 0, "9 "},
        {"18446744073709551618", 0, "709551618"},
    };
    for (const Read &read : reads)
    {
        SCOPED_TRACE(read.content);
        open(read.content);
        ASSERT_NE(file_, nullptr);
        unsigned int value = 99;
        EXPECT_EQ(ppm2tiff_ReadHeaderValue(file_, &value), 0);
        EXPECT_EQ(value, 99U);
        EXPECT_EQ(rest(), read.left);
    }
}

using Ppm2TiffInternalsMultiply = Ppm2tiffState;

TEST_F(Ppm2TiffInternalsMultiply, AProductWhichFitsIsGiven)
{
    const tmsize_t most = TIFF_TMSIZE_T_MAX;
    EXPECT_EQ(ppm2tiff_multiply_ms(1, 1), 1);
    EXPECT_EQ(ppm2tiff_multiply_ms(3, 5), 15);
    EXPECT_EQ(ppm2tiff_multiply_ms(1, most), most);
    EXPECT_EQ(ppm2tiff_multiply_ms(most, 1), most);
    /* the largest is odd */
    EXPECT_EQ(ppm2tiff_multiply_ms(2, most / 2), most - 1);
}

TEST_F(Ppm2TiffInternalsMultiply, AnOverflowOrAZeroFactorGivesZero)
{
    const tmsize_t most = TIFF_TMSIZE_T_MAX;
    EXPECT_EQ(ppm2tiff_multiply_ms(0, 5), 0);
    EXPECT_EQ(ppm2tiff_multiply_ms(5, 0), 0);
    EXPECT_EQ(ppm2tiff_multiply_ms(0, most), 0);
    EXPECT_EQ(ppm2tiff_multiply_ms(2, most / 2 + 1), 0);
    EXPECT_EQ(ppm2tiff_multiply_ms(most / 2 + 1, 2), 0);
    EXPECT_EQ(ppm2tiff_multiply_ms(most, 2), 0);
    EXPECT_EQ(ppm2tiff_multiply_ms(3, most), 0);
}

#ifdef GTEST_HAS_DEATH_TEST

using Ppm2TiffInternalsHeaderDeathTest = Ppm2tiffState;

TEST_F(Ppm2TiffInternalsHeaderDeathTest, AnInputWhichIsNotPpmExits)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            ppm2tiff_BadPPM("some file");
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nsome file: Not a PPM file\\.\n");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
