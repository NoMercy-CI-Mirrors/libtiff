/*
 * Black-box tests of the tiffcp command-line tool: inputs and outputs which
 * it cannot use.
 */

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"
#include "tool_tiffcp_image.h"

using tiffcptool::Image;
using tiffcptool::pointPastEnd;
using tiffcptool::runTiffcp;
using tiffcptool::writeImage;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::RawTiff;
using tifftest::ScratchFiles;

namespace
{

/* A grey 8 bit file with the given size. */
void writeSized(const std::string &path, uint32_t width, uint32_t length)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t data[4] = {1, 2, 3, 4};
    const uint32_t offset =
        static_cast<uint32_t>(raw.addData(data, sizeof(data)));
    raw.addIfd({
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {width}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {length}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong(TIFFTAG_ROWSPERSTRIP, {4}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {4}),
    });
    ASSERT_TRUE(tifftest::writeTextFile(
        path, std::string(raw.bytes().begin(), raw.bytes().end())));
}

TEST(TiffcpErrors, ImageOfNoSizeIsRefused)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_error_size_in.tif");
    const std::string out = scratch.add("tool_tiffcp_error_size_out.tif");
    ASSERT_NO_FATAL_FAILURE(writeSized(in, 0, 4));
    EXPECT_TRUE(failsWith(runTiffcp({in, out}), 1, "zero scanline size"));
    EXPECT_FALSE(fileExists(out));
    ASSERT_NO_FATAL_FAILURE(writeSized(in, 4, 0));
    EXPECT_TRUE(failsWith(runTiffcp({in, out}), 1, "zero number of strips"));
    EXPECT_FALSE(fileExists(out));
}

/* YCbCr samples are copied only when they are not subsampled. */
TEST(TiffcpErrors, SubsampledYCbCrIsRefused)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_error_ycc_in.tif");
    const std::string out = scratch.add("tool_tiffcp_error_ycc_out.tif");
    Image img;
    img.width = 16;
    img.length = 16;
    img.spp = 3;
    img.rowsPerStrip = 16;
    for (const auto &[h, v] :
         {std::pair<uint16_t, uint16_t>{2, 2}, {2, 1}, {1, 2}})
    {
        SCOPED_TRACE(std::to_string(h) + "x" + std::to_string(v));
        {
            tiffcptool::TiffPtr tif = tiffcptool::openTiff(in, "w");
            ASSERT_NE(tif, nullptr);
            tiffcptool::setImageTags(tif.get(), img);
            TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
            TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, h, v);
            const tmsize_t size = TIFFStripSize(tif.get());
            std::vector<uint8_t> data(static_cast<size_t>(size));
            ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, data.data(), size), size);
        }
        EXPECT_TRUE(failsWith(runTiffcp({in, out}), 1,
                              "tiffcp: " + in +
                                  ": Can't copy/convert subsampled image."));
        EXPECT_FALSE(fileExists(out));
    }
}

/* A failure in a later input removes the whole output. */
TEST(TiffcpErrors, LaterInputFailureRemovesTheOutput)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_error_later_in.tif");
    const std::string bad = scratch.add("tool_tiffcp_error_later_bad.tif");
    const std::string out = scratch.add("tool_tiffcp_error_later_out.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(in, Image()));
    ASSERT_NO_FATAL_FAILURE(writeImage(bad, Image(), 1));
    ASSERT_NO_FATAL_FAILURE(pointPastEnd(bad, 1));
    EXPECT_TRUE(
        failsWith(runTiffcp({in, bad, out}), 1, bad + ": Error, can't read"));
    EXPECT_FALSE(fileExists(out));
    EXPECT_TRUE(failsWith(runTiffcp({in, "tool_tiffcp_no_such.tif", out}), 1,
                          "tool_tiffcp_no_such.tif"));
    EXPECT_FALSE(fileExists(out));
}

TEST(TiffcpErrors, OutputWhichIsADirectory)
{
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_error_dir_in.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(in, Image()));
    const std::string dir = scratch.add("tool_tiffcp_error_dir_out");
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    EXPECT_TRUE(failsWith(runTiffcp({in, dir}), 1, dir));
    EXPECT_TRUE(std::filesystem::is_directory(dir));
}

/* JPEG compressed YCbCr copied to JPEG keeps its subsampling and its
 * ReferenceBlackWhite. */
TEST(TiffcpErrors, JpegYCbCrRecompressionKeepsSubsampling)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is not configured";
    }
    ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiffcp_error_jj_in.tif");
    const std::string out = scratch.add("tool_tiffcp_error_jj_out.tif");
    const float blackWhite[6] = {16, 235, 128, 240, 128, 240};
    {
        tiffcptool::TiffPtr tif = tiffcptool::openTiff(in, "w");
        ASSERT_NE(tif, nullptr);
        Image img;
        img.width = 32;
        img.length = 16;
        img.spp = 3;
        img.rowsPerStrip = 16;
        tiffcptool::setImageTags(tif.get(), img);
        TIFFSetField(tif.get(), TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
        TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 2, 1);
        TIFFSetField(tif.get(), TIFFTAG_REFERENCEBLACKWHITE, blackWhite);
        TIFFSetField(tif.get(), TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    ASSERT_EQ(runTiffcp({in, out}).exitCode, 0);
    tiffcptool::TiffPtr tif = tiffcptool::openTiff(out);
    ASSERT_NE(tif, nullptr);
    uint16_t h = 0;
    uint16_t v = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, &h, &v), 1);
    EXPECT_EQ(h, 2);
    EXPECT_EQ(v, 1);
    const float *got = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_REFERENCEBLACKWHITE, &got), 1);
    for (int i = 0; i < 6; i++)
    {
        EXPECT_FLOAT_EQ(got[i], blackWhite[i]) << i;
    }
}

} // namespace
