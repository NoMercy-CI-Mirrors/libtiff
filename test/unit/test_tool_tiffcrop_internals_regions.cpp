/*
 * In-process tests of tools/tiffcrop/regions.c: the guards of
 * tiffcrop_extractImageSection() against offsets of more than 32 bits, the
 * buffers of tiffcrop_createImageSection(), tiffcrop_processCropSelections()
 * and tiffcrop_createCroppedImage() and their failures, and the refusals which
 * the command line cannot reach, since getCropOffsets() has refused or never
 * makes the settings.
 *
 * The overflow guards are reached with a description of an image which is far
 * larger than the buffers: each is met before anything is read or written.
 */

#include "tiffcrop_internals.h"

#include <cstring>

#include "tool_allocation_refusal.h"

using namespace tiffcropinternals;

namespace
{

/* A buffer of the tool, freed with the object unless it is given away. */
struct Buffer
{
    Buffer() = default;
    explicit Buffer(const Bytes &bytes)
        : data(static_cast<unsigned char *>(
              _TIFFmalloc(static_cast<tmsize_t>(bytes.size()))))
    {
        if (data != nullptr)
        {
            std::memcpy(data, bytes.data(), bytes.size());
        }
    }
    ~Buffer() { _TIFFfree(data); }
    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;

    Bytes first(size_t count) const { return Bytes(data, data + count); }

    unsigned char *data = nullptr;
};

/* ------------------------- extractImageSection ------------------------ */

using TiffcropSection = TiffcropState;

/* The columns x1 to x2 and the rows y1 to y2 of @p image, from a buffer which
 * is not read. */
int extractFrom(struct image_data image, uint32_t x1, uint32_t x2, uint32_t y1,
                uint32_t y2)
{
    struct pageseg section = {};
    section.x1 = x1;
    section.x2 = x2;
    section.y1 = y1;
    section.y2 = y2;
    unsigned char source[8] = {};
    unsigned char target[8] = {};
    tiffcrop_check_buffsize = sizeof(source);
    return tiffcrop_extractImageSection(&image, &section, source, target);
}

/* Offsets of 2^32 bytes and more, which the module cannot hold, in images of
 * whole bytes and of 12 bits. */
TEST_F(TiffcropSection, OffsetsOfMoreThan32BitsAreRefused)
{
    const struct
    {
        const char *what;
        uint32_t width;
        uint16_t spp, bps;
        uint32_t x1, x2, row;
        const char *text;
    } cases[] = {
        {"a row of 2^34 bytes", 1U << 31, 8, 8, 0, 0, 0,
         "Integer overflow computing image row size"},
        {"a section of 2^32 bits", 1U << 26, 1, 64, 0, (1U << 26) - 1, 0,
         "Integer overflow computing section size"},
        {"a column past the image", 4, 8, 16, UINT32_MAX - 3, UINT32_MAX - 2, 0,
         "Integer overflow computing section column offset"},
        /* Rows of 2^31 bytes: row 2 starts at 2^32. */
        {"a row offset", 1U << 28, 1, 64, 0, 0, 2,
         "Integer overflow computing row offset"},
        /* Row 1 starts at 2^31 and column 2^28 at 2^31 in it. */
        {"a source offset", 1U << 28, 1, 64, 1U << 28, 1U << 28, 1,
         "Integer overflow computing source offset"},
        /* Rows of 1610612736 bytes. */
        {"a row offset of 12 bits", 1U << 30, 1, 12, 0, 0, 3,
         "Integer overflow computing row offset"},
        {"a source offset of 12 bits", 1U << 30, 1, 12, (1U << 30) - 4,
         (1U << 30) - 4, 2, "Integer overflow computing source offset"},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.what);
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(extractFrom(imageData(c.width, 4, c.spp, c.bps), c.x1, c.x2,
                              c.row, c.row),
                  1);
        /* Where size_t has 32 bits the start of the row is already past
         * it, and that check comes first. */
        const bool rowFirst =
            sizeof(size_t) < 8 &&
            std::string(c.text) == "Integer overflow computing source offset";
        EXPECT_TRUE(reported("extractImageSection",
                             rowFirst ? "Integer overflow computing row offset"
                                      : c.text));
    }
}

/* Whole bytes from an image longer than the buffer read: the copy of row 2,
 * at byte 16, would pass its end. */
TEST_F(TiffcropSection, RowsPastTheBufferReadAreRefused)
{
    int status = 0;
    const tifftest::Output output = tifftest::capture(
        [&] { status = extractFrom(imageData(8, 4), 0, 7, 2, 2); });
    EXPECT_EQ(status, -1);
    EXPECT_EQ(output.out,
              "Bad input. Preventing reading outside of input buffer.\n");
}

/* ------------------------- createImageSection ------------------------- */

using TiffcropSectionBuffer = TiffcropState;

/* The size of the last call is kept in the function, so each test starts with
 * a call without a buffer, which sets it. */
TEST_F(TiffcropSectionBuffer, IsMadeAndEnlargedWithZeros)
{
    Buffer section;
    ASSERT_EQ(tiffcrop_createImageSection(16, &section.data), 0);
    ASSERT_NE(section.data, nullptr);
    EXPECT_EQ(section.first(16 + kSpare), Bytes(16 + kSpare, 0));

    std::memset(section.data, 0x5A, 16);
    ASSERT_EQ(tiffcrop_createImageSection(64, &section.data), 0);
    EXPECT_EQ(section.first(64 + kSpare), Bytes(64 + kSpare, 0));

    /* A smaller section takes the buffer as it is. */
    std::memset(section.data, 0x5A, 64);
    unsigned char *const kept = section.data;
    ASSERT_EQ(tiffcrop_createImageSection(32, &section.data), 0);
    EXPECT_EQ(section.data, kept);
    EXPECT_EQ(section.first(64), Bytes(64, 0x5A));

    /* The size kept is then the smaller one, so that a section of 64 bytes
     * is cleared again. */
    ASSERT_EQ(tiffcrop_createImageSection(64, &section.data), 0);
    EXPECT_EQ(section.first(64 + kSpare), Bytes(64 + kSpare, 0));
}

TEST_F(TiffcropSectionBuffer, ARefusedBufferIsReported)
{
    Buffer section;
    tiffcrop_maxMalloc = 1;
    const tifftest::Output output = tifftest::capture(
        [&] { EXPECT_EQ(tiffcrop_createImageSection(16, &section.data), -1); });
    EXPECT_EQ(section.data, nullptr);
    EXPECT_NE(output.err.find("MemoryLimitError: allocation of 19 bytes"),
              std::string::npos)
        << output.err;
    EXPECT_TRUE(reported("createImageSection",
                         "Unable to allocate/reallocate section buffer"));
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* The requests for 64 bytes and three spare ones which an enlargement makes
 * when the first fails. */
constexpr tmsize_t kEnlarged = 64 + 3;

TEST_F(TiffcropSectionBuffer, ARefusedEnlargementIsMadeAnew)
{
    Buffer section;
    ASSERT_EQ(tiffcrop_createImageSection(16, &section.data), 0);
    const int requests = toolalloc::requestsIn(
        kEnlarged,
        [&] { EXPECT_EQ(tiffcrop_createImageSection(64, &section.data), 0); });
    SKIP_UNLESS_REFUSABLE(requests, 1);
    ASSERT_EQ(tiffcrop_createImageSection(16, &section.data), 0);
    toolalloc::refuse(kEnlarged);
    const int status = tiffcrop_createImageSection(64, &section.data);
    const int counted = toolalloc::counted();
    toolalloc::allowAll();
    ASSERT_EQ(status, 0);
    /* The reallocation which was refused and the allocation after it. */
    EXPECT_EQ(counted, 2);
    EXPECT_EQ(section.first(64 + kSpare), Bytes(64 + kSpare, 0));
}

/* The old buffer is freed before the new one is asked for, and the caller's
 * pointer is left on it.  The only caller exits.
 * See issue #1324. */
TEST_F(TiffcropSectionBuffer, AFailedEnlargementLeavesTheFreedPointer)
{
    Buffer section;
    ASSERT_EQ(tiffcrop_createImageSection(16, &section.data), 0);
    const int requests = toolalloc::requestsIn(
        kEnlarged,
        [&] { EXPECT_EQ(tiffcrop_createImageSection(64, &section.data), 0); });
    SKIP_UNLESS_REFUSABLE(requests, 1);
    ASSERT_EQ(tiffcrop_createImageSection(16, &section.data), 0);
    const auto before = reinterpret_cast<uintptr_t>(section.data);
    toolalloc::refuse(kEnlarged);
    tiffcrop_maxMalloc = 1;
    int status = 0;
    (void)tifftest::capture(
        [&] { status = tiffcrop_createImageSection(64, &section.data); });
    toolalloc::allowAll();
    EXPECT_EQ(status, -1);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(section.data), before);
    /* It is freed already. */
    section.data = nullptr;
    EXPECT_TRUE(reported("createImageSection",
                         "Unable to allocate/reallocate section buffer"));
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

/* ------------------------ processCropSelections ----------------------- */

/* The regions of an image, the buffers which the tool keeps for them and the
 * image read. */
class TiffcropSelections : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        tiffcrop_initCropMasks(&crop_);
    }

    void TearDown() override
    {
        for (struct buffinfo &buffer : buffers_)
        {
            _TIFFfree(buffer.buffer);
        }
        TiffcropState::TearDown();
    }

    void region(uint32_t x1, uint32_t x2, uint32_t y1, uint32_t y2)
    {
        struct region &next = crop_.regionlist[crop_.selections];
        next.x1 = x1;
        next.x2 = x2;
        next.y1 = y1;
        next.y2 = y2;
        crop_.selections++;
    }

    int process()
    {
        unsigned char *read = read_.data;
        return tiffcrop_processCropSelections(&image_, &crop_, &read, buffers_);
    }

    /* The sample image and its two halves, side by side or one over the
     * other. */
    void halves(uint16_t mode)
    {
        image_ = imageData(8, 6);
        picture_ = pattern(8, 6, 1, 8);
        data_ = padded(packed(picture_));
        _TIFFfree(read_.data);
        read_.data = static_cast<unsigned char *>(
            _TIFFmalloc(static_cast<tmsize_t>(data_.size())));
        std::memcpy(read_.data, data_.data(), data_.size());
        crop_.img_mode = mode;
        crop_.selections = 0;
        region(0, 7, 0, 2);
        region(0, 7, 3, 5);
    }

    struct image_data image_ = {};
    struct crop_mask crop_ = {};
    struct buffinfo buffers_[MAX_OUTBUFFS] = {};
    Raster picture_;
    Bytes data_;
    Buffer read_;
};

/* computeInputPixelOffsets() and getCropOffsets() give regions of one width
 * or length, and refuse the others. */
TEST_F(TiffcropSelections, UnequalRegionsAreNotCombined)
{
    image_ = imageData(8, 6);
    region(0, 7, 0, 2);
    region(0, 5, 3, 5);
    EXPECT_EQ(process(), -1);
    EXPECT_TRUE(reported("processCropSelections",
                         "Only equal width regions can be combined"));

    crop_.edge_ref = EDGE_LEFT;
    crop_.selections = 0;
    region(0, 3, 0, 2);
    region(4, 7, 0, 3);
    EXPECT_EQ(process(), -1);
    EXPECT_TRUE(reported("processCropSelections",
                         "Only equal length regions can be combined"));
    EXPECT_EQ(buffers_[0].buffer, nullptr);
}

TEST_F(TiffcropSelections, CompositeSizesOfMoreThan32BitsAreRefused)
{
    image_ = imageData(8, 6);
    region(0, 7, 0, 1U << 31);
    region(0, 7, 0, 1U << 31);
    EXPECT_EQ(process(), -1);
    EXPECT_TRUE(reported("processCropSelections", "Composite length overflow"));

    crop_.edge_ref = EDGE_RIGHT;
    crop_.selections = 0;
    region(0, 1U << 31, 0, 5);
    region(0, 1U << 31, 0, 5);
    EXPECT_EQ(process(), -1);
    EXPECT_TRUE(reported("processCropSelections", "Composite width overflow"));
}

/* No samples: a buffer of no size. */
TEST_F(TiffcropSelections, RegionsOfNoSizeAreRefused)
{
    image_ = imageData(8, 6);
    image_.spp = 0;
    region(0, 7, 0, 2);
    EXPECT_EQ(process(), -1);
    EXPECT_TRUE(
        reported("processCropSelections", "Composite buffer size overflow"));
    crop_.img_mode = SEPARATED_IMAGES;
    EXPECT_EQ(process(), -1);
    EXPECT_TRUE(
        reported("processCropSelections", "Region buffer size overflow"));
}

/* A region of one pixel in row 2 of an image whose rows are 2^31 bytes, or
 * of 2^34: the offset of the row, or the row size, is refused before the
 * image is read. */
TEST_F(TiffcropSelections, ImageOffsetsOfMoreThan32BitsAreRefused)
{
    for (const uint16_t edge : {uint16_t{EDGE_TOP}, uint16_t{EDGE_LEFT}})
    {
        SCOPED_TRACE(edge);
        image_ = imageData(1U << 28, 4, 1, 64);
        crop_.edge_ref = edge;
        crop_.selections = 0;
        region(0, 0, 2, 2);
        crop_.img_mode = COMPOSITE_IMAGES;
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(process(), 1);
        EXPECT_TRUE(reported("extractCompositeRegions",
                             "Integer overflow detected while calculating "
                             "row offset"));

        crop_.img_mode = SEPARATED_IMAGES;
        EXPECT_EQ(process(), -1);
        EXPECT_TRUE(reported("extractSeparateRegion",
                             "Integer overflow detected while calculating "
                             "row offset"));
        EXPECT_TRUE(reported("processCropSelections",
                             "Unable to extract cropped region 0 from image"));

        image_ = imageData(1U << 31, 4, 8, 8);
        crop_.img_mode = COMPOSITE_IMAGES;
        EXPECT_EQ(process(), 1);
        EXPECT_TRUE(reported("extractCompositeRegions",
                             "Integer overflow detected while calculating row "
                             "size"));
        crop_.img_mode = SEPARATED_IMAGES;
        EXPECT_EQ(process(), -1);
        EXPECT_TRUE(reported("extractSeparateRegion",
                             "Integer overflow detected while calculating row "
                             "size"));
    }
}

/* The command line gives no other value of the photometric setting than
 * those of -I. */
TEST_F(TiffcropSelections, AnUnknownInversionChangesNothing)
{
    for (const uint16_t mode :
         {uint16_t{COMPOSITE_IMAGES}, uint16_t{SEPARATED_IMAGES}})
    {
        SCOPED_TRACE(mode);
        halves(mode);
        crop_.crop_mode = CROP_INVERT;
        crop_.photometric = 99;
        ASSERT_EQ(process(), 0);
        EXPECT_EQ(image_.photometric, PHOTOMETRIC_MINISBLACK);
        const size_t half = mode == COMPOSITE_IMAGES ? 48 : 24;
        EXPECT_EQ(Bytes(buffers_[0].buffer, buffers_[0].buffer + half),
                  first(data_, half));
    }
}

TEST_F(TiffcropSelections, ARefusedBufferIsReported)
{
    for (const uint16_t mode :
         {uint16_t{COMPOSITE_IMAGES}, uint16_t{SEPARATED_IMAGES}})
    {
        SCOPED_TRACE(mode);
        halves(mode);
        tiffcrop_maxMalloc = 1;
        int status = 0;
        (void)tifftest::capture([&] { status = process(); });
        EXPECT_EQ(status, -1);
        EXPECT_EQ(buffers_[0].buffer, nullptr);
        EXPECT_TRUE(reported("processCropSelections",
                             "Unable to allocate/reallocate crop buffer"));
        tifftest::GlobalDiagnostics::errors().clear();
    }
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* A buffer of one byte, as an earlier page with a smaller selection leaves,
 * for the first selection of the next. */
class TiffcropSelectionsAgain : public TiffcropSelections
{
  protected:
    void earlier(uint16_t mode)
    {
        halves(mode);
        _TIFFfree(buffers_[0].buffer);
        buffers_[0].buffer = static_cast<unsigned char *>(_TIFFmalloc(1 + 3));
        buffers_[0].size = 1;
    }

    /* The first buffer asked for: of both halves, or of one. */
    static tmsize_t firstSize(uint16_t mode)
    {
        return mode == COMPOSITE_IMAGES ? 48 + 3 : 24 + 3;
    }
};

TEST_F(TiffcropSelectionsAgain, ARefusedEnlargementIsMadeAnew)
{
    for (const uint16_t mode :
         {uint16_t{COMPOSITE_IMAGES}, uint16_t{SEPARATED_IMAGES}})
    {
        SCOPED_TRACE(mode);
        earlier(mode);
        const tmsize_t size = firstSize(mode);
        const int requests =
            toolalloc::requestsIn(size, [&] { EXPECT_EQ(process(), 0); });
        /* The halves are of one size. */
        SKIP_UNLESS_REFUSABLE(requests, mode == COMPOSITE_IMAGES ? 1 : 2);
        earlier(mode);
        toolalloc::refuse(size);
        const int status = process();
        toolalloc::allowAll();
        ASSERT_EQ(status, 0);
        EXPECT_EQ(Bytes(buffers_[0].buffer, buffers_[0].buffer + size - 3),
                  first(data_, static_cast<size_t>(size - 3)));
    }
}

/* The old buffer is freed before the new one is asked for, and buffers_[0]
 * is left pointing at it: main() frees these pointers when it fails, which is
 * from reading and is not run here.
 * See issue #1324. */
TEST_F(TiffcropSelectionsAgain, AFailedEnlargementLeavesTheFreedPointer)
{
    for (const uint16_t mode :
         {uint16_t{COMPOSITE_IMAGES}, uint16_t{SEPARATED_IMAGES}})
    {
        SCOPED_TRACE(mode);
        earlier(mode);
        const tmsize_t size = firstSize(mode);
        const int requests =
            toolalloc::requestsIn(size, [&] { EXPECT_EQ(process(), 0); });
        SKIP_UNLESS_REFUSABLE(requests, mode == COMPOSITE_IMAGES ? 1 : 2);
        earlier(mode);
        const auto before = reinterpret_cast<uintptr_t>(buffers_[0].buffer);
        toolalloc::refuse(size);
        tiffcrop_maxMalloc = 1;
        int status = 0;
        (void)tifftest::capture([&] { status = process(); });
        toolalloc::allowAll();
        tiffcrop_maxMalloc = kDefaultMaxMalloc;
        EXPECT_EQ(status, -1);
        EXPECT_EQ(reinterpret_cast<uintptr_t>(buffers_[0].buffer), before);
        /* It is freed already. */
        buffers_[0].buffer = nullptr;
        EXPECT_TRUE(reported("processCropSelections",
                             "Unable to allocate/reallocate crop buffer"));
        tifftest::GlobalDiagnostics::errors().clear();
    }
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

/* ------------------------- createCroppedImage ------------------------- */

/* main() takes the read buffer for the cropped image when nothing is
 * selected, and crop.bufftotal is then 0.  The size of the last buffer which
 * the function made is kept in it, so each test first has it make one. */
class TiffcropCroppedImage : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        tiffcrop_initCropMasks(&crop_);
        image_ = imageData(4, 2);
    }

    /* A call without a read buffer, which makes one of @p size bytes. */
    void makeBuffer(uint32_t size, Buffer &buffer)
    {
        unsigned char *read = nullptr;
        crop_.bufftotal = size;
        ASSERT_EQ(
            tiffcrop_createCroppedImage(&image_, &crop_, &read, &buffer.data),
            0);
        ASSERT_NE(buffer.data, nullptr);
    }

    struct image_data image_ = {};
    struct crop_mask crop_ = {};
};

TEST_F(TiffcropCroppedImage, WithoutAReadBufferItMakesOne)
{
    Buffer buffer;
    makeBuffer(16, buffer);
    EXPECT_EQ(buffer.first(16 + kSpare), Bytes(16 + kSpare, 0));
    EXPECT_EQ(crop_.combined_width, 4U);
    EXPECT_EQ(crop_.combined_length, 2U);
}

TEST_F(TiffcropCroppedImage, ARefusedBufferIsReported)
{
    unsigned char *read = nullptr;
    unsigned char *crop = nullptr;
    crop_.bufftotal = 16;
    tiffcrop_maxMalloc = 1;
    int status = 0;
    (void)tifftest::capture(
        [&]
        {
            status = tiffcrop_createCroppedImage(&image_, &crop_, &read, &crop);
        });
    EXPECT_EQ(status, -1);
    EXPECT_EQ(crop, nullptr);
    EXPECT_TRUE(reported("createCroppedImage",
                         "Unable to allocate/reallocate crop buffer"));
}

/* A size greater than that of the last buffer made enlarges the read buffer
 * and clears it, with the image in it.  The program never comes here.
 * See issue #1324. */
TEST_F(TiffcropCroppedImage, ALargerSizeClearsTheReadBuffer)
{
    Buffer made;
    makeBuffer(8, made);
    Buffer read(Bytes(8 + kSpare, 0x5A));
    ASSERT_NE(read.data, nullptr);
    unsigned char *crop = nullptr;
    crop_.bufftotal = 4096;
    ASSERT_EQ(tiffcrop_createCroppedImage(&image_, &crop_, &read.data, &crop),
              0);
    EXPECT_EQ(Bytes(crop, crop + 4096 + kSpare), Bytes(4096 + kSpare, 0));
    /* The read buffer is now this block, or was freed when it was moved, in
     * which case the pointer is left on it. */
    read.data = nullptr;
    _TIFFfree(crop);
}

TEST_F(TiffcropCroppedImage, AnUnknownInversionChangesNothing)
{
    Buffer buffer;
    crop_.crop_mode = CROP_INVERT;
    crop_.photometric = 99;
    makeBuffer(16, buffer);
    EXPECT_EQ(buffer.first(16), Bytes(16, 0));
    EXPECT_EQ(image_.photometric, PHOTOMETRIC_MINISBLACK);
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* Both the reallocation and the new buffer fail: the read buffer is freed and
 * both of the caller's pointers are left on it.
 * See issue #1324. */
TEST_F(TiffcropCroppedImage, AFailedEnlargementLeavesTheFreedReadBuffer)
{
    constexpr tmsize_t size = 4096 + 3;
    Buffer made;
    makeBuffer(8, made);
    Buffer spare(Bytes(8 + kSpare, 0));
    unsigned char *probe = nullptr;
    crop_.bufftotal = 4096;
    const int requests = toolalloc::requestsIn(
        size,
        [&]
        {
            EXPECT_EQ(tiffcrop_createCroppedImage(&image_, &crop_, &spare.data,
                                                  &probe),
                      0);
        });
    /* The spare buffer is the new one, or was freed when it was moved. */
    spare.data = nullptr;
    _TIFFfree(probe);
    SKIP_UNLESS_REFUSABLE(requests, 1);

    Buffer read(Bytes(8 + kSpare, 0x5A));
    ASSERT_NE(read.data, nullptr);
    const auto before = reinterpret_cast<uintptr_t>(read.data);
    unsigned char *crop = nullptr;
    toolalloc::refuse(size);
    tiffcrop_maxMalloc = 1;
    int status = 0;
    (void)tifftest::capture(
        [&]
        {
            status =
                tiffcrop_createCroppedImage(&image_, &crop_, &read.data, &crop);
        });
    toolalloc::allowAll();
    EXPECT_EQ(status, -1);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(read.data), before);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(crop), before);
    /* It is freed already. */
    read.data = nullptr;
    EXPECT_TRUE(reported("createCroppedImage",
                         "Unable to allocate/reallocate crop buffer"));
}

/* When the reallocation is refused a new buffer is made and the read buffer
 * is freed, but the caller's pointer to it is left as it was.
 * See issue #1324. */
TEST_F(TiffcropCroppedImage, ARefusedEnlargementLeavesTheFreedReadBuffer)
{
    constexpr tmsize_t size = 4096 + 3;
    for (const bool refused : {false, true})
    {
        Buffer made;
        makeBuffer(8, made);
        Buffer read(Bytes(8 + kSpare, 0x5A));
        ASSERT_NE(read.data, nullptr);
        const auto before = reinterpret_cast<uintptr_t>(read.data);
        unsigned char *crop = nullptr;
        crop_.bufftotal = 4096;
        if (refused)
        {
            toolalloc::refuse(size);
        }
        else
        {
            toolalloc::count(size);
        }
        const int status =
            tiffcrop_createCroppedImage(&image_, &crop_, &read.data, &crop);
        const int requests = toolalloc::counted();
        toolalloc::allowAll();
        ASSERT_EQ(status, 0);
        EXPECT_EQ(Bytes(crop, crop + size), Bytes(size, 0));
        if (refused)
        {
            EXPECT_EQ(requests, 2);
            EXPECT_EQ(reinterpret_cast<uintptr_t>(read.data), before);
        }
        read.data = nullptr;
        _TIFFfree(crop);
        SKIP_UNLESS_REFUSABLE(requests, refused ? 2 : 1);
    }
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

} // namespace
