/*
 * In-process tests of convert.c of tiff2rgba: the tags which
 * tiff2rgba_tiffcvt() sets on the output, the memory limit which it checks,
 * and the conversion which it chooses.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2rgba_internals.h"

using namespace tiff2rgbainternals;
using tifftest::capture;

namespace
{

/* An RGB image of 4 by 5 in strips of two rows, carrying tags which are
 * copied and one which is not. */
Image tagged()
{
    Image image = threeStrips();
    const std::vector<Entry> tags = {
        longEntry(TIFFTAG_SUBFILETYPE, {FILETYPE_REDUCEDIMAGE}),
        shortEntry(TIFFTAG_FILLORDER, {FILLORDER_MSB2LSB}),
        shortEntry(TIFFTAG_ORIENTATION, {ORIENTATION_TOPLEFT}),
        asciiEntry(TIFFTAG_DOCUMENTNAME, "a document"),
        asciiEntry(TIFFTAG_IMAGEDESCRIPTION, "a picture"),
        tiffcmptool::rationalEntry(TIFFTAG_XRESOLUTION, 300),
        tiffcmptool::rationalEntry(TIFFTAG_YRESOLUTION, 145, 2),
        shortEntry(TIFFTAG_RESOLUTIONUNIT, {RESUNIT_CENTIMETER}),
    };
    for (const Entry &entry : tags)
    {
        image.entries.push_back(entry);
    }
    return image;
}

class Tiff2rgbaInternalsConvert : public Tiff2rgbaState
{
  protected:
    void SetUp() override
    {
        Tiff2rgbaState::SetUp();
        tiff2rgba_compression = COMPRESSION_NONE;
    }

    /* Run tiff2rgba_tiffcvt() from @p in to out_, expecting @p result and
     * @p errors on standard error. */
    void convert(TIFF *in, int result = 1, const std::string &errors = {})
    {
        int value = -1;
        const tifftest::Output output =
            capture([&] { value = tiff2rgba_tiffcvt(in, out_.tif()); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, errors);
    }

    Written out_;
};

TEST_F(Tiff2rgbaInternalsConvert, SetsAndCopiesTheTags)
{
    MemoryInput in("in.tif", {tagged()});
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    TIFF *const tif = out_.tif();
    EXPECT_EQ(tag32(tif, TIFFTAG_IMAGEWIDTH), 4U);
    EXPECT_EQ(tag32(tif, TIFFTAG_IMAGELENGTH), 5U);
    EXPECT_EQ(tag16(tif, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(tif, TIFFTAG_SAMPLESPERPIXEL), 4);
    EXPECT_EQ(tag16(tif, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag16(tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(tag16(tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(tag32(tif, TIFFTAG_SUBFILETYPE), uint32_t{FILETYPE_REDUCEDIMAGE});
    EXPECT_EQ(tag16(tif, TIFFTAG_FILLORDER), FILLORDER_MSB2LSB);
    EXPECT_EQ(tag16(tif, TIFFTAG_RESOLUTIONUNIT), RESUNIT_CENTIMETER);
    float x = 0;
    float y = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_XRESOLUTION, &x), 1);
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_YRESOLUTION, &y), 1);
    EXPECT_EQ(x, 300.0F);
    EXPECT_EQ(y, 72.5F);
    char *text = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_DOCUMENTNAME, &text), 1);
    EXPECT_STREQ(text, "a document");
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_SOFTWARE, &text), 1);
    EXPECT_STREQ(text, TIFFGetVersion());
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_IMAGEDESCRIPTION, &text), 1);
    uint16_t count = 0;
    uint16_t *extra = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_EXTRASAMPLES, &count, &extra), 1);
    ASSERT_EQ(count, 1);
    EXPECT_EQ(extra[0], EXTRASAMPLE_ASSOCALPHA);
}

TEST_F(Tiff2rgbaInternalsConvert, TagsWhichTheInputLacksAreLeftOut)
{
    MemoryInput in("in.tif", {rgbImage(4, 2, rampRgb(8))});
    tiff2rgba_no_alpha = 1;
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    TIFF *const tif = out_.tif();
    EXPECT_EQ(tag16(tif, TIFFTAG_SAMPLESPERPIXEL), 3);
    uint16_t count = 0;
    uint16_t *extra = nullptr;
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_EXTRASAMPLES, &count, &extra), 1);
    float resolution = 0;
    char *text = nullptr;
    uint32_t subfile = 0;
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_SUBFILETYPE, &subfile), 1);
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_FILLORDER, &count), 1);
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_XRESOLUTION, &resolution), 1);
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_YRESOLUTION, &resolution), 1);
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_RESOLUTIONUNIT, &count), 1);
    EXPECT_NE(TIFFGetField(tif, TIFFTAG_DOCUMENTNAME, &text), 1);
}

TEST_F(Tiff2rgbaInternalsConvert, TheOutputHasTheCompressionChosen)
{
    if (TIFFIsCODECConfigured(COMPRESSION_PACKBITS) == 0)
    {
        GTEST_SKIP() << "built without PackBits";
    }
    tiff2rgba_compression = COMPRESSION_PACKBITS;
    MemoryInput in("in.tif", {rgbImage(4, 2, rampRgb(8))});
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    EXPECT_EQ(tag16(out_.tif(), TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(samples(out_.tif()), opaque(rampRgb(8)));
}

/* Without -b the whole image is converted, whose rows per strip the tool
 * chooses; with it the input's strips and tiles are kept. */
TEST_F(Tiff2rgbaInternalsConvert, TheWholeImagePathChoosesTheRowsPerStrip)
{
    MemoryInput in("in.tif", {tagged()});
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    /* all 5 rows of 16 bytes go in one strip of the default size */
    EXPECT_GE(tag32(out_.tif(), TIFFTAG_ROWSPERSTRIP), 5U);
    EXPECT_EQ(TIFFNumberOfStrips(out_.tif()), 1U);
    EXPECT_EQ(samples(out_.tif()), opaque(rampRgb(20)));
}

TEST_F(Tiff2rgbaInternalsConvert, ByBlocksAStripInputKeepsItsStrips)
{
    tiff2rgba_process_by_block = 1;
    MemoryInput in("in.tif", {tagged()});
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    EXPECT_FALSE(TIFFIsTiled(out_.tif()));
    EXPECT_EQ(tag32(out_.tif(), TIFFTAG_ROWSPERSTRIP), 2U);
    EXPECT_EQ(TIFFNumberOfStrips(out_.tif()), 3U);
    EXPECT_EQ(samples(out_.tif()), opaque(rampRgb(20)));
}

TEST_F(Tiff2rgbaInternalsConvert, ByBlocksATiledInputIsWrittenInTiles)
{
    tiff2rgba_process_by_block = 1;
    const Image image = rgbImage(32, 16, rampRgb(size_t{32} * 16));
    MemoryInput in("in.tif", tiledFileBytes(image, 16, 16));
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    EXPECT_TRUE(TIFFIsTiled(out_.tif()));
    EXPECT_EQ(tag32(out_.tif(), TIFFTAG_TILEWIDTH), 16U);
    EXPECT_EQ(samples(out_.tif()), opaque(rampRgb(size_t{32} * 16)));
}

/* Without -b a tiled input is written in strips. */
TEST_F(Tiff2rgbaInternalsConvert, WithoutDashBATiledInputIsWrittenInStrips)
{
    const Image image = rgbImage(32, 16, rampRgb(size_t{32} * 16));
    MemoryInput in("in.tif", tiledFileBytes(image, 16, 16));
    convert(in.get());
    ASSERT_TRUE(out_.finish());
    EXPECT_FALSE(TIFFIsTiled(out_.tif()));
    EXPECT_EQ(samples(out_.tif()), opaque(rampRgb(size_t{32} * 16)));
}

/* The size of the input's strip is compared with the limit before any
 * conversion, whether or not -b is given; 0 is no limit. */
TEST_F(Tiff2rgbaInternalsConvert, AStripOverTheMemoryLimitIsRefused)
{
    const Image image = rgbImage(4, 2, rampRgb(8));
    for (const int byBlock : {0, 1})
    {
        SCOPED_TRACE(byBlock);
        MemoryInput in("in.tif", {image});
        ASSERT_EQ(TIFFStripSize(in.get()), 24);
        tiff2rgba_process_by_block = byBlock;
        tiff2rgba_maxMalloc = 23;
        convert(in.get(), 0, "in.tif: Strip Size 24 over memory limit (23).\n");
    }
    /* A strip of the limit's size is not over it.  By blocks, as the raster
     * of the whole image is larger than a strip. */
    tiff2rgba_process_by_block = 1;
    for (const tmsize_t limit : {tmsize_t{0}, tmsize_t{24}, tmsize_t{32}})
    {
        SCOPED_TRACE(limit);
        MemoryInput in("in.tif", {image});
        tiff2rgba_maxMalloc = limit;
        convert(in.get());
    }
}

} // namespace
