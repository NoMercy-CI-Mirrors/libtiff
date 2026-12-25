/*
 * Black-box tests of what the tiffinfo command-line tool does when a read,
 * an allocation or an open fails; see test_tool_tiffinfo.cpp.
 */

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiffio.h"
#include "tool_tiffinfo.h"

using namespace tiffinfotool;
using tifftest::RawTiff;
using tifftest::ToolResult;

/* The tool is built with the flags of the tests, so a sanitizer here means
 * one there.  A sanitizer with an allocator of its own (AddressSanitizer,
 * MemorySanitizer, which CI's msan job uses, and their relatives) ends a
 * process which asks for more memory than it can give, where malloc() would
 * return NULL.  GCC names them with macros, Clang with __has_feature(). */
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_HWADDRESS__) ||        \
    defined(__SANITIZE_THREAD__)
#define TIFFINFO_TEST_SANITIZER_ALLOCATOR 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(hwaddress_sanitizer) ||  \
    __has_feature(memory_sanitizer) || __has_feature(thread_sanitizer)
#define TIFFINFO_TEST_SANITIZER_ALLOCATOR 1
#endif
#endif

namespace
{

/* The lines of the dump which name a strip or tile. */
std::vector<std::string> headings(const std::string &text)
{
    std::vector<std::string> found;
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        const std::string line = text.substr(start, end - start);
        if (line.rfind("Strip ", 0) == 0 || line.rfind("Tile ", 0) == 0)
        {
            found.push_back(line);
        }
        start = end + 1;
    }
    return found;
}

/* The lines which the tool itself writes about raw data it cannot read;
 * the library's own messages come between them. */
std::vector<std::string> readFailures(const std::string &errors)
{
    std::vector<std::string> found;
    size_t start = 0;
    while (start < errors.size())
    {
        size_t end = errors.find('\n', start);
        if (end == std::string::npos)
        {
            end = errors.size();
        }
        const std::string line = errors.substr(start, end - start);
        if (line.rfind("Error reading ", 0) == 0)
        {
            found.push_back(line);
        }
        start = end + 1;
    }
    return found;
}

using Lines = std::vector<std::string>;

/* The headings printed with `options`; the run must fail. */
Lines failingDump(const std::vector<std::string> &options,
                  const std::string &path, ToolResult *result = nullptr)
{
    ToolResult own;
    ToolResult &run = result != nullptr ? *result : own;
    const std::string dump = dumpOf(options, path, &run);
    EXPECT_EQ(run.exitCode, 1) << run.errors;
    EXPECT_FALSE(run.signalled);
    return headings(dump);
}

TEST(TiffinfoReadErrors, ContiguousStripsStopAtTheFirstError)
{
    const TempFile file("tiffinfo-err-strips.tif");
    Layout layout;
    layout.length = 3;
    layout.rowsPerStrip = 1;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        file.path(), layout, {Bytes(4, 1), missingChunk(4), Bytes(4, 3)}, {1}));

    ToolResult result;
    EXPECT_EQ(failingDump({"-d"}, file.path(), &result), Lines{"Strip 0:"});
    /* With mmap the library names the strip, without it the row. */
    EXPECT_NE(result.errors.find("got 0 bytes, expected 4."), std::string::npos)
        << result.errors;
    EXPECT_EQ(failingDump({"-d", "-i"}, file.path()),
              (Lines{"Strip 0:", "Strip 2:"}));
    EXPECT_EQ(failingDump({"-D"}, file.path()), Lines{});
    EXPECT_EQ(failingDump({"-D", "-i"}, file.path()), Lines{});
    /* Nothing is read without -D or -d. */
    const ToolResult listing = runTiffinfo({"-i", file.path()});
    EXPECT_EQ(listing.exitCode, 0) << listing.errors;
    EXPECT_EQ(listing.errors, "");
}

/* TODO(maintainer): cite the issue number once filed.  Without -i, an error
 * ends only the samples of the row it is in: later rows are still read. */
TEST(TiffinfoReadErrors, SeparateStripsGoOnToTheNextRow)
{
    const TempFile file("tiffinfo-err-sepstrips.tif");
    Layout layout;
    layout.spp = 2;
    layout.planar = PLANARCONFIG_SEPARATE;
    layout.rowsPerStrip = 1;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        file.path(), layout,
        {missingChunk(4), Bytes(4, 1), Bytes(4, 2), Bytes(4, 3)}, {0}));

    EXPECT_EQ(failingDump({"-d"}, file.path()),
              (Lines{"Strip 1:", "Strip 3:"}));
    EXPECT_EQ(failingDump({"-d", "-i"}, file.path()),
              (Lines{"Strip 2:", "Strip 1:", "Strip 3:"}));
}

/* A 32x32 image of 16x16 one-bit tiles, of which tile `bad` is missing. */
void writeTiles(const std::string &path, uint16_t spp, size_t bad)
{
    Layout layout;
    layout.width = 32;
    layout.length = 32;
    layout.bps = 1;
    layout.spp = spp;
    layout.planar = spp > 1 ? PLANARCONFIG_SEPARATE : PLANARCONFIG_CONTIG;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    writeImage(path, layout, std::vector<Bytes>(size_t{4} * spp, Bytes(32, 0)),
               {bad});
}

/* TODO(maintainer): cite the issue number once filed.  Without -i, an error
 * ends only the row of tiles it is in. */
TEST(TiffinfoReadErrors, ContiguousTilesGoOnToTheNextRow)
{
    const TempFile file("tiffinfo-err-tiles.tif");
    ASSERT_NO_FATAL_FAILURE(writeTiles(file.path(), 1, 0));

    ToolResult result;
    EXPECT_EQ(failingDump({"-d"}, file.path(), &result),
              (Lines{"Tile (16,0):", "Tile (16,16):"}));
    EXPECT_NE(result.errors.find("tile 0; got 0 bytes, expected 32."),
              std::string::npos)
        << result.errors;
    EXPECT_EQ(failingDump({"-d", "-i"}, file.path()),
              (Lines{"Tile (0,16):", "Tile (16,0):", "Tile (16,16):"}));
}

/* TODO(maintainer): cite the issue number once filed.  Without -i, an error
 * ends only the samples of the tile position it is in. */
TEST(TiffinfoReadErrors, SeparateTilesGoOnToTheNextPosition)
{
    const TempFile file("tiffinfo-err-septiles.tif");
    ASSERT_NO_FATAL_FAILURE(writeTiles(file.path(), 2, 0));

    EXPECT_EQ(failingDump({"-d"}, file.path()),
              (Lines{"Tile (0,16,0):", "Tile (0,16,1):", "Tile (16,0,0):",
                     "Tile (16,0,1):", "Tile (16,16,0):", "Tile (16,16,1):"}));
    EXPECT_EQ(failingDump({"-d", "-i"}, file.path()),
              (Lines{"Tile (0,0,1):", "Tile (0,16,0):", "Tile (0,16,1):",
                     "Tile (16,0,0):", "Tile (16,0,1):", "Tile (16,16,0):",
                     "Tile (16,16,1):"}));
}

TEST(TiffinfoReadErrors, RawStripsStopAtTheFirstError)
{
    const TempFile file("tiffinfo-err-raw.tif");
    Layout layout;
    layout.length = 4;
    layout.rowsPerStrip = 1;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        file.path(), layout,
        {Bytes(4, 1), missingChunk(4), missingChunk(4), Bytes(4, 4)}, {1, 2}));

    ToolResult result;
    EXPECT_EQ(failingDump({"-r", "-d"}, file.path(), &result),
              Lines{"Strip 0:"});
    EXPECT_EQ(readFailures(result.errors), Lines{"Error reading strip 1"})
        << result.errors;
    EXPECT_EQ(failingDump({"-r", "-d", "-i"}, file.path(), &result),
              (Lines{"Strip 0:", "Strip 3:"}));
    EXPECT_EQ(readFailures(result.errors),
              (Lines{"Error reading strip 1", "Error reading strip 2"}))
        << result.errors;
    EXPECT_EQ(failingDump({"-r", "-D", "-i"}, file.path()), Lines{});
    /* -r alone reads nothing, so finds nothing wrong. */
    const ToolResult alone = runTiffinfo({"-r", file.path()});
    EXPECT_EQ(alone.exitCode, 0) << alone.errors;
    EXPECT_EQ(alone.errors, "");
}

TEST(TiffinfoReadErrors, RawTilesStopAtTheFirstError)
{
    const TempFile file("tiffinfo-err-rawtiles.tif");
    ASSERT_NO_FATAL_FAILURE(writeTiles(file.path(), 1, 1));

    ToolResult result;
    EXPECT_EQ(failingDump({"-r", "-d"}, file.path(), &result),
              Lines{"Tile 0:"});
    EXPECT_EQ(readFailures(result.errors), Lines{"Error reading tile 1"})
        << result.errors;
    EXPECT_EQ(failingDump({"-r", "-d", "-i"}, file.path(), &result),
              (Lines{"Tile 0:", "Tile 2:", "Tile 3:"}));
    EXPECT_EQ(readFailures(result.errors), Lines{"Error reading tile 1"})
        << result.errors;
}

/* A read error ends neither the listing of the file nor, later, the reading
 * of the next directory. */
TEST(TiffinfoReadErrors, LaterDirectoriesAreStillRead)
{
    const TempFile file("tiffinfo-err-dirs.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    layout.rowsPerStrip = 1;
    addImage(raw, layout, {missingChunk(4), Bytes(4, 1)}, {0});
    addImage(raw, layout, {Bytes(4, 2), Bytes(4, 3)});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    const ToolResult result = runTiffinfo({"-d", file.path()});
    EXPECT_EQ(result.exitCode, 1);
    expectInOrder(result.output,
                  {"=== TIFF directory 0 ===", "=== TIFF directory 1 ===",
                   "Strip 0:\n 02 02 02 02\nStrip 1:\n 03 03 03 03\n"});
    EXPECT_EQ(countOf(result.output, "Strip 0:"), 1U) << result.output;
}

TEST(TiffinfoReadErrors, UnknownCompressionFailsOnlyWhenDecoding)
{
    const TempFile file("tiffinfo-err-codec.tif");
    Layout layout;
    layout.rowsPerStrip = 1;
    layout.compression = 60000;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {Bytes(4, 1), Bytes(4, 2)}));

    const ToolResult listing = runTiffinfo({file.path()});
    EXPECT_EQ(listing.exitCode, 0) << listing.errors;
    EXPECT_EQ(listing.errors, "");

    ToolResult result;
    EXPECT_EQ(failingDump({"-d"}, file.path(), &result), Lines{});
    EXPECT_EQ(countOf(result.errors, "Compression scheme 60000"), 1U)
        << result.errors;
    EXPECT_EQ(failingDump({"-d", "-i"}, file.path(), &result), Lines{});
    EXPECT_EQ(countOf(result.errors, "Compression scheme 60000"), 2U)
        << result.errors;
}

/* A file cut short loses its directory, which libtiff writes last, or, if
 * the directory comes first, its data. */
TEST(TiffinfoReadErrors, TruncatedFile)
{
    const TempFile cut("tiffinfo-err-cut.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    addImage(raw, layout, {Bytes(8, 1)});
    const Bytes bytes(raw.bytes().begin(), raw.bytes().begin() + 20);
    ASSERT_NO_FATAL_FAILURE(writeBytes(cut.path(), bytes));
    for (const std::vector<std::string> &args :
         {std::vector<std::string>{cut.path()},
          {"-i", "-D", cut.path()},
          {"-0", cut.path()}})
    {
        const ToolResult result = runTiffinfo(args);
        EXPECT_EQ(result.exitCode, 1);
        EXPECT_FALSE(result.signalled);
        EXPECT_EQ(result.output, "");
        EXPECT_NE(result.errors.find("Failed to read directory at offset 16."),
                  std::string::npos)
            << result.errors;
    }

    /* Two strips whose data would follow the directory.  Only the dump
     * without -i is checked here. */
    const TempFile tail("tiffinfo-err-tail.tif");
    layout.rowsPerStrip = 1;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        tail.path(), layout, {missingChunk(4), missingChunk(4)}, {0, 1}));
    const ToolResult listing = runTiffinfo({tail.path()});
    EXPECT_EQ(listing.exitCode, 0) << listing.errors;
    EXPECT_EQ(failingDump({"-d"}, tail.path()), Lines{});
}

/* TODO(maintainer): cite the issue number once filed.  When the library
 * refuses to open a file with no more than a warning, tiffinfo prints
 * nothing and succeeds. */
TEST(TiffinfoReadErrors, SilentOpenFailureExitsZero)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "seen only with 64-bit sizes";
    }
    const TempFile file("tiffinfo-err-silent.tif");
    Layout layout;
    layout.width = 0xFFFFFFFFU;
    layout.length = 0xFFFFFFFFU;
    layout.bps = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(file.path(), layout, {Bytes(4, 0)}));
    /* Confirm the premise: the library does not open the file. */
    {
        tifftest::ErrorCapture capture;
        TIFF *tif = TIFFOpenExt(file.path().c_str(), "rc", capture.options());
        if (tif != nullptr)
        {
            TIFFClose(tif);
            FAIL() << "the library opens the file";
        }
        EXPECT_TRUE(capture.errors().empty());
    }

    const ToolResult result = runTiffinfo({file.path()});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_EQ(result.output, "");
    EXPECT_NE(result.errors.find("Warning"), std::string::npos)
        << result.errors;
}

/* The limit is on one allocation: a strip of exactly 1 MiB passes. */
TEST(TiffinfoMemory, AStripOfExactlyTheLimitIsRead)
{
    const TempFile file("tiffinfo-mem-exact.tif");
    Layout layout;
    layout.width = 1024;
    layout.length = 1024;
    ASSERT_NO_FATAL_FAILURE(
        writeImage(file.path(), layout, {Bytes(1024 * 1024, 0)}));

    for (const std::vector<std::string> &args :
         {std::vector<std::string>{"-D", "-M", "1", file.path()},
          {"-r", "-D", "-M", "1", file.path()}})
    {
        const ToolResult result = runTiffinfo(args);
        EXPECT_EQ(result.exitCode, 0);
        EXPECT_EQ(result.errors, "");
    }
}

/* Each of the six readers refuses a strip or tile over the limit, before
 * reading it, and goes on to the next directory. */
TEST(TiffinfoMemory, EveryReaderRefusesAChunkOverTheLimit)
{
    struct Case
    {
        const char *name;
        uint16_t spp;
        uint16_t planar;
        bool tiled;
    };
    const Case cases[] = {
        {"contiguous strips", 1, PLANARCONFIG_CONTIG, false},
        {"separate strips", 2, PLANARCONFIG_SEPARATE, false},
        {"contiguous tiles", 1, PLANARCONFIG_CONTIG, true},
        {"separate tiles", 2, PLANARCONFIG_SEPARATE, true},
    };
    const TempFile file("tiffinfo-mem-over.tif");
    for (const Case &c : cases)
    {
        Layout layout;
        layout.width = 1024;
        layout.length = 1040;
        layout.spp = c.spp;
        layout.planar = c.planar;
        if (c.tiled)
        {
            layout.tileWidth = 1024;
            layout.tileLength = 1040;
        }
        RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
        const std::vector<Bytes> chunks(c.spp, Bytes(size_t{1024} * 1040, 0));
        addImage(raw, layout, chunks);
        addImage(raw, layout, chunks);
        ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

        const std::string refusal =
            "Memory allocation attempt 1064960 over memory limit (1048576)\n";
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{"-D"}, {"-d"}, {"-r", "-d"}})
        {
            std::vector<std::string> args = options;
            args.insert(args.end(), {"-M", "1", file.path()});
            const ToolResult result = runTiffinfo(args);
            EXPECT_EQ(result.exitCode, 1) << c.name;
            EXPECT_EQ(result.errors, refusal + refusal) << c.name;
            EXPECT_EQ(countOf(result.output, "=== TIFF directory"), 2U)
                << c.name;
            EXPECT_EQ(headings(result.output), Lines{}) << c.name;
        }
    }
}

/* A raw reader refuses only the chunk which is too large: those before it
 * are printed, and those after it are not read, even with -i. */
TEST(TiffinfoMemory, RawReadersStopAtTheRefusedChunk)
{
    const TempFile file("tiffinfo-mem-raw.tif");
    Layout layout;
    layout.length = 3;
    layout.rowsPerStrip = 1;
    layout.compression = 60000;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        file.path(), layout,
        {Bytes(4, 1), Bytes(size_t{1024} * 1024 + 1, 2), Bytes(4, 3)}));

    ToolResult result;
    EXPECT_EQ(failingDump({"-r", "-d", "-i", "-M", "1"}, file.path(), &result),
              Lines{"Strip 0:"});
    EXPECT_EQ(result.errors, "Memory allocation attempt 1048577 over memory "
                             "limit (1048576)\n");

    const TempFile tiled("tiffinfo-mem-rawtile.tif");
    layout.width = 48;
    layout.length = 16;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    ASSERT_NO_FATAL_FAILURE(writeImage(
        tiled.path(), layout,
        {Bytes(4, 1), Bytes(size_t{1024} * 1024 + 1, 2), Bytes(4, 3)}));
    EXPECT_EQ(failingDump({"-r", "-d", "-i", "-M", "1"}, tiled.path(), &result),
              Lines{"Tile 0:"});
    EXPECT_EQ(result.errors, "Memory allocation attempt 1048577 over memory "
                             "limit (1048576)\n");
}

/* With no limit (-M 0), a buffer which cannot be had is reported.  Each
 * image is 2^28 pixels square, in strips or in one tile of that size, so
 * that the buffer is 2^56 bytes. */
TEST(TiffinfoMemory, FailedBufferAllocationIsReported)
{
#ifdef TIFFINFO_TEST_SANITIZER_ALLOCATOR
    GTEST_SKIP() << "the sanitizer ends a process asking for this much";
#else
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes do not fit in 32 bits";
    }
    struct Case
    {
        const char *name;
        uint16_t spp;
        uint16_t planar;
        uint32_t tile;
        const char *bytes;
    };
    const Case cases[] = {
        {"contiguous strips", 1, PLANARCONFIG_CONTIG, 0, "72057594037927936"},
        {"separate strips", 2, PLANARCONFIG_SEPARATE, 0, "72057594037927936"},
        {"contiguous tiles", 1, PLANARCONFIG_CONTIG, 1U << 28,
         "72057594037927936"},
        {"separate tiles", 2, PLANARCONFIG_SEPARATE, 1U << 28,
         "72057594037927936"},
    };
    const TempFile file("tiffinfo-mem-alloc.tif");
    for (const Case &c : cases)
    {
        Layout layout;
        layout.width = 1U << 28;
        layout.length = 1U << 28;
        layout.spp = c.spp;
        layout.planar = c.planar;
        layout.tileWidth = c.tile;
        layout.tileLength = c.tile;
        ASSERT_NO_FATAL_FAILURE(writeImage(
            file.path(), layout, std::vector<Bytes>(c.spp, Bytes(4, 0))));

        const ToolResult result = runTiffinfo({"-M", "0", "-D", file.path()});
        EXPECT_EQ(result.exitCode, 1) << c.name;
        EXPECT_FALSE(result.signalled) << c.name;
        EXPECT_TRUE(hasLine(result.errors, std::string("Cannot allocate ") +
                                               c.bytes + " bytes."))
            << c.name << ": " << result.errors;
    }
#endif
}

/* A BigTIFF with one strip or tile which declares `count` bytes. */
void writeDeclaredCount(const std::string &path, bool tiled, uint64_t count)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::bigtiff);
    const Bytes data(8, 0);
    const uint64_t offset = raw.addData(data.data(), data.size());
    const std::vector<RawTiff::Entry> common = {
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {16}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {16}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {60000}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
        raw.entryLong8(tiled ? TIFFTAG_TILEOFFSETS : TIFFTAG_STRIPOFFSETS,
                       {offset}),
        raw.entryLong8(tiled ? TIFFTAG_TILEBYTECOUNTS : TIFFTAG_STRIPBYTECOUNTS,
                       {count}),
    };
    const std::vector<RawTiff::Entry> size =
        tiled ? std::vector<RawTiff::Entry>{raw.entryLong(TIFFTAG_TILEWIDTH,
                                                          {16}),
                                            raw.entryLong(TIFFTAG_TILELENGTH,
                                                          {16})}
              : std::vector<RawTiff::Entry>{
                    raw.entryLong(TIFFTAG_ROWSPERSTRIP, {16})};
    std::vector<RawTiff::Entry> entries(common.size() + size.size());
    std::copy(size.begin(), size.end(),
              std::copy(common.begin(), common.end(), entries.begin()));
    raw.addIfd(entries);
    writeBytes(path, raw.bytes());
}

TEST(TiffinfoMemory, RawByteCountBeyondTheSignedRange)
{
    const TempFile file("tiffinfo-mem-count63.tif");
    for (const bool tiled : {false, true})
    {
        ASSERT_NO_FATAL_FAILURE(
            writeDeclaredCount(file.path(), tiled, uint64_t{1} << 63));
        const ToolResult result =
            runTiffinfo({"-r", "-d", "-i", "-M", "0", file.path()});
        EXPECT_EQ(result.exitCode, 1) << tiled;
        EXPECT_FALSE(result.signalled) << tiled;
        EXPECT_EQ(headings(result.output), Lines{}) << tiled;
        EXPECT_NE(result.errors.find("Integer overflow"), std::string::npos)
            << result.errors;
    }
}

TEST(TiffinfoMemory, FailedRawBufferAllocationIsReported)
{
#ifdef TIFFINFO_TEST_SANITIZER_ALLOCATOR
    GTEST_SKIP() << "the sanitizer ends a process asking for this much";
#else
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the size does not fit in 32 bits";
    }
    const TempFile file("tiffinfo-mem-count56.tif");
    for (const bool tiled : {false, true})
    {
        ASSERT_NO_FATAL_FAILURE(
            writeDeclaredCount(file.path(), tiled, uint64_t{1} << 56));
        const ToolResult result =
            runTiffinfo({"-r", "-D", "-M", "0", file.path()});
        EXPECT_EQ(result.exitCode, 1) << tiled;
        EXPECT_FALSE(result.signalled) << tiled;
        EXPECT_TRUE(hasLine(result.errors,
                            std::string("Cannot allocate buffer to read ") +
                                (tiled ? "tile" : "strip") + " 0"))
            << result.errors;
    }
#endif
}

/* A tile one bit wide of 1x4 subsampled YCbCr has a row size of 0, though
 * the tile and the image's scanline are not empty. */
TEST(TiffinfoMemory, TileWhoseRowSizeIsZeroIsNotDisplayed)
{
    const TempFile file("tiffinfo-mem-rowsize.tif");
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    Layout layout;
    layout.width = 64;
    layout.length = 16;
    layout.bps = 1;
    layout.spp = 3;
    layout.photometric = PHOTOMETRIC_YCBCR;
    layout.tileWidth = 1;
    layout.tileLength = 16;
    addImage(raw, layout, std::vector<Bytes>(64, Bytes(4, 0)), {},
             {raw.entryShort(TIFFTAG_YCBCRSUBSAMPLING, {1, 4})});
    ASSERT_NO_FATAL_FAILURE(writeBytes(file.path(), raw.bytes()));

    for (const char *option : {"-D", "-d"})
    {
        ToolResult result;
        EXPECT_EQ(failingDump({option}, file.path(), &result), Lines{});
        EXPECT_TRUE(hasLine(result.errors,
                            "Cannot display data: th * rowsize > tilesize"))
            << result.errors;
    }
}

} // namespace
