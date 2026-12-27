/*
 * In-process tests of convert.c of rgb2ycbcr: rgb2ycbcr_tiffcvt() on files in
 * memory, the tags it sets and copies, and each of its refusals.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "rgb2ycbcr_internals.h"

using namespace rgb2ycbcrinternals;
using tifftest::capture;

namespace
{

class Rgb2YCbCrInternalsConvert : public Rgb2YCbCrState
{
  protected:
    void SetUp() override
    {
        Rgb2YCbCrState::SetUp();
        rgb2ycbcr_compression = COMPRESSION_NONE;
        rgb2ycbcr_setupLumaTables();
    }

    /* Run rgb2ycbcr_tiffcvt(), expecting @p result, nothing on standard
     * output and @p errors on standard error. */
    static void tiffcvt(TIFF *in, TIFF *out, int result,
                        const std::string &errors = {})
    {
        int value = -1;
        const tifftest::Output output =
            capture([&] { value = rgb2ycbcr_tiffcvt(in, out); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, errors);
    }

    static std::string text(TIFF *tif, uint32_t tag)
    {
        char *value = nullptr;
        return TIFFGetField(tif, tag, &value) == 1 ? value : "";
    }
};

TEST_F(Rgb2YCbCrInternalsConvert, AnRgbImageBecomesPackedYCbCr)
{
    const Bytes rgb = pattern(5, 3);
    MemoryInput in("in.tif", {rgbImage(5, 3, rgb)});
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 1);
    ASSERT_TRUE(out.finish());
    TIFF *const tif = out.get();
    EXPECT_EQ(tag32(tif, TIFFTAG_IMAGEWIDTH), 5U);
    EXPECT_EQ(tag32(tif, TIFFTAG_IMAGELENGTH), 3U);
    EXPECT_EQ(tag16(tif, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(tif, TIFFTAG_SAMPLESPERPIXEL), 3);
    EXPECT_EQ(tag16(tif, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag16(tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    EXPECT_EQ(tag16(tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(tag16(tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(tif, TIFFTAG_YCBCRPOSITIONING), YCBCRPOSITION_CENTERED);
    uint16_t hs = 0;
    uint16_t vs = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_YCBCRSUBSAMPLING, &hs, &vs), 1);
    EXPECT_EQ(hs, 2);
    EXPECT_EQ(vs, 2);
    float *values = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, &values), 1);
    EXPECT_EQ(std::vector<float>(values, values + 3),
              std::vector<float>(kStartCoefficients.begin(),
                                 kStartCoefficients.end()));
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_REFERENCEBLACKWHITE, &values), 1);
    EXPECT_EQ(std::vector<float>(values, values + 6),
              std::vector<float>(kStartReferenceBlackWhite.begin(),
                                 kStartReferenceBlackWhite.end()));
    EXPECT_EQ(text(tif, TIFFTAG_SOFTWARE), TIFFGetVersion());
    EXPECT_EQ(text(tif, TIFFTAG_IMAGEDESCRIPTION),
              "YCbCr conversion of in.tif");
    /* the default which the library chose is kept */
    EXPECT_EQ(tag32(tif, TIFFTAG_ROWSPERSTRIP), rgb2ycbcr_rowsperstrip);
    EXPECT_GE(rgb2ycbcr_rowsperstrip, 3U);
    Bytes data(static_cast<size_t>(TIFFRawStripSize(tif, 0)));
    ASSERT_GE(TIFFReadRawStrip(tif, 0, data.data(),
                               static_cast<tmsize_t>(data.size())),
              0);
    EXPECT_EQ(data, convert(rgb, 5, 3, {}));
    /* no tag of the input is copied which it does not have */
    for (const uint32_t tag : {TIFFTAG_DOCUMENTNAME, TIFFTAG_XRESOLUTION,
                               TIFFTAG_SUBFILETYPE, TIFFTAG_FILLORDER})
    {
        EXPECT_EQ(TIFFGetField(tif, tag, &values), 0) << tag;
    }
}

TEST_F(Rgb2YCbCrInternalsConvert, TagsOfTheInputAreCopied)
{
    Image image = rgbImage(4, 2, pattern(4, 2));
    image.entries = {longEntry(TIFFTAG_SUBFILETYPE, {FILETYPE_REDUCEDIMAGE}),
                     shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB}),
                     rationalsEntry(TIFFTAG_XRESOLUTION, {600, 2}),
                     rationalsEntry(TIFFTAG_YRESOLUTION, {145, 2}),
                     shortEntry(TIFFTAG_RESOLUTIONUNIT, {RESUNIT_CENTIMETER}),
                     asciiEntry(TIFFTAG_DOCUMENTNAME, "a document"),
                     asciiEntry(TIFFTAG_IMAGEDESCRIPTION, "replaced")};
    /* the description is of the file name, without its directories */
    MemoryInput in("some/where/in.tif", {image});
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 1);
    ASSERT_TRUE(out.finish());
    TIFF *const tif = out.get();
    EXPECT_EQ(tag32(tif, TIFFTAG_SUBFILETYPE), FILETYPE_REDUCEDIMAGE);
    EXPECT_EQ(tag16(tif, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(tag16(tif, TIFFTAG_RESOLUTIONUNIT), RESUNIT_CENTIMETER);
    float x = 0;
    float y = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_XRESOLUTION, &x), 1);
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_YRESOLUTION, &y), 1);
    EXPECT_EQ(x, 300.f);
    EXPECT_EQ(y, 72.5f);
    EXPECT_EQ(text(tif, TIFFTAG_DOCUMENTNAME), "a document");
    EXPECT_EQ(text(tif, TIFFTAG_IMAGEDESCRIPTION),
              "YCbCr conversion of in.tif");
}

TEST_F(Rgb2YCbCrInternalsConvert, TheSubsamplingAndTheRowsAreThoseSet)
{
    rgb2ycbcr_horizSubSampling = 4;
    rgb2ycbcr_vertSubSampling = 1;
    rgb2ycbcr_rowsperstrip = 2;
    const Bytes rgb = pattern(6, 3);
    MemoryInput in("in.tif", {rgbImage(6, 3, rgb)});
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 1);
    ASSERT_TRUE(out.finish());
    uint16_t hs = 0;
    uint16_t vs = 0;
    EXPECT_EQ(TIFFGetField(out.get(), TIFFTAG_YCBCRSUBSAMPLING, &hs, &vs), 1);
    EXPECT_EQ(hs, 4);
    EXPECT_EQ(vs, 1);
    EXPECT_EQ(tag32(out.get(), TIFFTAG_ROWSPERSTRIP), 2U);
    EXPECT_EQ(rgb2ycbcr_rowsperstrip, 2U);
    ASSERT_EQ(TIFFNumberOfStrips(out.get()), 2U);
}

/* The JPEG codec is given the clumps as they are. */
TEST_F(Rgb2YCbCrInternalsConvert, JpegTakesThePackedData)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "no JPEG codec";
    }
    rgb2ycbcr_compression = COMPRESSION_JPEG;
    MemoryInput in("in.tif", {rgbImage(16, 16, pattern(16, 16))});
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 1);
    int mode = -1;
    EXPECT_EQ(TIFFGetField(out.get(), TIFFTAG_JPEGCOLORMODE, &mode), 1);
    EXPECT_EQ(mode, JPEGCOLORMODE_RAW);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(tag16(out.get(), TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
}

/* -------------------------------------------------------------------- */
/* Refusals                                                              */

/* libtiff does not open an image of no rows, so an output handle stands for an
 * input without rows or columns. */
TEST_F(Rgb2YCbCrInternalsConvert, NoColumnsOrNoRows)
{
    for (const bool columns : {true, false})
    {
        SCOPED_TRACE(columns);
        MemoryOutput in;
        TIFFSetField(in.get(), TIFFTAG_IMAGEWIDTH, columns ? 0U : 4U);
        TIFFSetField(in.get(), TIFFTAG_IMAGELENGTH, columns ? 4U : 0U);
        TIFFSetFileName(in.get(), "in.tif");
        MemoryOutput out;
        tiffcvt(in.get(), out.get(), 0,
                std::string("in.tif: Malformed input file; can't allocate "
                            "buffer for raster of ") +
                    (columns ? "0x4" : "4x0") + " size.\n");
    }
}

TEST_F(Rgb2YCbCrInternalsConvert, TooManyPixelsForTheRaster)
{
    MemoryInput in("in.tif", {rgbImage(65536, 65536, Bytes(16))});
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 0,
            "in.tif: Malformed input file; can't allocate buffer for raster of "
            "65536x65536 size.\n");
}

/* The raster of 1024 by 1024 takes 4 MiB, more than the handle allows. */
TEST_F(Rgb2YCbCrInternalsConvert, ARasterWhichCannotBeAllocated)
{
    LimitedTiff in("r", 2 << 20,
                   fileBytes({greyImage(1024, 1024, Bytes(1024 * 1024))}));
    TIFFSetFileName(in.get(), "in.tif");
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 0,
            "in.tif: Failed to allocate buffer (1048576 elements of 4 "
            "each).\n");
    EXPECT_TRUE(in.library().errorsContain("raster buffer"));
}

TEST_F(Rgb2YCbCrInternalsConvert, AnImageWhichTheRgbaReaderRefuses)
{
    Image image = rgbImage(2, 2, Bytes{});
    image.bits = 32;
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    tiffcvt(in.get(), out.get(), 0);
    EXPECT_TRUE(in.libraryReported("32-bit samples"));
}

TEST_F(Rgb2YCbCrInternalsConvert, AnOutputWhichCannotBeWritten)
{
    MemoryInput in("in.tif", {rgbImage(4, 2, pattern(4, 2))});
    MemoryOutput out;
    out.memory().failWritesAfter(0);
    tiffcvt(in.get(), out.get(), 0);
    EXPECT_FALSE(out.library().errors().empty());
    out.memory().resetFaults();
}

} // namespace
