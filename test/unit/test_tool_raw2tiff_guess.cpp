/*
 * The size which raw2tiff (tools/raw2tiff.c) guesses when -w, -l or both are
 * missing.  With both missing it compares two rows at each width which
 * divides the number of samples and keeps the widest correlation; the images
 * here are noise in which only the intended width has two rows which
 * correlate exactly, so the answer does not depend on a rounding.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_raw2tiff.h"

namespace
{

using namespace raw2tifftool;

const char *const kBoth = "Image width and height are not specified.\n";

std::string guessed(uint32_t width, uint32_t length)
{
    return std::string(kBoth) + "Width is guessed as " + std::to_string(width) +
           ", height is guessed as " + std::to_string(length) + ".\n";
}

/* What a guess which gives a size of 0 writes. */
std::string nothingGuessed()
{
    return guessed(0, 0) + "Too large nbands value specified.\n";
}

/* The run succeeded, guessed @p width x @p length and copied @p input. */
void expectGuess(const Files &files, const ToolResult &result, uint32_t width,
                 uint32_t length, const Bytes &input)
{
    EXPECT_TRUE(tifftest::ranExactly(result, 0, "", guessed(width, length)));
    ASSERT_TRUE(fileExists(files.out));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{width, length, 1}));
    EXPECT_EQ(rows(files.out), input);
}

struct GuessCase
{
    const char *name;
    const char *type;
    Bytes (*samples)(const std::vector<int32_t> &);
    size_t swapped; /* the size of the samples which -s reverses */
    uint32_t range;
    int32_t low;
};

class Raw2TiffGuessType : public testing::TestWithParam<GuessCase>
{
};

/* 20 x 50 samples of each type, numbers of the host. */
TEST_P(Raw2TiffGuessType, FindsTheWidthOfTwoCorrelatedRows)
{
    const GuessCase &c = GetParam();
    const Bytes input = c.samples(middleRowsImage(20, 50, c.range, c.low));
    const Files files;
    const ToolResult result = files.convert(input, plain({"-d", c.type}));
    expectGuess(files, result, 20, 50, input);
}

/* With -s the bytes of the samples are reversed before they are compared, so
 * the input here has them reversed already.  -s does nothing to samples of
 * one byte, and leaves floats alone. */
TEST_P(Raw2TiffGuessType, FindsTheWidthOfSwappedSamples)
{
    const GuessCase &c = GetParam();
    const Bytes wanted = c.samples(middleRowsImage(20, 50, c.range, c.low));
    const Files files;
    const ToolResult result = files.convert(reversedSamples(wanted, c.swapped),
                                            plain({"-s", "-d", c.type}));
    expectGuess(files, result, 20, 50, wanted);
}

INSTANTIATE_TEST_SUITE_P(
    Types, Raw2TiffGuessType,
    testing::Values(
        GuessCase{"Byte", "byte", &samplesOf<uint8_t>, 1, 200, 0},
        GuessCase{"SByte", "sbyte", &samplesOf<int8_t>, 1, 200, -100},
        GuessCase{"Short", "short", &samplesOf<uint16_t>, 2, 20000, 0},
        GuessCase{"SShort", "sshort", &samplesOf<int16_t>, 2, 20000, -10000},
        GuessCase{"Long", "long", &samplesOf<uint32_t>, 4, 30000, 0},
        GuessCase{"SLong", "slong", &samplesOf<int32_t>, 4, 30000, -15000},
        GuessCase{"Float", "float", &samplesOf<float>, 1, 20000, -10000},
        GuessCase{"Double", "double", &samplesOf<double>, 8, 20000, -10000}),
    [](const testing::TestParamInfo<GuessCase> &info)
    { return info.param.name; });

/* Whether -s is given decides which bytes of a double are compared.  Each
 * sample here is a finite number of moderate size read either way: its most
 * and least significant bytes are both 0x40, so the value is in [2, 4) and 12
 * of its bits, either those of a or those of b, step it by 1/2048:
 *
 *   without -s: 0x40, b >> 8, b & 0xFF, 0, 0, a & 0xFF, a >> 8, 0x40
 *   with -s:    0x40, a >> 8, a & 0xFF, 0, 0, b & 0xFF, b >> 8, 0x40
 *
 * (most significant byte first).  The other 12 bits move the value by less
 * than 1e-8 of it.  a is a 20 x 50 image and b a 10 x 100 one, so the rows
 * compared at that width correlate to 1 within 1e-9 and those of every other
 * width to less than 0.8.  Nothing underflows and the sums lose few digits, so
 * the answer is the same with double and with extended precision. */
TEST(Raw2TiffGuess, SwabDecidesWhichBytesOfADoubleAreCompared)
{
    const std::vector<int32_t> a = middleRowsImage(20, 50, 4000, 0);
    std::vector<int32_t> b = noise(1000, 8, 4000, 0);
    repeatAt(b, 49 * 10, 50 * 10, 10, 1);
    std::vector<uint64_t> bits(1000);
    for (size_t i = 0; i < bits.size(); i++)
    {
        const auto ua = static_cast<uint64_t>(a[i]);
        const auto ub = static_cast<uint64_t>(b[i]);
        bits[i] = 0x4000000000000040ULL | ((ub >> 8) << 48) |
                  ((ub & 0xFF) << 40) | ((ua & 0xFF) << 16) | ((ua >> 8) << 8);
    }
    const Bytes input = hostBytes(bits);
    const Files files;
    expectGuess(files, files.convert(input, plain({"-d", "double"})), 10, 100,
                input);
    expectGuess(files, files.run(plain({"-s", "-d", "double"})), 20, 50,
                reversedSamples(input, 8));
}

TEST(Raw2TiffGuess, AHeaderIsSkippedBeforeTheRowsAreCompared)
{
    const Bytes image = samplesOf<uint8_t>(middleRowsImage(20, 50, 200, 0));
    Bytes input(image.size() + 7, 0xEE);
    std::memcpy(input.data() + 7, image.data(), image.size());
    const Files files;
    const ToolResult result = files.convert(input, plain({"-H", "7"}));
    expectGuess(files, result, 20, 50, image);
}

/* 20 x 50 pixels of 3 samples. */
TEST(Raw2TiffGuess, BandSequentialBandsAreGuessed)
{
    Bytes input(3000);
    const std::vector<int32_t> plane[3] = {middleRowsImage(20, 50, 200, 0),
                                           noise(1000, 8, 200, 0),
                                           noise(1000, 9, 200, 0)};
    for (size_t band = 0; band < 3; band++)
    {
        const Bytes bytes = samplesOf<uint8_t>(plane[band]);
        std::memcpy(input.data() + band * 1000, bytes.data(), bytes.size());
    }
    const Files files;
    EXPECT_TRUE(tifftest::ranExactly(
        files.convert(input, plain({"-b", "3", "-i", "band"})), 0, "",
        guessed(20, 50)));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{20, 50, 3}));
}

/* For pixel interleaved input the rows compared are read as though the image
 * had one band: at width w, w bytes from w * ((h - 1) / 2).  In this 20 x 50
 * image of 3 bands the rows 24 and 25 correlate exactly, and so do the bytes
 * 480 to 519 and 520 to 559, which are part of row 8.  The tool picks
 * 40 x 25.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffGuess, PixelInterleavedBandsAreGuessedFromTheWrongBytes)
{
    std::vector<int32_t> values = noise(3000, 11, 200, 0);
    repeatAt(values, 24 * 60, 25 * 60, 60, 1);
    repeatAt(values, 480, 520, 40, 1);
    const Files files;
    EXPECT_TRUE(
        tifftest::ranExactly(files.convert(samplesOf<uint8_t>(values),
                                           plain({"-b", "3", "-p", "rgb"})),
                             0, "", guessed(40, 25)));
    EXPECT_EQ(shape(files.out), (std::vector<uint32_t>{40, 25, 3}));
}

/* Two identical rows are taken at once, but the best correlation is not
 * raised, so a later width with any correlation replaces them.  Here rows 99
 * and 100 of a 5 x 200 image are identical, and the tool picks 8 x 125.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffGuess, IdenticalRowsAreOvertakenByALaterWidth)
{
    std::vector<int32_t> values = middleRowsImage(5, 200, 200, 0);
    repeatAt(values, 99 * 5, 100 * 5, 5, 0);
    const Files files;
    const Bytes input = samplesOf<uint8_t>(values);
    expectGuess(files, files.convert(input, plain()), 8, 125, input);
}

/* In a flat image every width has identical rows, and the last, the widest
 * of less than sqrt(40 x samples) and two rows or more, is taken. */
TEST(Raw2TiffGuess, AFlatImageGetsTheWidestSize)
{
    const struct
    {
        size_t samples;
        uint32_t width;
        uint32_t length;
    } cases[] = {{40, 20, 2}, {41, 1, 41}, {1000, 125, 8}, {800, 160, 5}};
    const Files files;
    for (const auto &c : cases)
    {
        const Bytes input(c.samples, 5);
        expectGuess(files, files.convert(input, plain()), c.width, c.length,
                    input);
    }
}

/* 41 has no divisor to try but 1, whose rows of one sample have no
 * correlation: no size is found.  The message about the bands is wrong.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffGuess, APrimeNumberOfSamplesGivesNoSize)
{
    const Files files;
    EXPECT_TRUE(tifftest::ranExactly(files.convert(counting(41), plain()), 1,
                                     "", nothingGuessed()));
    EXPECT_FALSE(fileExists(files.out));
}

TEST(Raw2TiffGuess, FewerThanFortySamplesAreTooSmall)
{
    const Files files;
    EXPECT_TRUE(
        tifftest::ranExactly(files.convert(Bytes(39, 5), plain()), 1, "",
                             std::string(kBoth) + "Too small image size.\n"));
    EXPECT_FALSE(fileExists(files.out));
}

/* The trailing part of a sample is not counted. */
TEST(Raw2TiffGuess, TheNumberOfSamplesIsRoundedDown)
{
    const Files files;
    const ToolResult result =
        files.convert(Bytes(81, 5), plain({"-d", "short"}));
    EXPECT_TRUE(tifftest::ranExactly(result, 0, "", guessed(20, 2)));
    EXPECT_EQ(rows(files.out), Bytes(80, 5));
}

struct OneCase
{
    const char *name;
    std::vector<std::string> options;
    const char *message;
    std::vector<uint32_t> shape;
};

class Raw2TiffOneDimension : public testing::TestWithParam<OneCase>
{
};

/* One of -w and -l: the other is the samples of the file, after the header,
 * divided by it, and what is left over is not read. */
TEST_P(Raw2TiffOneDimension, TheOtherIsDividedOutOfTheFileSize)
{
    const OneCase &c = GetParam();
    const Files files;
    EXPECT_TRUE(tifftest::ranExactly(
        files.convert(counting(65), plain(c.options)), 0, "", c.message));
    EXPECT_EQ(shape(files.out), c.shape);
}

INSTANTIATE_TEST_SUITE_P(
    Cases, Raw2TiffOneDimension,
    testing::Values(
        OneCase{"Width",
                {"-w", "16"},
                "Image height is not specified.\nHeight is guessed as 4.\n",
                {16, 4, 1}},
        OneCase{"Length",
                {"-l", "5"},
                "Image width is not specified.\nWidth is guessed as 13.\n",
                {13, 5, 1}},
        OneCase{"WidthAndBands",
                {"-w", "4", "-b", "3"},
                "Image height is not specified.\nHeight is guessed as 5.\n",
                {4, 5, 3}},
        OneCase{"LengthAndBands",
                {"-l", "3", "-b", "3"},
                "Image width is not specified.\nWidth is guessed as 7.\n",
                {7, 3, 3}},
        OneCase{"WidthAndShorts",
                {"-w", "4", "-d", "short"},
                "Image height is not specified.\nHeight is guessed as 8.\n",
                {4, 8, 1}},
        OneCase{"WidthAndHeader",
                {"-w", "16", "-H", "2"},
                "Image height is not specified.\nHeight is guessed as 3.\n",
                {16, 3, 1}},
        OneCase{"ZeroLengthIsNotGiven",
                {"-w", "16", "-l", "0"},
                "Image height is not specified.\nHeight is guessed as 4.\n",
                {16, 4, 1}},
        OneCase{"ZeroWidthIsNotGiven",
                {"-w", "0", "-l", "5"},
                "Image width is not specified.\nWidth is guessed as 13.\n",
                {13, 5, 1}}),
    [](const testing::TestParamInfo<OneCase> &info)
    { return info.param.name; });

/* A dimension guessed as 0 is reported as too many bands.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Raw2TiffGuess, AGuessedDimensionOfZeroBlamesTheBands)
{
    const Files files;
    files.write(counting(64));
    const std::vector<std::vector<std::string>> cases = {
        {"-w", "65"}, {"-w", "4294967295"}, {"-H", "64", "-w", "1"}};
    for (const auto &options : cases)
    {
        EXPECT_TRUE(tifftest::ranExactly(
            files.run(options), 1, "",
            "Image height is not specified.\nHeight is guessed as 0.\n"
            "Too large nbands value specified.\n"))
            << options[1];
    }
    for (const char *length : {"65", "4294967295"})
    {
        EXPECT_TRUE(tifftest::ranExactly(
            files.run({"-l", length}), 1, "",
            "Image width is not specified.\nWidth is guessed as 0.\n"
            "Too large nbands value specified.\n"))
            << length;
    }
    EXPECT_FALSE(fileExists(files.out));
}

/* A failed guess leaves an existing output alone. */
TEST(Raw2TiffGuess, AFailedGuessKeepsAnExistingOutput)
{
    const Files files;
    ASSERT_TRUE(tifftest::writeTextFile(files.out, "kept"));
    EXPECT_EQ(files.convert(Bytes(39, 5), plain()).exitCode, 1);
    EXPECT_EQ(readFile(files.out), "kept");
}

} // namespace
