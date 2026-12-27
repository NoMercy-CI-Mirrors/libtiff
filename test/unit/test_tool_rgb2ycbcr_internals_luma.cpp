/*
 * In-process tests of luma.c of rgb2ycbcr: the luma tables, the coding of a
 * value, the conversion of a clump and the failure to allocate a table.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <gtest/gtest.h>

#include "rgb2ycbcr_internals.h"
#include "tool_allocation_refusal.h"

using namespace rgb2ycbcrinternals;

namespace
{

class Rgb2YCbCrInternalsLuma : public Rgb2YCbCrState
{
  protected:
    static uint32_t pixel(uint32_t red, uint32_t green, uint32_t blue)
    {
        return red | (green << 8) | (blue << 16) | 0xFF000000U;
    }

    /* The clump of @p ch by @p cw pixels of a raster of @p width, whose top
     * row is the second half of @p raster, converted under the subsampling
     * @p hs by @p vs. */
    static Bytes clump(const std::vector<uint32_t> &raster, uint32_t width,
                       uint32_t ch, uint32_t cw, uint16_t hs, uint16_t vs)
    {
        rgb2ycbcr_horizSubSampling = hs;
        rgb2ycbcr_vertSubSampling = vs;
        freeLumaTables();
        rgb2ycbcr_setupLumaTables();
        Bytes out(size_t{hs} * vs + 2);
        std::vector<uint32_t> copy = raster;
        rgb2ycbcr_cvtClump(out.data(), copy.data() + (copy.size() - width), ch,
                           cw, width);
        return out;
    }
};

TEST_F(Rgb2YCbCrInternalsLuma, TablesAreTheCoefficientsTimesTheValue)
{
    rgb2ycbcr_setupLumaTables();
    for (int i = 0; i < 256; i++)
    {
        const auto v = static_cast<float>(i);
        EXPECT_EQ(rgb2ycbcr_lumaRed[i], .299f * v) << i;
        EXPECT_EQ(rgb2ycbcr_lumaGreen[i], .587f * v) << i;
        EXPECT_EQ(rgb2ycbcr_lumaBlue[i], .114f * v) << i;
    }
    EXPECT_FLOAT_EQ(rgb2ycbcr_D1, 1.f / 1.772f);
    EXPECT_FLOAT_EQ(rgb2ycbcr_D2, 1.f / 1.402f);
    EXPECT_EQ(rgb2ycbcr_Yzero, 0);
}

TEST_F(Rgb2YCbCrInternalsLuma, TablesFollowTheCoefficientsAndTheBlackLevel)
{
    rgb2ycbcr_ycbcrCoeffs[0] = .25f;
    rgb2ycbcr_ycbcrCoeffs[1] = .5f;
    rgb2ycbcr_ycbcrCoeffs[2] = .25f;
    rgb2ycbcr_refBlackWhite[0] = 16.f;
    rgb2ycbcr_refBlackWhite[1] = 235.f;
    rgb2ycbcr_setupLumaTables();
    EXPECT_EQ(rgb2ycbcr_lumaRed[255], 63.75f);
    EXPECT_EQ(rgb2ycbcr_lumaGreen[255], 127.5f);
    EXPECT_EQ(rgb2ycbcr_lumaBlue[4], 1.f);
    EXPECT_FLOAT_EQ(rgb2ycbcr_D1, 1.f / 1.5f);
    EXPECT_FLOAT_EQ(rgb2ycbcr_D2, 1.f / 1.5f);
    EXPECT_EQ(rgb2ycbcr_Yzero, 16);
}

TEST_F(Rgb2YCbCrInternalsLuma, CodesAtTheEndsOfTheRange)
{
    /* luminance, with and without headroom */
    EXPECT_EQ(rgb2ycbcr_V2Code(0, 0, 255, 255), 0U);
    EXPECT_EQ(rgb2ycbcr_V2Code(255, 0, 255, 255), 255U);
    EXPECT_EQ(rgb2ycbcr_V2Code(0, 16, 235, 255), 16U);
    EXPECT_EQ(rgb2ycbcr_V2Code(255, 16, 235, 255), 235U);
    /* chrominance, whose range is 127 about the black level */
    EXPECT_EQ(rgb2ycbcr_V2Code(0, 128, 255, 127), 128U);
    EXPECT_EQ(rgb2ycbcr_V2Code(127, 128, 255, 127), 255U);
    EXPECT_EQ(rgb2ycbcr_V2Code(-127, 128, 255, 127), 1U);
    /* above 255 it is limited, and halves are rounded up */
    EXPECT_EQ(rgb2ycbcr_V2Code(1000, 0, 255, 255), 255U);
    EXPECT_EQ(rgb2ycbcr_V2Code(0.5f, 0, 255, 255), 1U);
    EXPECT_EQ(rgb2ycbcr_V2Code(0.25f, 0, 255, 255), 0U);
}

/* A clump of four pixels: red, green, then blue and (200, 100, 50) below.  The
 * luminances are 76.2, 149.7, 29.1 and 124.2; Cb and Cr are the means. */
TEST_F(Rgb2YCbCrInternalsLuma, AClumpOfFourPixels)
{
    const std::vector<uint32_t> raster = {pixel(0, 0, 255), pixel(200, 100, 50),
                                          pixel(255, 0, 0), pixel(0, 255, 0)};
    EXPECT_EQ(clump(raster, 2, 2, 2, 2, 2),
              (Bytes{76, 150, 29, 124, 118, 142}));
}

/* A clump which has one pixel: the others are black, and Cb and Cr are those
 * of the pixel. */
TEST_F(Rgb2YCbCrInternalsLuma, AClumpPaddedWithBlack)
{
    const std::vector<uint32_t> raster = {pixel(255, 0, 0)};
    EXPECT_EQ(clump(raster, 1, 1, 1, 2, 2), (Bytes{76, 0, 0, 0, 85, 255}));
    rgb2ycbcr_refBlackWhite[0] = 16.f;
    rgb2ycbcr_refBlackWhite[1] = 235.f;
    rgb2ycbcr_refBlackWhite[2] = 128.f;
    rgb2ycbcr_refBlackWhite[3] = 240.f;
    rgb2ycbcr_refBlackWhite[4] = 128.f;
    rgb2ycbcr_refBlackWhite[5] = 240.f;
    EXPECT_EQ(clump(raster, 1, 1, 1, 2, 2), (Bytes{81, 16, 16, 16, 90, 240}));
}

/* A clump of two rows of one pixel under 4 by 2 subsampling: each row is
 * padded to four. */
TEST_F(Rgb2YCbCrInternalsLuma, AClumpNarrowerThanTheSubsampling)
{
    const std::vector<uint32_t> raster = {pixel(100, 100, 100),
                                          pixel(200, 200, 200)};
    EXPECT_EQ(clump(raster, 1, 2, 1, 4, 2),
              (Bytes{200, 0, 0, 0, 100, 0, 0, 0, 128, 128}));
}

#if defined(GTEST_HAS_DEATH_TEST) && defined(TIFFTEST_CAN_REFUSE_ALLOCATION)

using Rgb2YCbCrInternalsDeathTest = Rgb2YCbCrState;

TEST_F(Rgb2YCbCrInternalsDeathTest, ATableWhichCannotBeAllocatedExits)
{
    /* Are the definitions of tool_allocation_refusal.h those the tool
     * calls? */
    constexpr tmsize_t kTable = tmsize_t{256} * tmsize_t{sizeof(float)};
    toolalloc::count(kTable);
    rgb2ycbcr_setupLumaTables();
    const int tables = toolalloc::counted();
    toolalloc::allowAll();
    if (tables != 3)
    {
        GTEST_SKIP() << "_TIFFmalloc() cannot be interposed here";
    }
    resetState();
    for (const int refused : {1, 2, 3})
    {
        EXPECT_EXIT(
            {
                toolalloc::refuse(kTable, refused);
                std::fputs("calling\n", stderr);
                rgb2ycbcr_setupLumaTables();
                std::exit(3);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nNo space for luma table\n")
            << refused;
    }
}

#endif

} // namespace
