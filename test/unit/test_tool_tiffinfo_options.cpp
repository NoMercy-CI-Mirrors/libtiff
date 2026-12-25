/*
 * Black-box tests of the information and data options of the tiffinfo
 * command-line tool; see test_tool_tiffinfo.cpp.
 */

#include <cstddef>
#include <cstdint>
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

/* The decimal value of the first "  Rows/Strip: N" line, or -1. */
long rowsPerStripOf(const std::string &text)
{
    const std::string key = "  Rows/Strip: ";
    const size_t at = text.find(key);
    if (at == std::string::npos)
    {
        return -1;
    }
    return std::strtol(text.c_str() + at + key.size(), nullptr, 10);
}

/* ===================================================================
 * Information options
 * =================================================================== */

TEST(TiffinfoOptions, StripsOptionListsOffsetsAndByteCounts)
{
    TempFile file("tiffinfo-strips.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 2, 1, {0, 1, 2, 3, 4, 5, 6, 7}));

    const ToolResult plain = runTiffinfo({file.path()});
    EXPECT_EQ(plain.exitCode, 0);
    EXPECT_EQ(plain.output.find(" Strips:"), std::string::npos) << plain.output;

    const ToolResult result = runTiffinfo({"-s", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    /* The pixel data is written from offset 8, directly after the header:
     * strip 0 at offset 8 and strip 1 at offset 12, 4 bytes each. */
    expectLinesInOrder(result.output, {
                                          "  2 Strips:",
                                          "      0: [       8,        4]",
                                          "      1: [      12,        4]",
                                      });
}

TEST(TiffinfoOptions, ColormapOptionPrintsEntries)
{
    TempFile file("tiffinfo-palette.tif");
    {
        ErrorCapture cap;
        TiffPtr tif(TIFFOpenExt(file.path().c_str(), "w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), 2, 1, 1));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC,
                               uint16_t{PHOTOMETRIC_PALETTE}),
                  1);
        std::vector<uint16_t> red(256), green(256), blue(256);
        red[0] = 1;
        green[0] = 2;
        blue[0] = 3;
        red[1] = 1000;
        green[1] = 2000;
        blue[1] = 3000;
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COLORMAP, red.data(),
                               green.data(), blue.data()),
                  1);
        uint8_t row[2] = {0, 1};
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row, 0, 0), 1);
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
    }

    const ToolResult plain = runTiffinfo({file.path()});
    EXPECT_EQ(plain.exitCode, 0);
    EXPECT_TRUE(hasLine(plain.output, "  Color Map: (present)"))
        << plain.output;

    const ToolResult result = runTiffinfo({"-c", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    /* Note the trailing space after "Color Map:". */
    expectInOrder(result.output, {
                                     "  Color Map: \n",
                                     "       0:     1     2     3\n",
                                     "       1:  1000  2000  3000\n",
                                 });
    EXPECT_FALSE(hasLine(result.output, "  Color Map: (present)"));
}

TEST(TiffinfoOptions, DecodedDataDumpShowsStripBytes)
{
    TempFile file("tiffinfo-decoded.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 1, 1, {0x00, 0x11, 0x22, 0x33}));

    const ToolResult result = runTiffinfo({"-d", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectLinesInOrder(result.output, {
                                          "  Image Width: 4 Image Length: 1",
                                          "Strip 0:",
                                          " 00 11 22 33",
                                      });
}

TEST(TiffinfoOptions, ReadDataOnlyOptionProducesNoDump)
{
    TempFile file("tiffinfo-readonly.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 1, 1, {0x00, 0x11, 0x22, 0x33}));

    const ToolResult result = runTiffinfo({"-D", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_TRUE(hasLine(result.output, "  Image Width: 4 Image Length: 1"));
    EXPECT_EQ(result.output.find("Strip 0:"), std::string::npos)
        << result.output;
}

TEST(TiffinfoOptions, RawDataDumpShowsRawBytes)
{
    TempFile file("tiffinfo-raw.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 1, 1, {0x00, 0x11, 0x22, 0x33}));

    const ToolResult result = runTiffinfo({"-r", "-d", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    /* The raw dump indents the bytes one further than the decoded dump. */
    expectLinesInOrder(result.output, {
                                          "Strip 0:",
                                          "  00 11 22 33",
                                      });
}

TEST(TiffinfoOptions, RawDataDumpInWords)
{
    TempFile file("tiffinfo-words.tif");
    /* Byte-symmetric pairs, so the dumped words do not depend on the
     * endianness of the host running the tool. */
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 1, 1, {0x11, 0x11, 0x22, 0x22}));

    const ToolResult result = runTiffinfo({"-r", "-d", "-w", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectLinesInOrder(result.output, {
                                          "Strip 0:",
                                          "  1111 2222",
                                      });
}

TEST(TiffinfoOptions, FillOrderOverrideBitReversesRawDump)
{
    TempFile file("tiffinfo-fillorder.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 4, 1, 1, {0x01, 0x80, 0xF0, 0x0F}));

    /* The file's fill order is the default msb-to-lsb; forcing lsb2msb
     * makes the raw dump bit-reverse each byte and say so. */
    const ToolResult result =
        runTiffinfo({"-r", "-d", "-f", "lsb2msb", file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    expectLinesInOrder(result.output, {
                                          "Strip 0: (bit reversed)",
                                          "  80 01 0f f0",
                                      });

    /* Forcing the order the file already has does not reverse. */
    const ToolResult same =
        runTiffinfo({"-r", "-d", "-f", "msb2lsb", file.path()});
    EXPECT_EQ(same.exitCode, 0);
    EXPECT_EQ(same.output.find("(bit reversed)"), std::string::npos)
        << same.output;
    EXPECT_TRUE(hasLine(same.output, "  01 80 f0 0f")) << same.output;
}

TEST(TiffinfoOptions, StripChoppingOptionSplitsLargeStrips)
{
    TempFile file("tiffinfo-chop.tif");
    ASSERT_NO_FATAL_FAILURE(writeGreyFile(
        file.path(), 256, 64, 64, std::vector<uint8_t>(256 * 64, 0x55)));

    /* What the library's own strip chopping produces for this file; skip
     * when the build has chopping disabled. */
    uint32_t choppedRows = 0;
    {
        TiffPtr tif(TIFFOpen(file.path().c_str(), "rC"));
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFGetFieldDefaulted(tif.get(), TIFFTAG_ROWSPERSTRIP,
                                        &choppedRows),
                  1);
    }
    if (choppedRows == 64)
    {
        GTEST_SKIP() << "strip chopping not enabled in this build";
    }

    const ToolResult plain = runTiffinfo({file.path()});
    EXPECT_EQ(plain.exitCode, 0);
    EXPECT_TRUE(hasLine(plain.output, "  Rows/Strip: 64")) << plain.output;

    const ToolResult chopped = runTiffinfo({"-z", file.path()});
    EXPECT_EQ(chopped.exitCode, 0);
    EXPECT_TRUE(chopped.errors.empty()) << "stderr was: " << chopped.errors;
    EXPECT_TRUE(
        hasLine(chopped.output, "  Rows/Strip: " + std::to_string(choppedRows)))
        << chopped.output;
    EXPECT_LT(rowsPerStripOf(chopped.output), 64);
}

TEST(TiffinfoOptions, UnknownTagWarningOnlyWithOption)
{
    TempFile file("tiffinfo-unknown-tag.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t pixel = 0x11;
    const uint64_t data = raw.addData(&pixel, 1);
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {1}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {static_cast<uint32_t>(data)}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {1}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1}),
        raw.entryShort(60000, {7}), /* no such registered tag */
    });
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult quiet = runTiffinfo({file.path()});
    EXPECT_EQ(quiet.exitCode, 0);
    EXPECT_TRUE(quiet.errors.empty()) << "stderr was: " << quiet.errors;

    const ToolResult warned = runTiffinfo({"-W", file.path()});
    EXPECT_EQ(warned.exitCode, 0);
    EXPECT_NE(warned.errors.find("Unknown field with tag 60000"),
              std::string::npos)
        << warned.errors;
    /* The unknown tag is still listed (as "Tag 60000") either way. */
    EXPECT_EQ(quiet.output, warned.output);
}

TEST(TiffinfoOptions, MemoryLimitBlocksOversizeStripRead)
{
    /* A single 2 MiB strip (2048 x 1024 x 8-bit). */
    TempFile file("tiffinfo-memlimit.tif");
    ASSERT_NO_FATAL_FAILURE(
        writeGreyFile(file.path(), 2048, 1024, 1024,
                      std::vector<uint8_t>(size_t{2048} * 1024, 0)));

    const ToolResult blocked = runTiffinfo({"-M", "1", "-D", file.path()});
    EXPECT_NE(blocked.errors.find("over memory limit"), std::string::npos)
        << blocked.errors;
    EXPECT_TRUE(hasLine(blocked.output, "  Image Width: 2048 Image Length: "
                                        "1024"));
    /* Regression test for #1035: the refused read used to exit 0. */
    EXPECT_EQ(blocked.exitCode, 1);

    /* The raw data read path refuses the same strip. */
    const ToolResult blockedRaw =
        runTiffinfo({"-M", "1", "-r", "-D", file.path()});
    EXPECT_NE(blockedRaw.errors.find("over memory limit"), std::string::npos)
        << blockedRaw.errors;
    EXPECT_EQ(blockedRaw.exitCode, 1);

    const ToolResult allowed = runTiffinfo({"-M", "4", "-D", file.path()});
    EXPECT_EQ(allowed.exitCode, 0);
    EXPECT_TRUE(allowed.errors.empty()) << "stderr was: " << allowed.errors;

    const ToolResult unlimited = runTiffinfo({"-M", "0", "-D", file.path()});
    EXPECT_EQ(unlimited.exitCode, 0);
    EXPECT_TRUE(unlimited.errors.empty()) << "stderr was: " << unlimited.errors;
}

TEST(TiffinfoOptions, JpegTablesOptionIsANoOpForModernJpeg)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG codec not configured";
    }

    TempFile file("tiffinfo-jpeg.tif");
    {
        ErrorCapture cap;
        TiffPtr tif(TIFFOpenExt(file.path().c_str(), "w", cap.options()));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setGreyFields(tif.get(), 16, 16, 16));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                               uint16_t{COMPRESSION_JPEG}),
                  1);
        std::vector<uint8_t> row(16, 0x80);
        for (uint32_t y = 0; y < 16; y++)
        {
            ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1);
        }
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
    }

    const ToolResult plain = runTiffinfo({file.path()});
    EXPECT_EQ(plain.exitCode, 0);
    EXPECT_TRUE(hasLine(plain.output, "  Compression Scheme: JPEG"))
        << plain.output;
    EXPECT_NE(plain.output.find("  JPEG Tables: ("), std::string::npos)
        << plain.output;

    /*
     * Surprise: -j ("show JPEG tables") makes no difference for the
     * modern JPEG codec: its printdir hook (JPEGPrintDir in
     * libtiff/tif_jpeg.c) ignores the TIFFPRINT_JPEG* flags and prints
     * the tables' size whenever the field is present, so the two
     * listings are identical.  No other printer in the library looks at
     * the flags either.
     */
    const ToolResult tables = runTiffinfo({"-j", file.path()});
    EXPECT_EQ(tables.exitCode, 0);
    EXPECT_EQ(tables.output, plain.output);
}

/* A 2x2 subsampled YCbCr strip is stored in whole sampling blocks, so an
 * odd-height strip holds more than scanline size * rows: the 1-row final
 * strip here is padded to a 2-row block (#1089). */
TEST(TiffinfoOptions, SubsampledYCbCrOddHeightStripIsRead)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG codec not configured";
    }

    TempFile file("tiffinfo-ycbcr.tif");
    {
        ErrorCapture cap;
        TiffPtr tif(TIFFOpenExt(file.path().c_str(), "w", cap.options()));
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGEWIDTH, uint32_t{16}), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_IMAGELENGTH, uint32_t{17}), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, uint16_t{8}), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, uint16_t{3}), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, uint32_t{16}), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PLANARCONFIG,
                               uint16_t{PLANARCONFIG_CONTIG}),
                  1);
        ASSERT_EQ(
            TIFFSetField(t, TIFFTAG_COMPRESSION, uint16_t{COMPRESSION_JPEG}),
            1);
        ASSERT_EQ(
            TIFFSetField(t, TIFFTAG_PHOTOMETRIC, uint16_t{PHOTOMETRIC_YCBCR}),
            1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB), 1);
        std::vector<uint8_t> row(16 * 3, 0x80);
        for (uint32_t y = 0; y < 17; y++)
        {
            ASSERT_EQ(TIFFWriteScanline(t, row.data(), y, 0), 1);
        }
        tif.reset();
        EXPECT_TRUE(cap.errors().empty());
    }

    const ToolResult readOnly = runTiffinfo({"-D", file.path()});
    EXPECT_EQ(readOnly.exitCode, 0);
    EXPECT_TRUE(readOnly.errors.empty()) << "stderr was: " << readOnly.errors;

    const ToolResult dump = runTiffinfo({"-d", file.path()});
    EXPECT_EQ(dump.exitCode, 0);
    EXPECT_TRUE(dump.errors.empty()) << "stderr was: " << dump.errors;
    expectLinesInOrder(dump.output, {"Strip 0:", "Strip 1:"});
}

} // namespace
