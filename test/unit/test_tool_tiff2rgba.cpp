/*
 * Black-box tests of the tiff2rgba command-line tool (tools/tiff2rgba/),
 * run as a child process through tool_runner.h.
 *
 * These tests replace the tiff2rgba shell scripts and their CMake twins,
 * and extend them: where the scripts checked only the exit status plus a
 * `tiffinfo -D` walk, these tests verify the converted file's structure,
 * its tags, and that its pixels are exactly the RGBA rendering of the
 * source (both sides go through the same TIFFReadRGBAImage engine, and
 * the tool's default PackBits output is lossless).
 *
 * Replaced scripts (Autotools) and CMake test definitions:
 *  - tiff2rgba-<image>.sh / add_convert_tests(tiff2rgba ... TIFFIMAGES
 *    and TIFFIMAGES_OJPEG)                     -> Tiff2RgbaConvert
 *  - tiff2rgba-32bpp-None-jpeg.sh / add_convert_test(tiff2rgba 32BPP
 *    "-B 255 -n" images/32bpp-None.tiff)       ->
 *    Tiff2RgbaOptions.BackgroundCompositesUnassociatedAlpha
 *
 * Output files follow the "<suite>_<test>_..." naming convention from
 * tiff_image_compare.h and are removed when each test ends.
 */

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_test_images.h"

using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::directoryCount;
using tifftest::imagePath;
using tifftest::imagesIdentical;
using tifftest::runTool;
using tifftest::structurallySound;
using tifftest::ToolImage;
using tifftest::ToolResult;

namespace
{

/* GTEST_SKIP() only returns from the function it appears in, so the
 * guard must be a macro used directly in the test body. */
#define SKIP_WITHOUT_CODEC(compression, name)                                  \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << (name) << " support is not configured";            \
    } while (0)

/* Read a single uint16 tag; 0 when absent. */
uint16_t readTag16(const std::string &path, uint32_t tag)
{
    uint16_t value = 0;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif != nullptr)
    {
        (void)TIFFGetFieldDefaulted(tif, tag, &value);
        TIFFClose(tif);
    }
    return value;
}

/* Run tiff2rgba and require success; failures show the captured stderr. */
void runTiff2RgbaOk(const std::vector<std::string> &args)
{
    ToolResult result =
        runTool("tiff2rgba", tifftest::withoutMissingPackBits(args));
    ASSERT_EQ(result.exitCode, 0) << "tiff2rgba failed; stderr:\n"
                                  << result.errors << "\nstdout:\n"
                                  << result.output;
}

/* ------------------------- conversion matrix ------------------------- */

class Tiff2RgbaConvert : public testing::TestWithParam<ToolImage>
{
};

TEST_P(Tiff2RgbaConvert, OutputIsTheRgbaRenderingOfTheSource)
{
    const ToolImage &param = GetParam();
    if (param.requiredCodec != 0)
    {
        SKIP_WITHOUT_CODEC(param.requiredCodec, param.name);
    }

    const std::string source = imagePath(param.name);
    const std::string out = std::string("tool_tiff2rgba_") + param.name;

    runTiff2RgbaOk({source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(directoryCount(out), 1);
    EXPECT_EQ(readTag16(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(readTag16(out, TIFFTAG_BITSPERSAMPLE), 8);
    EXPECT_EQ(readTag16(out, TIFFTAG_SAMPLESPERPIXEL), 4);
    /* The tool's default output compression (tools/tiff2rgba/options.c), or
     * none when runTiff2RgbaOk() had to replace it. */
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION),
              TIFFIsCODECConfigured(COMPRESSION_PACKBITS) ? COMPRESSION_PACKBITS
                                                          : COMPRESSION_NONE);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << source << ": " << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

std::string convertName(const testing::TestParamInfo<ToolImage> &info)
{
    std::string name = info.param.name;
    for (char &c : name)
    {
        if (c == '.' || c == '-')
        {
            c = '_';
        }
    }
    return name;
}

std::vector<ToolImage> allImages()
{
    std::vector<ToolImage> images(std::begin(tifftest::kToolImages),
                                  std::end(tifftest::kToolImages));
    images.insert(images.end(), std::begin(tifftest::kOjpegImages),
                  std::end(tifftest::kOjpegImages));
    return images;
}

INSTANTIATE_TEST_SUITE_P(Images, Tiff2RgbaConvert,
                         testing::ValuesIn(allImages()), convertName);

/* ----------------------------- options ------------------------------- */

TEST(Tiff2RgbaOptions, NoAlphaDropsTheAlphaChannel)
{
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiff2rgba_noalpha.tiff";

    runTiff2RgbaOk({"-n", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(readTag16(out, TIFFTAG_SAMPLESPERPIXEL), 3);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << source << ": " << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(out.c_str());
}

TEST(Tiff2RgbaOptions, BackgroundCompositesUnassociatedAlpha)
{
    /* The old tiff2rgba-32bpp-None-jpeg.sh: "-B 255 -n" on an RGBA
     * source with transparent regions.  With -n the tool composites
     * each pixel against the -B background before dropping alpha:
     * out = (c*a + background*(255-a)) / 255, truncating
     * (tools/tiff2rgba/whole.c, the no_alpha loop). */
    const std::string source = imagePath("32bpp-None.tiff");
    const std::string out = "tool_tiff2rgba_background.tiff";

    runTiff2RgbaOk({"-B", "255", "-n", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(readTag16(out, TIFFTAG_SAMPLESPERPIXEL), 3);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << source << ": " << error;

    DecodedImage expected = *sourceImage;
    for (uint32_t &pixel : expected.pixels)
    {
        const uint32_t a = TIFFGetA(pixel);
        const uint32_t bg = 255 * (255 - a);
        const uint32_t r = (TIFFGetR(pixel) * a + bg) / 255;
        const uint32_t g = (TIFFGetG(pixel) * a + bg) / 255;
        const uint32_t b = (TIFFGetB(pixel) * a + bg) / 255;
        pixel = r | (g << 8) | (b << 16) | (0xFFu << 24);
    }

    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    EXPECT_TRUE(imagesIdentical(expected, *outImage));

    (void)std::remove(out.c_str());
}

/* ------------------------------- YCbCr ------------------------------- */

/* A width x length YCbCr image at 2x2 subsampling, in one strip, of Y = 80
 * and neutral chroma, with luma ReferenceBlackWhite 64-196, compressed
 * with @p compression (JPEG at quality 100, which keeps these flat samples
 * exactly).  A 1x16 image is smaller than one subsampling block across,
 * which Technical Note #2 allows (its samples are padded to whole
 * blocks). */
bool writeFlatYcbcr(const std::string &path, uint32_t width, uint32_t length,
                    uint16_t compression)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    const float refBlackWhite[6] = {64.0F,  196.0F, 128.0F,
                                    255.0F, 128.0F, 255.0F};
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, compression);
    if (compression == COMPRESSION_JPEG)
    {
        TIFFSetField(tif, TIFFTAG_JPEGQUALITY, 100);
    }
    TIFFSetField(tif, TIFFTAG_REFERENCEBLACKWHITE, refBlackWhite);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length);
    /* blocks of four luma samples, Cb and Cr; JPEG takes them in its
     * default JPEGCOLORMODE_RAW */
    const size_t blocks = static_cast<size_t>((width + 1) / 2) *
                          static_cast<size_t>((length + 1) / 2);
    std::vector<unsigned char> data(blocks * 6);
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = i % 6 < 4 ? 80 : 128;
    }
    const bool ok = TIFFWriteEncodedStrip(tif, 0, data.data(),
                                          static_cast<tmsize_t>(data.size())) ==
                    static_cast<tmsize_t>(data.size());
    TIFFClose(tif);
    return ok;
}

/* The RGBA pixel that TIFFYCbCrtoRGB() gives Y = 80 and neutral chroma with
 * the ReferenceBlackWhite of writeFlatYcbcr(): level 30. */
uint32_t flatYcbcrPixel()
{
    float coefficients[3] = {0.299F, 0.587F, 0.114F};
    float refBlackWhite[6] = {64.0F, 196.0F, 128.0F, 255.0F, 128.0F, 255.0F};
    TIFFYCbCrToRGB *ycbcr = TIFFYCbCrToRGBAlloc();
    EXPECT_NE(ycbcr, nullptr);
    if (ycbcr == nullptr)
    {
        return 0;
    }
    EXPECT_GE(TIFFYCbCrToRGBInit(ycbcr, coefficients, refBlackWhite), 0);
    uint32_t r = 0, g = 0, b = 0;
    TIFFYCbCrtoRGB(ycbcr, 80, 128, 128, &r, &g, &b);
    TIFFYCbCrToRGBFree(ycbcr);
    EXPECT_EQ(r, 30u);
    return r | (g << 8) | (b << 16) | (0xFFu << 24);
}

/* Convert @p in with tiff2rgba, whole and strip by strip (-b), and expect
 * every pixel of the output to be @p expected. */
void expectFlatConversion(tifftest::ScratchFiles &scratch,
                          const std::string &in, uint32_t width,
                          uint32_t length, uint32_t expected)
{
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{}, std::vector<std::string>{"-b"}})
    {
        const std::string mode = options.empty() ? "whole" : "-b";
        std::string name = in;
        name.append("_").append(mode).append(".tiff");
        const std::string out = scratch.add(name);
        std::vector<std::string> args = options;
        args.push_back(in);
        args.push_back(out);
        ASSERT_NO_FATAL_FAILURE(runTiff2RgbaOk(args)) << mode;
        std::string error;
        const std::optional<DecodedImage> image = decodeRGBA(out, 0, &error);
        ASSERT_TRUE(image.has_value()) << mode << ": " << error;
        EXPECT_EQ(image->width, width) << mode;
        EXPECT_EQ(image->height, length) << mode;
        for (size_t i = 0; i < image->pixels.size(); i++)
        {
            EXPECT_EQ(image->pixels[i], expected) << mode << " pixel " << i;
        }
    }
}

/* tiff2rgba converts the image, whole and strip by strip (-b), to the
 * level TIFFYCbCrtoRGB() gives Y = 80 with that ReferenceBlackWhite, 30.
 * It failed with "YCbCr subsampling (2,2) incompatible with image size
 * 1x16" (#1226). */
TEST(Tiff2RgbaYcbcr, SmallerThanOneBlockConverts)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2rgba_ycbcr_small.tiff");
    ASSERT_TRUE(writeFlatYcbcr(in, 1, 16, COMPRESSION_LZW));
    expectFlatConversion(scratch, in, 1, 16, flatYcbcrPixel());
}

/* The same for JPEG-compressed data, which libjpeg converted with the JFIF
 * equations, ignoring ReferenceBlackWhite: every pixel was 80 (#1225). */
TEST(Tiff2RgbaYcbcr, JpegReferenceBlackWhiteIsApplied)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    for (const uint32_t width : {32u, 1u})
    {
        const uint32_t length = width == 1 ? 16 : 32;
        std::string size = std::to_string(width);
        size.append("x").append(std::to_string(length));
        SCOPED_TRACE(size);
        std::string name = "tool_tiff2rgba_ycbcr_jpeg_";
        name.append(size).append(".tiff");
        const std::string in = scratch.add(name);
        ASSERT_TRUE(writeFlatYcbcr(in, width, length, COMPRESSION_JPEG));
        expectFlatConversion(scratch, in, width, length, flatYcbcrPixel());
    }
}

/* -8 selects BigTIFF, whether the output is created or an existing classic
 * TIFF is replaced. */
TEST(Tiff2RgbaOptions, BigTiffOptionWritesBigTiff)
{
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiff2rgba_bigtiff.tif";
    (void)std::remove(out.c_str());
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;

    const auto convert = [&](const std::vector<std::string> &options, bool big)
    {
        std::vector<std::string> args = options;
        args.insert(args.end(), {source, out});
        runTiff2RgbaOk(args);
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

    (void)std::remove(out.c_str());
}

TEST(Tiff2RgbaOptions, MissingFileFails)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2rgba_missing_out.tiff");
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2rgba", {"tiff2rgba-does-not-exist.tiff", out}), 1,
        "tiff2rgba-does-not-exist.tiff"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

} /* namespace */

/* ---------------------- command-line argument tests ---------------------- */
/* The rows of the argument matrix in tool_cli.h that apply to tiff2rgba. */

namespace
{
const char *const kCliUsage = "usage: tiff2rgba [options] input output";
} // namespace

TEST(Tiff2RgbaCli, NoArgumentsShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2rgba", {}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2RgbaCli, HelpPrintsUsageOnStdoutAndSucceeds)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2rgba", {"-h"}), 0,
                                     tifftest::Stream::Out, kCliUsage));
}

TEST(Tiff2RgbaCli, UnknownOptionShowsUsageAndFails)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2rgba_cli_unknown_out.tif");
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiff2rgba", {"-Q", imagePath("rgb-3c-8b.tiff"), out}), 1,
        tifftest::Stream::Err, kCliUsage));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(Tiff2RgbaCli, MissingOptionValueShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2rgba", {"-c"}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2RgbaCli, InvalidCompressionShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiff2rgba", {"-c", "bogus", "in.tif", "out.tif"}), 1,
        tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2RgbaCli, OneOperandShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2rgba", {"in.tif"}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2RgbaCli, MissingInputKeepsAFifoOutput)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2rgba_cli_fifo_out");
    if (!tifftest::makeFifo(out))
    {
        GTEST_SKIP() << "cannot create a FIFO";
    }
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2rgba", {"tool_tiff2rgba_cli_no_such.tif", out}), 1,
        "tool_tiff2rgba_cli_no_such.tif"));
    EXPECT_TRUE(tifftest::isFifo(out));
}

TEST(Tiff2RgbaCli, NonTiffInputFails)
{
    tifftest::ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiff2rgba_cli_junk.tif");
    const std::string out = scratch.add("tool_tiff2rgba_cli_junk_out.tif");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    EXPECT_TRUE(tifftest::failsWith(runTool("tiff2rgba", {junk, out}), 1,
                                    "Not a TIFF"));
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(Tiff2RgbaCli, UnwritableOutputFails)
{
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2rgba", {imagePath("rgb-3c-8b.tiff"),
                              "tool_tiff2rgba_cli_no_such_dir/out.tif"}),
        1, "tool_tiff2rgba_cli_no_such_dir/out.tif"));
}

TEST(Tiff2RgbaCli, FailedWriteFailsWithoutOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2rgba_full_out.tif");
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiff2rgba", {"-c", "none", imagePath("rgb-3c-8b.tiff"), out}, out));
}

/* A numeric option argument that is not a number, has trailing
 * characters, or does not fit its type, is rejected rather than taken as
 * a different value. */
TEST(Tiff2RgbaCli, InvalidNumbersShowUsageAndFail)
{
    const std::vector<std::vector<std::string>> cases = {{"-r", "abc"},
                                                         {"-B", "255x"}};
    for (const auto &args : cases)
    {
        std::vector<std::string> argv = args;
        argv.emplace_back("in.tif");
        argv.emplace_back("out.tif");
        EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2rgba", argv), 1,
                                         tifftest::Stream::Err, kCliUsage))
            << args[0] << " " << args[1];
    }
}
