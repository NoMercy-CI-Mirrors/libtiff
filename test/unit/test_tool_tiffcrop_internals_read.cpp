/*
 * In-process tests of the readers of tiffcrop (tools/tiffcrop/read.c), which
 * tiffcrop_loadImage() calls: a read procedure which fails, with and without
 * -i, an allocation which is refused at each place where one is made, and the
 * refusals and exits which no file leads to.
 *
 * The images are built here, so that what is read is compared with what was
 * written into the file.
 */

#include "tiffcrop_internals.h"

#include "tool_allocation_refusal.h"
#include "tool_memory_input.h"

using namespace tiffcropinternals;

namespace
{

/* A form of an input: strips or tiles, samples together or in planes. */
struct Form
{
    const char *name;
    bool tiled;
    uint16_t planar;
    /* How loadImage() names its reader. */
    const char *reader;
};

constexpr Form kForms[] = {
    {"Strips", false, PLANARCONFIG_CONTIG, "contiguous strips"},
    {"Planes", false, PLANARCONFIG_SEPARATE, "separate strips"},
    {"Tiles", true, PLANARCONFIG_CONTIG, "contiguous tiles"},
    {"TiledPlanes", true, PLANARCONFIG_SEPARATE, "separate tiles"},
};

void PrintTo(const Form &form, std::ostream *out) { *out << form.name; }

std::string formName(const ::testing::TestParamInfo<Form> &info)
{
    return info.param.name;
}

/* 40 by 20 pixels of three samples of 8 bits: strips of 4 rows, five to a
 * plane, or six tiles of 16 by 16. */
Raster sample() { return pattern(40, 20, 3, 8); }

toolsamples::Layout layoutOf(const Form &form)
{
    toolsamples::Layout layout;
    layout.planar = form.planar;
    layout.rowsPerStrip = form.tiled ? 0 : 4;
    layout.tileWidth = form.tiled ? 16 : 0;
    layout.tileLength = form.tiled ? 16 : 0;
    return layout;
}

/* The bytes of the buffer for the whole image, without the spare ones: the
 * strips hold it exactly, and six tiles of 16 by 16 are reserved. */
size_t bufferSize(const Form &form)
{
    return form.tiled ? size_t{6} * 16 * 16 * 3 : size_t{40} * 20 * 3;
}

/* An input in memory and what loadImage() gives for it. */
class Load
{
  public:
    explicit Load(const Form &form)
        : input_("in.tif", toolsamples::tiffBytes(sample(), layoutOf(form)))
    {
        tiffcrop_initDumpOptions(&dump_);
        tiffcrop_initImageData(&image);
    }
    ~Load() { _TIFFfree(buffer); }
    Load(const Load &) = delete;
    Load &operator=(const Load &) = delete;

    int run()
    {
        return tiffcrop_loadImage(input_.get(), &image, &dump_, &buffer);
    }

    /* The bytes of the buffer which hold the image. */
    Bytes pixels() const
    {
        return Bytes(buffer, buffer + std::ptrdiff_t{40} * 20 * 3);
    }

    tifftest::MemoryTiff &memory() { return input_.memory(); }

    struct image_data image;
    unsigned char *buffer = nullptr;

  private:
    toolinputs::MemoryInput input_;
    struct dump_opts dump_;
};

/* The number of reads which loading an input of @p form takes, or 0 when it
 * does not load. */
uint64_t readsOfALoad(const Form &form)
{
    Load load(form);
    const uint64_t before = load.memory().readCalls();
    if (load.run() != 0)
    {
        return 0;
    }
    return load.memory().readCalls() - before;
}

class TiffcropReadFaults : public TiffcropState,
                           public ::testing::WithParamInterface<Form>
{
};

TEST_P(TiffcropReadFaults, GivesTheImageWhenEveryReadWorks)
{
    Load load(GetParam());
    ASSERT_EQ(load.run(), 0);
    EXPECT_EQ(load.pixels(), packed(sample()));
    EXPECT_EQ(load.image.width, 40U);
    EXPECT_EQ(load.image.length, 20U);
    EXPECT_EQ(load.image.spp, 3);
    EXPECT_EQ(load.image.bps, 8);
    EXPECT_EQ(load.image.planar, GetParam().planar);
    EXPECT_EQ(errorCount(), 0U);
    /* Three spare bytes follow the buffer. */
    EXPECT_EQ(tiffcrop_check_buffsize,
              static_cast<tmsize_t>(bufferSize(GetParam()) + kSpare));
}

TEST_P(TiffcropReadFaults, FailsWhenTheLastReadFails)
{
    const uint64_t reads = readsOfALoad(GetParam());
    ASSERT_GT(reads, 0U);
    Load load(GetParam());
    load.memory().failReadsAfter(reads - 1);
    EXPECT_EQ(load.run(), -1);
    EXPECT_TRUE(reported("loadImage", std::string("Unable to read ") +
                                          GetParam().reader + " into buffer"));
}

/* The strip or tile which was not read is left zero, but that separate
 * strips leave the rows of the failed strip zero in every plane.
 * See issue #1324. */
TEST_P(TiffcropReadFaults, PassesOverTheLastReadWithIgnore)
{
    const Form form = GetParam();
    const uint64_t reads = readsOfALoad(form);
    ASSERT_GT(reads, 0U);
    Load load(form);
    load.memory().failReadsAfter(reads - 1);
    tiffcrop_ignore = 1;
    ASSERT_EQ(load.run(), 0);

    /* The last strip has the rows 16 to 19; the last tile the rows 16 to 19
     * of the columns 32 to 39; a plane is the last of three samples. */
    Raster expected = sample();
    for (uint32_t y = 16; y < 20; y++)
    {
        for (uint32_t x = form.tiled ? 32 : 0; x < 40; x++)
        {
            for (uint16_t s = 0; s < 3; s++)
            {
                if (s == 2 || !form.tiled || form.planar == PLANARCONFIG_CONTIG)
                {
                    expected.at(x, y, s) = 0;
                }
            }
        }
    }
    EXPECT_EQ(load.pixels(), packed(expected));
}

INSTANTIATE_TEST_SUITE_P(Forms, TiffcropReadFaults, ::testing::ValuesIn(kForms),
                         formName);

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* A request for memory which loading makes: the form, the size in bytes, the
 * one of the requests of that size which is refused, how many are due and
 * what is reported. */
struct Refusal
{
    const char *name;
    Form form;
    tmsize_t size;
    int which;
    int due;
    const char *module;
    const char *text;
};

void PrintTo(const Refusal &refusal, std::ostream *out)
{
    *out << refusal.name;
}

std::string refusalName(const ::testing::TestParamInfo<Refusal> &info)
{
    return info.param.name;
}

/* The buffers of one strip or tile have three spare bytes. */
constexpr Refusal kRefusals[] = {
    {"Image", kForms[0], 2400 + 3, 1, 1, "loadImage",
     "Unable to allocate read buffer"},
    {"ContiguousTile", kForms[2], 768 + 3, 1, 1, "loadImage",
     "Unable to read contiguous tiles into buffer"},
    {"FirstPlaneStrip", kForms[1], 160 + 3, 1, 3,
     "readSeparateStripsIntoBuffer",
     "Unable to allocate strip read buffer for sample 0"},
    {"LastPlaneStrip", kForms[1], 160 + 3, 3, 3, "readSeparateStripsIntoBuffer",
     "Unable to allocate strip read buffer for sample 2"},
    {"FirstPlaneTile", kForms[3], 256 + 3, 1, 3, "readSeparateTilesIntoBuffer",
     "Unable to allocate tile read buffer for sample 0"},
    {"LastPlaneTile", kForms[3], 256 + 3, 3, 3, "readSeparateTilesIntoBuffer",
     "Unable to allocate tile read buffer for sample 2"},
};

class TiffcropReadRefusal : public TiffcropState,
                            public ::testing::WithParamInterface<Refusal>
{
};

/* AddressSanitizer and leaks(1) report a buffer of an earlier sample which is
 * not freed. */
TEST_P(TiffcropReadRefusal, FailsTheLoad)
{
    const Refusal refusal = GetParam();
    const int requests = toolalloc::requestsIn(
        refusal.size, [&] { EXPECT_EQ(Load(refusal.form).run(), 0); });
    SKIP_UNLESS_REFUSABLE(requests, refusal.due);
    Load load(refusal.form);
    toolalloc::refuse(refusal.size, refusal.which);
    const int status = load.run();
    toolalloc::allowAll();
    EXPECT_EQ(status, -1);
    EXPECT_TRUE(reported(refusal.module, refusal.text));
}

INSTANTIATE_TEST_SUITE_P(Buffers, TiffcropReadRefusal,
                         ::testing::ValuesIn(kRefusals), refusalName);

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

/* A handle open for writing holds the tags which a test sets and no others,
 * which no file which the library opens does. */
class TiffcropReadHandle : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        tif_ = memory_.open("w");
        ASSERT_NE(tif_, nullptr);
        TIFFSetFileName(tif_, "in.tif");
        tiffcrop_initDumpOptions(&dump_);
        tiffcrop_initImageData(&image_);
    }

    void TearDown() override
    {
        _TIFFfree(buffer_);
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
        }
        TiffcropState::TearDown();
    }

    int load() { return tiffcrop_loadImage(tif_, &image_, &dump_, &buffer_); }

    TIFF *tif_ = nullptr;
    struct image_data image_;

  private:
    tifftest::MemoryTiff memory_;
    struct dump_opts dump_;
    unsigned char *buffer_ = nullptr;
};

TEST_F(TiffcropReadHandle, NoBitsPerSampleIsRefused)
{
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 0), 1);
    EXPECT_EQ(load(), -1);
    EXPECT_TRUE(reported("loadImage", "Invalid samples per pixel (1) or bits "
                                      "per sample (0)"));
}

#ifdef GTEST_HAS_DEATH_TEST

using TiffcropReadHandleDeathTest = TiffcropReadHandle;

/* The status is EXIT_FAILURE, and the messages, the first of them next after
 * the marker, say which tags are missing before the sizes of nothing are
 * refused. */
TEST_F(TiffcropReadHandleDeathTest, AnImageWithoutItsTagsExits)
{
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)load();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nloadImage: Image lacks Photometric interpretation "
        "tag\\.\nloadimage: Image lacks image width tag\\.\n");
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)load();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "loadimage: Image lacks image length tag\\.\n");
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)load();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "loadImage: File appears to be striped, but the number of stipes or "
        "stripe size is zero");
}

TEST_F(TiffcropReadHandleDeathTest, TilesOfNoImageExit)
{
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILELENGTH, 16), 1);
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)load();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "loadImage: File appears to be tiled, but the number of tiles");
}

/* 2^31 strips of one row of 2^36 bytes: the product passes 2^63. */
TEST_F(TiffcropReadHandleDeathTest, StripsBeyondTheAddressSpaceExit)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes of a row do not fit in 32 bits";
    }
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, 1U << 31), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, 1U << 31), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 64), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_SAMPLESPERPIXEL, 4), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_ROWSPERSTRIP, 1), 1);
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)load();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "loadImage: Integer overflow when calculating buffer size");
}

/* 2^20 tiles of 2^45 bytes. */
TEST_F(TiffcropReadHandleDeathTest, TilesBeyondTheAddressSpaceExit)
{
    if (sizeof(tmsize_t) < 8)
    {
        GTEST_SKIP() << "the sizes of a tile do not fit in 32 bits";
    }
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, 1U << 30), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, 1U << 30), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 64), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_SAMPLESPERPIXEL, 4), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILEWIDTH, 1U << 20), 1);
    ASSERT_EQ(TIFFSetField(tif_, TIFFTAG_TILELENGTH, 1U << 20), 1);
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)load();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "loadImage: Integer overflow when calculating buffer size");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
