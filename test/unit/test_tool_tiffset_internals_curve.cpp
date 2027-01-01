/*
 * In-process tests of tools/tiffset/curve.c: the setting of TransferFunction
 * and ColorMap, on an image being written in memory.  See
 * test_tool_tiffset_internals.cpp.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffset_internals.h"

using tiffsetinternals::capture;
using tiffsetinternals::FakeField;
using tiffsetinternals::Output;
using tiffsetinternals::TiffsetImage;

namespace
{

/* The count and values as they follow the tag name on the command line,
 * value i being i * 3 modulo 65536. */
std::vector<std::string> curve(uint32_t count)
{
    std::vector<std::string> args(size_t{count} + 1);
    args[0] = std::to_string(count);
    for (uint32_t i = 0; i < count; i++)
    {
        args[size_t{i} + 1] = std::to_string(i * 3U % 65536U);
    }
    return args;
}

/* The values [first, first + count) of curve(). */
std::vector<uint16_t> expected(uint32_t first, uint32_t count)
{
    std::vector<uint16_t> values(count);
    for (uint32_t i = 0; i < count; i++)
    {
        values[i] = static_cast<uint16_t>((first + i) * 3U % 65536U);
    }
    return values;
}

/* What a call returned, wrote and reported as used. */
struct Set
{
    int ok = -1;
    int used = -7;
    Output output;
};

class TiffsetInternalsCurve : public TiffsetImage
{
  protected:
    void geometry(uint16_t bps, uint16_t spp = 1, uint16_t extra = 0)
    {
        ASSERT_EQ(TIFFSetField(tif_.get(), TIFFTAG_BITSPERSAMPLE, bps), 1);
        ASSERT_EQ(TIFFSetField(tif_.get(), TIFFTAG_SAMPLESPERPIXEL, spp), 1);
        if (extra > 0)
        {
            const std::vector<uint16_t> types(extra, EXTRASAMPLE_UNSPECIFIED);
            ASSERT_EQ(TIFFSetField(tif_.get(), TIFFTAG_EXTRASAMPLES, extra,
                                   types.data()),
                      1);
        }
    }

    Set set(const TIFFField *fip, const std::vector<std::string> &args)
    {
        std::vector<std::string> texts = args;
        std::vector<char *> pointers(texts.size() + 1, nullptr);
        for (size_t i = 0; i < texts.size(); i++)
        {
            pointers[i] = texts[i].data();
        }
        Set result;
        result.output = capture(
            [&]
            {
                result.ok = tiffset_SetCurveField(
                    tif_.get(), fip, pointers.data(),
                    static_cast<int>(texts.size()), &result.used);
            });
        return result;
    }

    Set set(uint32_t tag, const std::vector<std::string> &args)
    {
        return set(field(tag), args);
    }

    /* The curve @p index of @p tag, of @p n values; empty if not set. */
    std::vector<uint16_t> stored(uint32_t tag, int index, uint32_t n)
    {
        const uint16_t *curves[3] = {nullptr, nullptr, nullptr};
        if (TIFFGetField(tif_.get(), tag, &curves[0], &curves[1], &curves[2]) !=
                1 ||
            curves[index] == nullptr)
        {
            return std::vector<uint16_t>();
        }
        return std::vector<uint16_t>(curves[index], curves[index] + n);
    }

    /* Three curves of @p n values, the i'th starting at i * @p step. */
    void expectThree(uint32_t tag, uint32_t n, uint32_t step)
    {
        for (int i = 0; i < 3; i++)
        {
            EXPECT_EQ(stored(tag, i, n),
                      expected(static_cast<uint32_t>(i) * step, n))
                << "curve " << i;
        }
    }

    /* A call which failed, having written @p errors. */
    void expectRefused(uint32_t tag, const Set &result,
                       const std::string &errors)
    {
        EXPECT_EQ(result.ok, 0);
        EXPECT_EQ(result.used, -7);
        EXPECT_EQ(result.output.out, "");
        EXPECT_EQ(result.output.err, errors);
        EXPECT_TRUE(stored(tag, 0, 1).empty());
    }
};

void expectAccepted(const Set &result, uint32_t count)
{
    EXPECT_EQ(result.ok, 1);
    EXPECT_EQ(result.used, static_cast<int>(count) + 1);
    EXPECT_EQ(result.output.out, "");
    EXPECT_EQ(result.output.err, "");
}

TEST_F(TiffsetInternalsCurve, OneTransferCurveForAGreyImage)
{
    ASSERT_NO_FATAL_FAILURE(geometry(8));
    expectAccepted(set(TIFFTAG_TRANSFERFUNCTION, curve(256)), 256);
    EXPECT_EQ(stored(TIFFTAG_TRANSFERFUNCTION, 0, 256), expected(0, 256));
}

TEST_F(TiffsetInternalsCurve, ExtraSamplesHaveNoCurve)
{
    ASSERT_NO_FATAL_FAILURE(geometry(8, 3, 2));
    expectRefused(TIFFTAG_TRANSFERFUNCTION,
                  set(TIFFTAG_TRANSFERFUNCTION, curve(768)),
                  "Expected 256 values for TransferFunction tag, got 768\n");
    expectAccepted(set(TIFFTAG_TRANSFERFUNCTION, curve(256)), 256);
    EXPECT_EQ(stored(TIFFTAG_TRANSFERFUNCTION, 0, 256), expected(0, 256));
}

TEST_F(TiffsetInternalsCurve, ThreeTransferCurvesForAColourImage)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4, 3));
    expectAccepted(set(TIFFTAG_TRANSFERFUNCTION, curve(48)), 48);
    expectThree(TIFFTAG_TRANSFERFUNCTION, 16, 16);
}

TEST_F(TiffsetInternalsCurve, OneTransferCurveForAllColours)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4, 3));
    expectAccepted(set(TIFFTAG_TRANSFERFUNCTION, curve(16)), 16);
    expectThree(TIFFTAG_TRANSFERFUNCTION, 16, 0);
}

TEST_F(TiffsetInternalsCurve, AColourImageTakesOneOrThreeCurvesOnly)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4, 3));
    for (const uint32_t count : {0U, 15U, 17U, 32U, 47U, 49U})
    {
        expectRefused(TIFFTAG_TRANSFERFUNCTION,
                      set(TIFFTAG_TRANSFERFUNCTION, curve(count)),
                      "Expected 48 or 16 values for TransferFunction tag, "
                      "got " +
                          std::to_string(count) + "\n");
    }
}

TEST_F(TiffsetInternalsCurve, AColorMapTakesThreeCurves)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4));
    expectRefused(TIFFTAG_COLORMAP, set(TIFFTAG_COLORMAP, curve(16)),
                  "Expected 48 values for ColorMap tag, got 16\n");
    expectAccepted(set(TIFFTAG_COLORMAP, curve(48)), 48);
    expectThree(TIFFTAG_COLORMAP, 16, 16);
}

/* 65536 values a curve, which a command line cannot always hold. */
TEST_F(TiffsetInternalsCurve, SixteenBitCurves)
{
    ASSERT_NO_FATAL_FAILURE(geometry(16));
    expectAccepted(set(TIFFTAG_TRANSFERFUNCTION, curve(65536)), 65536);
    EXPECT_EQ(stored(TIFFTAG_TRANSFERFUNCTION, 0, 65536), expected(0, 65536));
    expectAccepted(set(TIFFTAG_COLORMAP, curve(196608)), 196608);
    expectThree(TIFFTAG_COLORMAP, 65536, 65536);
}

/* Without a BitsPerSample tag the default, 1, gives curves of two values. */
TEST_F(TiffsetInternalsCurve, TheDefaultBitsPerSampleIsUsed)
{
    expectAccepted(set(TIFFTAG_COLORMAP, curve(6)), 6);
    expectThree(TIFFTAG_COLORMAP, 2, 2);
}

TEST_F(TiffsetInternalsCurve, MoreThan16BitsPerSampleIsRefused)
{
    ASSERT_NO_FATAL_FAILURE(geometry(17));
    expectRefused(TIFFTAG_COLORMAP, set(TIFFTAG_COLORMAP, curve(6)),
                  "ColorMap needs BitsPerSample of 16 or less\n");
}

TEST_F(TiffsetInternalsCurve, ACountWhichIsNotOneIsRefused)
{
    ASSERT_NO_FATAL_FAILURE(geometry(8));
    for (const char *count : {"", "x", "-1", "1.5", "196609"})
    {
        expectRefused(TIFFTAG_COLORMAP, set(TIFFTAG_COLORMAP, {count, "0"}),
                      std::string("Invalid count ") + count +
                          " for ColorMap tag\n");
    }
    /* The largest count read is three curves of 65536 values. */
    expectRefused(TIFFTAG_COLORMAP, set(TIFFTAG_COLORMAP, {"196608"}),
                  "Expected 768 values for ColorMap tag, got 196608\n");
}

/* nargs is the number of arguments from the count to the last one before the
 * file name, so one less value than that can be read. */
TEST_F(TiffsetInternalsCurve, FewerValuesThanTheCountAreRefused)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4));
    std::vector<std::string> args = curve(48);
    args.pop_back();
    expectRefused(TIFFTAG_COLORMAP, set(TIFFTAG_COLORMAP, args),
                  "Number of tag values is not enough. Expected 48 values "
                  "for ColorMap tag, got 47\n");
}

/* Arguments after the values are left for the caller. */
TEST_F(TiffsetInternalsCurve, LaterArgumentsAreNotUsed)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4));
    std::vector<std::string> args(52);
    const std::vector<std::string> values = curve(48);
    std::copy(values.begin(), values.end(), args.begin());
    args[49] = "-s";
    args[50] = "270";
    args[51] = "after";
    expectAccepted(set(TIFFTAG_COLORMAP, args), 48);
}

TEST_F(TiffsetInternalsCurve, AnInvalidValueIsRefused)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4));
    for (const char *bad : {"x", "-1", "65536"})
    {
        std::vector<std::string> args = curve(48);
        args[48] = bad;
        expectRefused(TIFFTAG_COLORMAP, set(TIFFTAG_COLORMAP, args),
                      std::string("Invalid value ") + bad +
                          " for ColorMap tag\n");
    }
}

/* The values take two bytes each, of the memory limit of -m. */
TEST_F(TiffsetInternalsCurve, TheMemoryLimitApplies)
{
    ASSERT_NO_FATAL_FAILURE(geometry(8));
    tiffset_maxMalloc = 511;
    expectRefused(
        TIFFTAG_TRANSFERFUNCTION, set(TIFFTAG_TRANSFERFUNCTION, curve(256)),
        "MemoryLimitError: allocation of 512 bytes is forbidden. Limit is "
        "511.\n                  use -m option to change limit.\n"
        "No space for TransferFunction tag\n");
    tiffset_maxMalloc = 512;
    expectAccepted(set(TIFFTAG_TRANSFERFUNCTION, curve(256)), 256);
}

/* A TIFFSetField() which fails: libtiff does not know the tag of this field,
 * and reports that itself. */
TEST_F(TiffsetInternalsCurve, AFailureToSetTheFieldIsReported)
{
    ASSERT_NO_FATAL_FAILURE(geometry(4));
    const FakeField fake(TIFF_SHORT, TIFF_SETGET_OTHER, TIFF_VARIABLE);
    const Set result = set(fake.get(), curve(48));
    EXPECT_EQ(result.ok, 0);
    EXPECT_EQ(result.used, -7);
    EXPECT_EQ(result.output.out, "");
    EXPECT_EQ(result.output.err, "Failed to set Fake\n");
    EXPECT_EQ(library_.errors().size(), 1U);
}

} // namespace
