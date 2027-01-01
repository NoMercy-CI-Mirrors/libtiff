/*
 * In-process tests of tools/tiffcrop/rotate.c: tiffcrop_rotateImage(), which
 * reverses or turns the rows through the routine for the depth, and
 * tiffcrop_correct_orientation().  See tiffcrop_internals.h.
 */

#include "tiffcrop_internals.h"

#include <cstring>

using namespace tiffcropinternals;

namespace
{

/* A buffer from _TIFFmalloc(), which the tool frees and replaces. */
class Buffer
{
  public:
    explicit Buffer(const Bytes &data)
        : data_(static_cast<unsigned char *>(_TIFFmalloc(
              static_cast<tmsize_t>(data.size()) + NUM_BUFF_OVERSIZE_BYTES)))
    {
        if (data_ != nullptr)
        {
            std::memset(data_, 0, data.size() + kSpare);
            std::copy(data.begin(), data.end(), data_);
        }
    }
    ~Buffer() { _TIFFfree(data_); }
    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;

    unsigned char **pointer() { return &data_; }
    unsigned char *get() const { return data_; }

    /* The first @p count bytes. */
    Bytes bytes(size_t count) const { return Bytes(data_, data_ + count); }

  private:
    unsigned char *data_;
};

image_data describe(const Raster &image)
{
    image_data data = {};
    data.width = image.width;
    data.length = image.length;
    data.spp = image.samples;
    data.bps = image.bits;
    data.xres = 100.0F;
    data.yres = 50.0F;
    data.orientation = ORIENTATION_TOPLEFT;
    return data;
}

class TiffcropRotate : public TiffcropState,
                       public ::testing::WithParamInterface<Depth>
{
};

TEST_P(TiffcropRotate, TurnsAnImageClockwise)
{
    const Depth depth = GetParam();
    /* Rows which end within a byte where the depth allows.  At 3 and 7 bits
     * the rows written, turned or not, need no more than one byte at the end
     * from the routine for 2 bytes. */
    const uint32_t width = depth.bits == 3 ? 13 : depth.bits == 7 ? 9 : 11;
    const uint32_t length = depth.bits == 7 ? 8 : 5;
    const Raster image = pattern(width, length, depth.spp, depth.bits);
    for (const uint16_t degrees : {uint16_t{90}, uint16_t{180}, uint16_t{270}})
    {
        const Raster turned = toolsamples::rotate(image, degrees);
        const Bytes expected = packed(turned);
        Buffer buffer(packedWithPadding(image));
        ASSERT_NE(buffer.get(), nullptr);
        image_data data = describe(image);
        uint32_t turnedWidth = width;
        uint32_t turnedLength = length;
        size_t size = 0;
        ASSERT_EQ(tiffcrop_rotateImage(degrees, &data, &turnedWidth,
                                       &turnedLength, buffer.pointer(), &size,
                                       TRUE),
                  0);
        EXPECT_EQ(turnedWidth, turned.width) << degrees;
        EXPECT_EQ(turnedLength, turned.length) << degrees;
        EXPECT_EQ(data.width, turned.width) << degrees;
        EXPECT_EQ(data.length, turned.length) << degrees;
        EXPECT_EQ(data.xres, degrees == 180 ? 100.0F : 50.0F) << degrees;
        EXPECT_EQ(data.yres, degrees == 180 ? 50.0F : 100.0F) << degrees;
        /* The rows may be followed by a byte each. */
        ASSERT_GE(size, expected.size()) << degrees;
        EXPECT_EQ(buffer.bytes(expected.size()), expected) << degrees;
    }
    EXPECT_EQ(errorCount(), 0U);
}

INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropRotate,
    ::testing::Values(
        /* The routine for 1 byte. */
        Depth{1, 1}, Depth{1, 8},
        /* The routine for 2 bytes. */
        Depth{2, 3}, Depth{3, 1}, Depth{4, 1}, Depth{7, 1},
        /* The routine for 3 bytes. */
        Depth{2, 5}, Depth{9, 1}, Depth{12, 1}, Depth{15, 1},
        /* The routine for 4 bytes. */
        Depth{12, 3}, Depth{17, 1}, Depth{23, 3}, Depth{31, 1},
        /* Whole bytes. */
        Depth{8, 1}, Depth{8, 3}, Depth{16, 1}, Depth{24, 3}, Depth{32, 2}),
    depthName);

using TiffcropRotateImage = TiffcropState;

/* The size of the new buffer is that of the rows of the turned or of the
 * unturned image, whichever is larger in bytes, with one byte more to a
 * row. */
TEST_F(TiffcropRotateImage, ReportsTheSizeOfTheNewBuffer)
{
    const struct
    {
        uint32_t width;
        uint32_t length;
        uint16_t bits;
        size_t size;
    } cases[] = {
        {3, 2, 8, 8},  /* rows of 3 and 2 bytes, 6 either way: 2 rows of 4 */
        {5, 1, 8, 6},  /* 5 either way: 1 row of 6 */
        {5, 3, 1, 10}, /* 5 turned rows of 1 byte, more than 3: 5 of 2 */
    };
    for (const auto &one : cases)
    {
        const Raster image = pattern(one.width, one.length, 1, one.bits);
        Buffer buffer(packed(image));
        image_data data = describe(image);
        uint32_t width = one.width;
        uint32_t length = one.length;
        size_t size = 0;
        ASSERT_EQ(tiffcrop_rotateImage(90, &data, &width, &length,
                                       buffer.pointer(), &size, TRUE),
                  0);
        EXPECT_EQ(size, one.size) << one.width << 'x' << one.length;
    }
}

/* A region which is turned leaves the description of the image alone. */
TEST_F(TiffcropRotateImage, CanLeaveTheImageDescription)
{
    const Raster image = pattern(3, 2, 1, 8);
    for (const uint16_t degrees : {uint16_t{90}, uint16_t{270}})
    {
        Buffer buffer(packed(image));
        image_data data = describe(image);
        uint32_t width = 3;
        uint32_t length = 2;
        ASSERT_EQ(tiffcrop_rotateImage(degrees, &data, &width, &length,
                                       buffer.pointer(), nullptr, FALSE),
                  0);
        EXPECT_EQ(width, 2U);
        EXPECT_EQ(length, 3U);
        EXPECT_EQ(data.width, 3U);
        EXPECT_EQ(data.length, 2U);
        EXPECT_EQ(data.xres, 100.0F);
        EXPECT_EQ(data.yres, 50.0F);
        EXPECT_EQ(buffer.bytes(6), packed(toolsamples::rotate(image, degrees)));
    }
}

/* A turn by nothing or a whole turn, and an angle which is refused, leave the
 * buffer and the dimensions. */
TEST_F(TiffcropRotateImage, LeavesTheImageForOtherAngles)
{
    const Raster image = pattern(3, 2, 1, 8);
    Buffer buffer(packed(image));
    unsigned char *const before = buffer.get();
    image_data data = describe(image);
    uint32_t width = 3;
    uint32_t length = 2;
    for (const uint16_t degrees : {uint16_t{0}, uint16_t{360}})
    {
        EXPECT_EQ(tiffcrop_rotateImage(degrees, &data, &width, &length,
                                       buffer.pointer(), nullptr, TRUE),
                  0);
    }
    EXPECT_EQ(errorCount(), 0U);
    EXPECT_EQ(tiffcrop_rotateImage(45, &data, &width, &length, buffer.pointer(),
                                   nullptr, TRUE),
              -1);
    EXPECT_TRUE(reported("rotateImage", "Invalid rotation angle 45"));
    EXPECT_EQ(buffer.get(), before);
    EXPECT_EQ(width, 3U);
    EXPECT_EQ(length, 2U);
    EXPECT_EQ(buffer.bytes(6), packed(image));
}

TEST_F(TiffcropRotateImage, RefusesWhatItCannotTurn)
{
    const Raster image = pattern(3, 2, 1, 8);
    Buffer buffer(packed(image));
    unsigned char *const before = buffer.get();
    image_data data = describe(image);
    const auto turn = [&](uint16_t degrees, uint32_t width, uint32_t length)
    {
        tifftest::GlobalDiagnostics::errors().clear();
        return tiffcrop_rotateImage(degrees, &data, &width, &length,
                                    buffer.pointer(), nullptr, TRUE);
    };

    EXPECT_EQ(turn(90, 0, 2), -1);
    EXPECT_TRUE(reported("rotateImage",
                         "Integer overflow detected while calculating row "
                         "size"));

    tiffcrop_maxMalloc = 1;
    const tifftest::Output output =
        tifftest::capture([&] { EXPECT_EQ(turn(90, 3, 2), -1); });
    EXPECT_TRUE(reported("rotateImage",
                         "Unable to allocate rotation buffer of 11 "
                         "bytes"));
    EXPECT_NE(output.err.find("is forbidden"), std::string::npos) << output.err;
    tiffcrop_maxMalloc = 0;

    /* A sample of 41 bits takes 6 bytes, which no routine reads. */
    data.bps = 41;
    for (const uint16_t degrees : {uint16_t{90}, uint16_t{180}, uint16_t{270}})
    {
        EXPECT_EQ(turn(degrees, 3, 2), -1) << degrees;
        EXPECT_TRUE(reported("rotateImage", "Unsupported bit depth 41"))
            << degrees;
    }
    EXPECT_EQ(buffer.get(), before);
}

/*
 * tiffcrop_correct_orientation() mirrors first and then turns, as the bits of
 * the adjustments say.
 */
struct Orientation
{
    const char *name;
    uint16_t adjustments;
    bool horizontal;
    bool vertical;
    int degrees;
};

void PrintTo(const Orientation &orientation, std::ostream *out)
{
    *out << orientation.name;
}

class TiffcropCorrect : public TiffcropState,
                        public ::testing::WithParamInterface<Orientation>
{
};

TEST_P(TiffcropCorrect, TurnsTheImageUpright)
{
    const Orientation orientation = GetParam();
    const Raster image = pattern(5, 3, 3, 8);
    Raster expected = image;
    if (orientation.horizontal)
    {
        expected = toolsamples::mirrorHorizontally(expected);
    }
    if (orientation.vertical)
    {
        expected = toolsamples::mirrorVertically(expected);
    }
    if (orientation.degrees != 0)
    {
        expected = toolsamples::rotate(expected, orientation.degrees);
    }
    Buffer buffer(packed(image));
    image_data data = describe(image);
    data.adjustments = orientation.adjustments;
    data.orientation = ORIENTATION_BOTLEFT;
    ASSERT_EQ(tiffcrop_correct_orientation(&data, buffer.pointer()), 0);
    EXPECT_EQ(buffer.bytes(45), packed(expected));
    EXPECT_EQ(data.width, expected.width);
    EXPECT_EQ(data.length, expected.length);
    /* Only a turned image is said to be upright: a mirrored one keeps its
     * Orientation.
     * See issue #1324. */
    EXPECT_EQ(data.orientation, orientation.degrees != 0 ? ORIENTATION_TOPLEFT
                                                         : ORIENTATION_BOTLEFT);
    EXPECT_EQ(errorCount(), 0U);
}

INSTANTIATE_TEST_SUITE_P(
    Adjustments, TiffcropCorrect,
    ::testing::Values(Orientation{"Nothing", 0, false, false, 0},
                      Orientation{"Horizontal", MIRROR_HORIZ, true, false, 0},
                      Orientation{"Vertical", MIRROR_VERT, false, true, 0},
                      Orientation{"Both", MIRROR_BOTH, true, true, 0},
                      Orientation{"Quarter", ROTATECW_90, false, false, 90},
                      Orientation{"Half", ROTATECW_180, false, false, 180},
                      Orientation{"ThreeQuarters", ROTATECW_270, false, false,
                                  270},
                      Orientation{"HorizontalAndQuarter",
                                  MIRROR_HORIZ | ROTATECW_90, true, false, 90},
                      Orientation{"VerticalAndQuarter",
                                  MIRROR_VERT | ROTATECW_90, false, true, 90}),
    [](const ::testing::TestParamInfo<Orientation> &info)
    { return std::string(info.param.name); });

using TiffcropCorrectRefused = TiffcropState;

TEST_F(TiffcropCorrectRefused, MissingBuffersAndUnsupportedDepths)
{
    const Raster image = pattern(3, 2, 1, 8);
    Buffer buffer(packed(image));
    image_data data = describe(image);
    unsigned char *none = nullptr;
    EXPECT_EQ(tiffcrop_correct_orientation(nullptr, buffer.pointer()), -1);
    EXPECT_EQ(tiffcrop_correct_orientation(&data, &none), -1);
    /* As the tool writes it.
     * See issue #1324. */
    EXPECT_TRUE(
        reported("correct_orientatin", "Invalid image or buffer pointer"));

    data.bps = 41;
    data.adjustments = MIRROR_HORIZ;
    EXPECT_EQ(tiffcrop_correct_orientation(&data, buffer.pointer()), -1);
    EXPECT_TRUE(reported("correct_orientation", "Unable to mirror image"));
    data.adjustments = ROTATECW_90;
    EXPECT_EQ(tiffcrop_correct_orientation(&data, buffer.pointer()), -1);
    EXPECT_TRUE(reported("correct_orientation", "Unable to rotate image"));
}

/* A turn of 90 degrees of an image one sample of 7 bits wide: the row written
 * for the column ends with more than 8 bits at hand, and the last byte is
 * left.  Five rows are 35 bits.
 * See issue #1324. */
TEST_F(TiffcropRotateImage, LosesTheLastByteOfARowOfSevenBits)
{
    Raster image = toolsamples::blank(1, 5, 1, 7);
    image.values = {127, 1, 2, 3, 127};
    const Bytes whole = packed(toolsamples::rotate(image, 90));
    ASSERT_EQ(whole.size(), 5U);
    Buffer buffer(packed(image));
    image_data data = describe(image);
    uint32_t width = 1;
    uint32_t length = 5;
    ASSERT_EQ(tiffcrop_rotateImage(90, &data, &width, &length, buffer.pointer(),
                                   nullptr, TRUE),
              0);
    EXPECT_EQ(buffer.bytes(5),
              (Bytes{whole[0], whole[1], whole[2], whole[3], 0}));
    EXPECT_NE(whole[4], 0);
}

/* A column of 64 samples of 33 bits, of which only the first holds 1.  The
 * routine for 4 bytes loses it, so the turned row is zero; it shifts by less
 * than 64 bits, which a sanitizer does not report.
 * See issue #1324. */
TEST_F(TiffcropRotateImage, ThirtyThreeBitsLoseASample)
{
    Bytes column(64 * 5);
    column[4] = 0x80;
    Buffer buffer(column);
    image_data data = {};
    data.width = 1;
    data.length = 64;
    data.spp = 1;
    data.bps = 33;
    uint32_t width = 1;
    uint32_t length = 64;
    ASSERT_EQ(tiffcrop_rotateImage(90, &data, &width, &length, buffer.pointer(),
                                   nullptr, TRUE),
              0);
    /* Turned by 90 degrees, the last bit of the row would be 1. */
    EXPECT_EQ(buffer.bytes(264), Bytes(264));
    EXPECT_EQ(errorCount(), 0U);
}

/* A column of 64 samples of 34 bits, which the routine for 4 bytes shifts by
 * 64 bits and more.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropRotateImage, DISABLED_ThirtyFourBits)
{
    /* One column, the first sample holding 1.  Turned by 90 degrees the
     * first sample is the last of the row. */
    Bytes column(64 * 5);
    column[4] = 0x40;
    Bytes expected(272);
    expected[271] = 0x01;
    Buffer buffer(column);
    image_data data = {};
    data.width = 1;
    data.length = 64;
    data.spp = 1;
    data.bps = 34;
    uint32_t width = 1;
    uint32_t length = 64;
    ASSERT_EQ(tiffcrop_rotateImage(90, &data, &width, &length, buffer.pointer(),
                                   nullptr, TRUE),
              0);
    EXPECT_EQ(buffer.bytes(272), expected);
}

} // namespace
