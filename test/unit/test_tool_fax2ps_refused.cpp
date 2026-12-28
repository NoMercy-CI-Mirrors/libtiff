/*
 * The inputs which fax2ps refuses and the inputs whose data is damaged: the
 * messages, the exit status and what is still written.  Missing files,
 * unfitting images and missing pages are also tested in
 * test_tool_fax2ps.cpp.
 */

#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tool_fax2ps.h"

using fax2psinputs::faxImage;
using fax2psinputs::handPage;
using fax2psinputs::Image;
using fax2psinputs::withResolution;
using fax2pstool::documentPixels;
using fax2pstool::fax2ps;
using fax2pstool::Files;
using fax2pstool::handPixels;
using fax2pstool::onlyPage;
using fax2pstool::pagePixels;
using fax2pstool::rowData;
using tifftest::contains;
using tifftest::ToolResult;

#define SKIP_WITHOUT_G3() SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT")

namespace
{

using Document = std::vector<std::vector<std::string>>;

std::string notFax(const std::string &path, int directory = 0)
{
    return path + ": directory " + std::to_string(directory) +
           " is not a CCITT fax image, skipped\n";
}

/* The run refused the image at @p path: status 1, nothing written, and the
 * message.  A build without the codec of the image says so too. */
testing::AssertionResult refusesAsNotFax(const ToolResult &result,
                                         const std::string &path)
{
    if (!result.output.empty())
    {
        return testing::AssertionFailure() << result.output;
    }
    return tifftest::failsWith(result, 1, notFax(path));
}

/* A one-dimensional Group 3 page of 16 pixels with the lines @p lines. */
Image linesPage(const std::vector<std::string> &lines)
{
    return faxImage(16, static_cast<uint32_t>(lines.size()),
                    {fax2tifftool::packBits(fax2tifftool::g3Lines(lines))});
}

} // namespace

/* ------------------------------ not a fax -------------------------------- */

/* Only compressions 2, 3 and 4 are taken: none, LZW, PackBits and Deflate are
 * not. */
TEST(Fax2PsRefused, OtherCompressions)
{
    for (const uint16_t compression :
         {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_PACKBITS,
          COMPRESSION_ADOBE_DEFLATE})
    {
        Files files;
        const std::string input = files.write(
            {faxImage(16, 3, {toolinputs::Bytes(6, 0)}, compression)});
        EXPECT_TRUE(refusesAsNotFax(fax2ps({}, {input}), input)) << compression;
    }
}

/* Compression 32771 is the word-aligned modified Huffman of TIFF, a CCITT
 * scheme which the library decodes: fax2ps does not take it.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsRefused, WordAlignedModifiedHuffman)
{
    using fax2tifftool::kBarCodes;
    using fax2tifftool::kBlackCodes;
    using fax2tifftool::kWhiteCodes;
    /* Each row's code words are padded to two bytes. */
    toolinputs::Bytes strip = fax2psinputs::rleStrip(
        {std::string(kWhiteCodes) + std::string(10, '0'),
         std::string(kBarCodes) + std::string(2, '0'),
         std::string(kBlackCodes) + std::string(14, '0')});
    Files files;
    const std::string input =
        files.write({faxImage(16, 3, {strip}, COMPRESSION_CCITTRLEW)});
    EXPECT_TRUE(refusesAsNotFax(fax2ps({}, {input}), input));
}

/* ------------------------------- damaged --------------------------------- */

/* A row of no code word is reported and drawn white; the run succeeds.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsRefused, ABadCodeWordSucceeds)
{
    SKIP_WITHOUT_G3();
    using fax2tifftool::kBarCodes;
    using fax2tifftool::kBlackCodes;
    Files files;
    const std::string input =
        files.write({linesPage({kBarCodes, "0000000010000000", kBlackCodes})});
    const ToolResult result = fax2ps({}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Bad code word at line 1"))
        << result.errors;
    EXPECT_EQ(documentPixels(result),
              (Document{{"....########", "", "################"}}));
}

/* 9000 rows of no code word: more than the 8192 at which the decoder counts
 * out, and every row is drawn, as the count is reset for each strip and tested
 * only when a strip is begun. */
TEST(Fax2PsRefused, ManyDamagedRowsAreAllDrawn)
{
    SKIP_WITHOUT_G3();
    const Image image =
        linesPage(std::vector<std::string>(9000, "0000000010000000"));
    Files files;
    const ToolResult result = fax2ps({}, {files.write({image})});
    EXPECT_EQ(result.exitCode, 0) << result.errors.substr(0, 400);
    const std::vector<pstool::Page> pages = pstool::pages(result.output);
    ASSERT_EQ(pages.size(), 1U);
    EXPECT_EQ(rowData(pages[0].body).size(), 9000U);
}

/* A strip without EOL codes sets the decoder to expect none, which lasts for
 * the strips after it: a following strip with EOL codes is drawn wrongly, with
 * status 0 and no message.  The library's behaviour: see the fax2tiff
 * findings.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsRefused, TheNoEolModeLastsForTheStripsAfter)
{
    SKIP_WITHOUT_G3();
    using fax2tifftool::kBarCodes;
    using fax2tifftool::kBlackCodes;
    using fax2tifftool::kWhiteCodes;
    const Image image =
        faxImage(16, 6,
                 {fax2tifftool::packBits(std::string(kWhiteCodes) + kBarCodes +
                                         kBlackCodes),
                  fax2tifftool::handG3()});
    Files files;
    const std::string body = onlyPage(fax2ps({}, {files.write({image})}));
    const std::vector<std::string> pixels = pagePixels(body);
    ASSERT_EQ(pixels.size(), 6U);
    EXPECT_EQ((std::vector<std::string>(pixels.begin(), pixels.begin() + 3)),
              handPixels());
    const std::vector<std::string> data = rowData(body);
    EXPECT_EQ((std::vector<std::string>(data.begin() + 3, data.end())),
              (std::vector<std::string>{"", "jk ", ""}));
}

/* The same strip with EOL codes in a later file is drawn rightly: the mode is
 * that of the file. */
TEST(Fax2PsRefused, TheNoEolModeDoesNotReachTheNextFile)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string first = files.write(
        {faxImage(16, 3, {fax2tifftool::handG3WithoutEol()})}, "noeol.tif");
    const std::string second = files.write({handPage()}, "page.tif");
    const ToolResult result = fax2ps({}, {first, second});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(documentPixels(result), (Document{handPixels(), handPixels()}));
}

/* A strip which cannot be read is reported; the rows of the others are
 * written and the run fails. */
TEST(Fax2PsRefused, AStripWhichCannotBeRead)
{
    SKIP_WITHOUT_G3();
    Image image =
        faxImage(16, 6, {fax2tifftool::handG3(), fax2tifftool::handG3()});
    image.badStrip = 1;
    Files files;
    const std::string input = files.write({image});
    const ToolResult result = fax2ps({}, {input});
    EXPECT_EQ(result.exitCode, 1);
    /* The library names the strip or the scanline, with the file mapped or
     * not. */
    EXPECT_TRUE(contains(result.errors, "TIFFFillStrip: Read error"))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, "got 0 bytes, expected 10."))
        << result.errors;
    EXPECT_EQ(documentPixels(result), (Document{handPixels()}));
    EXPECT_EQ(pstool::commentValues(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "1"}));
}

/* A tiled image cannot be read by strips: it gives a page with no rows, which
 * is counted.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsRefused, ATiledImageGivesABlankPage)
{
    SKIP_WITHOUT_G3();
    Image image = faxImage(16, 16, {fax2tifftool::handG3()});
    image.tiled = true;
    Files files;
    const std::string input = files.write({image});
    const ToolResult result = fax2ps({}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(
        contains(result.errors, "Can not read scanlines from a tiled image"))
        << result.errors;
    const std::vector<pstool::Page> pages = pstool::pages(result.output);
    ASSERT_EQ(pages.size(), 1U);
    EXPECT_TRUE(rowData(pages[0].body).empty());
    EXPECT_EQ(pstool::commentValues(result.output, "Pages"),
              (std::vector<std::string>{"(atend)", "1"}));
}

/* A second directory which the library cannot read ends the file without a
 * failure.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Fax2PsRefused, ADirectoryWhichCannotBeReadSucceeds)
{
    SKIP_WITHOUT_G3();
    Image broken = handPage();
    broken.entries.push_back(toolinputs::longEntry(TIFFTAG_IMAGEWIDTH, {0}));
    Files files;
    const std::string input = files.write({handPage(), broken});
    const ToolResult result = fax2ps({}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors,
                         "TIFFReadDirectory: Cannot handle zero scanline "
                         "size."))
        << result.errors;
    EXPECT_EQ(documentPixels(result), (Document{handPixels()}));
}

/* A resolution of 2.3e-10 pixels per inch gives a page too large for the int
 * of the BoundingBox: CI's sanitizers stop the tool in printHeader() of
 * tools/fax2ps/page.c, with
 * "4.9478e+12 is outside the range of representable values of type 'int'".
 * Reproduce with a TIFF whose XResolution is 1/4294967295.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(Fax2PsRefused, DISABLED_ResolutionTooSmallForTheBoundingBox)
{
    SKIP_WITHOUT_G3();
    Files files;
    const std::string input =
        files.write({withResolution(handPage(), 1, 0xFFFFFFFFU, 98, 1)});
    const ToolResult result = fax2ps({}, {input});
    EXPECT_FALSE(result.signalled);
    EXPECT_FALSE(contains(result.output, "2147483647")) << result.output;
}

/* -------------------------------- inputs --------------------------------- */

TEST(Fax2PsRefused, EachInputWhichCannotBeOpenedIsNamed)
{
    Files files;
    const std::string empty = files.writeFile({}, "empty.tif");
    const std::string text = files.writeFile({'x'}, "text.tif");
    const std::string missing = files.other("no_such.tif");
    const ToolResult result = fax2ps({}, {empty, text, missing});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.output.empty()) << result.output;
    for (const std::string &path : {empty, text, missing})
    {
        EXPECT_TRUE(contains(result.errors,
                             path + ": Can not open, or not a TIFF file.\n"))
            << result.errors;
    }
}

#ifndef _WIN32
TEST(Fax2PsRefused, AnInputWithoutReadPermission)
{
    Files files;
    const std::string input = files.write({handPage()});
    std::error_code ec;
    std::filesystem::permissions(input, std::filesystem::perms::none, ec);
    ASSERT_FALSE(ec);
    if (tifftest::canBeRead(input))
    {
        GTEST_SKIP() << "the file can be read all the same";
    }
    const ToolResult result = fax2ps({}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors,
                         input + ": Can not open, or not a TIFF file.\n"))
        << result.errors;
}

TEST(Fax2PsRefused, ADirectoryAsInput)
{
    Files files;
    const tifftest::UnreadableDirectory directory(files.other("dir"));
    if (!directory.skipReason().empty())
    {
        GTEST_SKIP() << directory.skipReason();
    }
    const ToolResult result = fax2ps({}, {files.other("dir")});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.output.empty()) << result.output;
    EXPECT_TRUE(contains(result.errors, "Can not open, or not a TIFF file."))
        << result.errors;
}
#endif
