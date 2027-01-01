/*
 * Black-box tests of how the tiffinfo command-line tool traverses and
 * selects directories; see test_tool_tiffinfo.cpp.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_tiffinfo.h"

using namespace tiffinfotool;
using tifftest::ErrorCapture;
using tifftest::RawTiff;
using tifftest::ToolResult;

namespace
{

/* Write a file of 1-row greyscale directories with the given widths. */
void writeMultiDirFile(const std::string &path,
                       const std::vector<uint32_t> &widths)
{
    ErrorCapture cap;
    TiffPtr tif(TIFFOpenExt(path.c_str(), "w", cap.options()));
    ASSERT_NE(tif, nullptr);
    for (uint32_t width : widths)
    {
        ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), width, 1, 1));
        std::vector<uint8_t> row(width, 0x40);
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), 0, 0), 1);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
    tif.reset();
    EXPECT_TRUE(cap.errors().empty());
}

/* The "(decimal)" directory offsets of each directory header, in order. */
std::vector<uint64_t> directoryOffsets(const std::string &text)
{
    std::vector<uint64_t> offsets;
    const std::string key = "TIFF Directory at offset 0x";
    for (size_t pos = text.find(key); pos != std::string::npos;
         pos = text.find(key, pos + key.size()))
    {
        const size_t open = text.find('(', pos);
        if (open == std::string::npos)
        {
            break;
        }
        offsets.push_back(std::strtoull(text.c_str() + open + 1, nullptr, 10));
    }
    return offsets;
}

/* ===================================================================
 * Directory traversal and selection
 * =================================================================== */

TEST(TiffinfoDirectories, MultiDirectoryFileListsEveryDirectory)
{
    TempFile file("tiffinfo-multidir.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectLinesInOrder(result.output, {
                                          "=== TIFF directory 0 ===",
                                          "  Image Width: 4 Image Length: 1",
                                          "=== TIFF directory 1 ===",
                                          "  Image Width: 5 Image Length: 1",
                                          "=== TIFF directory 2 ===",
                                          "  Image Width: 6 Image Length: 1",
                                      });
    EXPECT_EQ(countOf(result.output, "=== TIFF directory"), 3u);
}

TEST(TiffinfoDirectories, NumericOptionSelectsOneDirectory)
{
    TempFile file("tiffinfo-dirnum.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));

    const ToolResult result = runTiffinfo({"-1", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_TRUE(hasLine(result.output, "  Image Width: 5 Image Length: 1"))
        << result.output;
    EXPECT_EQ(result.output.find("Image Width: 4"), std::string::npos);
    EXPECT_EQ(result.output.find("Image Width: 6"), std::string::npos);
    /* Surprise: with a selected directory the "=== TIFF directory N ==="
     * banner is not printed, so the output does not say which directory
     * it shows. */
    EXPECT_EQ(result.output.find("=== TIFF directory"), std::string::npos)
        << result.output;
}

TEST(TiffinfoDirectories, OutOfRangeDirectoryNumberFailsWithDiagnostic)
{
    TempFile file("tiffinfo-dirrange.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));

    /* Regression test for #1018: selecting a directory past the end of
     * the chain used to print nothing at all and exit 0. */
    const ToolResult result = runTiffinfo({"-9", file.path()});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_NE(result.errors.find("Directory 9 does not exist"),
              std::string::npos)
        << result.errors;
}

TEST(TiffinfoDirectories, MultiDigitDirectoryNumberSelectsOneDirectory)
{
    TempFile file("tiffinfo-dirmulti.tif");
    std::vector<uint32_t> widths;
    for (uint32_t w = 1; w <= 13; w++)
    {
        widths.push_back(w);
    }
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), widths));

    const ToolResult result = runTiffinfo({"-12", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_TRUE(hasLine(result.output, "  Image Width: 13 Image Length: 1"))
        << result.output;
    EXPECT_EQ(countOf(result.output, "Image Width:"), 1u) << result.output;

    /* Digits in separate arguments are separate numbers: the last wins. */
    const ToolResult last = runTiffinfo({"-12", "-3", file.path()});
    EXPECT_EQ(last.exitCode, 0);
    EXPECT_TRUE(hasLine(last.output, "  Image Width: 4 Image Length: 1"))
        << last.output;
    EXPECT_EQ(countOf(last.output, "Image Width:"), 1u) << last.output;

    /* A digit after another option letter in the same argument. */
    const ToolResult combined = runTiffinfo({"-s10", file.path()});
    EXPECT_EQ(combined.exitCode, 0);
    EXPECT_TRUE(hasLine(combined.output, "  Image Width: 11 Image Length: 1"))
        << combined.output;
    EXPECT_NE(combined.output.find("  1 Strips:"), std::string::npos)
        << combined.output;
}

TEST(TiffinfoDirectories, DirectoryNumberAfterFileNameSelectsOneDirectory)
{
    TempFile file("tiffinfo-dirafter.tif");
    std::vector<uint32_t> widths;
    for (uint32_t w = 1; w <= 13; w++)
    {
        widths.push_back(w);
    }
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), widths));

    /* Only a permuting getopt() (glibc) accepts options after an operand;
     * the others stop at the file name and take "-1" as a second file. */
    const ToolResult probe = runTiffinfo({file.path(), "-1"});
    if (probe.exitCode != 0)
    {
        GTEST_SKIP() << "getopt() does not permute arguments";
    }
    EXPECT_TRUE(hasLine(probe.output, "  Image Width: 2 Image Length: 1"))
        << probe.output;

    /* Regression test: glibc skips the operand before returning the first
     * digit, which was taken as the last letter of its argument, so this
     * selected directory 2. */
    const ToolResult result = runTiffinfo({file.path(), "-12"});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_TRUE(hasLine(result.output, "  Image Width: 13 Image Length: 1"))
        << result.output;
    EXPECT_EQ(countOf(result.output, "Image Width:"), 1u) << result.output;

    const ToolResult combined = runTiffinfo({file.path(), "-s10"});
    EXPECT_EQ(combined.exitCode, 0);
    EXPECT_TRUE(hasLine(combined.output, "  Image Width: 11 Image Length: 1"))
        << combined.output;
    EXPECT_NE(combined.output.find("  1 Strips:"), std::string::npos)
        << combined.output;
}

TEST(TiffinfoDirectories, TooLargeDirectoryNumberIsRejected)
{
    TempFile file("tiffinfo-dirhuge.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4}));

    /* Regression test for #965: the number used to be parsed with atoi()
     * and could overflow before being cast to tdir_t. */
    for (const char *arg :
         {"-99999999", "-4294967296", "-99999999999999999999"})
    {
        const ToolResult result = runTiffinfo({arg, file.path()});
        EXPECT_EQ(result.exitCode, 1) << arg;
        EXPECT_FALSE(result.signalled) << arg;
        EXPECT_TRUE(result.output.empty()) << arg << ": " << result.output;
        EXPECT_NE(result.errors.find("Directory number is too large"),
                  std::string::npos)
            << arg << ": " << result.errors;
    }
}

TEST(TiffinfoDirectories, OffsetOptionSelectsDirectoryByOffset)
{
    TempFile file("tiffinfo-diroff.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));

    /* Learn directory 1's offset from the full listing. */
    const ToolResult full = runTiffinfo({file.path()});
    const std::vector<uint64_t> offsets = directoryOffsets(full.output);
    ASSERT_EQ(offsets.size(), 3u) << full.output;

    const ToolResult result =
        runTiffinfo({"-o", std::to_string(offsets[1]), file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_TRUE(hasLine(result.output, "  Image Width: 5 Image Length: 1"))
        << result.output;
    EXPECT_EQ(result.output.find("Image Width: 4"), std::string::npos);
    EXPECT_EQ(result.output.find("=== TIFF directory"), std::string::npos);
}

TEST(TiffinfoDirectories, UnreadableOffsetFailsWithDiagnostic)
{
    TempFile file("tiffinfo-badoff.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));

    /* Regression test for #1018: an offset past the end of the file. */
    const ToolResult result = runTiffinfo({"-o", "1000000", file.path()});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_EQ(result.output.find("Image Width:"), std::string::npos)
        << result.output;
    EXPECT_NE(result.errors.find("Cannot read directory at offset 1000000"),
              std::string::npos)
        << result.errors;
}

TEST(TiffinfoDirectories, ExifAndGpsDirectoriesArePrinted)
{
    TempFile file("tiffinfo-exif.tif");
    {
        ErrorCapture cap;
        TiffPtr tif(TIFFOpenExt(file.path().c_str(), "w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), 4, 1, 1));
        uint8_t pixels[4] = {1, 2, 3, 4};
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels, 4), 4);
        /* Placeholder pointers, then the custom directories, then the
         * real pointers (the TIFFCustomDirectory(3tiff) sequence). */
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_EXIFIFD, uint64_t{0}), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_GPSIFD, uint64_t{0}), 1);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);

        ASSERT_EQ(TIFFCreateEXIFDirectory(tif.get()), 0);
        const uint8_t exifVersion[4] = {'0', '2', '3', '1'};
        ASSERT_EQ(TIFFSetField(tif.get(), EXIFTAG_EXIFVERSION, exifVersion), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), EXIFTAG_EXPOSURETIME, 0.125), 1);
        uint64_t exifOff = 0;
        ASSERT_EQ(TIFFWriteCustomDirectory(tif.get(), &exifOff), 1);

        ASSERT_EQ(TIFFCreateGPSDirectory(tif.get()), 0);
        const uint8_t gpsVersion[4] = {2, 3, 0, 0};
        ASSERT_EQ(TIFFSetField(tif.get(), GPSTAG_VERSIONID, gpsVersion), 1);
        uint64_t gpsOff = 0;
        ASSERT_EQ(TIFFWriteCustomDirectory(tif.get(), &gpsOff), 1);

        ASSERT_EQ(TIFFSetDirectory(tif.get(), 0), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_EXIFIFD, exifOff), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_GPSIFD, gpsOff), 1);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
    }

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    /* Note the trailing space in the two banner lines. */
    expectLinesInOrder(result.output,
                       {
                           "=== TIFF directory 0 ===",
                           "  Image Width: 4 Image Length: 1",
                           "--- EXIF directory within directory 0 ",
                           "  ExifVersion: 0x30,0x32,0x33,0x31",
                           "--- GPS directory within directory 0 ",
                           "  VersionID: 2,3,0,0",
                       });
    EXPECT_TRUE(hasLine(result.output, "  ExposureTime: 0.125000"))
        << result.output;
}

TEST(TiffinfoDirectories, SubIfdChainIsPrinted)
{
    TempFile file("tiffinfo-subifd.tif");
    ASSERT_NO_FATAL_FAILURE(writeSubIfdFile(file.path()));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectInOrder(result.output,
                  {
                      "=== TIFF directory 0 ===",
                      "  Image Width: 4 Image Length: 1",
                      "  SubIFD Offsets:",
                      // NOLINTNEXTLINE(bugprone-suspicious-missing-comma)
                      "--- SubIFD image descriptor tag within TIFF directory "
                      "0 with array of 1 SubIFD chains ---",
                      "--- SubIFD 0 of chain 0 at offset 0x",
                      "  Image Width: 2 Image Length: 1",
                  });
    /* The SubIFD is not part of the main chain. */
    EXPECT_EQ(result.output.find("=== TIFF directory 1 ==="), std::string::npos)
        << result.output;
}

/* The limit is TIFF_MAX_DIR_COUNT, a configure option (max-dir-count),
 * whose default of 1048576 directories the numbers here assume. */
TEST(TiffinfoDirectories, LargestDirectoryNumber)
{
    const TempFile file("tiffinfo-dirlimit.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4}));

    const ToolResult largest = runTiffinfo({"-1048575", file.path()});
    EXPECT_EQ(largest.exitCode, 1);
    EXPECT_EQ(largest.output, "");
    EXPECT_EQ(largest.errors, "tiffinfo: " + file.path() +
                                  ": Directory 1048575 does not exist or "
                                  "cannot be read.\n");

    const ToolResult beyond = runTiffinfo({"-1048576", file.path()});
    EXPECT_EQ(beyond.exitCode, 1);
    EXPECT_EQ(beyond.output, "");
    EXPECT_EQ(beyond.errors, "tiffinfo: Directory number is too large "
                             "(maximum 1048575).\n");

    const ToolResult zero = runTiffinfo({"-0", file.path()});
    EXPECT_EQ(zero.exitCode, 0) << zero.errors;
    EXPECT_TRUE(hasLine(zero.output, "  Image Width: 4 Image Length: 1"));
}

/* A digit which follows another letter starts the number again. */
TEST(TiffinfoDirectories, DigitsSeparatedByALetterAreTwoNumbers)
{
    const TempFile file("tiffinfo-digits.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));

    const ToolResult result = runTiffinfo({"-1s2", file.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(hasLine(result.output, "  Image Width: 6 Image Length: 1"))
        << result.output;
    EXPECT_EQ(countOf(result.output, "Image Width:"), 1U) << result.output;
}

TEST(TiffinfoDirectories, DirectoryNumberTakesPrecedenceOverOffset)
{
    const TempFile file("tiffinfo-both.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(file.path(), {4, 5, 6}));
    const std::vector<uint64_t> offsets =
        directoryOffsets(runTiffinfo({file.path()}).output);
    ASSERT_EQ(offsets.size(), 3U);
    const std::string offset = std::to_string(offsets[2]);

    for (const std::vector<std::string> &args :
         {std::vector<std::string>{"-1", "-o", offset, file.path()},
          {"-o", offset, "-1", file.path()}})
    {
        const ToolResult result = runTiffinfo(args);
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_TRUE(hasLine(result.output, "  Image Width: 5 Image Length: 1"))
            << result.output;
        EXPECT_EQ(countOf(result.output, "Image Width:"), 1U) << result.output;
    }
}

TEST(TiffinfoDirectories, SelectionAppliesToEveryFile)
{
    const TempFile one("tiffinfo-select-one.tif");
    const TempFile two("tiffinfo-select-two.tif");
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(one.path(), {4}));
    ASSERT_NO_FATAL_FAILURE(writeMultiDirFile(two.path(), {5, 6}));

    const ToolResult result = runTiffinfo({"-1", one.path(), two.path()});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.errors, "tiffinfo: " + one.path() +
                                 ": Directory 1 does not exist or cannot be "
                                 "read.\n");
    expectLinesInOrder(result.output,
                       {"File " + one.path() + ":", "File " + two.path() + ":",
                        "  Image Width: 6 Image Length: 1"});

    const std::vector<uint64_t> offsets =
        directoryOffsets(runTiffinfo({two.path()}).output);
    ASSERT_EQ(offsets.size(), 2U);
    const ToolResult byOffset =
        runTiffinfo({"-o", std::to_string(offsets[1]), two.path(), two.path()});
    EXPECT_EQ(byOffset.exitCode, 0) << byOffset.errors;
    EXPECT_EQ(countOf(byOffset.output, "  Image Width: 6 Image Length: 1"), 2U)
        << byOffset.output;
}

/* A main directory with a marked EXIF and GPS directory and one SubIFD:
 * the offsets of the three, in that order. */
std::vector<uint64_t> writeLinkedFile(const std::string &path)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    RawTiff::IfdOptions unlinked;
    unlinked.linkFromPrevious = false;
    const uint64_t exif =
        raw.addIfd({raw.entryShort(EXIFTAG_FLASH, {1})}, unlinked);
    const uint64_t gps =
        raw.addIfd({raw.entryShort(GPSTAG_DIFFERENTIAL, {1})}, unlinked);
    Layout layout;
    layout.width = 2;
    layout.length = 1;
    const uint64_t sub = addImage(raw, layout, {{9, 8}}, {}, {}, unlinked);
    layout.width = 4;
    addImage(raw, layout, {{1, 2, 3, 4}}, {},
             {raw.entryLong(TIFFTAG_SUBIFD, {static_cast<uint32_t>(sub)}),
              raw.entryLong(TIFFTAG_EXIFIFD, {static_cast<uint32_t>(exif)}),
              raw.entryLong(TIFFTAG_GPSIFD, {static_cast<uint32_t>(gps)})});
    writeBytes(path, raw.bytes());
    return {exif, gps, sub};
}

/* -<number> and -o show one directory, and follow nothing from it. */
TEST(TiffinfoDirectories, SelectedDirectoryIsPrintedAlone)
{
    const TempFile file("tiffinfo-alone.tif");
    const std::vector<uint64_t> offsets = writeLinkedFile(file.path());
    const ToolResult all = runTiffinfo({file.path()});
    EXPECT_EQ(all.exitCode, 0) << all.errors;
    EXPECT_EQ(countOf(all.output, "\n--- "), 4U) << all.output;

    const ToolResult number = runTiffinfo({"-0", file.path()});
    EXPECT_EQ(number.exitCode, 0) << number.errors;
    EXPECT_EQ(countOf(number.output, "--- "), 0U) << number.output;
    EXPECT_EQ(countOf(number.output, "Image Width:"), 1U) << number.output;

    /* A SubIFD can be selected by its offset, and its data is then read. */
    const ToolResult sub =
        runTiffinfo({"-d", "-o", std::to_string(offsets[2]), file.path()});
    EXPECT_EQ(sub.exitCode, 0) << sub.errors;
    EXPECT_TRUE(hasLine(sub.output, "  Image Width: 2 Image Length: 1"))
        << sub.output;
    EXPECT_NE(sub.output.find("Strip 0:\n 09 08\n"), std::string::npos)
        << sub.output;

    /* An EXIF or GPS directory holds no image, so cannot. */
    for (const size_t which : {0U, 1U})
    {
        const ToolResult result =
            runTiffinfo({"-o", std::to_string(offsets[which]), file.path()});
        EXPECT_EQ(result.exitCode, 1);
        EXPECT_EQ(result.output, "");
        EXPECT_TRUE(
            hasLine(result.errors, "tiffinfo: " + file.path() +
                                       ": Cannot read directory at offset " +
                                       std::to_string(offsets[which]) + "."))
            << result.errors;
    }
}

/* See issue #1327.  -D, -d and -r read
 * the data of the main directories only: bad data in a SubIFD goes
 * unnoticed. */
TEST(TiffinfoDirectories, SubIfdDataIsNotRead)
{
    const TempFile file("tiffinfo-subdata.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    RawTiff::IfdOptions unlinked;
    unlinked.linkFromPrevious = false;
    Layout layout;
    layout.rowsPerStrip = 1;
    const uint64_t sub = addImage(
        raw, layout, {missingChunk(4), missingChunk(4)}, {0, 1}, {}, unlinked);
    addImage(raw, layout, {Bytes(4, 1), Bytes(4, 2)}, {},
             {raw.entryLong(TIFFTAG_SUBIFD, {static_cast<uint32_t>(sub)})});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult result = runTiffinfo({"-d", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.errors, "");
    EXPECT_EQ(countOf(result.output, "Strip 0:"), 1U) << result.output;
    EXPECT_NE(result.output.find("--- SubIFD 0 of chain 0 at offset 0x"),
              std::string::npos)
        << result.output;
}

/* Each SubIFD offset starts a chain; EXIF and SubIFD tags within a SubIFD
 * are not followed. */
TEST(TiffinfoDirectories, SubIfdChainsAreFollowedButNotNested)
{
    const TempFile file("tiffinfo-chains.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    RawTiff::IfdOptions unlinked;
    unlinked.linkFromPrevious = false;
    Layout layout;
    layout.length = 1;
    layout.width = 1;
    const uint64_t nested = addImage(raw, layout, {{0}}, {}, {}, unlinked);
    layout.width = 2;
    const uint64_t first = addImage(
        raw, layout, {{0, 0}}, {},
        {raw.entryLong(TIFFTAG_SUBIFD, {static_cast<uint32_t>(nested)}),
         raw.entryLong(TIFFTAG_EXIFIFD, {static_cast<uint32_t>(nested)})},
        unlinked);
    layout.width = 3;
    const uint64_t second =
        addImage(raw, layout, {{0, 0, 0}}, {}, {}, unlinked);
    raw.setNextIfd(first, second);
    layout.width = 5;
    const uint64_t other =
        addImage(raw, layout, {Bytes(5, 0)}, {}, {}, unlinked);
    layout.width = 4;
    addImage(raw, layout, {Bytes(4, 0)}, {},
             {raw.entryLong(TIFFTAG_SUBIFD, {static_cast<uint32_t>(first),
                                             static_cast<uint32_t>(other)})});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    expectInOrder(result.output, {"  Image Width: 4 Image Length: 1",
                                  "with array of 2 SubIFD chains ---\n",
                                  "--- SubIFD 0 of chain 0 at offset 0x",
                                  "  Image Width: 2 Image Length: 1",
                                  "--- SubIFD 1 of chain 0 at offset 0x",
                                  "  Image Width: 3 Image Length: 1",
                                  "--- SubIFD 0 of chain 1 at offset 0x",
                                  "  Image Width: 5 Image Length: 1"});
    EXPECT_EQ(countOf(result.output, "Image Width:"), 4U) << result.output;
    /* The banner of the second directory of a chain repeats the offset of
     * the first. */
    /* See issue #1327. */
    char banner[64];
    std::snprintf(banner, sizeof(banner),
                  "chain 0 at offset 0x%x (%u):", static_cast<unsigned>(first),
                  static_cast<unsigned>(first));
    EXPECT_EQ(countOf(result.output, banner), 2U) << result.output;
}

/* A bad offset gives the banner and nothing below it, and the rest of the
 * file is still listed. */
TEST(TiffinfoDirectories, UnreadableLinkedDirectoriesDoNotStopTheListing)
{
    struct Case
    {
        uint16_t tag;
        const char *banner;
    };
    const Case cases[] = {
        {TIFFTAG_EXIFIFD, "--- EXIF directory within directory 0 \n\n"},
        {TIFFTAG_GPSIFD, "--- GPS directory within directory 0 \n\n"},
        {TIFFTAG_SUBIFD,
         "--- SubIFD image descriptor tag within TIFF directory 0 with array "
         "of 1 SubIFD chains ---\n\n"},
    };
    const TempFile file("tiffinfo-badlink.tif");
    for (const Case &c : cases)
    {
        RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
        Layout layout;
        addImage(raw, layout, {Bytes(8, 0)}, {},
                 {raw.entryLong(c.tag, {100000})});
        layout.width = 5;
        addImage(raw, layout, {Bytes(10, 0)});
        ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

        const ToolResult result = runTiffinfo({file.path()});
        EXPECT_EQ(result.exitCode, 1) << c.tag;
        expectInOrder(result.output, {c.banner, "=== TIFF directory 1 ===",
                                      "  Image Width: 5 Image Length: 2"});
        EXPECT_NE(result.errors.find("offset 100000."), std::string::npos)
            << result.errors;
    }
}

/* A chain which loops back is listed once. */
TEST(TiffinfoDirectories, DirectoryLoopIsListedOnce)
{
    const TempFile file("tiffinfo-loop.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    const uint64_t first = addImage(raw, layout, {Bytes(8, 0)});
    const uint64_t second = addImage(raw, layout, {Bytes(8, 0)});
    raw.setNextIfd(second, first);
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(countOf(result.output, "=== TIFF directory"), 2U)
        << result.output;
    EXPECT_NE(result.errors.find("IFD looping"), std::string::npos)
        << result.errors;

    const ToolResult third = runTiffinfo({"-2", file.path()});
    EXPECT_EQ(third.exitCode, 1);
    EXPECT_EQ(third.output, "");
}

/* An offset which is inside the file but not at a directory. */
TEST(TiffinfoDirectories, OffsetWhichIsNotADirectoryFails)
{
    const TempFile file("tiffinfo-notdir.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const Bytes zeros(16, 0);
    const uint64_t offset = raw.addData(zeros.data(), zeros.size());
    Layout layout;
    addImage(raw, layout, {Bytes(8, 0)});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult result =
        runTiffinfo({"-o", std::to_string(offset), file.path()});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.output, "");
    EXPECT_TRUE(
        hasLine(result.errors, "tiffinfo: " + file.path() +
                                   ": Cannot read directory at offset " +
                                   std::to_string(offset) + "."))
        << result.errors;
}

} // namespace
