/*
 * Black-box tests of the inputs which tiffmedian refuses or cannot read, of
 * what is left in the output when it fails, and of an input named as the
 * output.
 */

#include "tif_config.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_tiffmedian.h"

using namespace tiffmediantool;
using tifftest::contains;
using tifftest::directoryCount;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ranExactly;

namespace
{

/* A 4 by 2 image of one colour. */
Image plainRgb() { return colours(4, std::vector<Rgb>(8, Rgb{64, 128, 192})); }

/* A 2 by 4 image of eight colours in strips of one row. */
Image strips()
{
    Image image = colours(2, {{200, 0, 0},
                              {0, 200, 0},
                              {0, 0, 200},
                              {88, 88, 88},
                              {8, 16, 24},
                              {40, 48, 56},
                              {72, 80, 88},
                              {104, 112, 120}});
    image.rowsPerStrip = 1;
    return image;
}

/* The run failed with @p message, and the output, which held "untouched",
 * still does. */
testing::AssertionResult refused(const Files &files, const Image &image,
                                 const std::string &message,
                                 const std::vector<std::string> &options = {})
{
    files.write({image});
    if (!tifftest::writeTextFile(files.out, "untouched"))
    {
        return testing::AssertionFailure() << "cannot write " << files.out;
    }
    const ToolResult result = files.run(options);
    if (tifftest::readFile(files.out) != "untouched")
    {
        return testing::AssertionFailure() << "the output was written";
    }
    return failsWith(result, 1, message);
}

const char *const kNot8Bit = ": Image must have 8-bits/sample\n";
const char *const kNotRgb = ": Image must have RGB data\n";
const char *const kNotContiguous =
    ": Can only handle contiguous data packing\n";

} // namespace

TEST(TiffmedianRefused, OtherDepths)
{
    const Files files;
    for (const uint16_t bits : {uint16_t{1}, uint16_t{4}, uint16_t{16}})
    {
        const Image image = greyImage(8, 2, Bytes(size_t{bits} * 2),
                                      PHOTOMETRIC_MINISBLACK, bits);
        EXPECT_TRUE(refused(files, image, files.in + kNot8Bit)) << bits;
    }
    Image image = plainRgb();
    image.omit = {TIFFTAG_BITSPERSAMPLE};
    EXPECT_TRUE(refused(files, image, files.in + kNot8Bit));
}

TEST(TiffmedianRefused, ImagesWhichAreNotRgb)
{
    const Files files;
    const std::vector<std::pair<const char *, Image>> cases = {
        {"grey", greyImage(4, 2, Bytes(8))},
        {"palette", paletteImage(4, 2, rampMap(1, 1, 1, 65536), Bytes(8))},
        {"YCbCr", ycbcrImage(4, 2, Bytes(24))},
    };
    for (const auto &[name, image] : cases)
    {
        EXPECT_TRUE(refused(files, image, files.in + kNotRgb)) << name;
    }
    Image image = plainRgb();
    image.photometric = PHOTOMETRIC_SEPARATED;
    image.samples = 4;
    image.data = Bytes(32);
    EXPECT_TRUE(refused(files, image, files.in + kNotRgb)) << "CMYK";
    image = plainRgb();
    image.samples = 2;
    image.data = Bytes(16);
    EXPECT_TRUE(refused(files, image, files.in + kNotRgb)) << "two samples";
    image = plainRgb();
    image.omit = {TIFFTAG_PHOTOMETRIC};
    EXPECT_TRUE(refused(files, image, files.in + kNotRgb)) << "no photometric";
    image = plainRgb();
    image.omit = {TIFFTAG_SAMPLESPERPIXEL};
    EXPECT_TRUE(refused(files, image, files.in + kNotRgb)) << "no samples";
}

/* The depth is checked before the photometric interpretation. */
TEST(TiffmedianRefused, SixteenBitGreyIsRefusedForItsDepth)
{
    const Files files;
    const Image image = greyImage(2, 2, Bytes(8), PHOTOMETRIC_MINISBLACK, 16);
    files.write({image});
    EXPECT_TRUE(
        ranExactly(files.run(), 1, "", files.in + std::string(kNot8Bit)));
}

TEST(TiffmedianRefused, SeparatePlanes)
{
    const Files files;
    const Image image = rgbImage(4, 2, Bytes(24), PLANARCONFIG_SEPARATE);
    EXPECT_TRUE(refused(files, image, files.in + kNotContiguous));
}

TEST(TiffmedianRefused, TiledImage)
{
    const Files files;
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{}, std::vector<std::string>{"-f"}})
    {
        EXPECT_TRUE(refused(files, tiled(plainRgb()),
                            "Can not read scanlines from a tiled image",
                            options));
        EXPECT_TRUE(refused(files, tiled(plainRgb()),
                            "Error reading scanline\n", options));
    }
}

/* The first, a middle and the last row which cannot be read, with and without
 * -f: the histogram, which reads every row first, stops the run.  The library
 * names the strip where it maps the file and the scanline where it reads
 * it. */
TEST(TiffmedianRefused, StripWhichCannotBeRead)
{
    const Files files;
    for (const int bad : {0, 2, 3})
    {
        const Image image = truncated(strips(), bad);
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{}, std::vector<std::string>{"-f"}})
        {
            EXPECT_TRUE(refused(files, image, "Read error", options)) << bad;
            const ToolResult result = files.run(options);
            EXPECT_TRUE(contains(result.errors, "Error reading scanline\n"))
                << result.errors;
            EXPECT_TRUE(result.output.empty()) << result.output;
        }
    }
}

/* The same for a row which cannot be decoded: PackBits strips of one row of
 * six bytes, each a literal run except one of no-op bytes, which holds no
 * data. */
TEST(TiffmedianRefused, RowWhichCannotBeDecoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    const Files files;
    for (const int bad : {0, 2, 3})
    {
        Bytes data(28, 0x80);
        for (size_t strip = 0; strip < 4; strip++)
        {
            if (static_cast<int>(strip) != bad)
            {
                data[strip * 7] = 5;
            }
        }
        Image image = strips();
        image.data = data;
        image.entries = {
            shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{}, std::vector<std::string>{"-f"}})
        {
            EXPECT_TRUE(refused(files, image, "Not enough data", options))
                << bad;
            EXPECT_TRUE(
                refused(files, image, "Error reading scanline\n", options))
                << bad;
        }
    }
}

/* The number of pixels has to fit in 32 bits. */
TEST(TiffmedianRefused, ImageOfTwoToThe32Pixels)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the strip does not fit in 32 bits";
    }
    const Files files;
    Image image = plainRgb();
    image.width = 65536;
    image.length = 65536;
    image.data = Bytes(16);
    EXPECT_TRUE(refused(files, image,
                        "image pixel count: Integer overflow.\n"
                        "Image is too large to quantize\n"));
    /* One pixel fewer is read. */
    image.width = 65535;
    image.length = 65537;
    EXPECT_TRUE(refused(files, image, "Error reading scanline\n"));
}

/* See issue #1328. */
TEST(TiffmedianRefused, FileWithoutADirectoryFailsSilently)
{
    const Files files;
    tifftest::writeBytes(files.in, {'I', 'I', 42, 0, 0, 0, 0, 0});
    EXPECT_TRUE(ranExactly(files.run(), 1, "", ""));
    EXPECT_FALSE(fileExists(files.out));
}

/* Only the first directory is converted. */
TEST(TiffmedianRefused, LaterDirectoriesAreIgnored)
{
    const Files files;
    files.write({plainRgb(), greyImage(2, 2, Bytes(4))});
    ASSERT_TRUE(quiet(files.run()));
    EXPECT_EQ(directoryCount(files.out), 1U);
    EXPECT_EQ(samples(files.out), Bytes(8));
}

#ifndef _WIN32
/* Not built on Windows, where a mapped file cannot be truncated. */

/*
 * The rows are read twice: by the histogram, which stops the run when one
 * fails, and again while the output is written, when a failure is reported by
 * the library and the run still succeeds.  Without -f the rows before the
 * failing one are written.  With -f they are all written: the macro which
 * reads a row leaves only itself on failure, not the loop, so the dithering
 * goes on with what is in its buffer.  A first row which cannot be read
 * leaves an output of no rows.
 *
 * The rows can be made to fail only the second time by changing the input
 * while the tool runs.  Where the library reads the file rather than mapping
 * it, naming the input as the output does that: opening the output leaves
 * eight bytes, so that a strip inside them can still be read.
 * See issue #1328.
 */
TEST(TiffmedianRefused, ReadErrorsAfterTheHistogramAreIgnored)
{
#if defined(HAVE_MMAP) || defined(USE_WIN32_FILEIO)
    GTEST_SKIP() << "the input is mapped, so a truncated row does not fail";
#else
    const Files files;
    /* Strips of one row of 2 pixels; that of the first row starts at offset
     * 2, inside the header. */
    Image image = strips();
    Bytes bytes = fileBytes({image});
    /* The offsets of the four strips, LONGs, are found by the value of the
     * StripOffsets entry. */
    const auto word = [&bytes](size_t at, size_t width)
    {
        uint32_t value = 0;
        for (size_t i = 0; i < width; i++)
        {
            value |= uint32_t{bytes[at + i]} << (8 * i);
        }
        return value;
    };
    const size_t directory = word(4, 4);
    size_t offsets = 0;
    for (uint32_t i = 0; i < word(directory, 2); i++)
    {
        const size_t entry = directory + 2 + size_t{12} * i;
        if (word(entry, 2) == TIFFTAG_STRIPOFFSETS)
        {
            offsets = word(entry + 8, 4);
        }
    }
    ASSERT_NE(offsets, 0U);
    bytes[offsets] = 2;
    bytes[offsets + 1] = 0;

    const struct
    {
        std::vector<std::string> options;
        uint32_t rows;
        size_t errors;
    } cases[] = {{{}, 1, 1}, {{"-f"}, 4, 3}};
    for (const auto &c : cases)
    {
        tifftest::writeBytes(files.in, bytes);
        std::vector<std::string> args(c.options.size() + 2, files.in);
        std::copy(c.options.begin(), c.options.end(), args.begin());
        const ToolResult result = tifftest::runTool("tiffmedian", args);
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_EQ(tifftest::countOf(result.errors, "Read error"), c.errors)
            << result.errors;
        EXPECT_EQ(tag32(files.in, TIFFTAG_IMAGELENGTH), c.rows)
            << result.errors;
    }

    /* With the strip offsets as written, the first row fails. */
    tifftest::writeBytes(files.in, fileBytes({image}));
    const ToolResult result =
        tifftest::runTool("tiffmedian", {files.in, files.in});
    EXPECT_TRUE(failsWith(result, 0, "Read error"));
    const Output output(files.in);
    EXPECT_EQ(tag32(output.tif, TIFFTAG_IMAGELENGTH), 0U);
#endif
}
#endif
