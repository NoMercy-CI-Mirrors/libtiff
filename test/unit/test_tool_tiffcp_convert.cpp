/*
 * Black-box tests of the tiffcp command-line tool: conversions
 * between compression schemes and colour spaces.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"

using tiffcptool::readScanlines;
using tiffcptool::readTag16;
using tiffcptool::readTag32;
using tiffcptool::runTiffcp;
using tiffcptool::runTiffcpOk;
using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::imagePath;
using tifftest::imagesClose;
using tifftest::imagesIdentical;
using tifftest::structurallySound;
using tifftest::ToolResult;

namespace
{

/* --------------------------- conversions ---------------------------- */

/* Convert miniswhite-1c-1b.tiff (bilevel) with the given -c option and
 * verify the output's compression tag and pixel identity. */
void convertBilevel(const char *testName, const char *codecOption,
                    uint16_t expectedCompression, uint32_t expectedG3Opts)
{
    const std::string source = imagePath("miniswhite-1c-1b.tiff");
    const std::string out = std::string("tool_tiffcp_") + testName + ".tiff";

    runTiffcpOk({"-c", codecOption, source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), expectedCompression);
    if (expectedCompression == COMPRESSION_CCITTFAX3)
    {
        EXPECT_EQ(readTag32(out, TIFFTAG_GROUP3OPTIONS), expectedG3Opts);
    }

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

TEST(TiffcpConvert, G3Default)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    /* Plain -c g3 is 1-dimensional encoding without fill bits. */
    convertBilevel("g3_default", "g3", COMPRESSION_CCITTFAX3, 0);
}

TEST(TiffcpConvert, G31d)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    convertBilevel("g3_1d", "g3:1d", COMPRESSION_CCITTFAX3, 0);
}

TEST(TiffcpConvert, G31dFill)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    convertBilevel("g3_1d_fill", "g3:1d:fill", COMPRESSION_CCITTFAX3,
                   GROUP3OPT_FILLBITS);
}

TEST(TiffcpConvert, G32d)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    convertBilevel("g3_2d", "g3:2d", COMPRESSION_CCITTFAX3,
                   GROUP3OPT_2DENCODING);
}

TEST(TiffcpConvert, G32dFill)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    convertBilevel("g3_2d_fill", "g3:2d:fill", COMPRESSION_CCITTFAX3,
                   GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS);
}

TEST(TiffcpConvert, G4)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT Group 4");
    convertBilevel("g4", "g4", COMPRESSION_CCITTFAX4, 0);
}

/* tiffcp-lzw-compat.sh: decode old-LZW data (quad-lzw-compat.tiff) to an
 * uncompressed copy. */
TEST(TiffcpConvert, NoneFromOldLzw)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const std::string source = imagePath("quad-lzw-compat.tiff");
    const std::string out = "tool_tiffcp_none_from_old_lzw.tiff";

    runTiffcpOk({"-c", "none", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

/* tiffcp-lzw-scanline-decode.sh: scanline-decode a single-strip LZW file
 * into one-row strips. */
TEST(TiffcpConvert, NoneSingleRowStrips)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const std::string source = imagePath("lzw-single-strip.tiff");
    const std::string out = "tool_tiffcp_none_r1.tiff";

    runTiffcpOk({"-c", "none", "-r", "1", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(readTag32(out, TIFFTAG_ROWSPERSTRIP), 1u);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

/* The float64 predictor-2 files cannot be decoded to RGBA; compare the
 * accumulated scanlines bit for bit after an lzw:2 recompression. */
void convertFloat64(const char *testName, const char *image)
{
    const std::string source = imagePath(image);
    const std::string out = std::string("tool_tiffcp_") + testName + ".tiff";

    runTiffcpOk({"-c", "lzw:2", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_LZW);
    EXPECT_EQ(readTag16(out, TIFFTAG_PREDICTOR), 2);

    std::vector<uint8_t> sourceData;
    std::vector<uint8_t> outData;
    uint32_t sourceWidth = 0, sourceLength = 0;
    uint32_t outWidth = 0, outLength = 0;
    ASSERT_TRUE(readScanlines(source, sourceData, sourceWidth, sourceLength));
    ASSERT_TRUE(readScanlines(out, outData, outWidth, outLength));
    EXPECT_EQ(outWidth, sourceWidth);
    EXPECT_EQ(outLength, sourceLength);
    EXPECT_EQ(outData, sourceData);

    (void)std::remove(out.c_str());
}

TEST(TiffcpConvert, Float64Predictor2LE)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    convertFloat64("float64_le", "test_float64_predictor2_le_lzw.tif");
}

TEST(TiffcpConvert, Float64Predictor2BE)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    convertFloat64("float64_be", "test_float64_predictor2_be_lzw.tif");
}

/* tiffcp-logluv.sh: decode SGILog to uncompressed LogLuv and re-encode it
 * as SGILog. */
TEST(TiffcpConvert, LogLuvPipeline)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_SGILOG, "SGILog");
    const std::string source = imagePath("logluv-3c-16b.tiff");
    const std::string middle = "tool_tiffcp_logluv_none.tiff";
    const std::string out = "tool_tiffcp_logluv_sgilog.tiff";

    runTiffcpOk({"-c", "none", source, middle});
    EXPECT_EQ(readTag16(middle, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_TRUE(structurallySound(middle));

    runTiffcpOk({"-c", "sgilog", middle, out});
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_SGILOG);
    EXPECT_TRUE(structurallySound(out));

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(middle.c_str());
    (void)std::remove(out.c_str());
}

/* tiffcp-lzw-single-strip-jbig.sh: convert a bilevel image to JBIG. */
TEST(TiffcpConvert, JbigFromBilevel)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JBIG, "JBIG");
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const std::string source = imagePath("lzw-single-strip.tiff");
    const std::string out = "tool_tiffcp_jbig.tiff";

    runTiffcpOk({"-c", "jbig", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_JBIG);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

/* tiffcp-32bpp-None-jpeg.sh: JPEG-compress an RGB image, which despite its
 * name is PackBits-compressed. */
TEST(TiffcpConvert, Jpeg32bpp)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const std::string source = imagePath("32bpp-None-jpeg.tiff");
    const std::string out = "tool_tiffcp_jpeg_32bpp.tiff";

    runTiffcpOk({"-c", "jpeg", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    /* The encode is YCbCr with 2x2 chroma subsampling and the image has
     * sharp primary-colour edges, where subsampling loses the chroma of
     * single pixels entirely: 173 was the worst channel difference
     * observed with libjpeg-turbo.  The checks above carry the
     * regression value; this bound only catches gross decode damage. */
    EXPECT_TRUE(imagesClose(*sourceImage, *outImage, 200));

    (void)std::remove(out.c_str());
}

/* -c lerc:v# selects the Lerc2 version written (#1223); the codec
 * validates the value. */
TEST(TiffcpConvert, LercVersionOption)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LERC, "LERC");
    const std::string source = imagePath("minisblack-1c-8b.tiff");
    const std::string out = "tool_tiffcp_lerc_version.tif";

    const ToolResult result = runTiffcp({"-c", "lerc:v6", source, out});
    if (result.exitCode != 0 &&
        result.errors.find("not supported by this liblerc") !=
            std::string::npos)
    {
        GTEST_SKIP() << "liblerc cannot write Lerc2 v2.6";
    }
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    TIFF *tif = TIFFOpen(out.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    uint32_t count = 0;
    uint32_t *params = nullptr;
    ASSERT_EQ(TIFFGetField(tif, TIFFTAG_LERC_PARAMETERS, &count, &params), 1);
    ASSERT_EQ(count, 2u);
    EXPECT_EQ(params[0], static_cast<uint32_t>(LERC_VERSION_2_6));
    EXPECT_EQ(params[1], static_cast<uint32_t>(LERC_ADD_COMPRESSION_NONE));
    TIFFClose(tif);

    EXPECT_TRUE(tifftest::failsWith(runTiffcp({"-c", "lerc:v9", source, out}),
                                    1, "Invalid value for LercVersion"));
    (void)std::remove(out.c_str());
}

/* JPEG 2000 compression is lossless in strips and tiles. */
TEST(TiffcpConvert, Jpeg2000IsLossless)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JP2000, "JPEG 2000");
    const std::string source = "tool_tiffcp_jpeg2000_in.tif";
    const std::string strips = "tool_tiffcp_jpeg2000_strips.tif";
    const std::string tiles = "tool_tiffcp_jpeg2000_tiles.tif";
    const std::string back = "tool_tiffcp_jpeg2000_back.tif";
    constexpr uint32_t kWidth = 37;
    constexpr uint32_t kLength = 23;
    {
        TIFF *tif = TIFFOpen(source.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kLength);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8);
        std::vector<uint16_t> row(static_cast<size_t>(kWidth) * 3);
        for (uint32_t y = 0; y < kLength; y++)
        {
            for (uint32_t i = 0; i < row.size(); i++)
            {
                row[i] =
                    static_cast<uint16_t>((i * 40503U) ^ (y * 2654435761U));
            }
            ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1);
        }
        TIFFClose(tif);
    }

    /* "jpeg2000" must not be taken as "jpeg" with a suffix. */
    runTiffcpOk({"-c", "jpeg2000", source, strips});
    runTiffcpOk(
        {"-c", "jpeg2000", "-t", "-w", "16", "-l", "16", source, tiles});
    runTiffcpOk({"-c", "none", "-s", tiles, back});
    for (const std::string &file : {strips, tiles})
    {
        EXPECT_EQ(readTag16(file, TIFFTAG_COMPRESSION), COMPRESSION_JP2000)
            << file;
    }
    EXPECT_EQ(readTag16(back, TIFFTAG_COMPRESSION), COMPRESSION_NONE);

    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));
    for (const std::string &file : {strips, back})
    {
        ASSERT_TRUE(readScanlines(file, actual, width, length)) << file;
        EXPECT_EQ(actual, expected) << file;
    }
    for (const std::string &file : {source, strips, tiles, back})
    {
        (void)std::remove(file.c_str());
    }
}

/* Lossy JPEG 2000 (#1192): an 8-bit RGB source with a gradient and
 * deterministic noise, so that lossy and lossless output differ. */
void writeJpeg2000Source(const std::string &path)
{
    constexpr uint32_t kSize = 64;
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kSize);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kSize);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kSize);
    std::vector<uint8_t> row(static_cast<size_t>(kSize) * 3);
    for (uint32_t y = 0; y < kSize; y++)
    {
        for (uint32_t x = 0; x < kSize; x++)
        {
            for (uint32_t c = 0; c < 3; c++)
            {
                const int v =
                    static_cast<int>(x * 4 + y * 2 + c * 40) +
                    static_cast<int>((x * 37 + y * 101 + c * 7) % 33) - 16;
                row[x * 3 + c] = static_cast<uint8_t>(std::clamp(v, 0, 255));
            }
        }
        ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1);
    }
    TIFFClose(tif);
}

/* The wavelet recorded in the COD marker of strip 0: 0 for 9/7, 1 for 5/3. */
int jpeg2000Transform(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return -1;
    }
    const tmsize_t size = TIFFRawStripSize(tif, 0);
    std::vector<uint8_t> cs(size > 0 ? static_cast<size_t>(size) : 0);
    const bool read =
        size > 0 && TIFFReadRawStrip(tif, 0, cs.data(), size) == size;
    TIFFClose(tif);
    size_t i = 2;
    while (read && i + 14 <= cs.size() && cs[i] == 0xFF && cs[i + 1] != 0x90)
    {
        if (cs[i + 1] == 0x52)
        {
            return cs[i + 13];
        }
        i += 2 + ((static_cast<size_t>(cs[i + 2]) << 8) | cs[i + 3]);
    }
    return -1;
}

double psnr8(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
    EXPECT_EQ(a.size(), b.size());
    if (a.empty() || a.size() != b.size())
    {
        return 0.0;
    }
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); i++)
    {
        const double d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
        sum += d * d;
    }
    if (sum == 0.0)
    {
        return INFINITY;
    }
    return 10.0 *
           std::log10(255.0 * 255.0 * static_cast<double>(a.size()) / sum);
}

long fileSize(const std::string &path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    return in ? static_cast<long>(in.tellg()) : -1;
}

std::string fileContents(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

TEST(TiffcpConvert, Jpeg2000PsnrOptionIsLossy)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JP2000, "JPEG 2000");
    const std::string source = "tool_tiffcp_jpeg2000_psnr_in.tif";
    const std::string out = "tool_tiffcp_jpeg2000_psnr_out.tif";
    ASSERT_NO_FATAL_FAILURE(writeJpeg2000Source(source));
    runTiffcpOk({"-c", "jpeg2000:p40", source, out});
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_JP2000);
    EXPECT_EQ(jpeg2000Transform(out), 0);
    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));
    ASSERT_TRUE(readScanlines(out, actual, width, length));
    EXPECT_NE(actual, expected);
    EXPECT_GE(psnr8(actual, expected), 34.0);
    (void)std::remove(source.c_str());
    (void)std::remove(out.c_str());
}

TEST(TiffcpConvert, Jpeg2000RatioOptionIsLossy)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JP2000, "JPEG 2000");
    const std::string source = "tool_tiffcp_jpeg2000_ratio_in.tif";
    const std::string lossless = "tool_tiffcp_jpeg2000_ratio_lossless.tif";
    const std::string out = "tool_tiffcp_jpeg2000_ratio_out.tif";
    ASSERT_NO_FATAL_FAILURE(writeJpeg2000Source(source));
    runTiffcpOk({"-c", "jpeg2000", source, lossless});
    runTiffcpOk({"-c", "jpeg2000:r20", source, out});
    EXPECT_EQ(jpeg2000Transform(lossless), 1);
    EXPECT_EQ(jpeg2000Transform(out), 0);
    EXPECT_LT(fileSize(out), fileSize(lossless));
    for (const std::string &file : {source, lossless, out})
    {
        (void)std::remove(file.c_str());
    }
}

TEST(TiffcpConvert, Jpeg2000OptionErrors)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JP2000, "JPEG 2000");
    const std::string source = "tool_tiffcp_jpeg2000_opt_in.tif";
    const std::string out = "tool_tiffcp_jpeg2000_opt_out.tif";
    ASSERT_NO_FATAL_FAILURE(writeJpeg2000Source(source));
    for (const char *option :
         {"jpeg2000:", "jpeg2000:x1", "jpeg2000:p", "jpeg2000:r1",
          "jpeg2000:p-3", "jpeg2000:p0.001", "jpeg2000:p1001", "jpeg2000:r1e39",
          "jpeg2000:p40:r20"})
    {
        SCOPED_TRACE(option);
        const ToolResult result = runTiffcp({"-c", option, source, out});
        EXPECT_NE(result.exitCode, 0);
        (void)std::remove(out.c_str());
    }
    /* Both targets in one option are refused before the output is opened,
     * so an existing destination is left as it was. */
    for (const char *option : {"jpeg2000:p40:r20", "jpeg2000:r20:p40"})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({source, out});
        const std::string before = fileContents(out);
        ASSERT_FALSE(before.empty());
        const ToolResult result = runTiffcp({"-c", option, source, out});
        EXPECT_NE(result.exitCode, 0);
        EXPECT_NE(result.errors.find("cannot both be set"), std::string::npos)
            << result.errors;
        EXPECT_TRUE(fileContents(out) == before) << "destination changed";
        (void)std::remove(out.c_str());
    }
    (void)std::remove(source.c_str());
}

/* A zero target means none, as in the library: p0 and r0 on their own are
 * lossless, and a zero target beside a non-zero one is not a conflict. */
TEST(TiffcpConvert, Jpeg2000ZeroTargetsAreLossless)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JP2000, "JPEG 2000");
    const std::string source = "tool_tiffcp_jpeg2000_zero_in.tif";
    const std::string out = "tool_tiffcp_jpeg2000_zero_out.tif";
    ASSERT_NO_FATAL_FAILURE(writeJpeg2000Source(source));
    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));
    for (const char *option : {"jpeg2000:p0", "jpeg2000:r0", "jpeg2000:p0:r0"})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({"-c", option, source, out});
        EXPECT_EQ(jpeg2000Transform(out), 1);
        ASSERT_TRUE(readScanlines(out, actual, width, length));
        EXPECT_EQ(actual, expected);
        (void)std::remove(out.c_str());
    }
    runTiffcpOk({"-c", "jpeg2000:p0:r20", source, out});
    EXPECT_EQ(jpeg2000Transform(out), 0);
    (void)std::remove(out.c_str());
    (void)std::remove(source.c_str());
}

/* Each -c jpeg2000 option replaces both targets, so the last one given
 * decides: a plain option after a lossy one is lossless, and a ratio after a
 * PSNR is used alone. */
TEST(TiffcpConvert, Jpeg2000LastCompressOptionWins)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JP2000, "JPEG 2000");
    const std::string source = "tool_tiffcp_jpeg2000_last_in.tif";
    const std::string out = "tool_tiffcp_jpeg2000_last_out.tif";
    ASSERT_NO_FATAL_FAILURE(writeJpeg2000Source(source));
    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));

    runTiffcpOk({"-c", "jpeg2000:p20", "-c", "jpeg2000", source, out});
    EXPECT_EQ(jpeg2000Transform(out), 1);
    ASSERT_TRUE(readScanlines(out, actual, width, length));
    EXPECT_EQ(actual, expected);
    (void)std::remove(out.c_str());

    runTiffcpOk({"-c", "jpeg2000:p20", "-c", "jpeg2000:r20", source, out});
    EXPECT_EQ(jpeg2000Transform(out), 0);
    (void)std::remove(out.c_str());
    (void)std::remove(source.c_str());
}

#ifdef TIFFTEST_HAVE_JPEG16
/* 16-bit JPEG is lossless (#635), with no colour conversion: an RGB image
 * stays RGB, is not subsampled, and copies back exactly. */
TEST(TiffcpConvert, Jpeg16bppRgbIsLossless)
{
    const std::string source = "tool_tiffcp_jpeg16_in.tif";
    const std::string jpeg = "tool_tiffcp_jpeg16.tif";
    const std::string back = "tool_tiffcp_jpeg16_back.tif";
    constexpr uint32_t kWidth = 37;
    constexpr uint32_t kLength = 23;
    {
        TIFF *tif = TIFFOpen(source.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kLength);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 16);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8);
        std::vector<uint16_t> row(static_cast<size_t>(kWidth) * 3);
        for (uint32_t y = 0; y < kLength; y++)
        {
            for (uint32_t i = 0; i < row.size(); i++)
            {
                row[i] =
                    static_cast<uint16_t>((i * 40503U) ^ (y * 2654435761U));
            }
            ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1);
        }
        TIFFClose(tif);
    }

    runTiffcpOk({"-c", "jpeg", source, jpeg});
    EXPECT_EQ(readTag16(jpeg, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(readTag16(jpeg, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(readTag16(jpeg, TIFFTAG_BITSPERSAMPLE), 16);
    runTiffcpOk({"-c", "none", jpeg, back});

    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));
    ASSERT_TRUE(readScanlines(jpeg, actual, width, length));
    EXPECT_EQ(actual, expected);
    ASSERT_TRUE(readScanlines(back, actual, width, length));
    EXPECT_EQ(actual, expected);

    (void)std::remove(source.c_str());
    (void)std::remove(jpeg.c_str());
    (void)std::remove(back.c_str());
}
#endif

/* ------------------- unconverted YCbCr (not subsampled) ----------------- */

constexpr uint32_t kYccWidth = 37;
constexpr uint32_t kYccLength = 24;
constexpr float kYccCoefficients[3] = {0.2125F, 0.7154F, 0.0721F};
constexpr float kYccRefBW8[6] = {16.0F, 235.0F, 128.0F, 240.0F, 128.0F, 240.0F};
constexpr float kYccRefBW16[6] = {4096.0F,  60160.0F, 32768.0F,
                                  61440.0F, 32768.0F, 61440.0F};

/* Write an uncompressed YCbCr image with 1x1 sampling and non-default
 * colour tags.  The samples are smooth gradients, so that lossy JPEG
 * changes them only slightly. */
void writeYCbCr(const std::string &path, uint16_t bps)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kYccWidth);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kYccLength);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 1);
    TIFFSetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, kYccCoefficients);
    TIFFSetField(tif, TIFFTAG_YCBCRPOSITIONING, YCBCRPOSITION_COSITED);
    TIFFSetField(tif, TIFFTAG_REFERENCEBLACKWHITE,
                 bps == 16 ? kYccRefBW16 : kYccRefBW8);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 8);
    const unsigned scale = bps == 16 ? 257U : 1U;
    std::vector<uint8_t> row(static_cast<size_t>(kYccWidth) * 3 * (bps / 8));
    for (uint32_t y = 0; y < kYccLength; y++)
    {
        for (uint32_t x = 0; x < kYccWidth; x++)
        {
            const unsigned v[3] = {60U + 4U * x, 100U + 2U * y, 150U - 2U * x};
            for (unsigned c = 0; c < 3; c++)
            {
                const size_t i = static_cast<size_t>(x) * 3 + c;
                if (bps == 16)
                {
                    const uint16_t v16 = static_cast<uint16_t>(v[c] * scale);
                    std::memcpy(row.data() + i * 2, &v16, sizeof(v16));
                }
                else
                {
                    row[i] = static_cast<uint8_t>(v[c]);
                }
            }
        }
        ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1);
    }
    TIFFClose(tif);
}

/* The output describes unconverted YCbCr samples: Photometric YCbCr,
 * 1x1 sampling, and the source's colour tags. */
void expectYCbCrTags(const std::string &path, uint16_t bps)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    uint16_t photometric = 0;
    uint16_t h = 0, v = 0;
    uint16_t positioning = 0;
    float *coefficients = nullptr;
    float *refBW = nullptr;
    EXPECT_TRUE(TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric));
    EXPECT_EQ(photometric, PHOTOMETRIC_YCBCR);
    EXPECT_TRUE(TIFFGetField(tif, TIFFTAG_YCBCRSUBSAMPLING, &h, &v));
    EXPECT_EQ(h, 1);
    EXPECT_EQ(v, 1);
    EXPECT_TRUE(TIFFGetField(tif, TIFFTAG_YCBCRPOSITIONING, &positioning));
    EXPECT_EQ(positioning, YCBCRPOSITION_COSITED);
    ASSERT_TRUE(TIFFGetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, &coefficients));
    ASSERT_TRUE(TIFFGetField(tif, TIFFTAG_REFERENCEBLACKWHITE, &refBW));
    const float *expectedRefBW = bps == 16 ? kYccRefBW16 : kYccRefBW8;
    for (int i = 0; i < 3; i++)
    {
        EXPECT_FLOAT_EQ(coefficients[i], kYccCoefficients[i]) << i;
    }
    for (int i = 0; i < 6; i++)
    {
        EXPECT_FLOAT_EQ(refBW[i], expectedRefBW[i]) << i;
    }
    TIFFClose(tif);
}

/* Decode the strips of the JPEG-compressed YCbCr file @p path with
 * libjpeg's conversion to RGB (JPEGCOLORMODE_RGB), as tiffcp reads it,
 * into an image with opaque alpha.  That conversion uses the JFIF
 * equations and ignores YCbCrCoefficients and ReferenceBlackWhite, which
 * the RGBA interface applies (#1225). */
std::optional<DecodedImage> decodeJpegRgb(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    DecodedImage image;
    if (TIFFIsTiled(tif) ||
        TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &image.width) != 1 ||
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &image.height) != 1 ||
        TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB) != 1)
    {
        TIFFClose(tif);
        return std::nullopt;
    }
    const size_t count = static_cast<size_t>(image.width) * image.height;
    std::vector<uint8_t> rgb(count * 3);
    size_t done = 0;
    for (uint32_t s = 0; s < TIFFNumberOfStrips(tif); s++)
    {
        const tmsize_t n =
            TIFFReadEncodedStrip(tif, s, rgb.data() + done,
                                 static_cast<tmsize_t>(rgb.size() - done));
        if (n <= 0)
        {
            TIFFClose(tif);
            return std::nullopt;
        }
        done += static_cast<size_t>(n);
    }
    TIFFClose(tif);
    if (done != rgb.size())
    {
        return std::nullopt;
    }
    image.pixels.assign(count, 0);
    for (size_t i = 0; i < count; i++)
    {
        image.pixels[i] = static_cast<uint32_t>(rgb[i * 3]) |
                          (static_cast<uint32_t>(rgb[i * 3 + 1]) << 8) |
                          (static_cast<uint32_t>(rgb[i * 3 + 2]) << 16) |
                          0xFF000000U;
    }
    return image;
}

/* Uncompressed (not JPEG) YCbCr input is copied without conversion, so it
 * must stay YCbCr rather than be labelled RGB. */
TEST(TiffcpConvert, YCbCrCopiedUnconverted)
{
    for (const uint16_t bps : {uint16_t{8}, uint16_t{16}})
    {
        for (const char *codec : {"none", "lzw"})
        {
            if (std::string(codec) == "lzw" &&
                !TIFFIsCODECConfigured(COMPRESSION_LZW))
            {
                continue;
            }
            SCOPED_TRACE(std::to_string(bps) + "-bit -c " + codec);
            const std::string source = "tool_tiffcp_ycc_in.tif";
            const std::string out = "tool_tiffcp_ycc_out.tif";
            writeYCbCr(source, bps);
            runTiffcpOk({"-c", codec, source, out});
            expectYCbCrTags(out, bps);

            std::vector<uint8_t> expected, actual;
            uint32_t width = 0, length = 0;
            ASSERT_TRUE(readScanlines(source, expected, width, length));
            ASSERT_TRUE(readScanlines(out, actual, width, length));
            EXPECT_EQ(actual, expected);

            (void)std::remove(source.c_str());
            (void)std::remove(out.c_str());
        }
    }
}

/* 8-bit uncompressed YCbCr input to JPEG: the samples are YCbCr already,
 * so they are compressed as 1x1 YCbCr without colour conversion.  They
 * used to be treated as RGB and converted again. */
TEST(TiffcpConvert, Jpeg8bppYCbCrIsNotConvertedAgain)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const std::string source = "tool_tiffcp_ycc8_in.tif";
    const std::string jpeg = "tool_tiffcp_ycc8.tif";
    const std::string back = "tool_tiffcp_ycc8_back.tif";
    writeYCbCr(source, 8);

    runTiffcpOk({"-c", "jpeg:95", source, jpeg});
    EXPECT_EQ(readTag16(jpeg, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    expectYCbCrTags(jpeg, 8);

    /* Read without colour conversion, the JPEG samples are close to the
     * source's YCbCr samples. */
    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));
    ASSERT_TRUE(readScanlines(jpeg, actual, width, length));
    ASSERT_EQ(actual.size(), expected.size());
    int worst = 0;
    for (size_t i = 0; i < actual.size(); i++)
    {
        worst = std::max(worst, std::abs(static_cast<int>(actual[i]) -
                                         static_cast<int>(expected[i])));
    }
    EXPECT_LE(worst, 2);

    /* 8-bit JPEG YCbCr input is converted to RGB, and labelled RGB.  tiffcp
     * has libjpeg convert it, which ignores the source's Rec. 709
     * coefficients and ReferenceBlackWhite 16-235, so the output is
     * compared with that conversion rather than with the RGBA interface,
     * which applies them (#1225). */
    runTiffcpOk({"-c", "none", jpeg, back});
    EXPECT_EQ(readTag16(back, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    std::string error;
    std::optional<DecodedImage> jpegImage = decodeJpegRgb(jpeg);
    ASSERT_TRUE(jpegImage.has_value());
    std::optional<DecodedImage> backImage = decodeRGBA(back, 0, &error);
    ASSERT_TRUE(backImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*jpegImage, *backImage));

    (void)std::remove(source.c_str());
    (void)std::remove(jpeg.c_str());
    (void)std::remove(back.c_str());
}

#ifdef TIFFTEST_HAVE_JPEG16
/* 16-bit YCbCr through lossless JPEG and back: exact, and still YCbCr
 * with 1x1 sampling (the 2x2 default would be rejected by the encoder). */
TEST(TiffcpConvert, Jpeg16bppYCbCrIsLossless)
{
    const std::string source = "tool_tiffcp_ycc16_in.tif";
    const std::string jpeg = "tool_tiffcp_ycc16.tif";
    const std::string back = "tool_tiffcp_ycc16_back.tif";
    writeYCbCr(source, 16);

    runTiffcpOk({"-c", "jpeg", source, jpeg});
    EXPECT_EQ(readTag16(jpeg, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    expectYCbCrTags(jpeg, 16);
    runTiffcpOk({"-c", "none", jpeg, back});
    expectYCbCrTags(back, 16);

    std::vector<uint8_t> expected, actual;
    uint32_t width = 0, length = 0;
    ASSERT_TRUE(readScanlines(source, expected, width, length));
    ASSERT_TRUE(readScanlines(jpeg, actual, width, length));
    EXPECT_EQ(actual, expected);
    ASSERT_TRUE(readScanlines(back, actual, width, length));
    EXPECT_EQ(actual, expected);

    (void)std::remove(source.c_str());
    (void)std::remove(jpeg.c_str());
    (void)std::remove(back.c_str());
}
#endif

/* The JPEG r option (RGB output) cannot be honoured for YCbCr samples
 * that are copied unconverted: tiffcp rejects them instead of writing
 * YCbCr data, or YCbCr data labelled RGB. */
TEST(TiffcpConvert, JpegRgbOptionRejectsUnconvertedYCbCr)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    for (const uint16_t bps : {uint16_t{8}, uint16_t{16}})
    {
        SCOPED_TRACE(std::to_string(bps) + "-bit");
        const std::string source = "tool_tiffcp_yccr_in.tif";
        const std::string out = "tool_tiffcp_yccr_out.tif";
        writeYCbCr(source, bps);
        const ToolResult result = runTiffcp({"-c", "jpeg:r", source, out});
        EXPECT_NE(result.exitCode, 0);
        EXPECT_NE(result.errors.find("Can't convert YCbCr image to RGB"),
                  std::string::npos)
            << result.errors;
        (void)std::remove(source.c_str());
        (void)std::remove(out.c_str());
    }
}

/* 8-bit JPEG YCbCr input is converted to RGB when it is read, so the r
 * option still gives RGB JPEG output.  The conversion is libjpeg's, which
 * ignores the colour tags (see Jpeg8bppYCbCrIsNotConvertedAgain). */
TEST(TiffcpConvert, JpegRgbOptionConvertsJpegYCbCr)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const std::string source = "tool_tiffcp_yccr8_in.tif";
    const std::string jpeg = "tool_tiffcp_yccr8.tif";
    const std::string rgb = "tool_tiffcp_yccr8_rgb.tif";
    writeYCbCr(source, 8);
    runTiffcpOk({"-c", "jpeg:95", source, jpeg});
    ASSERT_EQ(readTag16(jpeg, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);

    runTiffcpOk({"-c", "jpeg:r:95", jpeg, rgb});
    EXPECT_EQ(readTag16(rgb, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(readTag16(rgb, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    std::string error;
    std::optional<DecodedImage> jpegImage = decodeJpegRgb(jpeg);
    ASSERT_TRUE(jpegImage.has_value());
    std::optional<DecodedImage> rgbImage = decodeRGBA(rgb, 0, &error);
    ASSERT_TRUE(rgbImage.has_value()) << error;
    EXPECT_TRUE(imagesClose(*jpegImage, *rgbImage, 4));

    (void)std::remove(source.c_str());
    (void)std::remove(jpeg.c_str());
    (void)std::remove(rgb.c_str());
}

/* The webp_lossless CMake test: decode a lossless-WebP TIFF to an
 * uncompressed copy. */
TEST(TiffcpConvert, NoneFromLosslessWebp)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_WEBP, "WebP");
    const std::string source =
        imagePath("webp_lossless_rgba_alpha_fully_opaque.tif");
    const std::string out = "tool_tiffcp_none_from_webp.tiff";

    runTiffcpOk({"-c", "none", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

/* -c webp:p100 selects lossless WebP, so the pixels round-trip exactly. */
TEST(TiffcpConvert, WebpP100IsLossless)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_WEBP, "WebP");
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiffcp_webp_lossless.tiff";

    runTiffcpOk({"-c", "webp:p100", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_WEBP);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

/* -8 selects BigTIFF, whether the output is created or an existing classic
 * TIFF is replaced. */
TEST(TiffcpConvert, BigTiffOptionWritesBigTiff)
{
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiffcp_bigtiff.tif";
    (void)std::remove(out.c_str());
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;

    const auto convert = [&](const std::vector<std::string> &options, bool big)
    {
        std::vector<std::string> args = options;
        args.insert(args.end(), {source, out});
        runTiffcpOk(args);
        TIFF *tif = TIFFOpen(out.c_str(), "r");
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(TIFFIsBigTIFF(tif) != 0, big);
        TIFFClose(tif);
        const std::optional<DecodedImage> actual = decodeRGBA(out, 0, &error);
        ASSERT_TRUE(actual.has_value()) << error;
        EXPECT_TRUE(imagesIdentical(*expected, *actual));
    };
    {
        SCOPED_TRACE("new BigTIFF file");
        convert({"-8"}, true);
    }
    {
        SCOPED_TRACE("classic TIFF over BigTIFF");
        convert({}, false);
    }
    {
        SCOPED_TRACE("BigTIFF over classic TIFF");
        convert({"-8"}, true);
    }
    {
        SCOPED_TRACE("appending to BigTIFF");
        convert({"-a"}, true);
        EXPECT_EQ(tifftest::directoryCount(out), 2);
    }

    (void)std::remove(out.c_str());
}

} // namespace
