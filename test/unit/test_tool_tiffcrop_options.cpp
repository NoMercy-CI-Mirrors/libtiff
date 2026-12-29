/*
 * Black-box tests of tiffcrop: each option which changes what is written has
 * an effect which shows that it was not ignored.  The values which the
 * options take in full are pinned with the selections, the sample depths and
 * the reading and writing; the parsers of the lists are in
 * test_tool_tiffcrop_lists.cpp.
 *
 * Images of at most 100 by 150 pixels are read, and each run writes at most
 * 32 images, or 4 for a page size.
 */

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::grid;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::longTag;
using tiffcroptool::rasterOf;
using tiffcroptool::realTag;
using tiffcroptool::sizes;
using tifftest::fileExists;
using toolsamples::Raster;

namespace
{

/* The value of a 16-bit tag of the first image of @p path, or 0xFFFF. */
uint16_t shortTag(const std::string &path, uint32_t tag)
{
    return convertertool::tag16(path, tag);
}

/* The size of the first strip of @p path as the file holds it. */
size_t storedSize(const std::string &path)
{
    return convertertool::rawStrip(path).size();
}

/* The files of one test: an input of 8 by 6 bytes, which has no resolution,
 * and an output. */
class TiffcropOptions : public testing::Test
{
  protected:
    Files files;
    const Raster image = grid(8, 6);
    const std::string in = files.image(image);
    const std::string out = files.other("out.tif");
};

/* ------------------------------ -c ------------------------------ */

TEST_F(TiffcropOptions, WithoutCompressionOptionTheInputSchemeIsKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "a PackBits input");
    toolsamples::Layout packed;
    packed.compression = COMPRESSION_PACKBITS;
    const std::string compressed = files.image(image, packed, "packed.tif");
    converted({}, compressed, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    converted({"-c", "none"}, compressed, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
    EXPECT_EQ(rasterOf(out), image);
    /* Only the first four letters of "none" are compared.
     * TODO(maintainer): cite the issue number once filed. */
    converted({"-c", "nonesuch"}, compressed, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_NONE);
}

TEST_F(TiffcropOptions, PackBitsCompression)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "the output");
    converted({"-c", "packbits"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(rasterOf(out), image);
}

TEST_F(TiffcropOptions, LzwCompressionAndPredictor)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "the output");
    converted({"-c", "lzw"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_LZW);
    EXPECT_EQ(shortTag(out, TIFFTAG_PREDICTOR), 0xFFFF);
    EXPECT_EQ(rasterOf(out), image);
    converted({"-c", "lzw:2"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_PREDICTOR), 2);
    EXPECT_EQ(rasterOf(out), image);
    /* Only the first three letters are compared.
     * TODO(maintainer): cite the issue number once filed. */
    converted({"-c", "lzwx"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_LZW);
    /* 65535 is the largest predictor the option takes. */
    converted({"-c", "lzw:65535"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_LZW);
}

TEST_F(TiffcropOptions, DeflateCompressionAndPredictor)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "the output");
    converted({"-c", "zip"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_ADOBE_DEFLATE);
    converted({"-c", "zip:2"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_PREDICTOR), 2);
    EXPECT_EQ(rasterOf(out), image);
}

TEST_F(TiffcropOptions, JpegCompressionColourModeAndQuality)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "the output");
    const std::string colour = files.image(grid(16, 16, 3), {}, "rgb.tif");
    converted({"-c", "jpeg"}, colour, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_YCBCR);
    const size_t best = storedSize(out);
    converted({"-c", "jpeg:10"}, colour, out);
    EXPECT_LT(storedSize(out), best);
    for (const char *mode : {"jpeg:rgb", "jpeg:raw", "jpeg:raw:30"})
    {
        converted({"-c", mode}, colour, out);
        EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB) << mode;
    }
    /* A quality above 100 is accepted.
     * TODO(maintainer): cite the issue number once filed. */
    converted({"-c", "jpeg:2147483647"}, colour, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
}

TEST_F(TiffcropOptions, FaxCompressionAndItsOptions)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "the output");
    const std::string bilevel =
        files.image(grid(16, 4, 1, 1), {}, "bilevel.tif");
    struct Case
    {
        const char *option;
        uint32_t options;
    };
    for (const Case &c :
         {Case{"g3", 0}, Case{"g3:1d", 0}, Case{"g3:2d", 1}, Case{"g3:fill", 4},
          Case{"g3:2d:fill", 5}, Case{"g3:2d:1d", 0}})
    {
        converted({"-c", c.option}, bilevel, out);
        EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_CCITTFAX3)
            << c.option;
        EXPECT_EQ(longTag(out, TIFFTAG_GROUP3OPTIONS), c.options) << c.option;
        EXPECT_EQ(rasterOf(out), grid(16, 4, 1, 1)) << c.option;
    }
    converted({"-c", "g4"}, bilevel, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_COMPRESSION), COMPRESSION_CCITTFAX4);
    EXPECT_EQ(rasterOf(out), grid(16, 4, 1, 1));
}

/* ------------------------------ -f -p ------------------------------ */

TEST_F(TiffcropOptions, FillOrderIsThatAsked)
{
    converted({}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_FILLORDER), 0xFFFF);
    converted({"-f", "lsb2msb"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(rasterOf(out), image);
    converted({"-f", "msb2lsb"}, in, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_FILLORDER), FILLORDER_MSB2LSB);
    EXPECT_EQ(rasterOf(out), image);
}

TEST_F(TiffcropOptions, PlanarConfigurationIsThatAsked)
{
    const Raster colour = grid(8, 6, 3);
    toolsamples::Layout planes;
    planes.planar = PLANARCONFIG_SEPARATE;
    const std::string contig = files.image(colour, {}, "contig.tif");
    const std::string separate = files.image(colour, planes, "separate.tif");
    converted({"-p", "separate"}, contig, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_SEPARATE);
    EXPECT_EQ(rasterOf(out), colour);
    converted({"-p", "contig"}, separate, out);
    EXPECT_EQ(shortTag(out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
    EXPECT_EQ(rasterOf(out), colour);
}

/* ------------------------- -r -s -t -w -l ------------------------- */

/* -r is used where the input is tiled, so that nothing takes its place. */
TEST_F(TiffcropOptions, RowsPerStripOfATiledInputIsThatAsked)
{
    toolsamples::Layout tiles;
    tiles.tileWidth = 16;
    tiles.tileLength = 16;
    const std::string tiled = files.image(image, tiles, "tiled.tif");
    struct Case
    {
        const char *rows;
        uint32_t expected;
    };
    /* 0 is the library's choice for so small an image, the whole of it; -1
     * and 4294967295 are the whole image. */
    for (const Case &c :
         {Case{"2", 2}, Case{"0", 6}, Case{"-1", 6}, Case{"4294967295", 6}})
    {
        converted({"-s", "-r", c.rows}, tiled, out);
        EXPECT_EQ(longTag(out, TIFFTAG_ROWSPERSTRIP), c.expected) << c.rows;
        EXPECT_EQ(rasterOf(out), image) << c.rows;
    }
}

/* Reading a stripped input stores its own number of rows where -r had put
 * one, so that the option has no effect on it.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropOptions, RowsPerStripIsIgnoredForAStrippedInput)
{
    toolsamples::Layout strips;
    strips.rowsPerStrip = 3;
    const std::string three = files.image(image, strips, "three.tif");
    for (const char *rows : {"2", "6", "-1"})
    {
        converted({"-r", rows}, three, out);
        EXPECT_EQ(longTag(out, TIFFTAG_ROWSPERSTRIP), 3U) << rows;
        EXPECT_EQ(rasterOf(out), image) << rows;
    }
}

TEST_F(TiffcropOptions, TilesAndTheirSizeAreThoseAsked)
{
    struct Case
    {
        std::vector<std::string> options;
        uint32_t width;
        uint32_t length;
    };
    /* -w and -l ask for tiles themselves; a size not given is the
     * library's. */
    for (const Case &c :
         {Case{{"-t"}, 256, 256}, Case{{"-w", "32"}, 32, 256},
          Case{{"-l", "32"}, 256, 32}, Case{{"-w", "32", "-l", "16"}, 32, 16},
          Case{{"-t", "-w", "0", "-l", "0"}, 256, 256}})
    {
        converted(c.options, in, out);
        EXPECT_EQ(longTag(out, TIFFTAG_TILEWIDTH), c.width) << c.options[0];
        EXPECT_EQ(longTag(out, TIFFTAG_TILELENGTH), c.length) << c.options[0];
        EXPECT_EQ(rasterOf(out), image) << c.options[0];
    }
}

TEST_F(TiffcropOptions, StripsAreThoseAskedForATiledInput)
{
    toolsamples::Layout tiles;
    tiles.tileWidth = 16;
    tiles.tileLength = 16;
    const std::string tiled = files.image(image, tiles, "tiled.tif");
    converted({}, tiled, out);
    EXPECT_EQ(longTag(out, TIFFTAG_TILEWIDTH), 16U);
    converted({"-s"}, tiled, out);
    EXPECT_EQ(longTag(out, TIFFTAG_TILEWIDTH), 0U);
    EXPECT_NE(longTag(out, TIFFTAG_ROWSPERSTRIP), 0U);
    EXPECT_EQ(rasterOf(out), image);
}

/* The last of -s, -t, -w and -l decides between strips and tiles. */
TEST_F(TiffcropOptions, TheLastOfStripsAndTilesDecides)
{
    converted({"-w", "32", "-l", "16", "-s"}, in, out);
    EXPECT_EQ(longTag(out, TIFFTAG_TILEWIDTH), 0U);
    converted({"-s", "-w", "32", "-l", "16"}, in, out);
    EXPECT_EQ(longTag(out, TIFFTAG_TILEWIDTH), 32U);
}

/* ------------------------------ -e ------------------------------ */

/* Two regions of 2 by 2 pixels: the export mode decides how many files and
 * how many images in each file there are.  Only the first letter is read,
 * whatever its case. */
TEST_F(TiffcropOptions, ExportModes)
{
    const std::string second = files.other("out-002.tif");
    const std::string first = files.other("out-001.tif");
    struct Case
    {
        const char *mode;
        const char *plain;
        const char *one;
        const char *two;
    };
    for (const Case &c :
         {Case{"c", "2x4", "", ""}, Case{"combined", "2x4", "", ""},
          Case{"D", "2x2 2x2", "", ""}, Case{"image", "", "2x4", ""},
          Case{"multiple", "", "2x2 2x2", ""},
          Case{"separate", "", "2x2", "2x2"}})
    {
        (void)std::remove(out.c_str());
        (void)std::remove(first.c_str());
        (void)std::remove(second.c_str());
        converted({"-z", "1,1,2,2:1,3,2,4", "-e", c.mode}, in, out);
        EXPECT_EQ(sizes(out), c.plain) << c.mode;
        EXPECT_EQ(sizes(first), c.one) << c.mode;
        EXPECT_EQ(sizes(second), c.two) << c.mode;
    }
}

/* ------------------------------ -E ------------------------------ */

TEST_F(TiffcropOptions, EdgeFromWhichZonesAreCounted)
{
    struct Case
    {
        const char *edge;
        Raster expected;
    };
    for (const Case &c : {Case{"top", toolsamples::crop(image, 0, 0, 8, 3)},
                          Case{"Bottom", toolsamples::crop(image, 0, 3, 8, 3)},
                          Case{"l", toolsamples::crop(image, 0, 0, 4, 6)},
                          Case{"right", toolsamples::crop(image, 4, 0, 4, 6)}})
    {
        converted({"-E", c.edge, "-Z", "1:2"}, in, out);
        EXPECT_EQ(rasterOf(out), c.expected) << c.edge;
    }
}

/* -------------------------- -F -R -I --------------------------- */

TEST_F(TiffcropOptions, Mirroring)
{
    struct Case
    {
        const char *way;
        Raster expected;
    };
    for (const Case &c :
         {Case{"h", toolsamples::mirrorHorizontally(image)},
          Case{"horizontal", toolsamples::mirrorHorizontally(image)},
          Case{"V", toolsamples::mirrorVertically(image)},
          Case{"both", toolsamples::rotate(image, 180)}})
    {
        converted({"-F", c.way}, in, out);
        EXPECT_EQ(rasterOf(out), c.expected) << c.way;
    }
}

TEST_F(TiffcropOptions, Rotation)
{
    for (const int degrees : {90, 180, 270})
    {
        converted({"-R", std::to_string(degrees)}, in, out);
        EXPECT_EQ(rasterOf(out), toolsamples::rotate(image, degrees))
            << degrees;
    }
}

/* The number is read with strtoul() and a base of 0: what follows it is not
 * looked at.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropOptions, RotationWithTrailingTextAndOtherBases)
{
    converted({"-R", "90x"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::rotate(image, 90));
    converted({"-R", "0x5A"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::rotate(image, 90));
}

TEST_F(TiffcropOptions, Inversion)
{
    const Raster inverted = toolsamples::invert(image);
    converted({"-I", "data"}, in, out);
    EXPECT_EQ(rasterOf(out), inverted);
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
    converted({"-I", "both"}, in, out);
    EXPECT_EQ(rasterOf(out), inverted);
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISWHITE);
    converted({"-I", "white"}, in, out);
    EXPECT_EQ(rasterOf(out), image);
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISWHITE);

    toolsamples::Layout white;
    white.photometric = PHOTOMETRIC_MINISWHITE;
    const std::string negative = files.image(image, white, "white.tif");
    converted({"-I", "black"}, negative, out);
    EXPECT_EQ(rasterOf(out), image);
    EXPECT_EQ(shortTag(out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISBLACK);
}

/* ---------------------------- -U -X -Y ---------------------------- */

/* At 72 pixels to the inch, 0.05 in is 3.6 pixels and 0.1 cm is 2.83, which
 * are cut to 3 and to 2 in any floating-point precision. */
TEST_F(TiffcropOptions, UnitsOfASelection)
{
    const std::string inches = files.image(image, resolved(), "res.tif");
    struct Case
    {
        std::vector<std::string> options;
        const char *expected;
    };
    for (const Case &c :
         {Case{{"-X", "3"}, "3x6"}, Case{{"-U", "px", "-X", "3"}, "3x6"},
          Case{{"-U", "in", "-X", "0.05"}, "3x6"},
          Case{{"-U", "cm", "-X", "0.1"}, "2x6"}})
    {
        converted(c.options, inches, out);
        EXPECT_EQ(sizes(out), c.expected) << c.options[1];
    }
}

TEST_F(TiffcropOptions, WidthAndLengthOfASelection)
{
    converted({"-X", "3"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 0, 0, 3, 6));
    converted({"-Y", "2"}, in, out);
    EXPECT_EQ(rasterOf(out), toolsamples::crop(image, 0, 0, 8, 2));
    /* More than the image is the whole image, also past 2^32. */
    for (const char *width : {"100", "1e30"})
    {
        converted({"-X", width}, in, out);
        EXPECT_EQ(rasterOf(out), image) << width;
    }
}

/* ----------------------------- -H -V ----------------------------- */

TEST_F(TiffcropOptions, OutputResolution)
{
    const std::string inches = files.image(image, resolved(), "res.tif");
    converted({"-H", "100"}, inches, out);
    EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 100.0F);
    EXPECT_EQ(realTag(out, TIFFTAG_YRESOLUTION), 72.0F);
    converted({"-V", "50"}, inches, out);
    EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 72.0F);
    EXPECT_EQ(realTag(out, TIFFTAG_YRESOLUTION), 50.0F);
    EXPECT_EQ(rasterOf(out), image);
}

/* A resolution of 1 or less is not used, and a negative margin of an output
 * page is taken as none; neither is refused.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropOptions, NegativeResolutionAndPageMarginAreAccepted)
{
    const std::string inches = files.image(image, resolved(), "res.tif");
    for (const char *option : {"-H", "-V", "-J", "-K"})
    {
        converted({option, "-5"}, inches, out);
        EXPECT_EQ(sizes(out), "8x6") << option;
        EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 72.0F) << option;
        EXPECT_EQ(realTag(out, TIFFTAG_YRESOLUTION), 72.0F) << option;
    }
}

/* --------------------------- -P -O -J -K --------------------------- */

/* The page sizes are those of an image of 100 by 150 pixels at 72 pixels to
 * the inch: a10 is 1.024 by 1.457 in, 73 by 104 pixels, and a9 1.457 by
 * 2.047 in, 104 by 147. */
class TiffcropPageOptions : public testing::Test
{
  protected:
    Files files;
    const std::string in = files.image(grid(100, 150), resolved());
    const std::string out = files.other("out.tif");
};

TEST_F(TiffcropPageOptions, PaperNamesInEitherCase)
{
    for (const char *name : {"a10", "A10"})
    {
        converted({"-P", name}, in, out);
        EXPECT_EQ(sizes(out), "73x104 27x104 73x46 27x46") << name;
    }
    converted({"-P", "a9"}, in, out);
    EXPECT_EQ(sizes(out), "100x147 100x3");
}

TEST_F(TiffcropPageOptions, PageSizeGivenAsWidthByLength)
{
    converted({"-P", "1x1"}, in, out);
    EXPECT_EQ(sizes(out), "72x72 28x72 72x72 28x72 72x6 28x6");
}

/* An empty name matches the last row of the paper table, and a page of no
 * size or a negative size is the size of the image; none is refused.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropPageOptions, EmptyAndNegativePageSizesAreAccepted)
{
    for (const char *size : {"", "-1x-1"})
    {
        converted({"-P", size}, in, out);
        EXPECT_EQ(sizes(out), "100x150") << size;
    }
}

TEST_F(TiffcropPageOptions, Orientation)
{
    converted({"-O", "portrait", "-P", "a10"}, in, out);
    EXPECT_EQ(sizes(out), "73x104 27x104 73x46 27x46");
    converted({"-O", "l", "-P", "a10"}, in, out);
    EXPECT_EQ(sizes(out), "100x73 100x73 100x4");
    /* Three pages are fewer than four. */
    converted({"-O", "Auto", "-P", "a10"}, in, out);
    EXPECT_EQ(sizes(out), "100x73 100x73 100x4");
}

/* A quarter of an inch is 18 pixels, taken from each side of the page. */
TEST_F(TiffcropPageOptions, MarginsOfAnOutputPage)
{
    converted({"-P", "1x1", "-J", "0.25"}, in, out);
    EXPECT_EQ(sizes(out), "36x72 36x72 28x72 36x72 36x72 28x72 36x6 36x6 28x6");
    converted({"-P", "1x1", "-K", "0.25"}, in, out);
    EXPECT_EQ(sizes(out),
              "72x36 28x36 72x36 28x36 72x36 28x36 72x36 28x36 72x6 28x6");
}

/* ------------------------------ -S ------------------------------ */

TEST_F(TiffcropPageOptions, ColumnsAndRows)
{
    struct Case
    {
        const char *sections;
        const char *expected;
    };
    for (const Case &c :
         {Case{"2:1", "50x150 50x150"}, Case{"2", "50x75 50x75 50x75 50x75"},
          Case{"2,3", "50x50 50x50 50x50 50x50 50x50 50x50"}})
    {
        converted({"-S", c.sections}, in, out);
        EXPECT_EQ(sizes(out), c.expected) << c.sections;
    }
}

/* 32 sections are the most.  Where the image does not divide into that
 * number the number of rows or columns is changed, with a message. */
TEST_F(TiffcropPageOptions, TheLargestNumberOfSections)
{
    EXPECT_EQ(converted({"-S", "4:8"}, in, out), "");
    EXPECT_EQ(tiffcroptool::images(out), 32U);
    EXPECT_EQ(sizes(out).substr(0, 5), "25x19");
    const std::string warnings = converted({"-S", "1:32"}, in, out);
    EXPECT_EQ(warnings,
              tiffcroptool::said("computeOutputPixelOffsets",
                                 "Number of user input section rows down (32) "
                                 "was changed to (30)"));
    EXPECT_EQ(tiffcroptool::images(out), 30U);
}

/* ------------------------------ -D ------------------------------ */

TEST_F(TiffcropOptions, DebugLevelReportsTheImageRead)
{
    EXPECT_EQ(converted({"-D", "debug:1"}, in, out),
              "main: Reading image    1 of    1 total pages..\n");
    EXPECT_EQ(converted({"-D", "debug:0"}, in, out), "");
}

/* The files are named by the stem, the number of the image and the format;
 * the text of the dumps is pinned with the reading and writing. */
TEST_F(TiffcropOptions, DumpFilesAreNamedByStemAndFormat)
{
    const std::string read = files.other("dump-read-001.txt");
    const std::string written = files.other("dump-write-001.txt");
    const std::string readRaw = files.other("dump-read-001.raw");
    const std::string stem = files.other("dump");
    const std::string notice =
        tiffcroptool::said("", "Defaulting to dump level 1, no data.");
    EXPECT_EQ(converted({"-D", "format:txt,input:" + stem + ",output:" + stem},
                        in, out),
              notice);
    EXPECT_TRUE(fileExists(read));
    EXPECT_TRUE(fileExists(written));
    EXPECT_FALSE(fileExists(readRaw));
    /* '=' serves as ':', the words may be shortened to three letters and the
     * value of format is read in either case. */
    (void)converted({"-D", "for=RAW,inp=" + stem}, in, out);
    EXPECT_TRUE(fileExists(readRaw));
    EXPECT_EQ(sizes(out), "8x6");
}

/* A word which is none of those of the option is passed over, and so is a
 * dump format with no file to dump into.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropOptions, UnknownDumpWordIsAccepted)
{
    for (const char *value : {"nosuch:1", "", "format:txt", "level:5"})
    {
        EXPECT_EQ(converted({"-D", value}, in, out), "") << value;
        EXPECT_EQ(sizes(out), "8x6") << value;
    }
}

} // namespace
