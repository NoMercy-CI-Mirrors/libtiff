/*
 * Black-box tests of the comparison of image data by tiffcmp.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffcmp.h"

using tiffcmptool::Bytes;
using tiffcmptool::differs;
using tiffcmptool::Image;
using tiffcmptool::imageBytes;
using tiffcmptool::le16;
using tiffcmptool::le32;
using tiffcmptool::leFloat;
using tiffcmptool::Pair;
using tiffcmptool::reports;
using tiffcmptool::says;
using tiffcmptool::shortEntry;

namespace
{

/* An image of @p width by 1 pixels. */
Image row(uint32_t width, uint16_t bits, const Bytes &data, uint16_t format = 0,
          uint16_t samples = 1)
{
    Image image;
    image.width = width;
    image.length = 1;
    image.bits = bits;
    image.samples = samples;
    image.photometric = samples == 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK;
    image.format = format;
    image.data = data;
    return image;
}

/* A 4 x 2 RGB image, zero except where @p data says otherwise. */
Image rgb(uint16_t planar, const Bytes &data = Bytes(24))
{
    Image image;
    image.samples = 3;
    image.photometric = PHOTOMETRIC_RGB;
    image.planar = planar;
    image.data = data;
    return image;
}

Bytes bytesWith(size_t size, size_t at, uint8_t value)
{
    Bytes data(size);
    data[at] = value;
    return data;
}

} // namespace

TEST(TiffcmpData, EightBitSamplesAreNamed)
{
    Bytes data(24);
    data[4] = 0x0a;  /* row 0, pixel 1, sample 1 */
    data[23] = 0xff; /* row 1, pixel 3, sample 2 */
    Pair files;
    files.write({rgb(PLANARCONFIG_CONTIG)}, {rgb(PLANARCONFIG_CONTIG, data)});
    EXPECT_TRUE(says(files.run(), 1, differs(0, 1, 1, "00", "0a")));
    EXPECT_TRUE(
        says(files.run({"-l"}), 1,
             differs(0, 1, 1, "00", "0a") + differs(1, 3, 2, "00", "ff")));
}

/* With 16 and 32 bits, the samples of a contiguous image are all reported
 * as sample 0.
 * See issue #1322. */
TEST(TiffcmpData, WideContiguousSamplesAreAllCalledSampleZero)
{
    Pair files;
    files.write({row(2, 16, le16({0, 0, 0, 0, 0, 0}), 0, 3)},
                {row(2, 16, le16({0, 0, 1, 0, 0, 0x1234}), 0, 3)});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 0, 0, "0000", "0001") +
                         differs(0, 1, 0, "0000", "1234")));
    files.write({row(1, 32, le32({0, 0, 0}), 0, 3)},
                {row(1, 32, le32({0, 0, 0x89abcdef}), 0, 3)});
    EXPECT_TRUE(says(files.run(), 1, differs(0, 0, 0, "00000000", "89abcdef")));
    files.write({row(1, 32, leFloat({0, 0, 0}), SAMPLEFORMAT_IEEEFP, 3)},
                {row(1, 32, leFloat({0, 0, 7}), SAMPLEFORMAT_IEEEFP, 3)});
    EXPECT_TRUE(says(files.run(), 1, differs(0, 0, 0, "0", "7")));
}

/* Signed values are printed as their bits. */
TEST(TiffcmpData, SignedSamples)
{
    Pair files;
    files.write({row(2, 8, {0, 0}, SAMPLEFORMAT_INT)},
                {row(2, 8, {0xff, 0x80}, SAMPLEFORMAT_INT)});
    EXPECT_TRUE(
        says(files.run({"-l"}), 1,
             differs(0, 0, 0, "00", "ff") + differs(0, 1, 0, "00", "80")));
    files.write({row(2, 16, le16({0, 0}), SAMPLEFORMAT_INT)},
                {row(2, 16, le16({0xffff, 0x8000}), SAMPLEFORMAT_INT)});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 0, 0, "0000", "ffff") +
                         differs(0, 1, 0, "0000", "8000")));
    files.write({row(2, 32, le32({1, 2}), SAMPLEFORMAT_INT)},
                {row(2, 32, le32({1, 0xffffffffU}), SAMPLEFORMAT_INT)});
    EXPECT_TRUE(says(files.run(), 1, differs(0, 1, 0, "00000002", "ffffffff")));
    files.write({row(2, 32, le32({1, 2}), SAMPLEFORMAT_INT)},
                {row(2, 32, le32({1, 2}), SAMPLEFORMAT_INT)});
    EXPECT_TRUE(says(files.run(), 0));
}

/* Floats are compared by their bits and printed with %g, so samples which
 * print the same can be listed. */
TEST(TiffcmpData, FloatBitPatterns)
{
    Pair files;
    files.write(
        {row(4, 32, le32({0x7fc00000, 0, 0x3f800000, 0x7f800000}),
             SAMPLEFORMAT_IEEEFP)},
        {row(4, 32, le32({0x7fc00001, 0x80000000, 0x3f800001, 0xff800000}),
             SAMPLEFORMAT_IEEEFP)});
    const std::vector<std::string> lines = {
        differs(0, 0, 0, "nan", "nan"), differs(0, 1, 0, "0", "-0"),
        differs(0, 2, 0, "1", "1"), differs(0, 3, 0, "inf", "-inf")};
    EXPECT_TRUE(says(files.run(), 1, lines[0]));
    EXPECT_TRUE(
        says(files.run({"-l"}), 1, lines[0] + lines[1] + lines[2] + lines[3]));
    EXPECT_TRUE(says(files.run({"-z", "2"}), 1, lines[0] + lines[1]));
}

/* With fewer than 8 bits a differing byte is examined once for every pixel
 * it holds, each time numbering its pixels from that one, so a difference
 * is listed again under pixel numbers which are not its own.
 * See issue #1322. */
TEST(TiffcmpData, PackedDifferencesAreRepeatedUnderOtherPixels)
{
    Pair files;
    /* Only pixel 0 of 8 differs. */
    files.write({row(8, 1, {0})}, {row(8, 1, {0x80})});
    std::string all;
    for (unsigned pixel = 0; pixel < 8; pixel++)
    {
        all += differs(0, pixel, 0, "0", "1");
    }
    EXPECT_TRUE(says(files.run({"-l"}), 1, all));
    EXPECT_TRUE(says(files.run(), 1, differs(0, 0, 0, "0", "1")));
    /* Only pixel 1 of 4 differs. */
    files.write({row(4, 4, {0, 0})}, {row(4, 4, {0x0a, 0})});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 1, 0, "0", "a") + differs(0, 2, 0, "0", "a")));
    files.write({row(4, 2, {0})}, {row(4, 2, {0x30})});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 1, 0, "0", "3") + differs(0, 2, 0, "0", "3") +
                         differs(0, 3, 0, "0", "3")));
}

/* A difference in the last pixel of a byte is listed once, and one past the
 * image's width, in the padding, not at all, though the files differ. */
TEST(TiffcmpData, PackedDifferenceAtTheEndAndInThePadding)
{
    Pair files;
    files.write({row(8, 1, {0})}, {row(8, 1, {0x01})});
    EXPECT_TRUE(says(files.run({"-l"}), 1, differs(0, 7, 0, "0", "1")));
    files.write({row(4, 2, {0})}, {row(4, 2, {0x01})});
    EXPECT_TRUE(says(files.run({"-l"}), 1, differs(0, 3, 0, "0", "1")));
    /* Three pixels of one bit: the byte's other bits are padding.  The
     * result is that of identical files. */
    files.write({row(3, 1, {0})}, {row(3, 1, {0x01})});
    EXPECT_TRUE(says(files.run({"-l"}), 0));
}

/* Separate planes are compared plane by plane, and the sample is that of
 * the plane, whatever the width of a sample. */
TEST(TiffcmpData, SeparatePlanes)
{
    Bytes data(24);
    data[8 + 5] = 2; /* plane 1, row 1, pixel 1 */
    data[16] = 3;    /* plane 2, row 0, pixel 0 */
    Pair files;
    files.write({rgb(PLANARCONFIG_SEPARATE)},
                {rgb(PLANARCONFIG_SEPARATE, data)});
    EXPECT_TRUE(says(files.run(), 1, differs(1, 1, 1, "00", "02")));
    EXPECT_TRUE(
        says(files.run({"-l"}), 1,
             differs(1, 1, 1, "00", "02") + differs(0, 0, 2, "00", "03")));

    const struct
    {
        uint16_t bits;
        uint16_t format;
        Bytes second;
        std::string line;
    } cases[] = {
        {16, 0, le16({0, 0, 0, 0x0102, 0, 0}),
         differs(0, 1, 1, "0000", "0102")},
        {32, 0, le32({0, 0, 0, 5, 0, 0}),
         differs(0, 1, 1, "00000000", "00000005")},
        {32, SAMPLEFORMAT_IEEEFP, leFloat({0, 0, 0, 2.5F, 0, 0}),
         differs(0, 1, 1, "0", "2.5")},
    };
    for (const auto &c : cases)
    {
        Image second = row(2, c.bits, c.second, c.format, 3);
        second.planar = PLANARCONFIG_SEPARATE;
        Image first = second;
        first.data = Bytes(imageBytes(first));
        files.write({first}, {second});
        EXPECT_TRUE(says(files.run({"-l"}), 1, c.line)) << c.bits;
    }
    Image bit = row(8, 1, {0, 0x01, 0}, 0, 3);
    bit.planar = PLANARCONFIG_SEPARATE;
    Image none = bit;
    none.data = Bytes(3);
    files.write({none}, {bit});
    EXPECT_TRUE(says(files.run({"-l"}), 1, differs(0, 7, 1, "0", "1")));
    /* Packed planes repeat their differences as contiguous rows do. */
    Image two = row(4, 2, {0, 0x30, 0}, 0, 3);
    two.planar = PLANARCONFIG_SEPARATE;
    none = two;
    none.data = Bytes(3);
    files.write({none}, {two});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 1, 1, "0", "3") + differs(0, 2, 1, "0", "3") +
                         differs(0, 3, 1, "0", "3")));
    Image four = row(4, 4, {0, 0, 0x0a, 0, 0, 0}, 0, 3);
    four.planar = PLANARCONFIG_SEPARATE;
    none = four;
    none.data = Bytes(6);
    files.write({none}, {four});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 1, 1, "0", "a") + differs(0, 2, 1, "0", "a")));
}

/* Files whose planar configurations differ are compared with -t, 8-bit
 * samples by sample; the values are printed first file first. */
TEST(TiffcmpData, MixedPlanarConfiguration)
{
    Bytes plane(24);
    plane[16 + 5] = 9; /* plane 2, row 1, pixel 1 */
    Pair files;
    files.write({rgb(PLANARCONFIG_CONTIG)},
                {rgb(PLANARCONFIG_SEPARATE, plane)});
    EXPECT_TRUE(says(files.run({"-l"}), 1, "PlanarConfiguration: 1 2\n"));
    EXPECT_TRUE(
        says(files.run({"-t", "-l"}), 1,
             "PlanarConfiguration: 1 2\n" + differs(1, 1, 2, "00", "09")));
    files.write({rgb(PLANARCONFIG_SEPARATE, plane)},
                {rgb(PLANARCONFIG_CONTIG)});
    EXPECT_TRUE(
        says(files.run({"-t"}), 1,
             "PlanarConfiguration: 2 1\n" + differs(1, 1, 2, "09", "00")));
    /* Equal data: the tag is the only difference. */
    files.write({rgb(PLANARCONFIG_CONTIG)}, {rgb(PLANARCONFIG_SEPARATE)});
    EXPECT_TRUE(says(files.run({"-t"}), 1, "PlanarConfiguration: 1 2\n"));
    files.write({rgb(PLANARCONFIG_SEPARATE)}, {rgb(PLANARCONFIG_CONTIG)});
    EXPECT_TRUE(says(files.run({"-t"}), 1, "PlanarConfiguration: 2 1\n"));
}

/* With one sample of more than 8 bits, only the first width bytes of each
 * row of the two layouts are compared.
 * See issue #1322. */
TEST(TiffcmpData, MixedPlanarSixteenBitComparesHalfOfEachRow)
{
    Image contig = row(4, 16, le16({0, 0, 0, 0}));
    Image separate = row(4, 16, le16({0, 0, 0, 5}));
    separate.planar = PLANARCONFIG_SEPARATE;
    Pair files;
    files.write({contig}, {separate});
    EXPECT_TRUE(says(files.run({"-t", "-l"}), 1, "PlanarConfiguration: 1 2\n"));
    /* Both bytes of pixel 1 differ, whatever the host's byte order: they
     * are the third and fourth of the row, printed as pixels 2 and 3. */
    separate.data = le16({0, 0x0505, 0, 0});
    files.write({contig}, {separate});
    EXPECT_TRUE(says(files.run({"-t", "-l"}), 1,
                     "PlanarConfiguration: 1 2\n" +
                         differs(0, 2, 0, "00", "05") +
                         differs(0, 3, 0, "00", "05")));
}

TEST(TiffcmpData, MixedPlanarRefusals)
{
    Pair files;
    Image contig = rgb(PLANARCONFIG_CONTIG, {});
    contig.bits = 16;
    Image separate = rgb(PLANARCONFIG_SEPARATE, {});
    separate.bits = 16;
    files.write({contig}, {separate});
    EXPECT_TRUE(says(files.run({"-t"}), 2, "PlanarConfiguration: 1 2\n",
                     "Can't handle different planar configuration w/ "
                     "different bits/sample\n"));
    /* Fewer than 8 bits: the rows are shorter than the image is wide. */
    Image bit;
    bit.width = 16;
    bit.bits = 1;
    Image bitSeparate = bit;
    bitSeparate.planar = PLANARCONFIG_SEPARATE;
    files.write({bit}, {bitSeparate});
    EXPECT_TRUE(says(files.run({"-t"}), 2, "PlanarConfiguration: 1 2\n",
                     "Inconsistent scanline size for mixed planar "
                     "configuration\n"));
    files.write({bitSeparate}, {bit});
    EXPECT_TRUE(says(files.run({"-t"}), 2, "PlanarConfiguration: 2 1\n",
                     "Inconsistent scanline size for mixed planar "
                     "configuration\n"));
    /* A subsampled contiguous row is shorter than its samples. */
    Image packed = rgb(PLANARCONFIG_CONTIG, Bytes(12));
    packed.photometric = PHOTOMETRIC_YCBCR;
    packed.entries = {shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {2, 2})};
    Image planes = rgb(PLANARCONFIG_SEPARATE);
    planes.photometric = PHOTOMETRIC_YCBCR;
    planes.entries = {shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1})};
    files.write({packed}, {planes});
    EXPECT_TRUE(says(files.run({"-t"}), 2, "PlanarConfiguration: 1 2\n",
                     "Inconsistent scanline size for mixed planar "
                     "configuration\n"));
}

/* Depths and formats which are not compared.  Rows which are equal byte for
 * byte give no error. */
TEST(TiffcmpData, UnsupportedDepthsAndFormats)
{
    const struct
    {
        uint16_t bits;
        uint16_t format;
        const char *message;
    } cases[] = {
        {3, 0, "Bit depth 3 is not supported.\n"},
        {6, 0, "Bit depth 6 is not supported.\n"},
        {12, 0, "Bit depth 12 is not supported.\n"},
        {24, 0, "Bit depth 24 is not supported.\n"},
        {64, 0, "Bit depth 64 is not supported.\n"},
        {64, SAMPLEFORMAT_IEEEFP, "Bit depth 64 is not supported.\n"},
        {32, SAMPLEFORMAT_VOID, "Sample format 4 is not supported.\n"},
        {32, SAMPLEFORMAT_COMPLEXINT, "Sample format 5 is not supported.\n"},
    };
    for (const auto &c : cases)
    {
        for (const uint16_t planar :
             {PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE})
        {
            Image first = rgb(planar, {});
            first.bits = c.bits;
            first.format = c.format;
            Image second = first;
            second.data = Bytes(imageBytes(second), 1);
            Pair files;
            files.write({first}, {first});
            EXPECT_TRUE(says(files.run(), 0)) << c.bits << " " << c.format;
            files.write({first}, {second});
            EXPECT_TRUE(says(files.run(), 2, "", c.message))
                << c.bits << " " << c.format << " " << planar;
            EXPECT_TRUE(says(files.run({"-l"}), 2, "", c.message));
        }
    }
}

/* tiffcmp reads scanlines, which a tiled image does not have, so it reports
 * a tiled file as ending at once, even when it is compared with itself.
 * The status is that of a difference, not of an error.
 * See issue #1322. */
TEST(TiffcmpData, IdenticalTiledFilesAreReportedDifferent)
{
    Image tiled;
    tiled.width = 16;
    tiled.length = 16;
    tiled.tiled = true;
    Pair files;
    files.write({tiled}, {tiled});
    EXPECT_TRUE(reports(files.run(), 1, files.a + ": EOF at scanline 0\n",
                        "Can not read scanlines from a tiled image"));
    EXPECT_TRUE(reports(files.run({"-l"}), 1, files.a + ": EOF at scanline 0\n",
                        "Can not read scanlines from a tiled image"));
}

TEST(TiffcmpData, TiledAgainstStrips)
{
    Image tiled;
    tiled.width = 16;
    tiled.length = 16;
    tiled.tiled = true;
    Image strips = tiled;
    strips.tiled = false;
    Pair files;
    files.write({tiled}, {strips});
    const std::string onlyB =
        "RowsPerStrip tag appears only in " + files.b + "\n";
    EXPECT_TRUE(says(files.run(), 1, onlyB));
    EXPECT_TRUE(reports(files.run({"-t"}), 1,
                        onlyB + files.a + ": EOF at scanline 0\n",
                        "Can not read scanlines from a tiled image"));
    files.write({strips}, {tiled});
    const std::string onlyA =
        "RowsPerStrip tag appears only in " + files.a + "\n";
    EXPECT_TRUE(says(files.run(), 1, onlyA));
    EXPECT_TRUE(reports(files.run({"-t"}), 1,
                        onlyA + files.b + ": EOF at scanline 0\n",
                        "Can not read scanlines from a tiled image"));
}

/* A scanline which cannot be read is reported as the end of its file, and
 * the status is 1, as for a difference.
 * See issue #1322. */
TEST(TiffcmpData, ReadErrorInContiguousFiles)
{
    Image good;
    good.rowsPerStrip = 1;
    Image bad = good;
    bad.badStrip = 1;
    Pair files;
    files.write({bad}, {good});
    EXPECT_TRUE(reports(files.run(), 1, files.a + ": EOF at scanline 1\n",
                        "Read error"));
    files.write({good}, {bad});
    EXPECT_TRUE(reports(files.run(), 1, files.b + ": EOF at scanline 1\n",
                        "Read error"));
    /* The first file is read first. */
    files.write({bad}, {bad});
    EXPECT_TRUE(reports(files.run(), 1, files.a + ": EOF at scanline 1\n",
                        "Read error"));
    /* A difference before the error ends the run unless -l is given. */
    Image differing = bad;
    differing.data = bytesWith(8, 0, 1);
    files.write({good}, {differing});
    EXPECT_TRUE(says(files.run(), 1, differs(0, 0, 0, "00", "01")));
    EXPECT_TRUE(reports(files.run({"-l"}), 1,
                        differs(0, 0, 0, "00", "01") + files.b +
                            ": EOF at scanline 1\n",
                        "Read error"));
}

TEST(TiffcmpData, ReadErrorInSeparateFiles)
{
    const Image good = rgb(PLANARCONFIG_SEPARATE);
    Image bad = good;
    bad.badStrip = 1;
    Pair files;
    files.write({bad}, {good});
    EXPECT_TRUE(reports(files.run(), 1,
                        files.a + ": EOF at scanline 0, sample 1\n",
                        "Read error"));
    files.write({good}, {bad});
    EXPECT_TRUE(reports(files.run(), 1,
                        files.b + ": EOF at scanline 0, sample 1\n",
                        "Read error"));
}

TEST(TiffcmpData, ReadErrorWithMixedPlanarConfigurations)
{
    Image contig = rgb(PLANARCONFIG_CONTIG);
    Image separate = rgb(PLANARCONFIG_SEPARATE);
    Image badContig = contig;
    badContig.badStrip = 0;
    Image badSeparate = separate;
    badSeparate.badStrip = 2;
    const struct
    {
        Image first;
        Image second;
        bool inFirst;
        const char *where;
    } cases[] = {
        {badContig, separate, true, ": EOF at scanline 0\n"},
        {contig, badSeparate, false, ": EOF at scanline 0, sample 2\n"},
        {badSeparate, contig, true, ": EOF at scanline 0, sample 2\n"},
        {separate, badContig, false, ": EOF at scanline 0\n"},
    };
    for (const auto &c : cases)
    {
        Pair files;
        files.write({c.first}, {c.second});
        const std::string planar =
            c.first.planar == PLANARCONFIG_CONTIG ? "1 2" : "2 1";
        EXPECT_TRUE(reports(files.run({"-t"}), 1,
                            "PlanarConfiguration: " + planar + "\n" +
                                (c.inFirst ? files.a : files.b) + c.where,
                            "Read error"))
            << c.where;
    }
}
