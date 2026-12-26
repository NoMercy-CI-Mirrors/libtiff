/*
 * Black-box tests of the comparison of directory tags by tiffcmp.
 *
 * Without -t, tiffcmp prints the first differing tag and does not compare
 * the image data; with -t it prints every differing tag and then compares
 * the data.  The second file of most tests also differs in its data, which
 * shows whether the data were compared.
 */

#include <cstdint>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffcmp.h"

using tiffcmptool::asciiEntry;
using tiffcmptool::differs;
using tiffcmptool::Entry;
using tiffcmptool::Image;
using tiffcmptool::longEntry;
using tiffcmptool::Pair;
using tiffcmptool::rationalEntry;
using tiffcmptool::reports;
using tiffcmptool::says;
using tiffcmptool::shortEntry;

namespace
{

/* A tag which the image of Image() lacks, two values for it and the line
 * printed when the files hold one each. */
struct Tag
{
    const char *name;
    Entry first;
    Entry second;
    const char *line;
    /* The tags named when one file only holds this one; empty means this
     * one.  The library keeps the X and Y values of a resolution, and of a
     * position, in one field, so either tag brings the other with it. */
    /* The {} initializer prevents -Wmissing-field-initializers
     * warnings when Tag is aggregate-initialized without it. */
    /* NOLINTBEGIN(readability-redundant-member-init) */
    std::vector<std::string> alone{};
    /* NOLINTEND(readability-redundant-member-init) */
};

/* The lines which say that @p file alone holds @p tag: the first of them,
 * printed without -t, and all of them. */
std::pair<std::string, std::string> aloneLines(const Tag &tag,
                                               const std::string &file)
{
    const std::vector<std::string> names =
        tag.alone.empty() ? std::vector<std::string>{tag.name} : tag.alone;
    std::string all;
    for (const std::string &name : names)
    {
        all.append(name).append(" tag appears only in ").append(file);
        all += '\n';
    }
    return {all.substr(0, all.find('\n') + 1), all};
}

void PrintTo(const Tag &tag, std::ostream *out) { *out << tag.name; }

std::vector<Tag> addedTags()
{
    const std::vector<std::string> resolution = {"XResolution", "YResolution"};
    const std::vector<std::string> position = {"XPosition", "YPosition"};
    return {
        {"SubFileType", longEntry(TIFFTAG_SUBFILETYPE, {1}),
         longEntry(TIFFTAG_SUBFILETYPE, {2}), "SubFileType: 1 2\n"},
        {"Thresholding", shortEntry(TIFFTAG_THRESHHOLDING, {1}),
         shortEntry(TIFFTAG_THRESHHOLDING, {2}), "Thresholding: 1 2\n"},
        {"FillOrder", shortEntry(TIFFTAG_FILLORDER, {1}),
         shortEntry(TIFFTAG_FILLORDER, {2}), "FillOrder: 1 2\n"},
        {"Orientation", shortEntry(TIFFTAG_ORIENTATION, {1}),
         shortEntry(TIFFTAG_ORIENTATION, {3}), "Orientation: 1 3\n"},
        {"MinSampleValue", shortEntry(TIFFTAG_MINSAMPLEVALUE, {0}),
         shortEntry(TIFFTAG_MINSAMPLEVALUE, {1}), "MinSampleValue: 0 1\n"},
        {"MaxSampleValue", shortEntry(TIFFTAG_MAXSAMPLEVALUE, {255}),
         shortEntry(TIFFTAG_MAXSAMPLEVALUE, {254}),
         "MaxSampleValue: 255 254\n"},
        {"SampleFormat", shortEntry(TIFFTAG_SAMPLEFORMAT, {1}),
         shortEntry(TIFFTAG_SAMPLEFORMAT, {2}), "SampleFormat: 1 2\n"},
        {"XResolution", rationalEntry(TIFFTAG_XRESOLUTION, 72),
         rationalEntry(TIFFTAG_XRESOLUTION, 145, 2), "XResolution: 72 72.5\n",
         resolution},
        {"YResolution", rationalEntry(TIFFTAG_YRESOLUTION, 300),
         rationalEntry(TIFFTAG_YRESOLUTION, 1000000),
         "YResolution: 300 1e+06\n", resolution},
        {"ResolutionUnit", shortEntry(TIFFTAG_RESOLUTIONUNIT, {2}),
         shortEntry(TIFFTAG_RESOLUTIONUNIT, {3}), "ResolutionUnit: 2 3\n"},
        {"XPosition", rationalEntry(TIFFTAG_XPOSITION, 1),
         rationalEntry(TIFFTAG_XPOSITION, 1, 4), "XPosition: 1 0.25\n",
         position},
        {"YPosition", rationalEntry(TIFFTAG_YPOSITION, 2),
         rationalEntry(TIFFTAG_YPOSITION, 3), "YPosition: 2 3\n", position},
        {"PageNumber", shortEntry(TIFFTAG_PAGENUMBER, {1, 2}),
         shortEntry(TIFFTAG_PAGENUMBER, {1, 3}), "PageNumber: <1,2> <1,3>\n"},
        {"Artist", asciiEntry(TIFFTAG_ARTIST, "one"),
         asciiEntry(TIFFTAG_ARTIST, "One"), "Artist: \"one\" \"One\"\n"},
        {"ImageDescription", asciiEntry(TIFFTAG_IMAGEDESCRIPTION, "a \"b\""),
         asciiEntry(TIFFTAG_IMAGEDESCRIPTION, ""),
         "ImageDescription: \"a \"b\"\" \"\"\n"},
        {"Make", asciiEntry(TIFFTAG_MAKE, "m1"), asciiEntry(TIFFTAG_MAKE, "m2"),
         "Make: \"m1\" \"m2\"\n"},
        {"Model", asciiEntry(TIFFTAG_MODEL, "m1"),
         asciiEntry(TIFFTAG_MODEL, "m2"), "Model: \"m1\" \"m2\"\n"},
        {"Software", asciiEntry(TIFFTAG_SOFTWARE, "s"),
         asciiEntry(TIFFTAG_SOFTWARE, "s "), "Software: \"s\" \"s \"\n"},
        {"DateTime", asciiEntry(TIFFTAG_DATETIME, "2026:01:01 00:00:00"),
         asciiEntry(TIFFTAG_DATETIME, "2026:01:01 00:00:01"),
         "DateTime: \"2026:01:01 00:00:00\" \"2026:01:01 00:00:01\"\n"},
        {"HostComputer", asciiEntry(TIFFTAG_HOSTCOMPUTER, "h1"),
         asciiEntry(TIFFTAG_HOSTCOMPUTER, "h2"),
         "HostComputer: \"h1\" \"h2\"\n"},
        {"PageName", asciiEntry(TIFFTAG_PAGENAME, "p1"),
         asciiEntry(TIFFTAG_PAGENAME, "p2"), "PageName: \"p1\" \"p2\"\n"},
        {"DocumentName", asciiEntry(TIFFTAG_DOCUMENTNAME, "d1"),
         asciiEntry(TIFFTAG_DOCUMENTNAME, "d2"),
         "DocumentName: \"d1\" \"d2\"\n"},
    };
}

/* An image whose first sample differs from Image()'s in all its bits, so
 * that FillOrder does not change what is read. */
Image dataDiffers()
{
    Image image;
    image.data = {0xff, 0, 0, 0, 0, 0, 0, 0};
    return image;
}

/* The line for the difference between Image() and dataDiffers(). */
std::string dataLine() { return differs(0, 0, 0, "00", "ff"); }

class TiffcmpTag : public testing::TestWithParam<Tag>
{
};

} // namespace

TEST_P(TiffcmpTag, SameValueIsNoDifference)
{
    const Tag &tag = GetParam();
    Image image;
    image.entries = {tag.first};
    Pair files;
    files.write({image}, {image});
    EXPECT_TRUE(says(files.run(), 0));
    EXPECT_TRUE(says(files.run({"-t"}), 0));
}

TEST_P(TiffcmpTag, DifferentValuesArePrinted)
{
    const Tag &tag = GetParam();
    Image first;
    first.entries = {tag.first};
    Image second = dataDiffers();
    second.entries = {tag.second};
    Pair files;
    files.write({first}, {second});
    EXPECT_TRUE(says(files.run(), 1, tag.line));
    EXPECT_TRUE(says(files.run({"-t"}), 1, tag.line + dataLine()));
}

TEST_P(TiffcmpTag, PresentInTheFirstFileOnly)
{
    const Tag &tag = GetParam();
    Image first;
    first.entries = {tag.first};
    Pair files;
    files.write({first}, {dataDiffers()});
    const auto [line, all] = aloneLines(tag, files.a);
    EXPECT_TRUE(says(files.run(), 1, line));
    EXPECT_TRUE(says(files.run({"-t"}), 1, all + dataLine()));
}

TEST_P(TiffcmpTag, PresentInTheSecondFileOnly)
{
    const Tag &tag = GetParam();
    Image second = dataDiffers();
    second.entries = {tag.second};
    Pair files;
    files.write({Image()}, {second});
    const auto [line, all] = aloneLines(tag, files.b);
    EXPECT_TRUE(says(files.run(), 1, line));
    EXPECT_TRUE(says(files.run({"-t"}), 1, all + dataLine()));
}

INSTANTIATE_TEST_SUITE_P(Added, TiffcmpTag, testing::ValuesIn(addedTags()),
                         [](const testing::TestParamInfo<Tag> &info)
                         { return std::string(info.param.name); });

/* BitsPerSample, SamplesPerPixel and ImageWidth are compared before the
 * other tags, and a difference in one of them ends the run, -t or not.
 * The help says that -t lists every difference in the directory tags.
 * See issue #1322. */
TEST(TiffcmpTags, GeometryDifferenceEndsTheRunEvenWithT)
{
    Image first;
    first.entries = {asciiEntry(TIFFTAG_ARTIST, "one")};
    const Entry two = asciiEntry(TIFFTAG_ARTIST, "two");
    Image bits;
    bits.bits = 16;
    bits.entries = {two};
    Image samples;
    samples.samples = 2;
    samples.entries = {shortEntry(TIFFTAG_EXTRASAMPLES, {0}), two};
    Image width;
    width.width = 5;
    width.entries = {two};
    const struct
    {
        Image second;
        const char *line;
    } cases[] = {
        {bits, "BitsPerSample: 8 16\n"},
        {samples, "SamplesPerPixel: 1 2\n"},
        {width, "ImageWidth: 4 5\n"},
    };
    Pair files;
    for (const auto &c : cases)
    {
        files.write({first}, {c.second});
        EXPECT_TRUE(says(files.run(), 1, c.line));
        EXPECT_TRUE(says(files.run({"-t", "-l"}), 1, c.line));
    }
}

/* BitsPerSample and SamplesPerPixel which one file leaves to their default
 * are differences, though the values are the same. */
TEST(TiffcmpTags, GeometryTagInOneFileOnly)
{
    for (const uint16_t tag : {TIFFTAG_BITSPERSAMPLE, TIFFTAG_SAMPLESPERPIXEL})
    {
        const std::string name =
            tag == TIFFTAG_BITSPERSAMPLE ? "BitsPerSample" : "SamplesPerPixel";
        Image one;
        one.width = 8;
        one.bits = 1;
        Image without = one;
        without.omit = {tag};
        Pair files;
        files.write({one}, {without});
        EXPECT_TRUE(says(files.run(), 1,
                         name + " tag appears only in " + files.a + "\n"));
        EXPECT_TRUE(says(files.run({"-t"}), 1,
                         name + " tag appears only in " + files.a + "\n"));
        files.write({without}, {one});
        EXPECT_TRUE(says(files.run(), 1,
                         name + " tag appears only in " + files.b + "\n"));
        EXPECT_TRUE(says(files.run({"-t"}), 1,
                         name + " tag appears only in " + files.b + "\n"));
        files.write({without}, {without});
        EXPECT_TRUE(says(files.run(), 0));
    }
}

/* The library sets Compression and PlanarConfiguration on reading, so a
 * file without them equals one which gives the default. */
TEST(TiffcmpTags, DefaultsWhichTheLibrarySets)
{
    for (const uint16_t tag : {TIFFTAG_COMPRESSION, TIFFTAG_PLANARCONFIG})
    {
        Image without;
        without.omit = {tag};
        Pair files;
        files.write({Image()}, {without});
        EXPECT_TRUE(says(files.run(), 0)) << tag;
        EXPECT_TRUE(says(files.run({"-t"}), 0)) << tag;
        files.write({without}, {Image()});
        EXPECT_TRUE(says(files.run(), 0)) << tag;
        EXPECT_TRUE(says(files.run({"-t"}), 0)) << tag;
    }
}

/* A single uncompressed strip without RowsPerStrip is compared as the
 * library reads it: with strip chopping, as strips of the library's
 * default size, whose length is compared; without, as a file lacking the
 * tag.  The test asks the library which this build does. */
TEST(TiffcmpTags, RowsPerStripLeftOut)
{
    Image without;
    without.omit = {TIFFTAG_ROWSPERSTRIP};
    Pair files;
    files.write({Image()}, {without});
    TIFF *tif = TIFFOpen(files.b.c_str(), "r");
    ASSERT_NE(tif, nullptr);
    uint32_t rows = 0;
    const bool chopped = TIFFGetField(tif, TIFFTAG_ROWSPERSTRIP, &rows) == 1;
    TIFFClose(tif);

    const std::string first =
        chopped ? "RowsPerStrip: 2 " + std::to_string(rows) + "\n"
                : "RowsPerStrip tag appears only in " + files.a + "\n";
    EXPECT_TRUE(says(files.run(), 1, first));
    EXPECT_TRUE(says(files.run({"-t"}), 1, first));
    files.write({without}, {Image()});
    const std::string second =
        chopped ? "RowsPerStrip: " + std::to_string(rows) + " 2\n"
                : "RowsPerStrip tag appears only in " + files.b + "\n";
    EXPECT_TRUE(says(files.run(), 1, second));
    EXPECT_TRUE(says(files.run({"-t"}), 1, second));
}

TEST(TiffcmpTags, PhotometricInterpretation)
{
    Image second;
    second.photometric = PHOTOMETRIC_MINISWHITE;
    second.data = {1, 0, 0, 0, 0, 0, 0, 0};
    Pair files;
    files.write({Image()}, {second});
    const std::string line = "PhotometricInterpretation: 1 0\n";
    EXPECT_TRUE(says(files.run(), 1, line));
    EXPECT_TRUE(
        says(files.run({"-t"}), 1, line + differs(0, 0, 0, "00", "01")));
    second.omit = {TIFFTAG_PHOTOMETRIC};
    files.write({Image()}, {second});
    const std::string onlyA =
        "PhotometricInterpretation tag appears only in " + files.a + "\n";
    EXPECT_TRUE(says(files.run(), 1, onlyA));
    EXPECT_TRUE(
        says(files.run({"-t"}), 1, onlyA + differs(0, 0, 0, "00", "01")));
    files.write({second}, {Image()});
    const std::string onlyB =
        "PhotometricInterpretation tag appears only in " + files.b + "\n";
    EXPECT_TRUE(says(files.run(), 1, onlyB));
    EXPECT_TRUE(
        says(files.run({"-t"}), 1, onlyB + differs(0, 0, 0, "01", "00")));
}

TEST(TiffcmpTags, ImageLength)
{
    Image longer;
    longer.length = 3;
    Pair files;
    /* With -t the data are compared over the rows of the first file. */
    files.write({Image()}, {longer});
    EXPECT_TRUE(says(files.run(), 1, "ImageLength: 2 3\n"));
    EXPECT_TRUE(
        says(files.run({"-t"}), 1, "ImageLength: 2 3\nRowsPerStrip: 2 3\n"));
    files.write({longer}, {Image()});
    EXPECT_TRUE(reports(files.run({"-t"}), 1,
                        "ImageLength: 3 2\nRowsPerStrip: 3 2\n" + files.b +
                            ": EOF at scanline 2\n",
                        "Row out of range"));
}

TEST(TiffcmpTags, RowsPerStrip)
{
    Image strips;
    strips.rowsPerStrip = 1;
    strips.data = {1, 0, 0, 0, 0, 0, 0, 0};
    Pair files;
    files.write({Image()}, {strips});
    EXPECT_TRUE(says(files.run(), 1, "RowsPerStrip: 2 1\n"));
    EXPECT_TRUE(says(files.run({"-t"}), 1,
                     "RowsPerStrip: 2 1\n" + differs(0, 0, 0, "00", "01")));
}

TEST(TiffcmpTags, Compression)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
    {
        GTEST_SKIP() << "PackBits is not configured";
    }
    Image packed;
    packed.entries = {shortEntry(TIFFTAG_COMPRESSION, {COMPRESSION_PACKBITS})};
    /* A literal run of four bytes for each row. */
    packed.data = {3, 1, 0, 0, 0, 3, 0, 0, 0, 0};
    Pair files;
    files.write({Image()}, {packed});
    EXPECT_TRUE(says(files.run(), 1, "Compression: 1 32773\n"));
    EXPECT_TRUE(says(files.run({"-t"}), 1,
                     "Compression: 1 32773\n" + differs(0, 0, 0, "00", "01")));
}

TEST(TiffcmpTags, EveryDifferenceIsListedInTurnWithT)
{
    Image first;
    first.entries = {asciiEntry(TIFFTAG_SOFTWARE, "a"),
                     asciiEntry(TIFFTAG_ARTIST, "p"),
                     shortEntry(TIFFTAG_RESOLUTIONUNIT, {2})};
    Image second = dataDiffers();
    second.entries = {asciiEntry(TIFFTAG_SOFTWARE, "b"),
                      asciiEntry(TIFFTAG_ARTIST, "q"),
                      shortEntry(TIFFTAG_RESOLUTIONUNIT, {3})};
    Pair files;
    files.write({first}, {second});
    EXPECT_TRUE(says(files.run(), 1, "ResolutionUnit: 2 3\n"));
    /* The data differences which -z counts do not include the tags. */
    EXPECT_TRUE(says(files.run({"-t", "-z", "1"}), 1,
                     "ResolutionUnit: 2 3\nArtist: \"p\" \"q\"\n"
                     "Software: \"a\" \"b\"\n" +
                         dataLine()));
}

/* Where both files hold one of the pair, the missing partner is read as
 * 0 rather than reported as missing. */
TEST(TiffcmpTags, OneOfAPairOfValuesIsReadAsZero)
{
    const struct
    {
        uint16_t x;
        uint16_t y;
        const char *line;
    } cases[] = {
        {TIFFTAG_XRESOLUTION, TIFFTAG_YRESOLUTION, "YResolution: 0 72\n"},
        {TIFFTAG_XPOSITION, TIFFTAG_YPOSITION, "YPosition: 0 72\n"},
    };
    for (const auto &c : cases)
    {
        Image first;
        first.entries = {rationalEntry(c.x, 72)};
        Image second;
        second.entries = {rationalEntry(c.x, 72), rationalEntry(c.y, 72)};
        Pair files;
        EXPECT_TRUE(says(files.compare({first}, {second}, {"-t"}), 1, c.line));
    }
}

/* The float tags are equal when their values as float are. */
TEST(TiffcmpTags, RationalsWhichAreTheSameFloatAreEqual)
{
    Image first;
    first.entries = {rationalEntry(TIFFTAG_XRESOLUTION, 1, 3)};
    Image second;
    second.entries = {
        rationalEntry(TIFFTAG_XRESOLUTION, 333333333, 1000000000)};
    Pair files;
    EXPECT_TRUE(says(files.compare({first}, {second}), 0));
}

/* GrayResponseUnit and ColorResponseUnit are in the list of tags compared,
 * but the library does not keep them, so they never differ.
 * See issue #1322. */
TEST(TiffcmpTags, ResponseUnitsAreNeverCompared)
{
    for (const uint16_t tag :
         {TIFFTAG_GRAYRESPONSEUNIT, TIFFTAG_COLORRESPONSEUNIT})
    {
        Image first;
        first.entries = {shortEntry(tag, {1})};
        Image second;
        second.entries = {shortEntry(tag, {2})};
        Pair files;
        files.write({first}, {second});
        EXPECT_TRUE(says(files.run(), 0)) << tag;
        EXPECT_TRUE(says(files.run({"-t"}), 0)) << tag;
        files.write({first}, {Image()});
        EXPECT_TRUE(says(files.run(), 0)) << tag;
        EXPECT_TRUE(says(files.run({"-t"}), 0)) << tag;
        files.write({Image()}, {second});
        EXPECT_TRUE(says(files.run(), 0)) << tag;
        EXPECT_TRUE(says(files.run({"-t"}), 0)) << tag;
    }
}

namespace
{

/* A grey image of @p extra samples beside the grey one. */
Image greyWithExtras(const std::vector<uint32_t> &extra)
{
    Image image;
    image.samples = static_cast<uint16_t>(1 + extra.size());
    image.entries = {
        tiffcmptool::arrayEntry(TIFFTAG_EXTRASAMPLES, TIFF_SHORT, extra)};
    return image;
}

} // namespace

TEST(TiffcmpTags, ExtraSamplesValues)
{
    Pair files;
    files.write({greyWithExtras({0, 1})}, {greyWithExtras({0, 2})});
    const std::string line =
        "ExtraSamples: value mismatch, <2:0,1> and <2: 0,2>\n";
    EXPECT_TRUE(says(files.run(), 1, line));
    EXPECT_TRUE(says(files.run({"-t"}), 1, line));
    files.write({greyWithExtras({0, 2})}, {greyWithExtras({0, 2})});
    EXPECT_TRUE(says(files.run(), 0));
}

/* Matteing is the library's view of ExtraSamples, so a difference of
 * associated alpha is also reported under that name. */
TEST(TiffcmpTags, Matteing)
{
    Pair files;
    files.write({greyWithExtras({1})}, {greyWithExtras({2})});
    EXPECT_TRUE(says(files.run(), 1, "Matteing: 1 0\n"));
    EXPECT_TRUE(says(files.run({"-t"}), 1,
                     "Matteing: 1 0\n"
                     "ExtraSamples: value mismatch, <1:1> and <1: 2>\n"));
}

/* Of two RGB images of four samples, one gives its fourth sample as
 * ExtraSamples.  The other has no such tag, and the library warns. */
TEST(TiffcmpTags, ExtraSamplesInOneFileOnly)
{
    Image rgb;
    rgb.samples = 4;
    rgb.photometric = PHOTOMETRIC_RGB;
    Image alpha = rgb;
    alpha.entries = {shortEntry(TIFFTAG_EXTRASAMPLES, {1})};
    Image none = rgb;
    Pair files;
    files.write({alpha}, {none});
    const std::string first = "Matteing tag appears only in " + files.a + "\n";
    EXPECT_TRUE(
        reports(files.run(), 1, first, "Sum of Photometric type-related"));
    EXPECT_TRUE(
        reports(files.run({"-t"}), 1,
                first + "ExtraSamples tag appears only in " + files.a + "\n",
                "Sum of Photometric type-related"));
    files.write({none}, {alpha});
    const std::string second = "Matteing tag appears only in " + files.b + "\n";
    EXPECT_TRUE(
        reports(files.run(), 1, second, "Sum of Photometric type-related"));
    EXPECT_TRUE(
        reports(files.run({"-t"}), 1,
                second + "ExtraSamples tag appears only in " + files.b + "\n",
                "Sum of Photometric type-related"));
}

/* The same number of samples gives a different number of extra samples in
 * a grey and an RGB image. */
TEST(TiffcmpTags, ExtraSamplesCounts)
{
    Image grey = greyWithExtras({0, 0, 0});
    Image rgb;
    rgb.samples = 4;
    rgb.photometric = PHOTOMETRIC_RGB;
    rgb.entries = {shortEntry(TIFFTAG_EXTRASAMPLES, {0})};
    Pair files;
    files.write({grey}, {rgb});
    EXPECT_TRUE(says(files.run({"-t"}), 1,
                     "PhotometricInterpretation: 1 2\nExtraSamples: 3 items "
                     "in " +
                         files.a + ", 1 items in " + files.b + "\n"));
}

namespace
{

/* Write a 16 x 2 image with libtiff, compressed with @p compression, with
 * @p tag set to @p value unless @p value is negative. */
void writeCoded(const std::string &path, uint16_t compression, uint16_t bits,
                uint32_t tag, int value)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr) << path;
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bits), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, compression), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 2), 1);
    if (value >= 0)
    {
        ASSERT_EQ(TIFFSetField(tif, tag, value), 1);
    }
    std::vector<uint8_t> row(static_cast<size_t>(TIFFScanlineSize(tif)));
    for (uint32_t y = 0; y < 2; y++)
    {
        ASSERT_EQ(TIFFWriteScanline(tif, row.data(), y, 0), 1);
    }
    TIFFClose(tif);
}

/* A tag which only one codec knows: its name, the codec, and two values. */
void checkCodecTag(const char *name, uint16_t compression, uint16_t bits,
                   uint32_t tag, int first, int second)
{
    Pair files;
    writeCoded(files.a, compression, bits, tag, first);
    writeCoded(files.b, compression, bits, tag, second);
    const std::string line = std::string(name) + ": " + std::to_string(first) +
                             " " + std::to_string(second) + "\n";
    EXPECT_TRUE(says(files.run(), 1, line));
    EXPECT_TRUE(says(files.run({"-t"}), 1, line));
    writeCoded(files.b, compression, bits, tag, first);
    EXPECT_TRUE(says(files.run(), 0));
    writeCoded(files.b, compression, bits, tag, -1);
    const std::string onlyA =
        std::string(name) + " tag appears only in " + files.a + "\n";
    EXPECT_TRUE(says(files.run(), 1, onlyA));
    EXPECT_TRUE(says(files.run({"-t"}), 1, onlyA));
    writeCoded(files.a, compression, bits, tag, -1);
    writeCoded(files.b, compression, bits, tag, second);
    const std::string onlyB =
        std::string(name) + " tag appears only in " + files.b + "\n";
    EXPECT_TRUE(says(files.run(), 1, onlyB));
    EXPECT_TRUE(says(files.run({"-t"}), 1, onlyB));
}

} // namespace

TEST(TiffcmpTags, Predictor)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW is not configured";
    }
    checkCodecTag("Predictor", COMPRESSION_LZW, 8, TIFFTAG_PREDICTOR, 1, 2);
}

TEST(TiffcmpTags, Group3Options)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
    {
        GTEST_SKIP() << "CCITT is not configured";
    }
    checkCodecTag("Group3Options", COMPRESSION_CCITTFAX3, 1,
                  TIFFTAG_GROUP3OPTIONS, 0, 1);
}

TEST(TiffcmpTags, Group4Options)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX4))
    {
        GTEST_SKIP() << "CCITT is not configured";
    }
    checkCodecTag("Group4Options", COMPRESSION_CCITTFAX4, 1,
                  TIFFTAG_GROUP4OPTIONS, 0, 2);
}

/* The options of a codec are compared only when both files use it. */
TEST(TiffcmpTags, CodecOptionsOfOneFileAreNotCompared)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3) ||
        !TIFFIsCODECConfigured(COMPRESSION_CCITTFAX4))
    {
        GTEST_SKIP() << "CCITT is not configured";
    }
    Pair files;
    writeCoded(files.a, COMPRESSION_CCITTFAX3, 1, TIFFTAG_GROUP3OPTIONS, 1);
    writeCoded(files.b, COMPRESSION_CCITTFAX4, 1, TIFFTAG_GROUP4OPTIONS, 2);
    EXPECT_TRUE(says(files.run({"-t"}), 1, "Compression: 3 4\n"));
}
