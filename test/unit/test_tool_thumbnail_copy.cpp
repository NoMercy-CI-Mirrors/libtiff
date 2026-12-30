/*
 * Tests of the copy of each image which thumbnail writes in a SubIFD: the
 * strips are copied as they are in the file, whatever their compression.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_thumbnail.h"

using namespace thumbnailtool;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::runTool;

namespace
{

constexpr uint32_t kWidth = 40;
constexpr uint32_t kHeight = 24;

struct Codec
{
    const char *name;
    uint16_t compression;
    uint32_t options; /* Group3Options */
    uint32_t rowsPerStrip;
};

void PrintTo(const Codec &codec, std::ostream *out) { *out << codec.name; }

class ThumbnailCopyCodec : public testing::TestWithParam<Codec>
{
  protected:
    void SetUp() override
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    }
};

class ThumbnailCopy : public NeedsPackBits
{
};

/* Write the 40 by 24 image @p pixels to @p path with the library, encoded as
 * @p codec says. */
void writeEncoded(const std::string &path, const Codec &codec,
                  const Pixels &pixels)
{
    Bytes data = packSamples(pixels, kWidth, 1);
    TIFF *const tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kWidth);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kHeight);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, codec.compression), 1);
    if (codec.compression == COMPRESSION_CCITTFAX3)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_GROUP3OPTIONS, codec.options), 1);
    }
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, codec.rowsPerStrip);
    const size_t rowSize = (kWidth + 7) / 8;
    for (uint32_t top = 0, strip = 0; top < kHeight;
         top += codec.rowsPerStrip, strip++)
    {
        const auto size = static_cast<tmsize_t>(
            rowSize * std::min(codec.rowsPerStrip, kHeight - top));
        Bytes rows(static_cast<size_t>(size));
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(top * rowSize),
                    rows.size(), rows.begin());
        ASSERT_EQ(TIFFWriteEncodedStrip(tif, strip, rows.data(), size), size);
    }
    TIFFClose(tif);
}

} // namespace

TEST_P(ThumbnailCopyCodec, StripsAreCopiedAsTheyAre)
{
    SKIP_WHERE_FLOAT_IS_EVALUATED_WIDER();
    const Codec &codec = GetParam();
    SKIP_WITHOUT_CODEC(codec.compression, codec.name);
    const Files files;
    const Pixels pixels = scatter(kWidth, kHeight);
    ASSERT_NO_FATAL_FAILURE(writeEncoded(files.in, codec, pixels));
    /* Old-style Deflate draws a warning. */
    const ToolResult run = files.run(sized(7, 5));
    ASSERT_EQ(run.exitCode, 0) << run.errors;
    EXPECT_EQ(greys(files.out), thumbnailOf(pixels, kWidth, kHeight, 7, 5));

    const Output source(files.in);
    const Output result(files.out);
    ASSERT_NE(source.tif, nullptr);
    ASSERT_TRUE(toCopy(result.tif));
    EXPECT_EQ(tag16(result.tif, TIFFTAG_COMPRESSION), codec.compression);
    EXPECT_EQ(tag32(result.tif, TIFFTAG_ROWSPERSTRIP), codec.rowsPerStrip);
    const std::vector<Bytes> strips = rawStrips(source.tif);
    ASSERT_FALSE(strips.empty());
    EXPECT_EQ(rawStrips(result.tif), strips);
    /* By strips: JBIG does not decode scanlines. */
    EXPECT_EQ(decodedStrips(result.tif), packSamples(pixels, kWidth, 1));
}

INSTANTIATE_TEST_SUITE_P(
    Schemes, ThumbnailCopyCodec,
    testing::Values(Codec{"none", COMPRESSION_NONE, 0, 5},
                    Codec{"packbits", COMPRESSION_PACKBITS, 0, 5},
                    Codec{"lzw", COMPRESSION_LZW, 0, 5},
                    Codec{"zip", COMPRESSION_ADOBE_DEFLATE, 0, 5},
                    Codec{"deflate", COMPRESSION_DEFLATE, 0, 5},
                    Codec{"ccittrle", COMPRESSION_CCITTRLE, 0, 5},
                    Codec{"ccittrlew", COMPRESSION_CCITTRLEW, 0, 5},
                    Codec{"g3", COMPRESSION_CCITTFAX3, 0, 5},
                    Codec{"g3_2d_filled", COMPRESSION_CCITTFAX3,
                          GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS, 5},
                    Codec{"g4", COMPRESSION_CCITTFAX4, 0, 5},
                    Codec{"jbig", COMPRESSION_JBIG, 0, kHeight},
                    Codec{"lzma", COMPRESSION_LZMA, 0, 5},
                    Codec{"zstd", COMPRESSION_ZSTD, 0, 5}),
    [](const testing::TestParamInfo<Codec> &info)
    { return std::string(info.param.name); });

/* A strip which takes more bytes in the file than the rows of a strip need a
 * larger buffer, and all of its bytes are copied. */
TEST_F(ThumbnailCopy, StripLongerThanItsRows)
{
    const Files files;
    const Pixels pixels = scatter(8, 4);
    Image image = bilevel(8, 4, pixels);
    image.rowsPerStrip = 2;
    image.entries = {longEntry(TIFFTAG_STRIPBYTECOUNTS, {2, 60})};
    ASSERT_TRUE(quiet(files.convert(image, sized(2, 2))));
    const Output source(files.in);
    const Output result(files.out);
    ASSERT_NE(source.tif, nullptr);
    ASSERT_TRUE(toCopy(result.tif));
    ASSERT_EQ(TIFFNumberOfStrips(result.tif), 2U);
    EXPECT_EQ(TIFFGetStrileByteCount(result.tif, 1), 60U);
    EXPECT_EQ(rawStrips(result.tif), rawStrips(source.tif));
    EXPECT_EQ(scanlines(result.tif), image.data);
}

/* A write which fails while the strips are copied fails the run and removes
 * the output. */
TEST_F(ThumbnailCopy, FailedStripWriteRemovesTheOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const Files files;
    files.write({bilevel(64, 512, scatter(64, 512))});
    const std::vector<std::string> args = {"-w", "2",      "-h",
                                           "2",  files.in, files.out};
    ASSERT_TRUE(quiet(runTool("thumbnail", args)));
    uint64_t strip = 0;
    {
        const Output output(files.out);
        ASSERT_TRUE(toCopy(output.tif));
        strip = TIFFGetStrileOffset(output.tif, 0);
    }
    ASSERT_GT(strip, 8U);
    ASSERT_EQ(std::remove(files.out.c_str()), 0);
    const ToolResult result = tifftest::runToolWithFileSizeLimit(
        "thumbnail", args, static_cast<size_t>(strip + 10));
    EXPECT_TRUE(failsWith(result, 1, "TIFFAppendToStrip"));
    EXPECT_FALSE(fileExists(files.out));
}

/* The same while the thumbnail itself is written. */
TEST_F(ThumbnailCopy, FailedThumbnailStripWriteRemovesTheOutput)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const Files files;
    files.write({bilevel(216, 274, scatter(216, 274))});
    /* Less than the thumbnail's strip, more than the header which is written
     * before it. */
    const ToolResult result = tifftest::runToolWithFileSizeLimit(
        "thumbnail", {files.in, files.out}, 200);
    EXPECT_TRUE(failsWith(result, 1, "TIFFAppendToStrip"));
    EXPECT_FALSE(fileExists(files.out));
}

/* A SubIFD of the input is not copied. */
TEST_F(ThumbnailCopy, SubIfdOfTheInputIsLeftOut)
{
    const Files files;
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    RawTiff::IfdOptions unlinked;
    unlinked.linkFromPrevious = false;
    const auto sub =
        static_cast<uint32_t>(raw.addIfd({longEntry(TIFFTAG_IMAGEWIDTH, {1}),
                                          longEntry(TIFFTAG_IMAGELENGTH, {1})},
                                         unlinked));
    Image image = bilevel(8, 2, scatter(8, 2));
    image.entries = {longEntry(TIFFTAG_SUBIFD, {sub})};
    toolinputs::addImage(raw, image);
    tifftest::writeBytes(files.in, raw.bytes());
    {
        const Output source(files.in);
        uint16_t count = 0;
        toff_t *offsets = nullptr;
        ASSERT_EQ(TIFFGetField(source.tif, TIFFTAG_SUBIFD, &count, &offsets),
                  1);
    }
    ASSERT_TRUE(quiet(files.run(sized(2, 2))));
    const Output result(files.out);
    ASSERT_TRUE(toCopy(result.tif));
    uint16_t count = 0;
    toff_t *offsets = nullptr;
    EXPECT_EQ(TIFFGetField(result.tif, TIFFTAG_SUBIFD, &count, &offsets), 0);
}

/* The directory of the output is left in the order thumbnail, then the copy
 * in its SubIFD: the thumbnail's strip comes first in the file. */
TEST_F(ThumbnailCopy, ThumbnailIsWrittenBeforeTheCopy)
{
    const Files files;
    ASSERT_TRUE(
        quiet(files.convert(bilevel(8, 2, scatter(8, 2)), sized(4, 2))));
    const Output result(files.out);
    ASSERT_NE(result.tif, nullptr);
    const uint64_t thumbnailStrip = TIFFGetStrileOffset(result.tif, 0);
    ASSERT_TRUE(toCopy(result.tif));
    EXPECT_LT(thumbnailStrip, TIFFGetStrileOffset(result.tif, 0));
}
