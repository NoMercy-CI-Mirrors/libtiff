// Unit tests for the public rational value API in tif_rational.c: the
// TIFFRational and TIFFSRational types, the TIFFRationalStatus values, and
// the validity, conversion, reduction and comparison functions.  These are
// black-box tests of the exported interface.

#include "tiffio.h"
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>

/* ---- Types and status values ----------------------------------------- */

TEST(Rational, TypeLayout)
{
    EXPECT_EQ(sizeof(TIFFRational), 8u);
    EXPECT_EQ(offsetof(TIFFRational, numerator), 0u);
    EXPECT_EQ(offsetof(TIFFRational, denominator), 4u);
    EXPECT_EQ(sizeof(TIFFSRational), 8u);
    EXPECT_EQ(offsetof(TIFFSRational, numerator), 0u);
    EXPECT_EQ(offsetof(TIFFSRational, denominator), 4u);
}

TEST(Rational, StatusValues)
{
    EXPECT_EQ(static_cast<int>(TIFF_RATIONAL_EXACT), 0);
    EXPECT_EQ(static_cast<int>(TIFF_RATIONAL_ROUNDED), 1);
    EXPECT_EQ(static_cast<int>(TIFF_RATIONAL_RANGE), 2);
    EXPECT_EQ(static_cast<int>(TIFF_RATIONAL_UNDEFINED), 3);
    EXPECT_EQ(static_cast<int>(TIFF_RATIONAL_INVALID_ARGUMENT), 4);
}

TEST(Rational, IsValid)
{
    EXPECT_EQ(TIFFRationalIsValid({1, 0}), 0);
    EXPECT_EQ(TIFFRationalIsValid({0, 0}), 0);
    EXPECT_EQ(TIFFRationalIsValid({0, 1}), 1);
    EXPECT_EQ(TIFFRationalIsValid({UINT32_MAX, UINT32_MAX}), 1);
    EXPECT_EQ(TIFFSRationalIsValid({INT32_MIN, 0}), 0);
    EXPECT_EQ(TIFFSRationalIsValid({0, 0}), 0);
    EXPECT_EQ(TIFFSRationalIsValid({-1, -2}), 1);
    EXPECT_EQ(TIFFSRationalIsValid({1, INT32_MIN}), 1);
}

#ifndef TIFF_DISABLE_DEPRECATED
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
// The deprecated TIFFRational_t remains usable with its original fields.
TEST(Rational, DeprecatedTypeStillUsable)
{
    TIFFRational_t r = {3, 4};
    EXPECT_EQ(r.uNum, 3u);
    EXPECT_EQ(r.uDenom, 4u);
    EXPECT_EQ(sizeof(TIFFRational_t), 8u);
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif
