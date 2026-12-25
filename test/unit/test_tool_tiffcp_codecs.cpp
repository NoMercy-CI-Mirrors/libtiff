/*
 * Black-box tests of the tiffcp command-line tool: the -c option, its
 * schemes and their sub-options, and the usage text which lists them.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"
#include "tool_tiffcp_image.h"

using tiffcptool::holdsImage;
using tiffcptool::Image;
using tiffcptool::readFile;
using tiffcptool::readTag16;
using tiffcptool::runTiffcp;
using tiffcptool::runTiffcpOk;
using tiffcptool::writeImage;
using tifftest::contains;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ScratchFiles;
using tifftest::showsUsage;
using tifftest::ToolResult;

namespace
{

const char *const kUsage = "usage: tiffcp [options] input... output";

struct Files
{
    ScratchFiles scratch;
    std::string in;
    std::string out;

    explicit Files(const std::string &name)
        : in(scratch.add("tool_tiffcp_" + name + "_in.tif")),
          out(scratch.add("tool_tiffcp_" + name + "_out.tif"))
    {
    }
};

Image rgbImage()
{
    Image img;
    img.spp = 3;
    return img;
}

Image bilevelImage()
{
    Image img;
    img.bps = 1;
    return img;
}

struct Scheme
{
    const char *option;
    uint16_t scheme;
    bool bilevel; /* needs a 1 bit input */
};

/* Every name which -c accepts, in the lossless forms. */
const Scheme kSchemes[] = {
    {"none", COMPRESSION_NONE, false},
    {"packbits", COMPRESSION_PACKBITS, false},
    {"lzw", COMPRESSION_LZW, false},
    {"zip", COMPRESSION_ADOBE_DEFLATE, false},
    {"lzma", COMPRESSION_LZMA, false},
    {"zstd", COMPRESSION_ZSTD, false},
    {"lerc", COMPRESSION_LERC, false},
    {"webp:p100", COMPRESSION_WEBP, false},
    {"jxl", COMPRESSION_JXL_DNG_1_7, false},
    {"jpeg2000", COMPRESSION_JP2000, false},
    {"g3", COMPRESSION_CCITTFAX3, true},
    {"g4", COMPRESSION_CCITTFAX4, true},
    {"jbig", COMPRESSION_JBIG, true},
    /* See issue #1323.  Most names are
     * matched as prefixes, so these are accepted. */
    {"lzwfoo", COMPRESSION_LZW, false},
    {"zipfoo", COMPRESSION_ADOBE_DEFLATE, false},
    {"lzmafoo", COMPRESSION_LZMA, false},
    {"zstdfoo", COMPRESSION_ZSTD, false},
    {"lercfoo", COMPRESSION_LERC, false},
    {"jxlfoo", COMPRESSION_JXL_DNG_1_7, false},
    {"jbigfoo", COMPRESSION_JBIG, true},
    {"g3foo", COMPRESSION_CCITTFAX3, true},
};

TEST(TiffcpCodec, EveryLosslessSchemeKeepsThePixels)
{
    for (const Scheme &s : kSchemes)
    {
        SCOPED_TRACE(s.option);
        if (!TIFFIsCODECConfigured(s.scheme))
        {
            continue;
        }
        Files f("scheme");
        Image img = s.bilevel ? bilevelImage() : rgbImage();
        if (s.scheme == COMPRESSION_JBIG)
        {
            /* The encoder takes a single strip only. */
            img.rowsPerStrip = img.length;
        }
        ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
        runTiffcpOk({"-c", s.option, f.in, f.out});
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION), s.scheme);
        EXPECT_TRUE(holdsImage(f.out, img));
        /* A further copy keeps the scheme of its input. */
        const std::string again = f.scratch.add("tool_tiffcp_scheme_again.tif");
        runTiffcpOk({f.out, again});
        EXPECT_EQ(readTag16(again, TIFFTAG_COMPRESSION), s.scheme);
        /* See issue #1323.  A copy of a
         * lossless WebP image without -c is compressed with loss. */
        EXPECT_EQ(static_cast<bool>(holdsImage(again, img)),
                  s.scheme != COMPRESSION_WEBP);
    }
}

TEST(TiffcpCodec, MalformedOptionsShowUsage)
{
    Files f("malformed");
    const char *const options[] = {
        "",         "None",    "nonex",   "packbitsx", "jp",       "lz",
        "sgilo",    "jbi",     "g4x",     "bogus",     "g3:",      "g3:3d",
        "g3:2d:x",  "lzw:",    "lzw:x",   "lzw:65536", "lzw:-1",   "zip:",
        "zip:x",    "zip:p",   "zip:px",  "zip:70000", "zip:s",    "zip:sx",
        "zip:2:q",  "lzma:x",  "zstd:x",  "webp:x",    "lerc:",    "lerc:x",
        "lerc:s",   "lerc:p",  "lerc:v",  "lerc:-1",   "lerc:1:x", "jpeg:",
        "jpeg:x",   "jpeg:-1", "jpeg:9o", "jpeg:50:x", "jxl:",     "jxl:e0",
        "jxl:e10",  "jxl:ex",  "jxl:d16", "jxl:d-1",   "jxl:a16",  "jxl:x",
        "jxl:e1:x",
    };
    for (const char *option : options)
    {
        SCOPED_TRACE(option);
        EXPECT_TRUE(showsUsage(runTiffcp({"-c", option, f.in, f.out}), 1,
                               tifftest::Stream::Err, kUsage));
    }
    EXPECT_FALSE(fileExists(f.out));
}

/* ----------------------------- predictor ------------------------------ */

TEST(TiffcpCodec, PredictorOptionAndCopy)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW support is not configured";
    }
    Files f("predictor");
    const Image img = rgbImage();
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    const std::string predicted =
        f.scratch.add("tool_tiffcp_predictor_two.tif");
    runTiffcpOk({"-c", "lzw:2", f.in, predicted});
    EXPECT_EQ(readTag16(predicted, TIFFTAG_PREDICTOR), 2);
    EXPECT_TRUE(holdsImage(predicted, img));

    struct Case
    {
        std::vector<std::string> options;
        uint16_t scheme;
        uint16_t predictor;
    };
    std::vector<Case> cases = {
        /* The predictor of the input is kept... */
        {{}, COMPRESSION_LZW, 2},
        {{"-c", "lzw"}, COMPRESSION_LZW, 2},
        /* ...unless one is given. */
        {{"-c", "lzw:1"}, COMPRESSION_LZW, 1},
        /* Sub-options accumulate over repeated -c options. */
        {{"-c", "lzw:1", "-c", "lzw"}, COMPRESSION_LZW, 1},
        /* See issue #1323.  What
         * follows a second colon is ignored. */
        {{"-c", "lzw:2:9"}, COMPRESSION_LZW, 2},
    };
    for (const auto &[name, scheme] :
         {std::pair<const char *, uint16_t>{"zip", COMPRESSION_ADOBE_DEFLATE},
          {"lzma", COMPRESSION_LZMA},
          {"zstd", COMPRESSION_ZSTD}})
    {
        if (TIFFIsCODECConfigured(scheme))
        {
            cases.push_back({{"-c", name}, scheme, 2});
            cases.push_back({{"-c", std::string(name) + ":1"}, scheme, 1});
            cases.push_back(
                {{"-c", "lzw:1", "-c", std::string(name)}, scheme, 1});
        }
    }
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.options.empty() ? std::string("no -c")
                                       : c.options.back());
        std::vector<std::string> args = c.options;
        args.insert(args.end(), {predicted, f.out});
        runTiffcpOk(args);
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION), c.scheme);
        EXPECT_EQ(readTag16(f.out, TIFFTAG_PREDICTOR), c.predictor);
        EXPECT_TRUE(holdsImage(f.out, img));
    }
    /* Uncompressed input has no predictor to copy. */
    runTiffcpOk({"-c", "lzw", f.in, f.out});
    EXPECT_EQ(readTag16(f.out, TIFFTAG_PREDICTOR), 1);
}

/* A predictor which the data cannot have is refused by the codec. */
TEST(TiffcpCodec, UnsuitablePredictorFails)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW support is not configured";
    }
    Files f("predictor_bad");
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, rgbImage()));
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "lzw:3", f.in, f.out}), 1,
                          "Floating point \"Predictor\" not supported"));
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "lzw:9", f.in, f.out}), 1,
                          "\"Predictor\" value 9 not supported"));
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, bilevelImage()));
    EXPECT_TRUE(
        failsWith(runTiffcp({"-c", "lzw:2", f.in, f.out}), 1,
                  "Horizontal differencing \"Predictor\" not supported"));
    EXPECT_FALSE(fileExists(f.out));
}

/* ------------------------------- levels ------------------------------- */

/* A smooth image, on which the compression level makes a difference. */
void writeSmooth(const std::string &path)
{
    Image img;
    img.width = 256;
    img.length = 256;
    img.rowsPerStrip = 256;
    tiffcptool::TiffPtr tif = tiffcptool::openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    tiffcptool::setImageTags(tif.get(), img);
    std::vector<uint8_t> row(img.width);
    for (uint32_t y = 0; y < img.length; y++)
    {
        for (uint32_t x = 0; x < img.width; x++)
        {
            row[x] = static_cast<uint8_t>((x + y) / 4);
        }
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1);
    }
}

size_t outputSize(const std::string &option, const Files &f)
{
    runTiffcpOk({"-c", option, "-r", "256", f.in, f.out});
    return readFile(f.out).size();
}

TEST(TiffcpCodec, DeflateLevelAndSubcodec)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        GTEST_SKIP() << "Deflate support is not configured";
    }
    Files f("zip_level");
    ASSERT_NO_FATAL_FAILURE(writeSmooth(f.in));
    const size_t stored = outputSize("zip:p0", f);
    const size_t best = outputSize("zip:p9", f);
    EXPECT_GT(stored, 65536u);
    EXPECT_LT(best, 16384u);
    EXPECT_LT(outputSize("zip:2:p9", f), stored);
    EXPECT_LT(outputSize("zip:s0:p9", f), 16384u);
    /* See issue #1323.  "p9" without a
     * colon is ignored. */
    EXPECT_EQ(outputSize("zipp0", f), outputSize("zip", f));
    /* A level out of range is reported, and the copy goes on. */
    const ToolResult level = runTiffcp({"-c", "zip:p99", f.in, f.out});
    EXPECT_EQ(level.exitCode, 0);
    EXPECT_TRUE(contains(level.errors, "Invalid ZipQuality value"))
        << level.errors;
    /* A subcodec out of range stops it. */
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "zip:s7", f.in, f.out}), 1,
                          "Invalid DeflateCodec value"));
    EXPECT_FALSE(fileExists(f.out));
}

TEST(TiffcpCodec, LzmaAndZstdLevels)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZMA) &&
        !TIFFIsCODECConfigured(COMPRESSION_ZSTD))
    {
        GTEST_SKIP() << "neither LZMA nor ZSTD support is configured";
    }
    Files f("lzma_level");
    ASSERT_NO_FATAL_FAILURE(writeSmooth(f.in));
    struct Case
    {
        const char *option;
        uint16_t scheme;
        const char *diagnostic; /* empty when the level is accepted */
    };
    const Case cases[] = {
        {"lzma:p1", COMPRESSION_LZMA, ""},
        {"lzma:2:p9", COMPRESSION_LZMA, ""},
        {"lzma:p99", COMPRESSION_LZMA, "Invalid LZMA2 preset: 99"},
        {"zstd:p1", COMPRESSION_ZSTD, ""},
        {"zstd:2:p19", COMPRESSION_ZSTD, ""},
        {"zstd:p999", COMPRESSION_ZSTD, "ZSTD_LEVEL should be between"},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.option);
        if (!TIFFIsCODECConfigured(c.scheme))
        {
            continue;
        }
        const ToolResult r = runTiffcp({"-c", c.option, f.in, f.out});
        EXPECT_EQ(r.exitCode, 0) << r.errors;
        if (c.diagnostic[0] == '\0')
        {
            EXPECT_EQ(r.errors, "");
        }
        else
        {
            EXPECT_TRUE(contains(r.errors, c.diagnostic)) << r.errors;
        }
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION), c.scheme);
    }
}

/* -------------------------------- LERC -------------------------------- */

struct LercParameters
{
    uint32_t count = 0;
    uint32_t addCompression = 0;
};

LercParameters lercParameters(const std::string &path)
{
    LercParameters result;
    tiffcptool::TiffPtr tif = tiffcptool::openTiff(path);
    uint32_t *values = nullptr;
    if (tif != nullptr &&
        TIFFGetField(tif.get(), TIFFTAG_LERC_PARAMETERS, &result.count,
                     &values) == 1 &&
        result.count >= 2)
    {
        result.addCompression = values[1];
    }
    return result;
}

TEST(TiffcpCodec, LercSubcodecAndError)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LERC))
    {
        GTEST_SKIP() << "LERC support is not configured";
    }
    Files f("lerc_sub");
    const Image img = rgbImage();
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    const bool zstd = TIFFIsCODECConfigured(COMPRESSION_ZSTD) != 0;
    struct Case
    {
        const char *option;
        uint32_t addCompression;
        const char *diagnostic;
    };
    std::vector<Case> cases = {
        {"lerc:s0", LERC_ADD_COMPRESSION_NONE, ""},
        {"lerc:p9", LERC_ADD_COMPRESSION_NONE, ""},
        {"lerc:s1", LERC_ADD_COMPRESSION_DEFLATE, ""},
        {"lerc:s1:p9", LERC_ADD_COMPRESSION_DEFLATE, ""},
    };
    if (zstd)
    {
        cases.push_back({"lerc:s2", LERC_ADD_COMPRESSION_ZSTD, ""});
        cases.push_back({"lerc:s2:p9", LERC_ADD_COMPRESSION_ZSTD, ""});
        cases.push_back({"lerc:s2:p30", LERC_ADD_COMPRESSION_ZSTD,
                         "ZSTD_LEVEL should be between"});
    }
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.option);
        const ToolResult r = runTiffcp({"-c", c.option, f.in, f.out});
        ASSERT_EQ(r.exitCode, 0) << r.errors;
        EXPECT_TRUE(contains(r.errors, c.diagnostic)) << r.errors;
        EXPECT_EQ(lercParameters(f.out).addCompression, c.addCompression);
        EXPECT_TRUE(holdsImage(f.out, img));
    }
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "lerc:s7", f.in, f.out}), 1,
                          "Invalid value for LercAdditionalCompression"));
    EXPECT_FALSE(fileExists(f.out));
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "lerc:s1:p99", f.in, f.out}), 1,
                          "Invalid ZipQuality value"));
    EXPECT_FALSE(fileExists(f.out));

    /* max_z_error allows a difference of up to its value. */
    runTiffcpOk({"-c", "lerc:5", f.in, f.out});
    tiffcptool::Pixels got;
    ASSERT_NO_FATAL_FAILURE(tiffcptool::readImage(f.out, got));
    uint32_t worst = 0;
    for (uint32_t y = 0; y < img.length; y++)
    {
        for (uint32_t x = 0; x < img.width; x++)
        {
            for (uint32_t s = 0; s < img.spp; s++)
            {
                const uint32_t a = got.at(x, y, s);
                const uint32_t b = tiffcptool::sampleValue(x, y, s, img.bps);
                const uint32_t difference = a > b ? a - b : b - a;
                worst = difference > worst ? difference : worst;
            }
        }
    }
    EXPECT_GT(worst, 0u);
    EXPECT_LE(worst, 5u);
}

/* -------------------------------- WebP -------------------------------- */

TEST(TiffcpCodec, WebpQuality)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_WEBP))
    {
        GTEST_SKIP() << "WebP support is not configured";
    }
    Files f("webp_quality");
    const Image img = rgbImage();
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    for (const char *option : {"webp", "webp:p10"})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({"-c", option, f.in, f.out});
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION), COMPRESSION_WEBP);
        EXPECT_FALSE(holdsImage(f.out, img));
    }
    const ToolResult zero = runTiffcp({"-c", "webp:p0", f.in, f.out});
    EXPECT_EQ(zero.exitCode, 0) << zero.errors;
    EXPECT_TRUE(contains(zero.errors, "WEBP_LEVEL should be between"))
        << zero.errors;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, Image()));
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "webp", f.in, f.out}), 1,
                          "doesn't support 1 bands"));
    EXPECT_FALSE(fileExists(f.out));
}

/* -------------------------------- JPEG -------------------------------- */

struct JpegOutput
{
    uint16_t photometric = 0;
    uint16_t horizontal = 0;
    uint16_t vertical = 0;
};

JpegOutput jpegOutput(const std::string &path)
{
    JpegOutput result;
    result.photometric = readTag16(path, TIFFTAG_PHOTOMETRIC);
    tiffcptool::TiffPtr tif = tiffcptool::openTiff(path);
    if (tif != nullptr && result.photometric == PHOTOMETRIC_YCBCR)
    {
        (void)TIFFGetFieldDefaulted(tif.get(), TIFFTAG_YCBCRSUBSAMPLING,
                                    &result.horizontal, &result.vertical);
    }
    return result;
}

TEST(TiffcpCodec, JpegQualityAndColour)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is not configured";
    }
    Files f("jpeg_opts");
    Image img = rgbImage();
    img.width = 64;
    img.length = 64;
    img.rowsPerStrip = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    struct Case
    {
        std::vector<std::string> options;
        bool rgb;
    };
    const Case cases[] = {
        {{"-c", "jpeg"}, false},
        {{"-c", "jpeg:r"}, true},
        {{"-c", "jpeg:r:50"}, true},
        {{"-c", "jpeg:50:r"}, true},
        /* The r of an earlier -c stays in force. */
        {{"-c", "jpeg:r", "-c", "jpeg"}, true},
        /* See issue #1323.  "jpeg" is
         * matched as a prefix. */
        {{"-c", "jpegfoo"}, false},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.options.back());
        std::vector<std::string> args = c.options;
        args.insert(args.end(), {f.in, f.out});
        runTiffcpOk(args);
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
        const JpegOutput out = jpegOutput(f.out);
        EXPECT_EQ(out.photometric, c.rgb ? PHOTOMETRIC_RGB : PHOTOMETRIC_YCBCR);
        if (!c.rgb)
        {
            EXPECT_EQ(out.horizontal, 2);
            EXPECT_EQ(out.vertical, 2);
        }
    }
    runTiffcpOk({"-c", "jpeg:10", f.in, f.out});
    const size_t low = readFile(f.out).size();
    runTiffcpOk({"-c", "jpeg:95", f.in, f.out});
    const size_t high = readFile(f.out).size();
    EXPECT_LT(low, high);
    /* The last quality given is used, and the default is 75. */
    runTiffcpOk({"-c", "jpeg:95", "-c", "jpeg:10", f.in, f.out});
    EXPECT_EQ(readFile(f.out).size(), low);
    runTiffcpOk({"-c", "jpeg", f.in, f.out});
    const std::string plain = readFile(f.out);
    runTiffcpOk({"-c", "jpeg:75", f.in, f.out});
    EXPECT_EQ(readFile(f.out), plain);
    /* See issue #1323.  A quality
     * above 100 is accepted without a diagnostic. */
    const ToolResult r = runTiffcp({"-c", "jpeg:101", f.in, f.out});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(r.errors, "");
}

/* Images which JPEG cannot hold are refused by the codec. */
TEST(TiffcpCodec, JpegRefusesUnsuitableImages)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is not configured";
    }
    Files f("jpeg_bad");
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, bilevelImage()));
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "jpeg", f.in, f.out}), 1,
                          "BitsPerSample 1 not allowed for JPEG"));
    EXPECT_FALSE(fileExists(f.out));
    EXPECT_TRUE(
        failsWith(runTiffcp({"-c", "jpeg",
                             tifftest::imagePath("palette-1c-8b.tiff"), f.out}),
                  1, "PhotometricInterpretation 3 not allowed for JPEG"));
    EXPECT_FALSE(fileExists(f.out));
}

/* ------------------------------- JPEG XL ------------------------------ */

TEST(TiffcpCodec, JpegXlOptions)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JXL_DNG_1_7))
    {
        GTEST_SKIP() << "JPEG XL support is not configured";
    }
    Files f("jxl_opts");
    Image img;
    img.spp = 4;
    tiffcptool::TiffPtr tif = tiffcptool::openTiff(f.in, "w");
    ASSERT_NE(tif, nullptr);
    tiffcptool::setImageTags(tif.get(), img);
    TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    const uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
    TIFFSetField(tif.get(), TIFFTAG_EXTRASAMPLES, 1, &alpha);
    ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    tif.reset();
    for (const char *option : {"jxl:e1", "jxl:e9"})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({"-c", option, f.in, f.out});
        EXPECT_TRUE(holdsImage(f.out, img));
    }
    for (const char *option : {"jxl:d5", "jxl:e3:d5:a5"})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({"-c", option, f.in, f.out});
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION),
                  COMPRESSION_JXL_DNG_1_7);
        EXPECT_FALSE(holdsImage(f.out, img));
    }
    /* A lossy alpha distance alone also gives a lossy image. */
    const ToolResult r = runTiffcp({"-c", "jxl:a5", f.in, f.out});
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_FALSE(holdsImage(f.out, img));
}

/* ------------------------------- SGILog ------------------------------- */

/* A 16 bit grey image is compressed as LogL.  See issue #1323.
 * "sgilog24" is matched as "sgilog", and does not select the 24 bit
 * encoding. */
TEST(TiffcpCodec, SgilogFromGreyImage)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_SGILOG))
    {
        GTEST_SKIP() << "SGILog support is not configured";
    }
    Files f("sgilog");
    Image img;
    img.bps = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, img));
    for (const char *option : {"sgilog", "sgilog24"})
    {
        SCOPED_TRACE(option);
        runTiffcpOk({"-c", option, f.in, f.out});
        EXPECT_EQ(readTag16(f.out, TIFFTAG_COMPRESSION), COMPRESSION_SGILOG);
        EXPECT_EQ(readTag16(f.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_LOGL);
    }
    ASSERT_NO_FATAL_FAILURE(writeImage(f.in, rgbImage()));
    EXPECT_TRUE(failsWith(runTiffcp({"-c", "sgilog", f.in, f.out}), 1,
                          "SGILog compression supported only for"));
    EXPECT_FALSE(fileExists(f.out));
}

/* ------------------------------- usage -------------------------------- */

bool has(uint16_t scheme) { return TIFFIsCODECConfigured(scheme) != 0; }

/* The lines of the usage text which list -c schemes, for this build. */
std::string codecUsage()
{
    std::string text;
    if (has(COMPRESSION_LZW))
    {
        text += " -c lzw[:opts]   compress output with Lempel-Ziv & Welch "
                "encoding\n"
                "    #            set predictor value\n"
                "    For example, -c lzw:2 for LZW-encoded data with "
                "horizontal differencing\n";
    }
    if (has(COMPRESSION_ADOBE_DEFLATE))
    {
        text += " -c zip[:opts]   compress output with deflate encoding\n"
                "    #            set predictor value\n"
                "    p#           set compression level (preset)\n"
                "    For example, -c zip:3:p9 for maximum compression level "
                "and floating\n"
                "                 point predictor.\n";
    }
    if (has(COMPRESSION_LERC))
    {
        text += " -c lerc[:opts]  compress output with LERC encoding\n"
                "    #            set max_z_error value\n"
                "    p#           set compression level (preset)\n"
                "    v#           set Lerc2 version: 2 to 6 (default 4)\n";
        if (has(COMPRESSION_ZSTD))
        {
            text += "    s#           set subcodec: 0=none, 1=deflate, 2=zstd "
                    "(default 0)\n"
                    "    For example, -c lerc:0.5:s2:p22 for max_z_error "
                    "0.5,\n"
                    "    zstd additional compression with maximum "
                    "compression level.\n";
        }
        else
        {
            text += "    s#           set subcodec: 0=none, 1=deflate "
                    "(default 0)\n"
                    "    For example, -c lerc:0.5:s1:p12 for max_z_error "
                    "0.5,\n"
                    "    deflate additional compression with maximum "
                    "compression level.\n";
        }
    }
    if (has(COMPRESSION_LZMA))
    {
        text += " -c lzma[:opts]  compress output with LZMA2 encoding\n"
                "    #            set predictor value\n"
                "    p#           set compression level (preset)\n";
    }
    if (has(COMPRESSION_ZSTD))
    {
        text += " -c zstd[:opts]  compress output with ZSTD encoding\n"
                "    #            set predictor value\n"
                "    p#           set compression level (preset)\n";
    }
    if (has(COMPRESSION_WEBP))
    {
        text += " -c webp[:opts]  compress output with WEBP encoding\n"
                "    p#           set lossy quality level (1-99, default "
                "75)\n"
                "    p100         use lossless compression\n";
    }
    if (has(COMPRESSION_JPEG))
    {
        text += " -c jpeg[:opts]  compress output with JPEG encoding\n"
                "    #            set compression quality level (0-100, "
                "default 75)\n"
                "    r            output color image as RGB rather than "
                "YCbCr\n"
                "    For example, -c jpeg:r:50 for JPEG-encoded RGB with 50% "
                "comp. quality\n";
    }
    if (has(COMPRESSION_JP2000))
    {
        text += " -c jpeg2000[:opts]\n"
                "                 compress output with JPEG 2000 encoding\n"
                "    p#           target PSNR in dB, 0.01 to 1000 (lossy), "
                "or 0 for none\n"
                "    r#           target compression ratio, over 1 to 1e9 "
                "(lossy), or 0\n"
                "                 for none\n"
                "    At most one of p and r may be non-zero; with neither, "
                "the output is\n"
                "    lossless.\n";
    }
    if (has(COMPRESSION_JXL_DNG_1_7))
    {
        text += " -c jxl[:opts]\n"
                "                 compress output with JPEG-XL encoding\n"
                "    e#           level of effort (1-9, default 5)\n"
                "    d#           distance level for lossy compression\n"
                "                 (0-15, lower value = higher quality).\n"
                "    a#           distance level for lossy compression of "
                "alpha channel\n"
                "                 (0-15, lower value = higher quality).\n";
    }
    if (has(COMPRESSION_JBIG))
    {
        text += " -c jbig         compress output with ISO JBIG encoding\n";
    }
    if (has(COMPRESSION_PACKBITS))
    {
        text += " -c packbits     compress output with packbits encoding\n";
    }
    if (has(COMPRESSION_CCITTFAX3))
    {
        text += " -c g3[:opts]    compress output with CCITT Group 3 "
                "encoding\n"
                "    1d           use default CCITT Group 3 1D-encoding\n"
                "    2d           use optional CCITT Group 3 2D-encoding\n"
                "    fill         byte-align EOL codes\n"
                "    For example, -c g3:2d:fill for G3-2D-encoded data with "
                "byte-aligned EOLs\n"
                " -c g4           compress output with CCITT Group 4 "
                "encoding\n";
    }
    if (has(COMPRESSION_SGILOG))
    {
        text += " -c sgilog       compress output with SGILOG encoding\n";
    }
    if (!text.empty())
    {
        text += " -c none         use no compression algorithm on output\n";
    }
    return text;
}

TEST(TiffcpUsage, ListsTheOptionsAndTheSchemesOfThisBuild)
{
    const std::string head =
        "Copy, convert, or combine TIFF files\n\n"
        "usage: tiffcp [options] input... output\n"
        "where options are:\n"
        " -a              append to output instead of overwriting\n"
        " -o offset       set initial directory offset\n"
        " -p contig       pack samples contiguously (e.g. RGBRGB...)\n"
        " -p separate     store samples separately (e.g. "
        "RRR...GGG...BBB...)\n"
        " -s              write output in strips\n"
        " -t              write output in tiles\n"
        " -x              force the merged tiff pages in sequence\n"
        " -8              write BigTIFF instead of default ClassicTIFF\n"
        " -B              write big-endian instead of native byte order\n"
        " -L              write little-endian instead of native byte order\n"
        " -M              disable use of memory-mapped files\n"
        " -C              disable strip chopping\n"
        " -i              ignore read errors\n"
        " -b file[,#]     bias (dark) monochrome image to be subtracted from "
        "all others\n"
        " -,=%            use % rather than , to separate image #'s (per Note "
        "below)\n"
        " -m size         set maximum memory allocation size (MiB). 0 to "
        "disable limit.\n"
        "\n"
        " -r #            make each strip have no more than # rows\n"
        " -w #            set output tile width (pixels)\n"
        " -l #            set output tile length (pixels)\n"
        "\n"
        " -f lsb2msb      force lsb-to-msb FillOrder for output\n"
        " -f msb2lsb      force msb-to-lsb FillOrder for output\n"
        "\n";
    const std::string tail =
        "\n"
        "Note that input filenames may be of the form filename,x,y,z\n"
        "where x, y, and z specify image numbers in the filename to copy.\n"
        "example: tiffcp -b esp.tif,1 esp.tif,0 test.tif\n"
        "    subtract 2nd image in esp.tif from 1st yielding result "
        "test.tif\n";
    const ToolResult r = runTiffcp({"-h"});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    const std::string version = std::string(TIFFGetVersion()) + "\n\n";
    ASSERT_EQ(r.output.substr(0, version.size()), version);
    std::string text = r.output.substr(version.size());
    /* The build may or may not have libdeflate, which no public function
     * reports. */
    const std::string subcodec =
        "    s#           set subcodec: 0=zlib, 1=libdeflate (default 1)\n";
    const size_t at = text.find(subcodec);
    if (at != std::string::npos)
    {
        text.erase(at, subcodec.size());
    }
    EXPECT_EQ(text, head + codecUsage() + tail);
}

} // namespace
