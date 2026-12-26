/*
 * Black-box tests of the output which tiff2rgba writes apart from the
 * placing of its pixels: the tags it sets and copies, -8, the compression and
 * the directories.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2rgba.h"

using namespace tiff2rgbatool;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::readFile;

namespace
{

/* The value of a tag of @p path, as tagText() gives it. */
std::string read(const std::string &path, const TagValue &what)
{
    const Output output(path);
    return output.tif == nullptr ? std::string("unreadable")
                                 : tagText(output.tif, what);
}

/* A 16 by 16 RGB image of one colour, (200, 100, 50). */
Image flat()
{
    Bytes rgb(size_t{16} * 16 * 3);
    for (size_t i = 0; i < rgb.size(); i++)
    {
        rgb[i] = static_cast<uint8_t>(i % 3 == 0 ? 200 : i % 3 == 1 ? 100 : 50);
    }
    return rgbImage(16, 16, rgb);
}

/* The RGBA samples of flat() converted. */
Bytes flatOut() { return opaque(flat().data); }

/* -------------------------------- tags ------------------------------- */

TEST(Tiff2RgbaOutput, TagsWhichTheToolSets)
{
    for (const bool noAlpha : {false, true})
    {
        const Files files;
        ASSERT_TRUE(quiet(files.convert(eight(), noAlpha ? uncompressed({"-n"})
                                                         : uncompressed())));
        EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH), 4U);
        EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGELENGTH), 2U);
        EXPECT_EQ(tag16(files.out, TIFFTAG_BITSPERSAMPLE), 8);
        EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), noAlpha ? 3 : 4);
        EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_RGB);
        EXPECT_EQ(tag16(files.out, TIFFTAG_PLANARCONFIG), PLANARCONFIG_CONTIG);
        EXPECT_EQ(tag16(files.out, TIFFTAG_ORIENTATION), ORIENTATION_TOPLEFT);
        const Output output(files.out);
        ASSERT_NE(output.tif, nullptr);
        uint16_t count = 0;
        uint16_t *extra = nullptr;
        EXPECT_EQ(
            TIFFGetField(output.tif, TIFFTAG_EXTRASAMPLES, &count, &extra),
            noAlpha ? 0 : 1);
        if (!noAlpha)
        {
            ASSERT_EQ(count, 1);
            EXPECT_EQ(extra[0], EXTRASAMPLE_ASSOCALPHA);
        }
        char *software = nullptr;
        ASSERT_EQ(TIFFGetField(output.tif, TIFFTAG_SOFTWARE, &software), 1);
        EXPECT_EQ(std::string(software), TIFFGetVersion());
    }
}

/* The tags which the tool copies; the rest of copyableTags() are not in the
 * output. */
TEST(Tiff2RgbaOutput, TagsWhichAreCopied)
{
    const std::vector<std::string> copied = {"SubfileType", "DocumentName",
                                             "XResolution", "YResolution",
                                             "ResolutionUnit"};
    const Files files;
    Image image = eight();
    for (const TagValue &what : copyableTags())
    {
        for (const std::string &name : copied)
        {
            if (name == what.name)
            {
                image.entries.push_back(what.entry);
            }
        }
    }
    image.entries.push_back(shortEntry(TIFFTAG_FILLORDER, {FILLORDER_LSB2MSB}));
    /* the data is given bit-reversed to match */
    for (uint8_t &byte : image.data)
    {
        uint8_t reversed = 0;
        for (int bit = 0; bit < 8; bit++)
        {
            reversed = static_cast<uint8_t>(reversed |
                                            (((byte >> bit) & 1) << (7 - bit)));
        }
        byte = reversed;
    }
    ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
    for (const TagValue &what : copyableTags())
    {
        for (const std::string &name : copied)
        {
            if (name == what.name)
            {
                EXPECT_EQ(read(files.out, what), what.text) << what.name;
            }
        }
    }
    EXPECT_EQ(tag16(files.out, TIFFTAG_FILLORDER), FILLORDER_LSB2MSB);
    EXPECT_EQ(samples(files.out), opaque(eightRgb()));
}

TEST(Tiff2RgbaOutput, OtherTagsAreNotCopied)
{
    const Files files;
    Image image = eight();
    for (const TagValue &what : copyableTags())
    {
        for (const char *name :
             {"ImageDescription", "Make", "Model", "PageName", "PageNumber",
              "DateTime", "Artist", "HostComputer", "XPosition"})
        {
            if (std::string(name) == what.name)
            {
                image.entries.push_back(what.entry);
            }
        }
    }
    ASSERT_TRUE(quiet(files.convert(image, uncompressed())));
    for (const TagValue &what : copyableTags())
    {
        const std::string name = what.name;
        /* set by the tool, not copied */
        if (name != "Software" && name != "Orientation" &&
            name != "ExtraSamples")
        {
            EXPECT_EQ(read(files.out, what), "") << name;
        }
    }
}

/* -------------------------------- -8 --------------------------------- */

TEST(Tiff2RgbaOutput, BigTiffOnlyWithMinusEight)
{
    const Files files;
    files.write({eight()});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_FALSE(isBigTiff(files.out));
    /* isBigTiff() is false for a missing file too */
    EXPECT_EQ(samples(files.out), opaque(eightRgb()));
    for (const std::vector<std::string> &more :
         {std::vector<std::string>{"-8"}, std::vector<std::string>{"-8", "-b"}})
    {
        ASSERT_TRUE(quiet(files.run(uncompressed(more))));
        EXPECT_TRUE(isBigTiff(files.out));
        EXPECT_EQ(samples(files.out), opaque(eightRgb()));
    }
}

/* ---------------------------- compression ---------------------------- */

/* The manual page says that no compression is the default.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaOutput, DefaultCompressionIsPackBits)
{
    SKIP_WITHOUT(COMPRESSION_PACKBITS);
    const Files files;
    ASSERT_TRUE(quiet(files.convert(eight())));
    EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_PACKBITS);
    EXPECT_EQ(samples(files.out), opaque(eightRgb()));
}

class Tiff2RgbaCompression
    : public testing::TestWithParam<std::pair<const char *, uint16_t>>
{
};

/* The lossless schemes keep every sample, in the three paths. */
TEST_P(Tiff2RgbaCompression, LosslessSchemeKeepsTheSamples)
{
    const char *const scheme = GetParam().first;
    const uint16_t code = GetParam().second;
    SKIP_WITHOUT(code);
    const Files files;
    files.write({flat()});
    for (const std::vector<std::string> &more :
         {std::vector<std::string>{}, std::vector<std::string>{"-b"}})
    {
        std::vector<std::string> args = {"-c", scheme};
        if (!more.empty())
        {
            args.push_back(more.front());
        }
        ASSERT_TRUE(quiet(files.run(args)));
        EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), code);
        EXPECT_EQ(samples(files.out), flatOut());
    }
    tifftest::writeBytes(files.in, tiledFileBytes(flat(), 16, 16));
    ASSERT_TRUE(quiet(files.run({"-c", scheme, "-b"})));
    EXPECT_EQ(tag32(files.out, TIFFTAG_TILEWIDTH), 16U);
    EXPECT_EQ(samples(files.out), flatOut());
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, Tiff2RgbaCompression,
    testing::Values(std::make_pair("none", uint16_t{COMPRESSION_NONE}),
                    std::make_pair("packbits", uint16_t{COMPRESSION_PACKBITS}),
                    std::make_pair("lzw", uint16_t{COMPRESSION_LZW}),
                    std::make_pair("zip", uint16_t{COMPRESSION_ADOBE_DEFLATE})),
    [](const testing::TestParamInfo<std::pair<const char *, uint16_t>> &info)
    { return std::string(info.param.first); });

/* Within 4 of flatOut(), JPEG being lossy. */
testing::AssertionResult nearFlat(const Bytes &got, size_t perPixel)
{
    if (got.size() != 16 * 16 * perPixel)
    {
        return testing::AssertionFailure() << got.size() << " samples";
    }
    const int expected[4] = {200, 100, 50, 255};
    for (size_t i = 0; i < got.size(); i++)
    {
        if (std::abs(int{got[i]} - expected[i % perPixel]) > 4)
        {
            return testing::AssertionFailure()
                   << "sample " << i << " is " << int{got[i]};
        }
    }
    return testing::AssertionSuccess();
}

TEST(Tiff2RgbaOutput, JpegCompression)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    files.write({flat()});
    for (const bool noAlpha : {false, true})
    {
        std::vector<std::string> args = {"-c", "jpeg"};
        if (noAlpha)
        {
            args.emplace_back("-n");
        }
        ASSERT_TRUE(quiet(files.run(args)));
        EXPECT_EQ(tag16(files.out, TIFFTAG_COMPRESSION), COMPRESSION_JPEG);
        EXPECT_TRUE(nearFlat(samples(files.out), noAlpha ? 3 : 4));
    }
    /* The rows per strip is rounded up to suit the codec. */
    ASSERT_TRUE(quiet(files.run({"-c", "jpeg", "-r", "1"})));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP) % 8, 0U);
    EXPECT_TRUE(nearFlat(samples(files.out), 4));
}

/* With -b the rows per strip comes from the input, which JPEG may not
 * take. */
TEST(Tiff2RgbaOutput, JpegByStripsNeedsRowsPerStripWhichJpegTakes)
{
    SKIP_WITHOUT(COMPRESSION_JPEG);
    const Files files;
    Image image = flat();
    image.rowsPerStrip = 4;
    files.write({image});
    EXPECT_TRUE(failsWith(files.run({"-c", "jpeg", "-b"}), 1,
                          "RowsPerStrip must be multiple of 8 for JPEG"));
    EXPECT_FALSE(fileExists(files.out));
    image.rowsPerStrip = 8;
    files.write({image});
    ASSERT_TRUE(quiet(files.run({"-c", "jpeg", "-b"})));
    EXPECT_TRUE(nearFlat(samples(files.out), 4));
    /* -n writes the four-byte raster to three samples (see the paths
     * tests): JPEG refuses the extra rows.
     * TODO(maintainer): cite the issue number once filed. */
    EXPECT_TRUE(failsWith(files.run({"-c", "jpeg", "-b", "-n"}), 1,
                          "Application transferred too many scanlines"));
    EXPECT_FALSE(fileExists(files.out));
}

/* ----------------------------- directories ---------------------------- */

TEST(Tiff2RgbaOutput, EveryDirectoryIsConverted)
{
    const Files files;
    files.write({eight(), greyImage(2, 2, {1, 2, 3, 4})});
    ASSERT_TRUE(quiet(files.run(uncompressed())));
    EXPECT_EQ(directories(files.out), 2);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH, 0), 4U);
    EXPECT_EQ(tag32(files.out, TIFFTAG_IMAGEWIDTH, 1), 2U);
}

/* A later directory which cannot be read ends the input: the error is
 * written, but the run succeeds with the earlier images only.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2RgbaOutput, UnreadableLaterDirectoryIsDroppedWithSuccess)
{
    const Files files;
    files.write({eight()});
    std::string bytes = readFile(files.in);
    const auto byteAt = [&bytes](size_t at)
    { return static_cast<size_t>(static_cast<uint8_t>(bytes.at(at))); };
    const size_t directory = byteAt(4) + 256 * byteAt(5);
    const size_t entries = byteAt(directory) + 256 * byteAt(directory + 1);
    /* point the next-directory offset past the end of the file */
    const size_t next = directory + 2 + 12 * entries;
    const uint32_t end = static_cast<uint32_t>(bytes.size()) + 100;
    for (size_t i = 0; i < 4; i++)
    {
        bytes.at(next + i) = static_cast<char>(end >> (8 * i));
    }
    ASSERT_TRUE(tifftest::writeTextFile(files.in, bytes));
    const ToolResult result = files.run(uncompressed());
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(
        tifftest::contains(result.errors, "Failed to read directory at offset"))
        << result.errors;
    EXPECT_EQ(directories(files.out), 1);
    EXPECT_EQ(samples(files.out), opaque(eightRgb()));
}

/* A later directory which is read but refused removes the whole output. */
TEST(Tiff2RgbaOutput, RefusedLaterDirectoryRemovesTheOutput)
{
    const Files files;
    Image refused = greyImage(2, 2, Bytes(16, 0), PHOTOMETRIC_MINISBLACK, 32);
    files.write({eight(), refused});
    EXPECT_TRUE(failsWith(files.run(uncompressed()), 1,
                          "Sorry, can not handle images with 32-bit samples"));
    EXPECT_FALSE(fileExists(files.out));
}

} /* namespace */
