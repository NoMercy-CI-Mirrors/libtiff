/*
 * Black-box tests of the conversion which pal2rgb does: the samples which
 * it writes through each kind of colour map and in each layout, the inputs
 * which it refuses, and what it leaves when the input cannot be read.
 */

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tool_pal2rgb.h"
#include "tool_sanitizers.h"

using namespace pal2rgbtool;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ranExactly;

namespace
{

constexpr const char *kPlanars[] = {"contig", "separate"};

/* The samples of @p path, as interleaved RGB, however its planes are
 * laid out. */
Bytes interleaved(const std::string &path)
{
    Bytes all = samples(path);
    if (tag16(path, TIFFTAG_PLANARCONFIG) != PLANARCONFIG_SEPARATE)
    {
        return all;
    }
    const size_t pixels = all.size() / 3;
    Bytes out(pixels * 3);
    for (size_t p = 0; p < pixels; p++)
    {
        for (size_t s = 0; s < 3; s++)
        {
            out[p * 3 + s] = all[s * pixels + p];
        }
    }
    return out;
}

/* ----------------------------- colour maps --------------------------- */

/* The samples written through an 8-bit map, in full. */
TEST(Pal2RgbColourMap, EightBitMapIsUsedAsItIsAndReported)
{
    const Bytes expected = {
        0,   0,   0,   /* entry 0 */
        1,   3,   7,   /* 1 */
        2,   6,   14,  /* 2 */
        3,   9,   21,  /* 3 */
        127, 125, 121, /* 127: 381 and 889 modulo 256 */
        128, 128, 128, /* 128 */
        254, 250, 242, /* 254 */
        255, 253, 249, /* 255 */
    };
    EXPECT_EQ(lookUp(map8(), indices(), false), expected);
    const Files files;
    EXPECT_TRUE(ranExactly(files.convert(paletteImage(4, 2, map8(), indices())),
                           0, "", kAssumes8));
    EXPECT_EQ(samples(files.out), expected);
}

/* v * 255 / 65535 of (i * 257, i * 300, i * 509), modulo 65536. */
TEST(Pal2RgbColourMap, SixteenBitMapIsScaledToEightBits)
{
    const Bytes expected = {
        0,   0,   0,   /* entry 0 */
        1,   1,   1,   /* 1 */
        2,   2,   3,   /* 2 */
        3,   3,   5,   /* 3 */
        127, 148, 251, /* 127: (32639, 38100, 64643) */
        128, 149, 253, /* 128: (32896, 38400, 65152) */
        254, 41,  248, /* 254: (65278, 10664, 63750) */
        255, 42,  250, /* 255: (65535, 10964, 64259) */
    };
    EXPECT_EQ(lookUp(map16(), indices(), true), expected);
    const Files files;
    ASSERT_TRUE(quiet(files.convert(eight())));
    EXPECT_EQ(samples(files.out), expected);
}

/* 256 gives 0, 257 gives 1, 65534 gives 254 and 65535 gives 255, in each
 * table. */
TEST(Pal2RgbColourMap, ScalingTruncates)
{
    ColourMap map = rampMap(0, 0, 0, 1);
    map.red[0] = map.green[0] = map.blue[0] = 256;
    map.red[1] = map.green[1] = map.blue[1] = 257;
    map.red[2] = map.green[2] = map.blue[2] = 65534;
    map.red[3] = map.green[3] = map.blue[3] = 65535;
    const Files files;
    ASSERT_TRUE(quiet(files.convert(paletteImage(4, 1, map, {0, 1, 2, 3}))));
    EXPECT_EQ(samples(files.out),
              (Bytes{0, 0, 0, 1, 1, 1, 254, 254, 254, 255, 255, 255}));
}

/* A single value of 256 or more, in any of the three tables and at an
 * index which no pixel uses, makes the whole map a 16-bit one; 255 does
 * not. */
TEST(Pal2RgbColourMap, OneLargeValueMakesTheMapSixteenBit)
{
    for (int table = 0; table < 3; table++)
    {
        for (const uint32_t large : {255U, 256U})
        {
            ColourMap map = rampMap(1, 1, 1, 256);
            std::vector<uint32_t> &values = table == 0   ? map.red
                                            : table == 1 ? map.green
                                                         : map.blue;
            values[200] = large;
            const Files files;
            const ToolResult result =
                files.convert(paletteImage(4, 2, map, indices()));
            const bool sixteen = large == 256;
            EXPECT_TRUE(ranExactly(result, 0, "", sixteen ? "" : kAssumes8))
                << table << ' ' << large;
            EXPECT_EQ(samples(files.out), lookUp(map, indices(), sixteen))
                << table << ' ' << large;
        }
    }
}

/* -C 8 takes the low byte of the values of a 16-bit map, without looking at
 * them; -C 16 scales the values of an 8-bit map, which are all below 257,
 * to 0.  Neither warns. */
TEST(Pal2RgbColourMap, ForcedSizeIsUsed)
{
    for (const char *planar : kPlanars)
    {
        const Files files;
        ASSERT_TRUE(quiet(files.convert(eight(), {"-C", "8", "-p", planar})));
        EXPECT_EQ(interleaved(files.out), lookUp(map16(), indices(), false));
        ASSERT_TRUE(quiet(files.convert(paletteImage(4, 2, map8(), indices()),
                                        {"-C", "16", "-p", planar})));
        EXPECT_EQ(interleaved(files.out), Bytes(24, 0));
        ASSERT_TRUE(quiet(files.convert(eight(), {"-C", "16", "-p", planar})));
        EXPECT_EQ(interleaved(files.out), lookUp(map16(), indices(), true));
    }
}

TEST(Pal2RgbColourMap, LastForcedSizeWins)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(eight(), {"-C", "8", "-C", "16"})));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
    ASSERT_TRUE(quiet(files.run({"-C", "16", "-C", "8"})));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), false));
}

/* A sign, leading white space and leading zeros are accepted. */
TEST(Pal2RgbColourMap, ForcedSizeMayHaveSignSpaceAndZeros)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(eight(), {"-C", " +16"})));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
    ASSERT_TRUE(quiet(files.run({"-C", "08"})));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), false));
}

/* Any integer is taken: other than 16 and -1, as 8, with no message.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbColourMap, OtherSizesAreTakenAsEight)
{
    const Files files;
    files.write({eight()});
    for (const char *value :
         {"0", "1", "7", "12", "24", "32", "-2", "2147483647"})
    {
        ASSERT_TRUE(quiet(files.run({"-C", value}))) << value;
        EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), false))
            << value;
    }
}

/* -1 is the value which means "not given": the map is inspected.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbColourMap, MinusOneInspectsTheMap)
{
    const Files files;
    ASSERT_TRUE(quiet(files.convert(eight(), {"-C", "-1"})));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
    ASSERT_TRUE(quiet(files.run({"-C", "8", "-C", "-1"})));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
    EXPECT_TRUE(ranExactly(
        files.convert(paletteImage(4, 2, map8(), indices()), {"-C", "-1"}), 0,
        "", kAssumes8));
    EXPECT_EQ(samples(files.out), lookUp(map8(), indices(), false));
}

/* ------------------------------ layouts ------------------------------ */

TEST(Pal2RgbLayout, PlanarConfigurationOfTheOutput)
{
    const Bytes rgb = lookUp(map16(), indices(), true);
    const Files files;
    files.write({eight()});
    ASSERT_TRUE(quiet(files.run({"-p", "separate"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_SEPARATE);
    EXPECT_EQ(samples(files.out), toPlanes(rgb, 3));
    ASSERT_TRUE(quiet(files.run({"-p", "contig"})));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(samples(files.out), rgb);
    /* The last -p wins. */
    ASSERT_TRUE(quiet(files.run({"-p", "contig", "-p", "separate"})));
    EXPECT_EQ(samples(files.out), toPlanes(rgb, 3));
    ASSERT_TRUE(quiet(files.run({"-p", "separate", "-p", "contig"})));
    EXPECT_EQ(samples(files.out), rgb);
}

/* The input's planar configuration is not carried over, and a one-sample
 * separate input converts as a contiguous one does. */
TEST(Pal2RgbLayout, SeparateInputGivesContiguousOutput)
{
    const Files files;
    Image image = eight();
    image.planar = PLANARCONFIG_SEPARATE;
    ASSERT_TRUE(quiet(files.convert(image)));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
}

/* Widths of one and of an odd number, one and several rows to an input
 * strip and to an output strip, in both planar configurations. */
TEST(Pal2RgbLayout, EveryRowIsConverted)
{
    Bytes in(30);
    for (size_t i = 0; i < in.size(); i++)
    {
        in[i] = static_cast<uint8_t>(i * 37 + 11);
    }
    for (const uint32_t width : {1U, 5U})
    {
        const uint32_t length = 30 / width;
        for (const uint32_t rows : {0U, 1U, 3U})
        {
            for (const char *planar : kPlanars)
            {
                const Files files;
                Image image = paletteImage(width, length, map16(), in);
                image.rowsPerStrip = rows;
                ASSERT_TRUE(
                    quiet(files.convert(image, {"-p", planar, "-r", "2"})));
                EXPECT_EQ(interleaved(files.out), lookUp(map16(), in, true))
                    << "width " << width << ", " << planar
                    << ", input rows per strip " << rows;
            }
        }
    }
}

TEST(Pal2RgbLayout, OnlyTheFirstDirectoryIsConverted)
{
    const Files files;
    files.write({eight(), paletteImage(4, 2, map16(), Bytes(8, 7))});
    ASSERT_TRUE(quiet(files.run()));
    EXPECT_EQ(tifftest::directoryCount(files.out), 1U);
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
}

/* A palette input without SamplesPerPixel has one sample. */
TEST(Pal2RgbLayout, MissingSamplesPerPixelIsOne)
{
    const Files files;
    Image image = eight();
    image.omit = {TIFFTAG_SAMPLESPERPIXEL};
    ASSERT_TRUE(quiet(files.convert(image)));
    EXPECT_EQ(samples(files.out), lookUp(map16(), indices(), true));
}

/* Three samples to a pixel, contiguous: the row's first width bytes are
 * taken as the indices, so the pixels after the first are not those of the
 * image.  The extra samples are not written.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Pal2RgbLayout, ContiguousExtraSamplesAreReadAsPixels)
{
    const ColourMap map = rampMap(1, 1, 1, 256);
    for (const char *planar : kPlanars)
    {
        const Files files;
        Image image = paletteImage(
            4, 1, map, {10, 91, 92, 20, 93, 94, 30, 95, 96, 40, 97, 98});
        image.samples = 3;
        const ToolResult result = files.convert(image, {"-p", planar});
        EXPECT_TRUE(failsWith(result, 0, kAssumes8));
        EXPECT_TRUE(failsWith(result, 0, "ExtraSamples"));
        EXPECT_EQ(interleaved(files.out), lookUp(map, {10, 91, 92, 20}, false))
            << planar;
        EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
    }
}

TEST(Pal2RgbLayout, SeparateExtraSamplesUseTheFirstPlane)
{
    const ColourMap map = rampMap(1, 1, 1, 256);
    const Files files;
    Image image = paletteImage(
        4, 1, map, {10, 20, 30, 40, 91, 93, 95, 97, 92, 94, 96, 98});
    image.samples = 3;
    image.planar = PLANARCONFIG_SEPARATE;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(failsWith(result, 0, kAssumes8));
    EXPECT_EQ(samples(files.out), lookUp(map, {10, 20, 30, 40}, false));
}

/* The bits of @p value in the opposite order. */
uint8_t reversed(uint8_t value)
{
    unsigned result = 0;
    for (int bit = 0; bit < 8; bit++)
    {
        result = (result << 1) | ((value >> bit) & 1U);
    }
    return static_cast<uint8_t>(result);
}

/* With FillOrder 2 the library reverses the bits of the input's bytes as it
 * reads them.  The tag is copied, so the output's strips hold its samples
 * with their bits reversed. */
TEST(Pal2RgbLayout, FillOrderIsKept)
{
    Bytes stored = indices();
    for (uint8_t &byte : stored)
    {
        byte = reversed(byte);
    }
    Image image = paletteImage(4, 2, map16(), stored);
    image.entries = {colourMapEntry(map16()),
                     shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB})};
    const Files files;
    ASSERT_TRUE(quiet(files.convert(image)));
    const Bytes rgb = lookUp(map16(), indices(), true);
    EXPECT_EQ(samples(files.out), rgb);
    EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    const std::string bytes = tifftest::readFile(files.out);
    const uint32_t offset = storedValue(bytes, TIFFTAG_STRIPOFFSETS);
    ASSERT_LE(size_t{offset} + rgb.size(), bytes.size());
    for (size_t i = 0; i < rgb.size(); i++)
    {
        EXPECT_EQ(static_cast<uint8_t>(bytes[offset + i]), reversed(rgb[i]))
            << i;
    }
}

/* --------------------------- refused inputs -------------------------- */

/* Run pal2rgb on @p image and expect it to fail with exactly @p errors, in
 * which "%" stands for the input's name, and to write no output. */
testing::AssertionResult refusedWith(const Image &image, std::string errors)
{
    const Files files;
    const ToolResult result = files.convert(image);
    if (fileExists(files.out))
    {
        return testing::AssertionFailure() << "an output was written";
    }
    const size_t at = errors.find('%');
    if (at != std::string::npos)
    {
        errors.replace(at, 1, files.in);
    }
    return ranExactly(result, 1, "", errors);
}

const char *const kNotPalette = "%: Expecting a palette image.\n";
const char *const kNotEightBit = "%: Sorry, can only handle 8-bit images.\n";

TEST(Pal2RgbRefused, ImagesWhichAreNotPaletteImages)
{
    Image grey;
    EXPECT_TRUE(refusedWith(grey, kNotPalette));
    EXPECT_TRUE(refusedWith(rgbImage(4, 2, Bytes(24)), kNotPalette));
    Image absent;
    absent.omit = {TIFFTAG_PHOTOMETRIC};
    EXPECT_TRUE(refusedWith(absent, kNotPalette));
}

/* The library changes the photometric of a palette image without a colour
 * map, or refuses it, so the tool's "No colormap" message is not seen. */
TEST(Pal2RgbRefused, PaletteWithoutAColourMap)
{
    const std::string warning = "TIFFReadDirectory: Warning, Photometric is "
                                "Palette but the Colormap tag is missing; "
                                "treating the image as ";
    Image one;
    one.photometric = PHOTOMETRIC_PALETTE;
    EXPECT_TRUE(refusedWith(one, warning + "MinIsBlack.\n" + kNotPalette));
    Image three = rgbImage(4, 2, Bytes(24));
    three.photometric = PHOTOMETRIC_PALETTE;
    EXPECT_TRUE(refusedWith(three, warning + "RGB.\n" + kNotPalette));
    Image four;
    four.photometric = PHOTOMETRIC_PALETTE;
    four.bits = 4;
    EXPECT_TRUE(refusedWith(four, "MissingRequired: TIFF directory is missing "
                                  "required \"Colormap\" field.\n"));
}

TEST(Pal2RgbRefused, IndicesOfOtherThanEightBits)
{
    for (const uint16_t bits :
         {uint16_t{1}, uint16_t{2}, uint16_t{4}, uint16_t{16}})
    {
        Image image =
            paletteImage(8, 2, rampMap(1, 1, 1, 65536, size_t{1} << bits), {});
        image.bits = bits;
        EXPECT_TRUE(refusedWith(image, kNotEightBit)) << bits;
    }
}

/* SamplesPerPixel is not checked: an input row of 2^32-1 pixels of 65535
 * samples, 256 TiB, cannot be allocated.  A much narrower image does not
 * serve: macOS grants an allocation of 32 TiB.  The output row, 4 GiB with
 * separate planes, is allocated too; not run on Windows, where a heap which
 * fills what it allocates would write it. */
TEST(Pal2RgbRefused, ScanlinesWhichCannotBeAllocated)
{
#ifdef TIFFTEST_SANITIZER_ALLOCATOR
    GTEST_SKIP() << "sanitizers abort on an allocation this large";
#elif defined(_WIN32)
    GTEST_SKIP() << "the output row of 4 GiB might be written";
#else
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "needs a 64-bit tmsize_t";
    }
    Image image = paletteImage(0xFFFFFFFFU, 1, map16(), Bytes(4));
    image.samples = 65535;
    const Files files;
    const ToolResult result = files.convert(image, {"-p", "separate"});
    EXPECT_TRUE(failsWith(result, 1, "No space for scanline buffers"));
    EXPECT_FALSE(fileExists(files.out));
#endif
}

/* The library refuses an image of no width as it reads the directory, so no
 * input makes the tool ask for a scanline buffer of no size. */
TEST(Pal2RgbRefused, ImageOfNoWidth)
{
    const Files files;
    const ToolResult result = files.convert(paletteImage(0, 2, map16(), {}));
    EXPECT_TRUE(failsWith(result, 1, "Cannot handle zero scanline size."));
    EXPECT_FALSE(fileExists(files.out));
}

/* Without BitsPerSample the library ignores the colour map. */
TEST(Pal2RgbRefused, PaletteWithoutBitsPerSample)
{
    Image image = eight();
    image.omit = {TIFFTAG_BITSPERSAMPLE};
    EXPECT_TRUE(refusedWith(
        image,
        "TIFFReadDirectory: Warning, Ignoring ColorMap since BitsPerSample "
        "tag not found.\nMissingRequired: TIFF directory is missing required "
        "\"Colormap\" field.\n"));
}

/* A tiled image is read by scanline, which fails; the output is removed. */
TEST(Pal2RgbRefused, TiledImage)
{
    for (const char *planar : kPlanars)
    {
        const Files files;
        ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept?"));
        const ToolResult result =
            files.convert(tiled(paletteImage(16, 16, map16(), Bytes(256, 9))),
                          {"-p", planar});
        EXPECT_TRUE(
            failsWith(result, 1, "Can not read scanlines from a tiled image."))
            << planar;
        EXPECT_FALSE(fileExists(files.out)) << planar;
    }
}

/* An input which claims JPEG but does not hold JPEG data is refused. */
TEST(Pal2RgbRefused, InputWhichDoesNotDecode)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    Image image = paletteImage(16, 16, map16(), Bytes(256, 3));
    image.entries = {colourMapEntry(map16()),
                     shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_JPEG})};
    const Files files;
    EXPECT_TRUE(failsWith(files.convert(image), 1, "Not a JPEG file"));
    EXPECT_FALSE(fileExists(files.out));
}

/* The fax tags of the table are only read from a fax-compressed input, which
 * pal2rgb cannot convert, as its samples must have one bit. */
TEST(Pal2RgbRefused, FaxCompressedPalette)
{
    for (const uint16_t codec :
         {uint16_t{COMPRESSION_CCITTFAX3}, uint16_t{COMPRESSION_CCITTFAX4}})
    {
        SKIP_WITHOUT(codec);
        Image image = eight();
        image.entries = {
            colourMapEntry(map16()),
            shortEntry(TIFFTAG_COMPRESSION, {codec}),
            longEntry(TIFFTAG_GROUP3OPTIONS, {GROUP3OPT_2DENCODING}),
            longEntry(TIFFTAG_GROUP4OPTIONS, {0}),
            longEntry(TIFFTAG_BADFAXLINES, {1}),
            shortEntry(TIFFTAG_CLEANFAXDATA, {CLEANFAXDATA_REGENERATED}),
            longEntry(TIFFTAG_CONSECUTIVEBADFAXLINES, {1})};
        /* The output would otherwise take the input's compression. */
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{},
              std::vector<std::string>{"-c", "none"}})
        {
            const Files files;
            const ToolResult result = files.convert(image, options);
            EXPECT_TRUE(failsWith(
                result, 1, "Bits/sample must be 1 for Group 3/4 encoding"))
                << codec << ' ' << options.size();
            EXPECT_FALSE(fileExists(files.out));
        }
    }
}

/* ----------------------------- read errors --------------------------- */

/* The start of the library's message for a strip which it cannot read: it
 * goes on to name the strip when it maps the file, the row when it does not. */
const char *const kReadError = "TIFFFillStrip: Read error ";

/* A strip which cannot be read fails the run, which removes the output, in
 * both planar configurations. */
TEST(Pal2RgbTruncated, ReadErrorFailsAndRemovesTheOutput)
{
    for (const char *planar : kPlanars)
    {
        for (const int bad : {0, 2, 3})
        {
            const Files files;
            const ToolResult result = files.convert(
                truncated(paletteImage(4, 4, map16(), Bytes(16, 9)), bad),
                {"-p", planar, "-r", "1"});
            EXPECT_TRUE(failsWith(result, 1, kReadError))
                << planar << ' ' << bad;
            EXPECT_FALSE(fileExists(files.out)) << planar << ' ' << bad;
        }
    }
}

/* An existing file named as the output is removed too. */
TEST(Pal2RgbTruncated, ReadErrorRemovesAnExistingOutput)
{
    for (const char *planar : kPlanars)
    {
        const Files files;
        ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept?"));
        const ToolResult result = files.convert(
            truncated(paletteImage(4, 4, map16(), Bytes(16, 9)), 1),
            {"-p", planar});
        EXPECT_TRUE(failsWith(result, 1, kReadError)) << planar;
        EXPECT_FALSE(fileExists(files.out)) << planar;
    }
}

#ifndef _WIN32
/* An output which is not a regular file, here a symbolic link, is not
 * removed when a strip cannot be read. */
TEST(Pal2RgbTruncated, ReadErrorKeepsAnOutputWhichIsASymbolicLink)
{
    for (const char *planar : kPlanars)
    {
        tifftest::ScratchNames names{"tool_pal2rgb_"};
        const std::string target = names.name("target.tif");
        const Files files;
        ASSERT_TRUE(tifftest::writeTextFile(target, "kept?"));
        std::error_code error;
        std::filesystem::create_symlink(target, files.out, error);
        if (error)
        {
            GTEST_SKIP() << "cannot make a symbolic link: " << error.message();
        }
        const ToolResult result = files.convert(
            truncated(paletteImage(4, 4, map16(), Bytes(16, 9)), 1),
            {"-p", planar});
        EXPECT_TRUE(failsWith(result, 1, kReadError)) << planar;
        EXPECT_TRUE(std::filesystem::is_symlink(files.out)) << planar;
        EXPECT_TRUE(fileExists(target)) << planar;
    }
}
#endif

/* Only the first plane of a separate input is read, so a bad strip in
 * another is not seen. */
TEST(Pal2RgbTruncated, UnreadPlaneMayBeTruncated)
{
    const ColourMap map = rampMap(1, 1, 1, 256);
    Image image = paletteImage(
        4, 1, map, {10, 20, 30, 40, 91, 93, 95, 97, 92, 94, 96, 98});
    image.samples = 3;
    image.planar = PLANARCONFIG_SEPARATE;
    image.badStrip = 1;
    const Files files;
    const ToolResult result = files.convert(image);
    EXPECT_TRUE(failsWith(result, 0, kAssumes8));
    EXPECT_EQ(samples(files.out), lookUp(map, {10, 20, 30, 40}, false));
}

} /* namespace */
