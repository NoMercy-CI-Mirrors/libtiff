// Unit tests for the internal helpers of tif_getimage.c, linked from the
// tiff_unit archive.

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>

#include "tiff_test_support.h"
#include "tiffio.h"
#include "tiffiop.h"

namespace
{

using tifftest::ErrorCapture;
using tifftest::MemoryTiff;

using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

/* A read handle on a 1x1 image, for diagnostics. */
TiffPtr openHandle(MemoryTiff &mt, ErrorCapture &cap)
{
    {
        TiffPtr w(mt.open("w"), &TIFFClose);
        EXPECT_NE(w, nullptr);
        if (w == nullptr)
        {
            return TiffPtr(nullptr, &TIFFClose);
        }
        EXPECT_EQ(TIFFSetField(w.get(), TIFFTAG_IMAGEWIDTH, 1u), 1);
        EXPECT_EQ(TIFFSetField(w.get(), TIFFTAG_IMAGELENGTH, 1u), 1);
        EXPECT_EQ(TIFFSetField(w.get(), TIFFTAG_BITSPERSAMPLE, 8), 1);
        uint8_t pixel = 0;
        EXPECT_EQ(TIFFWriteEncodedStrip(w.get(), 0, &pixel, 1), 1);
    }
    return TiffPtr(mt.open("r", cap.options()), &TIFFClose);
}

/*
 * _TIFFAddRGBATileSkew() adds the columns a clipped tile skips to the raster
 * skew. The sum used to be computed in int at the right edge, and overflowed
 * for a raster INT_MAX + 16 pixels wide (#953).  A raster that wide cannot be
 * allocated for a black-box test of TIFFRGBAImageGet(), so the checked sum
 * is tested here.
 */
TEST(GetImageAddRGBATileSkew, SumsThatFitAreReturned)
{
    MemoryTiff mt;
    ErrorCapture cap;
    TiffPtr tif = openHandle(mt, cap);
    ASSERT_NE(tif, nullptr);
    const struct
    {
        int32_t toskew;
        int32_t fromskew;
        int32_t sum;
    } cases[] = {
        {100, 6, 106},
        {-5, 3, -2},
        {INT32_MAX - 6, 6, INT32_MAX},
        {INT32_MIN, 0, INT32_MIN},
        {INT32_MIN + 6, -6, INT32_MIN},
    };
    for (const auto &c : cases)
    {
        int32_t result = 0;
        EXPECT_EQ(_TIFFAddRGBATileSkew(tif.get(), "test", "Invalid skew",
                                       c.toskew, c.fromskew, &result),
                  1)
            << c.toskew << " + " << c.fromskew;
        EXPECT_EQ(result, c.sum) << c.toskew << " + " << c.fromskew;
    }
    EXPECT_TRUE(cap.errors().empty()) << ::testing::PrintToString(cap.errors());
}

TEST(GetImageAddRGBATileSkew, SumsBeyondInt32AreRefused)
{
    MemoryTiff mt;
    ErrorCapture cap;
    TiffPtr tif = openHandle(mt, cap);
    ASSERT_NE(tif, nullptr);

    /* The right edge of #953: a skew of INT_MAX and six columns skipped. */
    int32_t result = 7;
    EXPECT_EQ(_TIFFAddRGBATileSkew(tif.get(), "test", "Invalid right-edge skew",
                                   INT32_MAX, 6, &result),
              0);
    EXPECT_EQ(result, 7);
    EXPECT_TRUE(cap.errorsContain("Invalid right-edge skew 2147483653"))
        << ::testing::PrintToString(cap.errors());

    EXPECT_EQ(_TIFFAddRGBATileSkew(tif.get(), "test", "Invalid skew", INT32_MIN,
                                   -1, &result),
              0);
    EXPECT_EQ(result, 7);
    EXPECT_TRUE(cap.errorsContain("Invalid skew -2147483649"))
        << ::testing::PrintToString(cap.errors());
    EXPECT_EQ(cap.errors().size(), 2u)
        << ::testing::PrintToString(cap.errors());
}

} // namespace
