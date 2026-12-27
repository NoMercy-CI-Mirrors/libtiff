/*
 * In-process tests of generate.c of thumbnail: the thumbnail of a directory
 * on files held in memory, each refusal and each failure.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "thumbnail_internals.h"
#include "tool_allocation_refusal.h"

using namespace thumbnailinternals;
using tifftest::capture;

namespace
{

/* thumbnail always writes its thumbnails with PackBits. */
class ThumbnailInternalsGenerate : public ThumbnailState
{
  protected:
    void SetUp() override
    {
        ThumbnailState::SetUp();
        if (!TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
        {
            GTEST_SKIP() << "PackBits support is not configured";
        }
        allocate(5, 3);
    }

    void TearDown() override
    {
#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
        toolalloc::allowAll();
#endif
        ThumbnailState::TearDown();
    }

    /* Run thumbnail_generateThumbnail(), expecting @p result and nothing on
     * standard output; the text on standard error. */
    static std::string generate(TIFF *in, TIFF *out, int result)
    {
        int value = -1;
        const tifftest::Output output =
            capture([&] { value = thumbnail_generateThumbnail(in, out); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        return output.err;
    }

    /* A bilevel image of 20 by 12 in strips of four rows. */
    static Image source()
    {
        Image image = bilevel(20, 12, scatter(20, 12));
        image.rowsPerStrip = 4;
        return image;
    }
};

/* The thumbnail is a directory of its own with a SubIFD, which the caller
 * fills with the copy of the image. */
TEST_F(ThumbnailInternalsGenerate, TheThumbnailIsADirectoryOfItsOwn)
{
    Image image = source();
    image.entries = {asciiEntry(TIFFTAG_SOFTWARE, "a program"),
                     asciiEntry(TIFFTAG_IMAGEDESCRIPTION, "a picture"),
                     asciiEntry(TIFFTAG_DATETIME, "2001:02:03 04:05:06"),
                     asciiEntry(TIFFTAG_HOSTCOMPUTER, "a host"),
                     asciiEntry(TIFFTAG_ARTIST, "not copied")};
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    EXPECT_EQ(generate(in.get(), out.get(), 1), "");
    ASSERT_EQ(thumbnail_cpIFD(in.get(), out.get()), 1);
    ASSERT_TRUE(out.finish());
    TIFF *const tif = out.get();
    EXPECT_EQ(tag32(tif, TIFFTAG_SUBFILETYPE), FILETYPE_REDUCEDIMAGE);
    EXPECT_EQ(tag32(tif, TIFFTAG_IMAGEWIDTH), 5U);
    EXPECT_EQ(tag32(tif, TIFFTAG_IMAGELENGTH), 3U);
    EXPECT_EQ(tag16(tif, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(tif, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(tif, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(tag16(tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISWHITE);
    EXPECT_EQ(tag16(tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    for (const auto &[tag, text] :
         {std::pair<uint32_t, std::string>{TIFFTAG_SOFTWARE, "a program"},
          {TIFFTAG_IMAGEDESCRIPTION, "a picture"},
          {TIFFTAG_DATETIME, "2001:02:03 04:05:06"},
          {TIFFTAG_HOSTCOMPUTER, "a host"}})
    {
        char *value = nullptr;
        ASSERT_EQ(TIFFGetField(tif, tag, &value), 1) << tag;
        EXPECT_EQ(value, text);
    }
    char *artist = nullptr;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_ARTIST, &artist), 0);
    EXPECT_EQ(samples(tif), thumbnailOf(scatter(20, 12), 20, 12, 5, 3));
    uint16_t count = 0;
    toff_t *offsets = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_SUBIFD, &count, &offsets), 1);
    EXPECT_EQ(count, 1);
    ASSERT_EQ(TIFFSetSubDirectory(tif, offsets[0]), 1);
    EXPECT_EQ(rawStrips(tif), rawStrips(in.get()));
}

/* A directory without a photometric keeps that of the one before it.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailInternalsGenerate, APhotometricWhichIsMissingKeepsTheLast)
{
    Image image = source();
    image.omit = {TIFFTAG_PHOTOMETRIC};
    MemoryInput in("in.tif", {image});
    thumbnail_photometric = PHOTOMETRIC_MINISBLACK;
    MemoryOutput out;
    generate(in.get(), out.get(), 1);
    EXPECT_EQ(thumbnail_photometric, PHOTOMETRIC_MINISBLACK);
    EXPECT_EQ(thumbnailPixels(),
              thumbnailOf(scatter(20, 12), 20, 12, 5, 3, Curve::linear, false));
}

TEST_F(ThumbnailInternalsGenerate, OnlyABilevelImageOfOneSampleIsScaled)
{
    for (const auto &[bits, spp] : {std::pair<uint16_t, uint16_t>{8, 1},
                                    std::pair<uint16_t, uint16_t>{1, 3}})
    {
        SCOPED_TRACE(bits);
        Image image = greyImage(8, 2, Bytes(), PHOTOMETRIC_MINISWHITE, bits);
        image.samples = spp;
        MemoryInput in("in.tif", {image});
        MemoryOutput out;
        const std::string errors = "in.tif: Not a bilevel image (" +
                                   std::to_string(spp) + " samples of " +
                                   std::to_string(bits) +
                                   " bits): only 1-bit images with one sample "
                                   "are supported.\n";
        EXPECT_EQ(generate(in.get(), out.get(), 0), errors);
    }
}

/* A raster of a row of one byte and 2^31 - 3 rows is one byte too large. */
TEST_F(ThumbnailInternalsGenerate, ARasterTooLargeForMemoryIsRefused)
{
    Image image = bilevel(8, 2, scatter(8, 2));
    image.rowsPerStrip = 0x7FFFFFFD;
    image.entries = {longEntry(TIFFTAG_IMAGELENGTH, {0x7FFFFFFD})};
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    EXPECT_EQ(generate(in.get(), out.get(), 0),
              "in.tif: Image is too large to fit in memory.\n");
}

TEST_F(ThumbnailInternalsGenerate, AStripWhichCannotBeReadEndsTheThumbnail)
{
    Image image = source();
    image.badStrip = 1;
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    generate(in.get(), out.get(), 0);
    EXPECT_TRUE(in.libraryReported("Read error"));
}

TEST_F(ThumbnailInternalsGenerate, AnImageTooWideToScaleIsRefused)
{
    allocate(1, 1);
    Image image = bilevel(70000, 1, Pixels(70000));
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    tifftest::GlobalDiagnostics diagnostics;
    generate(in.get(), out.get(), 0);
    EXPECT_TRUE(
        diagnostics.errorsContain("Image width exceeds the scaling limit"));
}

/* Fail each write of the output in turn, until the thumbnail is written. */
TEST_F(ThumbnailInternalsGenerate, AFailedWriteFailsTheThumbnail)
{
    MemoryInput in("in.tif", {source()});
    int failures = 0;
    for (uint64_t writes = 0; writes < 64; writes++)
    {
        SCOPED_TRACE(writes);
        MemoryOutput out;
        out.memory().failWritesAfter(writes);
        int result = -1;
        capture([&]
                { result = thumbnail_generateThumbnail(in.get(), out.get()); });
        out.memory().resetFaults();
        if (result == 1)
        {
            break;
        }
        EXPECT_EQ(result, 0);
        failures++;
    }
    EXPECT_GT(failures, 1);
    EXPECT_LT(failures, 64);
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

TEST_F(ThumbnailInternalsGenerate, ARasterWhichCannotBeAllocatedIsReported)
{
    MemoryInput in("in.tif", {source()});
    /* 3 bytes to a row of 12, and the guard bytes */
    constexpr tmsize_t kRaster = 3 * 12 + 3;
    toolalloc::count(kRaster);
    MemoryOutput probe;
    generate(in.get(), probe.get(), 1);
    const int requests = toolalloc::counted();
    toolalloc::allowAll();
    if (requests != 1)
    {
        GTEST_SKIP() << "_TIFFmalloc() cannot be interposed here";
    }
    MemoryOutput out;
    toolalloc::refuse(kRaster);
    EXPECT_EQ(generate(in.get(), out.get(), 0),
              "in.tif: Can't allocate space for raster buffer..\n");
}

#endif

} // namespace
