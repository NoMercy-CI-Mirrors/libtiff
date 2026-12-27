/*
 * Black-box tests of the command line of tiffmedian: the usage text, the
 * values of -C, -r and -c, and what each compression of -c writes.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffmedian.h"

using namespace tiffmediantool;
using tifftest::failsWith;
using tifftest::fileExists;
using tifftest::ranExactly;
using tifftest::runTool;

namespace
{

/* Four colours of bins' lower bounds, each with an entry of its own. */
std::vector<Rgb> fourColours()
{
    return {{200, 0, 0}, {0, 200, 0}, {0, 0, 200}, {96, 96, 96}};
}

/* A 4 by @p length image whose every row is fourColours(). */
Image columns(uint32_t length)
{
    const std::vector<Rgb> row = fourColours();
    std::vector<Rgb> pixels(size_t{4} * length);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = row[i % 4];
    }
    return colours(4, pixels);
}

/*
 * The median cut of fourColours(), in bins (25,0,0), (0,25,0), (0,0,25) and
 * (12,12,12), one pixel each.  All sides are 25, so red: half of 4 is reached
 * at bin 0, leaving green and blue below and grey and red above.  Both boxes
 * have 2 pixels, and the newer, the lower, is split first, across green
 * before blue: blue below, green above.  The other is longest in red (13
 * bins): grey below, red above.  The newest box is listed first, so the map
 * is grey, blue, green, red.
 */
std::vector<Rgb> fourColoursMap()
{
    return {{96, 96, 96}, {0, 0, 200}, {0, 200, 0}, {200, 0, 0}};
}

/* The indices of columns(@p length). */
Bytes columnIndices(uint32_t length)
{
    Bytes indices(size_t{4} * length);
    for (size_t i = 0; i < indices.size(); i++)
    {
        indices[i] = static_cast<uint8_t>(3 - i % 4);
    }
    return indices;
}

/* The output of @p files is columns(@p length) with @p compression and the
 * predictor @p predictor (0xFFFF for none). */
testing::AssertionResult isColumns(const Files &files, uint32_t length,
                                   uint16_t compression, uint16_t predictor)
{
    const uint16_t got = tag16(files.out, TIFFTAG_COMPRESSION);
    const uint16_t gotPredictor = tag16(files.out, TIFFTAG_PREDICTOR);
    if (got != compression || gotPredictor != predictor)
    {
        return testing::AssertionFailure()
               << "compression " << got << " predictor " << gotPredictor;
    }
    if (samples(files.out) != columnIndices(length))
    {
        return testing::AssertionFailure() << "other indices";
    }
    return hasPalette(files.out, fourColoursMap());
}

/* The run printed only the usage text, on standard error. */
testing::AssertionResult usageError(const ToolResult &result,
                                    const std::string &before = "")
{
    return ranExactly(result, 1, "", before + usageText());
}

#ifndef _WIN32
/* A 4 by 2 image of one colour. */
Image plainRgb() { return colours(4, std::vector<Rgb>(8, Rgb{64, 128, 192})); }

/* Whether @p path still holds plainRgb(). */
bool holdsPlain(const std::string &path)
{
    if (!fileExists(path))
    {
        return false;
    }
    const Output output(path);
    return output.tif != nullptr &&
           tag16(output.tif, TIFFTAG_PHOTOMETRIC) == PHOTOMETRIC_RGB &&
           samples(output.tif) == plainRgb().data;
}
#endif

} // namespace

TEST(TiffmedianArgs, TheWholeUsageText)
{
    EXPECT_TRUE(ranExactly(runTool("tiffmedian", {"-h"}), 0, usageText(), ""));
    EXPECT_TRUE(usageError(runTool("tiffmedian", {})));
}

/* -C is a decimal number from 2 to 256. */
TEST(TiffmedianArgs, ColourCountsWhichAreRefused)
{
    const struct
    {
        const char *value;
        const char *message;
    } cases[] = {
        {"1", "-C: colormap too small, min 2\n"},
        {"0", "-C: colormap too small, min 2\n"},
        {"-1", "-C: colormap too small, min 2\n"},
        {"257", "-C: colormap too big, max 256\n"},
        {"0x10", ""},
        {"", ""},
        {"1e2", ""},
        {"99999999999999999999", ""},
    };
    const Files files;
    files.write({columns(1)});
    for (const auto &c : cases)
    {
        EXPECT_TRUE(usageError(files.run({"-C", c.value}), c.message))
            << c.value;
        EXPECT_FALSE(fileExists(files.out)) << c.value;
    }
}

/* -r is a decimal number from -1 to 2^32 - 1.  0, and every value which is
 * negative as 32 bits, -1 among them, ask for the default, 8 KiB a strip: the
 * input's RowsPerStrip is not used.  The text at the top of tiffmedian.c says
 * that it is.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffmedianArgs, RowsPerStrip)
{
    const Files files;
    Image image = columns(5);
    image.rowsPerStrip = 1;
    const struct
    {
        std::vector<std::string> options;
        uint32_t rows;
    } cases[] = {{{}, 2048},
                 {{"-r", "1"}, 1},
                 {{"-r", "2"}, 2},
                 {{"-r", "7"}, 7},
                 {{"-r", "0"}, 2048},
                 {{"-r", "-1"}, 2048},
                 {{"-r", "2147483648"}, 2048},
                 {{"-r", "4294967295"}, 2048},
                 {{"-r", "2", "-r", "3"}, 3}};
    for (const auto &c : cases)
    {
        std::string options;
        for (const std::string &option : c.options)
        {
            options += option + " ";
        }
        ASSERT_TRUE(quiet(files.convert(image, c.options))) << options;
        EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), c.rows) << options;
        EXPECT_EQ(samples(files.out), columnIndices(5)) << options;
    }
}

TEST(TiffmedianArgs, RowsPerStripWhichAreRefused)
{
    const Files files;
    files.write({columns(1)});
    for (const char *value : {"-2", "4294967296", "0x2", "2x", ""})
    {
        EXPECT_TRUE(usageError(files.run({"-r", value}))) << value;
        EXPECT_FALSE(fileExists(files.out)) << value;
    }
}

/* lzw and zip are matched as prefixes, the others whole. */
TEST(TiffmedianArgs, CompressionsWhichAreRefused)
{
    const Files files;
    files.write({columns(1)});
    for (const char *value :
         {"", "lz", "LZW", "Zip", "deflate", "jpeg", "g4", "lzma", "none:1",
          "nonex", "packbitsx", "lzw:", "lzw:x", "lzw:-1", "lzw:65536",
          "zip:2.5", "zip:"})
    {
        EXPECT_TRUE(usageError(files.run({"-c", value}))) << value;
        EXPECT_FALSE(fileExists(files.out)) << value;
    }
}

namespace
{

struct SchemeCase
{
    const char *name;
    std::vector<std::string> options;
    uint16_t compression;
    uint16_t predictor;
};

void PrintTo(const SchemeCase &what, std::ostream *out) { *out << what.name; }

class TiffmedianScheme : public testing::TestWithParam<SchemeCase>
{
};

} // namespace

/* An image of one row, which every scheme of -c can write, with every build
 * of the library. */
TEST_P(TiffmedianScheme, OneRow)
{
    const SchemeCase &what = GetParam();
    SKIP_WITHOUT_CODEC(what.compression, what.name);
    const Files files;
    ASSERT_TRUE(quiet(files.convert(columns(1), what.options)));
    EXPECT_TRUE(isColumns(files, 1, what.compression, what.predictor));
}

/* With -r 1, so is an image of several rows. */
TEST_P(TiffmedianScheme, StripsOfOneRow)
{
    const SchemeCase &what = GetParam();
    SKIP_WITHOUT_CODEC(what.compression, what.name);
    const Files files;
    std::vector<std::string> all(what.options.size() + 2);
    all[0] = "-r";
    all[1] = "1";
    std::copy(what.options.begin(), what.options.end(), all.begin() + 2);
    ASSERT_TRUE(quiet(files.convert(columns(3), all)));
    EXPECT_TRUE(isColumns(files, 3, what.compression, what.predictor));
}

/*
 * What follows lzw or zip up to a colon is ignored, as is what follows a
 * predictor after another colon, and a predictor given for one -c stays for a
 * later one which gives none.
 * TODO(maintainer): cite the issue number once filed.
 */
INSTANTIATE_TEST_SUITE_P(
    Options, TiffmedianScheme,
    testing::Values(
        SchemeCase{"none", {"-c", "none"}, COMPRESSION_NONE, 0xFFFF},
        SchemeCase{
            "packbits", {"-c", "packbits"}, COMPRESSION_PACKBITS, 0xFFFF},
        SchemeCase{"lzw", {"-c", "lzw"}, COMPRESSION_LZW, 0xFFFF},
        SchemeCase{"lzw1", {"-c", "lzw:1"}, COMPRESSION_LZW, 1},
        SchemeCase{"lzw2", {"-c", "lzw:2"}, COMPRESSION_LZW, 2},
        SchemeCase{"lzwfoo", {"-c", "lzwfoo"}, COMPRESSION_LZW, 0xFFFF},
        SchemeCase{"lzwfoo2", {"-c", "lzwfoo:2"}, COMPRESSION_LZW, 2},
        SchemeCase{"lzw23", {"-c", "lzw:2:3"}, COMPRESSION_LZW, 2},
        SchemeCase{"zip", {"-c", "zip"}, COMPRESSION_ADOBE_DEFLATE, 0xFFFF},
        SchemeCase{"zip2", {"-c", "zip:2"}, COMPRESSION_ADOBE_DEFLATE, 2},
        SchemeCase{
            "zipper", {"-c", "zipper"}, COMPRESSION_ADOBE_DEFLATE, 0xFFFF},
        SchemeCase{"lzwThenZip",
                   {"-c", "lzw:2", "-c", "zip"},
                   COMPRESSION_ADOBE_DEFLATE,
                   2},
        SchemeCase{"zipThenNone",
                   {"-c", "zip:2", "-c", "none"},
                   COMPRESSION_NONE,
                   0xFFFF}),
    [](const testing::TestParamInfo<SchemeCase> &info)
    { return std::string(info.param.name); });

/* Without -r, LZW and PackBits write several rows too. */
TEST(TiffmedianArgs, LzwAndPackBitsOfSeveralRows)
{
    const Files files;
    for (const auto &[name, compression] :
         {std::pair{"lzw", COMPRESSION_LZW},
          std::pair{"packbits", COMPRESSION_PACKBITS}})
    {
        if (!TIFFIsCODECConfigured(static_cast<uint16_t>(compression)))
        {
            continue;
        }
        ASSERT_TRUE(quiet(files.convert(columns(3), {"-c", name}))) << name;
        EXPECT_TRUE(
            isColumns(files, 3, static_cast<uint16_t>(compression), 0xFFFF))
            << name;
    }
}

/* A build of the library with libdeflate cannot write a Deflate strip of
 * several rows a row at a time when ImageLength is not set first, as here: it
 * compresses the first row as the whole strip and refuses the second without
 * a message.  The tool exits with status 1, without a message either, and
 * removes the output.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffmedianArgs, DeflateStripsOfSeveralRows)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const Files files;
#ifdef LIBDEFLATE_SUPPORT
    for (const char *scheme : {"zip", "zip:2"})
    {
        EXPECT_TRUE(
            ranExactly(files.convert(columns(2), {"-c", scheme}), 1, "", ""))
            << scheme;
        EXPECT_FALSE(fileExists(files.out)) << scheme;
    }
#else
    ASSERT_TRUE(quiet(files.convert(columns(2), {"-c", "zip"})));
    EXPECT_TRUE(isColumns(files, 2, COMPRESSION_ADOBE_DEFLATE, 0xFFFF));
#endif
}

/* The floating point predictor is taken by -c and refused when the first row
 * is written. */
TEST(TiffmedianArgs, PredictorWhichTheCodecRefuses)
{
    const Files files;
    for (const auto &[scheme, compression] :
         {std::pair{"lzw:3", COMPRESSION_LZW},
          std::pair{"zip:3", COMPRESSION_ADOBE_DEFLATE}})
    {
        if (!TIFFIsCODECConfigured(static_cast<uint16_t>(compression)))
        {
            continue;
        }
        EXPECT_TRUE(failsWith(files.convert(columns(1), {"-c", scheme}), 1,
                              "Floating point \"Predictor\" not supported"))
            << scheme;
        EXPECT_FALSE(fileExists(files.out)) << scheme;
    }
}

#ifndef _WIN32
/* Not built on Windows, where a mapped file cannot be truncated. */

/* Naming the input as the output, an invalid invocation, destroys the input:
 * the run succeeds, with and without mmap, and leaves the output in its
 * place.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffmedianArgs, InputNamedAsOutput)
{
    const Files files;
    files.write({plainRgb()});
    ASSERT_TRUE(holdsPlain(files.in));
    const ToolResult result = runTool("tiffmedian", {files.in, files.in});
    ASSERT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(fileExists(files.in));
    EXPECT_FALSE(holdsPlain(files.in));
}

/* The same with an image of several pages of memory kills the tool with
 * SIGBUS where the input is mapped: tiffmedian f.tif f.tif, f.tif being a
 * 200 by 200 RGB image.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffmedianArgs, DISABLED_LargeInputNamedAsOutput)
{
    const Files files;
    files.write({colours(200, std::vector<Rgb>(40000, Rgb{200, 8, 8}))});
    const ToolResult result = runTool("tiffmedian", {files.in, files.in});
    EXPECT_FALSE(result.signalled);
}
#endif
