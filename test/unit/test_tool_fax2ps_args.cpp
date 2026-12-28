/*
 * The options of fax2ps: the values which they refuse, and what each one does
 * to the placement, the bounding box, the messages and the line breaks of a
 * page.  The usage text and the command line errors are also tested in
 * test_tool_fax2ps.cpp.
 *
 * The page of most tests is 16 by 3 pixels at 72 by 72 pixels per inch, so
 * that without options one pixel is one point, the page is as wide and high as
 * the image and its translate is 0 3.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_fax2ps.h"

#ifndef _WIN32
#include <unistd.h>
#endif

using fax2psinputs::barPage;
using fax2psinputs::encodedPage;
using fax2psinputs::handPage;
using fax2psinputs::withoutResolution;
using fax2psinputs::withResolution;
using fax2psinputs::withShort;
using fax2pstool::barPixels;
using fax2pstool::boundingBox;
using fax2pstool::fax2ps;
using fax2pstool::Files;
using fax2pstool::handPixels;
using fax2pstool::onlyPage;
using fax2pstool::pagePixels;
using fax2pstool::placedAt;
using fax2pstool::rowData;
using fax2pstool::usageText;
using tifftest::contains;
using tifftest::getoptMentions;
using tifftest::ToolResult;

#define SKIP_WITHOUT_G3() SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT")

namespace
{

/* The text of a page of fax2ps run with @p options on the image @p image,
 * which must succeed and write @p errors. */
std::string convert(const std::vector<std::string> &options,
                    const toolinputs::Image &image,
                    const std::string &errors = std::string())
{
    Files files;
    return onlyPage(fax2ps(options, {files.write({image})}), errors);
}

/* The data of the rows of the page of @p image, converted with @p options. */
std::vector<std::string> converted(const std::vector<std::string> &options,
                                   const toolinputs::Image &image)
{
    return rowData(convert(options, image));
}

/* 64 pixels: white 8 and black 8 four times, which are the characters "jt"
 * four times. */
toolinputs::Image stripedPage()
{
    const std::string row = "........########........########"
                            "........########........########";
    return encodedPage({row});
}

} // namespace

/* ------------------------------- usage ----------------------------------- */

TEST(Fax2PsArgs, HelpIsTheWholeUsageTextOnStdout)
{
    EXPECT_TRUE(tifftest::ranExactly(fax2ps({"-h"}), 0, usageText(), ""));
}

TEST(Fax2PsArgs, HelpEndsTheRunBeforeTheInputs)
{
    EXPECT_TRUE(tifftest::ranExactly(fax2ps({"-h"}, {"tool_fax2ps_no_such"}), 0,
                                     usageText(), ""));
}

TEST(Fax2PsArgs, AnUnknownOptionShowsTheUsageAfterTheGetoptMessage)
{
    const ToolResult result = fax2ps({"-Q"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.output.empty()) << result.output;
    EXPECT_TRUE(getoptMentions(result.errors, 'Q')) << result.errors;
    EXPECT_TRUE(contains(result.errors, usageText())) << result.errors;
}

TEST(Fax2PsArgs, EveryOptionWhichTakesAValueRefusesToHaveNone)
{
    for (const char letter : std::string("lpxyWH"))
    {
        const ToolResult result = fax2ps({std::string("-") + letter});
        EXPECT_EQ(result.exitCode, 1) << letter;
        EXPECT_TRUE(result.output.empty()) << result.output;
        EXPECT_TRUE(getoptMentions(result.errors, letter)) << result.errors;
        EXPECT_TRUE(contains(result.errors, usageText())) << result.errors;
    }
}

/* Each value is refused with the usage text alone on standard error. */
TEST(Fax2PsArgs, ValuesWhichAreRefused)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-p", ""},      {"-p", "one"},   {"-p", "1.5"},        {"-p", "-1"},
        {"-p", "65536"}, {"-p", "1 2"},   {"-l", ""},           {"-l", "abc"},
        {"-l", "1.5"},   {"-l", "80c"},   {"-l", "2147483648"}, {"-x", ""},
        {"-x", "abc"},   {"-x", "72dpi"}, {"-x", "nan"},        {"-x", "inf"},
        {"-x", "1e39"},  {"-y", "abc"},   {"-y", "-inf"},       {"-y", "1e39"},
        {"-W", ""},      {"-W", "8.5in"}, {"-W", "nan"},        {"-W", "1e39"},
        {"-H", "abc"},   {"-H", "inf"},   {"-H", "-1e39"}};
    for (const std::vector<std::string> &option : cases)
    {
        /* The operand is never opened. */
        const ToolResult result = fax2ps(option, {"tool_fax2ps_no_such"});
        EXPECT_TRUE(tifftest::ranExactly(result, 1, "", usageText()))
            << option[0] << " '" << option[1] << "'";
    }
}

/* Line lengths far from any line break nothing. */
TEST(Fax2PsArgs, ExtremeLineLengthsAreTaken)
{
    SKIP_WITHOUT_G3();
    for (const char *length : {"-2147483647", "2147483647"})
    {
        const std::vector<std::string> rows =
            converted({"-l", length}, encodedPage({"#"}));
        EXPECT_EQ(rows, std::vector<std::string>{"C"}) << length;
    }
}

/* -l takes INT_MIN, and the count of the characters left in the line is then
 * decremented below it: CI's sanitizers stop the tool (fax2ps.c, lines 135 and
 * 188, signed integer overflow).  Reproduce with
 * "fax2ps -l -2147483648 long.tif".
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Fax2PsArgs, DISABLED_TheSmallestLineLengthDoesNotOverflow)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({stripedPage()});
    const ToolResult result = fax2ps({"-l", "-2147483648"}, {input});
    EXPECT_FALSE(result.signalled);
    EXPECT_EQ(result.errors, "");
}

/* ------------------------------ -x and -y -------------------------------- */

/* Without a resolution the image is taken to have 204 by 98 pixels per
 * inch. */
TEST(Fax2PsArgs, WithoutAResolutionTheDefaultsAre204And98)
{
    SKIP_WITHOUT_G3();
    Files files;
    const ToolResult result =
        fax2ps({}, {files.write({withoutResolution(handPage())})});
    const std::string body = onlyPage(result);
    EXPECT_TRUE(placedAt(body, 0, 3.0 * 72 / 98, 72.0 / 204, -72.0 / 98));
    EXPECT_EQ(boundingBox(result.output), "0 0 5 2");
}

TEST(Fax2PsArgs, XAndYGiveTheResolutionWhichTheFileHasNot)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({withoutResolution(handPage())});
    const ToolResult result = fax2ps({"-x", "144", "-y", "36"}, {input});
    EXPECT_TRUE(placedAt(onlyPage(result), 0, 6, 0.5, -2));
    EXPECT_EQ(boundingBox(result.output), "0 0 8 6");

    /* The last of two counts. */
    EXPECT_TRUE(placedAt(
        onlyPage(
            fax2ps({"-x", "72", "-x", "144", "-y", "72", "-y", "36"}, {input})),
        0, 6, 0.5, -2));
}

/* A resolution of 0 in the file is as none. */
TEST(Fax2PsArgs, AResolutionOfZeroInTheFileIsTheDefault)
{
    SKIP_WITHOUT_G3();
    EXPECT_TRUE(placedAt(convert({"-x", "144", "-y", "36"},
                                 withResolution(handPage(), 0, 1, 0, 1)),
                         0, 6, 0.5, -2));
}

/* The manual page gives -x and -y as the resolution of the image data, which
 * is taken from the file by default: a resolution in the file is not replaced.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, XAndYDoNotReplaceTheResolutionOfTheFile)
{
    SKIP_WITHOUT_G3();
    EXPECT_TRUE(
        placedAt(convert({"-x", "144", "-y", "36"}, handPage()), 0, 3, 1, -1));
    /* Nor does 0, which without a resolution divides by zero. */
    EXPECT_TRUE(
        placedAt(convert({"-x", "0", "-y", "0"}, handPage()), 0, 3, 1, -1));
}

/* A resolution in centimetres is multiplied by 2.54. */
TEST(Fax2PsArgs, ResolutionsPerCentimetreAreMultiplied)
{
    SKIP_WITHOUT_G3();
    const double scale = 1.0 / 2.54;
    EXPECT_TRUE(
        placedAt(convert({}, withShort(handPage(), TIFFTAG_RESOLUTIONUNIT,
                                       RESUNIT_CENTIMETER)),
                 0, 3 * scale, scale, -scale));
    /* Any other unit is taken as inches. */
    EXPECT_TRUE(
        placedAt(convert({}, withShort(handPage(), TIFFTAG_RESOLUTIONUNIT,
                                       RESUNIT_NONE)),
                 0, 3, 1, -1));
}

/* The defaults, which -x and -y give in pixels per inch, are multiplied too
 * when the file's unit is the centimetre.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, TheDefaultsAreMultipliedByTheUnitToo)
{
    SKIP_WITHOUT_G3();
    const toolinputs::Image image =
        withShort(withoutResolution(handPage()), TIFFTAG_RESOLUTIONUNIT,
                  RESUNIT_CENTIMETER);
    const double x = 72.0 / (100 * 2.54);
    const double y = 72.0 / (50 * 2.54);
    EXPECT_TRUE(
        placedAt(convert({"-x", "100", "-y", "50"}, image), 0, 3 * y, x, -y));
}

/* Negative default resolutions and page sizes are taken: the page is
 * mirrored, and its BoundingBox is negative.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, NegativeResolutionsAndSizesAreTaken)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({withoutResolution(handPage())});
    const ToolResult result =
        fax2ps({"-x", "-72", "-y", "72", "-W", "-1"}, {input});
    const std::string body = onlyPage(result);
    EXPECT_TRUE(placedAt(body, -28, 3, -1, -1));
    EXPECT_EQ(boundingBox(result.output), "0 0 -72 3");
    const ToolResult other =
        fax2ps({"-x", "72", "-y", "-72", "-H", "-1"}, {input});
    EXPECT_TRUE(placedAt(onlyPage(other), 0, -37.5, 1, 1));
    EXPECT_EQ(boundingBox(other.output), "0 0 16 -72");
}

/* -x 0 and -y 0 divide by zero: the tool writes nan and inf, and CI's
 * sanitizers stop it (fax2ps.c, lines 301 and 305).  Reproduce with
 * "fax2ps -x 0 nores.tif", nores.tif having no resolution.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Fax2PsArgs, DISABLED_ResolutionsOfZeroDoNotDivideByZero)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({withoutResolution(handPage())});
    for (const char *option : {"-x", "-y"})
    {
        const ToolResult result = fax2ps({option, "0"}, {input});
        EXPECT_FALSE(result.signalled);
        EXPECT_FALSE(contains(result.output, "inf")) << result.output;
        EXPECT_FALSE(contains(result.output, "nan")) << result.output;
    }
}

/* ------------------------- -W, -H and -S --------------------------------- */

TEST(Fax2PsArgs, WidthAndHeightCentreTheImageOnThePage)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({handPage()});
    const ToolResult both = fax2ps({"-W", "1", "-H", "2"}, {input});
    EXPECT_TRUE(placedAt(onlyPage(both), 28, 73.5, 1, -1));
    EXPECT_EQ(boundingBox(both.output), "0 0 72 144");

    const ToolResult width = fax2ps({"-W", "1"}, {input});
    EXPECT_TRUE(placedAt(onlyPage(width), 28, 3, 1, -1));
    EXPECT_EQ(boundingBox(width.output), "0 0 72 3");

    const ToolResult height = fax2ps({"-H", "1"}, {input});
    EXPECT_TRUE(placedAt(onlyPage(height), 0, 37.5, 1, -1));
    EXPECT_EQ(boundingBox(height.output), "0 0 16 72");

    /* The last of two counts, and 0 is the size of the image. */
    EXPECT_EQ(boundingBox(fax2ps({"-W", "2", "-W", "1"}, {input}).output),
              "0 0 72 3");
    EXPECT_EQ(boundingBox(fax2ps({"-W", "1", "-W", "0"}, {input}).output),
              "0 0 16 3");
    EXPECT_EQ(boundingBox(fax2ps({"-H", "0"}, {input}).output), "0 0 16 3");
}

/* The usage text gives 8.5 by 11 inches as the default page, and the manual
 * page says the same: without -W and -H the page is the image, and -S has
 * nothing to fill.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, TheDefaultPageIsTheSizeOfTheImage)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({handPage()});
    const ToolResult plain = fax2ps({}, {input});
    EXPECT_EQ(boundingBox(plain.output), "0 0 16 3");
    EXPECT_TRUE(placedAt(onlyPage(plain), 0, 3, 1, -1));
    const ToolResult scaled = fax2ps({"-S"}, {input});
    EXPECT_EQ(boundingBox(scaled.output), "0 0 16 3");
    EXPECT_TRUE(placedAt(onlyPage(scaled), 0, 3, 1, -1));
}

/* -S scales to fill the page, keeping the shape of the image: by the smaller
 * of the two ratios. */
TEST(Fax2PsArgs, ScaleFillsThePage)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({handPage()});
    /* Limited by the width: 72 points over 16 pixels. */
    EXPECT_TRUE(
        placedAt(onlyPage(fax2ps({"-S", "-W", "1", "-H", "1"}, {input})), 0,
                 42.75, 4.5, -4.5));
    /* Limited by the height: 9 points over 3 rows. */
    EXPECT_TRUE(
        placedAt(onlyPage(fax2ps({"-S", "-W", "1", "-H", "0.125"}, {input})),
                 12, 9, 3, -3));
    /* Smaller than the image, too. */
    EXPECT_TRUE(
        placedAt(onlyPage(fax2ps({"-S", "-W", "0.125", "-H", "1"}, {input})), 0,
                 36.84375, 0.5625, -0.5625));
}

/* -W and -H which do not fit an int in points are converted to one all the
 * same: CI's sanitizers stop the tool with "inf is outside the range of
 * representable values of type 'int'", at fax2ps.c, line 247 for -W and line
 * 248 for -H.  Reproduce with "fax2ps -W 1e38 page.tif".
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Fax2PsArgs, DISABLED_PageTooLargeForTheBoundingBox)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({handPage()});
    for (const char *option : {"-W", "-H"})
    {
        const ToolResult result = fax2ps({option, "1e38"}, {input});
        EXPECT_FALSE(result.signalled);
        EXPECT_FALSE(contains(result.output, "inf")) << result.output;
    }
}

/* ------------------------------- -w -------------------------------------- */

/* Without -w the library's warnings are not shown: here those of the
 * resolutions which the file has not. */
TEST(Fax2PsArgs, WarningsAreNotShownByDefault)
{
    SKIP_WITHOUT_G3();
    EXPECT_FALSE(convert({}, withoutResolution(handPage())).empty());
}

/* The usage text says that -w suppresses the warnings: it shows them.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, WShowsTheWarnings)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({withoutResolution(handPage())});
    const ToolResult result = fax2ps({"-w", "-x", "100"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors,
              input + ": Warning, No x-resolution, assuming 100 dpi.\n" +
                  input + ": Warning, No y-resolution, assuming 98 lpi.\n");
}

/* The decoder's warnings are those of the library: a row which ends too soon
 * is told only with -w. */
TEST(Fax2PsArgs, WShowsTheWarningsOfTheDecoder)
{
    SKIP_WITHOUT_G3();
    using fax2tifftool::kBarCodes;
    /* The second line holds four white and eight black pixels only. */
    const toolinputs::Image image = fax2psinputs::faxImage(
        16, 3,
        {fax2tifftool::packBits(fax2tifftool::g3Lines(
            {kBarCodes, std::string("1011000101"), kBarCodes}))});
    Files files;
    const std::string input = files.write({image});
    EXPECT_EQ(rowData(onlyPage(fax2ps({}, {input}))).size(), 3U);
    const ToolResult result = fax2ps({"-w"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors,
                         "Premature EOL at line 1 of strip 0 (got 12, "
                         "expected 16)"))
        << result.errors;
}

/* ------------------------------- -l -------------------------------------- */

/* A line of the data holds at most -l characters; the number and "m(" before
 * the data and ")s" after it are not counted, so the first and the last line
 * of a row are longer than -l.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, LineLengthBreaksTheData)
{
    SKIP_WITHOUT_G3();
    const struct
    {
        const char *length;
        const char *data;
    } cases[] = {{"1", "j\nt\nj\nt\nj\nt\nj\nt"},
                 {"2", "jt\njt\njt\njt"},
                 {"3", "jtj\ntjt\njt"},
                 {"7", "jtjtjtj\nt"},
                 {"8", "jtjtjtjt"},
                 {"100", "jtjtjtjt"}};
    for (const auto &item : cases)
    {
        EXPECT_EQ(converted({"-l", item.length}, stripedPage()),
                  std::vector<std::string>{item.data})
            << item.length;
    }
}

/* The last of two -l counts. */
TEST(Fax2PsArgs, TheLastLineLengthCounts)
{
    SKIP_WITHOUT_G3();
    EXPECT_EQ(converted({"-l", "1", "-l", "4"}, stripedPage()),
              std::vector<std::string>{"jtjt\njtjt"});
}

/* The default is 512 characters: 300 pairs of runs are 600. */
TEST(Fax2PsArgs, TheDefaultLineLengthIs512)
{
    SKIP_WITHOUT_G3();
    std::string row(4800, '.');
    for (size_t i = 0; i < row.size(); i++)
    {
        row[i] = i % 16 < 8 ? '.' : '#';
    }
    const std::vector<std::string> data = converted({}, encodedPage({row}));
    ASSERT_EQ(data.size(), 1U);
    ASSERT_EQ(data[0].size(), 601U);
    EXPECT_EQ(data[0].find('\n'), 512U);
}

/* The six-pixel patterns are broken in the same way. */
TEST(Fax2PsArgs, LineLengthBreaksThePatterns)
{
    SKIP_WITHOUT_G3();
    const fax2psinputs::Rows rows = {"#.#.#.#.#.#.#.#.#.#.#.#."};
    const std::vector<std::string> whole = converted({}, encodedPage(rows));
    ASSERT_EQ(whole.size(), 1U);
    ASSERT_EQ(whole[0].size(), 4U);
    const std::vector<std::string> broken =
        converted({"-l", "3"}, encodedPage(rows));
    ASSERT_EQ(broken.size(), 1U);
    EXPECT_EQ(broken[0], whole[0].substr(0, 3) + "\n" + whole[0].substr(3));
    EXPECT_EQ(fax2pstool::pixelsOf(broken[0]), fax2pstool::trimmedRow(rows[0]));
}

/* The number of characters before the first break is not limited when -l is 0
 * or less, and the data of each row is preceded by a break when it is 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, ALineLengthOfZeroBreaksBeforeTheDataOnly)
{
    SKIP_WITHOUT_G3();
    EXPECT_EQ(converted({"-l", "0"}, stripedPage()),
              std::vector<std::string>{"\njtjtjtjt"});
    EXPECT_EQ(converted({"-l", "-1"}, stripedPage()),
              std::vector<std::string>{"jtjtjtjt"});
}

/* A row without data has no break. */
TEST(Fax2PsArgs, ARowWithoutDataIsNotBroken)
{
    SKIP_WITHOUT_G3();
    EXPECT_EQ(converted({"-l", "1"}, handPage()),
              (std::vector<std::string>{"", "#\nc", "s"}));
}

/* -p takes 65535 as its largest value. */
TEST(Fax2PsArgs, ThePageNumber65535IsTaken)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({handPage()});
    EXPECT_TRUE(tifftest::ranExactly(
        fax2ps({"-p", "65535"}, {input}), 1, "",
        input + ": No page numbers, counting directories.\n" + input +
            ": No page number 65535\n"));
}

#ifndef _WIN32
/* The count of -p options is kept in 16 bits: with 65536 of them none is left,
 * and every page is printed.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsArgs, The65536thPageOptionForgetsThemAll)
{
    SKIP_WITHOUT_G3();
    if (sysconf(_SC_ARG_MAX) < 1000000)
    {
        GTEST_SKIP() << "the command line may be too long for this host";
    }
    Files files;
    const std::string input = files.write({barPage()});
    const std::vector<std::string> options(65536, "-p9");
    const ToolResult result = fax2ps(options, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(pagePixels(onlyPage(result)), barPixels());
}
#endif

/* -x, -y, -W, -H, -S, -l and -p together on a page without a resolution. */
TEST(Fax2PsArgs, OptionsCombine)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({withoutResolution(handPage())});
    const ToolResult result = fax2ps({"-x", "72", "-y", "72", "-W", "1", "-H",
                                      "1", "-S", "-l", "1", "-p", "1"},
                                     {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    const std::vector<pstool::Page> pages = pstool::pages(result.output);
    ASSERT_EQ(pages.size(), 1U);
    EXPECT_TRUE(placedAt(pages[0].body, 0, 42.75, 4.5, -4.5));
    EXPECT_EQ(rowData(pages[0].body),
              (std::vector<std::string>{"", "#\nc", "s"}));
    EXPECT_EQ(pagePixels(pages[0].body), handPixels());
}
