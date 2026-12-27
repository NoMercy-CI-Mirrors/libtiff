/*
 * In-process tests of raster.c of rgb2ycbcr: the rounding and the strip size,
 * the conversion of rows into clumps, and the writing of a raster in strips,
 * with their failures.  The expected data are worked out in
 * rgb2ycbcr_inputs.h, as for the command-line tests.
 */

#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "rgb2ycbcr_internals.h"

using namespace rgb2ycbcrinternals;

namespace
{

class Rgb2YCbCrInternalsRaster : public Rgb2YCbCrState
{
  protected:
    void SetUp() override
    {
        Rgb2YCbCrState::SetUp();
        rgb2ycbcr_setupLumaTables();
    }

    static void subsample(uint32_t hs, uint32_t vs)
    {
        rgb2ycbcr_horizSubSampling = static_cast<uint16_t>(hs);
        rgb2ycbcr_vertSubSampling = static_cast<uint16_t>(vs);
    }

    /* The tags which tiffcvt() sets for an image of @p width by @p height,
     * uncompressed, with @p rows rows to a strip. */
    static void describe(TIFF *tif, uint32_t width, uint32_t height,
                         uint32_t rows)
    {
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, height);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, rgb2ycbcr_horizSubSampling,
                     rgb2ycbcr_vertSubSampling);
        rgb2ycbcr_rowsperstrip = rows;
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rows);
    }

    /* The bytes of every strip of @p tif, one strip after another. */
    static Bytes strips(TIFF *tif)
    {
        const uint32_t count = TIFFNumberOfStrips(tif);
        Bytes all;
        for (uint32_t strip = 0; strip < count; strip++)
        {
            Bytes raw(static_cast<size_t>(TIFFRawStripSize(tif, strip)));
            if (TIFFReadRawStrip(tif, strip, raw.data(),
                                 static_cast<tmsize_t>(raw.size())) < 0)
            {
                return {};
            }
            all = joined(all, raw);
        }
        return all;
    }

    static Bytes joined(const Bytes &a, const Bytes &b)
    {
        Bytes all(a.size() + b.size());
        std::copy(a.begin(), a.end(), all.begin());
        std::copy(b.begin(), b.end(),
                  all.begin() + static_cast<std::ptrdiff_t>(a.size()));
        return all;
    }
};

/* -------------------------------------------------------------------- */
/* checkedRoundup32 and computeYCbCrStripSize                            */

TEST_F(Rgb2YCbCrInternalsRaster, RoundingUpToAMultiple)
{
    MemoryOutput out;
    const struct
    {
        uint32_t value;
        uint16_t multiple;
        uint32_t result;
    } cases[] = {{0, 4, 0},
                 {1, 4, 4},
                 {4, 4, 4},
                 {5, 2, 6},
                 {6, 2, 6},
                 {UINT32_MAX, 1, UINT32_MAX},
                 {0xFFFFFFFCU, 4, 0xFFFFFFFCU}};
    for (const auto &c : cases)
    {
        uint32_t result = 7;
        EXPECT_EQ(rgb2ycbcr_checkedRoundup32(out.get(), &result, c.value,
                                             c.multiple, "where"),
                  1)
            << c.value << " " << c.multiple;
        EXPECT_EQ(result, c.result) << c.value << " " << c.multiple;
    }
}

TEST_F(Rgb2YCbCrInternalsRaster, RoundingWhichCannotBeDone)
{
    MemoryOutput out;
    uint32_t result = 7;
    EXPECT_EQ(
        rgb2ycbcr_checkedRoundup32(out.get(), &result, 5, 0, "no multiple"), 0);
    EXPECT_FALSE(out.library().errorsContain("no multiple"));
    EXPECT_EQ(rgb2ycbcr_checkedRoundup32(out.get(), &result, 0xFFFFFFFDU, 4,
                                         "past 32 bits"),
              0);
    EXPECT_TRUE(out.library().errorsContain("past 32 bits"));
    EXPECT_EQ(rgb2ycbcr_checkedRoundup32(out.get(), &result, UINT32_MAX, 2,
                                         "past 32 bits too"),
              0);
    EXPECT_EQ(result, 7U);
}

TEST_F(Rgb2YCbCrInternalsRaster, StripSizes)
{
    MemoryOutput out;
    const struct
    {
        uint32_t hs;
        uint32_t vs;
        uint32_t rows;
        uint32_t width;
        tmsize_t size;
    } cases[] = {{2, 2, 2, 4, 12}, {2, 2, 4, 4, 24}, {4, 4, 4, 8, 36},
                 {4, 2, 2, 4, 10}, {1, 1, 3, 5, 45}, {2, 2, 0, 4, 0},
                 {2, 2, 4, 0, 0},  {0, 2, 2, 4, 0},  {2, 0, 2, 4, 0}};
    for (const auto &c : cases)
    {
        subsample(c.hs, c.vs);
        EXPECT_EQ(
            rgb2ycbcr_computeYCbCrStripSize(out.get(), c.rows, c.width, "size"),
            c.size)
            << c.hs << "x" << c.vs << " " << c.rows << "x" << c.width;
    }
}

TEST_F(Rgb2YCbCrInternalsRaster, StripSizesAtAndPastTheLargest)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes are those of a 64-bit tmsize_t";
    }
    MemoryOutput out;
    /* 2 by 2: one and a half bytes for each luminance sample. */
    EXPECT_EQ(rgb2ycbcr_computeYCbCrStripSize(out.get(), 0x80000000U,
                                              0x80000000U, "fits"),
              static_cast<tmsize_t>(uint64_t{3} << 61));
    EXPECT_EQ(rgb2ycbcr_computeYCbCrStripSize(out.get(), 0x80000000U,
                                              0xC0000000U, "over"),
              0);
    EXPECT_TRUE(out.library().errorsContain("over"));
    EXPECT_EQ(rgb2ycbcr_computeYCbCrStripSize(out.get(), 0xFFFFFFFCU,
                                              0xFFFFFFFCU, "far over"),
              0);
}

/* -------------------------------------------------------------------- */
/* cvtStrip                                                              */

TEST_F(Rgb2YCbCrInternalsRaster, RowsBecomeClumps)
{
    const struct
    {
        uint32_t width;
        uint32_t height;
    } sizes[] = {{1, 1}, {4, 4}, {5, 3}, {2, 9}, {3, 8}, {5, 12}};
    for (const uint32_t hs : {1U, 2U, 4U})
    {
        for (const uint32_t vs : {1U, 2U, 4U})
        {
            for (const auto &size : sizes)
            {
                SCOPED_TRACE(testing::Message()
                             << size.width << "x" << size.height << " by " << hs
                             << "x" << vs);
                subsample(hs, vs);
                const Bytes rgb = pattern(size.width, size.height);
                std::vector<uint32_t> raster =
                    rasterOf(rgb, size.width, size.height);
                const Bytes expected =
                    convert(rgb, size.width, size.height, {hs, vs});
                Bytes op(expected.size());
                MemoryOutput out;
                ASSERT_EQ(
                    rgb2ycbcr_cvtStrip(out.get(), op.data(),
                                       raster.data() + size_t{size.width} *
                                                           (size.height - 1),
                                       size.height, size.width),
                    1);
                EXPECT_EQ(op, expected);
            }
        }
    }
}

/* -------------------------------------------------------------------- */
/* cvtRaster                                                             */

TEST_F(Rgb2YCbCrInternalsRaster, TheRasterIsWrittenInStrips)
{
    for (const uint32_t rows : {1U, 2U, 4U, 0xFFFFFFFFU})
    {
        SCOPED_TRACE(rows);
        const Bytes rgb = pattern(5, 5);
        std::vector<uint32_t> raster = rasterOf(rgb, 5, 5);
        MemoryOutput out;
        describe(out.get(), 5, 5, rows);
        ASSERT_EQ(rgb2ycbcr_cvtRaster(out.get(), raster.data(), 5, 5), 1);
        ASSERT_TRUE(out.finish());
        EXPECT_EQ(strips(out.get()), convert(rgb, 5, 5, {2, 2, rows}));
    }
}

TEST_F(Rgb2YCbCrInternalsRaster, AStripWhichCannotBeWritten)
{
    const Bytes rgb = pattern(4, 6);
    for (const uint64_t written : {0U, 1U})
    {
        SCOPED_TRACE(written);
        std::vector<uint32_t> raster = rasterOf(rgb, 4, 6);
        MemoryOutput out;
        describe(out.get(), 4, 6, 2);
        out.memory().failWritesAfter(written);
        EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), raster.data(), 4, 6), 0);
        EXPECT_FALSE(out.library().errors().empty());
        out.memory().resetFaults();
    }
}

/* No rows to a strip, or no rows at all. */
TEST_F(Rgb2YCbCrInternalsRaster, NothingToDoAStripAtATime)
{
    MemoryOutput out;
    describe(out.get(), 4, 4, 2);
    rgb2ycbcr_rowsperstrip = 0;
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, 4, 4), 0);
    rgb2ycbcr_rowsperstrip = 2;
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, 4, 0), 0);
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, 0, 4), 0);
    EXPECT_TRUE(out.library().errors().empty());
}

TEST_F(Rgb2YCbCrInternalsRaster, DimensionsWhichCannotBeRoundedUp)
{
    MemoryOutput out;
    describe(out.get(), 4, 4, 2);
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, UINT32_MAX, 4), 0);
    EXPECT_TRUE(out.library().errorsContain("rounded raster width"));
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, 4, UINT32_MAX), 0);
    EXPECT_TRUE(out.library().errorsContain("rounded raster height"));
}

TEST_F(Rgb2YCbCrInternalsRaster, AStripTooLargeToDescribe)
{
    MemoryOutput out;
    describe(out.get(), 4, 4, 2);
    rgb2ycbcr_rowsperstrip = static_cast<uint32_t>(-1);
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, 0xFFFFFFFCU, 0xFFFFFFFCU),
              0);
    EXPECT_TRUE(out.library().errorsContain("YCbCr strip size"));
}

/* The buffer of a strip of 1024 by 1024 is 1.5 MiB, more than the handle
 * allows. */
TEST_F(Rgb2YCbCrInternalsRaster, AStripBufferWhichCannotBeAllocated)
{
    LimitedTiff out("w", 1 << 20);
    describe(out.get(), 1024, 1024, 1024);
    EXPECT_EQ(rgb2ycbcr_cvtRaster(out.get(), nullptr, 1024, 1024), 0);
    EXPECT_TRUE(out.library().errorsContain("YCbCr strip buffer"));
}

} // namespace
