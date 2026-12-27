/*
 * ppm2tiff (tools/ppm2tiff.c) reading standard input, which it does when it is
 * given one file name.
 *
 * No raster here holds the bytes 0x0A, 0x0D or 0x1A: the tool makes standard
 * input binary only where HAVE_SETMODE is defined, which CMake does not do for
 * MSVC, and a text stream would change those bytes.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_ppm2tiff.h"

namespace
{

using namespace ppm2tifftool;

TEST(Ppm2TiffStdin, Pbm)
{
    const Files files;
    files.write(pnm("P4\n8 2\n", {0x81, 0x7E}));
    EXPECT_TRUE(quiet(files.runStdin()));
    EXPECT_EQ(tag16(files.out, TIFFTAG_PHOTOMETRIC), PHOTOMETRIC_MINISWHITE);
    EXPECT_EQ(rows(files.out), (Bytes{0x81, 0x7E}));
}

TEST(Ppm2TiffStdin, Pgm)
{
    const Files files;
    files.write(pnm("P5\n# c\n2 2\n255\n", {1, 2, 3, 0xFF}));
    EXPECT_TRUE(quiet(files.runStdin()));
    EXPECT_EQ(rows(files.out), (Bytes{1, 2, 3, 0xFF}));
}

TEST(Ppm2TiffStdin, Ppm16Bit)
{
    const Files files;
    const std::vector<uint16_t> values{0x0102, 0x0304, 0xFEDC};
    files.write(pnm("P6\n1 1\n65535\n", bigEndian16(values)));
    EXPECT_TRUE(quiet(files.runStdin()));
    EXPECT_EQ(tag16(files.out, TIFFTAG_SAMPLESPERPIXEL), 3);
    EXPECT_EQ(values16(files.out), values);
}

TEST(Ppm2TiffStdin, TheOptionsApply)
{
    const Files files;
    files.write(pnm("P5\n2 2\n255\n", {1, 2, 3, 4}));
    EXPECT_TRUE(quiet(files.runStdin({"-c", "none", "-r", "1", "-R", "300"})));
    EXPECT_EQ(tag32(files.out, TIFFTAG_ROWSPERSTRIP), 1U);
    EXPECT_EQ(storedRational(files.out, TIFFTAG_XRESOLUTION),
              (std::vector<uint32_t>{300, 1}));
}

TEST(Ppm2TiffStdin, ARefusedHeaderNamesStandardInput)
{
    for (const char *header :
         {"", "P3\n", "P5\n2 2\n", "P5\n2 2\n65536\n", "P5\n2 2\n255 "})
    {
        const Files files;
        files.write(header);
        EXPECT_TRUE(
            tifftest::ranExactly(files.runStdin(), 1, "", notPpm("<stdin>")))
            << header;
        EXPECT_FALSE(fileExists(files.out)) << header;
    }
}

TEST(Ppm2TiffStdin, AnUnsupportedMaxvalNamesStandardInput)
{
    const Files files;
    files.write("P5\n2 2\n100\n");
    EXPECT_TRUE(tifftest::ranExactly(files.runStdin(), 1, "",
                                     "<stdin>: unsupported maxval 100.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Ppm2TiffStdin, ASampleCountOfZeroRemovesTheOutput)
{
    const Files files;
    files.write("P5\n0 1\n255\n");
    EXPECT_TRUE(tifftest::ranExactly(files.runStdin(), 1, "",
                                     "<stdin>: sample count overflow\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* TODO(maintainer): cite the issue number once filed.  As from a file, a short
 * input succeeds. */
TEST(Ppm2TiffStdin, AShortRasterSucceeds)
{
    const Files files;
    files.write(pnm("P5\n2 2\n255\n", {1, 2, 3}));
    EXPECT_TRUE(tifftest::ranExactly(files.runStdin(), 0, "",
                                     "<stdin>: scanline 1: Read error.\n"));
    EXPECT_EQ(storedValue(readFile(files.out), TIFFTAG_STRIPBYTECOUNTS), 2U);
}

TEST(Ppm2TiffStdin, AnUnwritableOutputFails)
{
    const Files files;
    files.write(pnm("P5\n2 2\n255\n", {1, 2, 3, 4}));
    const std::string out = "tool_ppm2tiff_stdin_no_such_dir/out.tif";
    EXPECT_TRUE(tifftest::failsWith(
        tifftest::runToolWithStdin("ppm2tiff", {"-c", "none", out}, files.in),
        1, out));
}

TEST(Ppm2TiffStdin, AFailedEncodeRemovesTheOutput)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Files files;
    files.write(pnm("P5\n2 2\n255\n", {1, 2, 3, 4}));
    EXPECT_TRUE(tifftest::failsWith(files.runStdin({"-c", "lzw:99"}), 1,
                                    "\"Predictor\" value 99 not supported"));
    EXPECT_FALSE(fileExists(files.out));
}

} // namespace
