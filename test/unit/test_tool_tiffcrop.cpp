/*
 * Black-box tests of the tiffcrop command-line tool (tools/tiffcrop.c),
 * run as a child process through tool_runner.h.
 *
 * These tests replace the tiffcrop shell scripts and their CMake twins,
 * and extend them: where the scripts checked only the exit status plus a
 * `tiffinfo -D` walk, these tests compute the expected output pixels
 * from the source image (rotation, flip, crop region) and compare every
 * pixel, alongside structural and tag checks.
 *
 * Replaced scripts (Autotools) and CMake test definitions:
 *  - tiffcrop-R90-<image>.sh / add_convert_tests(tiffcrop R90 "-R90")
 *                                            -> TiffcropR90
 *  - tiffcrop-doubleflip-<image>.sh / add_convert_tests(tiffcrop
 *    doubleflip "-F both")                   -> TiffcropDoubleflip
 *
 * Output files follow the "<suite>_<test>_..." naming convention from
 * tiff_image_compare.h and are removed when each test ends.
 */

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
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
using tifftest::imagesClose;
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

/* Run tiffcrop and require success; failures show the captured stderr. */
void runTiffcropOk(const std::vector<std::string> &args)
{
    ToolResult result = runTool("tiffcrop", args);
    ASSERT_EQ(result.exitCode, 0) << "tiffcrop failed; stderr:\n"
                                  << result.errors << "\nstdout:\n"
                                  << result.output;
}

/* Rotate 90 degrees clockwise: dst(x, y) = src(y, H-1-x). */
DecodedImage rotate90(const DecodedImage &src)
{
    DecodedImage dst;
    dst.width = src.height;
    dst.height = src.width;
    dst.pixels.resize(src.pixels.size());
    for (uint32_t y = 0; y < dst.height; y++)
    {
        for (uint32_t x = 0; x < dst.width; x++)
        {
            dst.pixels[static_cast<size_t>(y) * dst.width + x] =
                src.pixels[static_cast<size_t>(src.height - 1 - x) * src.width +
                           y];
        }
    }
    return dst;
}

/* Flip both ways (180-degree rotation): dst(x, y) = src(W-1-x, H-1-y). */
DecodedImage flipBoth(const DecodedImage &src)
{
    DecodedImage dst;
    dst.width = src.width;
    dst.height = src.height;
    dst.pixels.assign(src.pixels.rbegin(), src.pixels.rend());
    return dst;
}

/* The JPEG matrix cell re-encodes through libjpeg, which is lossy; the
 * worst channel difference observed with libjpeg-turbo was 41 for one
 * pass (see the tiffcp suite); a rotation pass stays in the same range,
 * pinned with the same headroom. */
constexpr int kJpegTolerance = 56;

/* Run "tiffcrop <args...> <src> <out>" and compare against the expected
 * rendering; expected.width/height also pin the output's dimension tags. */
void runTransformCase(const ToolImage &param,
                      const std::vector<std::string> &args, const char *outTag,
                      const DecodedImage &expected)
{
    const std::string source = imagePath(param.name);
    const std::string out =
        std::string("tool_tiffcrop_") + outTag + "_" + param.name;

    std::vector<std::string> argv = args;
    argv.push_back(source);
    argv.push_back(out);
    runTiffcropOk(argv);

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(directoryCount(out), 1);
    /* tiffcrop re-encodes with the source's compression scheme. */
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION),
              readTag16(source, TIFFTAG_COMPRESSION));

    std::string error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    EXPECT_EQ(outImage->width, expected.width);
    EXPECT_EQ(outImage->height, expected.height);
    if (param.requiredCodec == COMPRESSION_JPEG)
    {
        EXPECT_TRUE(imagesClose(expected, *outImage, kJpegTolerance));
    }
    else
    {
        EXPECT_TRUE(imagesIdentical(expected, *outImage));
    }

    (void)std::remove(out.c_str());
}

std::string transformName(const testing::TestParamInfo<ToolImage> &info)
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

/* --------------------------- rotation (R90) --------------------------- */

class TiffcropR90 : public testing::TestWithParam<ToolImage>
{
};

TEST_P(TiffcropR90, RotatesNinetyDegrees)
{
    const ToolImage &param = GetParam();
    if (param.requiredCodec != 0)
    {
        SKIP_WITHOUT_CODEC(param.requiredCodec, param.name);
    }

    std::string error;
    std::optional<DecodedImage> sourceImage =
        decodeRGBA(imagePath(param.name), 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << param.name << ": " << error;

    runTransformCase(param, {"-R90"}, "r90", rotate90(*sourceImage));
}

INSTANTIATE_TEST_SUITE_P(Images, TiffcropR90,
                         testing::ValuesIn(tifftest::kToolImages),
                         transformName);

/* ------------------------- flip both (-F both) ------------------------ */

class TiffcropDoubleflip : public testing::TestWithParam<ToolImage>
{
};

TEST_P(TiffcropDoubleflip, FlipsHorizontallyAndVertically)
{
    const ToolImage &param = GetParam();
    if (param.requiredCodec != 0)
    {
        SKIP_WITHOUT_CODEC(param.requiredCodec, param.name);
    }

    std::string error;
    std::optional<DecodedImage> sourceImage =
        decodeRGBA(imagePath(param.name), 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << param.name << ": " << error;

    runTransformCase(param, {"-F", "both"}, "doubleflip",
                     flipBoth(*sourceImage));
}

INSTANTIATE_TEST_SUITE_P(Images, TiffcropDoubleflip,
                         testing::ValuesIn(tifftest::kToolImages),
                         transformName);

/* ------------------------- extract (-U px -E top) --------------------- */

/* The top-left region -U px -E top -X <w> -Y <h> selects, clamped to the
 * image size. */
DecodedImage extractRegion(const DecodedImage &src, uint32_t width,
                           uint32_t height)
{
    DecodedImage dst;
    dst.width = std::min(width, src.width);
    dst.height = std::min(height, src.height);
    dst.pixels.resize(static_cast<size_t>(dst.width) * dst.height);
    for (uint32_t y = 0; y < dst.height; y++)
    {
        for (uint32_t x = 0; x < dst.width; x++)
        {
            dst.pixels[static_cast<size_t>(y) * dst.width + x] =
                src.pixels[static_cast<size_t>(y) * src.width + x];
        }
    }
    return dst;
}

class TiffcropExtract : public testing::TestWithParam<ToolImage>
{
};

TEST_P(TiffcropExtract, ExtractsTheTopLeftRegion)
{
    const ToolImage &param = GetParam();
    if (param.requiredCodec != 0)
    {
        SKIP_WITHOUT_CODEC(param.requiredCodec, param.name);
    }

    std::string error;
    std::optional<DecodedImage> sourceImage =
        decodeRGBA(imagePath(param.name), 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << param.name << ": " << error;

    runTransformCase(param, {"-U", "px", "-E", "top", "-X", "60", "-Y", "60"},
                     "extract", extractRegion(*sourceImage, 60, 60));
}

INSTANTIATE_TEST_SUITE_P(Images, TiffcropExtract,
                         testing::ValuesIn(tifftest::kToolImages),
                         transformName);

/* ------------------------- zones (-E left -Z) ------------------------- */

/* Composite zone selection from the left edge: zone seg:total covers the
 * columns [floor(W*(seg-1)/total), max(same, floor(W*seg/total)-1)], and
 * the selected zones' columns are spliced together in the order given
 * (tools/tiffcrop.c getCropOffsets, EDGE_LEFT).  On tiny images zones
 * can overlap (each clamps to column 0), so the composite can be wider
 * than the source. */
DecodedImage zoneComposite(const DecodedImage &src,
                           const std::vector<int> &segments, int total)
{
    if (src.width == 0)
    {
        return src; /* no columns to select */
    }
    std::vector<uint32_t> columns;
    for (int seg : segments)
    {
        uint32_t x1 =
            static_cast<uint32_t>(src.width * 1.0 * (seg - 1) / total);
        uint32_t x2 = static_cast<uint32_t>(src.width * 1.0 * seg / total);
        if (x2 > 0)
        {
            x2 = x2 - 1;
        }
        if (x2 < x1)
        {
            x2 = x1;
        }
        if (x2 >= src.width)
        {
            x2 = src.width - 1;
        }
        for (uint32_t x = x1; x <= x2; x++)
        {
            columns.push_back(x);
        }
    }
    DecodedImage dst;
    dst.width = static_cast<uint32_t>(columns.size());
    dst.height = src.height;
    dst.pixels.resize(static_cast<size_t>(dst.width) * dst.height);
    for (uint32_t y = 0; y < dst.height; y++)
    {
        for (uint32_t x = 0; x < dst.width; x++)
        {
            dst.pixels[static_cast<size_t>(y) * dst.width + x] =
                src.pixels[static_cast<size_t>(y) * src.width + columns[x]];
        }
    }
    return dst;
}

class TiffcropZones : public testing::TestWithParam<ToolImage>
{
};

TEST_P(TiffcropZones, CompositesTheFirstTwoQuartersFromTheLeft)
{
    const ToolImage &param = GetParam();
    if (param.requiredCodec != 0)
    {
        SKIP_WITHOUT_CODEC(param.requiredCodec, param.name);
    }

    std::string error;
    std::optional<DecodedImage> sourceImage =
        decodeRGBA(imagePath(param.name), 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << param.name << ": " << error;

    runTransformCase(param, {"-E", "left", "-Z", "1:4,2:4"}, "zones",
                     zoneComposite(*sourceImage, {1, 2}, 4));
}

INSTANTIATE_TEST_SUITE_P(Images, TiffcropZones,
                         testing::ValuesIn(tifftest::kToolImages),
                         transformName);

/* ----------------------------- pipeline ------------------------------- */

void setEnvVar(const char *name, const char *value)
{
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void unsetEnvVar(const char *name)
{
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

/* Port of tiffcrop-tiled-bilevel.sh: tiffcrop must copy a tiled bilevel
 * image unchanged, whatever the heap holds. */
TEST(TiffcropPipeline, TiledBilevelCopiesUnchanged)
{
    const std::string source = imagePath("miniswhite-1c-1b.tiff");
    const std::string tiled = "tool_tiffcrop_tiled_bilevel_in.tiff";
    const std::string out = "tool_tiffcrop_tiled_bilevel_out.tiff";

    ToolResult tile = runTool(
        "tiffcp", {"-c", "none", "-t", "-w", "16", "-l", "16", source, tiled});
    ASSERT_EQ(tile.exitCode, 0) << "tiffcp failed; stderr:\n" << tile.errors;

    /* The shell script exported MALLOC_PERTURB_=170 so that glibc fills
     * new heap blocks with a nonzero byte, as AddressSanitizer does; it
     * is inherited by the child and ignored by other C libraries, where
     * the sanitizer builds cover the same ground. */
    setEnvVar("MALLOC_PERTURB_", "170");
    ToolResult crop = runTool("tiffcrop", {"-c", "none", "-s", tiled, out});
    unsetEnvVar("MALLOC_PERTURB_");
    ASSERT_EQ(crop.exitCode, 0) << "tiffcrop failed; stderr:\n" << crop.errors;

    EXPECT_TRUE(structurallySound(out));

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << source << ": " << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    EXPECT_TRUE(imagesIdentical(*sourceImage, *outImage));

    (void)std::remove(tiled.c_str());
    (void)std::remove(out.c_str());
}

/* --------------------------- conversions ------------------------------ */

/* Port of tiffcrop-32bpp-None-jpeg.sh: re-encode as YCbCr JPEG.  Despite
 * its name, images/32bpp-None-jpeg.tiff is a 3-sample PackBits RGB image
 * whose 16-row strips satisfy the JPEG codec (see the findings list). */
TEST(TiffcropConvert, JpegFromRgb)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");

    const std::string source = imagePath("32bpp-None-jpeg.tiff");
    const std::string out = "tool_tiffcrop_jpeg_32bpp.tiff";

    runTiffcropOk({"-c", "jpeg", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(readTag16(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);

    std::string error;
    std::optional<DecodedImage> sourceImage = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(sourceImage.has_value()) << source << ": " << error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    /* Decode + re-encode through libjpeg is lossy, and 2x2 chroma
     * subsampling smears sharp primary-colour edges; the tiffcp suite
     * pins 200 for the same reason on a similar synthetic image. */
    EXPECT_TRUE(imagesClose(*sourceImage, *outImage, 200));

    (void)std::remove(out.c_str());
}

/* When the codec refuses the strip geometry (JPEG requires RowsPerStrip
 * to be a multiple of 16, and this source has 12-row strips of 4
 * samples), tiffcrop must report the failed write and exit non-zero
 * rather than leave a truncated output behind with a success status
 * (#998). */
TEST(TiffcropConvert, FailedJpegEncodeFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");

    const std::string source = imagePath("32bpp-None.tiff");
    const std::string out = "tool_tiffcrop_jpeg_failed.tiff";

    ToolResult result = runTool("tiffcrop", {"-c", "jpeg", source, out});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_NE(result.errors.find("can't write strip"), std::string::npos)
        << result.errors;
    EXPECT_NE(result.errors.find("Unable to write contiguous strip data"),
              std::string::npos)
        << result.errors;

    (void)std::remove(out.c_str());
}

/* ---------------- sub-byte sample packing (#1106) --------------------- */

/* Geometry of a synthetic packed test image. */
struct PackedSpec
{
    uint32_t width;
    uint32_t length;
    uint16_t bps;
    uint16_t spp;
    uint16_t planar; /* PLANARCONFIG_CONTIG or PLANARCONFIG_SEPARATE */
    bool tiled;
};

/* Every sample keeps its top bit set, so every packed byte is >= 0x80
 * and an int-promoted shift of a sample byte would reach the sign bit. */
uint32_t patternSample(uint32_t x, uint32_t y, uint16_t s, uint16_t bps)
{
    if (bps < 3)
    {
        /* An aperiodic hash, so columns a byte apart differ somewhere. */
        return (x * 2654435761u + y * 2246822519u + s) >> (32 - bps);
    }
    return ((1u << bps) - 1) - ((x * 7 + y * 3 + s) % 5);
}

/* Image data as one value per sample, in pixel order. */
struct SampleImage
{
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t spp = 0;
    std::vector<uint32_t> samples; /* [(y * width + x) * spp + s] */
};

/* Pack @p count samples of @p bps bits each, MSB first, fetched from
 * @p sample(i); the row is padded to a whole byte. */
std::vector<uint8_t> packRow(uint32_t count, uint16_t bps,
                             const std::function<uint32_t(uint32_t)> &sample)
{
    std::vector<uint8_t> bytes((static_cast<size_t>(count) * bps + 7) / 8, 0);
    size_t bitpos = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t value = sample(i);
        for (int b = bps - 1; b >= 0; b--, bitpos++)
        {
            if ((value >> b) & 1u)
            {
                bytes[bitpos / 8] |=
                    static_cast<uint8_t>(0x80u >> (bitpos % 8));
            }
        }
    }
    return bytes;
}

/* The sample at @p index in a packed buffer, MSB first. */
uint32_t unpackSample(const uint8_t *buf, size_t index, uint16_t bps)
{
    uint32_t value = 0;
    size_t bitpos = index * bps;
    for (uint16_t b = 0; b < bps; b++, bitpos++)
    {
        value = (value << 1) | ((buf[bitpos / 8] >> (7 - (bitpos % 8))) & 1u);
    }
    return value;
}

/* Write uncompressed RGB data with the pattern samples; rows are packed
 * MSB first and padded to a byte, tiles are 16x16. */
bool writePackedImage(const std::string &path, const PackedSpec &spec)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, spec.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, spec.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, spec.bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spec.spp);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                 spec.spp >= 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, spec.planar);
    TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);

    const bool contig = spec.planar == PLANARCONFIG_CONTIG;
    const uint16_t planes = contig ? 1 : spec.spp;
    bool ok = true;
    if (spec.tiled)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
        const uint32_t rowSamples = 16u * (contig ? spec.spp : 1);
        for (uint16_t s = 0; ok && s < planes; s++)
        {
            for (uint32_t ty = 0; ok && ty < spec.length; ty += 16)
            {
                for (uint32_t tx = 0; ok && tx < spec.width; tx += 16)
                {
                    std::vector<uint8_t> tile;
                    for (uint32_t ry = 0; ry < 16; ry++)
                    {
                        const uint32_t y = ty + ry;
                        std::vector<uint8_t> row = packRow(
                            rowSamples, spec.bps,
                            [&](uint32_t i) -> uint32_t
                            {
                                const uint32_t x =
                                    tx + (contig ? i / spec.spp : i);
                                const uint16_t ps =
                                    contig ? static_cast<uint16_t>(i % spec.spp)
                                           : s;
                                if (x >= spec.width || y >= spec.length)
                                {
                                    return 0; /* tile padding */
                                }
                                return patternSample(x, y, ps, spec.bps);
                            });
                        tile.insert(tile.end(), row.begin(), row.end());
                    }
                    if (TIFFWriteEncodedTile(
                            tif, TIFFComputeTile(tif, tx, ty, 0, s),
                            tile.data(),
                            static_cast<tmsize_t>(tile.size())) < 0)
                    {
                        ok = false;
                    }
                }
            }
        }
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 4);
        const uint32_t rowSamples = spec.width * (contig ? spec.spp : 1);
        for (uint16_t s = 0; ok && s < planes; s++)
        {
            for (uint32_t y = 0; ok && y < spec.length; y++)
            {
                std::vector<uint8_t> row = packRow(
                    rowSamples, spec.bps,
                    [&](uint32_t i) -> uint32_t
                    {
                        const uint32_t x = contig ? i / spec.spp : i;
                        const uint16_t ps =
                            contig ? static_cast<uint16_t>(i % spec.spp) : s;
                        return patternSample(x, y, ps, spec.bps);
                    });
                if (TIFFWriteScanline(tif, row.data(), y, s) < 0)
                {
                    ok = false;
                }
            }
        }
    }
    TIFFClose(tif);
    return ok;
}

/* Read a stripped image's samples back; tiled images and read errors
 * give nullopt. */
std::optional<SampleImage> readPackedImage(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    if (TIFFIsTiled(tif))
    {
        TIFFClose(tif);
        return std::nullopt;
    }
    SampleImage img;
    uint16_t bps = 0;
    uint16_t planar = 0;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &img.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &img.length);
    TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &img.spp);
    TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &planar);
    bool ok = img.width != 0 && img.length != 0 && img.spp != 0;
    if (ok)
    {
        img.samples.assign(
            static_cast<size_t>(img.width) * img.length * img.spp, 0);
        const bool separate = planar == PLANARCONFIG_SEPARATE;
        const uint16_t planes = separate ? img.spp : 1;
        std::vector<uint8_t> buf(static_cast<size_t>(TIFFScanlineSize(tif)), 0);
        for (uint16_t s = 0; ok && s < planes; s++)
        {
            for (uint32_t y = 0; ok && y < img.length; y++)
            {
                if (TIFFReadScanline(tif, buf.data(), y, s) < 0)
                {
                    ok = false;
                    break;
                }
                for (uint32_t x = 0; x < img.width; x++)
                {
                    if (separate)
                    {
                        img.samples[(static_cast<size_t>(y) * img.width + x) *
                                        img.spp +
                                    s] = unpackSample(buf.data(), x, bps);
                    }
                    else
                    {
                        for (uint16_t c = 0; c < img.spp; c++)
                        {
                            img.samples[(static_cast<size_t>(y) * img.width +
                                         x) *
                                            img.spp +
                                        c] =
                                unpackSample(
                                    buf.data(),
                                    static_cast<size_t>(x) * img.spp + c, bps);
                        }
                    }
                }
            }
        }
    }
    TIFFClose(tif);
    if (!ok)
    {
        return std::nullopt;
    }
    return img;
}

SampleImage patternImage(const PackedSpec &spec)
{
    SampleImage img;
    img.width = spec.width;
    img.length = spec.length;
    img.spp = spec.spp;
    img.samples.resize(static_cast<size_t>(spec.width) * spec.length *
                       spec.spp);
    for (uint32_t y = 0; y < spec.length; y++)
    {
        for (uint32_t x = 0; x < spec.width; x++)
        {
            for (uint16_t s = 0; s < spec.spp; s++)
            {
                img.samples[(static_cast<size_t>(y) * spec.width + x) *
                                spec.spp +
                            s] = patternSample(x, y, s, spec.bps);
            }
        }
    }
    return img;
}

/* Rotate 90 degrees clockwise at the sample level. */
SampleImage rotate90Samples(const SampleImage &src)
{
    SampleImage dst;
    dst.width = src.length;
    dst.length = src.width;
    dst.spp = src.spp;
    dst.samples.resize(src.samples.size());
    for (uint32_t y = 0; y < dst.length; y++)
    {
        for (uint32_t x = 0; x < dst.width; x++)
        {
            for (uint16_t s = 0; s < dst.spp; s++)
            {
                dst.samples[(static_cast<size_t>(y) * dst.width + x) * dst.spp +
                            s] =
                    src.samples[(static_cast<size_t>(src.length - 1 - x) *
                                     src.width +
                                 y) *
                                    src.spp +
                                s];
            }
        }
    }
    return dst;
}

/* Mirror left-right at the sample level. */
SampleImage flipHorizontalSamples(const SampleImage &src)
{
    SampleImage dst = src;
    for (uint32_t y = 0; y < src.length; y++)
    {
        for (uint32_t x = 0; x < src.width; x++)
        {
            for (uint16_t s = 0; s < src.spp; s++)
            {
                dst.samples[(static_cast<size_t>(y) * src.width + x) * src.spp +
                            s] =
                    src.samples[(static_cast<size_t>(y) * src.width +
                                 (src.width - 1 - x)) *
                                    src.spp +
                                s];
            }
        }
    }
    return dst;
}

SampleImage cropSamples(const SampleImage &src, uint32_t x0, uint32_t y0,
                        uint32_t w, uint32_t h)
{
    SampleImage dst;
    dst.width = w;
    dst.length = h;
    dst.spp = src.spp;
    dst.samples.resize(static_cast<size_t>(w) * h * src.spp);
    for (uint32_t y = 0; y < h; y++)
    {
        for (uint32_t x = 0; x < w; x++)
        {
            for (uint16_t s = 0; s < src.spp; s++)
            {
                dst.samples[(static_cast<size_t>(y) * w + x) * dst.spp + s] =
                    src.samples[(static_cast<size_t>(y0 + y) * src.width +
                                 (x0 + x)) *
                                    src.spp +
                                s];
            }
        }
    }
    return dst;
}

struct ShiftCase
{
    const char *name;
    uint16_t bps;
    uint16_t inPlanar;
    bool inTiled;
    const char *args[4]; /* unused trailing entries are null */
};

/* With spp 3, bps 4 reaches the 24-bit routines (shift_width 2) and
 * bps 12 the 32-bit ones (shift_width 3); see rotateImage().  bps 29 also
 * reaches the 32-bit ones (shift_width 5), with samples that start late
 * enough in a byte to span five bytes. */
constexpr ShiftCase kShiftCases[] = {
    {"r90_4", 4, PLANARCONFIG_CONTIG, false, {"-R", "90"}},
    {"r90_12", 12, PLANARCONFIG_CONTIG, false, {"-R", "90"}},
    {"r90_29", 29, PLANARCONFIG_CONTIG, false, {"-R", "90"}},
    {"fliph_4", 4, PLANARCONFIG_CONTIG, false, {"-F", "horiz"}},
    {"fliph_12", 12, PLANARCONFIG_CONTIG, false, {"-F", "horiz"}},
    {"fliph_29", 29, PLANARCONFIG_CONTIG, false, {"-F", "horiz"}},
    {"region_4", 4, PLANARCONFIG_CONTIG, false, {"-U", "px", "-z", "2,2,9,5"}},
    {"region_12",
     12,
     PLANARCONFIG_CONTIG,
     false,
     {"-U", "px", "-z", "2,2,9,5"}},
    {"region_29",
     29,
     PLANARCONFIG_CONTIG,
     false,
     {"-U", "px", "-z", "2,2,9,5"}},
    {"sepout_4", 4, PLANARCONFIG_CONTIG, false, {"-p", "separate"}},
    {"sepout_12", 12, PLANARCONFIG_CONTIG, false, {"-p", "separate"}},
    {"sepout_29", 29, PLANARCONFIG_CONTIG, false, {"-p", "separate"}},
    {"septiles_4", 4, PLANARCONFIG_SEPARATE, true, {"-s", "-p", "contig"}},
    {"septiles_12", 12, PLANARCONFIG_SEPARATE, true, {"-s", "-p", "contig"}},
    {"septiles_29", 29, PLANARCONFIG_SEPARATE, true, {"-s", "-p", "contig"}},
    {"sepstrips_29", 29, PLANARCONFIG_SEPARATE, false, {"-p", "contig"}},
};

SampleImage expectedFor(const ShiftCase &c, const SampleImage &src)
{
    const std::string name(c.name);
    if (name.rfind("r90", 0) == 0)
    {
        return rotate90Samples(src);
    }
    if (name.rfind("fliph", 0) == 0)
    {
        return flipHorizontalSamples(src);
    }
    if (name.rfind("region", 0) == 0)
    {
        /* -z corners are 1-based and inclusive. */
        return cropSamples(src, 1, 1, 8, 4);
    }
    return src;
}

class TiffcropSampleShift : public testing::TestWithParam<ShiftCase>
{
};

TEST_P(TiffcropSampleShift, PreservesHighSampleBits)
{
    const ShiftCase &c = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string in =
        scratch.add(std::string("tool_tiffcrop_shift_in_") + c.name + ".tif");
    const std::string out =
        scratch.add(std::string("tool_tiffcrop_shift_out_") + c.name + ".tif");
    const PackedSpec spec{20, 12, c.bps, 3, c.inPlanar, c.inTiled};
    ASSERT_TRUE(writePackedImage(in, spec));

    std::vector<std::string> argv;
    for (const char *arg : c.args)
    {
        if (arg != nullptr)
        {
            argv.push_back(arg);
        }
    }
    argv.push_back(in);
    argv.push_back(out);
    runTiffcropOk(argv);

    std::optional<SampleImage> got = readPackedImage(out);
    ASSERT_TRUE(got.has_value()) << out;
    const SampleImage want = expectedFor(c, patternImage(spec));
    EXPECT_EQ(got->width, want.width);
    EXPECT_EQ(got->length, want.length);
    EXPECT_EQ(got->samples, want.samples);
}

INSTANTIATE_TEST_SUITE_P(Cases, TiffcropSampleShift,
                         testing::ValuesIn(kShiftCases),
                         [](const testing::TestParamInfo<ShiftCase> &info)
                         { return std::string(info.param.name); });

/* ------------------- JPEG YCbCr input, other output ------------------- */

/* True when directory 0 carries any YCbCr-only tag; the plain (not
 * defaulted) reads see only what the file stores. */
bool hasYcbcrTags(const std::string &path)
{
    bool found = false;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif != nullptr)
    {
        uint16_t h = 0;
        uint16_t v = 0;
        uint16_t p = 0;
        float *f = nullptr;
        found = TIFFGetField(tif, TIFFTAG_YCBCRSUBSAMPLING, &h, &v) != 0 ||
                TIFFGetField(tif, TIFFTAG_YCBCRPOSITIONING, &p) != 0 ||
                TIFFGetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, &f) != 0 ||
                TIFFGetField(tif, TIFFTAG_REFERENCEBLACKWHITE, &f) != 0;
        TIFFClose(tif);
    }
    return found;
}

/* #1144: loadImage() selects JPEGCOLORMODE_RGB for JPEG input, so the
 * buffer holds full-size RGB samples.  Writing them with a non-JPEG
 * compression used to copy PHOTOMETRIC_YCBCR and the 2:2 subsampling to
 * the output, and libtiff then sized the output tiles for subsampled data:
 * the RGB rows overran the tile buffer (a heap-buffer-overflow write).  The
 * output must be labelled RGB and hold the pixels the input decodes to. */
void checkJpegYcbcrRecompressed(const std::vector<std::string> &args,
                                const char *outTag)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");

    const std::string source = imagePath("quad-tile.jpg.tiff");
    const std::string out = std::string("tool_tiffcrop_jpeg_ycbcr_") + outTag;

    std::vector<std::string> argv = args;
    argv.push_back(source);
    argv.push_back(out);
    runTiffcropOk(argv);

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_FALSE(hasYcbcrTags(out));

    std::string error;
    std::optional<DecodedImage> expected = decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << source << ": " << error;
    std::optional<DecodedImage> actual = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(actual.has_value()) << out << ": " << error;
    EXPECT_TRUE(imagesIdentical(*expected, *actual));

    (void)std::remove(out.c_str());
}

TEST(TiffcropJpegYcbcr, RecompressedTilesAreRgb)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    checkJpegYcbcrRecompressed({"-c", "lzw"}, "tiles.tiff");
}

/* The -S section path writes through writeSingleSection(). */
TEST(TiffcropJpegYcbcr, RecompressedSectionsAreRgb)
{
    checkJpegYcbcrRecompressed(
        {"-c", "none", "-H", "72", "-V", "72", "-S", "1:1"}, "section.tiff");
}

/* writeBufferToContigStrips() sizes its buffer from the same tags. */
TEST(TiffcropJpegYcbcr, RecompressedStripsAreRgb)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    checkJpegYcbcrRecompressed({"-c", "zip", "-s"}, "strips.tiff");
}

/* -c jpeg:rgb already relabelled the output RGB; it must also drop the
 * YCbCr tags. */
TEST(TiffcropJpegYcbcr, JpegRgbOutputHasNoYcbcrTags)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");

    tifftest::ScratchFiles scratch;
    const std::string source = imagePath("quad-tile.jpg.tiff");
    const std::string out =
        scratch.add("tool_tiffcrop_jpeg_ycbcr_jpegrgb.tiff");

    runTiffcropOk({"-c", "jpeg:rgb", source, out});

    EXPECT_TRUE(structurallySound(out));
    EXPECT_EQ(readTag16(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
    EXPECT_FALSE(hasYcbcrTags(out));
}

/* OJPEG input does not go through JPEGCOLORMODE_RGB: loadImage() sees
 * the subsampling tag and refuses the copy outright.  Pin that clean
 * refusal: were OJPEG input ever loaded here, it would need the same
 * RGB relabelling as JPEG input, or mis-sized output buffers. */
TEST(TiffcropJpegYcbcr, OjpegSubsampledInputIsRefusedCleanly)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");

    tifftest::ScratchFiles scratch;
    for (const ToolImage &image : tifftest::kOjpegImages)
    {
        const std::string out = scratch.add(
            std::string("tool_tiffcrop_jpeg_ycbcr_ojpeg_") + image.name);
        ToolResult result =
            runTool("tiffcrop", {"-c", "none", imagePath(image.name), out});
        EXPECT_NE(result.exitCode, 0) << image.name;
        EXPECT_NE(result.errors.find("Can't copy/convert subsampled image"),
                  std::string::npos)
            << image.name << ": " << result.errors;
        EXPECT_FALSE(std::ifstream(out).good()) << image.name;
    }
}

/* -------------------- composite -z regions (#1170) -------------------- */

DecodedImage subImage(const DecodedImage &src, uint32_t x0, uint32_t y0,
                      uint32_t w, uint32_t h)
{
    DecodedImage dst;
    dst.width = w;
    dst.height = h;
    dst.pixels.resize(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; y++)
    {
        for (uint32_t x = 0; x < w; x++)
        {
            dst.pixels[static_cast<size_t>(y) * w + x] =
                src.pixels[static_cast<size_t>(y0 + y) * src.width + (x0 + x)];
        }
    }
    return dst;
}

DecodedImage stackRows(const DecodedImage &top, const DecodedImage &bottom)
{
    DecodedImage dst;
    dst.width = top.width;
    dst.height = top.height + bottom.height;
    dst.pixels = top.pixels;
    dst.pixels.insert(dst.pixels.end(), bottom.pixels.begin(),
                      bottom.pixels.end());
    return dst;
}

DecodedImage joinColumns(const DecodedImage &left, const DecodedImage &right)
{
    DecodedImage dst;
    dst.width = left.width + right.width;
    dst.height = left.height;
    dst.pixels.resize(static_cast<size_t>(dst.width) * dst.height);
    for (uint32_t y = 0; y < dst.height; y++)
    {
        for (uint32_t x = 0; x < left.width; x++)
        {
            dst.pixels[static_cast<size_t>(y) * dst.width + x] =
                left.pixels[static_cast<size_t>(y) * left.width + x];
        }
        for (uint32_t x = 0; x < right.width; x++)
        {
            dst.pixels[static_cast<size_t>(y) * dst.width + left.width + x] =
                right.pixels[static_cast<size_t>(y) * right.width + x];
        }
    }
    return dst;
}

/* Run "tiffcrop <args...> <rgb-3c-8b.tiff> <out>" and compare the
 * composite against the expected rendering. */
void runRegionCase(const std::vector<std::string> &args, const char *outTag,
                   const DecodedImage &expected)
{
    tifftest::ScratchFiles scratch;
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out =
        scratch.add(std::string("tool_tiffcrop_regions_") + outTag + ".tiff");

    std::vector<std::string> argv = args;
    argv.push_back(source);
    argv.push_back(out);
    runTiffcropOk(argv);

    std::string error;
    std::optional<DecodedImage> outImage = decodeRGBA(out, 0, &error);
    ASSERT_TRUE(outImage.has_value()) << out << ": " << error;
    EXPECT_EQ(outImage->width, expected.width);
    EXPECT_EQ(outImage->height, expected.height);
    EXPECT_TRUE(imagesIdentical(expected, *outImage));
}

/* -z corners are 1-based and inclusive. */
TEST(TiffcropRegions, TopEdgeStacksEqualWidthRegions)
{
    std::string error;
    std::optional<DecodedImage> src =
        decodeRGBA(imagePath("rgb-3c-8b.tiff"), 0, &error);
    ASSERT_TRUE(src.has_value()) << error;
    runRegionCase(
        {"-U", "px", "-z", "3,2,10,4:3,5,10,6"}, "top",
        stackRows(subImage(*src, 2, 1, 8, 3), subImage(*src, 2, 4, 8, 2)));
}

TEST(TiffcropRegions, LeftEdgeSplicesEqualLengthRegions)
{
    std::string error;
    std::optional<DecodedImage> src =
        decodeRGBA(imagePath("rgb-3c-8b.tiff"), 0, &error);
    ASSERT_TRUE(src.has_value()) << error;
    runRegionCase(
        {"-U", "px", "-E", "left", "-z", "3,2,6,4:8,2,12,4"}, "left",
        joinColumns(subImage(*src, 2, 1, 4, 3), subImage(*src, 7, 1, 5, 3)));
}

SampleImage joinSamples(const SampleImage &left, const SampleImage &right)
{
    SampleImage dst;
    dst.width = left.width + right.width;
    dst.length = left.length;
    dst.spp = left.spp;
    dst.samples.resize(static_cast<size_t>(dst.width) * dst.length * dst.spp);
    for (uint32_t y = 0; y < dst.length; y++)
    {
        for (uint32_t x = 0; x < dst.width; x++)
        {
            for (uint16_t s = 0; s < dst.spp; s++)
            {
                const SampleImage &src = x < left.width ? left : right;
                const uint32_t sx = x < left.width ? x : x - left.width;
                dst.samples[(static_cast<size_t>(y) * dst.width + x) * dst.spp +
                            s] =
                    src.samples[(static_cast<size_t>(y) * src.width + sx) *
                                    src.spp +
                                s];
            }
        }
    }
    return dst;
}

/* Two regions, rows 1-4, joined with -E left; columns are 0-based. */
struct LeftCompositeCase
{
    const char *name;
    uint16_t bps;
    uint32_t x0, w0; /* first region */
    uint32_t x1, w1; /* second region */
};

/* -E left composites of single-sample images leave pending bits in the
 * output byte at each splice unless the first region fills whole bytes;
 * the next region's extraction must keep exactly those (#1180).  The
 * first region's width puts the splice mid-byte, so each case runs the
 * named shifted extractor with a nonzero shift:
 *   bps 1: 8-bit, shift 3;   bps 4: 16-bit, shift 4;
 *   bps 12: 24-bit, shift 4; bps 20: 32-bit, shift 4;
 *   bps 29 and 31: 32-bit, shift 5 and 7, where the second region's
 *   samples start late enough in a byte to span five bytes. */
constexpr LeftCompositeCase kLeftCompositeCases[] = {
    {"1b", 1, 0, 3, 8, 4},   {"4b", 4, 1, 1, 4, 2},   {"12b", 12, 1, 1, 4, 3},
    {"20b", 20, 1, 1, 4, 3}, {"29b", 29, 0, 1, 1, 2}, {"31b", 31, 0, 1, 1, 3},
};

class TiffcropLeftComposite : public testing::TestWithParam<LeftCompositeCase>
{
};

TEST_P(TiffcropLeftComposite, SplicesSamplesExactly)
{
    const LeftCompositeCase &c = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string in =
        scratch.add(std::string("tool_tiffcrop_left_in_") + c.name + ".tif");
    const std::string out =
        scratch.add(std::string("tool_tiffcrop_left_out_") + c.name + ".tif");
    const PackedSpec spec{20, 12, c.bps, 1, PLANARCONFIG_CONTIG, false};
    ASSERT_TRUE(writePackedImage(in, spec));

    /* -z corners are 1-based and inclusive. */
    const std::string zones = std::to_string(c.x0 + 1) + ",1," +
                              std::to_string(c.x0 + c.w0) +
                              ",4:" + std::to_string(c.x1 + 1) + ",1," +
                              std::to_string(c.x1 + c.w1) + ",4";
    runTiffcropOk({"-U", "px", "-E", "left", "-z", zones, in, out});

    std::optional<SampleImage> got = readPackedImage(out);
    ASSERT_TRUE(got.has_value()) << out;
    const SampleImage src = patternImage(spec);
    const SampleImage want = joinSamples(cropSamples(src, c.x0, 0, c.w0, 4),
                                         cropSamples(src, c.x1, 0, c.w1, 4));
    EXPECT_EQ(got->width, want.width);
    EXPECT_EQ(got->length, want.length);
    EXPECT_EQ(got->samples, want.samples);
}

INSTANTIATE_TEST_SUITE_P(
    Cases, TiffcropLeftComposite, testing::ValuesIn(kLeftCompositeCases),
    [](const testing::TestParamInfo<LeftCompositeCase> &info)
    { return std::string(info.param.name); });

/* Write @p img as a single-plane packed image with explicit samples. */
bool writeSamplesImage(const std::string &path, uint16_t bps,
                       const SampleImage &img)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, img.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, img.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, img.spp);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                 img.spp >= 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
    bool ok = true;
    for (uint32_t y = 0; ok && y < img.length; y++)
    {
        std::vector<uint8_t> row = packRow(
            img.width * img.spp, bps,
            [&](uint32_t i) -> uint32_t
            {
                return img
                    .samples[(static_cast<size_t>(y) * img.width) * img.spp +
                             i];
            });
        if (TIFFWriteScanline(tif, row.data(), y, 0) < 0)
        {
            ok = false;
        }
    }
    TIFFClose(tif);
    return ok;
}

/* Three 3-bit samples leave nine pending bits, so the first region's
 * trailing flush spans two bytes; each write must advance the buffer.
 * With {1, 2, 7} and {0} a stuck flush repeats the first byte and the
 * composite comes out {1, 2, 6, 0}. */
TEST(TiffcropRegions, SubByteLeftCompositeThreeBit)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcrop_subbyte_in_3b.tif");
    const std::string out = scratch.add("tool_tiffcrop_subbyte_out_3b.tif");

    SampleImage src;
    src.width = 6;
    src.length = 1;
    src.spp = 1;
    src.samples = {1, 2, 7, 0, 5, 3};
    ASSERT_TRUE(writeSamplesImage(in, 3, src));

    runTiffcropOk({"-U", "px", "-E", "left", "-z", "1,1,3,1:4,1,4,1", in, out});

    std::optional<SampleImage> got = readPackedImage(out);
    ASSERT_TRUE(got.has_value()) << out;
    const std::vector<uint32_t> want = {1, 2, 7, 0};
    EXPECT_EQ(got->width, 4u);
    EXPECT_EQ(got->samples, want);
}

/* The unshifted 16-bit extractor has the same two-byte trailing flush:
 * three 3-bit samples per plane leave nine pending bits when a plane is
 * split out for separate output. */
TEST(TiffcropSampleFlush, ThreeBitSeparateOutputAdvances)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcrop_flush_in_3b.tif");
    const std::string out = scratch.add("tool_tiffcrop_flush_out_3b.tif");

    SampleImage src;
    src.width = 3;
    src.length = 2;
    src.spp = 1;
    /* Rows {1,2,7} and {7,0,1}: the ninth bit of each packed row differs
     * from the first byte's top bit. */
    src.samples = {1, 2, 7, 7, 0, 1};
    ASSERT_TRUE(writeSamplesImage(in, 3, src));

    runTiffcropOk({"-s", "-p", "separate", in, out});

    std::optional<SampleImage> got = readPackedImage(out);
    ASSERT_TRUE(got.has_value()) << out;
    EXPECT_EQ(got->width, src.width);
    EXPECT_EQ(got->length, src.length);
    EXPECT_EQ(got->samples, src.samples);
}

TEST(TiffcropRegions, UnequalWidthsAreStillRejected)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcrop_regions_unequal.tiff");
    ToolResult result =
        runTool("tiffcrop", {"-U", "px", "-z", "3,2,10,4:3,5,12,6",
                             imagePath("rgb-3c-8b.tiff"), out});
    EXPECT_NE(result.exitCode, 0);
    EXPECT_NE(result.errors.find("Only equal width regions can be combined"),
              std::string::npos)
        << result.errors;
    EXPECT_FALSE(std::ifstream(out).good());
}

TEST(TiffcropRegions, UnequalLengthsAreStillRejected)
{
    for (const char *edge : {"left", "right"})
    {
        tifftest::ScratchFiles scratch;
        const std::string out = scratch.add(
            std::string("tool_tiffcrop_regions_unequal_") + edge + ".tiff");
        ToolResult result = runTool(
            "tiffcrop", {"-U", "px", "-E", edge, "-z", "3,2,6,4:8,2,12,6",
                         imagePath("rgb-3c-8b.tiff"), out});
        EXPECT_NE(result.exitCode, 0) << edge;
        EXPECT_NE(
            result.errors.find("Only equal length regions can be combined"),
            std::string::npos)
            << edge << ": " << result.errors;
        EXPECT_FALSE(std::ifstream(out).good()) << edge;
    }
}

/* ------------------------- write failures ----------------------------- */

/* #998: a failure while writing the image data (here a 1024x1024 output
 * tile needs a 3 MiB buffer, which the 1 MiB -k limit refuses) must give
 * a non-zero exit status, not an output file with no tile offsets. */
TEST(TiffcropWriteFailure, CroppedImageTileBufferRefused)
{
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiffcrop_write_failure_cropped.tiff";

    ToolResult result = runTool(
        "tiffcrop", {"-k", "1", "-t", "-w", "1024", "-l", "1024", source, out});
    EXPECT_NE(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.errors.find("Unable to write contiguous tile data"),
              std::string::npos)
        << result.errors;

    (void)std::remove(out.c_str());
}

/* #998: the same failure through the section path (-S), which used to
 * ignore the write functions' return values silently. */
TEST(TiffcropWriteFailure, SectionTileBufferRefused)
{
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiffcrop_write_failure_section.tiff";

    ToolResult result =
        runTool("tiffcrop", {"-k", "1", "-t", "-w", "1024", "-l", "1024", "-H",
                             "72", "-V", "72", "-S", "1:1", source, out});
    EXPECT_NE(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.errors.find("Unable to write image section"),
              std::string::npos)
        << result.errors;

    (void)std::remove(out.c_str());
}

/* Control for the two tests above: without the -k limit the same tiled
 * output is written and is readable. */
TEST(TiffcropWriteFailure, LargeTileWithoutLimitSucceeds)
{
    const std::string source = imagePath("rgb-3c-8b.tiff");
    const std::string out = "tool_tiffcrop_write_failure_control.tiff";

    runTiffcropOk({"-t", "-w", "1024", "-l", "1024", source, out});
    EXPECT_TRUE(structurallySound(out));

    (void)std::remove(out.c_str());
}

/* ------------------------- directory count ---------------------------- */

/* Write a 1x1 8-bit greyscale classic TIFF whose only IFD lacks the
 * 4-byte link to the next IFD.  TIFFOpen() reads the directory, but
 * TIFFNumberOfDirectories() cannot follow the link and returns 0. */
void writeTiffWithoutDirectoryLink(const std::string &path)
{
    std::vector<unsigned char> b = {'I', 'I', 42, 0, 10, 0, 0, 0, 0x80, 0};
    auto put16 = [&b](uint32_t v)
    {
        b.push_back(static_cast<unsigned char>(v & 0xff));
        b.push_back(static_cast<unsigned char>((v >> 8) & 0xff));
    };
    auto put32 = [&put16](uint32_t v)
    {
        put16(v & 0xffff);
        put16(v >> 16);
    };
    struct Entry
    {
        uint16_t tag;
        uint16_t type;
        uint32_t value;
    };
    const Entry entries[] = {
        {TIFFTAG_IMAGEWIDTH, TIFF_SHORT, 1},
        {TIFFTAG_IMAGELENGTH, TIFF_SHORT, 1},
        {TIFFTAG_BITSPERSAMPLE, TIFF_SHORT, 8},
        {TIFFTAG_COMPRESSION, TIFF_SHORT, COMPRESSION_NONE},
        {TIFFTAG_PHOTOMETRIC, TIFF_SHORT, PHOTOMETRIC_MINISBLACK},
        {TIFFTAG_STRIPOFFSETS, TIFF_LONG, 8},
        {TIFFTAG_SAMPLESPERPIXEL, TIFF_SHORT, 1},
        {TIFFTAG_ROWSPERSTRIP, TIFF_SHORT, 1},
        {TIFFTAG_STRIPBYTECOUNTS, TIFF_LONG, 1},
    };
    put16(sizeof(entries) / sizeof(entries[0]));
    for (const Entry &e : entries)
    {
        put16(e.tag);
        put16(e.type);
        put32(1);
        if (e.type == TIFF_SHORT)
        {
            put16(e.value);
            put16(0);
        }
        else
        {
            put32(e.value);
        }
    }
    /* No next-IFD offset. */
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(b.data()),
               static_cast<std::streamsize>(b.size()));
}

/* #962: with no countable directories, "-N last" computed the directory
 * index as 0 - 1 and reported "Invalid image number 0, File contains
 * only 0 images".  tiffcrop must reject such a file with its own error,
 * with or without an image list. */
TEST(TiffcropDirectoryCount, ZeroDirectoriesRejected)
{
    const std::string source = "tool_tiffcrop_zero_dirs_in.tiff";
    const std::string out = "tool_tiffcrop_zero_dirs_out.tiff";
    writeTiffWithoutDirectoryLink(source);

    for (const std::vector<std::string> &args :
         {std::vector<std::string>{source, out},
          std::vector<std::string>{"-N", "last", source, out}})
    {
        ToolResult result = runTool("tiffcrop", args);
        EXPECT_NE(result.exitCode, 0) << result.errors;
        EXPECT_NE(result.errors.find("File contains no readable directories"),
                  std::string::npos)
            << result.errors;
        EXPECT_EQ(result.errors.find("Invalid image number"), std::string::npos)
            << result.errors;
        (void)std::remove(out.c_str());
    }

    (void)std::remove(source.c_str());
}

} /* namespace */

/* ---------------------- command-line argument tests ---------------------- */
/* The rows of the argument matrix in tool_cli.h that apply to tiffcrop. */

namespace
{
const char *const kCliUsage =
    "usage: tiffcrop [options] source1 ... sourceN  destination";

} // namespace

TEST(TiffcropCli, NoArgumentsShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcrop", {}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(TiffcropCli, HelpPrintsUsageOnStdoutAndSucceeds)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiffcrop", {"-h"}), 0,
                                     tifftest::Stream::Out, kCliUsage));
}

TEST(TiffcropCli, UnknownOptionPointsToHelpAndFails)
{
    /* tiffcrop prints a one-line pointer to -h rather than the usage. */
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcrop_cli_unknown_out.tif");
    const ToolResult result =
        runTool("tiffcrop", {"-Q", imagePath("minisblack-1c-8b.tiff"), out});
    EXPECT_TRUE(
        tifftest::failsWith(result, 1, "For valid options type: tiffcrop -h"));
    EXPECT_TRUE(tifftest::getoptMentions(result.errors, 'Q')) << result.errors;
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcropCli, MissingOptionValuePointsToHelpAndFails)
{
    const ToolResult result = runTool("tiffcrop", {"-k"});
    EXPECT_TRUE(
        tifftest::failsWith(result, 1, "For valid options type: tiffcrop -h"));
    EXPECT_TRUE(tifftest::getoptMentions(result.errors, 'k')) << result.errors;
}

TEST(TiffcropCli, InvalidFillOrderFails)
{
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcrop", {"-f", "bogus", "in.tif", "out.tif"}), 1,
        "Unknown fill order"));
}

TEST(TiffcropCli, InvalidMemoryLimitShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiffcrop", {"-k", "junk", "in.tif", "out.tif"}), 1,
        tifftest::Stream::Err, kCliUsage));
}

TEST(TiffcropCli, OneOperandShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiffcrop", {imagePath("minisblack-1c-8b.tiff")}), 1,
        tifftest::Stream::Err, kCliUsage));
}

TEST(TiffcropCli, MissingInputExitsOne)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiffcrop_cli_missing_out.tif");
    const ToolResult result =
        runTool("tiffcrop", {"tool_tiffcrop_cli_no_such.tif", out});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(
        tifftest::contains(result.errors, "An input file cannot be opened"))
        << result.errors;
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(TiffcropCli, NonTiffInputExitsOne)
{
    tifftest::ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiffcrop_cli_junk.tif");
    const std::string out = scratch.add("tool_tiffcrop_cli_junk_out.tif");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    const ToolResult result = runTool("tiffcrop", {junk, out});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(tifftest::contains(result.errors, "Not a TIFF"))
        << result.errors;
}

TEST(TiffcropCli, UnwritableOutputFails)
{
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcrop", {imagePath("minisblack-1c-8b.tiff"),
                             "tool_tiffcrop_cli_no_such_dir/out.tif"}),
        1, "Unable to open output file"));
}

/* A numeric option argument that is not a number, has trailing
 * characters, or does not fit its type, is rejected rather than taken as
 * a different value. */
TEST(TiffcropCli, InvalidNumbersFail)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-l", "16x"}, {"-w", "abc"},        {"-r", "-2"},  {"-H", "300dpi"},
        {"-V", ""},    {"-J", "x"},          {"-K", "x"},   {"-X", "1in"},
        {"-Y", "x"},   {"-m", "1,2,x,4"},    {"-N", "1,x"}, {"-N", "1-x"},
        {"-S", "2:x"}, {"-S", "4294967296"}, {"-Z", "1:x"}, {"-D", "lev=x"}};
    for (const auto &args : cases)
    {
        EXPECT_TRUE(tifftest::failsWith(
            runTool("tiffcrop", {args[0], args[1], "in.tif", "out.tif"}), 1,
            "Invalid number"))
            << args[0] << " " << args[1];
    }
}

/* A -z region or -P page size that is not a list of numbers is rejected,
 * rather than read up to the first character that is not a number. */
TEST(TiffcropCli, InvalidRegionAndPageSizeFail)
{
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcrop", {"-z", "1,2,3,4x", "in.tif", "out.tif"}), 1,
        "Unable to parse coordinates for region"));
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiffcrop", {"-P", "8.5x11in", "in.tif", "out.tif"}), 1,
        "Invalid paper size"));
}

/* A -z region in inches is converted to pixels again for each page.  A
 * corner that rounds to 0 on a later page was not assigned, and kept the
 * previous page's value, outside the smaller page: the extraction read past
 * the page buffer (#1238).  The second page here is 300 by 10 pixels, with
 * a vertical resolution of 1/4 dpi, so the region's rows round to 0. */
TEST(TiffcropRegions, InchRegionIsRecomputedForEachPage)
{
    tifftest::ScratchFiles scratch;
    const std::string source = scratch.add("tool_tiffcrop_region_pages.tif");
    const std::string out = scratch.add("tool_tiffcrop_region_pages_out.tif");
    {
        TIFF *tif = TIFFOpen(source.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        struct Page
        {
            uint32_t length;
            float yres;
            uint8_t fill;
        };
        for (const Page page : {Page{300, 100.0f, 0x11}, Page{10, 0.25f, 0x22}})
        {
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 300), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, page.length), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
            ASSERT_EQ(
                TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
                1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, page.length), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_XRESOLUTION, 100.0f), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YRESOLUTION, page.yres), 1);
            ASSERT_EQ(TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH),
                      1);
            const std::vector<uint8_t> row(300, page.fill);
            for (uint32_t y = 0; y < page.length; y++)
            {
                ASSERT_EQ(TIFFWriteScanline(
                              tif, const_cast<uint8_t *>(row.data()), y, 0),
                          1);
            }
            ASSERT_EQ(TIFFWriteDirectory(tif), 1);
        }
        TIFFClose(tif);
    }

    runTiffcropOk({"-U", "in", "-z", "1,1,2,2", source, out});
    ASSERT_EQ(directoryCount(out), 2);
    std::string error;
    std::optional<DecodedImage> second = decodeRGBA(out, 1, &error);
    ASSERT_TRUE(second.has_value()) << error;
    EXPECT_GE(second->height, 1u);
    EXPECT_LE(second->height, 10u);
    for (const uint32_t pixel : second->pixels)
    {
        ASSERT_EQ(TIFFGetR(pixel), 0x22u);
    }
}
