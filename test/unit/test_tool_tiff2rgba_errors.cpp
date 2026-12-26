/*
 * Black-box tests of the runs of tiff2rgba which fail: inputs which the RGBA
 * reader refuses or cannot read, the memory limit of -M, the failures of each
 * conversion path, and failed writes.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2rgba.h"

using namespace tiff2rgbatool;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::readFile;

namespace
{

/* The run failed with exactly @p errors and left no output. */
testing::AssertionResult failed(const ToolResult &result, const Files &files,
                                const std::string &errors)
{
    if (fileExists(files.out))
    {
        return testing::AssertionFailure() << files.out << " was left";
    }
    return ranExactly(result, 1, "", errors);
}

/* A 32-bit grey image, which the reader refuses. */
Image deep(uint32_t width, uint32_t length)
{
    return greyImage(width, length, Bytes(size_t{width} * length * 4, 0),
                     PHOTOMETRIC_MINISBLACK, 32);
}

const char *const kRefusal = "Sorry, can not handle images with 32-bit samples";

TEST(Tiff2RgbaErrors, ReaderRefusesAnImageInEveryPath)
{
    const Files files;
    files.write({deep(4, 2)});
    EXPECT_TRUE(failed(files.run(uncompressed()), files,
                       "TIFFReadRGBAImageOriented: " + files.in + ": " +
                           kRefusal + ".\n"));
    EXPECT_TRUE(
        failed(files.run(uncompressed({"-b"})), files,
               "TIFFReadRGBAStripExt: " + files.in + ": " + kRefusal + ".\n"));
    tifftest::writeBytes(files.in, tiledFileBytes(deep(16, 16), 16, 16));
    EXPECT_TRUE(
        failed(files.run(uncompressed({"-b"})), files,
               "TIFFReadRGBATileExt: " + files.in + ": " + kRefusal + ".\n"));
}

/* ------------------------------ truncated ---------------------------- */

/* 4 by 3 RGB in strips of one row, the samples 1 to 36. */
Image rows3(int bad)
{
    Bytes rgb(36);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = static_cast<uint8_t>(i + 1);
    }
    return truncated(rgbImage(4, 3, rgb), bad);
}

/* The part of the library's message for an unreadable strip of 12 bytes
 * which does not depend on whether it maps the file. */
const char *const kShortStrip = "got 0 bytes, expected 12.";

/* A first strip which cannot be read fails in every path. */
TEST(Tiff2RgbaErrors, FirstStripTruncated)
{
    const Files files;
    files.write({rows3(0)});
    for (const std::vector<std::string> &more :
         {std::vector<std::string>{}, std::vector<std::string>{"-b"}})
    {
        EXPECT_TRUE(failsWith(files.run(uncompressed(more)), 1, kShortStrip));
        EXPECT_FALSE(fileExists(files.out));
    }
}

/* Without -b a later strip which cannot be read is left black, and the run
 * succeeds after writing the error; with -b it fails.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaErrors, LaterStripTruncatedSucceedsWithoutDashB)
{
    const Files files;
    files.write({rows3(1)});
    const ToolResult result = files.run(uncompressed());
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, kShortStrip));
    Bytes expected(rows3(1).data);
    std::fill(expected.begin() + 12, expected.begin() + 24, uint8_t{0});
    EXPECT_EQ(samples(files.out), opaque(expected));
    EXPECT_TRUE(failsWith(files.run(uncompressed({"-b"})), 1, kShortStrip));
    EXPECT_FALSE(fileExists(files.out));
}

/* The same for the second of two tiles.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaErrors, LaterTileTruncatedSucceedsWithoutDashB)
{
    const Files files;
    const Image image = rgbImage(32, 16, Bytes(size_t{32} * 16 * 3, 9));
    tifftest::writeBytes(files.in, tiledFileBytes(image, 16, 16, 1));
    const ToolResult result = files.run(uncompressed());
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    /* Common to the messages with and without mmap. */
    const char *const shortTile = "tile 1; got 0 bytes, expected 768.";
    EXPECT_TRUE(tifftest::contains(result.errors, shortTile));
    Bytes expected(size_t{32} * 16 * 3, 9);
    for (size_t y = 0; y < 16; y++)
    {
        std::fill_n(expected.begin() +
                        static_cast<std::ptrdiff_t>((y * 32 + 16) * 3),
                    48, uint8_t{0});
    }
    EXPECT_EQ(samples(files.out), opaque(expected));
    EXPECT_TRUE(failsWith(files.run(uncompressed({"-b"})), 1, shortTile));
    EXPECT_FALSE(fileExists(files.out));
}

/* ------------------------------- memory ------------------------------ */

const char *const kLimit1 = "(1048576)";

/* 512 by 512 RGBA is exactly 1 MiB, and one row more is over the limit of
 * the whole-image raster.  By blocks there is no such raster. */
TEST(Tiff2RgbaErrors, RasterOverTheMemoryLimit)
{
    const Files files;
    files.write({rgbImage(512, 512, Bytes(size_t{512} * 512 * 3, 1))});
    EXPECT_TRUE(quiet(files.run(uncompressed({"-M", "1"}))));
    /* -b gives the output the input's strips, whose size is within the limit
     * only if the file has more than one: a build without strip chopping
     * does not divide a single strip. */
    Image over = rgbImage(512, 513, Bytes(size_t{512} * 513 * 3, 1));
    over.rowsPerStrip = 19;
    files.write({over});
    EXPECT_TRUE(failed(files.run(uncompressed({"-M", "1"})), files,
                       files.in + ": Raster size 1050624 over memory limit " +
                           kLimit1 + ", try -b option..\n"));
    EXPECT_TRUE(quiet(files.run(uncompressed({"-M", "2"}))));
    EXPECT_TRUE(quiet(files.run(uncompressed({"-M", "0"}))));
    EXPECT_TRUE(quiet(files.run(uncompressed({"-M", "1", "-b"}))));
}

/* The default limit is 256 MiB. */
TEST(Tiff2RgbaErrors, DefaultLimitIsTwoHundredAndFiftySixMiB)
{
    const Files files;
    Image image =
        greyImage(16384, 16384, Bytes(16, 0), PHOTOMETRIC_MINISBLACK, 1);
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
    files.write({image});
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    EXPECT_TRUE(failed(files.run(uncompressed()), files,
                       files.in + ": Raster size 1073741824 over memory limit "
                                  "(268435456), try -b option..\n"));
}

/* A compressed strip is not divided when it is read, so its whole size is
 * checked against the limit, in every path. */
TEST(Tiff2RgbaErrors, StripOverTheMemoryLimit)
{
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    Image image = greyImage(1024, 1025, Bytes(16, 0));
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
    files.write({image});
    const std::string message =
        files.in + ": Strip Size 1049600 over memory limit " + kLimit1 + ".\n";
    EXPECT_TRUE(failed(files.run(uncompressed({"-M", "1"})), files, message));
    EXPECT_TRUE(
        failed(files.run(uncompressed({"-M", "1", "-b"})), files, message));
}

/* -------------------- the exits of the block paths ------------------- */

/* Grey images too wide, or in tiles too big, for a raster's size to fit.
 * The tool exits there and leaves the output, which holds only a header.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaErrors, RasterSizeOverflowExitsAndLeavesTheOutput)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow earlier with a 32-bit tmsize_t";
    }
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const std::string message = "raster buffer: Integer overflow in raster "
                                "buffer.\n";
    /* strips: 2^30 pixels by 2^32 - 1 rows of 4 bytes */
    const Files files;
    Image wide = greyImage(1U << 30, 1, Bytes(16, 0));
    wide.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS}),
                    longEntry(TIFFTAG_ROWSPERSTRIP, {0xFFFFFFFFU})};
    files.write({wide});
    EXPECT_TRUE(
        ranExactly(files.run(uncompressed({"-M", "0", "-b"})), 1, "", message));
    EXPECT_EQ(readFile(files.out).size(), 8U);
    /* tiles of 2^31 by 2^31 */
    Image giant = greyImage(4, 2, Bytes(16, 0), PHOTOMETRIC_MINISBLACK, 1);
    giant.tiled = true;
    giant.entries = {longEntry(TIFFTAG_TILEWIDTH, {1U << 31}),
                     longEntry(TIFFTAG_TILELENGTH, {1U << 31})};
    files.write({giant});
    EXPECT_TRUE(ranExactly(files.run(uncompressed({"-b"})), 1, "", message));
    EXPECT_EQ(readFile(files.out).size(), 8U);
}

/* The raster of a strip is sized by RowsPerStrip, not by the rows in the
 * image, so -b refuses a valid file whose RowsPerStrip is 2^32 - 1, and a
 * tile of 2^24 by 2^24 has no room either.  Without -b the first converts.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaErrors, BlockRasterWhichCannotBeAllocated)
{
#ifdef TIFFTEST_SANITIZER_ALLOCATOR
    GTEST_SKIP() << "the sanitizer aborts on an allocation this large";
#else
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow with a 32-bit tmsize_t";
    }
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    /* 65536 pixels of 2 rows, the data 2 literal runs of zeros */
    Image image = greyImage(65536, 2, Bytes());
    Bytes packed(2 * 2 * (65536 / 128));
    for (size_t i = 0; i < packed.size(); i += 2)
    {
        packed[i] = 0x81; /* repeat the next byte 128 times */
    }
    image.data = packed;
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS}),
                     longEntry(TIFFTAG_ROWSPERSTRIP, {0xFFFFFFFFU})};
    files.write({image});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_TRUE(failed(files.run(uncompressed({"-b"})), files,
                       files.in + ": No space for raster buffer.\n"));

    Image giant = greyImage(4, 2, Bytes(16, 0), PHOTOMETRIC_MINISBLACK, 1);
    giant.tiled = true;
    giant.entries = {longEntry(TIFFTAG_TILEWIDTH, {1U << 24}),
                     longEntry(TIFFTAG_TILELENGTH, {1U << 24})};
    files.write({giant});
    EXPECT_TRUE(failed(files.run(uncompressed({"-b"})), files,
                       files.in + ": No space for raster buffer.\n"));
#endif
}

/* The exits which no input reaches: these are refused when the file is
 * opened. */
TEST(Tiff2RgbaErrors, ZeroSizesAreRefusedByTheLibrary)
{
    const Files files;
    Image image = eight();
    image.entries = {longEntry(TIFFTAG_ROWSPERSTRIP, {0})};
    files.write({image});
    EXPECT_TRUE(failsWith(files.run(uncompressed({"-b"})), 1,
                          "Bad value 0 for \"RowsPerStrip\""));
    EXPECT_FALSE(fileExists(files.out));
    for (const uint16_t tag :
         {uint16_t{TIFFTAG_TILEWIDTH}, uint16_t{TIFFTAG_TILELENGTH}})
    {
        Image tile = eight();
        tile.tiled = true;
        tile.entries = {longEntry(tag, {0})};
        files.write({tile});
        EXPECT_TRUE(failsWith(files.run(uncompressed({"-b"})), 1,
                              "Cannot handle zero number of tiles"));
        EXPECT_FALSE(fileExists(files.out));
    }
    Image narrow = eight();
    narrow.entries = {longEntry(TIFFTAG_IMAGEWIDTH, {0})};
    files.write({narrow});
    EXPECT_TRUE(failsWith(files.run(uncompressed()), 1, "Cannot handle zero"));
    EXPECT_FALSE(fileExists(files.out));
    Image flatImage = eight();
    flatImage.entries = {longEntry(TIFFTAG_IMAGELENGTH, {0})};
    files.write({flatImage});
    EXPECT_TRUE(failsWith(files.run(uncompressed()), 1, "Cannot handle zero"));
    EXPECT_FALSE(fileExists(files.out));
}

/* ------------------- the whole-image allocation ---------------------- */

/* Without a limit, the raster of the whole image fails at each step: its
 * size does not fit a signed count, its bytes do not, or there is no
 * memory. */
TEST(Tiff2RgbaErrors, WholeImageRasterWhichCannotBeAllocated)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow earlier with a 32-bit tmsize_t";
    }
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    const auto giant = [&files](uint32_t side)
    {
        Image image =
            greyImage(side, side, Bytes(16, 0), PHOTOMETRIC_MINISBLACK, 1);
        /* one strip of the 16 bytes which follow the header */
        image.entries = {
            shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS}),
            longEntry(TIFFTAG_ROWSPERSTRIP, {0xFFFFFFFFU}),
            longEntry(TIFFTAG_STRIPOFFSETS, {8}),
            longEntry(TIFFTAG_STRIPBYTECOUNTS, {16})};
        files.write({image});
        return files.run(uncompressed({"-M", "0"}));
    };
    EXPECT_TRUE(failed(giant(0xFFFFFFFFU), files,
                       "raster buffer size: Integer overflow.\n"));
    EXPECT_TRUE(failed(giant(1U << 31), files,
                       "raster buffer size: Integer overflow in raster "
                       "buffer size.\n"));
}

TEST(Tiff2RgbaErrors, WholeImageRasterTooBigToAllocate)
{
#ifdef TIFFTEST_SANITIZER_ALLOCATOR
    GTEST_SKIP() << "the sanitizer aborts on an allocation this large";
#else
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes overflow with a 32-bit tmsize_t";
    }
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    Image image =
        greyImage(1U << 24, 1U << 24, Bytes(16, 0), PHOTOMETRIC_MINISBLACK, 1);
    image.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS}),
                     longEntry(TIFFTAG_ROWSPERSTRIP, {0xFFFFFFFFU})};
    files.write({image});
    const ToolResult result = files.run(uncompressed({"-M", "0"}));
    EXPECT_TRUE(failsWith(
        result, 1,
        files.in + ": Failed to allocate buffer (281474976710656 elements "
                   "of 4 each).\n"));
    EXPECT_FALSE(fileExists(files.out));
#endif
}

/* ---------------------------- failed writes -------------------------- */

TEST(Tiff2RgbaErrors, FailedWritesInEveryPath)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const Files files;
    tifftest::ScratchNames names("tool_tiff2rgba_");
    const std::string tiled = names.name("tiled.tif");
    const Bytes rgb(size_t{64} * 64 * 3, 3);
    files.write({rgbImage(64, 64, rgb)});
    tifftest::writeBytes(tiled, tiledFileBytes(rgbImage(64, 64, rgb), 16, 16));
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiff2rgba", {"-c", "none", files.in, files.out}, files.out));
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiff2rgba", {"-c", "none", "-b", "-r", "1", files.in, files.out},
        files.out));
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiff2rgba", {"-c", "none", "-b", tiled, files.out}, files.out));
}

} /* namespace */
