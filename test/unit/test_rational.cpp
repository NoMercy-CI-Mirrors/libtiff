// Unit tests for the public rational value API in tif_rational.c: the
// TIFFRational and TIFFSRational types, the TIFFRationalStatus values, and
// the validity, conversion, reduction and comparison functions.  These are
// black-box tests of the exported interface.

#include "tiffio.h"
#include <gtest/gtest.h>

#include "rational_golden.h"

#include <bit>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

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

/* ---- Conversion to double and float ----------------------------------- */

TEST(RationalToReal, ExactAndRoundedDouble)
{
    double v = 42.0;
    EXPECT_EQ(TIFFRationalToDouble({1, 2}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 0.5);
    EXPECT_EQ(TIFFRationalToDouble({1, 3}, &v), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(v, 0x1.5555555555555p-2);
    EXPECT_EQ(TIFFRationalToDouble({UINT32_MAX, 1}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 4294967295.0);
    EXPECT_EQ(TIFFRationalToDouble({1, UINT32_MAX}, &v), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(TIFFRationalToDouble({6, 4}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 1.5);
    EXPECT_EQ(TIFFRationalToDouble({0, 7}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 0.0);
    EXPECT_FALSE(std::signbit(v));
}

TEST(RationalToReal, FloatTiesAndSticky)
{
    float f = 42.0f;
    EXPECT_EQ(TIFFRationalToFloat({16777217, 1}, &f), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(f, 16777216.0f); // tie to even
    EXPECT_EQ(TIFFRationalToFloat({16777219, 1}, &f), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(f, 16777220.0f); // tie to even
    EXPECT_EQ(TIFFRationalToFloat({33554433, 2}, &f), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(f, 16777216.0f); // below the halfway point
    EXPECT_EQ(TIFFRationalToFloat({33554435, 2}, &f), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(f, 16777218.0f); // above the halfway point
    EXPECT_EQ(TIFFRationalToFloat({UINT32_MAX, 1}, &f), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(f, 4294967296.0f);
    EXPECT_EQ(TIFFRationalToFloat({1, 2147483648u}, &f), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(f, 0x1p-31f);
    EXPECT_EQ(TIFFRationalToFloat({3, 4}, &f), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(f, 0.75f);
}

TEST(RationalToReal, SignedEdgeCases)
{
    double v = 42.0;
    EXPECT_EQ(TIFFSRationalToDouble({INT32_MIN, 1}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, -2147483648.0);
    EXPECT_EQ(TIFFSRationalToDouble({INT32_MIN, -1}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 2147483648.0);
    EXPECT_EQ(TIFFSRationalToDouble({1, INT32_MIN}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, -0x1p-31);
    EXPECT_EQ(TIFFSRationalToDouble({INT32_MIN, INT32_MIN}, &v),
              TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 1.0);
    EXPECT_EQ(TIFFSRationalToDouble({-1, -2}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 0.5);
    EXPECT_EQ(TIFFSRationalToDouble({1, -3}, &v), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(v, -0x1.5555555555555p-2);
    EXPECT_EQ(TIFFSRationalToDouble({0, -5}, &v), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(v, 0.0);
    EXPECT_FALSE(std::signbit(v));

    float f = 42.0f;
    EXPECT_EQ(TIFFSRationalToFloat({INT32_MIN, -1}, &f), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(f, 2147483648.0f);
    EXPECT_EQ(TIFFSRationalToFloat({-16777217, 1}, &f), TIFF_RATIONAL_ROUNDED);
    EXPECT_EQ(f, -16777216.0f);
    EXPECT_EQ(TIFFSRationalToFloat({0, INT32_MIN}, &f), TIFF_RATIONAL_EXACT);
    EXPECT_EQ(f, 0.0f);
    EXPECT_FALSE(std::signbit(f));
}

TEST(RationalToReal, ZeroDenominatorLeavesOutputUnchanged)
{
    double v = 42.0;
    float f = 42.0f;
    EXPECT_EQ(TIFFRationalToDouble({5, 0}, &v), TIFF_RATIONAL_UNDEFINED);
    EXPECT_EQ(TIFFSRationalToDouble({INT32_MIN, 0}, &v),
              TIFF_RATIONAL_UNDEFINED);
    EXPECT_EQ(TIFFRationalToFloat({0, 0}, &f), TIFF_RATIONAL_UNDEFINED);
    EXPECT_EQ(TIFFSRationalToFloat({-1, 0}, &f), TIFF_RATIONAL_UNDEFINED);
    EXPECT_EQ(v, 42.0);
    EXPECT_EQ(f, 42.0f);
}

TEST(RationalToReal, NullOutput)
{
    EXPECT_EQ(TIFFRationalToDouble({1, 2}, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFSRationalToDouble({1, 2}, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFRationalToFloat({1, 2}, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFSRationalToFloat({1, 2}, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    // A NULL output takes precedence over an undefined value.
    EXPECT_EQ(TIFFRationalToDouble({0, 0}, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFSRationalToFloat({0, 0}, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
}

TEST(RationalToReal, GoldenUnsigned)
{
    for (const auto &row : kToRealUnsigned)
    {
        SCOPED_TRACE(::testing::Message()
                     << row.numerator << "/" << row.denominator);
        double v = 0.0;
        float f = 0.0f;
        EXPECT_EQ(TIFFRationalToDouble({row.numerator, row.denominator}, &v),
                  row.double_status);
        EXPECT_EQ(std::bit_cast<uint64_t>(v), row.double_bits);
        EXPECT_EQ(TIFFRationalToFloat({row.numerator, row.denominator}, &f),
                  row.float_status);
        EXPECT_EQ(std::bit_cast<uint32_t>(f), row.float_bits);
    }
}

TEST(RationalToReal, GoldenSigned)
{
    for (const auto &row : kToRealSigned)
    {
        SCOPED_TRACE(::testing::Message()
                     << row.numerator << "/" << row.denominator);
        double v = 0.0;
        float f = 0.0f;
        EXPECT_EQ(TIFFSRationalToDouble({row.numerator, row.denominator}, &v),
                  row.double_status);
        EXPECT_EQ(std::bit_cast<uint64_t>(v), row.double_bits);
        EXPECT_EQ(TIFFSRationalToFloat({row.numerator, row.denominator}, &f),
                  row.float_status);
        EXPECT_EQ(std::bit_cast<uint32_t>(f), row.float_bits);
    }
}

/* ---- Conversion from double ------------------------------------------- */

namespace
{

struct FromCase
{
    double x;
    TIFFRationalStatus status;
    int64_t numerator;
    int64_t denominator;
};

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

void CheckUnsigned(const FromCase &c)
{
    SCOPED_TRACE(::testing::Message() << std::hexfloat << c.x);
    TIFFRational r{42, 42};
    EXPECT_EQ(TIFFRationalFromDouble(c.x, &r), c.status);
    if (c.status == TIFF_RATIONAL_EXACT || c.status == TIFF_RATIONAL_ROUNDED)
    {
        EXPECT_EQ(static_cast<int64_t>(r.numerator), c.numerator);
        EXPECT_EQ(static_cast<int64_t>(r.denominator), c.denominator);
    }
    else
    {
        EXPECT_EQ(r.numerator, 42u);
        EXPECT_EQ(r.denominator, 42u);
    }
}

void CheckSigned(const FromCase &c)
{
    SCOPED_TRACE(::testing::Message() << std::hexfloat << c.x);
    TIFFSRational r{42, 42};
    EXPECT_EQ(TIFFSRationalFromDouble(c.x, &r), c.status);
    if (c.status == TIFF_RATIONAL_EXACT || c.status == TIFF_RATIONAL_ROUNDED)
    {
        EXPECT_EQ(static_cast<int64_t>(r.numerator), c.numerator);
        EXPECT_EQ(static_cast<int64_t>(r.denominator), c.denominator);
    }
    else
    {
        EXPECT_EQ(r.numerator, 42);
        EXPECT_EQ(r.denominator, 42);
    }
}

} // namespace

TEST(RationalFromDouble, Unsigned)
{
    const FromCase cases[] = {
        {0.5, TIFF_RATIONAL_EXACT, 1, 2},
        {-0.0, TIFF_RATIONAL_EXACT, 0, 1},
        {0.0, TIFF_RATIONAL_EXACT, 0, 1},
        {3.0, TIFF_RATIONAL_EXACT, 3, 1},
        {0.1, TIFF_RATIONAL_ROUNDED, 1, 10},
        {4294967295.0, TIFF_RATIONAL_EXACT, 4294967295, 1},
        // Tie: equal distances; smaller numerator wins.
        {4294967294.5, TIFF_RATIONAL_ROUNDED, 4294967294, 1},
        // Tie with 4294967295/2: equal distances; smaller denominator wins.
        {2147483647.75, TIFF_RATIONAL_ROUNDED, 2147483648, 1},
        {0x1p-31, TIFF_RATIONAL_EXACT, 1, 2147483648},
        {0x1p-32, TIFF_RATIONAL_ROUNDED, 1, 4294967295},
        {0x1p-33, TIFF_RATIONAL_ROUNDED, 0, 1},
        {1e-300, TIFF_RATIONAL_ROUNDED, 0, 1},
        {4.9e-324, TIFF_RATIONAL_ROUNDED, 0, 1},
        {0.999999999999, TIFF_RATIONAL_ROUNDED, 1, 1},
        {3.141592653589793, TIFF_RATIONAL_ROUNDED, 2698940791, 859099536},
        {4294967295.25, TIFF_RATIONAL_RANGE, 0, 0},
        {4294967296.0, TIFF_RATIONAL_RANGE, 0, 0},
        {std::nextafter(4294967295.0, kInf), TIFF_RATIONAL_RANGE, 0, 0},
        {DBL_MAX, TIFF_RATIONAL_RANGE, 0, 0},
        {-1e-300, TIFF_RATIONAL_RANGE, 0, 0},
        {-1.0, TIFF_RATIONAL_RANGE, 0, 0},
        {kInf, TIFF_RATIONAL_RANGE, 0, 0},
        {-kInf, TIFF_RATIONAL_RANGE, 0, 0},
        {kNaN, TIFF_RATIONAL_UNDEFINED, 0, 0},
    };
    for (const auto &c : cases)
    {
        CheckUnsigned(c);
    }
}

TEST(RationalFromDouble, Signed)
{
    const FromCase cases[] = {
        {-0.5, TIFF_RATIONAL_EXACT, -1, 2},
        {-0.0, TIFF_RATIONAL_EXACT, 0, 1},
        {-2147483648.0, TIFF_RATIONAL_EXACT, INT32_MIN, 1},
        {2147483647.0, TIFF_RATIONAL_EXACT, INT32_MAX, 1},
        {2147483646.5, TIFF_RATIONAL_ROUNDED, 2147483646, 1},
        // Tie: equal distances; smaller magnitude wins.
        {-2147483647.5, TIFF_RATIONAL_ROUNDED, -2147483647, 1},
        // Tie with -2147483647/2: equal distances; smaller denominator wins.
        {-1073741823.25, TIFF_RATIONAL_ROUNDED, -1073741823, 1},
        {0x1p-31, TIFF_RATIONAL_ROUNDED, 1, 2147483647},
        {-0x1p-31, TIFF_RATIONAL_ROUNDED, -1, 2147483647},
        {-1e-300, TIFF_RATIONAL_ROUNDED, 0, 1},
        {3.141592653589793, TIFF_RATIONAL_ROUNDED, 1881244168, 598818617},
        {-3.141592653589793, TIFF_RATIONAL_ROUNDED, -1881244168, 598818617},
        {2147483648.0, TIFF_RATIONAL_RANGE, 0, 0},
        {-2147483648.5, TIFF_RATIONAL_RANGE, 0, 0},
        {std::nextafter(-2147483648.0, -kInf), TIFF_RATIONAL_RANGE, 0, 0},
        {-DBL_MAX, TIFF_RATIONAL_RANGE, 0, 0},
        {kInf, TIFF_RATIONAL_RANGE, 0, 0},
        {-kInf, TIFF_RATIONAL_RANGE, 0, 0},
        {kNaN, TIFF_RATIONAL_UNDEFINED, 0, 0},
    };
    for (const auto &c : cases)
    {
        CheckSigned(c);
    }
}

TEST(RationalFromDouble, NullOutput)
{
    EXPECT_EQ(TIFFRationalFromDouble(0.5, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFSRationalFromDouble(0.5, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFRationalFromDouble(kNaN, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
    EXPECT_EQ(TIFFSRationalFromDouble(-kInf, nullptr),
              TIFF_RATIONAL_INVALID_ARGUMENT);
}

TEST(RationalFromDouble, GoldenUnsigned)
{
    for (const auto &row : kFromDoubleUnsigned)
    {
        CheckUnsigned({std::bit_cast<double>(row.bits), row.status,
                       row.numerator, row.denominator});
    }
}

TEST(RationalFromDouble, GoldenSigned)
{
    for (const auto &row : kFromDoubleSigned)
    {
        CheckSigned({std::bit_cast<double>(row.bits), row.status, row.numerator,
                     row.denominator});
    }
}

// An exact conversion converts back to the same double.
TEST(RationalFromDouble, ExactResultsRoundTrip)
{
    for (const auto &row : kFromDoubleUnsigned)
    {
        if (row.status != TIFF_RATIONAL_EXACT)
        {
            continue;
        }
        const double x = std::bit_cast<double>(row.bits);
        SCOPED_TRACE(::testing::Message() << std::hexfloat << x);
        TIFFRational r{};
        double back = 0.0;
        ASSERT_EQ(TIFFRationalFromDouble(x, &r), TIFF_RATIONAL_EXACT);
        EXPECT_EQ(TIFFRationalToDouble(r, &back), TIFF_RATIONAL_EXACT);
        EXPECT_EQ(back, x);
    }
    for (const auto &row : kFromDoubleSigned)
    {
        if (row.status != TIFF_RATIONAL_EXACT)
        {
            continue;
        }
        const double x = std::bit_cast<double>(row.bits);
        SCOPED_TRACE(::testing::Message() << std::hexfloat << x);
        TIFFSRational r{};
        double back = 0.0;
        ASSERT_EQ(TIFFSRationalFromDouble(x, &r), TIFF_RATIONAL_EXACT);
        EXPECT_EQ(TIFFSRationalToDouble(r, &back), TIFF_RATIONAL_EXACT);
        EXPECT_EQ(back, x);
    }
}
