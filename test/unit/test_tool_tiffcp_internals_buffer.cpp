/*
 * In-process tests of buffer.c of tiffcp: the routines which read an image
 * into one buffer and write it from there, called directly.  Their copies
 * between every layout are checked in test_tool_tiffcp_internals_copy.cpp;
 * here are the argument checks and the buffers themselves.  See
 * test_tool_tiffcp_internals.cpp.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::contains;
using tcptest::Layout;
using tcptest::makePixels;
using tcptest::MemoryTiff;
using tcptest::Pixels;
using tcptest::strips;
using tcptest::TiffcpState;
using tcptest::tiles;

namespace
{

class TiffcpInternalsBuffer : public TiffcpState
{
  protected:
    void TearDown() override
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
        }
        TiffcpState::TearDown();
    }

    void openInput(const Pixels &p, const Layout &layout)
    {
        close();
        tcptest::makeFile(file_, p, layout);
        tif_ = file_.open("r");
        ASSERT_NE(tif_, nullptr);
    }

    void openOutput(const Pixels &p, const Layout &layout)
    {
        close();
        tif_ = file_.open("w");
        ASSERT_NE(tif_, nullptr);
        tcptest::setTags(tif_, p, layout);
        tiffcp_tilewidth = layout.tileWidth;
        tiffcp_tilelength = layout.tileLength;
    }

    void close()
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
            tif_ = nullptr;
        }
    }

    MemoryTiff file_;
    TIFF *tif_ = nullptr;
};

/* The rows of an image of 8-bit samples as one contiguous buffer. */
std::vector<uint8_t> contiguous(const Pixels &p)
{
    std::vector<uint8_t> bytes(p.samples.size());
    for (size_t i = 0; i < bytes.size(); i++)
    {
        bytes[i] = static_cast<uint8_t>(p.samples[i]);
    }
    return bytes;
}

/* All four readers give the same contiguous buffer. */
TEST_F(TiffcpInternalsBuffer, ReadersFillAContiguousBuffer)
{
    const Pixels source = makePixels(21, 11, 8, 3);
    struct
    {
        Layout layout;
        readFunc read;
    } const cases[] = {
        {strips(PLANARCONFIG_CONTIG, 4), tiffcp_readContigStripsIntoBuffer},
        {strips(PLANARCONFIG_SEPARATE, 4), tiffcp_readSeparateStripsIntoBuffer},
        {tiles(PLANARCONFIG_CONTIG), tiffcp_readContigTilesIntoBuffer},
        {tiles(PLANARCONFIG_SEPARATE), tiffcp_readSeparateTilesIntoBuffer},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.layout.planar) + " " +
                     std::to_string(c.layout.tileWidth));
        ASSERT_NO_FATAL_FAILURE(openInput(source, c.layout));
        std::vector<uint8_t> buffer(21 * 11 * 3, 0xee);
        ASSERT_EQ(c.read(tif_, buffer.data(), 11, 21, 3), 1);
        EXPECT_EQ(buffer, contiguous(source));
    }
}

/* The strip writers take the rows per strip from the output's tags, and
 * leave it in the tool's variable. */
TEST_F(TiffcpInternalsBuffer, StripWritersUseTheOutputsRowsPerStrip)
{
    const Pixels source = makePixels(21, 11, 8, 3);
    std::vector<uint8_t> buffer = contiguous(source);
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        SCOPED_TRACE(planar);
        ASSERT_NO_FATAL_FAILURE(openOutput(source, strips(planar, 4)));
        tiffcp_rowsperstrip = 999;
        const writeFunc write = planar == PLANARCONFIG_CONTIG
                                    ? tiffcp_writeBufferToContigStrips
                                    : tiffcp_writeBufferToSeparateStrips;
        ASSERT_EQ(write(tif_, buffer.data(), 11, 21, 3), 1);
        EXPECT_EQ(tiffcp_rowsperstrip, 4u);
        close();
        Pixels got;
        tcptest::readFile(file_, got);
        EXPECT_TRUE(got == source);
    }
}

TEST_F(TiffcpInternalsBuffer, ImageCopiesThroughTheFunctionsGiven)
{
    const Pixels source = makePixels(8, 6, 8, 1);
    ASSERT_NO_FATAL_FAILURE(openInput(source, strips()));
    /* A reader which fails stops the copy before the writer. */
    const readFunc refuse = [](TIFF *, uint8_t *, uint32_t, uint32_t, tsample_t)
    { return 0; };
    const writeFunc never = [](TIFF *, uint8_t *, uint32_t, uint32_t, tsample_t)
    {
        ADD_FAILURE() << "written";
        return 1;
    };
    EXPECT_EQ(tiffcp_cpImage(tif_, tif_, refuse, never, 6, 8, 1), 0);
    /* Otherwise the writer's result is returned. */
    const writeFunc result = [](TIFF *, uint8_t *, uint32_t, uint32_t,
                                tsample_t) { return 7; };
    EXPECT_EQ(tiffcp_cpImage(tif_, tif_, tiffcp_readContigStripsIntoBuffer,
                             result, 6, 8, 1),
              7);
    EXPECT_TRUE(errors().empty());
}

/* See issue #1323.  An image of no rows
 * is reported as an integer overflow.  The library does not open such a
 * file, so this is reached only by calling the function. */
TEST_F(TiffcpInternalsBuffer, AnEmptyImageIsReportedAsAnOverflow)
{
    ASSERT_NO_FATAL_FAILURE(openInput(makePixels(8, 6, 8, 1), strips()));
    EXPECT_EQ(tiffcp_cpImage(tif_, tif_, tiffcp_readContigStripsIntoBuffer,
                             tiffcp_writeBufferToContigStrips, 0, 8, 1),
              0);
    ASSERT_EQ(errors().size(), 1u);
    EXPECT_TRUE(contains(errors()[0],
                         "Error, no space for image buffer - integer overflow"))
        << errors()[0];
}

TEST_F(TiffcpInternalsBuffer, AnImageBufferOverTheLimit)
{
    ASSERT_NO_FATAL_FAILURE(openInput(makePixels(8, 6, 8, 1), strips()));
    tiffcp_maxMalloc = 47;
    testing::internal::CaptureStderr();
    EXPECT_EQ(tiffcp_cpImage(tif_, tif_, tiffcp_readContigStripsIntoBuffer,
                             tiffcp_writeBufferToContigStrips, 6, 8, 1),
              0);
    EXPECT_TRUE(contains(testing::internal::GetCapturedStderr(),
                         "allocation of 48 bytes"));
    ASSERT_EQ(errors().size(), 1u);
    EXPECT_TRUE(
        contains(errors()[0], "Error, can't allocate space for image buffer"));
}

TEST_F(TiffcpInternalsBuffer, SeparateStripsNeedSamplesOfWholeBytes)
{
    ASSERT_NO_FATAL_FAILURE(
        openInput(makePixels(8, 6, 4, 3), strips(PLANARCONFIG_SEPARATE)));
    std::vector<uint8_t> buffer(8 * 6 * 3, 0);
    EXPECT_EQ(tiffcp_readSeparateStripsIntoBuffer(tif_, buffer.data(), 6, 8, 3),
              0);
    ASSERT_EQ(errors().size(), 1u);
    EXPECT_TRUE(contains(errors()[0],
                         "Error, cannot handle BitsPerSample=4 with 3 "
                         "samples/pixel in readSeparateStripsIntoBuffer"))
        << errors()[0];
    /* No samples, no rows to read. */
    EXPECT_EQ(tiffcp_readSeparateStripsIntoBuffer(tif_, buffer.data(), 6, 8, 0),
              0);
}

TEST_F(TiffcpInternalsBuffer, SeparateTilesNeedSamplesOfWholeBytes)
{
    ASSERT_NO_FATAL_FAILURE(
        openInput(makePixels(32, 16, 4, 1), tiles(PLANARCONFIG_SEPARATE)));
    std::vector<uint8_t> buffer(16 * 16, 0);
    EXPECT_EQ(
        tiffcp_readSeparateTilesIntoBuffer(tif_, buffer.data(), 16, 32, 1), 0);
    ASSERT_EQ(errors().size(), 1u);
    EXPECT_TRUE(contains(errors()[0],
                         "Error, cannot handle BitsPerSample that is not a "
                         "multiple of 8"))
        << errors()[0];
}

/* See issue #1323.  Separate tiles wider
 * than the image (all samples of a tile row together) are refused, although
 * the reader clips tiles at the right edge. */
TEST_F(TiffcpInternalsBuffer, SeparateTilesWiderThanTheImageAreRefused)
{
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        SCOPED_TRACE(spp);
        ASSERT_NO_FATAL_FAILURE(openInput(
            makePixels(10, 6, 8, spp), tiles(PLANARCONFIG_SEPARATE, 16, 16)));
        errors().clear();
        std::vector<uint8_t> buffer(size_t{10} * 6 * spp, 0);
        EXPECT_EQ(
            tiffcp_readSeparateTilesIntoBuffer(tif_, buffer.data(), 6, 10, spp),
            0);
        ASSERT_EQ(errors().size(), 1u);
        EXPECT_TRUE(contains(errors()[0],
                             "Error, image raster scan line size is too large"))
            << errors()[0];
    }
}

/* A tile row of all samples too long for 32 bits. */
TEST_F(TiffcpInternalsBuffer, ASampleCountWhichOverflowsTheTileRow)
{
    ASSERT_NO_FATAL_FAILURE(openInput(
        makePixels(32, 16, 8, 1), tiles(PLANARCONFIG_SEPARATE, 1u << 17, 16)));
    std::vector<uint8_t> buffer(32 * 16, 0);
    EXPECT_EQ(
        tiffcp_readSeparateTilesIntoBuffer(tif_, buffer.data(), 16, 32, 0x8000),
        0);
    EXPECT_TRUE(tcptest::anyContains(errors(), "that much samples"))
        << (errors().empty() ? std::string() : errors().back());
}

/* A handle without an image size has no scanlines to read. */
TEST_F(TiffcpInternalsBuffer, SeparateStripsWithoutAScanlineSize)
{
    tif_ = file_.open("w");
    ASSERT_NE(tif_, nullptr);
    uint8_t buffer[1] = {0xee};
    EXPECT_EQ(tiffcp_readSeparateStripsIntoBuffer(tif_, buffer, 1, 1, 1), 0);
    EXPECT_EQ(buffer[0], 0xee);
}

/* No samples per pixel: nothing to interleave. */
TEST_F(TiffcpInternalsBuffer, SeparateTilesWithoutSamples)
{
    ASSERT_NO_FATAL_FAILURE(
        openInput(makePixels(32, 16, 8, 1), tiles(PLANARCONFIG_SEPARATE)));
    std::vector<uint8_t> buffer(32 * 16, 0);
    EXPECT_EQ(
        tiffcp_readSeparateTilesIntoBuffer(tif_, buffer.data(), 16, 32, 0), 0);
    EXPECT_TRUE(tcptest::anyContains(errors(), "Error, invalid sample size"));
}

/* The routines which have a buffer of their own, besides the image's. */
TEST_F(TiffcpInternalsBuffer, TheirOwnBuffersAreLimited)
{
    const Pixels source = makePixels(32, 16, 8, 3);
    std::vector<uint8_t> buffer(32 * 16 * 3, 0);
    const struct
    {
        Layout layout;
        readFunc read;
        writeFunc write;
    } cases[] = {
        {strips(PLANARCONFIG_SEPARATE), tiffcp_readSeparateStripsIntoBuffer,
         tiffcp_writeBufferToSeparateStrips},
        {tiles(PLANARCONFIG_CONTIG), tiffcp_readContigTilesIntoBuffer,
         tiffcp_writeBufferToContigTiles},
        {tiles(PLANARCONFIG_SEPARATE), tiffcp_readSeparateTilesIntoBuffer,
         tiffcp_writeBufferToSeparateTiles},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.layout.planar) + " " +
                     std::to_string(c.layout.tileWidth));
        tiffcp_maxMalloc = 0;
        ASSERT_NO_FATAL_FAILURE(openInput(source, c.layout));
        tiffcp_maxMalloc = 1;
        testing::internal::CaptureStderr();
        EXPECT_EQ(c.read(tif_, buffer.data(), 16, 32, 3), 0);
        const std::string read = testing::internal::GetCapturedStderr();
        EXPECT_TRUE(contains(read, "MemoryLimitError")) << read;
        ASSERT_NO_FATAL_FAILURE(openOutput(source, c.layout));
        testing::internal::CaptureStderr();
        EXPECT_EQ(c.write(tif_, buffer.data(), 16, 32, 3), 0);
        const std::string written = testing::internal::GetCapturedStderr();
        EXPECT_TRUE(contains(written, "MemoryLimitError")) << written;
    }
}

/* A width which is larger than the file's rows does not take the tile
 * routines past the end of a row. */
TEST_F(TiffcpInternalsBuffer, TilesStopAtTheEndOfTheRow)
{
    const Pixels source = makePixels(32, 16, 8, 3);
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        SCOPED_TRACE(planar);
        ASSERT_NO_FATAL_FAILURE(openInput(source, tiles(planar)));
        std::vector<uint8_t> buffer(size_t{32} * 16 * 3, 0xee);
        const readFunc read = planar == PLANARCONFIG_CONTIG
                                  ? tiffcp_readContigTilesIntoBuffer
                                  : tiffcp_readSeparateTilesIntoBuffer;
        ASSERT_EQ(read(tif_, buffer.data(), 16, 64, 3), 1);
        EXPECT_EQ(buffer, contiguous(source));

        ASSERT_NO_FATAL_FAILURE(openOutput(source, tiles(planar)));
        const writeFunc write = planar == PLANARCONFIG_CONTIG
                                    ? tiffcp_writeBufferToContigTiles
                                    : tiffcp_writeBufferToSeparateTiles;
        ASSERT_EQ(write(tif_, buffer.data(), 16, 64, 3), 1);
        ASSERT_EQ(TIFFWriteDirectory(tif_), 1);
        close();
        Pixels got;
        tcptest::readFile(file_, got);
        EXPECT_TRUE(got == source);
    }
}

/* The separate writers need BitsPerSample to be set on the output. */
TEST_F(TiffcpInternalsBuffer, SeparateWritersWithoutBitsPerSample)
{
    std::vector<uint8_t> buffer(32 * 16, 0);
    for (const bool tiled : {false, true})
    {
        SCOPED_TRACE(tiled);
        close();
        errors().clear();
        tif_ = file_.open("w");
        ASSERT_NE(tif_, nullptr);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, 32u), 1);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, 16u), 1);
        ASSERT_EQ(
            TIFFSetField(tif_, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
        if (tiled)
        {
            ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILEWIDTH, 16u), 1);
            ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILELENGTH, 16u), 1);
        }
        const writeFunc write = tiled ? tiffcp_writeBufferToSeparateTiles
                                      : tiffcp_writeBufferToSeparateStrips;
        EXPECT_EQ(write(tif_, buffer.data(), 16, 32, 1), 0);
        EXPECT_TRUE(
            tcptest::anyContains(errors(), "Error, cannot read BitsPerSample"))
            << (errors().empty() ? std::string() : errors().back());
    }
}

/* A handle whose tags claim rows of more than 4 GiB.  No data is needed,
 * so the tags are set on a handle open for writing. */
class TiffcpInternalsHugeRow : public TiffcpInternalsBuffer
{
  protected:
    void openHuge()
    {
        close();
        tif_ = file_.open("w8");
        ASSERT_NE(tif_, nullptr);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, UINT32_MAX), 1);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, 16u), 1);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 32), 1);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILEWIDTH, 16u), 1);
        ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILELENGTH, 16u), 1);
    }
};

/* The tile reader computes row sizes in 32 bits. */
TEST_F(TiffcpInternalsHugeRow, ARowTooLongForTheTileReader)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "such sizes do not fit this platform's tmsize_t";
    }
    ASSERT_NO_FATAL_FAILURE(openHuge());
    std::vector<uint8_t> buffer(16, 0);
    errors().clear();
    /* See issue #1323.  The overflow is
     * reported, but the function then succeeds having read nothing.  The
     * tool cannot get here without -m 0, as the image buffer is larger than
     * the default limit. */
    EXPECT_EQ(tiffcp_readContigTilesIntoBuffer(tif_, buffer.data(), 16, 16, 1),
              1);
    EXPECT_TRUE(tcptest::anyContains(errors(), "Integer overflow"));
    EXPECT_EQ(buffer, std::vector<uint8_t>(16, 0));
}

TEST_F(TiffcpInternalsHugeRow, AnImageBufferTooLargeForASize)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "such sizes do not fit this platform's tmsize_t";
    }
    ASSERT_NO_FATAL_FAILURE(openHuge());
    errors().clear();
    EXPECT_EQ(tiffcp_cpImage(tif_, tif_, tiffcp_readContigTilesIntoBuffer,
                             tiffcp_writeBufferToContigStrips, UINT32_MAX,
                             UINT32_MAX, 1),
              0);
    EXPECT_TRUE(tcptest::anyContains(errors(), "image buffer"))
        << (errors().empty() ? std::string() : errors().back());
}

} // namespace
