/*
 * Black-box tests of the inputs which tiffdither refuses or cannot read, of
 * the later directories of a file, and of the failures which they cause.
 */

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdither.h"

using namespace tiffdithertool;
using tifftest::contains;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::readFile;

namespace
{

/* The run failed with @p message and left no output. */
testing::AssertionResult failed(const ToolResult &result, const Files &files,
                                const std::string &message)
{
    if (fileExists(files.out))
    {
        return testing::AssertionFailure() << files.out << " was left";
    }
    return failsWith(result, 1, message);
}

/* A TIFFErrorHandlerExtR which adds the message to the string @p data. */
int keepError(TIFF *, void *data, const char *, const char *format,
              va_list arguments)
{
    char message[512] = "";
    (void)vsnprintf(message, sizeof(message), format, arguments);
    *static_cast<std::string *>(data) += message;
    return 1;
}

/* The run failed to read strip @p strip, of one row, and left no output.  The
 * message names the strip where the library maps the file and the scanline,
 * of the same number, where it reads it; before the first row has been read
 * that number is -1, unsigned. */
testing::AssertionResult unreadStrip(const ToolResult &result,
                                     const Files &files, int strip)
{
    const bool scanline = contains(result.errors, "at scanline ");
    const std::string number =
        scanline && strip == 0 ? "4294967295" : std::to_string(strip);
    const char *const form = scanline ? "at scanline " : "on strip ";
    return failed(result, files, "Read error " + (form + number + ";"));
}
const char *const kNotBw = ": Not a b&w image.\n";
const char *const kNot8Bit = ": Sorry, only handle 8-bit samples.\n";

TEST(TiffditherInput, ColourImagesAreNotBw)
{
    const Files files;
    EXPECT_TRUE(
        failed(files.convert(rgbImage(2, 1, Bytes(6, 0))), files, kNotBw));
    EXPECT_TRUE(failed(
        files.convert(rgbaImage(2, 1, Bytes(8, 0), EXTRASAMPLE_UNASSALPHA)),
        files, kNotBw));
}

TEST(TiffditherInput, OtherDepthsAreRefused)
{
    for (const uint16_t bits : {uint16_t{1}, uint16_t{4}, uint16_t{16}})
    {
        const Files files;
        const Image image = greyImage(8, 2, Bytes(size_t{bits} * 2, 0),
                                      PHOTOMETRIC_MINISBLACK, bits);
        EXPECT_TRUE(failed(files.convert(image), files, kNot8Bit)) << bits;
    }
}

/* SamplesPerPixel is read without its default of 1, so a file without the
 * tag leaves the variable unset.  On macOS arm64 the image is refused as
 * "Not a b&w image."; what happens depends on what the variable holds.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherInput, DISABLED_MissingSamplesPerPixelMeansOne)
{
    const Files files;
    Image image = gradient();
    image.omit = {TIFFTAG_SAMPLESPERPIXEL};
    EXPECT_TRUE(quiet(files.convert(image, uncompressed())));
    EXPECT_EQ(bitRows(files.out), std::vector<std::string>{kGradientBits});
}

/* A palette image has one sample of 8 bits, so it is converted, its indices
 * as grey values; the output says it is a palette image and has no colour
 * map, which the library cannot open.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherInput, PaletteImageWritesAnOutputWhichCannotBeOpened)
{
    const Files files;
    ASSERT_TRUE(quiet(
        files.convert(paletteImage(2, 1, rampMap(1, 1, 1, 65536), {0, 255}),
                      uncompressed())));
    ASSERT_TRUE(fileExists(files.out));
    std::string errors;
    TIFFOpenOptions *options = TIFFOpenOptionsAlloc();
    ASSERT_NE(options, nullptr);
    TIFFOpenOptionsSetErrorHandlerExtR(options, keepError, &errors);
    TIFF *const tif = TIFFOpenExt(files.out.c_str(), "r", options);
    TIFFOpenOptionsFree(options);
    EXPECT_EQ(tif, nullptr);
    if (tif != nullptr)
    {
        TIFFClose(tif);
    }
    EXPECT_TRUE(contains(errors, "missing required \"Colormap\" field"))
        << errors;
}

/* The library refuses an image of no width or length as it reads the
 * directory, so the tool never dithers one: with a RowsPerStrip tag or
 * without it. */
TEST(TiffditherInput, ImagesOfNoWidthOrLengthAreRefused)
{
    {
        const Files files;
        const Image image = greyImage(0, 2, {});
        EXPECT_TRUE(failed(files.convert(image, uncompressed()), files,
                           "Cannot handle zero scanline size."));
    }
    const struct
    {
        bool rowsPerStrip;
        const char *message;
    } cases[] = {{true, "zero number of strips"}, {false, "zero strip size"}};
    for (const auto &c : cases)
    {
        const Files files;
        Image image = grey(2, {0, 0});
        image.entries = {longEntry(TIFFTAG_IMAGELENGTH, {0})};
        if (!c.rowsPerStrip)
        {
            image.omit = {TIFFTAG_ROWSPERSTRIP};
        }
        EXPECT_TRUE(
            failed(files.convert(image, uncompressed()), files, c.message));
    }
}

/* A separate-planes image of one sample is the same as a contiguous one. */
TEST(TiffditherInput, SeparatePlanesOfOneSample)
{
    const Files files;
    Image image = gradient();
    image.planar = PLANARCONFIG_SEPARATE;
    ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
    EXPECT_EQ(bitRows(files.out), std::vector<std::string>{kGradientBits});
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
}

TEST(TiffditherInput, TiledImageIsRefused)
{
    const Files files;
    EXPECT_TRUE(failed(files.convert(tiled(gradient()), uncompressed()), files,
                       "Can not read scanlines from a tiled image"));
}

/* 4 by 3 grey in strips of one row.  Every row is read, the last one too,
 * although its samples are not used. */
TEST(TiffditherInput, AnUnreadableStripFails)
{
    for (const int bad : {0, 1, 2})
    {
        const Files files;
        const Image image = truncated(grey(4, Bytes(12, 0)), bad);
        EXPECT_TRUE(
            unreadStrip(files.convert(image, uncompressed()), files, bad))
            << bad;
    }
}

/* ------------------------------ directories ---------------------------- */

TEST(TiffditherInput, EveryDirectoryIsConverted)
{
    const Files files;
    files.write({grey(2, {255, 255}), gradient(), grey(1, {0})});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(bitRows(files.out, 0), std::vector<std::string>{"11"});
    EXPECT_EQ(bitRows(files.out, 1), std::vector<std::string>{kGradientBits});
    EXPECT_EQ(bitRows(files.out, 2), std::vector<std::string>{"0"});
    EXPECT_EQ(bitRows(files.out, 3), std::vector<std::string>{});
}

/* SamplesPerPixel and BitsPerSample are checked for the first directory only.
 * Of a later RGB image the first width bytes of each row are dithered as grey:
 * here the red and green of a yellow pixel, for the second, black, pixel too.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherInput, LaterRgbDirectoryIsDitheredFromItsFirstBytes)
{
    const Files files;
    files.write({grey(2, {0, 0}), rgbImage(2, 1, {255, 255, 0, 0, 0, 0})});
    const ToolResult result = files.run(uncompressed());
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(bitRows(files.out, 1), std::vector<std::string>{"11"});
    const Output output(files.out);
    ASSERT_EQ(TIFFSetDirectory(output.tif, 1), 1);
    EXPECT_EQ(tag16(output.tif, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
}

/* The same for a 16-bit image: the two bytes of its first sample, 65535,
 * stand for the two pixels.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherInput, Later16BitDirectoryIsDitheredFromItsFirstBytes)
{
    const Files files;
    files.write(
        {grey(2, {0, 0}), greyImage(2, 1, packSamples({65535, 0}, 2, 16),
                                    PHOTOMETRIC_MINISBLACK, 16)});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(bitRows(files.out, 1), std::vector<std::string>{"11"});
}

/* A later bilevel image has a row shorter than its width, which is
 * refused. */
TEST(TiffditherInput, LaterDirectoryWithShortRowsFails)
{
    const Files files;
    files.write(
        {grey(2, {0, 0}), greyImage(8, 1, {0xFF}, PHOTOMETRIC_MINISBLACK, 1)});
    EXPECT_TRUE(failed(files.run(uncompressed()), files,
                       "Image width exceeds scanline size.\n"));
}

/* A later directory whose row of 2^29 pixels of 65535 64-bit samples, 256 TiB,
 * cannot be allocated.  The rows of the dithering, which are allocated too,
 * are kept to 1 GiB each, for heaps which fill what they allocate. */
TEST(TiffditherInput, LaterDirectoryWithUnallocatableRowsFails)
{
#ifdef TIFFTEST_SANITIZER_ALLOCATOR
    GTEST_SKIP() << "sanitizers abort on an allocation this large";
#else
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "needs a 64-bit tmsize_t";
    }
    Image huge;
    huge.width = 0x20000000U;
    huge.length = 1;
    huge.samples = 65535;
    huge.bits = 64;
    huge.data = Bytes(4);
    const Files files;
    files.write({grey(2, {0, 0}), huge});
    EXPECT_TRUE(failed(files.run(uncompressed()), files, "Out of memory.\n"));
#endif
}

/* A later directory which fails removes the whole output. */
TEST(TiffditherInput, LaterTruncatedDirectoryRemovesTheOutput)
{
    const Files files;
    files.write({gradient(), truncated(grey(2, {1, 2}), 0)});
    EXPECT_TRUE(unreadStrip(files.run(uncompressed()), files, 0));
}

/* A later directory which cannot be read ends the input: the error is
 * written, but the run succeeds with the earlier images only.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffditherInput, UnreadableLaterDirectoryIsDroppedWithSuccess)
{
    const Files files;
    files.write({gradient()});
    std::string bytes = readFile(files.in);
    const auto byteAt = [&bytes](size_t at)
    { return static_cast<size_t>(static_cast<uint8_t>(bytes.at(at))); };
    const size_t directory = byteAt(4) + 256 * byteAt(5);
    const size_t entries = byteAt(directory) + 256 * byteAt(directory + 1);
    /* point the next-directory offset past the end of the file */
    const size_t next = directory + 2 + 12 * entries;
    const auto end = static_cast<uint32_t>(bytes.size() + 100);
    for (size_t i = 0; i < 4; i++)
    {
        bytes.at(next + i) = static_cast<char>(end >> (8 * i));
    }
    ASSERT_TRUE(tifftest::writeTextFile(files.in, bytes));
    const ToolResult result = files.run(uncompressed());
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, "Failed to read directory at offset"))
        << result.errors;
    EXPECT_EQ(bitRows(files.out, 0), std::vector<std::string>{kGradientBits});
    EXPECT_EQ(bitRows(files.out, 1), std::vector<std::string>{});
}

} // namespace
