/*
 * The -c option of raw2tiff (tools/raw2tiff.c): each scheme of the build, its
 * ':' forms, and what it refuses.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_raw2tiff.h"

namespace
{

using namespace raw2tifftool;

/* 64 x 8 samples of one byte, which compress. */
Bytes smooth()
{
    Bytes bytes(64 * 8);
    for (size_t i = 0; i < bytes.size(); i++)
    {
        bytes[i] = static_cast<uint8_t>(i / 64 + i % 64);
    }
    return bytes;
}

std::vector<std::string> smoothOptions(std::vector<std::string> more)
{
    std::vector<std::string> options(more.size() + 4);
    options[0] = "-w";
    options[1] = "64";
    options[2] = "-l";
    options[3] = "8";
    for (size_t i = 0; i < more.size(); i++)
    {
        options[i + 4] = more[i];
    }
    return options;
}

struct CompressionCase
{
    const char *name;
    std::vector<std::string> options;
    uint16_t compression;
    uint16_t predictor; /* 0: no Predictor tag */
};

class Raw2TiffCompression : public testing::TestWithParam<CompressionCase>
{
};

/* The names are matched as prefixes: "lzw", "zip" and "jpeg" begin them, and
 * what follows their suboptions is ignored.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(Raw2TiffCompression, IsWrittenAndDecodesToTheInput)
{
    const CompressionCase &c = GetParam();
    SKIP_WITHOUT_CODEC(c.compression, c.name);
    const Files files;
    EXPECT_TRUE(quiet(files.convert(smooth(), smoothOptions(c.options))));
    const Output output(files.out);
    ASSERT_NE(output.tif, nullptr);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_COMPRESSION), c.compression);
    uint16_t predictor = 0;
    if (TIFFGetField(output.tif, TIFFTAG_PREDICTOR, &predictor) != 1)
    {
        predictor = 0;
    }
    EXPECT_EQ(predictor, c.predictor);
    EXPECT_EQ(scanlines(output.tif), smooth());
}

INSTANTIATE_TEST_SUITE_P(
    Forms, Raw2TiffCompression,
    testing::Values(
        CompressionCase{"None", {"-c", "none"}, COMPRESSION_NONE, 0},
        CompressionCase{
            "PackBits", {"-c", "packbits"}, COMPRESSION_PACKBITS, 0},
        CompressionCase{"Lzw", {"-c", "lzw"}, COMPRESSION_LZW, 0},
        CompressionCase{"LzwPredictor", {"-c", "lzw:2"}, COMPRESSION_LZW, 2},
        CompressionCase{
            "LzwPredictorNone", {"-c", "lzw:0"}, COMPRESSION_LZW, 0},
        CompressionCase{"LzwPredictorOne", {"-c", "lzw:1"}, COMPRESSION_LZW, 1},
        CompressionCase{"LzwLonger", {"-c", "lzwfoo"}, COMPRESSION_LZW, 0},
        CompressionCase{
            "LzwTrailing", {"-c", "lzw:2:junk"}, COMPRESSION_LZW, 2},
        CompressionCase{"Zip", {"-c", "zip"}, COMPRESSION_ADOBE_DEFLATE, 0},
        CompressionCase{
            "ZipPredictor", {"-c", "zip:2"}, COMPRESSION_ADOBE_DEFLATE, 2},
        CompressionCase{
            "ZipLonger", {"-c", "zipper"}, COMPRESSION_ADOBE_DEFLATE, 0},
        CompressionCase{
            "ZipTrailing", {"-c", "zip:2:junk"}, COMPRESSION_ADOBE_DEFLATE, 2},
        /* A predictor stays set for a later -c.
         * TODO(maintainer): cite the issue number once filed. */
        CompressionCase{"PredictorKept",
                        {"-c", "lzw:2", "-c", "zip"},
                        COMPRESSION_ADOBE_DEFLATE,
                        2},
        CompressionCase{"TheLastSchemeCounts",
                        {"-c", "zip", "-c", "none"},
                        COMPRESSION_NONE,
                        0}),
    [](const testing::TestParamInfo<CompressionCase> &info)
    { return info.param.name; });

TEST(Raw2TiffCompressionForms, PackBitsIsTheDefault)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const Files files;
    EXPECT_TRUE(quiet(files.convert(smooth(), smoothOptions({}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(rows(files.out), smooth());
}

TEST(Raw2TiffCompressionForms, BandInterleavedInputIsCompressed)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const Files files;
    EXPECT_TRUE(
        quiet(files.convert(counting(12), {"-c", "packbits", "-w", "2", "-l",
                                           "2", "-b", "3", "-i", "band"})));
    EXPECT_EQ(rows(files.out), (Bytes{1, 5, 9, 2, 6, 10, 3, 7, 11, 4, 8, 12}));
}

TEST(Raw2TiffCompressionForms, FloatingPointPredictor)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Files files;
    const Bytes input = hostBytes(std::vector<float>{1.0F, 2.0F, 3.0F, 4.0F});
    EXPECT_TRUE(quiet(files.convert(
        input, {"-c", "lzw:3", "-w", "2", "-l", "2", "-d", "float"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PREDICTOR), 3);
    EXPECT_EQ(rows(files.out), input);
}

TEST(Raw2TiffCompressionForms, RefusedNamesAndSuboptionsShowTheUsageText)
{
    for (const char *value : {"",           "no",        "none:1",
                              "packbits:1", "lz",        "zi",
                              "jpe",        "g4",        "lzma",
                              "lzw:",       "lzw:x",     "lzw:65536",
                              "lzw:-1",     "zip:",      "zip:2x",
                              "zip:65536",  "jpeg:",     "jpeg:x",
                              "jpeg::75",   "jpeg:75:x", "jpeg:4294967296",
                              "jpeg:5x"})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            runTool("raw2tiff", {"-c", value, "a", "b"}), 1, "", usageText()))
            << value;
    }
}

TEST(Raw2TiffCompressionForms, APredictorTheCodecRefusesLeavesNoOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Files files;
    files.write(smooth());
    const ToolResult result = files.run(smoothOptions({"-c", "lzw:3"}));
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors,
                         "Floating point \"Predictor\" not supported with 1 "
                         "data format."))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, ": scanline 0: Write error.\n"))
        << result.errors;
    EXPECT_FALSE(fileExists(files.out));
}

/* --------------------------------- JPEG --------------------------------- */

/* The bytes of a JPEG output of the grey image smooth() with @p scheme. */
std::string jpegFile(const Files &files, const std::vector<std::string> &scheme)
{
    const ToolResult result = files.convert(smooth(), smoothOptions(scheme));
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    return readFile(files.out);
}

TEST(Raw2TiffJpeg, TheQualityIs75ByDefault)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    const std::string byDefault = jpegFile(files, {"-c", "jpeg"});
    ASSERT_FALSE(byDefault.empty());
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(jpegFile(files, {"-c", "jpeg:75"}), byDefault);
    EXPECT_NE(jpegFile(files, {"-c", "jpeg:40"}), byDefault);
}

/* A quality above 100 is accepted and is written as 100 is (the library
 * does not check it).
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffJpeg, AQualityAboveOneHundredIsAccepted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    const std::string best = jpegFile(files, {"-c", "jpeg:100"});
    ASSERT_FALSE(best.empty());
    EXPECT_EQ(jpegFile(files, {"-c", "jpeg:101"}), best);
    EXPECT_EQ(jpegFile(files, {"-c", "jpeg:2147483647"}), best);
}

/* Anything that begins with r selects the raw colour mode, which stays for a
 * later -c, and so does the quality.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffJpeg, RawColourModeAndQualityAreKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    const auto photometric = [&files](const std::vector<std::string> &scheme)
    {
        std::vector<std::string> options = {"-w", "16", "-l", "16",
                                            "-b", "3",  "-p", "rgb"};
        for (const std::string &arg : scheme)
        {
            options.emplace_back(arg);
        }
        const ToolResult result = files.convert(rgbGradient(), options);
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        return tag16(files.out, TIFFTAG_PHOTOMETRIC);
    };
    EXPECT_EQ(photometric({"-c", "jpeg"}), PHOTOMETRIC_YCBCR);
    EXPECT_EQ(photometric({"-c", "jpeg:r"}), PHOTOMETRIC_RGB);
    EXPECT_EQ(photometric({"-c", "jpeg:rubbish"}), PHOTOMETRIC_RGB);
    EXPECT_EQ(photometric({"-c", "jpeg:r", "-c", "jpeg"}), PHOTOMETRIC_RGB);
    EXPECT_EQ(photometric({"-c", "jpeg:r:40"}), PHOTOMETRIC_RGB);
}

TEST(Raw2TiffJpeg, OnlyThreeBandRgbBecomesYCbCr)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    EXPECT_TRUE(quiet(
        files.convert(smooth(), smoothOptions({"-c", "jpeg", "-p", "rgb"}))));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{64, 8, 1}));
    EXPECT_TRUE(quiet(files.convert(
        rgbGradient(), {"-w", "16", "-l", "16", "-b", "3", "-c", "jpeg"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
}

/* With -p ycbcr the input is taken to be RGB: the file is the one which
 * -p rgb gives for the same bytes.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffJpeg, YCbCrInputIsConvertedAsThoughItWereRgb)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    std::string bytes[2];
    const char *const photometric[2] = {"rgb", "ycbcr"};
    for (size_t i = 0; i < 2; i++)
    {
        EXPECT_TRUE(quiet(files.convert(rgbGradient(),
                                        {"-w", "16", "-l", "16", "-b", "3",
                                         "-p", photometric[i], "-c", "jpeg"})));
        bytes[i] = readFile(files.out);
    }
    ASSERT_FALSE(bytes[0].empty());
    EXPECT_EQ(bytes[0], bytes[1]);
}

TEST(Raw2TiffJpeg, ACodecErrorLeavesNoOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const Files files;
    files.write(smooth());
    const ToolResult result =
        files.run(smoothOptions({"-c", "jpeg", "-p", "ycbcr"}));
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, ": scanline 0: Write error.\n"))
        << result.errors;
    EXPECT_FALSE(fileExists(files.out));
}

} // namespace
