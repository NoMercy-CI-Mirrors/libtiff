/*
 * In-process tests of tags.c of tiffcp: tiffcp_cpTag() for each type and
 * count form, and tiffcp_cpYCbCrTags().  See test_tool_tiffcp_internals.cpp.
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::contains;
using tcptest::MemoryTiff;
using tcptest::TiffcpState;

namespace
{

/* Private tags for the forms which no tag of the library has. */
constexpr uint32_t kDoubles = 65001;

/* Two handles being written, so that fields can be set on either. */
class TiffcpInternalsTag : public TiffcpState
{
  protected:
    void SetUp() override
    {
        TiffcpState::SetUp();
        in_ = inFile_.open("w");
        out_ = outFile_.open("w");
        ASSERT_NE(in_, nullptr);
        ASSERT_NE(out_, nullptr);
        static char name[] = "Doubles";
        static const TIFFFieldInfo info[] = {
            {kDoubles, 3, 3, TIFF_DOUBLE, FIELD_CUSTOM, 1, 0, name}};
        ASSERT_EQ(TIFFMergeFieldInfo(in_, info, 1), 0);
        ASSERT_EQ(TIFFMergeFieldInfo(out_, info, 1), 0);
    }

    void TearDown() override
    {
        TIFFClose(in_);
        TIFFClose(out_);
        TiffcpState::TearDown();
    }

    void copy(uint32_t tag, uint16_t count, TIFFDataType type)
    {
        tiffcp_cpTag(in_, out_, static_cast<uint16_t>(tag), count, type);
    }

    MemoryTiff inFile_;
    MemoryTiff outFile_;
    TIFF *in_ = nullptr;
    TIFF *out_ = nullptr;
};

constexpr uint16_t kArray = static_cast<uint16_t>(-1);

TEST_F(TiffcpInternalsTag, AShort)
{
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_THRESHHOLDING, 2), 1);
    copy(TIFFTAG_THRESHHOLDING, 1, TIFF_SHORT);
    uint16_t value = 0;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_THRESHHOLDING, &value), 1);
    EXPECT_EQ(value, 2);
}

TEST_F(TiffcpInternalsTag, APairOfShorts)
{
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_PAGENUMBER, 3, 9), 1);
    copy(TIFFTAG_PAGENUMBER, 2, TIFF_SHORT);
    uint16_t a = 0;
    uint16_t b = 0;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_PAGENUMBER, &a, &b), 1);
    EXPECT_EQ(a, 3);
    EXPECT_EQ(b, 9);
}

TEST_F(TiffcpInternalsTag, AColorMapOfThreeArrays)
{
    const uint16_t red[2] = {1, 2};
    const uint16_t green[2] = {3, 4};
    const uint16_t blue[2] = {5, 6};
    for (TIFF *tif : {in_, out_})
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1), 1);
    }
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_COLORMAP, red, green, blue), 1);
    copy(TIFFTAG_COLORMAP, 4, TIFF_SHORT);
    uint16_t *r = nullptr;
    uint16_t *g = nullptr;
    uint16_t *b = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_COLORMAP, &r, &g, &b), 1);
    EXPECT_EQ(r[1], 2);
    EXPECT_EQ(g[1], 4);
    EXPECT_EQ(b[1], 6);
}

TEST_F(TiffcpInternalsTag, ACountAndAnArray)
{
    for (TIFF *tif : {in_, out_})
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    }
    const uint16_t types[2] = {EXTRASAMPLE_ASSOCALPHA, EXTRASAMPLE_UNSPECIFIED};
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_EXTRASAMPLES, 2, types), 1);
    copy(TIFFTAG_EXTRASAMPLES, kArray, TIFF_SHORT);
    uint16_t count = 0;
    uint16_t *got = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_EXTRASAMPLES, &count, &got), 1);
    ASSERT_EQ(count, 2);
    EXPECT_EQ(got[0], EXTRASAMPLE_ASSOCALPHA);
    EXPECT_EQ(got[1], EXTRASAMPLE_UNSPECIFIED);
}

TEST_F(TiffcpInternalsTag, ALongAndAString)
{
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_SUBFILETYPE, 0x00010002u), 1);
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_ARTIST, "someone"), 1);
    copy(TIFFTAG_SUBFILETYPE, 1, TIFF_LONG);
    copy(TIFFTAG_ARTIST, 1, TIFF_ASCII);
    uint32_t number = 0;
    char *text = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_SUBFILETYPE, &number), 1);
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_ARTIST, &text), 1);
    EXPECT_EQ(number, 0x00010002u);
    EXPECT_STREQ(text, "someone");
}

TEST_F(TiffcpInternalsTag, ARationalAndRationals)
{
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_XRESOLUTION, 72.5), 1);
    const float white[2] = {0.25F, 0.5F};
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_WHITEPOINT, white), 1);
    copy(TIFFTAG_XRESOLUTION, 1, TIFF_RATIONAL);
    copy(TIFFTAG_WHITEPOINT, kArray, TIFF_RATIONAL);
    float x = 0;
    float *got = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_XRESOLUTION, &x), 1);
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_WHITEPOINT, &got), 1);
    EXPECT_EQ(x, 72.5F);
    EXPECT_EQ(got[0], 0.25F);
    EXPECT_EQ(got[1], 0.5F);
}

TEST_F(TiffcpInternalsTag, ADoubleAndDoubles)
{
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_STONITS, 1.5), 1);
    const double values[3] = {0.5, -2.0, 1e100};
    ASSERT_EQ(TIFFSetField(in_, kDoubles, values), 1);
    copy(TIFFTAG_STONITS, 1, TIFF_DOUBLE);
    copy(kDoubles, kArray, TIFF_DOUBLE);
    double one = 0;
    double *got = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_STONITS, &one), 1);
    ASSERT_EQ(TIFFGetField(out_, kDoubles, &got), 1);
    EXPECT_EQ(one, 1.5);
    EXPECT_EQ(got[0], 0.5);
    EXPECT_EQ(got[1], -2.0);
    EXPECT_EQ(got[2], 1e100);
}

/* A tag which the input lacks is not set, whatever its form. */
TEST_F(TiffcpInternalsTag, MissingTags)
{
    const struct
    {
        uint32_t tag;
        uint16_t count;
        TIFFDataType type;
    } cases[] = {
        {TIFFTAG_THRESHHOLDING, 1, TIFF_SHORT},
        {TIFFTAG_PAGENUMBER, 2, TIFF_SHORT},
        {TIFFTAG_COLORMAP, 4, TIFF_SHORT},
        {TIFFTAG_EXTRASAMPLES, kArray, TIFF_SHORT},
        {TIFFTAG_SUBFILETYPE, 1, TIFF_LONG},
        {TIFFTAG_XRESOLUTION, 1, TIFF_RATIONAL},
        {TIFFTAG_WHITEPOINT, kArray, TIFF_RATIONAL},
        {TIFFTAG_ARTIST, 1, TIFF_ASCII},
        {TIFFTAG_STONITS, 1, TIFF_DOUBLE},
        {kDoubles, kArray, TIFF_DOUBLE},
    };
    for (const auto &c : cases)
    {
        copy(c.tag, c.count, c.type);
    }
    /* A count with no form is ignored. */
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_PAGENUMBER, 1, 2), 1);
    copy(TIFFTAG_PAGENUMBER, 3, TIFF_SHORT);
    copy(TIFFTAG_PAGENUMBER, 3, TIFF_RATIONAL);
    copy(TIFFTAG_PAGENUMBER, 3, TIFF_DOUBLE);
    uint16_t a = 0;
    uint16_t b = 0;
    EXPECT_EQ(TIFFGetField(out_, TIFFTAG_PAGENUMBER, &a, &b), 0);
    for (const auto &c : cases)
    {
        uint64_t storage[4] = {0, 0, 0, 0};
        EXPECT_EQ(TIFFGetField(out_, c.tag, &storage[0], &storage[1],
                               &storage[2], &storage[3]),
                  0)
            << c.tag;
    }
    EXPECT_TRUE(errors().empty());
}

TEST_F(TiffcpInternalsTag, OtherTypesAreRefused)
{
    for (const TIFFDataType type :
         {TIFF_NOTYPE, TIFF_BYTE, TIFF_SBYTE, TIFF_UNDEFINED, TIFF_SSHORT,
          TIFF_SLONG, TIFF_SRATIONAL, TIFF_FLOAT, TIFF_IFD, TIFF_LONG8,
          TIFF_SLONG8, TIFF_IFD8})
    {
        errors().clear();
        copy(TIFFTAG_ARTIST, 1, type);
        ASSERT_EQ(errors().size(), 1u) << type;
        EXPECT_TRUE(
            contains(errors()[0], "Data type " + std::to_string(type) +
                                      " is not supported, tag 315 skipped."))
            << errors()[0];
    }
}

TEST_F(TiffcpInternalsTag, YCbCrTagsAreCopied)
{
    for (TIFF *tif : {in_, out_})
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    }
    const float coefficients[3] = {0.25F, 0.5F, 0.25F};
    const float reference[6] = {0, 255, 128, 255, 128, 255};
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_YCBCRCOEFFICIENTS, coefficients), 1);
    ASSERT_EQ(
        TIFFSetField(in_, TIFFTAG_YCBCRPOSITIONING, YCBCRPOSITION_COSITED), 1);
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_REFERENCEBLACKWHITE, reference), 1);
    tiffcp_cpYCbCrTags(in_, out_);
    uint16_t horizontal = 0;
    uint16_t vertical = 0;
    ASSERT_EQ(
        TIFFGetField(out_, TIFFTAG_YCBCRSUBSAMPLING, &horizontal, &vertical),
        1);
    EXPECT_EQ(horizontal, 1);
    EXPECT_EQ(vertical, 1);
    float *got = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_YCBCRCOEFFICIENTS, &got), 1);
    EXPECT_EQ(got[1], 0.5F);
    uint16_t positioning = 0;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_YCBCRPOSITIONING, &positioning), 1);
    EXPECT_EQ(positioning, YCBCRPOSITION_COSITED);
    float *black = nullptr;
    ASSERT_EQ(TIFFGetField(out_, TIFFTAG_REFERENCEBLACKWHITE, &black), 1);
    EXPECT_EQ(black[2], 128.0F);
}

/* Without the optional tags only the subsampling is set. */
TEST_F(TiffcpInternalsTag, YCbCrSubsamplingIsAlwaysSet)
{
    tiffcp_cpYCbCrTags(in_, out_);
    uint16_t horizontal = 0;
    uint16_t vertical = 0;
    ASSERT_EQ(
        TIFFGetField(out_, TIFFTAG_YCBCRSUBSAMPLING, &horizontal, &vertical),
        1);
    EXPECT_EQ(horizontal, 1);
    EXPECT_EQ(vertical, 1);
    float *got = nullptr;
    EXPECT_EQ(TIFFGetField(out_, TIFFTAG_YCBCRCOEFFICIENTS, &got), 0);
    EXPECT_EQ(TIFFGetField(out_, TIFFTAG_REFERENCEBLACKWHITE, &got), 0);
}

} // namespace
