/*
 * Black-box tests of the tiffsplit command-line tool (tools/tiffsplit/),
 * run as a child process through tool_runner.h.
 *
 * The tests characterise the current behaviour: the exit status, the
 * discriminating stdout/stderr lines, the generated output file names, and
 * which tags tiffsplit's CopyField list carries over to each single-page
 * output file.  Where the behaviour is surprising it is recorded with a
 * comment rather than asserting what might be preferable.
 *
 * Input files are created with libtiff in the test's working directory
 * (the build directory under CTest) and removed, together with every
 * generated output, when each test ends.
 *
 * Note that the documented output naming scheme (doc/tools/tiffsplit.rst:
 * a base-26 letter suffix, xaaa.tif .. xzzz.tif, and "Options: None") does
 * not match the tool, which has a seven-digit decimal counter and a -M
 * option; the tests pin what the tool does.  Crossing a counter boundary
 * (x -> y on the default prefix) needs 9999999 output files and is not
 * affordable as a test here; test_tool_tiffsplit_internals.cpp does it in
 * process.
 */

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

using tifftest::RawTiff;
using tifftest::runTool;
using tifftest::ToolResult;

namespace
{

bool contains(const std::string &text, const std::string &phrase)
{
    return text.find(phrase) != std::string::npos;
}

/* The name tiffsplit generates for the n-th output file (1-based): the
 * prefix, a seven-digit zero-padded decimal number, and ".tif" (see
 * tiffsplit_newfilename() in tools/tiffsplit/filename.c). */
std::string splitName(const std::string &prefix, unsigned n)
{
    char number[16];
    std::snprintf(number, sizeof(number), "%07u", n);
    return prefix + number + ".tif";
}

/* A deterministic 8-bit pixel pattern, distinct for each page. */
std::vector<uint8_t> pagePixels(unsigned page, uint32_t width, uint32_t length)
{
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * length);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] =
            static_cast<uint8_t>(static_cast<size_t>(page + 1) * 37 + i * 11);
    }
    return pixels;
}

/* The distinctive per-page tag set used by the tag-contract test. */
struct PageSpec
{
    uint32_t width;
    uint32_t length;
    uint16_t photometric;
    uint16_t orientation;
    uint16_t resolutionUnit;
    float xResolution;
    float yResolution;
    std::string description;
    std::string software;
    std::string dateTime;
    std::string artist;
    std::string copyright;
    uint16_t pageNumber;
    uint16_t pageTotal;
};

/* Append one 8-bit greyscale page carrying the spec's tags, written as a
 * single uncompressed strip of the given pixels. */
void writeSpecPage(TIFF *tif, const PageSpec &spec,
                   const std::vector<uint8_t> &pixels)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SUBFILETYPE, FILETYPE_PAGE), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, spec.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, spec.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, spec.photometric), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, spec.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ORIENTATION, spec.orientation), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, spec.resolutionUnit),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_XRESOLUTION, spec.xResolution), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YRESOLUTION, spec.yResolution), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, spec.description.c_str()),
        1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SOFTWARE, spec.software.c_str()), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_DATETIME, spec.dateTime.c_str()), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ARTIST, spec.artist.c_str()), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COPYRIGHT, spec.copyright.c_str()), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_PAGENUMBER, spec.pageNumber, spec.pageTotal),
        1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0,
                                    const_cast<uint8_t *>(pixels.data()),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(pixels.size()));
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
}

/* Append one plain 8-bit greyscale page: a single strip, the given
 * compression. */
void writeSimplePage(TIFF *tif, uint32_t width, uint32_t length,
                     const std::vector<uint8_t> &pixels, uint16_t compression)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, compression), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length), 1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0,
                                    const_cast<uint8_t *>(pixels.data()),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(pixels.size()));
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
}

/* The decoded pixels of strip 0 of the current directory. */
std::vector<uint8_t> readStripPixels(TIFF *tif, size_t size)
{
    std::vector<uint8_t> pixels(size);
    EXPECT_EQ(TIFFReadEncodedStrip(tif, 0, pixels.data(),
                                   static_cast<tmsize_t>(size)),
              static_cast<tmsize_t>(size));
    return pixels;
}

/* The raw (encoded) bytes of strip 0 of the current directory. */
std::vector<uint8_t> readRawStrip(TIFF *tif)
{
    const tmsize_t size = TIFFRawStripSize(tif, 0);
    EXPECT_GT(size, 0);
    if (size <= 0)
    {
        return {};
    }
    std::vector<uint8_t> raw(static_cast<size_t>(size));
    EXPECT_EQ(TIFFReadRawStrip(tif, 0, raw.data(), size), size);
    return raw;
}

/* Both handles hold the tag, with the same scalar value. */
template <typename T> void expectSameValue(TIFF *in, TIFF *out, uint32_t tag)
{
    T expected{};
    T actual{};
    ASSERT_EQ(TIFFGetField(in, tag, &expected), 1) << "input tag " << tag;
    ASSERT_EQ(TIFFGetField(out, tag, &actual), 1) << "output tag " << tag;
    EXPECT_EQ(actual, expected) << "tag " << tag;
}

/* As expectSameValue(), for an ASCII tag. */
void expectSameString(TIFF *in, TIFF *out, uint32_t tag)
{
    const char *expected = nullptr;
    const char *actual = nullptr;
    ASSERT_EQ(TIFFGetField(in, tag, &expected), 1) << "input tag " << tag;
    ASSERT_EQ(TIFFGetField(out, tag, &actual), 1) << "output tag " << tag;
    EXPECT_STREQ(actual, expected) << "tag " << tag;
}

/* Set the image size, sample layout and compression of the current
 * directory. */
void setBasicFields(TIFF *tif, uint32_t width, uint32_t length,
                    uint16_t bitsPerSample, uint16_t samplesPerPixel,
                    uint16_t photometric, uint16_t compression)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bitsPerSample), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, samplesPerPixel), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photometric), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, compression), 1);
}

/* Write every strip of the current directory with a fixed pattern, then
 * the directory itself. */
void writeStripsAndDirectory(TIFF *tif)
{
    const std::vector<uint8_t> pattern(static_cast<size_t>(TIFFStripSize(tif)),
                                       0x5a);
    for (uint32_t s = 0; s < TIFFNumberOfStrips(tif); s++)
    {
        std::vector<uint8_t> strip = pattern;
        ASSERT_NE(TIFFWriteEncodedStrip(tif, s, strip.data(),
                                        static_cast<tmsize_t>(strip.size())),
                  -1)
            << s;
    }
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
}

/* A two-strile greyscale image assembled byte by byte, so that the byte
 * counts need not agree with the image: either two 32-byte strips (8x8,
 * four rows each) or two 256-byte tiles (32x16, 16x16 tiles). */
struct RawImage
{
    bool tiled;
    uint16_t compression;
    size_t dataSize;    /* bytes actually stored for each strile */
    uint32_t byteCount; /* byte count declared for each strile */
    bool writeCounts;   /* whether the byte counts tag is written at all */
};

/* The bytes stored for each strile of a RawImage. */
std::vector<uint8_t> rawStrileData(size_t size, unsigned strile)
{
    std::vector<uint8_t> data(size);
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = static_cast<uint8_t>(static_cast<size_t>(strile) * 101 + i);
    }
    return data;
}

void writeRawImage(const std::string &path, const RawImage &image)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    uint32_t offsets[2] = {0, 0};
    for (unsigned i = 0; i < 2; i++)
    {
        const std::vector<uint8_t> data = rawStrileData(image.dataSize, i);
        offsets[i] =
            static_cast<uint32_t>(raw.addData(data.data(), data.size()));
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
        entries.push_back(raw.entryLong(TIFFTAG_TILEWIDTH, {16}));
        entries.push_back(raw.entryLong(TIFFTAG_TILELENGTH, {16}));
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

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(raw.bytes().data()),
              static_cast<std::streamsize>(raw.bytes().size()));
    out.close();
    ASSERT_FALSE(out.fail());
}

/* Creates inputs in the working directory and removes them, and every
 * output file under the registered prefixes, when the test ends. */
class TiffSplit : public ::testing::Test
{
  protected:
    void TearDown() override
    {
        std::error_code ec;
        for (const std::string &file : files_)
        {
            std::filesystem::remove(file, ec);
        }
        for (const std::string &prefix : prefixes_)
        {
            for (const std::string &name : filesWithPrefix(prefix))
            {
                std::filesystem::remove(name, ec);
            }
        }
    }

    /* Register a file for removal and return its name. */
    std::string regFile(const std::string &name)
    {
        files_.push_back(name);
        return name;
    }

    /* Register an output prefix whose files are removed and return it. */
    std::string regPrefix(const std::string &prefix)
    {
        prefixes_.push_back(prefix);
        return prefix;
    }

    /* The file names in the working directory beginning with prefix,
     * sorted. */
    static std::vector<std::string> filesWithPrefix(const std::string &prefix)
    {
        std::vector<std::string> names;
        for (const auto &entry : std::filesystem::directory_iterator("."))
        {
            const std::string name = entry.path().filename().string();
            if (name.rfind(prefix, 0) == 0)
            {
                names.push_back(name);
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    /* Split a RawImage whose byte counts are larger than its strips or
     * tiles but which holds that much data: the tool must grow its buffer
     * and copy each strile whole. */
    void expectOversizedStrilesCopied(bool tiled)
    {
        const std::string name = tiled ? "tile" : "strip";
        const std::string input = regFile("tsplit-grow-" + name + "-in.tif");
        const std::string prefix = regPrefix("tsplit-grow-" + name + "-out-");
        const uint32_t size = tiled ? 300 : 48;
        ASSERT_NO_FATAL_FAILURE(
            writeRawImage(input, {tiled, COMPRESSION_NONE, size, size, true}));

        const ToolResult result = runTool("tiffsplit", {input, prefix});
        EXPECT_EQ(result.exitCode, 0);
        EXPECT_FALSE(result.signalled);

        TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
        ASSERT_NE(out, nullptr);
        for (unsigned i = 0; i < 2; i++)
        {
            std::vector<uint8_t> data(size);
            const tmsize_t read =
                tiled ? TIFFReadRawTile(out, i, data.data(), size)
                      : TIFFReadRawStrip(out, i, data.data(), size);
            EXPECT_EQ(read, static_cast<tmsize_t>(size)) << i;
            EXPECT_EQ(data, rawStrileData(size, i)) << i;
        }
        TIFFClose(out);
    }

    /* Split a RawImage that cannot be copied, and check the tool's copy
     * error and the diagnostics that precede it. */
    void expectCopyError(const RawImage &image,
                         const std::vector<std::string> &options,
                         const std::vector<std::string> &diagnostics)
    {
        const std::string input = regFile("tsplit-copyerr-in.tif");
        const std::string prefix = regPrefix("tsplit-copyerr-out-");
        ASSERT_NO_FATAL_FAILURE(writeRawImage(input, image));

        std::vector<std::string> args = options;
        args.push_back(input);
        args.push_back(prefix);
        const ToolResult result = runTool("tiffsplit", args);
        EXPECT_EQ(result.exitCode, 1);
        EXPECT_FALSE(result.signalled);
        for (const std::string &diagnostic : diagnostics)
        {
            EXPECT_TRUE(contains(result.errors, diagnostic))
                << diagnostic << " not in stderr: " << result.errors;
        }
        EXPECT_TRUE(contains(result.errors, "tiffsplit: Error: Could not copy "
                                            "data from input to output."));
        EXPECT_EQ(result.output, splitName(prefix, 1) + "\n");
    }

  private:
    std::vector<std::string> files_;
    std::vector<std::string> prefixes_;
};

} // namespace

TEST_F(TiffSplit, NoArgumentsShowsUsageOnStderrAndFails)
{
    const ToolResult result = runTool("tiffsplit", {});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_TRUE(contains(result.errors, "usage: tiffsplit [option] "
                                        "input.tif [prefix]"))
        << "stderr was: " << result.errors;
    EXPECT_TRUE(contains(result.errors, "-M size"))
        << "stderr was: " << result.errors;
}

TEST_F(TiffSplit, TooManyArgumentsShowUsageAndFail)
{
    /* The argument count is checked before any file is opened. */
    const ToolResult result =
        runTool("tiffsplit", {"tsplit-unused.tif", "prefix-", "extra"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_TRUE(contains(result.errors, "usage: tiffsplit"));
    EXPECT_FALSE(contains(result.errors, "Could not open"));
}

TEST_F(TiffSplit, UnknownOptionShowsUsageOnStderrAndFails)
{
    /* Regression test for #1020: an unrecognised option used to be
     * treated as a help request, with the usage text on stdout and exit
     * status 0. */
    const ToolResult unknown = runTool("tiffsplit", {"-X"});
    EXPECT_EQ(unknown.exitCode, 1);
    EXPECT_FALSE(unknown.signalled);
    EXPECT_TRUE(unknown.output.empty()) << "stdout was: " << unknown.output;
    EXPECT_TRUE(contains(unknown.errors, "usage: tiffsplit"))
        << "stderr was: " << unknown.errors;

    /* A -M with no value takes the same path. */
    const ToolResult missingValue = runTool("tiffsplit", {"-M"});
    EXPECT_EQ(missingValue.exitCode, 1);
    EXPECT_FALSE(missingValue.signalled);
    EXPECT_TRUE(missingValue.output.empty())
        << "stdout was: " << missingValue.output;
    EXPECT_TRUE(contains(missingValue.errors, "usage: tiffsplit"))
        << "stderr was: " << missingValue.errors;
}

TEST_F(TiffSplit, HelpOptionPrintsUsageOnStdoutAndSucceeds)
{
    const ToolResult result = runTool("tiffsplit", {"-h"});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_TRUE(contains(result.output, "usage: tiffsplit [option] "
                                        "input.tif [prefix]"))
        << "stdout was: " << result.output;
    EXPECT_TRUE(contains(result.output, "-M size"))
        << "stdout was: " << result.output;
}

TEST_F(TiffSplit, MissingInputFileFailsWithOpenError)
{
    const ToolResult result =
        runTool("tiffsplit", {"tsplit-no-such-input.tif", "tsplit-missing-"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_TRUE(contains(result.errors, "tiffsplit: Error: Could not open "
                                        "tsplit-no-such-input.tif"))
        << "stderr was: " << result.errors;
    /* The open failure also prints the usage text (usage(EXIT_FAILURE)). */
    EXPECT_TRUE(contains(result.errors, "usage: tiffsplit"));
}

TEST_F(TiffSplit, NonTiffInputFailsWithOpenError)
{
    const std::string input = regFile("tsplit-not-a-tiff.txt");
    {
        std::ofstream out(input, std::ios::binary);
        out << "This is not a TIFF file at all.\n";
    }
    const ToolResult result =
        runTool("tiffsplit", {input, regPrefix("tsplit-nontiff-")});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    /* The library's diagnostic, then the tool's own error. */
    EXPECT_TRUE(contains(result.errors, "bad magic number"))
        << "stderr was: " << result.errors;
    EXPECT_TRUE(contains(result.errors, "Could not open " + input));
    EXPECT_TRUE(filesWithPrefix("tsplit-nontiff-").empty());
}

TEST_F(TiffSplit, UnwritableOutputPrefixFails)
{
    const std::string input = regFile("tsplit-unwritable-in.tif");
    TIFF *tif = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(tif, 4, 3, pagePixels(0, 4, 3), COMPRESSION_NONE));
    TIFFClose(tif);

    const std::string prefix = "tsplit-no-such-dir/out-";
    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    /* The name is printed only after a successful open, so stdout stays
     * empty. */
    EXPECT_TRUE(result.output.empty()) << "stdout was: " << result.output;
    EXPECT_TRUE(contains(result.errors, "tiffsplit: Error: Could not open "
                                        "output file " +
                                            splitName(prefix, 1)))
        << "stderr was: " << result.errors;
}

TEST_F(TiffSplit, FailedWriteFails)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const std::string input = regFile("tsplit-full-in.tif");
    TIFF *tif = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(tif, 64, 64, pagePixels(0, 64, 64), COMPRESSION_NONE));
    TIFFClose(tif);

    /* The incomplete file is kept, as when the copy fails for any other
     * reason. */
    const std::string prefix = regPrefix("tsplit-full-out-");
    EXPECT_TRUE(tifftest::reportsFailedWrites("tiffsplit", {input, prefix},
                                              splitName(prefix, 1), true));
}

/*
 * The centrepiece: an eight-page input whose every page has distinct
 * pixels, dimensions and tag values.  Pins the complete tag-preservation
 * contract of tiffsplit's CopyField list for the tags set here: copied are
 * SubFileType, ImageWidth/Length, BitsPerSample, SamplesPerPixel,
 * Compression, Photometric, Orientation, X/YResolution, ResolutionUnit,
 * RowsPerStrip, PageNumber, Artist, ImageDescription, Software and
 * DateTime; Copyright is dropped.
 */
TEST_F(TiffSplit, SplitCopiesKnownTagsAndPixelsPerPage)
{
    constexpr unsigned kPages = 8;
    const std::string input = regFile("tsplit-tags-in.tif");
    const std::string prefix = regPrefix("tsplit-tags-out-");

    std::vector<PageSpec> pages;
    std::vector<std::vector<uint8_t>> pixels;
    for (unsigned i = 0; i < kPages; i++)
    {
        PageSpec spec;
        spec.width = 8 + 2 * i;
        spec.length = 5 + i;
        spec.photometric =
            (i % 2) ? PHOTOMETRIC_MINISWHITE : PHOTOMETRIC_MINISBLACK;
        spec.orientation = static_cast<uint16_t>(i + 1); /* all 8 values */
        spec.resolutionUnit = static_cast<uint16_t>(i % 3 + 1);
        spec.xResolution = 72.0f + static_cast<float>(i);
        spec.yResolution = 96.0f + 2.0f * static_cast<float>(i);
        spec.description = "page " + std::to_string(i) + " description";
        spec.software = "tiffsplit-unit-test " + std::to_string(i);
        spec.dateTime = "2026:01:0" + std::to_string(i + 1) + " 12:00:00";
        spec.artist = "artist " + std::to_string(i);
        spec.copyright = "copyright " + std::to_string(i);
        spec.pageNumber = static_cast<uint16_t>(i);
        spec.pageTotal = kPages;
        pixels.push_back(pagePixels(i, spec.width, spec.length));
        pages.push_back(std::move(spec));
    }

    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    for (unsigned i = 0; i < kPages; i++)
    {
        ASSERT_NO_FATAL_FAILURE(writeSpecPage(w, pages[i], pixels[i])) << i;
    }
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;

    /* stdout lists each generated file, one per line, in page order. */
    std::string expectedOutput;
    std::vector<std::string> expectedNames;
    for (unsigned i = 1; i <= kPages; i++)
    {
        expectedNames.push_back(splitName(prefix, i));
        expectedOutput += splitName(prefix, i) + "\n";
    }
    EXPECT_EQ(result.output, expectedOutput);

    /* Exactly the expected output files exist: no extras. */
    EXPECT_EQ(filesWithPrefix(prefix), expectedNames);

    for (unsigned i = 0; i < kPages; i++)
    {
        SCOPED_TRACE("page " + std::to_string(i));
        const PageSpec &spec = pages[i];
        TIFF *r = TIFFOpen(splitName(prefix, i + 1).c_str(), "r");
        ASSERT_NE(r, nullptr);
        EXPECT_EQ(TIFFNumberOfDirectories(r), 1u); /* single-page output */

        uint32_t longv = 0;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_SUBFILETYPE, &longv), 1);
        EXPECT_EQ(longv, static_cast<uint32_t>(FILETYPE_PAGE));
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_IMAGEWIDTH, &longv), 1);
        EXPECT_EQ(longv, spec.width);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_IMAGELENGTH, &longv), 1);
        EXPECT_EQ(longv, spec.length);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_ROWSPERSTRIP, &longv), 1);
        EXPECT_EQ(longv, spec.length);

        uint16_t shortv = 0;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_BITSPERSAMPLE, &shortv), 1);
        EXPECT_EQ(shortv, 8);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_SAMPLESPERPIXEL, &shortv), 1);
        EXPECT_EQ(shortv, 1);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_COMPRESSION, &shortv), 1);
        EXPECT_EQ(shortv, COMPRESSION_NONE);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_PHOTOMETRIC, &shortv), 1);
        EXPECT_EQ(shortv, spec.photometric);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_ORIENTATION, &shortv), 1);
        EXPECT_EQ(shortv, spec.orientation);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_RESOLUTIONUNIT, &shortv), 1);
        EXPECT_EQ(shortv, spec.resolutionUnit);

        float floatv = 0.0f;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_XRESOLUTION, &floatv), 1);
        EXPECT_FLOAT_EQ(floatv, spec.xResolution);
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_YRESOLUTION, &floatv), 1);
        EXPECT_FLOAT_EQ(floatv, spec.yResolution);

        uint16_t page = 0, total = 0;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_PAGENUMBER, &page, &total), 1);
        EXPECT_EQ(page, spec.pageNumber);
        EXPECT_EQ(total, spec.pageTotal);

        char *stringv = nullptr;
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_IMAGEDESCRIPTION, &stringv), 1);
        EXPECT_STREQ(stringv, spec.description.c_str());
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_SOFTWARE, &stringv), 1);
        EXPECT_STREQ(stringv, spec.software.c_str());
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_DATETIME, &stringv), 1);
        EXPECT_STREQ(stringv, spec.dateTime.c_str());
        ASSERT_EQ(TIFFGetField(r, TIFFTAG_ARTIST, &stringv), 1);
        EXPECT_STREQ(stringv, spec.artist.c_str());

        /* Surprise: Copyright is not in the CopyField list, although
         * Artist, Software, DateTime and the other descriptive strings
         * are, so the copyright notice is silently dropped from every
         * output file (tools/tiffsplit/copy.c tiffsplit_tiffcp(); the manual's
         * BUGS section does warn that only "known tags" are copied). */
        EXPECT_EQ(TIFFGetField(r, TIFFTAG_COPYRIGHT, &stringv), 0);

        /* The pixel data is identical to the source page. */
        EXPECT_EQ(readStripPixels(r, pixels[i].size()), pixels[i]);
        TIFFClose(r);
    }
}

TEST_F(TiffSplit, DefaultPrefixIsXWithSevenDigitDecimalSuffix)
{
    /* The documentation (doc/tools/tiffsplit.rst) describes a base-26
     * letter suffix, xaaa.tif .. xzzz.tif; the tool actually generates a
     * seven-digit decimal counter per prefix letter: x0000001.tif,
     * x0000002.tif, ... (tiffsplit_newfilename() in
     * tools/tiffsplit/filename.c). */
    const std::string input = regFile("tsplit-defprefix-in.tif");
    regPrefix("x00000");

    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, 4, 3, pagePixels(0, 4, 3), COMPRESSION_NONE));
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, 4, 3, pagePixels(1, 4, 3), COMPRESSION_NONE));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_EQ(result.output, "x0000001.tif\nx0000002.tif\n");
    EXPECT_EQ(filesWithPrefix("x00000"),
              (std::vector<std::string>{"x0000001.tif", "x0000002.tif"}));
}

TEST_F(TiffSplit, CompressionAndRawStripBytesArePreserved)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
    {
        GTEST_SKIP() << "PackBits codec not configured";
    }

    const std::string input = regFile("tsplit-compression-in.tif");
    const std::string prefix = regPrefix("tsplit-compression-out-");
    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kLength = 4;

    /* Page 0 PackBits (with compressible runs), page 1 uncompressed. */
    std::vector<uint8_t> packedPixels(static_cast<size_t>(kWidth) * kLength);
    for (size_t i = 0; i < packedPixels.size(); i++)
    {
        packedPixels[i] = static_cast<uint8_t>(i / 8);
    }
    const std::vector<uint8_t> plainPixels = pagePixels(1, kWidth, kLength);

    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(writeSimplePage(w, kWidth, kLength, packedPixels,
                                            COMPRESSION_PACKBITS));
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, kWidth, kLength, plainPixels, COMPRESSION_NONE));
    TIFFClose(w);

    /* The raw (encoded) strip bytes of the source pages. */
    TIFF *in = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(in, nullptr);
    const std::vector<uint8_t> packedRaw = readRawStrip(in);
    ASSERT_EQ(TIFFSetDirectory(in, 1), 1);
    const std::vector<uint8_t> plainRaw = readRawStrip(in);
    TIFFClose(in);
    EXPECT_LT(packedRaw.size(), packedPixels.size()); /* really compressed */
    EXPECT_EQ(plainRaw, plainPixels);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;

    /* The PackBits page keeps its compression tag, the raw strip is
     * copied byte for byte, and it still decodes to the source pixels. */
    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    uint16_t compression = 0;
    ASSERT_EQ(TIFFGetField(out, TIFFTAG_COMPRESSION, &compression), 1);
    EXPECT_EQ(compression, COMPRESSION_PACKBITS);
    EXPECT_EQ(readRawStrip(out), packedRaw);
    EXPECT_EQ(readStripPixels(out, packedPixels.size()), packedPixels);
    TIFFClose(out);

    out = TIFFOpen(splitName(prefix, 2).c_str(), "r");
    ASSERT_NE(out, nullptr);
    ASSERT_EQ(TIFFGetField(out, TIFFTAG_COMPRESSION, &compression), 1);
    EXPECT_EQ(compression, COMPRESSION_NONE);
    EXPECT_EQ(readRawStrip(out), plainRaw);
    EXPECT_EQ(readStripPixels(out, plainPixels.size()), plainPixels);
    TIFFClose(out);
}

TEST_F(TiffSplit, TiledPageIsCopiedWithTileTagsAndData)
{
    const std::string input = regFile("tsplit-tiled-in.tif");
    const std::string prefix = regPrefix("tsplit-tiled-out-");
    constexpr uint32_t kWidth = 48;
    constexpr uint32_t kLength = 32;
    constexpr uint32_t kTileDim = 16; /* 3 x 2 = 6 tiles */
    constexpr uint32_t kTiles = 6;
    constexpr size_t kTileSize = static_cast<size_t>(kTileDim) * kTileDim;

    std::vector<std::vector<uint8_t>> tiles;
    for (uint32_t t = 0; t < kTiles; t++)
    {
        std::vector<uint8_t> tile(kTileSize);
        for (size_t i = 0; i < tile.size(); i++)
        {
            tile[i] = static_cast<uint8_t>(static_cast<size_t>(t) * 51 + i * 3);
        }
        tiles.push_back(std::move(tile));
    }

    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, kLength), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILEWIDTH, kTileDim), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILELENGTH, kTileDim), 1);
    ASSERT_EQ(TIFFTileSize(w), static_cast<tmsize_t>(kTileSize));
    for (uint32_t t = 0; t < kTiles; t++)
    {
        ASSERT_EQ(TIFFWriteEncodedTile(w, t, tiles[t].data(), kTileSize),
                  static_cast<tmsize_t>(kTileSize))
            << t;
    }
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_EQ(result.output, splitName(prefix, 1) + "\n");

    /* The output is tiled with the tile tags copied and every tile's
     * data identical (cpTiles() in tools/tiffsplit/copy.c). */
    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    EXPECT_NE(TIFFIsTiled(out), 0);
    uint32_t tileDim = 0;
    ASSERT_EQ(TIFFGetField(out, TIFFTAG_TILEWIDTH, &tileDim), 1);
    EXPECT_EQ(tileDim, kTileDim);
    ASSERT_EQ(TIFFGetField(out, TIFFTAG_TILELENGTH, &tileDim), 1);
    EXPECT_EQ(tileDim, kTileDim);
    EXPECT_EQ(TIFFNumberOfTiles(out), kTiles);
    for (uint32_t t = 0; t < kTiles; t++)
    {
        std::vector<uint8_t> tile(kTileSize);
        ASSERT_EQ(TIFFReadEncodedTile(out, t, tile.data(), kTileSize),
                  static_cast<tmsize_t>(kTileSize))
            << t;
        EXPECT_EQ(tile, tiles[t]) << t;
    }
    TIFFClose(out);
}

TEST_F(TiffSplit, OverlongPrefixIsRejected)
{
    const std::string input = regFile("tsplit-longprefix-in.tif");
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, 4, 3, pagePixels(0, 4, 3), COMPRESSION_NONE));
    TIFFClose(w);

    /* The prefix buffer is char tiffsplit_fname[8192], and a prefix longer than
     * sizeof(tiffsplit_fname) - 8 = 8184 is rejected up front, leaving room for
     * the seven digits and the terminator. */
    const ToolResult rejected =
        runTool("tiffsplit", {input, std::string(8185, 'p')});
    EXPECT_EQ(rejected.exitCode, 1);
    EXPECT_FALSE(rejected.signalled);
    EXPECT_TRUE(rejected.output.empty()) << "stdout was: " << rejected.output;
    EXPECT_TRUE(contains(rejected.errors, "tiffsplit: filename too long"))
        << "stderr was: " << rejected.errors;

    /* A prefix of exactly 8184 characters passes the tool's check (no
     * overflow: the digits and terminator fill the buffer exactly) and
     * the failure comes from the filesystem instead, at the output
     * open. */
    const ToolResult tooLongForFs =
        runTool("tiffsplit", {input, std::string(8184, 'p')});
    EXPECT_EQ(tooLongForFs.exitCode, 1);
    EXPECT_FALSE(tooLongForFs.signalled);
    EXPECT_TRUE(tooLongForFs.output.empty())
        << "stdout was: " << tooLongForFs.output;
    EXPECT_TRUE(contains(tooLongForFs.errors,
                         "tiffsplit: Error: Could not open output file"))
        << "stderr was: " << tooLongForFs.errors;
}

TEST_F(TiffSplit, RerunWithSamePrefixOverwritesAndLeavesStaleOutputs)
{
    const std::string firstInput = regFile("tsplit-rerun-in1.tif");
    const std::string secondInput = regFile("tsplit-rerun-in2.tif");
    const std::string prefix = regPrefix("tsplit-rerun-out-");
    constexpr uint32_t kWidth = 6;
    constexpr uint32_t kLength = 4;
    const std::vector<uint8_t> pageA0 = pagePixels(0, kWidth, kLength);
    const std::vector<uint8_t> pageA1 = pagePixels(1, kWidth, kLength);
    const std::vector<uint8_t> pageB0 = pagePixels(7, kWidth, kLength);

    TIFF *w = TIFFOpen(firstInput.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, kWidth, kLength, pageA0, COMPRESSION_NONE));
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, kWidth, kLength, pageA1, COMPRESSION_NONE));
    TIFFClose(w);
    w = TIFFOpen(secondInput.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        writeSimplePage(w, kWidth, kLength, pageB0, COMPRESSION_NONE));
    TIFFClose(w);

    const ToolResult first = runTool("tiffsplit", {firstInput, prefix});
    EXPECT_EQ(first.exitCode, 0);
    const ToolResult second = runTool("tiffsplit", {secondInput, prefix});
    EXPECT_EQ(second.exitCode, 0);
    EXPECT_EQ(second.output, splitName(prefix, 1) + "\n");

    /* Surprise: each run restarts the counter at 0000001 and truncates
     * existing files, so a rerun silently overwrites the earlier
     * outputs; outputs beyond the new page count (here 0000002 from the
     * first run) are left behind, stale, next to the fresh ones. */
    EXPECT_EQ(
        filesWithPrefix(prefix),
        (std::vector<std::string>{splitName(prefix, 1), splitName(prefix, 2)}));
    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    EXPECT_EQ(readStripPixels(out, pageB0.size()), pageB0); /* overwritten */
    TIFFClose(out);
    out = TIFFOpen(splitName(prefix, 2).c_str(), "r");
    ASSERT_NE(out, nullptr);
    EXPECT_EQ(readStripPixels(out, pageA1.size()), pageA1); /* stale */
    TIFFClose(out);
}

TEST_F(TiffSplit, MemoryLimitRejectsBadValues)
{
    /* A malformed -M value fails usage(EXIT_FAILURE), unlike a missing
     * one (see UnknownOptionShowsUsageOnStdoutAndExitsZero). */
    const ToolResult junk = runTool("tiffsplit", {"-M", "junk"});
    EXPECT_EQ(junk.exitCode, 1);
    EXPECT_FALSE(junk.signalled);
    EXPECT_TRUE(junk.output.empty()) << "stdout was: " << junk.output;
    EXPECT_TRUE(contains(junk.errors, "usage: tiffsplit"));

    const ToolResult negative = runTool("tiffsplit", {"-M", "-1"});
    EXPECT_EQ(negative.exitCode, 1);
    EXPECT_FALSE(negative.signalled);
    EXPECT_TRUE(contains(negative.errors, "usage: tiffsplit"));
}

TEST_F(TiffSplit, MemoryLimitZeroDisablesTheLimit)
{
    const std::string input = regFile("tsplit-mzero-in.tif");
    const std::string prefix = regPrefix("tsplit-mzero-out-");
    const std::vector<uint8_t> pixels = pagePixels(0, 5, 4);
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(writeSimplePage(w, 5, 4, pixels, COMPRESSION_NONE));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {"-M", "0", input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;
    EXPECT_EQ(result.output, splitName(prefix, 1) + "\n");
}

TEST_F(TiffSplit, MemoryLimitBlocksOversizedStripAllocation)
{
    /* Two 1200-row strips of a 1200x2400 image are 1440000 bytes each,
     * over a 1 MiB limit.  (A single-strip image would not do: the
     * library's default strip chopping subdivides the lone strip of an
     * uncompressed file on read, keeping every allocation small.) */
    constexpr uint32_t kWidth = 1200;
    constexpr uint32_t kLength = 2400;
    constexpr uint32_t kRowsPerStrip = 1200;
    const std::string input = regFile("tsplit-mlimit-in.tif");
    const std::string prefix = regPrefix("tsplit-mlimit-out-");
    std::vector<uint8_t> strip(static_cast<size_t>(kWidth) * kRowsPerStrip);
    for (size_t i = 0; i < strip.size(); i++)
    {
        strip[i] = static_cast<uint8_t>(i);
    }
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEWIDTH, kWidth), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGELENGTH, kLength), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_COMPRESSION, COMPRESSION_NONE), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, kRowsPerStrip), 1);
    for (uint32_t s = 0; s < 2; s++)
    {
        ASSERT_EQ(TIFFWriteEncodedStrip(w, s, strip.data(),
                                        static_cast<tmsize_t>(strip.size())),
                  static_cast<tmsize_t>(strip.size()))
            << s;
    }
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {"-M", "1", input, prefix});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.errors, "MemoryLimitError"))
        << "stderr was: " << result.errors;
    EXPECT_TRUE(contains(result.errors, "use -M option to change limit"));
    EXPECT_TRUE(contains(result.errors, "tiffsplit: Error: Could not copy "
                                        "data from input to output."));
    /* The output name was already announced on stdout before the copy
     * failed, and the truncated output file is left behind. */
    EXPECT_EQ(result.output, splitName(prefix, 1) + "\n");
    EXPECT_TRUE(std::filesystem::exists(splitName(prefix, 1)));
}

/*
 * Every tag in tiffsplit_tiffcp()'s CopyField list that needs no particular
 * codec: one striped page with separate planes, one palette page and one tiled
 * page.  The codec-specific tags have tests of their own below.  Note that
 * ICCProfile is not in the list (see UnlistedTagsAreDropped).
 */
TEST_F(TiffSplit, EveryCopiedTagSurvives)
{
    const std::string input = regFile("tsplit-alltags-in.tif");
    const std::string prefix = regPrefix("tsplit-alltags-out-");

    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);

    ASSERT_NO_FATAL_FAILURE(
        setBasicFields(w, 16, 8, 8, 4, PHOTOMETRIC_RGB, COMPRESSION_NONE));
    const uint16_t extra = EXTRASAMPLE_UNASSALPHA;
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_EXTRASAMPLES, 1, &extra), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 4), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SUBFILETYPE, FILETYPE_REDUCEDIMAGE), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_THRESHHOLDING, THRESHHOLD_HALFTONE), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_FILLORDER, FILLORDER_LSB2MSB), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ORIENTATION, ORIENTATION_BOTRIGHT), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_MINSAMPLEVALUE, 3), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_MAXSAMPLEVALUE, 201), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_XRESOLUTION, 120.0), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_YRESOLUTION, 240.0), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_RESOLUTIONUNIT, RESUNIT_CENTIMETER), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_XPOSITION, 1.5), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_YPOSITION, 2.5), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEDEPTH, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PAGENUMBER, 2, 9), 1);
    const std::pair<uint32_t, const char *> strings[] = {
        {TIFFTAG_ARTIST, "an artist"},
        {TIFFTAG_IMAGEDESCRIPTION, "a description"},
        {TIFFTAG_MAKE, "a make"},
        {TIFFTAG_MODEL, "a model"},
        {TIFFTAG_SOFTWARE, "some software"},
        {TIFFTAG_DATETIME, "2026:12:23 12:34:56"},
        {TIFFTAG_HOSTCOMPUTER, "a host"},
        {TIFFTAG_PAGENAME, "a page name"},
        {TIFFTAG_DOCUMENTNAME, "a document name"},
        {TIFFTAG_FAXSUBADDRESS, "a subaddress"},
        {TIFFTAG_FAXDCS, "a dcs"},
    };
    for (const auto &[tag, value] : strings)
    {
        ASSERT_EQ(TIFFSetField(w, tag, value), 1) << tag;
    }
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_FAXRECVPARAMS, 0x12345678u), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_FAXRECVTIME, 4242u), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));

    ASSERT_NO_FATAL_FAILURE(
        setBasicFields(w, 8, 8, 8, 1, PHOTOMETRIC_PALETTE, COMPRESSION_NONE));
    std::vector<uint16_t> red(256), green(256), blue(256);
    for (size_t i = 0; i < 256; i++)
    {
        red[i] = static_cast<uint16_t>(i * 257);
        green[i] = static_cast<uint16_t>(65535 - i * 257);
        blue[i] = static_cast<uint16_t>(i * 17);
    }
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_COLORMAP, red.data(), green.data(),
                           blue.data()),
              1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 8), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));

    ASSERT_NO_FATAL_FAILURE(setBasicFields(
        w, 16, 16, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_NONE));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILELENGTH, 16), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_IMAGEDEPTH, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILEDEPTH, 1), 1);
    std::vector<uint8_t> tile(256, 0x33);
    ASSERT_EQ(TIFFWriteEncodedTile(w, 0, tile.data(), 256), 256);
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;

    TIFF *in = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(in, nullptr);
    {
        SCOPED_TRACE("striped page");
        TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
        ASSERT_NE(out, nullptr);
        for (const uint32_t tag :
             {TIFFTAG_SUBFILETYPE, TIFFTAG_IMAGEWIDTH, TIFFTAG_IMAGELENGTH,
              TIFFTAG_ROWSPERSTRIP, TIFFTAG_IMAGEDEPTH, TIFFTAG_FAXRECVPARAMS,
              TIFFTAG_FAXRECVTIME})
        {
            expectSameValue<uint32_t>(in, out, tag);
        }
        for (const uint32_t tag :
             {TIFFTAG_BITSPERSAMPLE, TIFFTAG_SAMPLESPERPIXEL,
              TIFFTAG_COMPRESSION, TIFFTAG_PHOTOMETRIC, TIFFTAG_THRESHHOLDING,
              TIFFTAG_FILLORDER, TIFFTAG_ORIENTATION, TIFFTAG_MINSAMPLEVALUE,
              TIFFTAG_MAXSAMPLEVALUE, TIFFTAG_RESOLUTIONUNIT,
              TIFFTAG_PLANARCONFIG, TIFFTAG_SAMPLEFORMAT})
        {
            expectSameValue<uint16_t>(in, out, tag);
        }
        for (const uint32_t tag : {TIFFTAG_XRESOLUTION, TIFFTAG_YRESOLUTION,
                                   TIFFTAG_XPOSITION, TIFFTAG_YPOSITION})
        {
            expectSameValue<float>(in, out, tag);
        }
        for (const auto &entry : strings)
        {
            expectSameString(in, out, entry.first);
        }
        uint16_t count = 0;
        uint16_t *types = nullptr;
        ASSERT_EQ(TIFFGetField(out, TIFFTAG_EXTRASAMPLES, &count, &types), 1);
        ASSERT_EQ(count, 1);
        EXPECT_EQ(types[0], EXTRASAMPLE_UNASSALPHA);
        uint16_t page = 0;
        uint16_t total = 0;
        ASSERT_EQ(TIFFGetField(out, TIFFTAG_PAGENUMBER, &page, &total), 1);
        EXPECT_EQ(page, 2);
        EXPECT_EQ(total, 9);
        TIFFClose(out);
    }
    {
        SCOPED_TRACE("palette page");
        TIFF *out = TIFFOpen(splitName(prefix, 2).c_str(), "r");
        ASSERT_NE(out, nullptr);
        uint16_t *outRed = nullptr;
        uint16_t *outGreen = nullptr;
        uint16_t *outBlue = nullptr;
        ASSERT_EQ(
            TIFFGetField(out, TIFFTAG_COLORMAP, &outRed, &outGreen, &outBlue),
            1);
        EXPECT_EQ(std::vector<uint16_t>(outRed, outRed + 256), red);
        EXPECT_EQ(std::vector<uint16_t>(outGreen, outGreen + 256), green);
        EXPECT_EQ(std::vector<uint16_t>(outBlue, outBlue + 256), blue);
        TIFFClose(out);
    }
    {
        SCOPED_TRACE("tiled page");
        ASSERT_EQ(TIFFSetDirectory(in, 2), 1);
        TIFF *out = TIFFOpen(splitName(prefix, 3).c_str(), "r");
        ASSERT_NE(out, nullptr);
        for (const uint32_t tag : {TIFFTAG_TILEWIDTH, TIFFTAG_TILELENGTH,
                                   TIFFTAG_IMAGEDEPTH, TIFFTAG_TILEDEPTH})
        {
            expectSameValue<uint32_t>(in, out, tag);
        }
        TIFFClose(out);
    }
    TIFFClose(in);
}

TEST_F(TiffSplit, FaxCodecTagsSurvive)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3) ||
        !TIFFIsCODECConfigured(COMPRESSION_CCITTFAX4))
    {
        GTEST_SKIP() << "CCITT codecs not configured";
    }

    const std::string input = regFile("tsplit-fax-in.tif");
    const std::string prefix = regPrefix("tsplit-fax-out-");
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(setBasicFields(
        w, 16, 8, 1, 1, PHOTOMETRIC_MINISWHITE, COMPRESSION_CCITTFAX3));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_GROUP3OPTIONS, GROUP3OPT_2DENCODING), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_BADFAXLINES, 5u), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_CLEANFAXDATA, CLEANFAXDATA_REGENERATED),
              1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_CONSECUTIVEBADFAXLINES, 2u), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));
    ASSERT_NO_FATAL_FAILURE(setBasicFields(
        w, 16, 8, 1, 1, PHOTOMETRIC_MINISWHITE, COMPRESSION_CCITTFAX4));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_GROUP4OPTIONS, 0u), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;

    TIFF *in = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(in, nullptr);
    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    expectSameValue<uint32_t>(in, out, TIFFTAG_GROUP3OPTIONS);
    expectSameValue<uint32_t>(in, out, TIFFTAG_BADFAXLINES);
    expectSameValue<uint32_t>(in, out, TIFFTAG_CONSECUTIVEBADFAXLINES);
    /* Looks wrong: CleanFaxData is a uint16_t tag, but tiffsplit_tiffcp()
     * copies it through a uint32_t variable.  On a little-endian host the value
     * lands in the right half; on a big-endian host it would not, so the
     * value is only checked on little-endian hosts.
     * TODO(maintainer): cite the issue number once filed. */
    const uint16_t one = 1;
    uint8_t firstByte = 0;
    std::memcpy(&firstByte, &one, 1);
    if (firstByte == 1)
    {
        expectSameValue<uint16_t>(in, out, TIFFTAG_CLEANFAXDATA);
    }
    TIFFClose(out);

    ASSERT_EQ(TIFFSetDirectory(in, 1), 1);
    out = TIFFOpen(splitName(prefix, 2).c_str(), "r");
    ASSERT_NE(out, nullptr);
    expectSameValue<uint32_t>(in, out, TIFFTAG_GROUP4OPTIONS);
    TIFFClose(out);
    TIFFClose(in);
}

TEST_F(TiffSplit, PredictorTagSurvives)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_LZW))
    {
        GTEST_SKIP() << "LZW codec not configured";
    }

    const std::string input = regFile("tsplit-predictor-in.tif");
    const std::string prefix = regPrefix("tsplit-predictor-out-");
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(setBasicFields(
        w, 16, 8, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_LZW));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);

    TIFF *in = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(in, nullptr);
    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    expectSameValue<uint16_t>(in, out, TIFFTAG_PREDICTOR);
    TIFFClose(out);
    TIFFClose(in);
}

TEST_F(TiffSplit, JpegTablesSurvive)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG codec not configured";
    }

    const std::string input = regFile("tsplit-jpeg-in.tif");
    const std::string prefix = regPrefix("tsplit-jpeg-out-");
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(setBasicFields(
        w, 16, 16, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_JPEG));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 16), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << "stderr was: " << result.errors;

    TIFF *in = TIFFOpen(input.c_str(), "r");
    ASSERT_NE(in, nullptr);
    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    uint32_t inCount = 0;
    uint32_t outCount = 0;
    const uint8_t *inTables = nullptr;
    const uint8_t *outTables = nullptr;
    ASSERT_EQ(TIFFGetField(in, TIFFTAG_JPEGTABLES, &inCount, &inTables), 1);
    ASSERT_EQ(TIFFGetField(out, TIFFTAG_JPEGTABLES, &outCount, &outTables), 1);
    ASSERT_GT(inCount, 0u);
    EXPECT_EQ(std::vector<uint8_t>(outTables, outTables + outCount),
              std::vector<uint8_t>(inTables, inTables + inCount));
    EXPECT_EQ(readRawStrip(out), readRawStrip(in));
    TIFFClose(out);
    TIFFClose(in);
}

/*
 * Looks wrong: tags that are not in the CopyField list are lost, among
 * them some that the pixel data depends on.  Without YCbCrSubsampling an
 * output of 1x1 subsampled data is read with the 2x2 default.
 * TODO(maintainer): cite the issue number once filed.
 */
TEST_F(TiffSplit, UnlistedTagsAreDropped)
{
    const std::string input = regFile("tsplit-unlisted-in.tif");
    const std::string prefix = regPrefix("tsplit-unlisted-out-");
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        setBasicFields(w, 8, 8, 8, 3, PHOTOMETRIC_YCBCR, COMPRESSION_NONE));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_YCBCRSUBSAMPLING, 1, 1), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ROWSPERSTRIP, 8), 1);
    const std::vector<uint8_t> profile(32, 0x42);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_ICCPROFILE, 32u, profile.data()), 1);
    const float white[2] = {0.25f, 0.5f};
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_WHITEPOINT, white), 1);
    ASSERT_NO_FATAL_FAILURE(writeStripsAndDirectory(w));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {input, prefix});
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_FALSE(result.signalled);

    TIFF *out = TIFFOpen(splitName(prefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    uint32_t count = 0;
    const void *data = nullptr;
    EXPECT_EQ(TIFFGetField(out, TIFFTAG_ICCPROFILE, &count, &data), 0);
    const float *outWhite = nullptr;
    EXPECT_EQ(TIFFGetField(out, TIFFTAG_WHITEPOINT, &outWhite), 0);
    uint16_t horizontal = 0;
    uint16_t vertical = 0;
    EXPECT_EQ(
        TIFFGetField(out, TIFFTAG_YCBCRSUBSAMPLING, &horizontal, &vertical), 0);
    EXPECT_EQ(TIFFGetFieldDefaulted(out, TIFFTAG_YCBCRSUBSAMPLING, &horizontal,
                                    &vertical),
              1);
    EXPECT_EQ(horizontal, 2);
    EXPECT_EQ(vertical, 2);
    TIFFClose(out);
}

TEST_F(TiffSplit, OversizedRawStripIsCopiedWhole)
{
    expectOversizedStrilesCopied(false);
}

TEST_F(TiffSplit, OversizedRawTileIsCopiedWhole)
{
    expectOversizedStrilesCopied(true);
}

TEST_F(TiffSplit, CorruptStripFailsWithCopyError)
{
    /* Each strip claims 100000 bytes of a file of a few hundred. */
    expectCopyError({false, COMPRESSION_NONE, 32, 100000, true}, {},
                    {"Read error"});
}

TEST_F(TiffSplit, CorruptTileFailsWithCopyError)
{
    expectCopyError({true, COMPRESSION_NONE, 256, 100000, true}, {},
                    {"Read error"});
}

TEST_F(TiffSplit, MemoryLimitBlocksStripReallocation)
{
    /* The decoded strip is within the limit; its byte count is not. */
    expectCopyError(
        {false, COMPRESSION_NONE, 32, 2u * 1024 * 1024, true}, {"-M", "1"},
        {"MemoryLimitError: re-allocation of 2097152 bytes is forbidden",
         "use -M option to change limit",
         "tiffsplit: Error: Can't re-allocate 2097152 bytes for strip-size."});
}

TEST_F(TiffSplit, MemoryLimitBlocksTileReallocation)
{
    expectCopyError(
        {true, COMPRESSION_NONE, 256, 2u * 1024 * 1024, true}, {"-M", "1"},
        {"MemoryLimitError: re-allocation of 2097152 bytes is forbidden",
         "use -M option to change limit",
         "tiffsplit: Error: Can't re-allocate 2097152 bytes for tile-size."});
}

/* Old-style JPEG is the one scheme for which the library does not estimate
 * missing byte counts, so it is how the tool's own check is reached. */
TEST_F(TiffSplit, MissingStripByteCountsFail)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "old-style JPEG codec not configured";
    }
    expectCopyError({false, COMPRESSION_OJPEG, 32, 0, false}, {},
                    {"tiffsplit: strip byte counts are missing"});
}

TEST_F(TiffSplit, MissingTileByteCountsFail)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_OJPEG))
    {
        GTEST_SKIP() << "old-style JPEG codec not configured";
    }
    expectCopyError({true, COMPRESSION_OJPEG, 256, 0, false}, {},
                    {"tiffsplit: tile byte counts are missing"});
}

TEST_F(TiffSplit, MemoryLimitBlocksOversizedTileAllocation)
{
    /* One 1200x1200 tile is 1440000 bytes, over a 1 MiB limit. */
    constexpr uint32_t kDim = 1200;
    constexpr size_t kTileSize = static_cast<size_t>(kDim) * kDim;
    const std::string input = regFile("tsplit-mtile-in.tif");
    const std::string prefix = regPrefix("tsplit-mtile-out-");
    std::vector<uint8_t> tile(kTileSize, 7);
    TIFF *w = TIFFOpen(input.c_str(), "w");
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(setBasicFields(
        w, kDim, kDim, 8, 1, PHOTOMETRIC_MINISBLACK, COMPRESSION_NONE));
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILEWIDTH, kDim), 1);
    ASSERT_EQ(TIFFSetField(w, TIFFTAG_TILELENGTH, kDim), 1);
    ASSERT_EQ(TIFFWriteEncodedTile(w, 0, tile.data(), kTileSize),
              static_cast<tmsize_t>(kTileSize));
    TIFFClose(w);

    const ToolResult result = runTool("tiffsplit", {"-M", "1", input, prefix});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(contains(result.errors, "MemoryLimitError: allocation of "
                                        "1440000 bytes is forbidden"))
        << "stderr was: " << result.errors;
    EXPECT_TRUE(contains(result.errors, "tiffsplit: Error: Can't allocate "
                                        "1440000 bytes for tile-size."))
        << "stderr was: " << result.errors;
    EXPECT_TRUE(contains(result.errors, "tiffsplit: Error: Could not copy "
                                        "data from input to output."));
    EXPECT_EQ(result.output, splitName(prefix, 1) + "\n");
}

TEST_F(TiffSplit, OutputByteOrderFollowsInput)
{
    const std::string beInput = regFile("tsplit-bigendian-in.tif");
    const std::string leInput = regFile("tsplit-littleendian-in.tif");
    const std::string bePrefix = regPrefix("tsplit-bigendian-out-");
    const std::string lePrefix = regPrefix("tsplit-littleendian-out-");
    const std::vector<uint8_t> pixels = pagePixels(0, 5, 4);

    TIFF *w = TIFFOpen(beInput.c_str(), "wb"); /* big-endian */
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(writeSimplePage(w, 5, 4, pixels, COMPRESSION_NONE));
    TIFFClose(w);
    w = TIFFOpen(leInput.c_str(), "wl"); /* little-endian */
    ASSERT_NE(w, nullptr);
    ASSERT_NO_FATAL_FAILURE(writeSimplePage(w, 5, 4, pixels, COMPRESSION_NONE));
    TIFFClose(w);

    ASSERT_EQ(runTool("tiffsplit", {beInput, bePrefix}).exitCode, 0);
    ASSERT_EQ(runTool("tiffsplit", {leInput, lePrefix}).exitCode, 0);

    TIFF *out = TIFFOpen(splitName(bePrefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    EXPECT_NE(TIFFIsBigEndian(out), 0);
    EXPECT_EQ(readStripPixels(out, pixels.size()), pixels);
    TIFFClose(out);

    out = TIFFOpen(splitName(lePrefix, 1).c_str(), "r");
    ASSERT_NE(out, nullptr);
    EXPECT_EQ(TIFFIsBigEndian(out), 0);
    EXPECT_EQ(readStripPixels(out, pixels.size()), pixels);
    TIFFClose(out);
}
