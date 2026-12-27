/*
 * In-process tests of tags.c of thumbnail: the copying of one tag of each
 * type and count, and of the whole table, between files held in memory.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "thumbnail_internals.h"
#include "tool_converter_tags.h"

using namespace thumbnailinternals;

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

class ThumbnailInternalsTag : public ThumbnailState,
                              public ::testing::WithParamInterface<Case>
{
};

TEST_P(ThumbnailInternalsTag, IsCopiedIfTheInputHasIt)
{
    const TagValue what = named(GetParam().name);
    tifftest::GlobalDiagnostics diagnostics;

    const MemoryInput input("in.tif", {with(what)});
    const MemoryOutput output(1);
    thumbnail_cpTag(input.get(), output.get(), what.tag, GetParam().count,
                    GetParam().type);
    EXPECT_EQ(tagText(output.get(), what), what.text);

    const MemoryInput without("in.tif", {plain()});
    const MemoryOutput untouched(1);
    thumbnail_cpTag(without.get(), untouched.get(), what.tag, GetParam().count,
                    GetParam().type);
    EXPECT_EQ(tagText(untouched.get(), what), "");

    EXPECT_TRUE(diagnostics.errors().empty());
    EXPECT_TRUE(diagnostics.warnings().empty());
}

INSTANTIATE_TEST_SUITE_P(
    Types, ThumbnailInternalsTag,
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

using ThumbnailInternalsTags = ThumbnailState;

/* A SHORT, RATIONAL or DOUBLE count which the function has no case for
 * copies nothing and reports nothing. */
TEST_F(ThumbnailInternalsTags, OtherCountsCopyNothing)
{
    const Case cases[] = {{"Threshholding", 3, TIFF_SHORT},
                          {"XResolution", 2, TIFF_RATIONAL},
                          {"StoNits", 2, TIFF_DOUBLE}};
    tifftest::GlobalDiagnostics diagnostics;
    for (const Case &each : cases)
    {
        SCOPED_TRACE(each.name);
        const TagValue what = named(each.name);
        const MemoryInput input("in.tif", {with(what)});
        const MemoryOutput output(1);
        thumbnail_cpTag(input.get(), output.get(), what.tag, each.count,
                        each.type);
        EXPECT_EQ(tagText(output.get(), what), "");
    }
    EXPECT_TRUE(diagnostics.errors().empty());
    EXPECT_TRUE(diagnostics.warnings().empty());
}

/* The types which the function does not copy are each reported under the
 * input's name, with the tag. */
TEST_F(ThumbnailInternalsTags, UnsupportedTypesAreReported)
{
    const TagValue what = named("Artist");
    for (const TIFFDataType type :
         {TIFF_NOTYPE, TIFF_BYTE, TIFF_SBYTE, TIFF_UNDEFINED, TIFF_SSHORT,
          TIFF_SLONG, TIFF_SRATIONAL, TIFF_FLOAT, TIFF_IFD})
    {
        SCOPED_TRACE(static_cast<int>(type));
        tifftest::GlobalDiagnostics diagnostics;
        const MemoryInput input("in.tif", {with(what)});
        const MemoryOutput output(1);
        thumbnail_cpTag(input.get(), output.get(), what.tag, 1, type);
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
TEST_F(ThumbnailInternalsTags, AFourPointerTagCopiesOneOrThreeTables)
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
        thumbnail_cpTag(input.get(), output.get(), TIFFTAG_TRANSFERFUNCTION, 4,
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

/* A tag of the test's own, of one value or, if @p count is 3, of three. */
void addField(TIFF *in, TIFF *out, uint32_t tag, TIFFDataType type, short count)
{
    static char name[] = "TestValue";
    const TIFFFieldInfo field = {tag,          count, count, type,
                                 FIELD_CUSTOM, 1,     0,     name};
    ASSERT_EQ(TIFFMergeFieldInfo(in, &field, 1), 0);
    ASSERT_EQ(TIFFMergeFieldInfo(out, &field, 1), 0);
}

/* The library keeps the pointer to what it was given by TIFFMergeFieldInfo(),
 * so each test uses a tag number of its own and a static description. */

/* Copy the single value @p value of a tag of @p type, which no table entry
 * has, and check that it is in the output, and that nothing is copied from an
 * input which lacks it. */
template <class T> void expectCopied(uint32_t tag, TIFFDataType type, T value)
{
    MemoryInput input("in.tif", {plain()});
    const MemoryOutput output(1);
    addField(input.get(), output.get(), tag, type, 1);
    T copied{};
    thumbnail_cpTag(input.get(), output.get(), static_cast<uint16_t>(tag), 1,
                    type);
    EXPECT_EQ(TIFFGetField(output.get(), tag, &copied), 0);
    ASSERT_EQ(TIFFSetField(input.get(), tag, value), 1)
        << testing::PrintToString(input.library().errors());
    thumbnail_cpTag(input.get(), output.get(), static_cast<uint16_t>(tag), 1,
                    type);
    ASSERT_EQ(TIFFGetField(output.get(), tag, &copied), 1);
    EXPECT_EQ(copied, value);
}

/* The types which only custom tags would have: the tool's table has none.
 * The files are ClassicTIFF, so the values fit in 32 bits. */
TEST_F(ThumbnailInternalsTags, ValuesOfTheWideTypesAreCopied)
{
    tifftest::GlobalDiagnostics diagnostics;
    expectCopied<uint64_t>(65001, TIFF_LONG8, 0x89ABCDEFULL);
    expectCopied<int64_t>(65002, TIFF_SLONG8, -0x12345678LL);
    expectCopied<uint64_t>(65003, TIFF_IFD8, 0x80000000ULL);
    expectCopied<double>(65004, TIFF_DOUBLE, -2.5);
    EXPECT_TRUE(diagnostics.errors().empty());
}

TEST_F(ThumbnailInternalsTags, ADoubleArrayIsCopied)
{
    constexpr uint32_t kTag = 65005;
    const MemoryInput input("in.tif", {plain()});
    const MemoryOutput output(1);
    addField(input.get(), output.get(), kTag, TIFF_DOUBLE, 3);

    double *copied = nullptr;
    thumbnail_cpTag(input.get(), output.get(), kTag, kAsTheTable, TIFF_DOUBLE);
    EXPECT_EQ(TIFFGetField(output.get(), kTag, &copied), 0);

    const double values[3] = {1.5, -2.0, 1024.25};
    ASSERT_EQ(TIFFSetField(input.get(), kTag, values), 1);
    thumbnail_cpTag(input.get(), output.get(), kTag, kAsTheTable, TIFF_DOUBLE);
    ASSERT_EQ(TIFFGetField(output.get(), kTag, &copied), 1);
    ASSERT_NE(copied, nullptr);
    EXPECT_EQ(copied[0], 1.5);
    EXPECT_EQ(copied[1], -2.0);
    EXPECT_EQ(copied[2], 1024.25);
}

/* Whether the tool's table lists the tag called @p name. */
bool listed(const std::string &name)
{
    const std::vector<std::string> &names = copiedTags();
    return std::find(names.begin(), names.end(), name) != names.end();
}

/* The whole table: every tag which it lists is copied, and no other. */
TEST_F(ThumbnailInternalsTags, TheTableCopiesItsTagsAndNoOthers)
{
    const std::vector<TagValue> all = copyableTags(1);
    Image image = greyImage(4, 2, Bytes(8));
    image.entries = std::vector<Entry>(all.size());
    std::transform(all.begin(), all.end(), image.entries.begin(),
                   [](const TagValue &what) { return what.entry; });
    tifftest::GlobalDiagnostics diagnostics;
    MemoryInput input("in.tif", {image});
    const MemoryOutput output;
    thumbnail_cpTags(input.get(), output.get());
    for (const TagValue &what : all)
    {
        SCOPED_TRACE(what.name);
        EXPECT_EQ(tagText(input.get(), what), what.text);
        EXPECT_EQ(tagText(output.get(), what),
                  listed(what.name) ? what.text : "");
    }
    EXPECT_EQ(tag32(output.get(), TIFFTAG_IMAGEWIDTH), 4U);
    EXPECT_EQ(tag32(output.get(), TIFFTAG_IMAGELENGTH), 2U);
    EXPECT_EQ(tag32(output.get(), TIFFTAG_ROWSPERSTRIP), 2U);
    EXPECT_EQ(tag16(output.get(), TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(tag16(output.get(), TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(tag16(output.get(), TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(tag16(output.get(), TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    EXPECT_TRUE(diagnostics.errors().empty());
}

/* Group3Options is copied only from a CCITT group 3 input, and Group4Options
 * only from a group 4 one; asking a different codec for either would be an
 * error. */
TEST_F(ThumbnailInternalsTags, TheFaxOptionsFollowTheCompression)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
    {
        GTEST_SKIP() << "CCITT support is not configured";
    }
    for (const uint16_t compression :
         {uint16_t{COMPRESSION_CCITTFAX3}, uint16_t{COMPRESSION_CCITTFAX4},
          uint16_t{COMPRESSION_NONE}})
    {
        SCOPED_TRACE(compression);
        Image image = bilevel(8, 2, scatter(8, 2));
        const Entry scheme = shortEntry(TIFFTAG_COMPRESSION, {compression});
        image.entries =
            compression == COMPRESSION_NONE
                ? std::vector<Entry>{scheme}
                : std::vector<Entry>{
                      scheme, longEntry(compression == COMPRESSION_CCITTFAX3
                                            ? TIFFTAG_GROUP3OPTIONS
                                            : TIFFTAG_GROUP4OPTIONS,
                                        {0})};
        tifftest::GlobalDiagnostics diagnostics;
        const MemoryInput input("in.tif", {image});
        const MemoryOutput output;
        thumbnail_cpTags(input.get(), output.get());
        uint32_t options = 7;
        EXPECT_EQ(TIFFGetField(output.get(), TIFFTAG_GROUP3OPTIONS, &options),
                  compression == COMPRESSION_CCITTFAX3 ? 1 : 0);
        EXPECT_EQ(TIFFGetField(output.get(), TIFFTAG_GROUP4OPTIONS, &options),
                  compression == COMPRESSION_CCITTFAX4 ? 1 : 0);
        EXPECT_TRUE(diagnostics.errors().empty());
    }
}

} // namespace
