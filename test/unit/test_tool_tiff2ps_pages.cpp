/*
 * Tests of the pages of tiff2ps (tools/tiff2ps.c): an image split over pages
 * by -H, -W and -L, the directories which -a, -s, -d and -o choose, several
 * files in one run, and what one image or file leaves behind for the next.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using tiff2psinputs::greyAt;
using tiff2psinputs::tall;
using tiff2psinputs::wide;
using tiff2psinputs::withUnit;

/* The pages of wide() converted with @p options, which must succeed, have the
 * BoundingBox @p box and the placements @p expected. */
testing::AssertionResult split(const std::vector<std::string> &options,
                               const char *box,
                               const std::vector<std::vector<Step>> &expected)
{
    Files files;
    const ToolResult result = tiff2ps(options, {files.write({wide()})});
    if (result.exitCode != 0 || !result.errors.empty())
    {
        return testing::AssertionFailure() << result.errors;
    }
    if (value(result.output, "BoundingBox") != box)
    {
        return testing::AssertionFailure()
               << "BoundingBox " << value(result.output, "BoundingBox")
               << ", expected " << box;
    }
    return placed(result.output, expected);
}

/* A page of a split image. */
std::vector<Step> at(double x, double y, double width = 144, double height = 72)
{
    return {translate(x, y), scale(width, height)};
}

/* A page of a split image turned by 90 degrees. */
std::vector<Step> turned(double x, double y, double width = 72,
                         double height = 144, double angle = 90)
{
    return {translate(x, y), scale(width, height),
            translate(angle == 90 ? 1 : 0, angle == 90 ? 0 : 1), rotate(angle)};
}

/* -------------------------------- -H ---------------------------------- */

/* The pages have the height of -H, from the top of the image down. */
TEST(Tiff2PsSplit, HeightCutsTheImageIntoPages)
{
    EXPECT_TRUE(split({"-H", "0.5"}, "0 0 144 36", {at(0, -36), at(0, 0)}));
    Files files;
    const std::string output =
        outputOf(tiff2ps({"-H", "0.5"}, {files.write({wide()})}));
    EXPECT_EQ(values(output, "Page"), (std::vector<std::string>{"1 1", "2 2"}));
}

TEST(Tiff2PsSplit, HeightOfTheImageOrMoreIsOnePage)
{
    EXPECT_TRUE(split({"-H", "1"}, "0 0 144 72", {at(0, 0)}));
    EXPECT_TRUE(split({"-H", "2"}, "0 0 144 144", {at(0, 72)}));
}

TEST(Tiff2PsSplit, HeightLessThanARow)
{
    /* A row is 1 point, a page 0.072 points. */
    Files files;
    const std::string output =
        outputOf(tiff2ps({"-H", "0.001"}, {files.write({greyAt(1, 1)})}));
    const std::vector<pstool::Page> pages = pagesOf(output);
    ASSERT_EQ(pages.size(), 14U);
    EXPECT_TRUE(
        sameSteps(stepsOf(setupOf(pages.front().body)), at(0, -0.928, 1, 1)));
    EXPECT_TRUE(
        sameSteps(stepsOf(setupOf(pages.back().body)), at(0, 0.008, 1, 1)));
}

TEST(Tiff2PsSplit, HeightWithRotation)
{
    EXPECT_TRUE(split(
        {"-H", "0.5", "-r", "180"}, "0 0 144 36",
        {{translate(0, -36), scale(144, 72), translate(1, 1), rotate(180)},
         {translate(0, 0), scale(144, 72), translate(1, 1), rotate(180)}}));
    EXPECT_TRUE(
        split({"-H", "0.5", "-r", "90"}, "0 0 72 36",
              {turned(0, -108), turned(0, -72), turned(0, -36), turned(0, 0)}));
    EXPECT_TRUE(
        split({"-H", "0.5", "-r", "270"}, "0 0 72 36",
              {turned(0, -108, 72, 144, 270), turned(0, -72, 72, 144, 270),
               turned(0, -36, 72, 144, 270), turned(0, 0, 72, 144, 270)}));
    EXPECT_TRUE(split({"-H", "3", "-r", "90"}, "0 0 72 216", {turned(0, 72)}));
    EXPECT_TRUE(split({"-H", "3", "-w", "0.5", "-r", "90"}, "0 0 36 216",
                      {turned(0, 72, 36, 72)}));
}

/* -L repeats a part of each page on the next; the width is stretched by the
 * same length, so the aspect of the image is lost.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsSplit, OverlapStretchesTheWidth)
{
    EXPECT_TRUE(split(
        {"-H", "0.5", "-L", "0.25"}, "0 0 144 36",
        {at(0, -36, 162), at(0, -18, 162), at(0, 0, 162), at(0, 18, 162)}));
    /* a negative overlap narrows the image */
    EXPECT_TRUE(
        split({"-H", "0.5", "-L", "-0.5"}, "0 0 144 36", {at(0, -36, 108)}));
}

TEST(Tiff2PsSplit, OverlapAloneDoesNothing)
{
    EXPECT_TRUE(split({"-L", "0.5"}, "0 0 144 72", {{scale(144, 72)}}));
}

/* With -c the offsets of the pages are halved, so that the pages do not show
 * the parts of the image which follow one another.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsSplit, CentringHalvesTheOffsetsOfTheSplitPages)
{
    EXPECT_TRUE(
        split({"-c", "-H", "0.5"}, "0 0 144 36", {at(0, -18), at(0, 0)}));
    EXPECT_TRUE(
        split({"-c", "-H", "0.5", "-r", "90"}, "0 0 72 36",
              {turned(0, -54), turned(0, -36), turned(0, -18), turned(0, 0)}));
    EXPECT_TRUE(split({"-c", "-H", "2"}, "0 0 144 144", {at(0, 36)}));
}

/* With -w or -h the image is scaled by the ratio of the viewport to the
 * page, and placed by its size before the scaling: it lands outside the
 * page.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsSplit, HeightWithAPageSizePlacesTheImageOffThePage)
{
    EXPECT_TRUE(split({"-H", "0.5", "-h", "2", "-w", "2"}, "0 0 144 144",
                      {at(0, -36, 36, 18)}));
    EXPECT_TRUE(
        split({"-H", "0.5", "-w", "1"}, "0 0 72 36", {at(0, -36, 72, 36)}));
    EXPECT_TRUE(split({"-H", "0.5", "-w", "0.5", "-r", "90"}, "0 0 36 36",
                      {turned(0, -108, 18, 36)}));
    EXPECT_TRUE(
        split({"-H", "0.5", "-w", "2"}, "0 0 144 36", {at(0, -36, 72, 36)}));
    EXPECT_TRUE(split({"-H", "0.5", "-w", "1", "-r", "90"}, "0 0 72 36",
                      {turned(0, -108, 18, 36)}));
}

/* A page width narrower than the image cuts it across as well. */
TEST(Tiff2PsSplit, HeightWithAPageWidthCutsAcross)
{
    EXPECT_TRUE(
        split({"-H", "2", "-w", "1"}, "0 0 72 144", {at(0, 72), at(-72, 72)}));
}

/* -h smaller than -H is the height of the viewport. */
TEST(Tiff2PsSplit, PageHeightBelowTheSplitHeight)
{
    EXPECT_TRUE(split({"-H", "2", "-h", "1"}, "0 0 144 72", {at(0, 0)}));
}

/* -------------------------------- -W ---------------------------------- */

TEST(Tiff2PsSplit, WidthCutsTheImageIntoPages)
{
    EXPECT_TRUE(split({"-W", "1"}, "0 0 72 72", {at(0, 0), at(-72, 0)}));
    EXPECT_TRUE(split({"-W", "3"}, "0 0 216 72", {at(0, 0)}));
    EXPECT_TRUE(split(
        {"-W", "0.5", "-r", "180"}, "0 0 36 72",
        {{translate(0, 0), scale(144, 72), translate(1, 1), rotate(180)},
         {translate(-36, 0), scale(144, 72), translate(1, 1), rotate(180)},
         {translate(-72, 0), scale(144, 72), translate(1, 1), rotate(180)},
         {translate(-108, 0), scale(144, 72), translate(1, 1), rotate(180)}}));
    EXPECT_TRUE(split({"-W", "0.5", "-r", "90"}, "0 0 36 144",
                      {turned(0, 0), turned(-36, 0)}));
    EXPECT_TRUE(
        split({"-W", "0.5", "-r", "270"}, "0 0 36 144",
              {turned(0, 0, 72, 144, 270), turned(-36, 0, 72, 144, 270)}));
    EXPECT_TRUE(split({"-W", "3", "-r", "90"}, "0 0 216 144", {turned(0, 0)}));
}

/* The pages step by the whole width of -W, whatever -L, though the number of
 * pages is that of pages which overlap: the last is blank and nothing is
 * repeated.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsSplit, OverlapHasNoEffectOnWidthPages)
{
    EXPECT_TRUE(split({"-W", "1", "-L", "0.25"}, "0 0 72 72",
                      {at(0, 0), at(-72, 0), at(-144, 0)}));
}

/* -w and -h with -W: -h sets the number of pages down and the BoundingBox,
 * but does not shrink an image narrower than the viewport. */
TEST(Tiff2PsSplit, WidthWithAPageSize)
{
    EXPECT_TRUE(
        split({"-W", "0.5", "-h", "0.5"}, "0 0 36 36", {at(0, 0, 36, 18)}));
    EXPECT_TRUE(
        split({"-W", "1", "-w", "2"}, "0 0 144 36", {at(0, 0, 72, 36)}));
    EXPECT_TRUE(
        split({"-W", "3", "-h", "0.5"}, "0 0 216 36", {at(0, 0), at(0, -36)}));
    EXPECT_TRUE(split({"-W", "0.5", "-h", "1", "-r", "90"}, "0 0 36 72",
                      {turned(0, 0, 36, 72)}));
    EXPECT_TRUE(split({"-W", "3", "-h", "1", "-r", "90"}, "0 0 216 72",
                      {turned(0, 0, 36, 72)}));
    EXPECT_TRUE(split({"-W", "3", "-w", "5", "-r", "90"}, "0 0 360 144",
                      {turned(0, 0)}));
}

/* A negative -H or -W gives a BoundingBox of negative size.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsSplit, NegativeViewportsAreNotRefused)
{
    EXPECT_TRUE(split({"-H", "-1"}, "0 0 144 -72", {at(0, -144)}));
    EXPECT_TRUE(split({"-W", "-1"}, "0 0 -72 72", {at(0, 0)}));
    EXPECT_TRUE(
        split({"-H", "-1", "-r", "90"}, "0 0 72 -72", {turned(0, -144)}));
    EXPECT_TRUE(
        split({"-W", "-1", "-r", "90"}, "0 0 -72 144", {turned(0, 72)}));
}

TEST(Tiff2PsSplit, ZeroViewportsAreAsNone)
{
    EXPECT_TRUE(
        split({"-H", "0", "-W", "0"}, "0 0 144 72", {{scale(144, 72)}}));
}

/* A page of a split image which is not EPS has the size of the viewport. */
TEST(Tiff2PsSplit, PageSizeOfSplitPages)
{
    struct Case
    {
        std::vector<std::string> options;
        const char *orientation;
        const char *box;
        std::array<double, 2> size;
        size_t pages;
    };
    const Case cases[] = {
        {{"-H", "0.5"}, "Landscape", "0 0 144 36", {144, 36}, 2},
        {{"-H", "0.5", "-h", "0.25"}, "Landscape", "0 0 72 36", {72, 36}, 2},
        {{"-W", "1"}, "Portrait", "0 0 72 72", {72, 72}, 2},
        {{"-H", "0.5", "-r", "90"}, "Landscape", "0 0 72 36", {72, 36}, 4},
        {{"-W", "0.5", "-w", "1", "-r", "90"},
         "Portrait",
         "0 0 36 144",
         {36, 144},
         1},
        {{"-w", "1", "-h", "1"}, "Portrait", "0 0 72 72", {72, 72}, 1},
        {{"-w", "1", "-h", "1", "-P", "l"},
         "Landscape",
         "0 0 72 72",
         {72, 72},
         1},
        {{"-w", "1", "-h", "1", "-r", "90"},
         "Portrait",
         "0 0 72 72",
         {72, 72},
         1},
        {{"-r", "270"}, "Portrait", "0 0 72 144", {72, 144}, 1},
        {{"-r", "180", "-w", "3", "-h", "1"},
         "Landscape",
         "0 0 216 72",
         {216, 72},
         1},
        {{"-H", "0.5", "-P", "p"}, "Portrait", "0 0 144 36", {144, 36}, 2},
        {{"-H", "0.5", "-r", "90", "-P", "p"},
         "Portrait",
         "0 0 72 36",
         {72, 36},
         4},
        {{"-W", "1", "-h", "1"}, "Portrait", "0 0 72 72", {72, 72}, 1},
        {{"-W", "0.5", "-h", "2", "-r", "90"},
         "Portrait",
         "0 0 36 144",
         {36, 144},
         1},
        {{"-w", "3", "-h", "2", "-r", "90", "-P", "p"},
         "Portrait",
         "0 0 216 144",
         {216, 144},
         1}};
    Files files;
    const std::string input = files.write({wide()});
    for (const Case &c : cases)
    {
        std::vector<std::string> options(c.options.size() + 2);
        options[0] = "-p";
        options[1] = "-2";
        std::copy(c.options.begin(), c.options.end(), options.begin() + 2);
        const std::string output = outputOf(tiff2ps(options, {input}));
        const std::string name = c.options[0] + " " + c.options[1];
        EXPECT_EQ(values(output, "PageBoundingBox"),
                  std::vector<std::string>(c.pages, c.box))
            << name;
        EXPECT_EQ(values(output, "PageOrientation"),
                  std::vector<std::string>(c.pages, c.orientation))
            << name;
        const std::vector<std::array<double, 2>> sizes = pageSizes(output);
        ASSERT_EQ(sizes.size(), c.pages) << name;
        for (const std::array<double, 2> &size : sizes)
        {
            EXPECT_NEAR(size[0], c.size[0], kPointTolerance) << name;
            EXPECT_NEAR(size[1], c.size[1], kPointTolerance) << name;
        }
    }
}

/* The page size comes from -H and not from -h: the BoundingBox of the
 * document is 18 high, and each page 36.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsSplit, PageSizeDisagreesWithTheBoundingBox)
{
    Files files;
    const std::string output = outputOf(tiff2ps(
        {"-p", "-2", "-H", "0.5", "-h", "0.25"}, {files.write({wide()})}));
    EXPECT_EQ(value(output, "BoundingBox"), "0 0 144 18");
    EXPECT_EQ(values(output, "PageBoundingBox"),
              (std::vector<std::string>{"0 0 72 36", "0 0 72 36"}));
}

/* ----------------------------- directories ---------------------------- */

/* The pages of the second directory of two() are those of tall(). */
std::string two(Files &files)
{
    return files.write({wide(), tall()}, "two.tif");
}

std::vector<Step> wideSteps() { return {scale(144, 72)}; }
std::vector<Step> tallSteps() { return {scale(72, 144)}; }

TEST(Tiff2PsDirectories, TheFirstOnlyByDefault)
{
    Files files;
    const std::string input = two(files);
    EXPECT_TRUE(placed(outputOf(tiff2ps({}, {input})), {wideSteps()}));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-p"}, {input})), {wideSteps()}));
}

TEST(Tiff2PsDirectories, AllWithA)
{
    Files files;
    const std::string input = two(files);
    const ToolResult result = tiff2ps({"-a"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(placed(result.output, {wideSteps(), tallSteps()}));
    EXPECT_EQ(values(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "2"}));
    EXPECT_EQ(values(result.output, "Page"),
              (std::vector<std::string>{"1 1", "2 2"}));
}

/* The document's BoundingBox is that of the first image.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsDirectories, BoundingBoxIsThatOfTheFirstImage)
{
    Files files;
    const ToolResult result = tiff2ps({"-a"}, {two(files)});
    EXPECT_EQ(value(result.output, "BoundingBox"), "0 0 144 72");
}

TEST(Tiff2PsDirectories, TheLastOfAAndSCounts)
{
    Files files;
    const std::string input = two(files);
    EXPECT_TRUE(
        placed(outputOf(tiff2ps({"-a", "-s"}, {input})), {wideSteps()}));
    const ToolResult result = tiff2ps({"-s", "-a"}, {input});
    EXPECT_TRUE(placed(result.output, {wideSteps(), tallSteps()}));
}

/* A directory with the page bit of SubfileType goes on to the next, even in
 * the single-page mode of -s; EPS stops after one page.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsDirectories, ThePageBitContinuesInSpiteOfS)
{
    toolinputs::Image first = wide();
    first.entries.push_back(
        toolinputs::longEntry(TIFFTAG_SUBFILETYPE, {FILETYPE_PAGE}));
    toolinputs::Image second = tall();
    second.entries.push_back(
        toolinputs::longEntry(TIFFTAG_SUBFILETYPE, {FILETYPE_PAGE}));
    Files files;
    const std::string input =
        files.write({first, second, greyAt(36, 36)}, "pages.tif");
    const std::vector<std::vector<Step>> all = {
        wideSteps(), tallSteps(), {scale(36, 36)}};
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-p"}, {input})), all));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-p", "-s"}, {input})), all));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-e"}, {input})), {wideSteps()}));
}

TEST(Tiff2PsDirectories, DChoosesTheDirectory)
{
    Files files;
    const std::string input = two(files);
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-d", "1"}, {input})), {tallSteps()}));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-d", "0"}, {input})), {wideSteps()}));
    const ToolResult all = tiff2ps({"-a", "-d", "1"}, {input});
    EXPECT_TRUE(placed(all.output, {tallSteps()}));
}

/* -1 is the default, so it chooses the first directory. */
TEST(Tiff2PsDirectories, DOfMinusOneIsTheFirst)
{
    Files files;
    EXPECT_TRUE(
        placed(outputOf(tiff2ps({"-d", "-1"}, {two(files)})), {wideSteps()}));
}

/* A directory which is not there ends the run with status 1 and no message;
 * in a run over several files, after what was written for the first, with no
 * trailer.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsDirectories, DirectoryWhichIsNotThereEndsTheRunSilently)
{
    Files files;
    const std::string input = two(files);
    for (const char *number : {"2", "-2", "2147483647"})
    {
        const ToolResult result = tiff2ps({"-d", number}, {input});
        EXPECT_EQ(result.exitCode, 1) << number;
        EXPECT_EQ(result.output, "") << number;
        EXPECT_EQ(result.errors, "") << number;
    }
    const ToolResult later =
        tiff2ps({"-d", "1"}, {input, files.write({wide()}, "one.tif")});
    EXPECT_EQ(later.exitCode, 1);
    EXPECT_TRUE(contains(later.output, "%%Page: 1 1"));
    EXPECT_FALSE(contains(later.output, "%%Trailer"));
}

/* The offset of the directory @p directory of the file @p path. */
uint64_t directoryOffset(const std::string &path, tdir_t directory)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        ADD_FAILURE() << "cannot open " << path;
        return 0;
    }
    EXPECT_EQ(TIFFSetDirectory(tif, directory), 1);
    const uint64_t offset = TIFFCurrentDirOffset(tif);
    TIFFClose(tif);
    return offset;
}

TEST(Tiff2PsDirectories, OChoosesTheDirectoryAtAnOffset)
{
    Files files;
    const std::string input = two(files);
    const auto offset = static_cast<unsigned long>(directoryOffset(input, 1));
    ASSERT_NE(offset, 0U);
    char hex[32];
    char octal[32];
    std::snprintf(hex, sizeof(hex), "0x%lx", offset);
    std::snprintf(octal, sizeof(octal), "0%lo", offset);
    for (const std::string &argument :
         {std::to_string(offset), std::string(hex), std::string(octal)})
    {
        EXPECT_TRUE(
            placed(outputOf(tiff2ps({"-o", argument}, {input})), {tallSteps()}))
            << argument;
    }
}

/* Characters after the number are ignored, and 0 is no offset at all.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsDirectories, OTakesTrailingCharactersAndZero)
{
    Files files;
    const std::string input = two(files);
    const std::string offset = std::to_string(directoryOffset(input, 1));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-o", offset + "junk"}, {input})),
                       {tallSteps()}));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-o", "0"}, {input})), {wideSteps()}));
}

/* The number is cut to 32 bits, where unsigned long has more.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsDirectories, OWrapsAtThirtyTwoBits)
{
    if (sizeof(unsigned long) < 8)
    {
        GTEST_SKIP() << "unsigned long has 32 bits, so the number saturates";
    }
    Files files;
    const std::string input = two(files);
    const std::string wrapped =
        std::to_string(4294967296ULL + directoryOffset(input, 1));
    EXPECT_TRUE(
        placed(outputOf(tiff2ps({"-o", wrapped}, {input})), {tallSteps()}));
}

TEST(Tiff2PsDirectories, OffsetWhichHoldsNoDirectoryEndsTheRun)
{
    Files files;
    const std::string input = two(files);
    const ToolResult result = tiff2ps({"-o", "8"}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.output, "");
    EXPECT_TRUE(contains(result.errors, "Failed to read directory at offset 8"))
        << result.errors;
}

/* ---------------------------- several files --------------------------- */

TEST(Tiff2PsFiles, EachIsAPageWithOneHeaderFromTheFirst)
{
    Files files;
    const std::string first = files.write({wide()}, "first.tif");
    const std::string second = files.write({tall()}, "second.tif");
    const std::string output = outputOf(tiff2ps({"-p"}, {first, second}));
    EXPECT_TRUE(placed(output, {wideSteps(), tallSteps()}));
    EXPECT_EQ(value(output, "Title"), first);
    EXPECT_EQ(value(output, "BoundingBox"), "0 0 144 72");
    EXPECT_EQ(values(output, "Pages"),
              (std::vector<std::string>{"(atend)", "2"}));
}

/* Two files make two pages of a document which calls itself one-page EPS,
 * without a warning.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFiles, SeveralFilesInEncapsulatedPostScript)
{
    Files files;
    const std::string first = files.write({wide()}, "first.tif");
    const std::string second = files.write({tall()}, "second.tif");
    const std::string output = outputOf(tiff2ps({}, {first, second}));
    EXPECT_TRUE(contains(output, "EPSF-3.0"));
    EXPECT_EQ(value(output, "Pages"), "1 1");
    EXPECT_TRUE(placed(output, {wideSteps(), tallSteps()}));
}

/* The directory of -d is that of each file. */
TEST(Tiff2PsFiles, DAppliesToEveryFile)
{
    Files files;
    const std::string first = two(files);
    const std::string second = files.write({wide(), greyAt(36, 36)}, "b.tif");
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-d", "1"}, {first, second})),
                       {tallSteps(), {scale(36, 36)}}));
}

/* A file which cannot be opened does not make the run fail when another
 * succeeded.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsFiles, MissingFileAmongOthersSucceeds)
{
    Files files;
    const std::string input = files.write({wide()});
    const std::string missing = files.other("missing.tif");
    for (const std::vector<std::string> &inputs :
         {std::vector<std::string>{missing, input},
          std::vector<std::string>{input, missing}})
    {
        const ToolResult result = tiff2ps({"-p"}, inputs);
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_TRUE(contains(result.errors, missing)) << result.errors;
        EXPECT_TRUE(placed(result.output, {wideSteps()}));
    }
}

/* ------------------------- what an image leaves ----------------------- */

/* The resolution unit of the first image is that of all which follow,
 * whatever theirs.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsState, ResolutionUnitOfTheFirstImageStays)
{
    const std::vector<Step> centimetres = {scale(56.692913, 28.346457)};
    Files files;
    const std::string cm =
        files.write({withUnit(wide(), RESUNIT_CENTIMETER)}, "cm.tif");
    const std::string inch = files.write({wide()}, "inch.tif");
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-p"}, {cm, inch})),
                       {centimetres, centimetres}));
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-p"}, {inch, cm})),
                       {wideSteps(), wideSteps()}));
    /* -x and -y decide for every image */
    EXPECT_TRUE(placed(outputOf(tiff2ps({"-p", "-y"}, {cm, inch})),
                       {wideSteps(), wideSteps()}));
    const std::string both =
        files.write({withUnit(wide(), RESUNIT_CENTIMETER), wide()}, "both.tif");
    const ToolResult all = tiff2ps({"-a"}, {both});
    EXPECT_TRUE(placed(all.output, {centimetres, centimetres}));
}

/* An image without PhotometricInterpretation whose only sample is an extra
 * sample keeps that of the image before it: alone it is taken for grey, after
 * an RGB image for RGB.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsState, PhotometricOfAnImageWithoutOneIsThatOfTheLast)
{
    toolinputs::Image rgb = greyAt(4, 2);
    rgb.samples = 3;
    rgb.photometric = PHOTOMETRIC_RGB;
    toolinputs::Image extra = greyAt(4, 2);
    extra.entries.push_back(toolinputs::shortEntry(TIFFTAG_EXTRASAMPLES,
                                                   {EXTRASAMPLE_UNSPECIFIED}));
    extra.omit = {TIFFTAG_PHOTOMETRIC};
    Files files;
    const std::string first = files.write({rgb}, "rgb.tif");
    const std::string second = files.write({extra}, "extra.tif");
    const ToolResult alone = tiff2ps({}, {second});
    EXPECT_EQ(alone.exitCode, 1);
    EXPECT_TRUE(contains(alone.errors,
                         "Can not handle greyscale image with 0 colour "
                         "samples"))
        << alone.errors;
    const ToolResult after = tiff2ps({"-p"}, {first, second});
    EXPECT_EQ(after.exitCode, 0) << after.errors;
    EXPECT_TRUE(contains(after.errors,
                         "Can not handle RGB image with 0 colour samples"))
        << after.errors;
    EXPECT_EQ(pagesOf(after.output).size(), 1U);
}

/* -r auto turns a page or not by itself in other output, but in EPS, where
 * several files make several pages, the turn of one stays.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsState, AutoRotationStaysInEncapsulatedPostScript)
{
    Files files;
    const std::string upright = files.write({tall()}, "tall.tif");
    const std::string across = files.write({wide()}, "wide.tif");
    const std::vector<std::string> options = {"-r", "auto", "-w",
                                              "3",  "-h",   "1"};
    const std::vector<Step> turnedTall = {translate(0, 0), scale(144, 72),
                                          translate(1, 0), rotate(90)};
    const std::vector<Step> turnedWide = {translate(0, -72), scale(72, 144),
                                          translate(1, 0), rotate(90)};
    EXPECT_TRUE(placed(outputOf(tiff2ps(options, {upright, across})),
                       {turnedTall, turnedWide}));
    std::vector<std::string> regular(options.size() + 1);
    regular[0] = "-p";
    std::copy(options.begin(), options.end(), regular.begin() + 1);
    EXPECT_TRUE(placed(outputOf(tiff2ps(regular, {upright, across})),
                       {turnedTall, {translate(0, 0), scale(144, 72)}}));
}

} // namespace
