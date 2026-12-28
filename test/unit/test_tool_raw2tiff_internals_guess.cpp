/*
 * In-process tests of tools/raw2tiff/guess.c.  See
 * test_tool_raw2tiff_internals.cpp.
 *
 * The samples are numbers of the host, as the tool reads them.  The rows of
 * the correlation tests are small integers, or multiples of a power of two,
 * for which the sums, the means, the variances and the square root are exact
 * in double and in extended precision; where a row holds the extreme values of
 * a type, the result is compared with a margin.
 */

/* Before any system header: where it selects 64-bit file offsets, the type of
 * the header size which raw2tiff_guessSize() takes depends on it. */
#include "tif_config.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "raw2tiff_inputs.h"
#include "raw2tiff_internals.h"
#include "tool_allocation_refusal.h"
#include "tool_scratch_file.h"

using namespace raw2tiffinternals;

namespace
{

using raw2tifftool::Bytes;
using raw2tifftool::middleRowsImage;
using raw2tifftool::samplesOf;
using toolscratch::Descriptor;
using toolscratch::ScratchFile;

/* -------------------------------------------------------------------- */
/* correlation                                                            */

/* The correlation of the rows @p x and @p y of samples of type T, read as
 * @p dtype. */
template <typename T>
double correlationOf(TIFFDataType dtype, std::vector<T> x, std::vector<T> y)
{
    return raw2tiff_correlation(x.data(), y.data(),
                                static_cast<uint32_t>(x.size()), dtype);
}

/* Rows of samples of type T whose means are whole numbers. */
template <typename T> void checkExactRows(TIFFDataType dtype, double scale)
{
    const auto row = [scale](int a, int b, int c, int d)
    {
        return std::vector<T>{
            static_cast<T>(a * scale), static_cast<T>(b * scale),
            static_cast<T>(c * scale), static_cast<T>(d * scale)};
    };
    SCOPED_TRACE(static_cast<int>(dtype));
    const std::vector<T> x = row(1, 3, 5, 7);
    EXPECT_EQ(correlationOf(dtype, x, x), 1.0);
    EXPECT_EQ(correlationOf(dtype, x, row(3, 7, 11, 15)), 1.0);
    EXPECT_EQ(correlationOf(dtype, x, row(7, 5, 3, 1)), -1.0);
    EXPECT_EQ(correlationOf(dtype, row(1, 3, 1, 3), row(1, 1, 3, 3)), 0.0);
    /* a constant row has no correlation */
    EXPECT_EQ(correlationOf(dtype, x, row(5, 5, 5, 5)), 0.0);
    EXPECT_EQ(correlationOf(dtype, row(5, 5, 5, 5), x), 0.0);
    EXPECT_EQ(correlationOf(dtype, row(5, 5, 5, 5), row(5, 5, 5, 5)), 0.0);
}

using Raw2TiffInternalsCorrelation = Raw2tiffState;

TEST_F(Raw2TiffInternalsCorrelation, ExactRowsOfEveryType)
{
    checkExactRows<uint8_t>(TIFF_BYTE, 1);
    checkExactRows<int8_t>(TIFF_SBYTE, 1);
    checkExactRows<uint16_t>(TIFF_SHORT, 256);
    checkExactRows<int16_t>(TIFF_SSHORT, 256);
    checkExactRows<uint32_t>(TIFF_LONG, 65536);
    checkExactRows<int32_t>(TIFF_SLONG, 65536);
    checkExactRows<float>(TIFF_FLOAT, 0.5);
    checkExactRows<double>(TIFF_DOUBLE, 0.25);
}

/* The largest value of an unsigned type is above 0, and -1 of a signed type is
 * below it. */
TEST_F(Raw2TiffInternalsCorrelation, SignOfEachIntegerType)
{
    EXPECT_NEAR(correlationOf<uint8_t>(TIFF_BYTE, {0, 255}, {1, 2}), 1.0, 1e-9);
    EXPECT_NEAR(correlationOf<int8_t>(TIFF_SBYTE, {-1, 0}, {1, 2}), 1.0, 1e-9);
    EXPECT_NEAR(correlationOf<uint16_t>(TIFF_SHORT, {0, 65535}, {1, 2}), 1.0,
                1e-9);
    EXPECT_NEAR(correlationOf<int16_t>(TIFF_SSHORT, {-1, 0}, {1, 2}), 1.0,
                1e-9);
    EXPECT_NEAR(correlationOf<uint32_t>(TIFF_LONG, {0, 0xFFFFFFFFU}, {1, 2}),
                1.0, 1e-9);
    EXPECT_NEAR(correlationOf<int32_t>(TIFF_SLONG, {-1, 0}, {1, 2}), 1.0, 1e-9);
}

/* The other types are read one byte for each sample counted. */
TEST_F(Raw2TiffInternalsCorrelation, OtherTypesAreReadAsBytes)
{
    for (const TIFFDataType dtype :
         {TIFF_NOTYPE, TIFF_ASCII, TIFF_RATIONAL, TIFF_UNDEFINED,
          TIFF_SRATIONAL, TIFF_IFD, TIFF_LONG8, TIFF_SLONG8, TIFF_IFD8})
    {
        SCOPED_TRACE(static_cast<int>(dtype));
        EXPECT_EQ(correlationOf<uint8_t>(dtype, {1, 3, 5, 7}, {7, 5, 3, 1}),
                  -1.0);
        EXPECT_NEAR(correlationOf<uint8_t>(dtype, {0, 255}, {1, 2}), 1.0, 1e-9);
    }
}

TEST_F(Raw2TiffInternalsCorrelation, ARowOfOneSampleIsConstant)
{
    EXPECT_EQ(correlationOf<uint8_t>(TIFF_BYTE, {3}, {200}), 0.0);
}

/* -------------------------------------------------------------------- */
/* guessSize                                                              */

/* What a call returned, set and wrote to standard error. */
struct Guess
{
    int status;
    uint32_t width;
    uint32_t length;
    std::string errors;
};

/* What to call it with; a width or length of 0 is not given. */
struct Request
{
    uint32_t width = 0;
    uint32_t length = 0;
    TIFFDataType dtype = TIFF_BYTE;
    _TIFF_off_t header = 0;
    uint32_t bands = 1;
    int swab = 0;
};

Guess guessOn(int fd, const Request &request)
{
    Guess guess{0, request.width, request.length, ""};
    ::testing::internal::CaptureStderr();
    guess.status =
        raw2tiff_guessSize(fd, request.dtype, request.header, request.bands,
                           request.swab, &guess.width, &guess.length);
    guess.errors = ::testing::internal::GetCapturedStderr();
    return guess;
}

class Raw2TiffInternalsGuess : public Raw2tiffState
{
  protected:
    /* The call on a file which holds @p bytes, opened as the tool opens it. */
    Guess guess(const Bytes &bytes, const Request &request = {})
    {
        EXPECT_TRUE(file_.write(std::string(bytes.begin(), bytes.end())));
        const Descriptor in(file_.path());
        EXPECT_GE(in.get(), 0);
        return guessOn(in.get(), request);
    }

    ScratchFile file_{"tool_raw2tiff_internals_"};
};

void expectGuess(const Guess &guess, int status, uint32_t width,
                 uint32_t length, const std::string &errors)
{
    EXPECT_EQ(guess.status, status);
    EXPECT_EQ(guess.width, width);
    EXPECT_EQ(guess.length, length);
    EXPECT_EQ(guess.errors, errors);
}

constexpr const char *kBothMissing =
    "Image width and height are not specified.\n";

std::string guessed(uint32_t width, uint32_t length)
{
    return std::string(kBothMissing) + "Width is guessed as " +
           std::to_string(width) + ", height is guessed as " +
           std::to_string(length) + ".\n";
}

TEST_F(Raw2TiffInternalsGuess, ADimensionWhichIsNotGivenIsDivided)
{
    Request request;
    request.width = 13;
    expectGuess(guess(Bytes(70), request), 1, 13, 5,
                "Image height is not specified.\nHeight is guessed as 5.\n");
    request.width = 0;
    request.length = 5;
    expectGuess(guess(Bytes(70), request), 1, 14, 5,
                "Image width is not specified.\nWidth is guessed as 14.\n");
}

/* The header, the bands and the size of a sample are taken off first.  With
 * any one of the three left in, the length would be 7, 18 or 12. */
TEST_F(Raw2TiffInternalsGuess, HeaderBandsAndDepthAreTakenOff)
{
    Request request;
    request.header = 16;
    request.bands = 3;
    request.dtype = TIFF_SHORT;
    request.width = 2;
    /* 88 - 16 = 72 bytes, 12 samples of each band: 6 rows of 2 */
    expectGuess(guess(Bytes(88), request), 1, 2, 6,
                "Image height is not specified.\nHeight is guessed as 6.\n");
}

TEST_F(Raw2TiffInternalsGuess, BothDimensionsGivenAreChecked)
{
    Request request;
    request.width = 4;
    request.length = 3;
    request.header = 2;
    expectGuess(guess(Bytes(14), request), 1, 4, 3, "");
    expectGuess(guess(Bytes(13), request), -1, 4, 3, "Input file too small.\n");
}

/* A size which overflows 64 bits is taken for a file which is too small. */
TEST_F(Raw2TiffInternalsGuess, ASizeWhichOverflowsIsRefused)
{
    Request request;
    request.width = 0xFFFFFFFFU;
    request.length = 0xFFFFFFFFU;
    request.bands = 4;
    /* without the bands the product would not overflow */
    expectGuess(guess(Bytes(16), request), -1, 0xFFFFFFFFU, 0xFFFFFFFFU,
                "input image size: Integer overflow in input image size.\n"
                "Input file too small.\n");
}

TEST_F(Raw2TiffInternalsGuess, AHeaderPastTheEndIsRefused)
{
    Request request;
    request.header = 11;
    expectGuess(guess(Bytes(10), request), -1, 0, 0,
                "Too large header size specified.\n");
    /* a header of the whole file leaves no sample */
    request.header = 10;
    expectGuess(guess(Bytes(10), request), -1, 0, 0,
                std::string(kBothMissing) + "Too small image size.\n");
}

/* main() sets no type without a size.  19 is the value of no type, within the
 * range of the enumeration. */
TEST_F(Raw2TiffInternalsGuess, ATypeWithoutASizeIsRefused)
{
    Request request;
    request.dtype = static_cast<TIFFDataType>(19);
    expectGuess(guess(Bytes(10), request), -1, 0, 0,
                "Invalid sample data type.\n");
}

/* Rows 24 and 25 of a 20 x 50 image are alike but for a constant; no other
 * width tried has two rows which correlate as well (the next is 0.50).  A
 * header of 30 bytes, one and a half rows, changes the answer if it is not
 * both skipped and taken off the size. */
TEST_F(Raw2TiffInternalsGuess, TheWidthWhoseMiddleRowsCorrelate)
{
    const Bytes image = samplesOf<uint8_t>(middleRowsImage(20, 50, 200, 10));
    expectGuess(guess(image), 1, 20, 50, guessed(20, 50));

    const Bytes header =
        samplesOf<uint8_t>(raw2tifftool::noise(30, 3, 200, 10));
    Bytes headed(header.size() + image.size());
    std::memcpy(headed.data(), header.data(), header.size());
    std::memcpy(headed.data() + header.size(), image.data(), image.size());
    Request request;
    request.header = 30;
    expectGuess(guess(headed, request), 1, 20, 50, guessed(20, 50));
}

/* The same input gives a different size with swab: read as it is it holds a
 * 10 x 100 image, and with the bytes of each double reversed a 20 x 50 one.
 * The winning width correlates to 1 within 1e-9, and the best other one to 0.4
 * without swab and 0.77 with it (see twoByteOrderDoubles()). */
TEST_F(Raw2TiffInternalsGuess, SwabDecidesWhichBytesAreCompared)
{
    const Bytes input = raw2tifftool::twoByteOrderDoubles();
    Request request;
    request.dtype = TIFF_DOUBLE;
    expectGuess(guess(input, request), 1, 10, 100, guessed(10, 100));
    request.swab = 1;
    expectGuess(guess(input, request), 1, 20, 50, guessed(20, 50));
}

/* Two equal rows are taken at once, but a later width with equal rows
 * replaces them.
 *
 * See issue #1315. */
TEST_F(Raw2TiffInternalsGuess, AFlatImageTakesTheLastWidthTried)
{
    /* the divisors of 640 from 4 to below 160 end with 128 */
    expectGuess(guess(Bytes(640, 7)), 1, 128, 5, guessed(128, 5));
}

/* A prime number of samples has no width but 1, whose rows of one sample do
 * not correlate, and the guess of 0 by 0 is a success.
 *
 * See issue #1315. */
TEST_F(Raw2TiffInternalsGuess, ASizeWhichDoesNotFactorGivesNoSize)
{
    expectGuess(guess(raw2tifftool::counting(67)), 1, 0, 0, guessed(0, 0));
}

TEST_F(Raw2TiffInternalsGuess, TooFewSamplesToGuessFrom)
{
    expectGuess(guess(Bytes(39)), -1, 0, 0,
                std::string(kBothMissing) + "Too small image size.\n");
}

#ifndef _WIN32

/* These tests are not built on Windows.  The CRT documents that its invalid
 * parameter handler runs for a _read() of a file which is not open for
 * reading, and for a descriptor which is not open; in a Debug build that can
 * end the whole test program. */

/* The message of a failure which each of the widths tried for 640 bytes
 * reports: 4, 5, 8, 10, 16, 20, 32, 40, 64, 80 and 128. */
std::string forEachWidthOf640(const std::string &message)
{
    std::string errors = kBothMissing;
    for (int i = 0; i < 11; i++)
    {
        errors += message;
    }
    return errors;
}

/* A descriptor which is not open for reading. */
TEST_F(Raw2TiffInternalsGuess, AReadErrorIsReported)
{
    ASSERT_TRUE(file_.write(std::string(640, '\7')));
    const Descriptor in(file_.path(), O_WRONLY);
    ASSERT_GE(in.get(), 0);
    expectGuess(guessOn(in.get(), {}), -1, 0, 0,
                forEachWidthOf640("read error.\n"));
}

/* The size of a descriptor which is not open cannot be had. */
TEST_F(Raw2TiffInternalsGuess, AFileWhoseSizeCannotBeHadIsReported)
{
    expectGuess(guessOn(-1, {}), -1, 0, 0, "Failed to obtain file size.\n");
}

/* A pipe cannot seek, and each width which divides its size says so.  Where
 * fstat() does not give the number of bytes in a pipe as its size, there is
 * nothing to guess from. */
TEST_F(Raw2TiffInternalsGuess, ASeekErrorIsReported)
{
    int ends[2] = {-1, -1};
    ASSERT_EQ(pipe(ends), 0);
    const std::string bytes(640, '\7');
    ASSERT_EQ(write(ends[1], bytes.data(), bytes.size()),
              static_cast<ssize_t>(bytes.size()));
    struct stat status = {};
    ASSERT_EQ(fstat(ends[0], &status), 0);
    const bool sized = status.st_size == static_cast<off_t>(bytes.size());
    Guess result{0, 0, 0, ""};
    if (sized)
    {
        result = guessOn(ends[0], {});
    }
    EXPECT_EQ(close(ends[0]), 0);
    EXPECT_EQ(close(ends[1]), 0);
    if (!sized)
    {
        GTEST_SKIP() << "the size of a pipe is not known here";
    }
    expectGuess(result, -1, 0, 0, forEachWidthOf640("seek error.\n"));
}

#endif

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* Each of the two row buffers of the first width tried, of 4 bytes. */
TEST_F(Raw2TiffInternalsGuess, ARefusedRowBufferIsReported)
{
    const Bytes image(640, 7);
    const int requests = toolalloc::requestsIn(4, [&] { (void)guess(image); });
    SKIP_UNLESS_REFUSABLE(requests, 2);
    for (const int which : {1, 2})
    {
        SCOPED_TRACE(which);
        toolalloc::refuse(4, which);
        const Guess result = guess(image);
        toolalloc::allowAll();
        expectGuess(result, -1, 0, 0,
                    std::string(kBothMissing) +
                        "No space for scanline buffers.\n");
    }
}

#endif

} // namespace
