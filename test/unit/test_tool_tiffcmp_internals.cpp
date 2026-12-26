/*
 * In-process tests of the tiffcmp modules (tools/tiffcmp/), linked against
 * the tool_tiffcmp library.  This file checks the reset of the tool's
 * variables, and tests options.c and tags.c; diff.c and compare.c are tested
 * in test_tool_tiffcmp_internals_<module>.cpp.  The command-line behaviour
 * is tested by test_tool_tiffcmp*.cpp, which run the program.
 *
 * main() is not in the library: its option loop and its walk of the
 * directories are tested only by running the program.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "tiffcmp_internals.h"
#include "tool_state_scan.h"

using tiffcmpinternals::capture;
using tiffcmpinternals::Image;
using tiffcmpinternals::Inputs;
using tiffcmpinternals::Output;
using tiffcmpinternals::TiffcmpState;
using tiffcmptool::arrayEntry;
using tiffcmptool::asciiEntry;
using tiffcmptool::longEntry;
using tiffcmptool::rationalEntry;
using tiffcmptool::shortEntry;
using toolstate::definedVariable;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

/* Each variable as it was when the program started: constant-initialised
 * variables have their values before any dynamic initialisation. */
struct Snapshot
{
#define TIFFCMP_MEMBER(name, value) decltype(name) member_##name = name;
    TIFFCMP_STATE(TIFFCMP_MEMBER)
#undef TIFFCMP_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFFCMP_NAME(name, value) #name,
        TIFFCMP_STATE(TIFFCMP_NAME)
#undef TIFFCMP_NAME
    };
}

TEST(TiffcmpInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFFCMP_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFFCMP_STATE(TIFFCMP_CHECK)
#undef TIFFCMP_CHECK
}

/* A variable added to the tool must be added to TIFFCMP_STATE, or it would
 * carry over from one test to the next. */
TEST(TiffcmpInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFFCMP_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffcmp.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    std::set<std::string> found;
    size_t modules = 0;
    /* Every module of the library: all the C files but main.c. */
    for (const auto &entry : std::filesystem::directory_iterator(dir))
    {
        const std::filesystem::path &path = entry.path();
        if (path.extension() != ".c" || path.filename() == "main.c")
        {
            continue;
        }
        modules++;
        std::ifstream source(path);
        ASSERT_TRUE(source) << path;
        std::string line;
        while (std::getline(source, line))
        {
            const std::string name = definedVariable(line);
            if (!name.empty())
            {
                found.insert(name);
            }
        }
    }
    ASSERT_GT(modules, 0U) << dir;
    EXPECT_EQ(found, listedVariables());
}

/* Every variable which the header declares is in the list too. */
TEST(TiffcmpInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFFCMP_SOURCE_DIR;
    std::ifstream header(dir + "/tiffcmp.h");
    if (!header)
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    std::set<std::string> declared;
    std::string line;
    while (std::getline(header, line))
    {
        const size_t at = line.find("extern ");
        if (at == std::string::npos || line.find(';') == std::string::npos)
        {
            continue;
        }
        const std::string name =
            definedVariable(line.substr(at + std::string("extern ").size()));
        ASSERT_FALSE(name.empty()) << line;
        declared.insert(name);
    }
    EXPECT_EQ(declared, listedVariables());
}

/* -------------------------------------------------------------------- */
/* tags.c: each routine on two files which are equal, which differ, and   */
/* of which one or neither has the tag                                    */

using TiffcmpInternalsTags = TiffcmpState;

using Check = int (*)(TIFF *, TIFF *, int, const char *);

/* What one call of a routine did. */
struct Result
{
    int value;
    int differences;
    std::string out;
    std::string err;
};

Result check(Check routine, uint32_t tag, const Image &first,
             const Image &second)
{
    const Inputs files({first}, {second});
    tiffcmp_differences = 0;
    int value = -2;
    const Output output = capture(
        [&]
        {
            value = routine(files.a.get(), files.b.get(), static_cast<int>(tag),
                            "Name");
        });
    return {value, tiffcmp_differences, output.out, output.err};
}

/* Run the four presence cases, and the equal and differing values. */
void expectTag(Check routine, uint32_t tag, const Image &one,
               const Image &other, const Image &without,
               const std::string &difference)
{
    const auto expect = [&](const Image &first, const Image &second, int value,
                            const std::string &out)
    {
        const Result result = check(routine, tag, first, second);
        EXPECT_EQ(result.value, value);
        EXPECT_EQ(result.out, out);
        EXPECT_EQ(result.err, "");
        EXPECT_EQ(result.differences, out.empty() ? 0 : 1);
    };
    expect(one, one, 1, "");
    expect(one, other, 0, difference);
    expect(one, without, 0, "Name tag appears only in a.tif\n");
    expect(without, one, 0, "Name tag appears only in b.tif\n");
    expect(without, without, 1, "");
}

/* An image with @p entry added. */
Image with(const tiffcmptool::Entry &entry)
{
    Image image;
    image.entries = {entry};
    return image;
}

TEST_F(TiffcmpInternalsTags, ShortTag)
{
    expectTag(tiffcmp_CheckShortTag, TIFFTAG_ORIENTATION,
              with(shortEntry(TIFFTAG_ORIENTATION, {1})),
              with(shortEntry(TIFFTAG_ORIENTATION, {3})), Image{},
              "Name: 1 3\n");
}

TEST_F(TiffcmpInternalsTags, TwoShortTag)
{
    const Image one = with(shortEntry(TIFFTAG_PAGENUMBER, {1, 2}));
    expectTag(tiffcmp_CheckShort2Tag, TIFFTAG_PAGENUMBER, one,
              with(shortEntry(TIFFTAG_PAGENUMBER, {3, 2})), Image{},
              "Name: <1,2> <3,2>\n");
    /* The second value counts too. */
    const Result result = check(tiffcmp_CheckShort2Tag, TIFFTAG_PAGENUMBER, one,
                                with(shortEntry(TIFFTAG_PAGENUMBER, {1, 4})));
    EXPECT_EQ(result.value, 0);
    EXPECT_EQ(result.out, "Name: <1,2> <1,4>\n");
}

/* A three-sample image whose ExtraSamples are @p values. */
Image extraSamples(const std::vector<uint32_t> &values)
{
    Image image;
    image.samples = 3;
    image.photometric = PHOTOMETRIC_RGB;
    image.entries = {arrayEntry(TIFFTAG_EXTRASAMPLES, TIFF_SHORT, values)};
    return image;
}

TEST_F(TiffcmpInternalsTags, ShortArrayTag)
{
    Image without;
    without.samples = 3;
    without.photometric = PHOTOMETRIC_RGB;
    expectTag(tiffcmp_CheckShortArrayTag, TIFFTAG_EXTRASAMPLES,
              extraSamples({1, 2}), extraSamples({2, 2}), without,
              "Name: value mismatch, <2:1,2> and <2: 2,2>\n");
    const Result result =
        check(tiffcmp_CheckShortArrayTag, TIFFTAG_EXTRASAMPLES,
              extraSamples({1}), extraSamples({1, 2}));
    EXPECT_EQ(result.value, 0);
    EXPECT_EQ(result.out, "Name: 1 items in a.tif, 2 items in b.tif\n");
    EXPECT_EQ(result.differences, 1);
}

TEST_F(TiffcmpInternalsTags, LongTag)
{
    expectTag(tiffcmp_CheckLongTag, TIFFTAG_SUBFILETYPE,
              with(longEntry(TIFFTAG_SUBFILETYPE, {1})),
              with(longEntry(TIFFTAG_SUBFILETYPE, {2})), Image{},
              "Name: 1 2\n");
    /* A value which needs more than 16 bits. */
    const Result result =
        check(tiffcmp_CheckLongTag, TIFFTAG_IMAGELENGTH, Image{},
              with(longEntry(TIFFTAG_IMAGELENGTH, {70000})));
    EXPECT_EQ(result.value, 0);
    EXPECT_EQ(result.out, "Name: 2 70000\n");
}

TEST_F(TiffcmpInternalsTags, FloatTag)
{
    expectTag(tiffcmp_CheckFloatTag, TIFFTAG_XRESOLUTION,
              with(rationalEntry(TIFFTAG_XRESOLUTION, 72)),
              with(rationalEntry(TIFFTAG_XRESOLUTION, 145, 2)), Image{},
              "Name: 72 72.5\n");
}

TEST_F(TiffcmpInternalsTags, StringTag)
{
    expectTag(tiffcmp_CheckStringTag, TIFFTAG_ARTIST,
              with(asciiEntry(TIFFTAG_ARTIST, "me")),
              with(asciiEntry(TIFFTAG_ARTIST, "you")), Image{},
              "Name: \"me\" \"you\"\n");
}

/* Two differing tags, in the order in which the tool compares them. */
Image tagged(uint16_t orientation, const std::string &artist)
{
    Image image;
    image.entries = {shortEntry(TIFFTAG_ORIENTATION, {orientation}),
                     asciiEntry(TIFFTAG_ARTIST, artist)};
    return image;
}

TEST_F(TiffcmpInternalsTags, EqualDirectoriesPass)
{
    const Inputs files({tagged(1, "me")}, {tagged(1, "me")});
    int value = -1;
    const Output output =
        capture([&] { value = tiffcmp_cmptags(files.a.get(), files.b.get()); });
    EXPECT_EQ(value, 1);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(tiffcmp_differences, 0);
}

TEST_F(TiffcmpInternalsTags, StopsAtTheFirstDifferingTag)
{
    const Inputs files({tagged(1, "me")}, {tagged(3, "you")});
    int value = -1;
    const Output output =
        capture([&] { value = tiffcmp_cmptags(files.a.get(), files.b.get()); });
    EXPECT_EQ(value, 0);
    EXPECT_EQ(output.out, "Orientation: 1 3\n");
    EXPECT_EQ(tiffcmp_differences, 1);
}

TEST_F(TiffcmpInternalsTags, WithoutStopListsEveryTagAndPasses)
{
    tiffcmp_stoponfirsttag = 0;
    const Inputs files({tagged(1, "me")}, {tagged(3, "you")});
    int value = -1;
    const Output output =
        capture([&] { value = tiffcmp_cmptags(files.a.get(), files.b.get()); });
    EXPECT_EQ(value, 1);
    EXPECT_EQ(output.out, "Orientation: 1 3\nArtist: \"me\" \"you\"\n");
    EXPECT_EQ(tiffcmp_differences, 1);
}

/* Group3Options and Group4Options are compared only where both files use
 * the codec. */
TEST_F(TiffcmpInternalsTags, CodecOptionsNeedTheCodecInBothFiles)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
    {
        GTEST_SKIP() << "CCITT Group 3 is not configured";
    }
    const auto fax = [](uint32_t options)
    {
        Image image;
        image.bits = 1;
        image.entries = {
            shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_CCITTFAX3}),
            longEntry(TIFFTAG_GROUP3OPTIONS, {options})};
        return image;
    };
    const Inputs files({fax(0)}, {fax(1)});
    int value = -1;
    const Output output =
        capture([&] { value = tiffcmp_cmptags(files.a.get(), files.b.get()); });
    EXPECT_EQ(value, 0);
    EXPECT_EQ(output.out, "Group3Options: 0 1\n");

    /* In one file only, the options of the codec are not compared.  With
     * every tag listed, only Compression differs, in either order. */
    tiffcmp_stoponfirsttag = 0;
    Image plain;
    plain.bits = 1;
    for (const bool faxFirst : {true, false})
    {
        const Inputs one({faxFirst ? fax(1) : plain},
                         {faxFirst ? plain : fax(1)});
        const Output listed =
            capture([&] { value = tiffcmp_cmptags(one.a.get(), one.b.get()); });
        EXPECT_EQ(listed.out,
                  faxFirst ? "Compression: 3 1\n" : "Compression: 1 3\n");
    }
}

/* -------------------------------------------------------------------- */
/* options.c                                                              */

#ifdef GTEST_HAS_DEATH_TEST

using TiffcmpInternalsDeathTest = TiffcmpState;

TEST_F(TiffcmpInternalsDeathTest, TheUsageTextExitsWithTheStatusGiven)
{
    /* The text starts with the library's version, whose first line proves
     * that the usage function wrote it.  The command-line tests compare the
     * whole text. */
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffcmp_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

/* The last difference asked for ends the program. */
TEST_F(TiffcmpInternalsDeathTest, TheLastDifferenceAskedForExits)
{
    EXPECT_EXIT(
        {
            tiffcmp_stopondiff = 2;
            tiffcmp_NoteDataDifference();
            std::fputs("calling\n", stderr);
            tiffcmp_NoteDataDifference();
            std::exit(3);
        },
        ::testing::ExitedWithCode(1), "calling\n");
}

/* With the default of one, the first data difference ends the comparison. */
TEST_F(TiffcmpInternalsDeathTest, TheFirstDataDifferenceEndsTheComparison)
{
    EXPECT_EXIT(
        {
            Image changed;
            changed.data = tiffcmptool::Bytes(8, 1);
            const Inputs files({Image{}}, {changed});
            std::fputs("calling\n", stderr);
            tiffcmp_tiffcmp(files.a.get(), files.b.get());
            std::exit(3);
        },
        ::testing::ExitedWithCode(1), "calling\n");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
