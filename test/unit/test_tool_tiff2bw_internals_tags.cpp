/*
 * In-process tests of tools/tiff2bw/tags.c: the copying of one tag of each
 * type, and of the whole table, between files held in memory.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2bw_internals.h"
#include "tiff_test_support.h"
#include "tool_converter_internals.h"
#include "tool_converter_readback.h"

using convertertool::arrayEntry;
using convertertool::Bytes;
using convertertool::copyableTags;
using convertertool::Image;
using convertertool::MemoryInput;
using convertertool::MemoryOutput;
using convertertool::rgbImage;
using convertertool::tagText;
using convertertool::TagValue;
using tiff2bwinternals::Tiff2bwState;

namespace
{

constexpr uint16_t kAsTheTable = static_cast<uint16_t>(-1);

/* A 4 by 2 RGB image. */
Image plain() { return rgbImage(4, 2, Bytes(24)); }

/* The tag of copyableTags() called @p name. */
TagValue named(const std::string &name)
{
    for (const TagValue &what : copyableTags())
    {
        if (name == what.name)
        {
            return what;
        }
    }
    ADD_FAILURE() << "no tag " << name;
    return copyableTags().front();
}

/* plain() with the tag @p what. */
Image with(const TagValue &what)
{
    Image image = plain();
    image.entries = {what.entry};
    return image;
}

/* One tag, and the count and type with which the tool copies it. */
struct Case
{
    const char *name;
    uint16_t count;
    TIFFDataType type;
};

/* GoogleTest prints a parameter with this. */
void PrintTo(const Case &what, std::ostream *out) { *out << what.name; }

class Tiff2bwInternalsTag : public Tiff2bwState,
                            public ::testing::WithParamInterface<Case>
{
};

TEST_P(Tiff2bwInternalsTag, IsCopiedIfTheInputHasIt)
{
    const TagValue what = named(GetParam().name);
    tifftest::GlobalDiagnostics diagnostics;

    const MemoryInput input("in.tif", {with(what)});
    const MemoryOutput output(1);
    tiff2bw_cpTag(input.get(), output.get(), what.tag, GetParam().count,
                  GetParam().type);
    EXPECT_EQ(tagText(output.get(), what), what.text);

    const MemoryInput without("in.tif", {plain()});
    const MemoryOutput untouched(1);
    tiff2bw_cpTag(without.get(), untouched.get(), what.tag, GetParam().count,
                  GetParam().type);
    EXPECT_EQ(tagText(untouched.get(), what), "");

    EXPECT_TRUE(diagnostics.errors().empty());
    EXPECT_TRUE(diagnostics.warnings().empty());
}

INSTANTIATE_TEST_SUITE_P(
    Types, Tiff2bwInternalsTag,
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

using Tiff2bwInternalsTags = Tiff2bwState;

/* A SHORT, RATIONAL or DOUBLE count which the function has no case for
 * copies nothing and reports nothing. */
TEST_F(Tiff2bwInternalsTags, OtherCountsCopyNothing)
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
        tiff2bw_cpTag(input.get(), output.get(), what.tag, each.count,
                      each.type);
        EXPECT_EQ(tagText(output.get(), what), "");
    }
    EXPECT_TRUE(diagnostics.errors().empty());
    EXPECT_TRUE(diagnostics.warnings().empty());
}

/* The types which the function does not copy are each reported under the
 * input's name, with the tag. */
TEST_F(Tiff2bwInternalsTags, UnsupportedTypesAreReported)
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
        tiff2bw_cpTag(input.get(), output.get(), what.tag, 1, type);
        EXPECT_EQ(tagText(output.get(), what), "");
        ASSERT_EQ(diagnostics.errors().size(), 1U);
        EXPECT_TRUE(tifftest::isDiag(
            diagnostics.errors()[0], "in.tif",
            {"Data type " + std::to_string(type) + " is not supported",
             "tag 315 skipped."}));
    }
}

/* Three tables of 256 entries, one after another. */
std::vector<uint32_t> tables()
{
    std::vector<uint32_t> values(768);
    for (size_t i = 0; i < values.size(); i++)
    {
        values[i] = static_cast<uint32_t>(i * 80);
    }
    return values;
}

/* A count of 4 is for TransferFunction and the like, which have a table for
 * each of one or three planes.  The tool's table has no such entry. */
TEST_F(Tiff2bwInternalsTags, AFourPointerTagCopiesOneOrThreeTables)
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
        tiff2bw_cpTag(input.get(), output.get(), TIFFTAG_TRANSFERFUNCTION, 4,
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
TEST_F(Tiff2bwInternalsTags, ADoubleArrayIsCopied)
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
    tiff2bw_cpTag(input.get(), output.get(), kTag, kAsTheTable, TIFF_DOUBLE);
    EXPECT_EQ(TIFFGetField(output.get(), kTag, &copied), 0);

    const double values[3] = {1.5, -2.0, 1024.25};
    ASSERT_EQ(TIFFSetField(input.get(), kTag, values), 1);
    tiff2bw_cpTag(input.get(), output.get(), kTag, kAsTheTable, TIFF_DOUBLE);
    ASSERT_EQ(TIFFGetField(output.get(), kTag, &copied), 1);
    ASSERT_NE(copied, nullptr);
    EXPECT_EQ(copied[0], 1.5);
    EXPECT_EQ(copied[1], -2.0);
    EXPECT_EQ(copied[2], 1024.25);
}

/* Whether the tool's table lists the tag @p what of copyableTags(). */
bool listed(const TagValue &what)
{
    return what.tag != TIFFTAG_ORIENTATION && what.tag != TIFFTAG_PAGENUMBER;
}

/* The whole table: every tag which it lists is copied, and no other.  The
 * output has one sample to a pixel, as the tool's has.
 *
 * TODO(maintainer): cite the issue number once filed.  Orientation is not
 * copied, and the input's ExtraSamples is, so that the output's only sample
 * is declared an extra one. */
TEST_F(Tiff2bwInternalsTags, TheTableCopiesItsTagsAndNoOthers)
{
    const std::vector<TagValue> all = copyableTags();
    Image image = plain();
    image.entries = std::vector<convertertool::Entry>(all.size());
    std::transform(all.begin(), all.end(), image.entries.begin(),
                   [](const TagValue &what) { return what.entry; });
    tifftest::GlobalDiagnostics diagnostics;
    const MemoryInput input("in.tif", {image});
    const MemoryOutput output(1);
    tiff2bw_cpTags(input.get(), output.get());
    for (const TagValue &what : all)
    {
        SCOPED_TRACE(what.name);
        EXPECT_EQ(tagText(input.get(), what), what.text);
        EXPECT_EQ(tagText(output.get(), what), listed(what) ? what.text : "");
    }
    EXPECT_TRUE(diagnostics.errors().empty());
}

TEST_F(Tiff2bwInternalsTags, AnInputWithoutTheTagsCopiesNothing)
{
    const MemoryInput input("in.tif", {plain()});
    const MemoryOutput output(1);
    tiff2bw_cpTags(input.get(), output.get());
    for (const TagValue &what : copyableTags())
    {
        EXPECT_EQ(tagText(output.get(), what), "") << what.name;
    }
}

} // namespace
