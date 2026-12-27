/*
 * In-process tests of copy.c of thumbnail: the copying of the strips and the
 * tiles of an image as they are stored, and of a directory, with their
 * failures.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "thumbnail_internals.h"
#include "tool_allocation_refusal.h"

using namespace thumbnailinternals;
using tifftest::capture;

namespace
{

/* A copy function of copy.c. */
using Copy = int (*)(TIFF *, TIFF *);

class ThumbnailInternalsCopy : public ThumbnailState
{
  protected:
    void TearDown() override
    {
#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
        toolalloc::allowAll();
#endif
        ThumbnailState::TearDown();
    }

    /* Run @p copy, expecting @p result, nothing on standard output and
     * @p errors on standard error. */
    static void run(Copy copy, TIFF *in, TIFF *out, int result,
                    const std::string &errors = {})
    {
        int value = -1;
        const tifftest::Output output = capture([&] { value = copy(in, out); });
        EXPECT_EQ(value, result);
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, errors);
    }

    /* A bilevel image of 16 by 6 in strips of two rows. */
    static Image strips()
    {
        Image image = bilevel(16, 6, scatter(16, 6));
        image.rowsPerStrip = 2;
        return image;
    }

    /* An 8-bit grey image of 32 by 32, whose strip or tile the tests give
     * raw data of their own size. */
    static Bytes raw(size_t size)
    {
        Bytes bytes(size);
        for (size_t i = 0; i < size; i++)
        {
            bytes[i] = static_cast<uint8_t>(i * 7);
        }
        return bytes;
    }

    /* Set the tags of a 32 by 32 8-bit grey image in 16 by 16 tiles. */
    static void tileTags(TIFF *tif)
    {
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 32);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 32);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
    }

    /* A file of four tiles of @p size stored bytes each. */
    static Bytes tileFile(size_t size)
    {
        MemoryOutput out;
        tileTags(out.get());
        Bytes bytes = raw(size);
        for (uint32_t tile = 0; tile < 4; tile++)
        {
            bytes[0] = static_cast<uint8_t>(tile);
            EXPECT_EQ(TIFFWriteRawTile(out.get(), tile, bytes.data(),
                                       static_cast<tmsize_t>(size)),
                      static_cast<tmsize_t>(size));
        }
        EXPECT_TRUE(out.finish());
        return out.memory().data();
    }

    /* The stored tiles of @p tif, one after another. */
    static std::vector<Bytes> rawTiles(TIFF *tif)
    {
        std::vector<Bytes> tiles(TIFFNumberOfTiles(tif));
        for (uint32_t i = 0; i < tiles.size(); i++)
        {
            const auto size =
                static_cast<tmsize_t>(TIFFGetStrileByteCount(tif, i));
            Bytes bytes(static_cast<size_t>(size));
            if (TIFFReadRawTile(tif, i, bytes.data(), size) != size)
            {
                return {};
            }
            tiles[i] = bytes;
        }
        return tiles;
    }
};

TEST_F(ThumbnailInternalsCopy, StripsAreCopiedAsStored)
{
    MemoryInput in("in.tif", {strips()});
    MemoryOutput out;
    thumbnail_cpTags(in.get(), out.get());
    run(thumbnail_cpStrips, in.get(), out.get(), 1);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(rawStrips(out.get()), rawStrips(in.get()));
    EXPECT_EQ(rawStrips(out.get()).size(), 3U);
}

/* A stored strip which is larger than a decoded one makes the buffer grow. */
TEST_F(ThumbnailInternalsCopy, AStripLargerThanTheStripSizeGrowsTheBuffer)
{
    Image image = greyImage(8, 2, raw(40));
    MemoryInput in("in.tif", {image});
    ASSERT_EQ(TIFFStripSize(in.get()), 16);
    MemoryOutput out;
    thumbnail_cpTags(in.get(), out.get());
    run(thumbnail_cpStrips, in.get(), out.get(), 1);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(rawStrips(out.get()), std::vector<Bytes>{raw(40)});
}

TEST_F(ThumbnailInternalsCopy, AStripWhichCannotBeReadStopsTheCopy)
{
    Image image = strips();
    image.badStrip = 1;
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    thumbnail_cpTags(in.get(), out.get());
    run(thumbnail_cpStrips, in.get(), out.get(), 0);
    EXPECT_TRUE(in.libraryReported("Read error"));
}

TEST_F(ThumbnailInternalsCopy, AStripWhichCannotBeWrittenStopsTheCopy)
{
    MemoryInput in("in.tif", {strips()});
    MemoryOutput out;
    thumbnail_cpTags(in.get(), out.get());
    out.memory().failWritesAfter(0);
    run(thumbnail_cpStrips, in.get(), out.get(), 0);
    EXPECT_FALSE(out.library().errors().empty());
    out.memory().resetFaults();
}

/* A handle which has the image's size but no strips has no byte counts.
 * main() reads its input, which always has them. */
TEST_F(ThumbnailInternalsCopy, AnInputWithoutStripByteCountsIsReported)
{
    MemoryOutput in(1);
    TIFFSetFileName(in.get(), "in.tif");
    MemoryOutput out;
    tifftest::GlobalDiagnostics diagnostics;
    run(thumbnail_cpStrips, in.get(), out.get(), 0);
    EXPECT_TRUE(diagnostics.errorsContain("Strip byte counts are missing."));
}

TEST_F(ThumbnailInternalsCopy, AnInputWithoutTileByteCountsIsReported)
{
    MemoryOutput in;
    tileTags(in.get());
    TIFFSetFileName(in.get(), "in.tif");
    MemoryOutput out;
    tifftest::GlobalDiagnostics diagnostics;
    run(thumbnail_cpTiles, in.get(), out.get(), 0);
    EXPECT_TRUE(diagnostics.errorsContain("Tile byte counts are missing."));
}

TEST_F(ThumbnailInternalsCopy, TilesAreCopiedAsStored)
{
    for (const size_t size : {size_t{256}, size_t{300}})
    {
        /* the second is larger than a tile and makes the buffer grow */
        SCOPED_TRACE(size);
        const Bytes file = tileFile(size);
        MemoryInput in("in.tif", file);
        ASSERT_EQ(TIFFTileSize(in.get()), 256);
        MemoryOutput out;
        tileTags(out.get());
        run(thumbnail_cpTiles, in.get(), out.get(), 1);
        ASSERT_TRUE(out.finish());
        EXPECT_EQ(rawTiles(out.get()), rawTiles(in.get()));
        EXPECT_EQ(rawTiles(out.get()).size(), 4U);
    }
}

TEST_F(ThumbnailInternalsCopy, ATileWhichCannotBeReadOrWrittenStopsTheCopy)
{
    const Bytes file =
        convertertool::tiledFileBytes(greyImage(32, 32, raw(1024)), 16, 16, 2);
    MemoryInput bad("in.tif", file);
    MemoryOutput out;
    tileTags(out.get());
    run(thumbnail_cpTiles, bad.get(), out.get(), 0);
    EXPECT_TRUE(bad.libraryReported("Read error"));

    MemoryInput in("in.tif", tileFile(256));
    MemoryOutput failing;
    tileTags(failing.get());
    failing.memory().failWritesAfter(0);
    run(thumbnail_cpTiles, in.get(), failing.get(), 0);
    EXPECT_FALSE(failing.library().errors().empty());
    failing.memory().resetFaults();
}

TEST_F(ThumbnailInternalsCopy, ADirectoryIsItsTagsAndItsStrips)
{
    Image image = strips();
    image.entries = {asciiEntry(TIFFTAG_ARTIST, "an artist")};
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    run(thumbnail_cpIFD, in.get(), out.get(), 1);
    ASSERT_TRUE(out.finish());
    EXPECT_EQ(rawStrips(out.get()), rawStrips(in.get()));
    char *artist = nullptr;
    ASSERT_EQ(TIFFGetField(out.get(), TIFFTAG_ARTIST, &artist), 1);
    EXPECT_STREQ(artist, "an artist");
}

/* The table has no TileWidth or TileLength, so the copy of a tiled image is
 * stripped and no tile can be written.  main() refuses a tiled image before
 * it copies anything.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailInternalsCopy, ATiledDirectoryCannotBeCopied)
{
    const Bytes file = tileFile(256);
    MemoryInput in("in.tif", file);
    MemoryOutput out;
    run(thumbnail_cpIFD, in.get(), out.get(), 0);
    EXPECT_TRUE(
        out.library().errorsContain("Can not write tiles to a striped image"));
}

TEST_F(ThumbnailInternalsCopy, AFailedCopyFailsTheDirectory)
{
    Image image = strips();
    image.badStrip = 0;
    MemoryInput in("in.tif", {image});
    MemoryOutput out;
    run(thumbnail_cpIFD, in.get(), out.get(), 0);
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* Skip unless the definitions of tool_allocation_refusal.h are those which
 * the tool calls: a copy which works asks for @p size once. */
#define SKIP_UNLESS_REFUSABLE(copy, in, out, size)                             \
    do                                                                         \
    {                                                                          \
        toolalloc::count(size);                                                \
        run(copy, in, out, 1);                                                 \
        const int requests = toolalloc::counted();                             \
        toolalloc::allowAll();                                                 \
        if (requests != 1)                                                     \
        {                                                                      \
            GTEST_SKIP() << "the allocation cannot be interposed here";        \
        }                                                                      \
    } while (0)

TEST_F(ThumbnailInternalsCopy, AStripBufferWhichCannotBeAllocatedIsReported)
{
    MemoryInput in("in.tif", {strips()});
    const tmsize_t size = TIFFStripSize(in.get());
    MemoryOutput probe;
    thumbnail_cpTags(in.get(), probe.get());
    SKIP_UNLESS_REFUSABLE(thumbnail_cpStrips, in.get(), probe.get(), size);
    MemoryOutput out;
    thumbnail_cpTags(in.get(), out.get());
    tifftest::GlobalDiagnostics diagnostics;
    toolalloc::refuse(size);
    run(thumbnail_cpStrips, in.get(), out.get(), 0);
    EXPECT_TRUE(
        diagnostics.errorsContain("Can't allocate space for strip buffer."));
}

/* A buffer which cannot grow is reported in the same way, but the tool has
 * by then lost the pointer to the old one, which is never freed: the test
 * frees it.
 *
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(ThumbnailInternalsCopy, AStripBufferWhichCannotGrowIsReported)
{
    MemoryInput in("in.tif", {greyImage(8, 2, raw(40))});
    MemoryOutput probe;
    thumbnail_cpTags(in.get(), probe.get());
    SKIP_UNLESS_REFUSABLE(thumbnail_cpStrips, in.get(), probe.get(), 40);
    MemoryOutput out;
    thumbnail_cpTags(in.get(), out.get());
    tifftest::GlobalDiagnostics diagnostics;
    toolalloc::refuse(40);
    run(thumbnail_cpStrips, in.get(), out.get(), 0);
    EXPECT_TRUE(
        diagnostics.errorsContain("Can't allocate space for strip buffer."));
    EXPECT_NE(toolalloc::keptBlock, nullptr);
    _TIFFfree(toolalloc::keptBlock);
}

TEST_F(ThumbnailInternalsCopy, ATileBufferWhichCannotBeAllocatedIsReported)
{
    MemoryInput in("in.tif", tileFile(256));
    MemoryOutput probe;
    tileTags(probe.get());
    SKIP_UNLESS_REFUSABLE(thumbnail_cpTiles, in.get(), probe.get(), 256);
    MemoryOutput out;
    tileTags(out.get());
    tifftest::GlobalDiagnostics diagnostics;
    toolalloc::refuse(256);
    run(thumbnail_cpTiles, in.get(), out.get(), 0);
    EXPECT_TRUE(
        diagnostics.errorsContain("Can't allocate space for tile buffer."));
}

/* As for strips, the old buffer is lost. */
TEST_F(ThumbnailInternalsCopy, ATileBufferWhichCannotGrowIsReported)
{
    MemoryInput in("in.tif", tileFile(300));
    MemoryOutput probe;
    tileTags(probe.get());
    SKIP_UNLESS_REFUSABLE(thumbnail_cpTiles, in.get(), probe.get(), 300);
    MemoryOutput out;
    tileTags(out.get());
    tifftest::GlobalDiagnostics diagnostics;
    toolalloc::refuse(300);
    run(thumbnail_cpTiles, in.get(), out.get(), 0);
    EXPECT_TRUE(
        diagnostics.errorsContain("Can't allocate space for tile buffer."));
    EXPECT_NE(toolalloc::keptBlock, nullptr);
    _TIFFfree(toolalloc::keptBlock);
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

} // namespace
