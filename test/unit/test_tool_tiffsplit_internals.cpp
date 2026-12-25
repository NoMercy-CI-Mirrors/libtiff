/*
 * In-process tests of the tiffsplit modules (tools/tiffsplit/), linked
 * against the tool_tiffsplit library.  The command-line behaviour is tested
 * by test_tool_tiffsplit.cpp.
 *
 * tiffsplit_newfilename() keeps its position in function-local statics and
 * calls exit(), so each of its scenarios is a death test: it runs in a child
 * process, which starts from the state of the parent.  No test may call
 * tiffsplit_newfilename() other than inside a death test statement.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tiffsplit.h"

using tifftest::ErrorCapture;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

namespace
{

bool contains(const std::string &text, const std::string &phrase)
{
    return text.find(phrase) != std::string::npos;
}

/* Restores the allocation limit, which is a file-scope variable of the
 * tool, after each test which changes it. */
class SavedMaxMalloc : public ::testing::Test
{
  protected:
    void SetUp() override { saved_ = tiffsplit_maxMalloc; }
    void TearDown() override { tiffsplit_maxMalloc = saved_; }

  private:
    tmsize_t saved_ = 0;
};

using TiffSplitAlloc = SavedMaxMalloc;

TEST_F(TiffSplitAlloc, DefaultLimitIs256MiB)
{
    EXPECT_EQ(tiffsplit_maxMalloc, static_cast<tmsize_t>(256) * 1024 * 1024);
}

TEST_F(TiffSplitAlloc, MallocWithinLimitSucceeds)
{
    tiffsplit_maxMalloc = 1024;
    void *p = tiffsplit_limitMalloc(1024);
    ASSERT_NE(p, nullptr);
    std::memset(p, 0x5a, 1024);
    _TIFFfree(p);
}

TEST_F(TiffSplitAlloc, MallocOverLimitFailsWithMessage)
{
    tiffsplit_maxMalloc = 1024;
    testing::internal::CaptureStderr();
    void *p = tiffsplit_limitMalloc(1025);
    const std::string errors = testing::internal::GetCapturedStderr();
    EXPECT_EQ(p, nullptr);
    EXPECT_TRUE(contains(errors, "MemoryLimitError: allocation of 1025 bytes "
                                 "is forbidden. Limit is 1024."))
        << errors;
    EXPECT_TRUE(contains(errors, "use -M option to change limit.")) << errors;
}

TEST_F(TiffSplitAlloc, MallocNegativeSizeFails)
{
    tiffsplit_maxMalloc = 1024;
    testing::internal::CaptureStderr();
    void *p = tiffsplit_limitMalloc(-1);
    const std::string errors = testing::internal::GetCapturedStderr();
    EXPECT_EQ(p, nullptr);
    EXPECT_TRUE(contains(errors, "allocation of -1 bytes is forbidden"))
        << errors;
}

TEST_F(TiffSplitAlloc, ZeroLimitDisablesTheCheck)
{
    tiffsplit_maxMalloc = 0;
    void *p = tiffsplit_limitMalloc(4096);
    ASSERT_NE(p, nullptr);
    std::memset(p, 0x5a, 4096);
    _TIFFfree(p);
}

/* The leak and address checkers confirm that the block is freed, once. */
TEST_F(TiffSplitAlloc, ReallocOverLimitFreesTheBufferAndFails)
{
    tiffsplit_maxMalloc = 1024;
    void *p = tiffsplit_limitMalloc(16);
    ASSERT_NE(p, nullptr);
    testing::internal::CaptureStderr();
    void *q = tiffsplit_limitRealloc(p, 1025);
    const std::string errors = testing::internal::GetCapturedStderr();
    EXPECT_EQ(q, nullptr);
    EXPECT_TRUE(contains(errors, "MemoryLimitError: re-allocation of 1025 "
                                 "bytes is forbidden. Limit is 1024."))
        << errors;
    EXPECT_TRUE(contains(errors, "use -M option to change limit.")) << errors;
}

TEST_F(TiffSplitAlloc, ReallocNegativeSizeFreesTheBufferAndFails)
{
    tiffsplit_maxMalloc = 1024;
    void *p = tiffsplit_limitMalloc(16);
    ASSERT_NE(p, nullptr);
    testing::internal::CaptureStderr();
    void *q = tiffsplit_limitRealloc(p, -1);
    const std::string errors = testing::internal::GetCapturedStderr();
    EXPECT_EQ(q, nullptr);
    EXPECT_TRUE(contains(errors, "re-allocation of -1 bytes is forbidden"))
        << errors;
}

TEST_F(TiffSplitAlloc, ReallocOverLimitWithNullBufferFails)
{
    tiffsplit_maxMalloc = 1024;
    testing::internal::CaptureStderr();
    void *q = tiffsplit_limitRealloc(nullptr, 1025);
    const std::string errors = testing::internal::GetCapturedStderr();
    EXPECT_EQ(q, nullptr);
    EXPECT_TRUE(contains(errors, "re-allocation of 1025 bytes is forbidden"))
        << errors;
}

TEST_F(TiffSplitAlloc, ReallocWithinLimitKeepsContents)
{
    tiffsplit_maxMalloc = 1024;
    auto *p = static_cast<unsigned char *>(tiffsplit_limitMalloc(16));
    ASSERT_NE(p, nullptr);
    for (int i = 0; i < 16; i++)
    {
        p[i] = static_cast<unsigned char>(i + 1);
    }
    auto *q = static_cast<unsigned char *>(tiffsplit_limitRealloc(p, 1024));
    ASSERT_NE(q, nullptr);
    for (int i = 0; i < 16; i++)
    {
        EXPECT_EQ(q[i], i + 1) << i;
    }
    _TIFFfree(q);
}

#ifdef GTEST_HAS_DEATH_TEST

/* -------------------------------------------------------------------- */
/* tiffsplit_newfilename(): each function below runs in a death test    */
/* child, and ends it with exit().                                      */

/* Exit status of a child in which a check failed. */
constexpr int kCheckFailed = 2;

/* What a child whose exit is expected writes to standard error when
 * tiffsplit_newfilename() is about to give up: the marker, then the diagnostic.
 */
const char *const kTooManyFiles =
    "last name checked\ntiffsplit: too many files\\.";

/* Without this, the same exit from an earlier call would pass the test. */
void markLastNameChecked() { std::fputs("last name checked\n", stderr); }

void expectName(const char *expected)
{
    if (std::strcmp(tiffsplit_fname, expected) != 0)
    {
        std::fprintf(stderr, "file name is \"%s\", expected \"%s\"\n",
                     tiffsplit_fname, expected);
        std::exit(kCheckFailed);
    }
}

void callNewfilename(unsigned int count)
{
    for (unsigned int i = 0; i < count; i++)
    {
        tiffsplit_newfilename();
    }
}

void defaultNames()
{
    expectName("");
    tiffsplit_newfilename();
    expectName("x0000001");
    tiffsplit_newfilename();
    expectName("x0000002");
    std::exit(EXIT_SUCCESS);
}

void prefixedNames()
{
    std::snprintf(tiffsplit_fname, PATH_LENGTH, "out-");
    tiffsplit_newfilename();
    expectName("out-0000001");
    tiffsplit_newfilename();
    expectName("out-0000002");
    std::exit(EXIT_SUCCESS);
}

void defaultNameRollsOver()
{
    callNewfilename(MAXFILES);
    expectName("x9999999");
    tiffsplit_newfilename();
    expectName("y0000001");
    tiffsplit_newfilename();
    expectName("y0000002");
    std::exit(EXIT_SUCCESS);
}

void defaultNamesExhausted()
{
    tiffsplit_newfilename();
    expectName("x0000001");
    /* Stand in for the 20 million calls which lead from x to z. */
    tiffsplit_fname[0] = 'z';
    callNewfilename(MAXFILES - 1);
    expectName("z9999999");
    markLastNameChecked();
    tiffsplit_newfilename();
    std::exit(kCheckFailed); /* not reached */
}

void prefixedNamesExhausted()
{
    std::snprintf(tiffsplit_fname, PATH_LENGTH, "p");
    callNewfilename(MAXFILES);
    expectName("p9999999");
    markLastNameChecked();
    tiffsplit_newfilename();
    std::exit(kCheckFailed); /* not reached */
}

TEST(TiffSplitFilenameDeathTest, DefaultNameStartsAtX0000001)
{
    EXPECT_EXIT(defaultNames(), ::testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(TiffSplitFilenameDeathTest, PrefixIsKeptAndNumbered)
{
    EXPECT_EXIT(prefixedNames(), ::testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(TiffSplitFilenameDeathTest, DefaultNameRollsOverToNextLetter)
{
    EXPECT_EXIT(defaultNameRollsOver(), ::testing::ExitedWithCode(EXIT_SUCCESS),
                "");
}

TEST(TiffSplitFilenameDeathTest, DefaultNameStopsAfterZ)
{
    EXPECT_EXIT(defaultNamesExhausted(),
                ::testing::ExitedWithCode(EXIT_FAILURE), kTooManyFiles);
}

TEST(TiffSplitFilenameDeathTest, PrefixedNameStopsAfterMaxFiles)
{
    EXPECT_EXIT(prefixedNamesExhausted(),
                ::testing::ExitedWithCode(EXIT_FAILURE), kTooManyFiles);
}

#endif /* GTEST_HAS_DEATH_TEST */

/* -------------------------------------------------------------------- */
/* tiffsplit_tiffcp()                                                   */

constexpr uint32_t kTileDim = 16;

/* The bytes of one strip or tile. */
std::vector<uint8_t> pattern(size_t size, unsigned strile)
{
    std::vector<uint8_t> data(size);
    for (size_t i = 0; i < size; i++)
    {
        data[i] = static_cast<uint8_t>(static_cast<size_t>(strile) * 101 + i);
    }
    return data;
}

/* A two-strile 8-bit greyscale image assembled byte by byte, so that the
 * byte counts and offsets need not agree with the image: either two 32-byte
 * strips (8x8, four rows each) or two 256-byte tiles (32x16). */
struct RawImage
{
    bool tiled;
    uint16_t compression = COMPRESSION_NONE;
    uint32_t dataSize;  /* bytes stored for each strile */
    uint32_t byteCount; /* byte count declared for each strile */
    bool writeCounts = true;
    uint32_t offset = 0; /* declared offset, if not zero */
};

std::vector<uint8_t> rawFile(const RawImage &image)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    uint32_t offsets[2] = {0, 0};
    for (unsigned i = 0; i < 2; i++)
    {
        const std::vector<uint8_t> data = pattern(image.dataSize, i);
        offsets[i] =
            static_cast<uint32_t>(raw.addData(data.data(), data.size()));
        if (image.offset != 0)
        {
            offsets[i] = image.offset;
        }
    }

    std::vector<RawTiff::Entry> entries = {
        raw.entryLong(TIFFTAG_IMAGEWIDTH, {image.tiled ? 32u : 8u}),
        raw.entryLong(TIFFTAG_IMAGELENGTH, {image.tiled ? 16u : 8u}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_COMPRESSION, {image.compression}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
    };
    if (image.tiled)
    {
        entries.push_back(raw.entryLong(TIFFTAG_TILEWIDTH, {kTileDim}));
        entries.push_back(raw.entryLong(TIFFTAG_TILELENGTH, {kTileDim}));
        entries.push_back(
            raw.entryLong(TIFFTAG_TILEOFFSETS, {offsets[0], offsets[1]}));
    }
    else
    {
        entries.push_back(raw.entryLong(TIFFTAG_ROWSPERSTRIP, {4}));
        entries.push_back(
            raw.entryLong(TIFFTAG_STRIPOFFSETS, {offsets[0], offsets[1]}));
    }
    if (image.writeCounts)
    {
        entries.push_back(raw.entryLong(image.tiled ? TIFFTAG_TILEBYTECOUNTS
                                                    : TIFFTAG_STRIPBYTECOUNTS,
                                        {image.byteCount, image.byteCount}));
    }
    raw.addIfd(entries);
    return raw.bytes();
}

/* A valid image of each layout. */
RawImage stripImage() { return {false, COMPRESSION_NONE, 32, 32}; }
RawImage tileImage() { return {true, COMPRESSION_NONE, 256, 256}; }

class TiffSplitCopy : public SavedMaxMalloc
{
  protected:
    void TearDown() override
    {
        close();
        SavedMaxMalloc::TearDown();
    }

    void open(const RawImage &image)
    {
        source_.data() = rawFile(image);
        in_ = source_.open("r", capture_.options());
        ASSERT_NE(in_, nullptr);
        out_ = sink_.open("w", capture_.options());
        ASSERT_NE(out_, nullptr);
    }

    void close()
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
            in_ = nullptr;
        }
        if (out_ != nullptr)
        {
            TIFFClose(out_);
            out_ = nullptr;
        }
    }

    /* Run tiffsplit_tiffcp() and return its result, keeping what it wrote to
     * standard error in errors_. */
    int copy()
    {
        testing::internal::CaptureStderr();
        const int result = tiffsplit_tiffcp(in_, out_);
        errors_ = testing::internal::GetCapturedStderr();
        return result;
    }

    /* Finish the output and check that it holds the two striles, each with
     * a byte count of `size` and the bytes made by pattern(). */
    void expectOutput(bool tiled, uint32_t size)
    {
        ASSERT_EQ(TIFFWriteDirectory(out_), 1);
        close();
        TIFF *tif = sink_.open("r", capture_.options());
        ASSERT_NE(tif, nullptr);
        in_ = tif; /* closed by TearDown() */

        uint32_t width = 0;
        uint32_t length = 0;
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width), 1);
        ASSERT_EQ(TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length), 1);
        EXPECT_EQ(width, tiled ? 32u : 8u);
        EXPECT_EQ(length, tiled ? 16u : 8u);
        ASSERT_EQ(TIFFIsTiled(tif) != 0, tiled);
        ASSERT_EQ(tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif), 2u);
        for (uint32_t i = 0; i < 2; i++)
        {
            EXPECT_EQ(TIFFGetStrileByteCount(tif, i), size) << i;
            std::vector<uint8_t> data(size);
            const tmsize_t n = static_cast<tmsize_t>(size);
            ASSERT_EQ(tiled ? TIFFReadRawTile(tif, i, data.data(), n)
                            : TIFFReadRawStrip(tif, i, data.data(), n),
                      n)
                << i;
            EXPECT_EQ(data, pattern(size, i)) << i;
        }
    }

    MemoryTiff source_;
    MemoryTiff sink_;
    ErrorCapture capture_;
    TIFF *in_ = nullptr;
    TIFF *out_ = nullptr;
    std::string errors_;
};

TEST_F(TiffSplitCopy, StripPageCopiesPixelsAndReturnsOne)
{
    ASSERT_NO_FATAL_FAILURE(open(stripImage()));
    EXPECT_EQ(copy(), 1);
    EXPECT_EQ(errors_, "");
    expectOutput(false, 32);
}

TEST_F(TiffSplitCopy, TilePageCopiesPixelsAndReturnsOne)
{
    ASSERT_NO_FATAL_FAILURE(open(tileImage()));
    EXPECT_EQ(copy(), 1);
    EXPECT_EQ(errors_, "");
    expectOutput(true, 256);
}

/* A byte count larger than the decoded strip grows the buffer. */
TEST_F(TiffSplitCopy, OversizedRawStripIsCopiedWhole)
{
    ASSERT_NO_FATAL_FAILURE(open({false, COMPRESSION_NONE, 100, 100}));
    EXPECT_EQ(copy(), 1);
    EXPECT_EQ(errors_, "");
    expectOutput(false, 100);
}

TEST_F(TiffSplitCopy, OversizedRawTileIsCopiedWhole)
{
    ASSERT_NO_FATAL_FAILURE(open({true, COMPRESSION_NONE, 600, 600}));
    EXPECT_EQ(copy(), 1);
    EXPECT_EQ(errors_, "");
    expectOutput(true, 600);
}

/* A compressed strile is normally shorter than the decoded one: the byte
 * count is what is written, not the size of the buffer.  The data is copied
 * raw, so it need not be valid PackBits. */
TEST_F(TiffSplitCopy, ShortRawStripKeepsItsByteCount)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
    {
        GTEST_SKIP() << "PackBits codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open({false, COMPRESSION_PACKBITS, 10, 10}));
    EXPECT_EQ(copy(), 1);
    EXPECT_EQ(errors_, "");
    expectOutput(false, 10);
}

TEST_F(TiffSplitCopy, ShortRawTileKeepsItsByteCount)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
    {
        GTEST_SKIP() << "PackBits codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open({true, COMPRESSION_PACKBITS, 100, 100}));
    EXPECT_EQ(copy(), 1);
    EXPECT_EQ(errors_, "");
    expectOutput(true, 100);
}

/* The strile data lies past the end of the file. */
TEST_F(TiffSplitCopy, TruncatedStripReturnsZero)
{
    RawImage image = stripImage();
    image.offset = 100000;
    ASSERT_NO_FATAL_FAILURE(open(image));
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(capture_.errorsContain("Read error"));
}

TEST_F(TiffSplitCopy, TruncatedTileReturnsZero)
{
    RawImage image = tileImage();
    image.offset = 100000;
    ASSERT_NO_FATAL_FAILURE(open(image));
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(capture_.errorsContain("Read error"));
}

TEST_F(TiffSplitCopy, StripWriteFailureReturnsZero)
{
    ASSERT_NO_FATAL_FAILURE(open(stripImage()));
    sink_.failWritesAfter(0);
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(capture_.errorsContain("Write error"));
    sink_.resetFaults();
}

TEST_F(TiffSplitCopy, TileWriteFailureReturnsZero)
{
    ASSERT_NO_FATAL_FAILURE(open(tileImage()));
    sink_.failWritesAfter(0);
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(capture_.errorsContain("Write error"));
    sink_.resetFaults();
}

TEST_F(TiffSplitCopy, StripLargerThanLimitReturnsZero)
{
    ASSERT_NO_FATAL_FAILURE(open(stripImage()));
    tiffsplit_maxMalloc = 31;
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(contains(errors_, "allocation of 32 bytes is forbidden"))
        << errors_;
    EXPECT_TRUE(contains(errors_, "tiffsplit: Error: Can't allocate 32 bytes "
                                  "for strip-size."))
        << errors_;
}

TEST_F(TiffSplitCopy, TileLargerThanLimitReturnsZero)
{
    ASSERT_NO_FATAL_FAILURE(open(tileImage()));
    tiffsplit_maxMalloc = 255;
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(contains(errors_, "allocation of 256 bytes is forbidden"))
        << errors_;
    EXPECT_TRUE(contains(errors_, "tiffsplit: Error: Can't allocate 256 bytes "
                                  "for tile-size."))
        << errors_;
}

TEST_F(TiffSplitCopy, RawStripOverLimitReturnsZero)
{
    ASSERT_NO_FATAL_FAILURE(open({false, COMPRESSION_NONE, 100, 100}));
    tiffsplit_maxMalloc = 99;
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(contains(errors_, "re-allocation of 100 bytes is forbidden"))
        << errors_;
    EXPECT_TRUE(contains(errors_, "tiffsplit: Error: Can't re-allocate 100 "
                                  "bytes for strip-size."))
        << errors_;
}

TEST_F(TiffSplitCopy, RawTileOverLimitReturnsZero)
{
    ASSERT_NO_FATAL_FAILURE(open({true, COMPRESSION_NONE, 600, 600}));
    tiffsplit_maxMalloc = 599;
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(contains(errors_, "re-allocation of 600 bytes is forbidden"))
        << errors_;
    EXPECT_TRUE(contains(errors_, "tiffsplit: Error: Can't re-allocate 600 "
                                  "bytes for tile-size."))
        << errors_;
}

/* libtiff estimates missing byte counts for every compression except
 * old-style JPEG, so only such a file reaches these checks. */
TEST_F(TiffSplitCopy, MissingStripByteCountsReturnZero)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "old-style JPEG codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open({false, COMPRESSION_OJPEG, 32, 0, false}));
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(contains(errors_, "tiffsplit: strip byte counts are missing"))
        << errors_;
}

TEST_F(TiffSplitCopy, MissingTileByteCountsReturnZero)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "old-style JPEG codec not configured";
    }
    ASSERT_NO_FATAL_FAILURE(open({true, COMPRESSION_OJPEG, 256, 0, false}));
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(contains(errors_, "tiffsplit: tile byte counts are missing"))
        << errors_;
}

} // namespace
