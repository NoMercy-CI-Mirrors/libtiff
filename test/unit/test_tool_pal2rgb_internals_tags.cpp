/*
 * In-process tests of tools/pal2rgb/tags.c: the copying of one tag of each
 * type, and of the whole table, between files held in memory.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "pal2rgb_internals.h"
#include "tiff_test_support.h"
#include "tool_converter_internals.h"
#include "tool_converter_readback.h"
#include "tool_converter_tags.h"

using convertertool::arrayEntry;
using convertertool::Bytes;
using convertertool::copyableTags;
using convertertool::Image;
using convertertool::kAsTheTable;
using convertertool::longEntry;
using convertertool::MemoryInput;
using convertertool::MemoryOutput;
using convertertool::named;
using convertertool::paletteImage;
using convertertool::plain;
using convertertool::rampMap;
using convertertool::rgbImage;
using convertertool::shortEntry;
using convertertool::tables;
using convertertool::tagText;
using convertertool::TagValue;
using convertertool::with;
using pal2rgbinternals::Pal2rgbState;

namespace
{

/* One tag, and the count and type with which the tool copies it. */
struct Case
{
    const char *name;
    uint16_t count;
    TIFFDataType type;
};

/* GoogleTest prints a parameter with this. */
void PrintTo(const Case &what, std::ostream *out) { *out << what.name; }

class Pal2rgbInternalsTag : public Pal2rgbState,
                            public ::testing::WithParamInterface<Case>
{
};

TEST_P(Pal2rgbInternalsTag, IsCopiedIfTheInputHasIt)
{
    const TagValue what = named(GetParam().name);
    tifftest::GlobalDiagnostics diagnostics;

    const MemoryInput input("in.tif", {with(what)});
    const MemoryOutput output(1);
    pal2rgb_cpTag(input.get(), output.get(), what.tag, GetParam().count,
                  GetParam().type);
    EXPECT_EQ(tagText(output.get(), what), what.text);

    const MemoryInput without("in.tif", {plain()});
    const MemoryOutput untouched(1);
    pal2rgb_cpTag(without.get(), untouched.get(), what.tag, GetParam().count,
                  GetParam().type);
    EXPECT_EQ(tagText(untouched.get(), what), "");

    EXPECT_TRUE(diagnostics.errors().empty());
    EXPECT_TRUE(diagnostics.warnings().empty());
}

INSTANTIATE_TEST_SUITE_P(
    Types, Pal2rgbInternalsTag,
    ::testing::Values(Case{"SubfileType", 1, TIFF_LONG},
                      Case{"Threshholding", 1, TIFF_SHORT},
                      Case{"HalftoneHints", 2, TIFF_SHORT},
                      Case{"ExtraSamples", kAsTheTable, TIFF_SHORT},
                      Case{"XResolution", 1, TIFF_RATIONAL},
                      Case{"WhitePoint", kAsTheTable, TIFF_RATIONAL},
                      Case{"Artist", 1, TIFF_ASCII},
                      Case{"StoNits", 1, TIFF_DOUBLE}),
    [](const ::testing::TestParamInfo<Case> &info)
    { return std::string(info.param.name); });

using Pal2rgbInternalsTags = Pal2rgbState;

/* A SHORT, RATIONAL or DOUBLE count which the function has no case for
 * copies nothing and reports nothing. */
TEST_F(Pal2rgbInternalsTags, OtherCountsCopyNothing)
{
    const struct
    {
        const char *name;
        uint16_t count;
        TIFFDataType type;
    } cases[] = {{"Threshholding", 3, TIFF_SHORT},
                 {"XResolution", 2, TIFF_RATIONAL},
                 {"StoNits", 2, TIFF_DOUBLE}};
    tifftest::GlobalDiagnostics diagnostics;
    for (const auto &each : cases)
    {
        SCOPED_TRACE(each.name);
        const TagValue what = named(each.name);
        const MemoryInput input("in.tif", {with(what)});
        const MemoryOutput output(1);
        pal2rgb_cpTag(input.get(), output.get(), what.tag, each.count,
                      each.type);
        EXPECT_EQ(tagText(output.get(), what), "");
    }
    EXPECT_TRUE(diagnostics.errors().empty());
    EXPECT_TRUE(diagnostics.warnings().empty());
}

/* The types which the function does not copy are each reported under the
 * input's name, with the tag. */
TEST_F(Pal2rgbInternalsTags, UnsupportedTypesAreReported)
{
    const TagValue what = named("Artist");
    for (const TIFFDataType type :
         {TIFF_NOTYPE, TIFF_BYTE, TIFF_SBYTE, TIFF_UNDEFINED, TIFF_SSHORT,
          TIFF_SLONG, TIFF_SRATIONAL, TIFF_FLOAT, TIFF_IFD, TIFF_LONG8,
          TIFF_SLONG8, TIFF_IFD8})
    {
        SCOPED_TRACE(static_cast<int>(type));
        tifftest::GlobalDiagnostics diagnostics;
        const MemoryInput input("in.tif", {with(what)});
        const MemoryOutput output(1);
        pal2rgb_cpTag(input.get(), output.get(), what.tag, 1, type);
        EXPECT_EQ(tagText(output.get(), what), "");
        ASSERT_EQ(diagnostics.errors().size(), 1U);
        EXPECT_TRUE(tifftest::isDiag(
            diagnostics.errors()[0], "in.tif",
            {"Data type " + std::to_string(type) + " is not supported",
             "tag 315 skipped."}));
    }
}

/* A count of 4 is for TransferFunction and the like, which have a table for
 * each of one or three planes.  The tool's table has no such entry. */
TEST_F(Pal2rgbInternalsTags, AFourPointerTagCopiesOneOrThreeTables)
{
    Image image = plain();
    image.entries = {
        arrayEntry(TIFFTAG_TRANSFERFUNCTION, TIFF_SHORT, tables())};
    const std::vector<uint32_t> values = tables();
    for (const uint16_t samples : {uint16_t{3}, uint16_t{1}})
    {
        SCOPED_TRACE(samples);
        const MemoryInput input("in.tif", {image});
        const MemoryOutput output(samples);
        pal2rgb_cpTag(input.get(), output.get(), TIFFTAG_TRANSFERFUNCTION, 4,
                      TIFF_SHORT);
        uint16_t *table[3] = {nullptr, nullptr, nullptr};
        ASSERT_EQ(TIFFGetField(output.get(), TIFFTAG_TRANSFERFUNCTION,
                               &table[0], &table[1], &table[2]),
                  1);
        for (size_t plane = 0; plane < samples; plane++)
        {
            ASSERT_NE(table[plane], nullptr);
            for (size_t i = 0; i < 256; i++)
            {
                EXPECT_EQ(table[plane][i], values[plane * 256 + i]) << i;
            }
        }
    }
}

/* An array of DOUBLE values.  No tag of the library's is one which the
 * function could copy with that count, so the test adds one of its own. */
TEST_F(Pal2rgbInternalsTags, ADoubleArrayIsCopied)
{
    constexpr uint32_t kTag = 65000;
    static char name[] = "TestDoubles";
    static const TIFFFieldInfo field[] = {
        {kTag, 3, 3, TIFF_DOUBLE, FIELD_CUSTOM, 1, 0, name}};
    const MemoryInput input("in.tif", {plain()});
    const MemoryOutput output(1);
    ASSERT_EQ(TIFFMergeFieldInfo(input.get(), field, 1), 0);
    ASSERT_EQ(TIFFMergeFieldInfo(output.get(), field, 1), 0);

    double *copied = nullptr;
    pal2rgb_cpTag(input.get(), output.get(), kTag, kAsTheTable, TIFF_DOUBLE);
    EXPECT_EQ(TIFFGetField(output.get(), kTag, &copied), 0);

    const double values[3] = {1.5, -2.0, 1024.25};
    ASSERT_EQ(TIFFSetField(input.get(), kTag, values), 1);
    pal2rgb_cpTag(input.get(), output.get(), kTag, kAsTheTable, TIFF_DOUBLE);
    ASSERT_EQ(TIFFGetField(output.get(), kTag, &copied), 1);
    ASSERT_NE(copied, nullptr);
    EXPECT_EQ(copied[0], 1.5);
    EXPECT_EQ(copied[1], -2.0);
    EXPECT_EQ(copied[2], 1024.25);
}

/* Whether the tool's table lists the tag @p what of copyableTags(). */
bool listed(const TagValue &what)
{
    return what.tag != TIFFTAG_EXTRASAMPLES &&
           what.tag != TIFFTAG_SMINSAMPLEVALUE &&
           what.tag != TIFFTAG_SMAXSAMPLEVALUE && what.tag != TIFFTAG_STONITS;
}

/* The whole table: every tag which it lists is copied, and no other.  The
 * input is a palette image, of one sample to a pixel, and the output has
 * three, as the tool's has.
 *
 * TODO(maintainer): cite the issue number once filed.  SampleFormat,
 * MinSampleValue and MaxSampleValue, which describe the input's indices, are
 * copied to the RGB output. */
TEST_F(Pal2rgbInternalsTags, TheTableCopiesItsTagsAndNoOthers)
{
    const std::vector<TagValue> all = copyableTags(1);
    Image image = paletteImage(4, 2, rampMap(1, 1, 1, 256), Bytes(8));
    const convertertool::Entry map = image.entries.front();
    image.entries = std::vector<convertertool::Entry>(all.size() + 1, map);
    std::transform(all.begin(), all.end(), image.entries.begin() + 1,
                   [](const TagValue &what) { return what.entry; });
    tifftest::GlobalDiagnostics diagnostics;
    const MemoryInput input("in.tif", {image});
    const MemoryOutput output(3);
    pal2rgb_cpTags(input.get(), output.get());
    for (const TagValue &what : all)
    {
        SCOPED_TRACE(what.name);
        EXPECT_EQ(tagText(input.get(), what), what.text);
        EXPECT_EQ(tagText(output.get(), what), listed(what) ? what.text : "");
    }
    /* The colour map is not in the table. */
    uint16_t *table[3] = {nullptr, nullptr, nullptr};
    EXPECT_EQ(TIFFGetField(output.get(), TIFFTAG_COLORMAP, &table[0], &table[1],
                           &table[2]),
              0);
    EXPECT_TRUE(diagnostics.errors().empty());
}

/* The value of the LONG tag @p tag of @p tif, or 0. */
uint32_t longTag(TIFF *tif, uint32_t tag)
{
    uint32_t value = 0;
    return TIFFGetField(tif, tag, &value) == 1 ? value : 0;
}

/* The value of the SHORT tag @p tag of @p tif, or 0. */
uint16_t shortTag(TIFF *tif, uint32_t tag)
{
    uint16_t value = 0;
    return TIFFGetField(tif, tag, &value) == 1 ? value : 0;
}

/* The table also has the tags which describe the image's layout, several of
 * which main() then sets again. */
TEST_F(Pal2rgbInternalsTags, TheTableCopiesTheLayout)
{
    Image image = rgbImage(6, 5, Bytes(90));
    image.rowsPerStrip = 3;
    image.entries = {shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB})};
    const MemoryInput input("in.tif", {image});
    const MemoryOutput output(3);
    pal2rgb_cpTags(input.get(), output.get());
    EXPECT_EQ(longTag(output.get(), TIFFTAG_IMAGEWIDTH), 6U);
    EXPECT_EQ(longTag(output.get(), TIFFTAG_IMAGELENGTH), 5U);
    EXPECT_EQ(shortTag(output.get(), TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(shortTag(output.get(), TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(shortTag(output.get(), TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(longTag(output.get(), TIFFTAG_ROWSPERSTRIP), 3U);
}

/* The library has the fax tags only of a file compressed for fax, and the
 * function copies Group3Options only for Group 3 and Group4Options only for
 * Group 4. */
TEST_F(Pal2rgbInternalsTags, FaxTagsFollowTheCompression)
{
    for (const uint16_t codec :
         {uint16_t{COMPRESSION_CCITTFAX3}, uint16_t{COMPRESSION_CCITTFAX4}})
    {
        if (!TIFFIsCODECConfigured(codec))
        {
            GTEST_SKIP() << "codec " << codec << " is not configured";
        }
        SCOPED_TRACE(codec);
        const bool group3 = codec == COMPRESSION_CCITTFAX3;
        const uint16_t tag =
            group3 ? TIFFTAG_GROUP3OPTIONS : TIFFTAG_GROUP4OPTIONS;
        const uint32_t options =
            group3 ? GROUP3OPT_2DENCODING : GROUP4OPT_UNCOMPRESSED;
        Image image = plain();
        image.entries = {
            shortEntry(TIFFTAG_COMPRESSION, {codec}), longEntry(tag, {options}),
            longEntry(TIFFTAG_BADFAXLINES, {4}),
            shortEntry(TIFFTAG_CLEANFAXDATA, {CLEANFAXDATA_REGENERATED}),
            longEntry(TIFFTAG_CONSECUTIVEBADFAXLINES, {2})};
        const MemoryInput input("in.tif", {image});
        const MemoryOutput output(1);
        pal2rgb_cpTags(input.get(), output.get());
        EXPECT_EQ(longTag(output.get(), tag), options);
        EXPECT_EQ(longTag(output.get(), TIFFTAG_BADFAXLINES), 4U);
        EXPECT_EQ(longTag(output.get(), TIFFTAG_CONSECUTIVEBADFAXLINES), 2U);
        EXPECT_EQ(shortTag(output.get(), TIFFTAG_CLEANFAXDATA),
                  CLEANFAXDATA_REGENERATED);
    }
}

TEST_F(Pal2rgbInternalsTags, AnInputWithoutTheTagsCopiesNothing)
{
    const MemoryInput input("in.tif", {plain()});
    const MemoryOutput output(3);
    pal2rgb_cpTags(input.get(), output.get());
    for (const TagValue &what : copyableTags())
    {
        EXPECT_EQ(tagText(output.get(), what), "") << what.name;
    }
}

} // namespace
