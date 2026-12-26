/*
 * Black-box tests of tiffcmp on files of several directories: what is
 * printed, where the run ends, and what is carried from one directory to
 * the next.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffcmp.h"

using tiffcmptool::asciiEntry;
using tiffcmptool::Bytes;
using tiffcmptool::differs;
using tiffcmptool::fileBytes;
using tiffcmptool::Image;
using tiffcmptool::le16;
using tiffcmptool::le32;
using tiffcmptool::Pair;
using tiffcmptool::reports;
using tiffcmptool::says;
using tiffcmptool::writeBytes;

namespace
{

/* A 4 x 2 image whose first sample is @p first. */
Image image(uint8_t first = 0)
{
    Image result;
    result.data = Bytes(8);
    result.data[0] = first;
    return result;
}

/* The line for the difference between image() and image(1). */
std::string oneLine() { return differs(0, 0, 0, "00", "01"); }

} // namespace

/* Each directory after the first is announced, even between equal files. */
TEST(TiffcmpDirectories, EqualFiles)
{
    Pair files;
    EXPECT_TRUE(says(
        files.compare({image(), image(), image()}, {image(), image(), image()}),
        0, "Directory 1:\nDirectory 2:\n"));
}

TEST(TiffcmpDirectories, DifferenceInALaterDirectory)
{
    Pair files;
    files.write({image(), image()}, {image(), image(1)});
    EXPECT_TRUE(says(files.run(), 1, "Directory 1:\n" + oneLine()));
}

TEST(TiffcmpDirectories, DifferenceInTheFirstDirectory)
{
    Pair files;
    files.write({image(), image()}, {image(1), image(1)});
    EXPECT_TRUE(says(files.run(), 1, oneLine()));
    EXPECT_TRUE(
        says(files.run({"-l"}), 1, oneLine() + "Directory 1:\n" + oneLine()));
    /* The count of -z runs over the whole file. */
    EXPECT_TRUE(says(files.run({"-z", "2"}), 1,
                     oneLine() + "Directory 1:\n" + oneLine()));
    EXPECT_TRUE(says(files.run({"-z", "1"}), 1, oneLine()));
}

/* After a tag difference the data of that directory are left out, but the
 * next directory is compared. */
TEST(TiffcmpDirectories, TagDifferenceDoesNotEndTheRun)
{
    Image first = image();
    first.entries = {asciiEntry(TIFFTAG_SOFTWARE, "one")};
    Image second = image(1);
    second.entries = {asciiEntry(TIFFTAG_SOFTWARE, "two")};
    const std::string line = "Software: \"one\" \"two\"\n";
    Pair files;
    files.write({first, image()}, {second, image(1)});
    EXPECT_TRUE(says(files.run(), 1, line + "Directory 1:\n" + oneLine()));
    EXPECT_TRUE(says(files.run({"-t"}), 1, line + oneLine()));
    files.write({first, image()}, {second, image()});
    EXPECT_TRUE(says(files.run(), 1, line + "Directory 1:\n"));
}

/* A difference of BitsPerSample, SamplesPerPixel or ImageWidth does end the
 * run. */
TEST(TiffcmpDirectories, GeometryDifferenceEndsTheRun)
{
    Image wide = image();
    wide.width = 5;
    wide.data.clear();
    Pair files;
    files.write({image(), image()}, {wide, image(1)});
    EXPECT_TRUE(says(files.run({"-t", "-l"}), 1, "ImageWidth: 4 5\n"));
}

TEST(TiffcmpDirectories, FewerDirectoriesInOneFile)
{
    Pair files;
    files.write({image(), image()}, {image()});
    EXPECT_TRUE(
        says(files.run(), 1, "No more directories for " + files.b + "\n"));
    files.write({image()}, {image(), image()});
    EXPECT_TRUE(
        says(files.run(), 1, "No more directories for " + files.a + "\n"));
    files.write({image(1), image()}, {image()});
    EXPECT_TRUE(says(files.run({"-l"}), 1,
                     differs(0, 0, 0, "01", "00") + "No more directories for " +
                         files.b + "\n"));
}

/* A comparison which is refused ends the run with status 2, even after
 * differences. */
TEST(TiffcmpDirectories, RefusalAfterADifference)
{
    Image deep = image();
    deep.bits = 12;
    deep.data = Bytes(12);
    Image other = deep;
    other.data[0] = 1;
    Pair files;
    files.write({image(), deep, image()}, {image(1), other, image(1)});
    EXPECT_TRUE(says(files.run({"-l"}), 2, oneLine() + "Directory 1:\n",
                     "Bit depth 12 is not supported.\n"));
}

/* A read error ends the run, so later directories are not compared. */
TEST(TiffcmpDirectories, ReadErrorEndsTheRun)
{
    Image bad = image();
    bad.badStrip = 0;
    Pair files;
    files.write({image(), image(), image()}, {image(), bad, image(1)});
    EXPECT_TRUE(reports(files.run({"-l"}), 1,
                        "Directory 1:\n" + files.b + ": EOF at scanline 0\n",
                        "Read error"));
}

/* A file whose next directory cannot be read compares equal to one which
 * ends there.  The library reports the error; the status is 0.
 * See issue #1322. */
TEST(TiffcmpDirectories, UnreadableNextDirectoryComparesEqual)
{
    /* The pointer to the next directory ends the file's last directory,
     * which has no out-of-line values. */
    Bytes broken = fileBytes({image()});
    for (size_t i = broken.size() - 4; i < broken.size(); i++)
    {
        broken[i] = 0x7f;
    }
    Pair files;
    writeBytes(files.a, broken);
    writeBytes(files.b, fileBytes({image()}));
    const char *const message = "Can not read TIFF directory count";
    EXPECT_TRUE(reports(files.run(), 0, "", message));
    writeBytes(files.b, broken);
    EXPECT_TRUE(reports(files.run(), 0, "", message));
    writeBytes(files.b, fileBytes({image(), image()}));
    EXPECT_TRUE(reports(files.run(), 1,
                        "No more directories for " + files.a + "\n", message));
}

/*
 * The bit depth, the number of samples and the sample format are kept from
 * one directory to the next, and a directory which does not give the tag is
 * compared with the value of the one before.
 * See issue #1322.
 */

/* Identical files: the second directory is read as having the first's three
 * planes, and reported as ending early. */
TEST(TiffcmpDirectories, SamplesPerPixelIsCarriedOver)
{
    Image three;
    three.samples = 3;
    three.photometric = PHOTOMETRIC_RGB;
    three.planar = PLANARCONFIG_SEPARATE;
    Image one = image();
    one.planar = PLANARCONFIG_SEPARATE;
    one.omit = {TIFFTAG_SAMPLESPERPIXEL};
    Pair files;
    files.write({three, one}, {three, one});
    EXPECT_TRUE(
        reports(files.run(), 1,
                "Directory 1:\n" + files.a + ": EOF at scanline 0, sample 1\n",
                "Sample out of range"));
    /* Alone, the second directory compares equal. */
    files.write({one}, {one});
    EXPECT_TRUE(says(files.run(), 0));
}

/* The one-bit samples of the second directory are taken to be 16-bit. */
TEST(TiffcmpDirectories, BitsPerSampleIsCarriedOver)
{
    Image deep = image();
    deep.bits = 16;
    deep.data = le16({0, 0, 0, 0, 0, 0, 0, 0});
    Image bit;
    bit.width = 16;
    bit.length = 1;
    bit.data = {0, 0};
    bit.bits = 1;
    bit.omit = {TIFFTAG_BITSPERSAMPLE};
    Image changed = bit;
    changed.data = {0x80, 0};
    Pair files;
    files.write({deep, bit}, {deep, changed});
    EXPECT_TRUE(says(files.run(), 1,
                     "Directory 1:\nScanline 0: differs, samples not compared "
                     "(2 bytes, 32 needed)\n"));
}

/* Integers in the second directory are printed as the first's floats. */
TEST(TiffcmpDirectories, SampleFormatIsCarriedOver)
{
    Image floats = image();
    floats.bits = 32;
    floats.format = SAMPLEFORMAT_IEEEFP;
    floats.data = Bytes(32);
    Image integers = image();
    integers.bits = 32;
    integers.data = Bytes(32);
    Image changed = integers;
    changed.data = le32({0x3f800000, 0, 0, 0, 0, 0, 0, 0});
    Pair files;
    files.write({floats, integers}, {floats, changed});
    EXPECT_TRUE(
        says(files.run(), 1, "Directory 1:\n" + differs(0, 0, 0, "0", "1")));
    files.write({integers}, {changed});
    EXPECT_TRUE(says(files.run(), 1, differs(0, 0, 0, "00000000", "3f800000")));
}
