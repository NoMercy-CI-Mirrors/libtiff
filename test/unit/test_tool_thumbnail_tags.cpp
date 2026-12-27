/*
 * Tests of the tags which thumbnail writes: those of the thumbnail, and those
 * of the input which it copies to the SubIFD holding the image.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_converter_tags.h"
#include "tool_thumbnail.h"

using namespace thumbnailtool;

namespace
{

class ThumbnailTags : public NeedsPackBits
{
};

/* The tags of copyableTags() which thumbnail lists in its table. */
const std::vector<std::string> &copied()
{
    static const std::vector<std::string> names = {"SubfileType",
                                                   "Threshholding",
                                                   "DocumentName",
                                                   "ImageDescription",
                                                   "Make",
                                                   "Model",
                                                   "Orientation",
                                                   "MinSampleValue",
                                                   "MaxSampleValue",
                                                   "XResolution",
                                                   "YResolution",
                                                   "PageName",
                                                   "XPosition",
                                                   "YPosition",
                                                   "ResolutionUnit",
                                                   "PageNumber",
                                                   "Software",
                                                   "DateTime",
                                                   "Artist",
                                                   "HostComputer",
                                                   "WhitePoint",
                                                   "PrimaryChromaticities",
                                                   "HalftoneHints",
                                                   "InkSet",
                                                   "DotRange",
                                                   "TargetPrinter",
                                                   "SampleFormat",
                                                   "YCbCrCoefficients",
                                                   "YCbCrSubsampling",
                                                   "YCbCrPositioning",
                                                   "ReferenceBlackWhite",
                                                   "ExtraSamples"};
    return names;
}

/* An 8 by 2 bilevel image. */
Image small() { return bilevel(8, 2, scatter(8, 2)); }

/* The tag of copyableTags() called @p name, for one sample. */
TagValue oneSample(const std::string &name) { return named(name, 1); }

/* small() with the tags of copyableTags() called @p names. */
Image tagged(const std::vector<std::string> &names)
{
    Image image = small();
    image.entries.reserve(names.size());
    for (const std::string &name : names)
    {
        image.entries.emplace_back(oneSample(name).entry);
    }
    return image;
}

/* The text of the tag @p name in the thumbnail of @p path, or in the copy of
 * the image when @p copy. */
std::string read(const std::string &path, const std::string &name, bool copy)
{
    const Output output(path);
    if (output.tif == nullptr || (copy && !toCopy(output.tif)))
    {
        return "no directory";
    }
    return tagText(output.tif, oneSample(name));
}

} // namespace

TEST_F(ThumbnailTags, TheThumbnailIsDescribed)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(small(), sized(4, 3))));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_SUBFILETYPE), FILETYPE_REDUCEDIMAGE);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGEWIDTH), 4U);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGELENGTH), 3U);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISWHITE);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    uint16_t count = 0;
    toff_t *offsets = nullptr;
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_SUBIFD, &count, &offsets), 1);
    EXPECT_EQ(count, 1);
}

/* The thumbnail has the four text tags of the input and no other of its
 * tags. */
TEST_F(ThumbnailTags, TheThumbnailCopiesFourTextTags)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged(copied()), sized(2, 2))));
    for (const char *name :
         {"Software", "ImageDescription", "DateTime", "HostComputer"})
    {
        EXPECT_EQ(read(files.out, name, false), oneSample(name).text) << name;
    }
    for (const char *name :
         {"DocumentName", "Make", "Model", "Artist", "XResolution",
          "ResolutionUnit", "PageName", "PageNumber"})
    {
        EXPECT_EQ(read(files.out, name, false), "") << name;
    }
}

TEST_F(ThumbnailTags, TheCopyHasTheTagsOfTheTable)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged(copied()), sized(2, 2))));
    for (const std::string &name : copied())
    {
        EXPECT_EQ(read(files.out, name, true), oneSample(name).text) << name;
    }
}

TEST_F(ThumbnailTags, AbsentTagsAreNotInvented)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(small(), sized(2, 2))));
    for (const std::string &name : copied())
    {
        /* The library supplies defaults for none of these. */
        EXPECT_EQ(read(files.out, name, true), "") << name;
    }
}

/* Tags which the table does not list are left out of the copy. */
TEST_F(ThumbnailTags, OtherTagsAreLeftOut)
{
    const Files files;
    Image image = tagged({"SMinSampleValue", "SMaxSampleValue", "StoNits"});
    image.entries.emplace_back(asciiEntry(TIFFTAG_COPYRIGHT, "a holder"));
    ASSERT_TRUE(quiet(files.convert(image, sized(2, 2))));
    const Output output(files.out);
    ASSERT_TRUE(toCopy(output.tif));
    for (const char *name : {"SMinSampleValue", "SMaxSampleValue", "StoNits"})
    {
        EXPECT_EQ(tagText(output.tif, oneSample(name)), "") << name;
    }
    char *text = nullptr;
    EXPECT_EQ(TIFFGetField(output.tif, TIFFTAG_COPYRIGHT, &text), 0);
}

/* The orientation is copied with the image but not applied to the thumbnail,
 * which is computed from the rows as they are stored and labelled
 * top-left.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailTags, OrientationIsNotAppliedToTheThumbnail)
{
    const Files files;
    const Pixels pixels = scatter(8, 4);
    ASSERT_TRUE(quiet(files.convert(
        oriented(bilevel(8, 4, pixels), ORIENTATION_BOTRIGHT), sized(4, 2))));
    EXPECT_EQ(greys(files.out), thumbnailOf(pixels, 8, 4, 4, 2));
    const Output output(files.out);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    ASSERT_TRUE(toCopy(output.tif));
    EXPECT_EQ(tag16(output.tif, TIFFTAG_ORIENTATION), ORIENTATION_BOTRIGHT);
}

/* The layout tags of the input come across with the copy. */
TEST_F(ThumbnailTags, TheCopyKeepsTheLayoutOfTheImage)
{
    const Files files;
    Image image = small();
    image.rowsPerStrip = 1;
    image.photometric = PHOTOMETRIC_MINISBLACK;
    image.planar = PLANARCONFIG_SEPARATE;
    image.entries = {shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB})};
    ASSERT_TRUE(quiet(files.convert(image, sized(2, 2))));
    const Output output(files.out);
    ASSERT_TRUE(toCopy(output.tif));
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGEWIDTH), 8U);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_BITSPERSAMPLE), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_SAMPLESPERPIXEL), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PLANARCONFIG), PLANARCONFIG_SEPARATE);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_ROWSPERSTRIP), 1U);
}

/* Group3Options and Group4Options are copied for their own compression. */
TEST_F(ThumbnailTags, FaxOptionsAndCountsAreCopied)
{
    struct Fax
    {
        uint16_t compression;
        uint32_t options;
        uint32_t value;
    };
    for (const Fax &fax :
         {Fax{COMPRESSION_CCITTFAX3, TIFFTAG_GROUP3OPTIONS,
              GROUP3OPT_2DENCODING},
          Fax{COMPRESSION_CCITTFAX4, TIFFTAG_GROUP4OPTIONS, 0}})
    {
        SKIP_WITHOUT_CODEC(fax.compression, "CCITT fax");
        const Files files;
        TIFF *const tif = TIFFOpen(files.in.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 8);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 2);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, fax.compression);
        ASSERT_EQ(TIFFSetField(tif, fax.options, fax.value), 1);
        TIFFSetField(tif, TIFFTAG_BADFAXLINES, 3U);
        TIFFSetField(tif, TIFFTAG_CLEANFAXDATA, CLEANFAXDATA_UNCLEAN);
        TIFFSetField(tif, TIFFTAG_CONSECUTIVEBADFAXLINES, 2U);
        uint8_t rows[2] = {0xF0, 0x0F};
        ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, rows, 2), 2);
        TIFFClose(tif);
        ASSERT_TRUE(quiet(files.run(sized(2, 2))));
        const Output output(files.out);
        ASSERT_TRUE(toCopy(output.tif));
        EXPECT_EQ(tag32(output.tif, fax.options), fax.value);
        EXPECT_EQ(tag32(output.tif, TIFFTAG_BADFAXLINES), 3U);
        EXPECT_EQ(tag16(output.tif, TIFFTAG_CLEANFAXDATA),
                  CLEANFAXDATA_UNCLEAN);
        EXPECT_EQ(tag32(output.tif, TIFFTAG_CONSECUTIVEBADFAXLINES), 2U);
    }
}

/* In an image of another compression the fax tags are unknown to the library
 * and do not come across. */
TEST_F(ThumbnailTags, FaxTagsOfAnotherCompressionAreLeftOut)
{
    const Files files;
    Image image = small();
    image.entries = {longEntry(TIFFTAG_GROUP3OPTIONS, {1}),
                     longEntry(TIFFTAG_BADFAXLINES, {3}),
                     shortEntry(TIFFTAG_CLEANFAXDATA, {1}),
                     longEntry(TIFFTAG_CONSECUTIVEBADFAXLINES, {2})};
    ASSERT_TRUE(quiet(files.convert(image, sized(2, 2))));
    const Output output(files.out);
    ASSERT_TRUE(toCopy(output.tif));
    uint32_t value = 0;
    EXPECT_EQ(TIFFGetField(output.tif, TIFFTAG_BADFAXLINES, &value), 0);
}
