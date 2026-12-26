/*
 * In-process tests of tools/tiff2bw/convert.c: the weighing of rows of
 * samples and of colour map entries, and the test of a colour map's depth.
 *
 * The weights are 256ths: the default 30, 59 and 11 per cent are 77, 151 and
 * 28, and a grey sample is the weighted sum / 256, rounded down.
 */

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2bw_internals.h"
#include "tiff_test_support.h"
#include "tool_converter_internals.h"

using convertertool::Bytes;
using convertertool::Image;
using convertertool::MemoryInput;
using tiff2bwinternals::Tiff2bwState;

namespace
{

/* Eight pixels: the three primaries, white, black and three mixtures. */
constexpr std::array<uint8_t, 8> kRed = {255, 0, 0, 255, 0, 10, 99, 1};
constexpr std::array<uint8_t, 8> kGreen = {0, 255, 0, 255, 0, 200, 98, 2};
constexpr std::array<uint8_t, 8> kBlue = {0, 0, 255, 255, 0, 30, 97, 3};

/* A weight setting, in per cent, and the grey samples of the eight pixels. */
struct Weighting
{
    const char *name;
    int red;
    int green;
    int blue;
    Bytes grey;
};

/* GoogleTest prints a parameter with this. */
void PrintTo(const Weighting &weighting, std::ostream *out)
{
    *out << weighting.name;
}

class Tiff2bwInternalsConvert : public Tiff2bwState,
                                public ::testing::WithParamInterface<Weighting>
{
  protected:
    void SetUp() override
    {
        Tiff2bwState::SetUp();
        tiff2bw_RED = PCT(GetParam().red);
        tiff2bw_GREEN = PCT(GetParam().green);
        tiff2bw_BLUE = PCT(GetParam().blue);
    }

    /* The first @p width grey samples, then the filler which shows that
     * nothing more was written. */
    static Bytes expected(size_t width)
    {
        Bytes all(kRed.size() + 1, kFiller);
        std::copy_n(GetParam().grey.begin(), width, all.begin());
        return all;
    }

    static constexpr uint8_t kFiller = 0xAA;
    Bytes out = Bytes(9, kFiller);
};

/* The widths which each conversion is given. */
const uint32_t kWidths[] = {0, 1, 3, 8};

TEST_P(Tiff2bwInternalsConvert, ContiguousSamples)
{
    Bytes rgb(3 * kRed.size());
    for (size_t i = 0; i < kRed.size(); i++)
    {
        rgb[3 * i] = kRed[i];
        rgb[3 * i + 1] = kGreen[i];
        rgb[3 * i + 2] = kBlue[i];
    }
    for (const uint32_t width : kWidths)
    {
        std::fill(out.begin(), out.end(), kFiller);
        tiff2bw_compresscontig(out.data(), rgb.data(), width);
        EXPECT_EQ(out, expected(width)) << width;
    }
}

TEST_P(Tiff2bwInternalsConvert, SeparateSamples)
{
    Bytes red(kRed.begin(), kRed.end());
    Bytes green(kGreen.begin(), kGreen.end());
    Bytes blue(kBlue.begin(), kBlue.end());
    for (const uint32_t width : kWidths)
    {
        std::fill(out.begin(), out.end(), kFiller);
        tiff2bw_compresssep(out.data(), red.data(), green.data(), blue.data(),
                            width);
        EXPECT_EQ(out, expected(width)) << width;
    }
}

/* The pixels as indices into a map which holds them in another order: entry
 * 7 - i is pixel i. */
TEST_P(Tiff2bwInternalsConvert, PaletteIndices)
{
    std::vector<uint16_t> red(kRed.rbegin(), kRed.rend());
    std::vector<uint16_t> green(kGreen.rbegin(), kGreen.rend());
    std::vector<uint16_t> blue(kBlue.rbegin(), kBlue.rend());
    Bytes indices = {7, 6, 5, 4, 3, 2, 1, 0};
    for (const uint32_t width : kWidths)
    {
        std::fill(out.begin(), out.end(), kFiller);
        tiff2bw_compresspalette(out.data(), indices.data(), width, red.data(),
                                green.data(), blue.data());
        EXPECT_EQ(out, expected(width)) << width;
    }
}

/* See issue #1318.  33, 33 and 34 per
 * cent are 84, 84 and 87, which sum to 255: white becomes 254. */
INSTANTIATE_TEST_SUITE_P(
    Weights, Tiff2bwInternalsConvert,
    ::testing::Values(
        Weighting{"Default", 30, 59, 11, {76, 150, 27, 255, 0, 124, 98, 1}},
        Weighting{"RedOnly", 100, 0, 0, {255, 0, 0, 255, 0, 10, 99, 1}},
        Weighting{"GreenOnly", 0, 100, 0, {0, 255, 0, 255, 0, 200, 98, 2}},
        Weighting{"BlueOnly", 0, 0, 100, {0, 0, 255, 255, 0, 30, 97, 3}},
        Weighting{"Thirds", 33, 33, 34, {83, 83, 86, 254, 0, 79, 97, 2}}),
    [](const ::testing::TestParamInfo<Weighting> &info)
    { return std::string(info.param.name); });

/* -------------------------------------------------------------------- */
/* The depth of a colour map                                             */

class Tiff2bwInternalsColorMap : public Tiff2bwState
{
  protected:
    /* The result for the three tables, with the warnings in diagnostics. */
    int check(std::vector<uint16_t> red, std::vector<uint16_t> green,
              std::vector<uint16_t> blue, int entries)
    {
        return tiff2bw_checkcmap(file_.get(), entries, red.data(), green.data(),
                                 blue.data());
    }

    void expectEightBit(int result)
    {
        EXPECT_EQ(result, 8);
        ASSERT_EQ(diagnostics_.warnings().size(), 1U);
        EXPECT_TRUE(tifftest::isDiag(diagnostics_.warnings()[0], "map.tif",
                                     {"Assuming 8-bit colormap"}));
        EXPECT_TRUE(diagnostics_.errors().empty());
        diagnostics_.warnings().clear();
    }

    void expectSixteenBit(int result)
    {
        EXPECT_EQ(result, 16);
        EXPECT_TRUE(diagnostics_.warnings().empty());
        EXPECT_TRUE(diagnostics_.errors().empty());
    }

  private:
    MemoryInput file_{"map.tif", {Image{}}};
    tifftest::GlobalDiagnostics diagnostics_;
};

TEST_F(Tiff2bwInternalsColorMap, ValuesUpTo255AreEightBit)
{
    expectEightBit(check({0, 255, 1}, {255, 0, 2}, {3, 4, 255}, 3));
}

TEST_F(Tiff2bwInternalsColorMap, AValueOf256IsSixteenBit)
{
    expectSixteenBit(check({256, 0, 0}, {0, 0, 0}, {0, 0, 0}, 3));
    expectSixteenBit(check({0, 0, 0}, {0, 256, 0}, {0, 0, 0}, 3));
    expectSixteenBit(check({0, 0, 0}, {0, 0, 0}, {0, 0, 256}, 3));
    expectSixteenBit(check({65535, 0, 0}, {0, 0, 0}, {0, 0, 0}, 3));
}

/* Only the entries counted are read. */
TEST_F(Tiff2bwInternalsColorMap, EntriesPastTheCountAreIgnored)
{
    expectEightBit(check({1, 2, 60000}, {3, 4, 60000}, {5, 6, 60000}, 2));
    expectEightBit(check({60000}, {60000}, {60000}, 0));
}

} // namespace
