/*
 * The document which fax2ps writes and its pages: the header and the font
 * once per run, what is written for each page, the selection of pages with
 * -p, several input files, and standard input.
 */

#include <cstddef>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_fax2ps.h"

using fax2psinputs::barPage;
using fax2psinputs::blackPage;
using fax2psinputs::handPage;
using fax2psinputs::Image;
using fax2psinputs::withPageNumber;
using fax2psinputs::withResolution;
using fax2pstool::barPixels;
using fax2pstool::blackPixels;
using fax2pstool::boundingBox;
using fax2pstool::documentPixels;
using fax2pstool::fax2ps;
using fax2pstool::Files;
using fax2pstool::handPixels;
using fax2pstool::placedAt;
using tifftest::contains;
using tifftest::countOf;
using tifftest::ToolResult;

#define SKIP_WITHOUT_G3() SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT")

namespace
{

using Document = std::vector<std::vector<std::string>>;

/* A file of the hand page, the bar page and the black page. */
std::string threePages(Files &files, const std::string &name = "three.tif")
{
    return files.write({handPage(), barPage(), blackPage()}, name);
}

/* The names of the DSC comments of @p output, in order. */
std::vector<std::string> commentNames(const std::string &output)
{
    const std::vector<pstool::Comment> comments = pstool::comments(output);
    std::vector<std::string> names(comments.size());
    for (size_t i = 0; i < comments.size(); i++)
    {
        names[i] = comments[i].name;
    }
    return names;
}

/* @p body with the numbers taken from the lines of translate and scale. */
std::string withoutPlacement(std::string body)
{
    for (const std::string name : {"translate", "scale"})
    {
        const size_t at = body.find(" " + name + "\n");
        if (at != std::string::npos)
        {
            const size_t line = body.rfind('\n', at);
            const size_t start = line == std::string::npos ? 0 : line + 1;
            body.erase(start, at + 1 - start);
        }
    }
    return body;
}

/* The message for a file whose pages have no PageNumber. */
std::string counting(const std::string &path)
{
    return path + ": No page numbers, counting directories.\n";
}

std::string noPage(const std::string &path, int number)
{
    return path + ": No page number " + std::to_string(number) + "\n";
}

} // namespace

/* ----------------------------- the document ------------------------------ */

TEST(Fax2PsDocument, CommentsOfADocumentOfTwoPages)
{
    SKIP_WITHOUT_G3();
    Files files;
    const ToolResult result =
        fax2ps({}, {files.write({handPage(), barPage()})});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.output.rfind("%!PS-Adobe-3.0\n", 0), 0U);
    EXPECT_EQ(commentNames(result.output),
              (std::vector<std::string>{"Creator", "CreationDate", "Origin",
                                        "BoundingBox", "Pages", "EndComments",
                                        "BeginProlog", "EndProlog", "Page",
                                        "Page", "Trailer", "Pages", "EOF"}));
    EXPECT_EQ(pstool::commentValues(result.output, "Creator"),
              std::vector<std::string>{"fax2ps"});
    EXPECT_EQ(pstool::commentValues(result.output, "Origin"),
              std::vector<std::string>{"0 0"});
    EXPECT_EQ(pstool::commentValues(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "2"}));
    EXPECT_EQ(pstool::commentValues(result.output, "Page"),
              (std::vector<std::string>{"1 1", "2 2"}));
}

/* The prolog is the font of 21 lines and four procedures, written once. */
TEST(Fax2PsDocument, ThePrologIsWrittenOnce)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = threePages(files);
    const ToolResult result = fax2ps({}, {input, input});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string::size_type begin = result.output.find("%%BeginProlog\n");
    const std::string::size_type end = result.output.find("%%EndProlog\n");
    ASSERT_NE(begin, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    const std::string prolog =
        result.output.substr(begin + 14, end - begin - 14);
    EXPECT_EQ(countOf(prolog, "\n"), 25U);
    EXPECT_EQ(prolog.rfind("/newfont 10 dict def newfont begin /FontType 3 "
                           "def /FontMatrix [1\n",
                           0),
              0U);
    EXPECT_TRUE(contains(prolog, "}def end /Bitfont newfont definefont 1 "
                                 "scalefont setfont\n"
                                 "/d{bind def}def\n"
                                 "/m{0 exch moveto}d\n"
                                 "/s{show}d\n"
                                 "/p{showpage}d \n"))
        << prolog;
    EXPECT_EQ(countOf(result.output, "/Bitfont"), 1U);
    EXPECT_EQ(countOf(result.output, "%!PS-Adobe"), 1U);
}

/* What is written for each page: saved state, the placement, the rows, "p" to
 * show the page and the restore.  The numbers of the translate and scale lines
 * are compared as numbers: the x of the translate is what is left of a
 * cancellation, which x87 arithmetic does not make exactly 0. */
TEST(Fax2PsDocument, TheFramingOfAPage)
{
    SKIP_WITHOUT_G3();
    Files files;
    const ToolResult result = fax2ps({}, {files.write({handPage()})});
    const std::string body = fax2pstool::onlyPage(result);
    EXPECT_TRUE(placedAt(body, 0, 3, 1, -1));
    EXPECT_EQ(withoutPlacement(body), "/$pageTop save def gsave\n"
                                      "translate\n"
                                      "scale\n"
                                      "0 setgray\n"
                                      "0 m()s\n"
                                      "1 m(#c)s\n"
                                      "2 m(s)s\n"
                                      "p\n"
                                      "grestore $pageTop restore\n");
}

/* The pages of the inputs are numbered on, and the rows of each from 0. */
TEST(Fax2PsDocument, SeveralFilesMakeOneDocument)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string first = files.write({handPage(), barPage()}, "a.tif");
    const std::string second = files.write({blackPage()}, "b.tif");
    const ToolResult result = fax2ps({}, {second, first});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(documentPixels(result),
              (Document{blackPixels(), handPixels(), barPixels()}));
    EXPECT_EQ(pstool::commentValues(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "3"}));
    EXPECT_EQ(pstool::commentValues(result.output, "Page"),
              (std::vector<std::string>{"1 1", "2 2", "3 3"}));
}

/* A file which is refused does not stop the ones which follow, and the status
 * stays 1. */
TEST(Fax2PsDocument, ARefusedFileBetweenTwoOthers)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string good = files.write({handPage()}, "good.tif");
    const std::string bad = files.writeFile({'x'}, "bad.tif");
    const ToolResult result = fax2ps({}, {good, bad, good});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, bad + ": Can not open, or not a TIFF "
                                              "file."))
        << result.errors;
    EXPECT_EQ(documentPixels(result), (Document{handPixels(), handPixels()}));
    EXPECT_EQ(pstool::commentValues(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "2"}));
}

/* The page size of the first page is kept for every page after it, so a wider
 * page is drawn off the left of its page, and the BoundingBox is that of the
 * first page.
 * See issue #1311. */
TEST(Fax2PsDocument, ThePageSizeOfTheFirstPageIsKept)
{
    SKIP_WITHOUT_G3();
    const std::string row = std::string(32, '.') + std::string(32, '#');
    Files files;
    const std::string first = files.write({handPage()}, "a.tif");
    const std::string second =
        files.write({fax2psinputs::encodedPage({row, row, row})}, "b.tif");
    const ToolResult result = fax2ps({}, {first, second});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(boundingBox(result.output), "0 0 16 3");
    const std::vector<pstool::Page> pages = pstool::pages(result.output);
    ASSERT_EQ(pages.size(), 2U);
    EXPECT_TRUE(placedAt(pages[0].body, 0, 3, 1, -1));
    /* 64 pixels on a page of 16: 24 points to the left of it. */
    EXPECT_TRUE(placedAt(pages[1].body, -24, 3, 1, -1));
}

/* Each page has the scale of its own resolution, and -S takes the size of the
 * first page. */
TEST(Fax2PsDocument, EachPageHasItsOwnResolution)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input =
        files.write({handPage(), withResolution(handPage(), 144, 1, 144, 1)});
    const ToolResult plain = fax2ps({}, {input});
    ASSERT_EQ(plain.exitCode, 0) << plain.errors;
    std::vector<pstool::Page> pages = pstool::pages(plain.output);
    ASSERT_EQ(pages.size(), 2U);
    EXPECT_TRUE(placedAt(pages[1].body, 4, 2.25, 0.5, -0.5));
    const ToolResult scaled = fax2ps({"-S"}, {input});
    ASSERT_EQ(scaled.exitCode, 0) << scaled.errors;
    pages = pstool::pages(scaled.output);
    ASSERT_EQ(pages.size(), 2U);
    EXPECT_TRUE(placedAt(pages[1].body, 0, 3, 1, -1));
}

/* A page which is not a fax page is left out, with its directory number. */
TEST(Fax2PsDocument, APageWhichIsNotFaxIsSkipped)
{
    SKIP_WITHOUT_G3();
    Image grey;
    Files files;
    const std::string input = files.write({grey, handPage(), grey, barPage()});
    const ToolResult result = fax2ps({}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.errors,
              input + ": directory 0 is not a CCITT fax image, skipped\n" +
                  input + ": directory 2 is not a CCITT fax image, skipped\n");
    EXPECT_EQ(documentPixels(result), (Document{handPixels(), barPixels()}));
}

/* -------------------------------- -p ------------------------------------- */

/* Pages are counted from 1, printed in order and numbered anew. */
TEST(Fax2PsSelect, ByDirectory)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = threePages(files);
    const ToolResult one = fax2ps({"-p", "2"}, {input});
    EXPECT_EQ(one.exitCode, 0) << one.errors;
    EXPECT_EQ(one.errors, counting(input));
    EXPECT_EQ(documentPixels(one), Document{barPixels()});
    EXPECT_EQ(pstool::commentValues(one.output, "Page"),
              std::vector<std::string>{"1 1"});

    const ToolResult several = fax2ps({"-p", "3", "-p", "1"}, {input});
    EXPECT_EQ(several.exitCode, 0) << several.errors;
    EXPECT_EQ(documentPixels(several), (Document{handPixels(), blackPixels()}));

    const ToolResult twice = fax2ps({"-p2", "-p2"}, {input});
    EXPECT_EQ(twice.exitCode, 0) << twice.errors;
    EXPECT_EQ(documentPixels(twice), (Document{barPixels(), barPixels()}));
}

/* -p applies to each input file. */
TEST(Fax2PsSelect, InEachFile)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string first = threePages(files, "a.tif");
    const std::string second = files.write({barPage()}, "b.tif");
    const ToolResult result = fax2ps({"-p", "1"}, {first, second});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, counting(first) + counting(second));
    EXPECT_EQ(documentPixels(result), (Document{handPixels(), barPixels()}));
}

TEST(Fax2PsSelect, APageWhichDoesNotExist)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = threePages(files);
    const ToolResult result = fax2ps({"-p", "4", "-p", "1"}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.errors, counting(input) + noPage(input, 4));
    EXPECT_EQ(documentPixels(result), Document{handPixels()});

    /* A page which is only missing: no output at all. */
    EXPECT_TRUE(tifftest::ranExactly(fax2ps({"-p", "9"}, {input}), 1, "",
                                     counting(input) + noPage(input, 9)));
    /* 0 is no page either. */
    EXPECT_TRUE(tifftest::ranExactly(fax2ps({"-p", "0"}, {input}), 1, "",
                                     counting(input) + noPage(input, 0)));
}

/* Pages are found by PageNumber, counting from 0, and not by their place. */
TEST(Fax2PsSelect, ByPageNumber)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write({withPageNumber(handPage(), 0, 3),
                                           withPageNumber(barPage(), 1, 3),
                                           withPageNumber(blackPage(), 2, 3)});
    const ToolResult result = fax2ps({"-p", "3", "-p", "2"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(documentPixels(result), (Document{barPixels(), blackPixels()}));

    const std::string other = files.write(
        {withPageNumber(handPage(), 4, 9), withPageNumber(barPage(), 7, 9)},
        "other.tif");
    const ToolResult found = fax2ps({"-p", "8"}, {other});
    EXPECT_EQ(found.exitCode, 0) << found.errors;
    EXPECT_EQ(documentPixels(found), Document{barPixels()});
    EXPECT_EQ(fax2ps({"-p", "2"}, {other}).exitCode, 1);
}

/* A page which is not found leaves the file at its last directory, so the
 * pages after it in the sorted list are not found either: here "-p 0" before
 * "-p 1".
 * See issue #1311. */
TEST(Fax2PsSelect, APageNotFoundLosesTheLaterOnes)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write(
        {withPageNumber(handPage(), 0, 2), withPageNumber(barPage(), 1, 2)});
    EXPECT_EQ(fax2ps({"-p", "1"}, {input}).exitCode, 0);
    EXPECT_TRUE(tifftest::ranExactly(fax2ps({"-p", "0", "-p", "1"}, {input}), 1,
                                     "", noPage(input, 0) + noPage(input, 1)));
}

/* The search goes forward only: with the numbers out of order "-p 2" is not
 * found after "-p 1".
 * See issue #1311. */
TEST(Fax2PsSelect, PageNumbersOutOfOrder)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = files.write(
        {withPageNumber(handPage(), 1, 2), withPageNumber(barPage(), 0, 2)});
    const ToolResult alone = fax2ps({"-p", "2"}, {input});
    EXPECT_EQ(alone.exitCode, 0) << alone.errors;
    EXPECT_EQ(documentPixels(alone), Document{handPixels()});

    const ToolResult both = fax2ps({"-p", "1", "-p", "2"}, {input});
    EXPECT_EQ(both.exitCode, 1);
    EXPECT_EQ(both.errors, noPage(input, 2));
    EXPECT_EQ(documentPixels(both), Document{barPixels()});
}

/* The search stops at a directory without a PageNumber.
 * See issue #1311. */
TEST(Fax2PsSelect, ADirectoryWithoutPageNumberStopsTheSearch)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input =
        files.write({withPageNumber(handPage(), 0, 3), barPage(),
                     withPageNumber(blackPage(), 2, 3)});
    EXPECT_TRUE(tifftest::ranExactly(fax2ps({"-p", "3"}, {input}), 1, "",
                                     noPage(input, 3)));
}

/* A page is chosen which is not a fax page: it is reported as such. */
TEST(Fax2PsSelect, AChosenPageWhichIsNotFax)
{
    SKIP_WITHOUT_G3();
    Image grey;
    Files files;
    const std::string input = files.write({handPage(), grey});
    EXPECT_TRUE(tifftest::ranExactly(
        fax2ps({"-p", "2"}, {input}), 1, "",
        counting(input) + input +
            ": directory 1 is not a CCITT fax image, skipped\n"));
}

/* ---------------------------- standard input ----------------------------- */

#ifndef _WIN32
/* The TIFF is copied to a temporary file byte for byte.  On Windows the
 * bytes of a fax TIFF might be altered on the way through standard input,
 * which the tool makes binary only where setmode() is found. */
TEST(Fax2PsStdin, ReadsATiff)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = threePages(files);
    const ToolResult result = tifftest::runToolWithStdin("fax2ps", {}, input);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(documentPixels(result),
              (Document{handPixels(), barPixels(), blackPixels()}));
    EXPECT_EQ(pstool::commentValues(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "3"}));
}

/* The file is read in blocks of 16 KiB: the test image is longer than one. */
TEST(Fax2PsStdin, ReadsAFileOfSeveralBlocks)
{
    SKIP_WITHOUT_G3();
    Image image = handPage();
    /* The strip is long and most of it follows the last row. */
    image.data = toolinputs::Bytes(100000, 0);
    const toolinputs::Bytes strip = fax2tifftool::handG3();
    std::copy(strip.begin(), strip.end(), image.data.begin());
    Files files;
    const ToolResult result =
        tifftest::runToolWithStdin("fax2ps", {}, files.write({image}));
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(documentPixels(result), Document{handPixels()});
}

/* -p, -w and the other options work as with a file; the name of the input in
 * the messages about pages is "<stdin>". */
TEST(Fax2PsStdin, PageSelection)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input = threePages(files);
    const ToolResult result =
        tifftest::runToolWithStdin("fax2ps", {"-p", "2", "-p", "9"}, input);
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.errors, counting("<stdin>") + noPage("<stdin>", 9));
    EXPECT_EQ(documentPixels(result), Document{barPixels()});
}

/* The warnings of the file's tags name the temporary file "temp", not the
 * input.
 * See issue #1311. */
TEST(Fax2PsStdin, WarningsNameTheTemporaryFile)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input =
        files.write({fax2psinputs::withoutResolution(handPage())});
    const ToolResult result =
        tifftest::runToolWithStdin("fax2ps", {"-w"}, input);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors,
              "temp: Warning, No x-resolution, assuming 204 dpi.\n"
              "temp: Warning, No y-resolution, assuming 98 lpi.\n");
}

/* Standard input is not read when files are named. */
TEST(Fax2PsStdin, IsNotReadWhenAFileIsNamed)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string named = files.write({barPage()}, "named.tif");
    const std::string given = files.write({handPage()}, "given.tif");
    const ToolResult result =
        tifftest::runToolWithStdin("fax2ps", {named}, given);
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(documentPixels(result), Document{barPixels()});
}

TEST(Fax2PsStdin, NotATiff)
{
    Files files;
    const std::string input = files.writeFile({'x', 'y', 'z'}, "in.txt");
    const ToolResult result = tifftest::runToolWithStdin("fax2ps", {}, input);
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.output.empty()) << result.output;
    EXPECT_TRUE(contains(result.errors, "Can not open, or not a TIFF file.\n"))
        << result.errors;
}

/* A failure to read standard input is taken as its end: a directory, which
 * opens and cannot be read, gives the message of an empty input.
 * See issue #1311. */
TEST(Fax2PsStdin, AReadFailureIsTakenAsTheEnd)
{
    Files files;
    const tifftest::UnreadableDirectory directory(files.other("dir"));
    if (!directory.skipReason().empty())
    {
        GTEST_SKIP() << directory.skipReason();
    }
    const ToolResult result =
        tifftest::runToolWithStdin("fax2ps", {}, files.other("dir"));
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.output.empty()) << result.output;
    EXPECT_TRUE(contains(result.errors, "Can not open, or not a TIFF file.\n"))
        << result.errors;
}

/* The temporary file cannot take the whole of standard input: the run stops
 * with nothing written. */
TEST(Fax2PsStdin, FailedCopyFails)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    Files files;
    const std::string input =
        files.writeFile(toolinputs::Bytes(4096, 'x'), "in.tif");
    const ToolResult limited =
        tifftest::runTool(tifftest::toolPath("fax2ps"), {}, false, 1024, input);
    EXPECT_TRUE(tifftest::ranExactly(
        limited, 1, "", "Could not copy stdin to temporary file.\n"));
}
#endif
