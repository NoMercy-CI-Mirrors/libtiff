/*
 * Black-box tests of the tiffinfo command-line tool (tools/tiffinfo/).
 *
 * The tool is run as a child process through tool_runner.h, and the tests
 * pin its exit status, standard output and standard error.  Input files are
 * written with libtiff (or hand-assembled with RawTiff where the writer
 * would refuse to produce them) in the test's working directory, and
 * removed after each test.
 *
 * The tests characterise current behaviour; where it is surprising, a
 * "Surprise:" or "TODO(maintainer)" comment records the fact rather than
 * silently encoding it as desirable.  Diagnostics arrive on the child's
 * standard error, not through the library's handlers, so the tests assert
 * on ToolResult::errors directly.  The tests of this file and of
 * test_tool_tiffinfo_options.cpp look for discriminating substrings; many
 * in the other files compare a whole stream, so a change to the wording of
 * one of the tool's messages fails them.  A sanitizer-instrumented build
 * must pass the same assertions as a plain one, but for the tests which
 * skip themselves there.
 *
 * The tests are in several files, test_tool_tiffinfo*.cpp, one or more
 * suites each; tool_tiffinfo.h holds what they share.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_tiffinfo.h"

using namespace tiffinfotool;
using tifftest::ErrorCapture;
using tifftest::RawTiff;
using tifftest::ToolResult;

namespace
{

/* A two-strip greyscale file whose strip offsets point past end of file. */
void writeCorruptStripFile(const std::string &path)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {4}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {2}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {100000, 100004}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {4, 4}),
    });
    writeBytes(path, raw.bytes());
}

/* ===================================================================
 * Usage and exit contract
 * =================================================================== */

TEST(TiffinfoUsage, NoArgumentsFailsWithUsageOnStderr)
{
    const ToolResult result = runTiffinfo({});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_NE(result.errors.find("LIBTIFF, Version"), std::string::npos)
        << result.errors;
    EXPECT_NE(result.errors.find("usage: tiffinfo [options] input..."),
              std::string::npos)
        << result.errors;
    EXPECT_NE(result.errors.find("Display information about TIFF files"),
              std::string::npos)
        << result.errors;
}

TEST(TiffinfoUsage, HelpOptionPrintsUsageOnStdoutAndSucceeds)
{
    const ToolResult result = runTiffinfo({"-h"});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_NE(result.output.find("LIBTIFF, Version"), std::string::npos);
    EXPECT_NE(result.output.find("usage: tiffinfo [options] input..."),
              std::string::npos);
    EXPECT_NE(result.output.find(" -s\t\tdisplay strip offsets and byte "
                                 "counts"),
              std::string::npos)
        << result.output;
    EXPECT_NE(result.output.find(" -h\t\tdisplay this help and exit"),
              std::string::npos)
        << result.output;
    EXPECT_NE(result.output.find(" -A size\tset the cumulative checked "
                                 "allocation limit per TIFF in MiB"),
              std::string::npos)
        << result.output;
    EXPECT_NE(result.output.find(" -<number>\tdisplay only directory <number> "
                                 "(the first is 0)"),
              std::string::npos)
        << result.output;
    EXPECT_EQ(result.output.find(" -#"), std::string::npos) << result.output;
    EXPECT_NE(result.output.find(" -o offset\tdisplay only the directory at "
                                 "offset"),
              std::string::npos)
        << result.output;
}

TEST(TiffinfoUsage, UnknownOptionFailsWithUsage)
{
    const ToolResult result = runTiffinfo({"-Q", "whatever.tif"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    /* getopt()'s own message wording differs between platforms; the
     * usage text that follows it is the tool's own. */
    EXPECT_NE(result.errors.find("usage: tiffinfo [options] input..."),
              std::string::npos)
        << result.errors;
}

TEST(TiffinfoUsage, RemovedOptionsFailWithUsage)
{
    /* Regression test for #1019: -S, -l, -m and -v were accepted and
     * silently ignored, as remnants of historical options. */
    for (const char *opt : {"-S", "-l", "-m", "-v"})
    {
        const ToolResult result = runTiffinfo({opt, "whatever.tif"});
        EXPECT_EQ(result.exitCode, 1) << opt;
        EXPECT_FALSE(result.signalled) << opt;
        EXPECT_TRUE(result.output.empty()) << opt << ": " << result.output;
        EXPECT_NE(result.errors.find("usage: tiffinfo [options] input..."),
                  std::string::npos)
            << opt << ": " << result.errors;
    }
}

TEST(TiffinfoUsage, BadOptionArgumentsFailWithUsage)
{
    const ToolResult badOrder = runTiffinfo({"-f", "bogus", "whatever.tif"});
    EXPECT_EQ(badOrder.exitCode, 1);
    EXPECT_TRUE(badOrder.output.empty()) << badOrder.output;
    EXPECT_NE(badOrder.errors.find("usage: tiffinfo"), std::string::npos)
        << badOrder.errors;

    const ToolResult badLimit = runTiffinfo({"-M", "junk", "whatever.tif"});
    EXPECT_EQ(badLimit.exitCode, 1);
    EXPECT_TRUE(badLimit.output.empty()) << badLimit.output;
    EXPECT_NE(badLimit.errors.find("usage: tiffinfo"), std::string::npos)
        << badLimit.errors;

    const ToolResult negativeLimit = runTiffinfo({"-M", "-1", "whatever.tif"});
    EXPECT_EQ(negativeLimit.exitCode, 1);
    EXPECT_TRUE(negativeLimit.output.empty()) << negativeLimit.output;
    EXPECT_NE(negativeLimit.errors.find("usage: tiffinfo"), std::string::npos)
        << negativeLimit.errors;
}

TEST(TiffinfoUsage, MissingFileFailsWithDiagnostic)
{
    const ToolResult result = runTiffinfo({"tiffinfo-does-not-exist.tif"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_NE(result.errors.find("tiffinfo-does-not-exist.tif"),
              std::string::npos)
        << result.errors;
    /* POSIX TIFFOpen() reports strerror(ENOENT); the Win32 file I/O
     * path reports a plain "Cannot open". */
    const bool explained =
        result.errors.find("No such file or directory") != std::string::npos ||
        result.errors.find("Cannot open") != std::string::npos;
    EXPECT_TRUE(explained) << result.errors;
}

TEST(TiffinfoUsage, NonTiffInputFailsWithDiagnostic)
{
    TempFile file("tiffinfo-not-a-tiff.tif");
    const std::string text = "This is not a TIFF file at all.\n";
    ASSERT_NO_FATAL_FAILURE(
        writeBytes(file.path(), {text.begin(), text.end()}));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    /* "Not a TIFF file" or "Not a TIFF or MDI file", depending on
     * whether the build configures MDI support. */
    EXPECT_NE(result.errors.find("Not a TIFF"), std::string::npos)
        << result.errors;
    /* The magic number reported is the one read from the file ("Th"). */
    EXPECT_NE(result.errors.find("bad magic number 26708 (0x6854)"),
              std::string::npos)
        << result.errors;
}

/* ===================================================================
 * Default listing
 * =================================================================== */

TEST(TiffinfoListing, GreyscaleListingPrintsExpectedLines)
{
    TempFile file("tiffinfo-grey.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 1, 1, {0x00, 0x11, 0x22, 0x33},
                      [](TIFF *tif)
                      {
                          ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT,
                                                 uint16_t{SAMPLEFORMAT_UINT}),
                                    1);
                      }));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_NE(result.output.find("TIFF Directory at offset 0x"),
              std::string::npos)
        << result.output;
    expectLinesInOrder(result.output,
                       {
                           "=== TIFF directory 0 ===",
                           "  Image Width: 4 Image Length: 1",
                           "  Bits/Sample: 8",
                           "  Sample Format: unsigned integer",
                           "  Compression Scheme: None",
                           "  Photometric Interpretation: min-is-black",
                           "  Samples/Pixel: 1",
                           "  Rows/Strip: 1",
                           "  Planar Configuration: single image plane",
                       });
    /* The data is not read, let alone dumped, without -d/-D. */
    EXPECT_EQ(result.output.find("Strip 0:"), std::string::npos);
}

TEST(TiffinfoListing, RgbListingPrintsExpectedLines)
{
    TempFile file("tiffinfo-rgb.tif");
    {
        ErrorCapture cap;
        TiffPtr tif(TIFFOpenExt(file.path().c_str(), "w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGEWIDTH, uint32_t{2}), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_IMAGELENGTH, uint32_t{2}), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_BITSPERSAMPLE, uint16_t{8}),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SAMPLESPERPIXEL, uint16_t{3}),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC,
                               uint16_t{PHOTOMETRIC_RGB}),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                               uint16_t{COMPRESSION_NONE}),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PLANARCONFIG,
                               uint16_t{PLANARCONFIG_CONTIG}),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, uint32_t{2}),
                  1);
        uint8_t row[6] = {10, 20, 30, 40, 50, 60};
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row, 0, 0), 1);
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row, 1, 0), 1);
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
    }

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectLinesInOrder(result.output,
                       {
                           "=== TIFF directory 0 ===",
                           "  Image Width: 2 Image Length: 2",
                           "  Bits/Sample: 8",
                           "  Compression Scheme: None",
                           "  Photometric Interpretation: RGB color",
                           "  Samples/Pixel: 3",
                           "  Rows/Strip: 2",
                           "  Planar Configuration: single image plane",
                       });
}

TEST(TiffinfoListing, SamplesPerPixelIsPrintedInDecimal)
{
    /*
     * Regression test for #1033: TIFFPrintDirectory() printed the
     * samples-per-pixel count with PRIx16, so a 16-sample image was listed
     * as "Samples/Pixel: 10" with no indication of the base.  Like every
     * other count in the listing, it is now decimal.
     */
    TempFile file("tiffinfo-spp16.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const std::vector<uint8_t> pixel(16, 0x7F);
    const uint64_t data = raw.addData(pixel.data(), pixel.size());
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {1}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE,
                       {8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {16}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {16}),
    });
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(hasLine(result.output, "  Samples/Pixel: 16")) << result.output;
    /* The reader warns that the extra channels have no ExtraSamples tag;
     * the warning is incidental to this test. */
}

/* ===================================================================
 * Multiple inputs and robustness
 * =================================================================== */

TEST(TiffinfoRobustness, MultipleFilesAreListedInOrder)
{
    TempFile first("tiffinfo-multi-a.tif");
    TempFile second("tiffinfo-multi-b.tif");
    ASSERT_NO_FATAL_FAILURE(writeGreyFile(first.path(), 4, 1, 1, {1, 2, 3, 4}));
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(second.path(), 5, 1, 1, {1, 2, 3, 4, 5}));

    const ToolResult result = runTiffinfo({first.path(), second.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectLinesInOrder(result.output, {
                                          "File " + first.path() + ":",
                                          "  Image Width: 4 Image Length: 1",
                                          "File " + second.path() + ":",
                                          "  Image Width: 5 Image Length: 1",
                                      });
}

TEST(TiffinfoRobustness, FailingFileAmongMultipleSetsFailureStatus)
{
    TempFile good("tiffinfo-multi-good.tif");
    ASSERT_NO_FATAL_FAILURE(writeGreyFile(good.path(), 4, 1, 1, {1, 2, 3, 4}));

    /* The failure of the first (missing) file must survive the success
     * of the second: the exit status is sticky across inputs. */
    const ToolResult result =
        runTiffinfo({"tiffinfo-multi-missing.tif", good.path()});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_NE(result.errors.find("tiffinfo-multi-missing.tif"),
              std::string::npos)
        << result.errors;
    /* The per-file banner is printed before the open is attempted, so
     * the missing file still gets one, and the good file is still fully
     * listed. */
    expectLinesInOrder(result.output, {
                                          "File tiffinfo-multi-missing.tif:",
                                          "File " + good.path() + ":",
                                          "  Image Width: 4 Image Length: 1",
                                      });
}

TEST(TiffinfoRobustness, CorruptStripStopsUnlessIgnoreOptionGiven)
{
    TempFile file("tiffinfo-corrupt.tif");
    ASSERT_NO_FATAL_FAILURE(writeCorruptStripFile(file.path()));

    /* Without -D the bad strip data is never read: listing succeeds. */
    const ToolResult listing = runTiffinfo({file.path()});
    EXPECT_EQ(listing.exitCode, 0);
    EXPECT_TRUE(hasLine(listing.output, "  Image Width: 4 Image Length: 2"))
        << listing.output;

    /* The library names the strip which it cannot read only when it maps the
     * file, so the failed reads are counted. */
    const auto failedReads = [](const std::string &errors)
    {
        const std::string what = "got 0 bytes, expected 4.";
        size_t reads = 0;
        for (size_t at = errors.find(what); at != std::string::npos;
             at = errors.find(what, at + 1))
        {
            reads++;
        }
        return reads;
    };

    /* Reading stops at the first bad strip... */
    const ToolResult stopped = runTiffinfo({"-D", file.path()});
    EXPECT_EQ(stopped.exitCode, 1);
    EXPECT_EQ(failedReads(stopped.errors), 1U) << stopped.errors;
    EXPECT_TRUE(hasLine(stopped.output, "  Image Width: 4 Image Length: 2"));

    /* ...unless -i asks to continue, which reaches the second strip. */
    const ToolResult continued = runTiffinfo({"-i", "-D", file.path()});
    EXPECT_EQ(continued.exitCode, 1);
    EXPECT_EQ(failedReads(continued.errors), 2U) << continued.errors;
}

/* ====================================================================
 * Distributed reader files (ported from tiffinfo.sh and the CMake
 * add_reader_test invocations)
 * =================================================================== */

TEST(TiffinfoReader, FullFlagsOnExifGpsFile)
{
    const ToolResult result =
        runTiffinfo({"-c", "-D", "-d", "-j", "-s",
                     tifftest::imagePath("custom_dir_EXIF_GPS.tiff")});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    /* The EXIF and GPS custom directories are found and listed. */
    expectInOrder(result.output, {
                                     "EXIFIFDOffset: 738",
                                     "GPSIFDOffset: 444",
                                     "--- EXIF directory within directory 0",
                                     "TIFF Directory at offset 0x2e2 (738)",
                                     "--- GPS directory within directory 0",
                                     "TIFF Directory at offset 0x1bc (444)",
                                 });
}

TEST(TiffinfoReader, FullFlagsOnSixteenBitGreyscale)
{
    const ToolResult result =
        runTiffinfo({"-c", "-D", "-d", "-j", "-s",
                     tifftest::imagePath("minisblack-1c-16b.tiff")});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    expectInOrder(result.output, {
                                     "Bits/Sample: 16",
                                     "Strip ",
                                 });
}

TEST(TiffinfoReader, SubIfdChainsAreTraversed)
{
    /* The fixture's directories are LZW-compressed, and tiffinfo fails
     * on a directory whose codec is not configured. */
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }
    const ToolResult result =
        runTiffinfo({tifftest::imagePath("tiff_with_subifd_chain.tif")});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    expectInOrder(result.output,
                  {
                      "SubIFD Offsets:  1800  1324",
                      "--- SubIFD image descriptor tag within TIFF directory 0 "
                      "with array of 2 SubIFD chains ---",
                      "--- SubIFD 0 of chain 0 at offset 0x708 (1800):",
                      "--- SubIFD 0 of chain 1 at offset 0x52c (1324):",
                  });
}

TEST(TiffinfoCli, CumulatedAllocationLimit)
{
    const TempFile input("tool_tiffinfo_cumulated_allocation.tif");
    constexpr uint32_t rows = 80000;
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(input.path(), 1, rows, 1, std::vector<uint8_t>(rows, 7)));

    /* -D reads the data, for which the strip arrays are loaded whether or not
     * the library defers that. */
    const auto unrestricted = runTiffinfo({"-M", "1", "-D", input.path()});
    ASSERT_EQ(unrestricted.exitCode, 0) << unrestricted.errors;

    const auto limited =
        runTiffinfo({"-M", "1", "-A", "1", "-D", input.path()});
    EXPECT_EQ(limited.exitCode, 1) << limited.errors;
    EXPECT_NE(limited.errors.find("cumulated byte limit"), std::string::npos)
        << limited.errors;

    for (const char *budget : {"0", "4"})
    {
        const auto result =
            runTiffinfo({"-M", "1", "-A", budget, "-D", input.path()});
        EXPECT_EQ(result.exitCode, 0) << result.errors;
    }
}

TEST(TiffinfoCli, RejectsInvalidCumulatedAllocationLimits)
{
    for (const char *budget : {"", "-1", "1x", "999999999999999999999999"})
    {
        const auto result = runTiffinfo({"-A", budget, "unused.tiff"});
        EXPECT_EQ(result.exitCode, 1) << budget;
        EXPECT_NE(result.errors.find("usage: tiffinfo"), std::string::npos)
            << result.errors;
    }
}

/* The -A budget applies to each file: each one opened gets its own TIFF
 * handle and so its own budget.  Each of these files holds about 1.28 MB
 * of strip offset and byte count arrays, so one fits within 4 MiB though
 * the four together do not; check that every file is still displayed. */
TEST(TiffinfoCli, CumulatedAllocationLimitIsPerFile)
{
    constexpr uint32_t rows = 80000;
    const TempFile f0("tool_tiffinfo_cumulated_0.tif");
    const TempFile f1("tool_tiffinfo_cumulated_1.tif");
    const TempFile f2("tool_tiffinfo_cumulated_2.tif");
    const TempFile f3("tool_tiffinfo_cumulated_3.tif");
    for (const TempFile *file : {&f0, &f1, &f2, &f3})
    {
        ASSERT_NO_FATAL_FAILURE(writeGreyFile(file->path(), 1, rows, 1,
                                              std::vector<uint8_t>(rows, 7)));
    }

    const ToolResult result = runTiffinfo(
        {"-M", "1", "-A", "4", f0.path(), f1.path(), f2.path(), f3.path()});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors.find("cumulated byte limit"), std::string::npos)
        << result.errors;
    EXPECT_NE(result.output.find("File " + f3.path() + ":"), std::string::npos)
        << result.output;
}

/* A cumulative budget must not break SubIFD traversal.  Under a budget,
 * libtiff's checked allocators return blocks that only the library can
 * free, so tiffinfo must not use them for the SubIFD offset list.  The
 * case without -A is the control. */
TEST(TiffinfoCli, CumulatedAllocationLimitWithSubIfds)
{
    const TempFile file("tool_tiffinfo_cumulated_subifd.tif");
    ASSERT_NO_FATAL_FAILURE(writeSubIfdFile(file.path()));

    const std::vector<std::vector<std::string>> runs = {
        {file.path()},
        {"-A", "0", file.path()},
        {"-A", "16", file.path()},
    };
    for (const auto &args : runs)
    {
        const ToolResult result = runTiffinfo(args);
        EXPECT_FALSE(result.signalled) << result.errors;
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_TRUE(result.errors.empty()) << result.errors;
        expectInOrder(result.output,
                      {
                          // NOLINTNEXTLINE(bugprone-suspicious-missing-comma)
                          "--- SubIFD image descriptor tag within TIFF "
                          "directory 0 with array of 1 SubIFD chains ---",
                          "--- SubIFD 0 of chain 0 at offset 0x",
                          "  Image Width: 2 Image Length: 1",
                      });
    }
}

} // namespace
