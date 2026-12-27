/*
 * Tests of the tags which rgb2ycbcr writes: those it sets, those it copies
 * and those it leaves out, for one input, several inputs and several
 * directories.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_converter_tags.h"
#include "tool_rgb2ycbcr.h"

using namespace rgb2ycbcrtool;
using tifftest::directoryCount;
using tifftest::runTool;

namespace
{

/* A 4 by 2 image with the tags of copyableTags() called @p names. */
Image tagged(const std::vector<std::string> &names)
{
    Image image = rgbImage(4, 2, pattern(4, 2));
    image.entries.reserve(names.size());
    for (const std::string &name : names)
    {
        image.entries.emplace_back(named(name).entry);
    }
    return image;
}

/* The text of the tag of copyableTags() called @p name in @p path. */
std::string read(const std::string &path, const std::string &name)
{
    const Output output(path);
    return tagText(output.tif, named(name));
}

/* @p byte with its bits in the opposite order. */
uint8_t reverseBits(uint8_t byte)
{
    uint8_t reversed = 0;
    for (int bit = 0; bit < 8; bit++)
    {
        reversed = static_cast<uint8_t>((reversed << 1) | ((byte >> bit) & 1));
    }
    return reversed;
}

} // namespace

TEST(Rgb2YCbCrTags, TheImageIsDescribed)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged({}), uncompressed())));
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 4U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(tag16(files.out, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag16(files.out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
    EXPECT_EQ(tag16(files.out, TIFFTAG_YCBCRPOSITIONING),
              YCBCRPOSITION_CENTERED);
    EXPECT_EQ(stringTag(files.out, TIFFTAG_SOFTWARE), TIFFGetVersion());
    const Output output(files.out);
    uint16_t horizontal = 0;
    uint16_t vertical = 0;
    ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_YCBCRSUBSAMPLING, &horizontal,
                           &vertical),
              1);
    EXPECT_EQ(horizontal, 2);
    EXPECT_EQ(vertical, 2);
}

TEST(Rgb2YCbCrTags, CoefficientsAndReferenceBlackWhiteAreWritten)
{
    const Files files;
    const std::vector<float> coefficients = {.299F, .587F, .114F};
    ASSERT_TRUE(quiet(files.convert(tagged({}), uncompressed())));
    EXPECT_EQ(floatsTag(files.out, TIFFTAG_YCBCRCOEFFICIENTS, 3), coefficients);
    EXPECT_EQ(floatsTag(files.out, TIFFTAG_REFERENCEBLACKWHITE, 6),
              (std::vector<float>{0, 255, 128, 255, 128, 255}));
    ASSERT_TRUE(quiet(files.run(uncompressed({"-z"}))));
    EXPECT_EQ(floatsTag(files.out, TIFFTAG_YCBCRCOEFFICIENTS, 3), coefficients);
    EXPECT_EQ(floatsTag(files.out, TIFFTAG_REFERENCEBLACKWHITE, 6),
              (std::vector<float>{16, 235, 128, 240, 128, 240}));
}

/* The input's own coefficients and reference values are not used. */
TEST(Rgb2YCbCrTags, InputCoefficientsAreNotUsed)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(tagged({"YCbCrCoefficients", "ReferenceBlackWhite",
                                    "YCbCrPositioning"}),
                            uncompressed())));
    EXPECT_EQ(floatsTag(files.out, TIFFTAG_YCBCRCOEFFICIENTS, 3),
              (std::vector<float>{.299F, .587F, .114F}));
    EXPECT_EQ(floatsTag(files.out, TIFFTAG_REFERENCEBLACKWHITE, 6),
              (std::vector<float>{0, 255, 128, 255, 128, 255}));
    EXPECT_EQ(tag16(files.out, TIFFTAG_YCBCRPOSITIONING),
              YCBCRPOSITION_CENTERED);
}

TEST(Rgb2YCbCrTags, TheCopiedTagsAreCopied)
{
    const std::vector<std::string> copied = {"SubfileType", "DocumentName",
                                             "XResolution", "YResolution",
                                             "ResolutionUnit"};
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged(copied), uncompressed())));
    for (const std::string &name : copied)
    {
        EXPECT_EQ(read(files.out, name), named(name).text) << name;
    }
}

TEST(Rgb2YCbCrTags, AbsentTagsAreNotInvented)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged({}), uncompressed())));
    for (const char *name : {"SubfileType", "DocumentName", "XResolution",
                             "YResolution", "ResolutionUnit"})
    {
        EXPECT_EQ(read(files.out, name), "") << name;
    }
}

TEST(Rgb2YCbCrTags, OtherTagsAreLeftOut)
{
    const std::vector<std::string> omitted = {
        "Make",         "Model",         "PageName",   "PageNumber",
        "XPosition",    "DateTime",      "Artist",     "HostComputer",
        "YPosition",    "Threshholding", "WhitePoint", "PrimaryChromaticities",
        "TargetPrinter"};
    const Files files;
    ASSERT_TRUE(quiet(files.convert(tagged(omitted), uncompressed())));
    for (const std::string &name : omitted)
    {
        EXPECT_EQ(read(files.out, name), "") << name;
    }
}

/* FillOrder is copied: the data are written with their bits reversed, and
 * read back as they were. */
TEST(Rgb2YCbCrTags, FillOrderIsCopied)
{
    Image image = tagged({});
    for (uint8_t &byte : image.data)
    {
        byte = reverseBits(byte);
    }
    image.entries = {shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB})};
    const Files files;
    ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
    EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    const Bytes expected = convert(pattern(4, 2), 4, 2, {});
    EXPECT_EQ(clumps(files.out), expected);
    Bytes stored = expected;
    for (uint8_t &byte : stored)
    {
        byte = reverseBits(byte);
    }
    EXPECT_EQ(rawStrip(files.out), stored);
}

/* The description names the input, without its directory, and replaces the
 * input's own. */
TEST(Rgb2YCbCrTags, ImageDescriptionNamesTheInput)
{
    const Files files;
    files.write({tagged({"ImageDescription", "Software"})});
    ASSERT_TRUE(quiet(
        runTool("rgb2ycbcr", {"-c", "none", "./" + files.in, files.out})));
    EXPECT_EQ(stringTag(files.out, TIFFTAG_IMAGEDESCRIPTION),
              "YCbCr conversion of " + files.in);
    EXPECT_EQ(stringTag(files.out, TIFFTAG_SOFTWARE), TIFFGetVersion());
}

/* Every directory of every input becomes a directory of the output, with its
 * own tags. */
TEST(Rgb2YCbCrTags, SeveralInputsAndDirectoriesInOrder)
{
    tifftest::ScratchNames names("tool_rgb2ycbcr_");
    const std::string first = names.name("first.tif");
    const std::string second = names.name("second.tif");
    const std::string out = names.name("out.tif");
    tifftest::writeBytes(first, fileBytes({tagged({"DocumentName"}),
                                           rgbImage(2, 4, pattern(2, 4))}));
    tifftest::writeBytes(second, fileBytes({rgbImage(6, 2, pattern(6, 2))}));
    ASSERT_TRUE(
        quiet(runTool("rgb2ycbcr", {"-c", "none", first, second, out})));
    ASSERT_EQ(directoryCount(out), 3U);
    const std::vector<uint32_t> widths = {4, 2, 6};
    const std::vector<uint32_t> heights = {2, 4, 2};
    for (int i = 0; i < 3; i++)
    {
        const auto at = static_cast<size_t>(i);
        EXPECT_EQ(tag32(out, TIFFTAG_IMAGEWIDTH, i), widths[at]) << i;
        EXPECT_EQ(tag32(out, TIFFTAG_IMAGELENGTH, i), heights[at]) << i;
        EXPECT_EQ(clumps(out, i), convert(pattern(widths[at], heights[at]),
                                          widths[at], heights[at], {}))
            << i;
        EXPECT_EQ(stringTag(out, TIFFTAG_IMAGEDESCRIPTION, i),
                  "YCbCr conversion of " + (i < 2 ? first : second))
            << i;
        EXPECT_EQ(stringTag(out, TIFFTAG_DOCUMENTNAME, i),
                  i == 0 ? "a document" : "")
            << i;
    }
}
