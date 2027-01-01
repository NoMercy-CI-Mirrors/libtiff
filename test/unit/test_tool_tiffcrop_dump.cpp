/*
 * Black-box tests of the dump files of tiffcrop -D.  A text dump is read as
 * its headings and, in order, the bytes of the lines of binary digits under
 * them, with either line end; a binary dump is the bytes themselves.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::filePages;
using tiffcropinputs::grid;
using tiffcropinputs::noise;
using tiffcroptool::converted;
using tiffcroptool::Files;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::readFile;
using tifftest::ToolResult;
using toolsamples::ByteOrder;
using toolsamples::Bytes;
using toolsamples::Layout;
using toolsamples::Raster;

namespace
{

/* A text dump: every line but those of binary digits, and the bytes those
 * give. */
struct Text
{
    std::vector<std::string> headings;
    Bytes data;
};

/* @p parts one after another. */
Bytes together(const std::vector<Bytes> &parts)
{
    size_t size = 0;
    for (const Bytes &part : parts)
    {
        size += part.size();
    }
    Bytes all(size);
    size_t at = 0;
    for (const Bytes &part : parts)
    {
        for (const uint8_t byte : part)
        {
            all[at++] = byte;
        }
    }
    return all;
}

/* The bytes of @p line when it is words of 8 binary digits alone; none
 * otherwise. */
Bytes dataOf(const std::string &line)
{
    Bytes found(line.size() / 8);
    size_t count = 0;
    size_t at = line.find_first_not_of(' ');
    while (at != std::string::npos)
    {
        const size_t end = line.find(' ', at);
        const std::string word = line.substr(at, end - at);
        if (word.size() != 8 ||
            word.find_first_not_of("01") != std::string::npos)
        {
            return {};
        }
        found.at(count++) = static_cast<uint8_t>(std::stoul(word, nullptr, 2));
        at = line.find_first_not_of(' ', at + 8);
    }
    return {found.begin(), found.begin() + static_cast<std::ptrdiff_t>(count)};
}

Text textOf(const std::string &path)
{
    Text text;
    const std::string whole = readFile(path);
    /* A line of data holds at least one word, so there are no more of them
     * than this. */
    std::vector<Bytes> parts(whole.size() / 8 + 1);
    size_t count = 0;
    size_t at = 0;
    while (at < whole.size())
    {
        size_t end = whole.find('\n', at);
        end = end == std::string::npos ? whole.size() : end;
        std::string line = whole.substr(at, end - at);
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        Bytes data = dataOf(line);
        if (data.empty())
        {
            text.headings.insert(text.headings.end(), line);
        }
        else
        {
            parts.at(count++) = std::move(data);
        }
        at = end + 1;
    }
    text.data = together(parts);
    return text;
}

Bytes rawOf(const std::string &path)
{
    const std::string whole = readFile(path);
    return {whole.begin(), whole.end()};
}

/* @p count bytes of @p data from @p at. */
Bytes part(const Bytes &data, size_t at, size_t count)
{
    return {data.begin() + static_cast<std::ptrdiff_t>(at),
            data.begin() + static_cast<std::ptrdiff_t>(at + count)};
}

/* The packed rows of @p image on this host, as the tool holds them. */
Bytes held(const Raster &image)
{
    return toolsamples::pack(image, toolsamples::hostOrder());
}

/* The level which -D gives without "level:". */
const char *const kDefaulted = ": Defaulting to dump level 1, no data..\n";

/* The files of a test and the names of its dumps. */
class TiffcropDump : public testing::Test
{
  protected:
    /* -D with the format, level and both dump files. */
    std::vector<std::string> dumping(const std::string &format, int level)
    {
        return {"-D", "format:" + format + ",level:" + std::to_string(level) +
                          ",input:" + stem + ",output:" + stem};
    }

    Files files;
    const std::string stem = files.other("dump");
    const std::string readText = files.other("dump-read-001.txt");
    const std::string writeText = files.other("dump-write-001.txt");
    const std::string readRaw = files.other("dump-read-001.raw");
    const std::string writeRaw = files.other("dump-write-001.raw");
    const std::string out = files.other("out.tif");
};

/* ------------------------------ level 1 ------------------------------ */

TEST_F(TiffcropDump, LevelOneDescribesStripsAndTheCrop)
{
    Layout layout;
    layout.rowsPerStrip = 2;
    const std::string in = files.image(grid(12, 6), layout);
    EXPECT_EQ(converted(dumping("txt", 1), in, out), kDefaulted);
    EXPECT_EQ(textOf(readText).headings,
              (std::vector<std::string>{
                  "Reading image 1 from " + in,
                  (" Stripsize: 24, Number of Strips: 3, Rows per Strip: 2, "
                   "Scanline size: 12")}));
    EXPECT_EQ(textOf(writeText).headings,
              (std::vector<std::string>{
                  "Writing image 1 from " + in,
                  " Margins: Top: 0  Left: 0  Bottom: 0  Right: 0",
                  (" Crop region within margins: Adjusted Width:      12  "
                   "Length:      6"),
                  " Completed run for " + out}));
}

TEST_F(TiffcropDump, LevelOneDescribesTiles)
{
    Layout layout;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    const std::string in = files.image(grid(20, 18), layout);
    EXPECT_EQ(converted(dumping("txt", 1), in, out), kDefaulted);
    EXPECT_EQ(textOf(readText).headings,
              (std::vector<std::string>{
                  "Reading image 1 from " + in,
                  " Tilesize: 256, Number of Tiles: 4, Tile row size: 16"}));
}

TEST_F(TiffcropDump, LevelOneDescribesMarginsAndTheZone)
{
    const std::string in = files.image(grid(10, 3));
    (void)converted(
        tiffcroptool::joined(dumping("txt", 1), {"-m", "0,1,0,1", "-U", "px"}),
        in, out);
    const Text written = textOf(writeText);
    EXPECT_EQ(written.headings,
              (std::vector<std::string>{
                  "Writing image 1 from " + in,
                  " Margins: Top: 0  Left: 1  Bottom: 0  Right: 1",
                  (" Crop region within margins: Adjusted Width:       8  "
                   "Length:      3"),
                  (" Zone 1, width:    8, length:    3, x1:    1  x2:    8  "
                   "y1:    0  y2:    2"),
                  " Completed run for " + out}));
}

/* Where the run ends before an output is opened, the dump says so. */
TEST_F(TiffcropDump, FailedRunSaysThatNoOutputWasOpened)
{
    const std::string in = files.image(grid(10, 3));
    const ToolResult r =
        tiffcrop(tiffcroptool::joined(dumping("txt", 1),
                                      {"-S", "1:1", "-H", "1", "-V", "1"}),
                 {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    const Text written = textOf(writeText);
    ASSERT_FALSE(written.headings.empty());
    EXPECT_EQ(written.headings.back(), " Completed run for (not opened)");
}

/* Level 1 dumps the data of separate strips as they are written, one plane at
 * a time.  The rows of a strip are all said to be at the offset of its first.
 * See issue #1324. */
TEST_F(TiffcropDump, LevelOneDumpsSeparateStrips)
{
    const Raster image = noise(10, 3, 2, 8);
    Layout layout;
    layout.rowsPerStrip = 2;
    const std::string in = files.image(image, layout);
    (void)converted(tiffcroptool::joined(dumping("txt", 1), {"-p", "separate"}),
                    in, out);
    const Text written = textOf(writeText);
    EXPECT_EQ(written.data, toolsamples::packPlanes(image, ByteOrder::little));
    EXPECT_EQ(
        written.headings,
        (std::vector<std::string>{
            "Writing image 1 from " + in,
            " Margins: Top: 0  Left: 0  Bottom: 0  Right: 0",
            (" Crop region within margins: Adjusted Width:      10  Length:    "
             "  3"),
            (" Sample  1, Strip:  1, bytes:   20, Row    1, bytes:   10, Input "
             "offset:      0"),
            " Row    1, 10 bytes at offset 0",
            " Row    2, 10 bytes at offset 0",
            (" Sample  1, Strip:  2, bytes:   10, Row    3, bytes:   10, Input "
             "offset:     40"),
            " Row    3, 10 bytes at offset 20",
            (" Sample  2, Strip:  3, bytes:   20, Row    1, bytes:   10, Input "
             "offset:      0"),
            " Row    1, 10 bytes at offset 0",
            " Row    2, 10 bytes at offset 0",
            (" Sample  2, Strip:  4, bytes:   10, Row    3, bytes:   10, Input "
             "offset:     40"),
            " Row    3, 10 bytes at offset 20", " Completed run for " + out}));
}

/* ------------------------------ level 2 ------------------------------ */

TEST_F(TiffcropDump, LevelTwoDumpsTheImageRead)
{
    const Raster image = noise(12, 2, 1, 8);
    const std::string in = files.image(image);
    (void)converted(dumping("txt", 2), in, out);
    const Text read = textOf(readText);
    EXPECT_EQ(read.data, held(image));
    EXPECT_EQ(read.headings,
              (std::vector<std::string>{
                  "Reading image 1 from " + in,
                  (" Stripsize: 24, Number of Strips: 1, Rows per Strip: 2, "
                   "Scanline size: 12"),
                  ("loadImage Image width 12, length 2, Raw image data,   24 "
                   "bytes"),
                  " Bits per sample 8, Samples per pixel 1",
                  " Row    1, 12 bytes at offset 0",
                  " Row    2, 12 bytes at offset 12"}));
}

/* The bytes of a level 2 dump of separate strips of 2 rows, of 3 samples of
 * @p image: for each row, @p cols bytes of each plane and the combined row,
 * and then the image as tiffcrop_loadImage() dumps it, one scanline (of one
 * plane) a row. */
Bytes levelTwoOfPlanes(const Raster &image)
{
    const Bytes combined = held(image);
    const size_t line = toolsamples::rowBytes(image.width, 1, image.bits);
    const size_t row = line * image.samples;
    std::vector<Bytes> parts((image.samples + 1) * image.length + image.length);
    size_t i = 0;
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (uint16_t s = 0; s < image.samples; s++)
        {
            /* As many bytes as the row has pixels, of a row of the plane. */
            parts.at(i++) =
                part(held(toolsamples::plane(image, s)), y * line, image.width);
        }
        parts.at(i++) = part(combined, y * row, row);
    }
    for (uint32_t y = 0; y < image.length; y++)
    {
        parts.at(i++) = part(combined, y * line, line);
    }
    return together(parts);
}

/* tiffcrop_loadImage() dumps as many bytes of each row as a row of one plane
 * has, at that spacing, so only the start of the interleaved image is shown.
 * The input rows of samples of more than a byte are cut to the number of
 * pixels.
 * See issue #1324. */
TEST_F(TiffcropDump, LevelTwoOfSeparatePlanesShowsParts)
{
    for (const uint16_t bits : {uint16_t{8}, uint16_t{16}})
    {
        SCOPED_TRACE(bits);
        const Raster image = noise(4, 2, 3, bits);
        Layout layout;
        layout.planar = PLANARCONFIG_SEPARATE;
        const std::string in = files.image(image, layout);
        (void)converted(dumping("txt", 2), in, out);
        const Text read = textOf(readText);
        EXPECT_EQ(read.data, levelTwoOfPlanes(image));
        ASSERT_GE(read.headings.size(), 4U);
        EXPECT_EQ(read.headings[2],
                  "combineSeparateSamplesBytes Input data, Sample 0");
        EXPECT_EQ(read.headings[3], " Row    1, 4 bytes at offset 0");
    }
}

/* The planes of samples which are no whole bytes are joined by routines which
 * dump the combined rows at level 2. */
TEST_F(TiffcropDump, LevelTwoOfPackedPlanesDumpsTheCombinedRows)
{
    for (const uint16_t bits : {uint16_t{4}, uint16_t{10}})
    {
        SCOPED_TRACE(bits);
        const Raster image = noise(8, 2, 3, bits);
        Layout layout;
        layout.planar = PLANARCONFIG_SEPARATE;
        const std::string in = files.image(image, layout);
        (void)converted(dumping("txt", 2), in, out);
        const Text read = textOf(readText);
        const Bytes combined = held(image);
        ASSERT_GE(read.data.size(), combined.size());
        EXPECT_EQ(part(read.data, 0, combined.size()), combined);
    }
}

/* The routine with 64 bits at hand dumps the first row for every row.
 * See issue #1324. */
TEST_F(TiffcropDump, LevelTwoOfDeepPackedPlanesRepeatsTheFirstRow)
{
    const Raster image = noise(8, 2, 3, 17);
    Layout layout;
    layout.planar = PLANARCONFIG_SEPARATE;
    const std::string in = files.image(image, layout);
    (void)converted(dumping("txt", 2), in, out);
    const Text read = textOf(readText);
    const Bytes combined = held(image);
    const size_t row = combined.size() / 2;
    ASSERT_GE(read.data.size(), combined.size());
    EXPECT_EQ(part(read.data, 0, row), part(combined, 0, row));
    EXPECT_EQ(part(read.data, row, row), part(combined, 0, row));
    EXPECT_NE(part(combined, 0, row), part(combined, row, row));
}

/* ------------------------------ level 3 ------------------------------ */

/* How many of @p headings begin with @p start and hold @p word. */
size_t linesLike(const std::vector<std::string> &headings,
                 const std::string &start, const std::string &word)
{
    size_t count = 0;
    for (const std::string &heading : headings)
    {
        count +=
            heading.rfind(start, 0) == 0 && contains(heading, word) ? 1 : 0;
    }
    return count;
}

/* Level 3 traces the joining of planes of packed samples, one entry for each
 * sample.  Only the routine with 8 bits at hand also dumps each combined row,
 * as it does at level 2. */
TEST_F(TiffcropDump, LevelThreeTracesEachSampleOfPackedPlanes)
{
    struct Case
    {
        uint16_t bits;
        uint16_t samples;
    };
    /* One case for each of the four routines: of 8, 16, 24 and 32 bits at
     * hand.  The 31-bit case is 11 wide, where the last read of a plane ends
     * with its buffer: at widths 8, 9, 16 and 17 it reads past it. */
    for (const Case &c : {Case{4, 2}, Case{10, 1}, Case{10, 3}, Case{31, 3}})
    {
        SCOPED_TRACE(std::to_string(c.bits) + " bits, " +
                     std::to_string(c.samples) + " samples");
        const Raster image = noise(11, 3, c.samples, c.bits);
        Layout layout;
        layout.planar = PLANARCONFIG_SEPARATE;
        const std::string in = files.image(image, layout);
        (void)converted(dumping("txt", 3), in, out);
        const Text read = textOf(readText);
        ASSERT_GE(read.headings.size(), 4U);
        char scanline[80];
        std::snprintf(
            scanline, sizeof(scanline),
            " Image width 11, length 3, Scanline size, %4u bytes",
            static_cast<unsigned>(toolsamples::rowBytes(11, 1, c.bits)));
        if (sizeof(tmsize_t) == 8)
        {
            EXPECT_EQ(read.headings[2], scanline);
        }
        else
        {
            /* The tool prints the scanline size, a tmsize_t, with the
             * format of a 64-bit integer, so where tmsize_t has 32 bits
             * the number is not the size.
             * TODO(maintainer): cite the issue number once filed. */
            EXPECT_EQ(read.headings[2].rfind(
                          " Image width 11, length 3, Scanline size,", 0),
                      0U)
                << read.headings[2];
        }
        EXPECT_EQ(linesLike(read.headings, " Row ", ", Sample"),
                  size_t{33} * c.samples);
        EXPECT_EQ(
            linesLike(read.headings, "combineSeparateSamples", "Output data"),
            c.bits == 4 ? 3U : 0U);
    }
}

/* ------------------------------ level 4 ------------------------------ */

/* Level 4 dumps what is split from the image for separate strips.  The
 * heading gives one row more than the strip has.
 * See issue #1324. */
TEST_F(TiffcropDump, LevelFourDumpsThePlanesOfStrips)
{
    const Raster image = noise(10, 2, 3, 8);
    const std::string in = files.image(image);
    (void)converted(tiffcroptool::joined(dumping("txt", 4), {"-p", "separate"}),
                    in, out);
    const Text written = textOf(writeText);
    EXPECT_EQ(written.data, toolsamples::packPlanes(image, ByteOrder::little));
    EXPECT_EQ(linesLike(written.headings,
                        "extractContigSamplesToBuffer Sample ", ", 3 rows"),
              3U);
}

/* And what is split or copied into tiles, padded to the size of the tile. */
TEST_F(TiffcropDump, LevelFourDumpsTheRowsOfTiles)
{
    const Raster image = noise(10, 2, 3, 8);
    const std::string in = files.image(image);
    const Raster tile =
        toolsamples::paste(toolsamples::blank(16, 2, 3, 8), image, 0, 0);
    (void)converted(
        tiffcroptool::joined(dumping("txt", 4), {"-t", "-w", "16", "-l", "16"}),
        in, out);
    Text written = textOf(writeText);
    EXPECT_EQ(written.data, held(tile));
    EXPECT_EQ(linesLike(written.headings,
                        "extractContigSamplesToTileBuffer Sample 1,",
                        " 3 rows"),
              1U);
    (void)converted(
        tiffcroptool::joined(dumping("txt", 4),
                             {"-t", "-w", "16", "-l", "16", "-p", "separate"}),
        in, out);
    written = textOf(writeText);
    EXPECT_EQ(written.data, toolsamples::packPlanes(tile, ByteOrder::little));
    EXPECT_EQ(linesLike(written.headings,
                        "extractContigSamplesToTileBuffer Sample ", " 3 rows"),
              3U);
}

/* ------------------------------- binary ------------------------------- */

/* A binary dump is named .raw, where the documentation says .bin.
 * See issue #1324. */
TEST_F(TiffcropDump, BinaryDumpsAreTheDataAlone)
{
    const Raster image = noise(12, 2, 1, 8);
    const std::string in = files.image(image);
    EXPECT_EQ(converted(dumping("raw", 2), in, out), "");
    EXPECT_EQ(rawOf(readRaw), held(image));
    EXPECT_EQ(rawOf(writeRaw), Bytes());
    EXPECT_FALSE(fileExists(files.other("dump-read-001.bin")));
}

TEST_F(TiffcropDump, BinaryDumpsOfSeparatePlanes)
{
    const Raster image = noise(4, 2, 3, 8);
    Layout layout;
    layout.planar = PLANARCONFIG_SEPARATE;
    const std::string in = files.image(image, layout);
    EXPECT_EQ(converted(dumping("raw", 2), in, out), "");
    EXPECT_EQ(rawOf(readRaw), levelTwoOfPlanes(image));
    EXPECT_EQ(converted(dumping("raw", 4), in, out), "");
    EXPECT_EQ(rawOf(writeRaw),
              toolsamples::packPlanes(image, ByteOrder::little));
}

/* The trace of a binary dump writes words of 16, 32 and 64 bits and then
 * reports that it could not.
 * See issue #1324. */
TEST_F(TiffcropDump, BinaryTraceOfWordsReportsAFailedWrite)
{
    /* 31 bits at width 11 only, as above. */
    struct Case
    {
        uint16_t bits;
        uint16_t samples;
    };
    const std::string failed =
        said("", "Unable to write binary data to dump file");
    for (const Case &c : {Case{10, 1}, Case{10, 3}, Case{31, 3}})
    {
        SCOPED_TRACE(std::to_string(c.bits) + " bits, " +
                     std::to_string(c.samples) + " samples");
        const Raster image = noise(11, 3, c.samples, c.bits);
        Layout layout;
        layout.planar = PLANARCONFIG_SEPARATE;
        const std::string in = files.image(image, layout);
        const std::string errors = converted(dumping("raw", 3), in, out);
        EXPECT_TRUE(contains(errors, failed)) << errors;
        EXPECT_FALSE(rawOf(readRaw).empty());
    }
}

/* --------------------------- several images --------------------------- */

TEST_F(TiffcropDump, EachImageHasItsOwnFiles)
{
    const Raster first = noise(5, 2, 1, 8);
    const Raster second = noise(7, 3, 1, 8);
    const std::string in = files.write(filePages({first, second}));
    const std::string readSecond = files.other("dump-read-002.raw");
    const std::string writeSecond = files.other("dump-write-002.raw");
    (void)converted(dumping("raw", 2), in, out);
    EXPECT_EQ(rawOf(readRaw), held(first));
    EXPECT_EQ(rawOf(readSecond), held(second));
    EXPECT_TRUE(fileExists(writeRaw));
    EXPECT_TRUE(fileExists(writeSecond));
}

/* A dump file which cannot be opened ends the run before the image is read. */
TEST_F(TiffcropDump, FileWhichCannotBeOpened)
{
    const std::string in = files.image(grid(8, 6));
    const std::string missing = files.other("no-such-directory") + "/dump";
    struct Case
    {
        const char *which;
        const char *name;
    };
    for (const Case &c :
         {Case{"input", "-read-001.txt"}, Case{"output", "-write-001.txt"}})
    {
        SCOPED_TRACE(c.which);
        const ToolResult r = tiffcrop(
            {"-D", std::string("format:txt,") + c.which + ":" + missing},
            {in, out});
        EXPECT_TRUE(tifftest::ranExactly(
            r, 1, "",
            kDefaulted + said("Unable to open dump file for writing",
                              missing + c.name)));
        EXPECT_FALSE(fileExists(out));
    }
}

/* ------------------------------ debug ------------------------------ */

/* -D debug reports the page which the sections are cut for; with -S it has no
 * name. */
TEST_F(TiffcropDump, DebugLevelDescribesThePage)
{
    const std::string in =
        files.image(grid(32, 32), tiffcropinputs::resolved());
    struct Case
    {
        std::vector<std::string> options;
        const char *name;
        const char *size;
    };
    for (const Case &c :
         {Case{{"-S", "2:1"}, "", "32.00, length: 32.00"},
          Case{{"-P", "letter"}, "letter", "8.50, length: 11.00"}})
    {
        SCOPED_TRACE(c.options.front());
        const std::string errors = converted(
            tiffcroptool::joined({"-D", "debug:1"}, c.options), in, out);
        EXPECT_TRUE(contains(
            errors,
            said("", std::string("Page size: ") + c.name +
                         ", Vres: 72.00, Hres: 72.00, Hmargin: 0.00, "
                         "Vmargin: 0.00") +
                said("", std::string("Res_unit: 2, Scale: 1.00, Page width: ") +
                             c.size)))
            << errors;
    }
}

/* ------------------- the place a sanitizer reports ------------------- */

/*   tiffcrop -D format:txt,level:3,input:dump in.tif out.tif
 * 25 bits, one separate plane in strips.  Also 26 to 31 bits with one
 * sample, and 17 to 23 and 25 to 31 with two or three; for 27 and 29 to 31
 * bits it depends on the width. AddressSanitizer: heap-buffer-overflow in
 * tools/tiffcrop/dump.c, tiffcrop_dump_data(), called from
 * tools/tiffcrop/combine.c, tiffcrop_combineSeparateSamples32bits(), which
 * dumps 8 bytes of a buffer from the place it reads.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST_F(TiffcropDump, DISABLED_LevelThreeReadsPastAPlane)
{
    const Raster image = noise(8, 1, 1, 25);
    Layout layout;
    layout.planar = PLANARCONFIG_SEPARATE;
    const std::string in = files.image(image, layout);
    (void)converted(tiffcroptool::joined(dumping("txt", 3), {"-s"}), in, out);
    EXPECT_EQ(rasterOf(out), image);
}

} // namespace
