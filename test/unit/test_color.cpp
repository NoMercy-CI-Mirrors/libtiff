/*
 * Black-box tests for the colour conversion routines (tif_color.c):
 * TIFFYCbCrToRGBInit, TIFFYCbCrtoRGB, TIFFCIELabToRGBInit, TIFFCIELabToXYZ
 * and TIFFXYZToRGB.
 *
 * These tests characterise the current behaviour of the public API before
 * any internal refactoring.  Where the behaviour is surprising, the test
 * records it with a comment rather than asserting what might be preferable.
 * The expected RGB triples are the exact integers the current fixed-point
 * and table-driven implementation produces.
 *
 * The conversion machinery is standalone: no TIFF handle is involved, and
 * nothing is written to stderr.
 *
 * State ownership: neither initialisation routine allocates anything.
 *
 *  - TIFFYCbCrToRGB is the head of a block that also holds the lookup
 *    tables, which TIFFYCbCrToRGBInit points into.  The fixture allocates it
 *    with TIFFYCbCrToRGBAlloc() and releases it with TIFFYCbCrToRGBFree()
 *    (#870).  Other tests allocate it themselves, at the size documented in
 *    TIFFcolor.rst and above the struct in tiffio.h, with _TIFFmalloc and
 *    _TIFFfree, which stays supported.
 *  - TIFFCIELabToRGB is self-contained (its tables are arrays inside the
 *    struct), so a plain local object is initialised in place.
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"

namespace
{

/* The sRGB display description, copied from doc/functions/TIFFcolor.rst. */
const TIFFDisplay display_sRGB = {
    {/* XYZ -> luminance matrix */
     {3.2410F, -1.5374F, -0.4986F},
     {-0.9692F, 1.8760F, 0.0416F},
     {0.0556F, -0.2040F, 1.0570F}},
    100.0F,
    100.0F,
    100.0F, /* Light o/p for reference white */
    255,
    255,
    255, /* Pixel values for ref. white */
    1.0F,
    1.0F,
    1.0F, /* Residual light o/p for black pixel */
    2.4F,
    2.4F,
    2.4F, /* Gamma values for the three guns */
};

/* The CIE D65 reference white, with Y normalised to 100. */
constexpr float kD65X = 95.047F;
constexpr float kD65Y = 100.0F;
constexpr float kD65Z = 108.883F;

/*
 * The size of the TIFFYCbCrToRGB block documented in TIFFcolor.rst:
 * the struct, rounded up to a multiple of sizeof(long), followed by the
 * tables.  TIFFroundup_32 (used in the documented expression) is not part
 * of the public headers, so the rounding is written out here.
 */
constexpr size_t kYCbCrHeaderSize =
    (sizeof(TIFFYCbCrToRGB) + sizeof(long) - 1) / sizeof(long) * sizeof(long);
constexpr size_t kYCbCrBlockSize =
    kYCbCrHeaderSize + 4 * 256 * sizeof(TIFFRGBValue) + 2 * 256 * sizeof(int) +
    3 * 256 * sizeof(int32_t);

struct TIFFFreeDeleter
{
    void operator()(TIFFYCbCrToRGB *p) const { _TIFFfree(p); }
};
using YCbCrPtr = std::unique_ptr<TIFFYCbCrToRGB, TIFFFreeDeleter>;

/* Allocates an uninitialised YCbCr conversion block per the man page. */
YCbCrPtr allocYCbCr()
{
    return YCbCrPtr(static_cast<TIFFYCbCrToRGB *>(
        _TIFFmalloc(static_cast<tmsize_t>(kYCbCrBlockSize))));
}

struct YCbCrFreeDeleter
{
    void operator()(TIFFYCbCrToRGB *p) const { TIFFYCbCrToRGBFree(p); }
};
/* A block from TIFFYCbCrToRGBAlloc(), released with TIFFYCbCrToRGBFree(). */
using YCbCrAllocPtr = std::unique_ptr<TIFFYCbCrToRGB, YCbCrFreeDeleter>;

struct RGB
{
    uint32_t r;
    uint32_t g;
    uint32_t b;
};

RGB ycbcrToRGB(TIFFYCbCrToRGB *ycbcr, uint32_t Y, int32_t Cb, int32_t Cr)
{
    RGB out{0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu};
    TIFFYCbCrtoRGB(ycbcr, Y, Cb, Cr, &out.r, &out.g, &out.b);
    return out;
}

void expectRGB(const RGB &got, uint32_t r, uint32_t g, uint32_t b)
{
    EXPECT_EQ(got.r, r);
    EXPECT_EQ(got.g, g);
    EXPECT_EQ(got.b, b);
}

/*
 * TIFFYCbCrToRGB fixture initialised with the TIFF 6.0 defaults: the
 * CCIR 601-1 (BT.601) luma coefficients {0.299, 0.587, 0.114} and the
 * full-range ReferenceBlackWhite {0, 255, 128, 255, 128, 255}.
 */
class YCbCrDefault : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        ycbcr_.reset(TIFFYCbCrToRGBAlloc());
        ASSERT_NE(ycbcr_, nullptr);
        float luma[3] = {0.299F, 0.587F, 0.114F};
        float refBlackWhite[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
        ASSERT_EQ(TIFFYCbCrToRGBInit(ycbcr_.get(), luma, refBlackWhite), 0);
    }

    YCbCrAllocPtr ycbcr_;
};

TEST_F(YCbCrDefault, InitPointsTablesIntoCallerBlock)
{
    /* All six table pointers lie within the caller's block, after the
     * (rounded-up) struct header. */
    const uintptr_t base = reinterpret_cast<uintptr_t>(ycbcr_.get());
    const uintptr_t end = base + kYCbCrBlockSize;
    const void *tables[] = {ycbcr_->clamptab, ycbcr_->Cr_r_tab,
                            ycbcr_->Cb_b_tab, ycbcr_->Cr_g_tab,
                            ycbcr_->Cb_g_tab, ycbcr_->Y_tab};
    for (const void *t : tables)
    {
        const uintptr_t p = reinterpret_cast<uintptr_t>(t);
        EXPECT_GE(p, base + kYCbCrHeaderSize);
        EXPECT_LT(p, end);
    }
}

TEST_F(YCbCrDefault, WhiteAndBlack)
{
    expectRGB(ycbcrToRGB(ycbcr_.get(), 255, 128, 128), 255, 255, 255);
    expectRGB(ycbcrToRGB(ycbcr_.get(), 0, 128, 128), 0, 0, 0);
}

TEST_F(YCbCrDefault, NeutralChromaGivesGreyEqualToLuma)
{
    expectRGB(ycbcrToRGB(ycbcr_.get(), 128, 128, 128), 128, 128, 128);
    expectRGB(ycbcrToRGB(ycbcr_.get(), 64, 128, 128), 64, 64, 64);
}

TEST_F(YCbCrDefault, SaturatedColours)
{
    /* Approximately the BT.601 full-range encodings of pure red, green and
     * blue; the fixed-point tables give these exact values. */
    expectRGB(ycbcrToRGB(ycbcr_.get(), 81, 90, 240), 238, 14, 14);
    expectRGB(ycbcrToRGB(ycbcr_.get(), 145, 54, 34), 13, 238, 14);
    expectRGB(ycbcrToRGB(ycbcr_.get(), 41, 240, 110), 16, 15, 239);
}

TEST_F(YCbCrDefault, ExtremeChromaIsClampedPerChannel)
{
    /* Out-of-gamut (but in-range) codes: each channel is clamped to
     * [0, 255] independently. */
    expectRGB(ycbcrToRGB(ycbcr_.get(), 0, 0, 0), 0, 135, 0);
    expectRGB(ycbcrToRGB(ycbcr_.get(), 255, 255, 255), 255, 121, 255);
}

TEST(YCbCrStudioRange, ReferenceBlackWhiteScalesCodes)
{
    /* The CCIR 601 studio-range ReferenceBlackWhite {16, 235, 128, 240,
     * 128, 240}: Y = 16 maps to black and Y = 235 to white. */
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, 0.587F, 0.114F};
    float refBlackWhite[6] = {16.0F, 235.0F, 128.0F, 240.0F, 128.0F, 240.0F};
    ASSERT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, refBlackWhite), 0);

    expectRGB(ycbcrToRGB(ycbcr.get(), 16, 128, 128), 0, 0, 0);
    expectRGB(ycbcrToRGB(ycbcr.get(), 235, 128, 128), 255, 255, 255);
    expectRGB(ycbcrToRGB(ycbcr.get(), 126, 128, 128), 128, 128, 128);
    expectRGB(ycbcrToRGB(ycbcr.get(), 81, 90, 240), 253, 0, 0);
    expectRGB(ycbcrToRGB(ycbcr.get(), 145, 54, 34), 1, 254, 3);
    expectRGB(ycbcrToRGB(ycbcr.get(), 41, 240, 110), 1, 0, 254);
}

TEST(YCbCrOwnership, IndependentBlocksDoNotShareState)
{
    /* Two caller-owned blocks initialised differently keep their own
     * tables: re-initialising one does not affect the other. */
    YCbCrPtr full = allocYCbCr();
    YCbCrPtr studio = allocYCbCr();
    ASSERT_NE(full, nullptr);
    ASSERT_NE(studio, nullptr);
    float luma[3] = {0.299F, 0.587F, 0.114F};
    float fullRange[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    float studioRange[6] = {16.0F, 235.0F, 128.0F, 240.0F, 128.0F, 240.0F};
    ASSERT_EQ(TIFFYCbCrToRGBInit(full.get(), luma, fullRange), 0);
    ASSERT_EQ(TIFFYCbCrToRGBInit(studio.get(), luma, studioRange), 0);

    expectRGB(ycbcrToRGB(full.get(), 16, 128, 128), 16, 16, 16);
    expectRGB(ycbcrToRGB(studio.get(), 16, 128, 128), 0, 0, 0);
}

/* ===================================================================
 * TIFFYCbCrToRGBAlloc / TIFFYCbCrToRGBFree (#870)
 * =================================================================== */

constexpr float kBT601[3] = {0.299F, 0.587F, 0.114F};
constexpr float kBT709[3] = {0.2126F, 0.7152F, 0.0722F};
constexpr float kFullRange[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};

int initYCbCr(TIFFYCbCrToRGB *ycbcr, const float (&luma)[3])
{
    float l[3] = {luma[0], luma[1], luma[2]};
    float rbw[6];
    std::copy(std::begin(kFullRange), std::end(kFullRange), std::begin(rbw));
    return TIFFYCbCrToRGBInit(ycbcr, l, rbw);
}

/* Every conversion with one chroma code neutral (128). */
std::vector<RGB> sweep(TIFFYCbCrToRGB *ycbcr)
{
    std::vector<RGB> out;
    out.reserve(size_t{2} * 256 * 256);
    for (uint32_t y = 0; y < 256; y++)
    {
        for (int32_t c = 0; c < 256; c++)
        {
            out.push_back(ycbcrToRGB(ycbcr, y, c, 128));
            out.push_back(ycbcrToRGB(ycbcr, y, 128, c));
        }
    }
    return out;
}

bool sameRGB(const std::vector<RGB> &a, const std::vector<RGB> &b)
{
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(),
                      [](const RGB &x, const RGB &y)
                      { return x.r == y.r && x.g == y.g && x.b == y.b; });
}

/* The table pointers, as offsets from the start of the block. */
std::vector<ptrdiff_t> tableOffsets(const TIFFYCbCrToRGB *ycbcr)
{
    const auto *base = reinterpret_cast<const unsigned char *>(ycbcr);
    const void *tables[] = {ycbcr->clamptab, ycbcr->Cr_r_tab, ycbcr->Cb_b_tab,
                            ycbcr->Cr_g_tab, ycbcr->Cb_g_tab, ycbcr->Y_tab};
    std::vector<ptrdiff_t> out;
    for (const void *t : tables)
    {
        out.push_back(reinterpret_cast<const unsigned char *>(t) - base);
    }
    return out;
}

/* An allocated block holds all the tables Init places after the struct, up
 * to the end of the last one. */
TEST(YCbCrAlloc, AllocReturnsBlockThatInitAccepts)
{
    YCbCrAllocPtr ycbcr(TIFFYCbCrToRGBAlloc());
    ASSERT_NE(ycbcr, nullptr);
    ASSERT_EQ(initYCbCr(ycbcr.get(), kBT601), 0);
    for (const ptrdiff_t offset : tableOffsets(ycbcr.get()))
    {
        EXPECT_GE(offset, static_cast<ptrdiff_t>(kYCbCrHeaderSize));
        EXPECT_LT(offset, static_cast<ptrdiff_t>(kYCbCrBlockSize));
    }
    const auto *base = reinterpret_cast<const unsigned char *>(ycbcr.get());
    const auto *yEnd =
        reinterpret_cast<const unsigned char *>(ycbcr->Y_tab + 256);
    EXPECT_LE(yEnd - base, static_cast<ptrdiff_t>(kYCbCrBlockSize));
    expectRGB(ycbcrToRGB(ycbcr.get(), 255, 128, 128), 255, 255, 255);
}

/* The documented size of a caller allocation matches the allocated block:
 * the tables are at the same offsets, and the conversions are equal. */
TEST(YCbCrAlloc, MatchesLegacyBlock)
{
    YCbCrAllocPtr alloc(TIFFYCbCrToRGBAlloc());
    YCbCrPtr legacy = allocYCbCr();
    ASSERT_NE(alloc, nullptr);
    ASSERT_NE(legacy, nullptr);
    ASSERT_EQ(initYCbCr(alloc.get(), kBT601), 0);
    ASSERT_EQ(initYCbCr(legacy.get(), kBT601), 0);
    EXPECT_EQ(tableOffsets(alloc.get()), tableOffsets(legacy.get()));
    EXPECT_TRUE(sameRGB(sweep(alloc.get()), sweep(legacy.get())));
}

/* A block can be initialised again with other coefficients, as the RGBA
 * reader does: the tables stay in place and give the new conversion. */
TEST(YCbCrAlloc, ReInitReplacesTables)
{
    YCbCrAllocPtr reused(TIFFYCbCrToRGBAlloc());
    YCbCrAllocPtr fresh(TIFFYCbCrToRGBAlloc());
    ASSERT_NE(reused, nullptr);
    ASSERT_NE(fresh, nullptr);
    ASSERT_EQ(initYCbCr(reused.get(), kBT601), 0);
    const std::vector<ptrdiff_t> before = tableOffsets(reused.get());
    const std::vector<RGB> bt601 = sweep(reused.get());
    ASSERT_EQ(initYCbCr(reused.get(), kBT709), 0);
    ASSERT_EQ(initYCbCr(fresh.get(), kBT709), 0);
    EXPECT_EQ(tableOffsets(reused.get()), before);
    const std::vector<RGB> bt709 = sweep(reused.get());
    EXPECT_TRUE(sameRGB(bt709, sweep(fresh.get())));
    EXPECT_FALSE(sameRGB(bt709, bt601));
}

/* A refused Init returns before writing anything: the block still belongs
 * to the caller, and a block initialised before keeps its tables, byte for
 * byte, and converts as before.  A later valid Init succeeds. */
TEST(YCbCrAlloc, FailedInitLeavesBlockUnchanged)
{
    YCbCrAllocPtr ycbcr(TIFFYCbCrToRGBAlloc());
    ASSERT_NE(ycbcr, nullptr);
    ASSERT_EQ(initYCbCr(ycbcr.get(), kBT601), 0);
    const auto *base = reinterpret_cast<const unsigned char *>(ycbcr.get());
    const std::vector<unsigned char> before(base, base + kYCbCrBlockSize);
    const std::vector<RGB> conversions = sweep(ycbcr.get());

    const float nan = std::nanf("");
    struct Refused
    {
        const char *what;
        float luma[3];
        float refBlackWhite[6];
    };
    const Refused refused[] = {
        {"NaN luma", {nan, 0.587F, 0.114F}, {0, 255, 128, 255, 128, 255}},
        {"zero green luma",
         {0.299F, 0.0F, 0.114F},
         {0, 255, 128, 255, 128, 255}},
        {"NaN ReferenceBlackWhite",
         {0.299F, 0.587F, 0.114F},
         {nan, 255, 128, 255, 128, 255}},
        {"huge ReferenceBlackWhite",
         {0.299F, 0.587F, 0.114F},
         {0, 255, 128, 255, 1e30F, 255}},
    };
    for (const Refused &r : refused)
    {
        float luma[3];
        float rbw[6];
        std::copy(std::begin(r.luma), std::end(r.luma), std::begin(luma));
        std::copy(std::begin(r.refBlackWhite), std::end(r.refBlackWhite),
                  std::begin(rbw));
        EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1) << r.what;
        EXPECT_EQ(std::vector<unsigned char>(base, base + kYCbCrBlockSize),
                  before)
            << r.what;
    }
    EXPECT_TRUE(sameRGB(sweep(ycbcr.get()), conversions));
    ASSERT_EQ(initYCbCr(ycbcr.get(), kBT709), 0);
    expectRGB(ycbcrToRGB(ycbcr.get(), 0, 128, 128), 0, 0, 0);
}

TEST(YCbCrAlloc, FreeNullIsNoOp) { TIFFYCbCrToRGBFree(nullptr); }

/*
 * TIFFCIELabToRGB fixture: the documented sRGB display and the D65 white.
 * The struct holds its tables inline, so it is a plain member initialised
 * in place; no allocation or release by the library is involved.
 */
class CIELabSRGB : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        float refWhite[3] = {kD65X, kD65Y, kD65Z};
        ASSERT_EQ(TIFFCIELabToRGBInit(&cielab_, &display_sRGB, refWhite), 0);
    }

    struct XYZ
    {
        float X;
        float Y;
        float Z;
    };

    XYZ labToXYZ(uint32_t L, int32_t a, int32_t b)
    {
        XYZ out{-1.0F, -1.0F, -1.0F};
        TIFFCIELabToXYZ(&cielab_, L, a, b, &out.X, &out.Y, &out.Z);
        return out;
    }

    RGB xyzToRGB(float X, float Y, float Z)
    {
        RGB out{0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu};
        TIFFXYZToRGB(&cielab_, X, Y, Z, &out.r, &out.g, &out.b);
        return out;
    }

    TIFFCIELabToRGB cielab_;
};

TEST_F(CIELabSRGB, InitCopiesDisplayAndWhitePoint)
{
    EXPECT_EQ(cielab_.range, CIELABTORGB_TABLE_RANGE);
    EXPECT_EQ(cielab_.X0, kD65X);
    EXPECT_EQ(cielab_.Y0, kD65Y);
    EXPECT_EQ(cielab_.Z0, kD65Z);
    EXPECT_EQ(cielab_.display.d_Vrwr, 255u);
    EXPECT_EQ(cielab_.display.d_gammaB, 2.4F);
    EXPECT_EQ(cielab_.display.d_mat[0][0], 3.2410F);
    /* Each step is that gun's (d_YC - d_Y0) / range = 99 / 1500.  The sRGB
     * display has equal ranges for all three guns, so the steps are equal;
     * CIELabCustomDisplay.PerChannelStepsUseOwnLuminanceRange covers
     * unequal ranges (#972). */
    EXPECT_NEAR(cielab_.rstep, 0.066F, 1e-6F);
    EXPECT_NEAR(cielab_.gstep, 0.066F, 1e-6F);
    EXPECT_NEAR(cielab_.bstep, 0.066F, 1e-6F);
}

TEST_F(CIELabSRGB, LabWhiteGivesReferenceWhiteXYZ)
{
    /* TIFFCIELabToXYZ takes the 8-bit CIELab encoding: L is 0..255 for
     * L* = 0..100 and a, b are the signed a* and b* values.  L = 255,
     * a = b = 0 is L* = 100 on the neutral axis. */
    XYZ w = labToXYZ(255, 0, 0);
    EXPECT_NEAR(w.X, kD65X, 1e-3F);
    EXPECT_NEAR(w.Y, kD65Y, 1e-3F);
    EXPECT_NEAR(w.Z, kD65Z, 1e-3F);
}

TEST_F(CIELabSRGB, LabBlackGivesNearZeroXYZ)
{
    XYZ k = labToXYZ(0, 0, 0);
    EXPECT_EQ(k.Y, 0.0F);
    /* Surprise: X and Z are not exactly zero but about 1.3e-5 and 1.4e-5,
     * because the linear segment of the inverse f() subtracts the
     * truncated constant 0.13793 rather than exactly 16/116. */
    EXPECT_NEAR(k.X, 0.0F, 1e-4F);
    EXPECT_NEAR(k.Z, 0.0F, 1e-4F);
    EXPECT_GT(k.X, 0.0F);
    EXPECT_GT(k.Z, 0.0F);
}

TEST_F(CIELabSRGB, LabMidGrey)
{
    /* L = 128 is L* = 50.2 (128 * 100 / 255). */
    XYZ g = labToXYZ(128, 0, 0);
    EXPECT_NEAR(g.X, 17.6629F, 1e-3F);
    EXPECT_NEAR(g.Y, 18.5833F, 1e-3F);
    EXPECT_NEAR(g.Z, 20.2341F, 1e-3F);
    expectRGB(xyzToRGB(g.X, g.Y, g.Z), 124, 124, 124);
}

TEST_F(CIELabSRGB, XYZWhiteAndBlackToDisplayRGB)
{
    expectRGB(xyzToRGB(kD65X, kD65Y, kD65Z), 255, 255, 255);
    /* Luminance below the display's residual black level is clipped to it,
     * which maps to code 0. */
    expectRGB(xyzToRGB(0.0F, 0.0F, 0.0F), 0, 0, 0);
}

TEST_F(CIELabSRGB, LabToRGBRoundTrip)
{
    XYZ w = labToXYZ(255, 0, 0);
    expectRGB(xyzToRGB(w.X, w.Y, w.Z), 255, 255, 255);
    XYZ k = labToXYZ(0, 0, 0);
    expectRGB(xyzToRGB(k.X, k.Y, k.Z), 0, 0, 0);
}

TEST_F(CIELabSRGB, SaturatedXYZAndChroma)
{
    /* The sRGB red primary at full luminance. */
    expectRGB(xyzToRGB(41.24F, 21.26F, 1.93F), 255, 0, 0);
    /* Strong +a* (magenta-red) and -a* (green-cyan) at L* = 100: out of
     * gamut, so the channels clip at 0 and 255. */
    XYZ pa = labToXYZ(255, 127, 0);
    EXPECT_NEAR(pa.X, 187.4265F, 1e-2F);
    expectRGB(xyzToRGB(pa.X, pa.Y, pa.Z), 255, 96, 255);
    XYZ na = labToXYZ(255, -128, 0);
    EXPECT_NEAR(na.X, 39.1433F, 1e-3F);
    expectRGB(xyzToRGB(na.X, na.Y, na.Z), 0, 255, 252);
}

/*
 * A display whose three guns have different luminance ranges (#972).  Each
 * table step must come from its own gun's d_YC/d_Y0 values; previously all
 * three were computed from red, so green and blue were mis-indexed.
 */
TEST(CIELabCustomDisplay, PerChannelStepsUseOwnLuminanceRange)
{
    TIFFDisplay display = display_sRGB;
    display.d_YCR = 100.0F;
    display.d_YCG = 50.0F;
    display.d_YCB = 25.0F;
    display.d_Y0R = 0.0F;
    display.d_Y0G = 10.0F;
    display.d_Y0B = 20.0F;
    display.d_gammaR = 1.0F;
    display.d_gammaG = 1.0F;
    display.d_gammaB = 1.0F;
    float refWhite[3] = {kD65X, kD65Y, kD65Z};
    TIFFCIELabToRGB cielab;
    ASSERT_EQ(TIFFCIELabToRGBInit(&cielab, &display, refWhite), 0);

    const float range = static_cast<float>(CIELABTORGB_TABLE_RANGE);
    EXPECT_NEAR(cielab.rstep, 100.0F / range, 1e-6F);
    EXPECT_NEAR(cielab.gstep, 40.0F / range, 1e-6F);
    EXPECT_NEAR(cielab.bstep, 5.0F / range, 1e-6F);

    /* With unit gamma each output is 255 * (Y - Y0) / (YC - Y0) for that
     * gun's luminance Y = d_mat[gun] . XYZ.  For XYZ (20, 21, 23):
     *   Yr = 21.0668 -> 255 * 21.0668 / 100 = 53.7 -> 54;
     *   Yg = 20.9688 -> 255 * 10.9688 / 40 = 69.9 -> 70;
     *   Yb = 21.1390 -> 255 *  1.1390 /  5 = 58.1 -> 58.
     * With the red step used for green and blue this gave (54, 28, 3). */
    uint32_t r = 0xDEADBEEFu, g = 0xDEADBEEFu, b = 0xDEADBEEFu;
    TIFFXYZToRGB(&cielab, 20.0F, 21.0F, 23.0F, &r, &g, &b);
    EXPECT_EQ(r, 54u);
    EXPECT_EQ(g, 70u);
    EXPECT_EQ(b, 58u);

    /* Luminance below each gun's own d_Y0 clamps to zero output. */
    TIFFXYZToRGB(&cielab, 0.0F, 0.0F, 0.0F, &r, &g, &b);
    EXPECT_EQ(r, 0u);
    EXPECT_EQ(g, 0u);
    EXPECT_EQ(b, 0u);
}

/* Regression tests for #1071: non-finite and finite out-of-range inputs
 * must be rejected with -1 instead of triggering float-cast-overflow UB. */

TEST(YCbCrInitValidation, RejectsNanLuma)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {NAN, 0.587F, 0.114F};
    float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1);
}

TEST(YCbCrInitValidation, RejectsInfLuma)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, INFINITY, 0.114F};
    float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1);
}

TEST(YCbCrInitValidation, RejectsZeroGreenLuma)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, 0.0F, 0.114F};
    float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1);
}

TEST(YCbCrInitValidation, RejectsNanRefBlackWhite)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, 0.587F, 0.114F};
    float rbw[6] = {NAN, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1);
}

TEST(YCbCrInitValidation, RejectsHugeRefBlackWhite)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, 0.587F, 0.114F};
    float rbw[6] = {1e30F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1);
}

TEST(YCbCrInitValidation, RejectsHugeNegativeRefBlackWhite)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, 0.587F, 0.114F};
    float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, -1e30F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1);
}

TEST(YCbCrInitValidation, AcceptsNormalValues)
{
    YCbCrPtr ycbcr = allocYCbCr();
    ASSERT_NE(ycbcr, nullptr);
    float luma[3] = {0.299F, 0.587F, 0.114F};
    float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), 0);
}

/*
 * The documented range of each refBlackWhite value: greater than
 * -2147483520 and less than 2^31, as floats.  The values next to the bounds
 * are accepted, at every position, and the conversion to int32_t and the
 * subtraction from a code value do not overflow (checked when built with
 * -fsanitize=float-cast-overflow,signed-integer-overflow); the bounds
 * themselves are refused.
 */
TEST(YCbCrInitValidation, RefBlackWhiteRangeEnds)
{
    const float accepted[] = {-2147483392.0F, 2147483520.0F};
    const float refused[] = {-2147483520.0F, 2147483648.0F};
    float luma[3] = {0.299F, 0.587F, 0.114F};
    for (int i = 0; i < 6; i++)
    {
        for (const float v : accepted)
        {
            YCbCrPtr ycbcr = allocYCbCr();
            ASSERT_NE(ycbcr, nullptr);
            float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
            rbw[i] = v;
            EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), 0)
                << "refBlackWhite[" << i << "] = " << v;
        }
        for (const float v : refused)
        {
            YCbCrPtr ycbcr = allocYCbCr();
            ASSERT_NE(ycbcr, nullptr);
            float rbw[6] = {0.0F, 255.0F, 128.0F, 255.0F, 128.0F, 255.0F};
            rbw[i] = v;
            EXPECT_EQ(TIFFYCbCrToRGBInit(ycbcr.get(), luma, rbw), -1)
                << "refBlackWhite[" << i << "] = " << v;
        }
    }
}

TEST(CIELabInitValidation, RejectsNanRefWhite)
{
    TIFFCIELabToRGB cielab;
    float rw[3] = {kD65X, NAN, kD65Z};
    EXPECT_EQ(TIFFCIELabToRGBInit(&cielab, &display_sRGB, rw), -1);
}

TEST(CIELabInitValidation, RejectsInfRefWhite)
{
    TIFFCIELabToRGB cielab;
    float rw[3] = {INFINITY, kD65Y, kD65Z};
    EXPECT_EQ(TIFFCIELabToRGBInit(&cielab, &display_sRGB, rw), -1);
}

TEST(CIELabInitValidation, RejectsZeroY)
{
    TIFFCIELabToRGB cielab;
    float rw[3] = {kD65X, 0.0F, kD65Z};
    EXPECT_EQ(TIFFCIELabToRGBInit(&cielab, &display_sRGB, rw), -1);
}

TEST(CIELabInitValidation, RejectsNegativeY)
{
    TIFFCIELabToRGB cielab;
    float rw[3] = {kD65X, -50.0F, kD65Z};
    EXPECT_EQ(TIFFCIELabToRGBInit(&cielab, &display_sRGB, rw), -1);
}

TEST(CIELabInitValidation, AcceptsNormalValues)
{
    TIFFCIELabToRGB cielab;
    float rw[3] = {kD65X, kD65Y, kD65Z};
    EXPECT_EQ(TIFFCIELabToRGBInit(&cielab, &display_sRGB, rw), 0);
}

} // namespace
