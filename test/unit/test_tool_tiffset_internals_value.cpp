/*
 * In-process tests of tools/tiffset/value.c: the parsing of tag values given
 * on the command line.  See test_tool_tiffset_internals.cpp.
 */

#include <cfloat>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffset_internals.h"

using tiffsetinternals::capture;
using tiffsetinternals::FakeField;
using tiffsetinternals::Output;
using tiffsetinternals::TiffsetState;

namespace
{

using TiffsetInternalsValue = TiffsetState;

/* What a parse returned, wrote and stored. */
struct Parsed
{
    int ok = -1;
    TagValue value;
    Output output;
};

Parsed parse(const char *text, const TIFFField *fip)
{
    Parsed result;
    std::memset(&result.value, 0xA5, sizeof(result.value));
    result.output = capture(
        [&] { result.ok = tiffset_ParseTagValue(text, fip, &result.value); });
    return result;
}

std::string invalid(const char *text)
{
    return std::string("Invalid value ") + text + " for Fake tag\n";
}

const char *const kUnsupported = "tiffset cannot set Fake: unsupported type\n";

/* The malformed texts which every numeric type refuses. */
const char *const kMalformed[] = {"", "x", "1x", "1,2", "--1", "."};

struct UnsignedCase
{
    TIFFDataType type;
    TIFFSetGetFieldType setGet;
    const char *maximum;
    uint64_t value;
    const char *above;
};

TEST_F(TiffsetInternalsValue, UnsignedTypesTakeTheirWholeRangeAndNoMore)
{
    const UnsignedCase cases[] = {
        {TIFF_BYTE, TIFF_SETGET_UINT8, "255", UINT8_MAX, "256"},
        {TIFF_UNDEFINED, TIFF_SETGET_UINT8, "255", UINT8_MAX, "256"},
        {TIFF_SHORT, TIFF_SETGET_UINT16, "65535", UINT16_MAX, "65536"},
        {TIFF_LONG, TIFF_SETGET_UINT32, "4294967295", UINT32_MAX, "4294967296"},
        /* The width of an IFD value follows the set/get type. */
        {TIFF_IFD, TIFF_SETGET_IFD8, "18446744073709551615", UINT64_MAX,
         "18446744073709551616"},
        {TIFF_IFD, TIFF_SETGET_UINT32, "4294967295", UINT32_MAX, "4294967296"},
        {TIFF_LONG8, TIFF_SETGET_UINT64, "18446744073709551615", UINT64_MAX,
         "18446744073709551616"},
        {TIFF_IFD8, TIFF_SETGET_IFD8, "18446744073709551615", UINT64_MAX,
         "18446744073709551616"},
    };
    for (const UnsignedCase &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.type) + " up to " + c.maximum);
        const FakeField fake(c.type, c.setGet);
        const Parsed low = parse("0", fake.get());
        EXPECT_EQ(low.ok, 1);
        EXPECT_EQ(low.value.u, 0U);
        const Parsed high = parse(c.maximum, fake.get());
        EXPECT_EQ(high.ok, 1);
        EXPECT_EQ(high.value.u, c.value);
        EXPECT_EQ(high.output.out, "");
        EXPECT_EQ(high.output.err, "");
        for (const char *bad : {c.above, "-1", "1.5", "0x10"})
        {
            const Parsed parsed = parse(bad, fake.get());
            EXPECT_EQ(parsed.ok, 0) << bad;
            EXPECT_EQ(parsed.output.out, "");
            EXPECT_EQ(parsed.output.err, invalid(bad));
        }
        for (const char *bad : kMalformed)
        {
            const Parsed parsed = parse(bad, fake.get());
            EXPECT_EQ(parsed.ok, 0) << bad;
            EXPECT_EQ(parsed.output.err, invalid(bad));
        }
    }
}

struct SignedCase
{
    TIFFDataType type;
    const char *minimum;
    int64_t low;
    const char *below;
    const char *maximum;
    int64_t high;
    const char *above;
};

TEST_F(TiffsetInternalsValue, SignedTypesTakeTheirWholeRangeAndNoMore)
{
    const SignedCase cases[] = {
        {TIFF_SBYTE, "-128", INT8_MIN, "-129", "127", INT8_MAX, "128"},
        {TIFF_SSHORT, "-32768", INT16_MIN, "-32769", "32767", INT16_MAX,
         "32768"},
        {TIFF_SLONG, "-2147483648", INT32_MIN, "-2147483649", "2147483647",
         INT32_MAX, "2147483648"},
        {TIFF_SLONG8, "-9223372036854775808", INT64_MIN, "-9223372036854775809",
         "9223372036854775807", INT64_MAX, "9223372036854775808"},
    };
    for (const SignedCase &c : cases)
    {
        SCOPED_TRACE(c.type);
        const FakeField fake(c.type, TIFF_SETGET_SINT64);
        const Parsed low = parse(c.minimum, fake.get());
        EXPECT_EQ(low.ok, 1);
        EXPECT_EQ(low.value.i, c.low);
        const Parsed high = parse(c.maximum, fake.get());
        EXPECT_EQ(high.ok, 1);
        EXPECT_EQ(high.value.i, c.high);
        EXPECT_EQ(high.output.err, "");
        for (const char *bad : {c.below, c.above, "1.5", "0x10"})
        {
            const Parsed parsed = parse(bad, fake.get());
            EXPECT_EQ(parsed.ok, 0) << bad;
            EXPECT_EQ(parsed.output.err, invalid(bad));
        }
        for (const char *bad : kMalformed)
        {
            const Parsed parsed = parse(bad, fake.get());
            EXPECT_EQ(parsed.ok, 0) << bad;
            EXPECT_EQ(parsed.output.err, invalid(bad));
        }
    }
}

/* FLOAT and the rationals are limited to the range of a float, but the
 * parsed double is kept unrounded. */
TEST_F(TiffsetInternalsValue, FloatAndRationalTypesKeepADoubleInFloatRange)
{
    for (const TIFFDataType type : {TIFF_FLOAT, TIFF_RATIONAL, TIFF_SRATIONAL})
    {
        SCOPED_TRACE(type);
        const FakeField fake(type, TIFF_SETGET_FLOAT);
        const Parsed tenth = parse("0.1", fake.get());
        EXPECT_EQ(tenth.ok, 1);
        EXPECT_EQ(tenth.value.d, 0.1);
        /* Negative values are taken for the unsigned RATIONAL too. */
        const Parsed negative = parse("-2.5e3", fake.get());
        EXPECT_EQ(negative.ok, 1);
        EXPECT_EQ(negative.value.d, -2500.0);
        const Parsed largest = parse("3.40282346638528859812e38", fake.get());
        EXPECT_EQ(largest.ok, 1);
        EXPECT_EQ(largest.value.d, static_cast<double>(FLT_MAX));
        for (const char *bad : {"3.5e38", "-3.5e38", "inf", "nan", "1e"})
        {
            const Parsed parsed = parse(bad, fake.get());
            EXPECT_EQ(parsed.ok, 0) << bad;
            EXPECT_EQ(parsed.output.err, invalid(bad));
        }
        for (const char *bad : kMalformed)
        {
            EXPECT_EQ(parse(bad, fake.get()).ok, 0) << bad;
        }
    }
}

/* DOUBLE, and TIFF_ANY with a double set/get type (SMinSampleValue and
 * SMaxSampleValue), take the whole range of a double. */
TEST_F(TiffsetInternalsValue, DoubleAndAnyTypesTakeADouble)
{
    for (const TIFFDataType type : {TIFF_DOUBLE, TIFF_NOTYPE})
    {
        SCOPED_TRACE(type);
        const FakeField fake(type, TIFF_SETGET_DOUBLE);
        const Parsed large = parse("1e300", fake.get());
        EXPECT_EQ(large.ok, 1);
        EXPECT_EQ(large.value.d, 1e300);
        const Parsed largest = parse("-1.7976931348623157e308", fake.get());
        EXPECT_EQ(largest.ok, 1);
        EXPECT_EQ(largest.value.d, -DBL_MAX);
        for (const char *bad : {"1e309", "inf", "nan"})
        {
            const Parsed parsed = parse(bad, fake.get());
            EXPECT_EQ(parsed.ok, 0) << bad;
            EXPECT_EQ(parsed.output.err, invalid(bad));
        }
        for (const char *bad : kMalformed)
        {
            EXPECT_EQ(parse(bad, fake.get()).ok, 0) << bad;
        }
    }
}

/* An ASCII value is set as text: any is accepted, and the value is left
 * zero. */
TEST_F(TiffsetInternalsValue, AsciiIsNotParsed)
{
    const FakeField fake(TIFF_ASCII, TIFF_SETGET_ASCII);
    for (const char *text : {"", "x", "12"})
    {
        const Parsed parsed = parse(text, fake.get());
        EXPECT_EQ(parsed.ok, 1) << text;
        EXPECT_EQ(parsed.value.u, 0U) << text;
        EXPECT_EQ(parsed.output.err, "");
    }
}

TEST_F(TiffsetInternalsValue, OtherTypesAreRefused)
{
    const FakeField any(TIFF_NOTYPE, TIFF_SETGET_UINT32);
    const FakeField unknown(static_cast<TIFFDataType>(14), TIFF_SETGET_UINT32);
    for (const TIFFField *fip : {any.get(), unknown.get()})
    {
        const Parsed parsed = parse("1", fip);
        EXPECT_EQ(parsed.ok, 0);
        EXPECT_EQ(parsed.value.u, 0U);
        EXPECT_EQ(parsed.output.out, "");
        EXPECT_EQ(parsed.output.err, kUnsupported);
    }
}

/* -------------------------------------------------------------------- */
/* tiffset_ParseSingleValue()                                            */

/* The arguments as main() passes them. */
class Arguments
{
  public:
    explicit Arguments(const std::vector<std::string> &texts)
        : texts_(texts), pointers_(texts.size() + 1, nullptr)
    {
        for (size_t i = 0; i < texts_.size(); i++)
        {
            pointers_[i] = texts_[i].data();
        }
    }
    char *const *get() const { return pointers_.data(); }
    int count() const { return static_cast<int>(texts_.size()); }

  private:
    std::vector<std::string> texts_;
    std::vector<char *> pointers_;
};

Parsed parseSingle(const TIFFField *fip, const std::vector<std::string> &texts)
{
    const Arguments args(texts);
    Parsed result;
    std::memset(&result.value, 0xA5, sizeof(result.value));
    result.output = capture(
        [&]
        {
            result.ok = tiffset_ParseSingleValue(fip, args.get(), args.count(),
                                                 &result.value);
        });
    return result;
}

const char *const kOneValue =
    "Fake takes one value, the same for every sample\n";

TEST_F(TiffsetInternalsValue, OneOrMoreEqualValuesGiveThatValue)
{
    const FakeField fake(TIFF_SHORT, TIFF_SETGET_UINT16, TIFF_VARIABLE);
    for (const std::vector<std::string> &texts :
         {std::vector<std::string>{"7"},
          std::vector<std::string>{"7", "7", "07"}})
    {
        const Parsed parsed = parseSingle(fake.get(), texts);
        EXPECT_EQ(parsed.ok, 1);
        EXPECT_EQ(parsed.value.u, 7U);
        EXPECT_EQ(parsed.output.out, "");
        EXPECT_EQ(parsed.output.err, "");
    }
}

struct SingleCase
{
    TIFFDataType type;
    TIFFSetGetFieldType setGet;
    const char *text;
    const char *other;
};

/* Every type which is parsed from numbers: equal values give the value which
 * one of them does, and a different one is refused. */
TEST_F(TiffsetInternalsValue, EveryNumericTypeTakesEqualValuesOnly)
{
    const SingleCase cases[] = {
        {TIFF_BYTE, TIFF_SETGET_UINT8, "255", "254"},
        {TIFF_UNDEFINED, TIFF_SETGET_UINT8, "255", "0"},
        {TIFF_SHORT, TIFF_SETGET_UINT16, "65535", "1"},
        {TIFF_LONG, TIFF_SETGET_UINT32, "4294967295", "4294967294"},
        {TIFF_IFD, TIFF_SETGET_UINT32, "8", "16"},
        {TIFF_IFD, TIFF_SETGET_IFD8, "4294967296", "0"},
        {TIFF_LONG8, TIFF_SETGET_UINT64, "4294967297", "1"},
        {TIFF_IFD8, TIFF_SETGET_IFD8, "4294967297", "1"},
        {TIFF_SBYTE, TIFF_SETGET_SINT8, "-128", "127"},
        {TIFF_SSHORT, TIFF_SETGET_SINT16, "-1", "1"},
        {TIFF_SLONG, TIFF_SETGET_SINT32, "-2147483648", "0"},
        {TIFF_SLONG8, TIFF_SETGET_SINT64, "-4294967297", "-1"},
        {TIFF_FLOAT, TIFF_SETGET_FLOAT, "1.5", "-1.5"},
        {TIFF_RATIONAL, TIFF_SETGET_FLOAT, "0.5", "2"},
        {TIFF_SRATIONAL, TIFF_SETGET_FLOAT, "-0.5", "0.5"},
        {TIFF_DOUBLE, TIFF_SETGET_DOUBLE, "1e300", "-1e300"},
        {TIFF_NOTYPE, TIFF_SETGET_DOUBLE, "2.5", "2.25"},
    };
    for (const SingleCase &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.type) + " " + c.text);
        const FakeField fake(c.type, c.setGet, TIFF_VARIABLE);
        const Parsed one = parse(c.text, fake.get());
        ASSERT_EQ(one.ok, 1);
        const Parsed same = parseSingle(fake.get(), {c.text, c.text, c.text});
        EXPECT_EQ(same.ok, 1);
        /* The union holds one 8-byte value, whichever member it is. */
        EXPECT_EQ(same.value.u, one.value.u);
        EXPECT_EQ(same.output.err, "");
        const Parsed different = parseSingle(fake.get(), {c.text, c.other});
        EXPECT_EQ(different.ok, 0);
        EXPECT_EQ(different.output.err, kOneValue);
    }
}

TEST_F(TiffsetInternalsValue, AnUnsupportedTypeIsReportedOnce)
{
    const FakeField fake(TIFF_NOTYPE, TIFF_SETGET_UINT16, TIFF_VARIABLE);
    const Parsed parsed = parseSingle(fake.get(), {"1", "1"});
    EXPECT_EQ(parsed.ok, 0);
    EXPECT_EQ(parsed.output.err, kUnsupported);
}

TEST_F(TiffsetInternalsValue, SignedValuesAreCompared)
{
    const FakeField fake(TIFF_SSHORT, TIFF_SETGET_SINT16, TIFF_VARIABLE);
    const Parsed same = parseSingle(fake.get(), {"-3", "-3"});
    EXPECT_EQ(same.ok, 1);
    EXPECT_EQ(same.value.i, -3);
    const Parsed different = parseSingle(fake.get(), {"-3", "3"});
    EXPECT_EQ(different.ok, 0);
    EXPECT_EQ(different.output.err, kOneValue);
}

/* Doubles are compared by value, not by their text or bits. */
TEST_F(TiffsetInternalsValue, DoubleValuesAreComparedByValue)
{
    const FakeField fake(TIFF_DOUBLE, TIFF_SETGET_DOUBLE, TIFF_VARIABLE);
    const Parsed same = parseSingle(fake.get(), {"1", "1.0", "0.1e1"});
    EXPECT_EQ(same.ok, 1);
    EXPECT_EQ(same.value.d, 1.0);
    EXPECT_EQ(parseSingle(fake.get(), {"0", "-0"}).ok, 1);
    for (const char *other : {"0.5", "1.5"})
    {
        const Parsed parsed = parseSingle(fake.get(), {"1", "1", other});
        EXPECT_EQ(parsed.ok, 0) << other;
        EXPECT_EQ(parsed.output.err, kOneValue);
    }
}

TEST_F(TiffsetInternalsValue, DifferentValuesAreRefused)
{
    const FakeField fake(TIFF_SHORT, TIFF_SETGET_UINT16, TIFF_VARIABLE);
    for (const std::vector<std::string> &texts :
         {std::vector<std::string>{"1", "2"},
          std::vector<std::string>{"1", "1", "2"},
          std::vector<std::string>{"2", "1", "1"}})
    {
        const Parsed parsed = parseSingle(fake.get(), texts);
        EXPECT_EQ(parsed.ok, 0);
        EXPECT_EQ(parsed.output.err, kOneValue);
    }
}

TEST_F(TiffsetInternalsValue, NoValueIsRefused)
{
    const FakeField fake(TIFF_SHORT, TIFF_SETGET_UINT16, TIFF_VARIABLE);
    const Parsed parsed = parseSingle(fake.get(), {});
    EXPECT_EQ(parsed.ok, 0);
    EXPECT_EQ(parsed.output.out, "");
    EXPECT_EQ(parsed.output.err, kOneValue);
}

/* The first value which cannot be parsed is reported, and nothing else. */
TEST_F(TiffsetInternalsValue, AnInvalidValueIsReportedOnce)
{
    const FakeField fake(TIFF_SHORT, TIFF_SETGET_UINT16, TIFF_VARIABLE);
    const Parsed first = parseSingle(fake.get(), {"x", "y"});
    EXPECT_EQ(first.ok, 0);
    EXPECT_EQ(first.output.err, invalid("x"));
    const Parsed later = parseSingle(fake.get(), {"1", "1", "70000", "x"});
    EXPECT_EQ(later.ok, 0);
    EXPECT_EQ(later.output.err, invalid("70000"));
}

/* A value after the first which differs is not looked at. */
TEST_F(TiffsetInternalsValue, ParsingStopsAtTheFirstDifference)
{
    const FakeField fake(TIFF_SHORT, TIFF_SETGET_UINT16, TIFF_VARIABLE);
    const Parsed parsed = parseSingle(fake.get(), {"1", "2", "x"});
    EXPECT_EQ(parsed.ok, 0);
    EXPECT_EQ(parsed.output.err, kOneValue);
}

} // namespace
