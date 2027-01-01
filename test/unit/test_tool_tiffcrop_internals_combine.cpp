/*
 * In-process tests of tools/tiffcrop/combine.c, the routines which join the
 * separate planes of a strip or of a tile into rows of whole pixels.  Each
 * routine is called for depths which the tool gives it and which it handles.
 * See tiffcrop_internals.h.
 */

#include "tiffcrop_internals.h"

#include <array>
#include <cstdio>

using namespace tiffcropinternals;

namespace
{

/* The planes of @p image, one buffer each, their padding bits set, followed by
 * the bytes which the tool allows, and pointers to them as the routines take
 * them. */
class Planes
{
  public:
    explicit Planes(const Raster &image) : buffers_(image.samples)
    {
        for (uint16_t s = 0; s < image.samples; s++)
        {
            buffers_[s] =
                padded(packedWithPadding(toolsamples::plane(image, s)));
        }
        for (uint16_t s = 0; s < image.samples; s++)
        {
            pointers_.at(s) = buffers_[s].data();
        }
    }

    uint8_t **data() { return pointers_.data(); }

  private:
    std::vector<Bytes> buffers_;
    std::array<uint8_t *, MAX_SAMPLES + 1> pointers_{};
};

using Strips = int (*)(uint8_t *[], uint8_t *, uint32_t, uint32_t, uint16_t,
                       uint16_t, FILE *, int, int);
using Tiles = int (*)(uint8_t *[], uint8_t *, uint32_t, uint32_t, uint32_t,
                      uint32_t, uint16_t, uint16_t, FILE *, int, int);

/* A depth and the routines of its size. */
struct Join
{
    const char *routine;
    Strips strips;
    Tiles tiles;
    Depth depth;
    /* The width of a strip, at which the rows of a plane end within a byte.
     * The routine for 2 bytes writes only one byte at the end of a row, so it
     * is given widths which need no more. */
    uint32_t width;
};

void PrintTo(const Join &join, std::ostream *out)
{
    PrintTo(join.depth, out);
    *out << ", routine " << join.routine;
}

class TiffcropCombine : public TiffcropState,
                        public ::testing::WithParamInterface<Join>
{
};

TEST_P(TiffcropCombine, JoinsThePlanesOfAStrip)
{
    const Join join = GetParam();
    const Depth depth = join.depth;
    const Raster image = pattern(join.width, 3, depth.spp, depth.bits);
    Planes planes(image);
    const Bytes expected = packed(image);
    Bytes out(expected.size(), kUnwritten);
    ASSERT_EQ(join.strips(planes.data(), out.data(), join.width, 3, depth.spp,
                          depth.bits, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, expected);
    EXPECT_EQ(errorCount(), 0U);
}

TEST_P(TiffcropCombine, JoinsThePlanesOfATileIntoAWiderImage)
{
    const Join join = GetParam();
    const Depth depth = join.depth;
    /* Columns of a tile of 16, whose rows end on a byte as every tile of the
     * tool does, and all the columns of a narrower tile, whose padding bits
     * then follow the last sample.  The image is 40 wide. */
    const struct
    {
        uint32_t cols;
        uint32_t tileWidth;
    } tiles[] = {{join.width < 16 ? 8U : 11U, 16}, {join.width, join.width}};
    for (const auto &one : tiles)
    {
        const Raster tile = pattern(one.tileWidth, 2, depth.spp, depth.bits);
        Planes planes(tile);
        const Bytes rows = packed(toolsamples::crop(tile, 0, 0, one.cols, 2));
        const size_t used =
            toolsamples::rowBytes(one.cols, depth.spp, depth.bits);
        const size_t stride = toolsamples::rowBytes(40, depth.spp, depth.bits);
        Bytes expected(stride * 2, kUnwritten);
        for (size_t row = 0; row < 2; row++)
        {
            std::copy_n(
                rows.begin() + static_cast<std::ptrdiff_t>(row * used), used,
                expected.begin() + static_cast<std::ptrdiff_t>(row * stride));
        }
        Bytes out(expected.size(), kUnwritten);
        ASSERT_EQ(join.tiles(planes.data(), out.data(), one.cols, 2, 40,
                             one.tileWidth, depth.spp, depth.bits, nullptr, 0,
                             0),
                  0);
        EXPECT_EQ(out, expected) << "tile " << one.tileWidth << " wide";
    }
    EXPECT_EQ(errorCount(), 0U);
}

#define JOIN(size, bits, spp, width)                                           \
    Join                                                                       \
    {                                                                          \
        #size, &tiffcrop_combineSeparateSamples##size,                         \
            &tiffcrop_combineSeparateTileSamples##size, Depth{bits, spp},      \
            width                                                              \
    }

INSTANTIATE_TEST_SUITE_P(
    Depths, TiffcropCombine,
    ::testing::Values(JOIN(8bits, 1, 1, 35), JOIN(8bits, 1, 3, 35),
                      JOIN(8bits, 1, 8, 35), JOIN(8bits, 2, 4, 35),
                      JOIN(8bits, 4, 2, 35), JOIN(16bits, 2, 5, 35),
                      JOIN(16bits, 3, 3, 11), JOIN(16bits, 5, 3, 11),
                      JOIN(16bits, 6, 2, 10), JOIN(16bits, 7, 4, 10),
                      JOIN(24bits, 9, 3, 35), JOIN(24bits, 10, 2, 35),
                      JOIN(24bits, 12, 3, 35), JOIN(24bits, 13, 8, 35),
                      JOIN(24bits, 15, 2, 35), JOIN(32bits, 17, 2, 35),
                      JOIN(32bits, 23, 3, 35), JOIN(32bits, 25, 1, 35),
                      JOIN(32bits, 31, 2, 35), JOIN(32bits, 31, 8, 35)),
    [](const ::testing::TestParamInfo<Join> &info)
    {
        return "Bits" + std::to_string(info.param.depth.bits) + "Samples" +
               std::to_string(info.param.depth.spp);
    });

/* The routines for whole bytes take no depth of a fraction of a byte. */
using TiffcropCombineBytes = TiffcropState;

TEST_F(TiffcropCombineBytes, JoinsThePlanesOfAStripAndOfATile)
{
    for (const uint16_t bits :
         {uint16_t{8}, uint16_t{16}, uint16_t{24}, uint16_t{32}})
    {
        for (const uint16_t spp : {uint16_t{1}, uint16_t{3}, uint16_t{8}})
        {
            const Raster image = pattern(5, 3, spp, bits);
            Planes planes(image);
            const Bytes expected = packed(image);
            Bytes out(expected.size(), kUnwritten);
            ASSERT_EQ(
                tiffcrop_combineSeparateSamplesBytes(
                    planes.data(), out.data(), 5, 3, spp, bits, nullptr, 0, 0),
                0);
            EXPECT_EQ(out, expected) << bits << " bits, " << spp;

            /* The same image as a tile of 5 in an image of 7. */
            const size_t used = toolsamples::rowBytes(5, spp, bits);
            const size_t stride = toolsamples::rowBytes(7, spp, bits);
            Bytes wide(stride * 3, kUnwritten);
            Bytes tiled(stride * 3, kUnwritten);
            for (size_t row = 0; row < 3; row++)
            {
                std::copy_n(
                    expected.begin() + static_cast<std::ptrdiff_t>(row * used),
                    used,
                    wide.begin() + static_cast<std::ptrdiff_t>(row * stride));
            }
            ASSERT_EQ(tiffcrop_combineSeparateTileSamplesBytes(
                          planes.data(), tiled.data(), 5, 3, 7, 5, spp, bits),
                      0);
            EXPECT_EQ(tiled, wide) << bits << " bits, " << spp;
        }
    }
    EXPECT_EQ(errorCount(), 0U);
}

/* A ninth plane is not read: the rows keep the length of nine samples and
 * their last bytes are not written.
 * See issue #1324. */
TEST_F(TiffcropCombineBytes, JoinsOnlyEightOfNinePlanes)
{
    const Raster image = pattern(4, 2, 9, 8);
    Planes planes(channels(image, 0, 8, 0, 4));
    const Bytes eight = packed(channels(image, 0, 8, 0, 4));
    Bytes expected(72, kUnwritten);
    for (size_t row = 0; row < 2; row++)
    {
        std::copy_n(eight.begin() + static_cast<std::ptrdiff_t>(row * 32), 32,
                    expected.begin() + static_cast<std::ptrdiff_t>(row * 36));
    }
    Bytes out(72, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateSamplesBytes(planes.data(), out.data(), 4,
                                                   2, 9, 8, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, expected);
    EXPECT_EQ(errorCount(), 0U);
}

/* One pixel of four planes of 7 bits is 28 bits, of which the routine for 2
 * bytes writes 24: the fourth byte of the row keeps its value.
 * See issue #1324. */
TEST_F(TiffcropCombineBytes, LosesTheLastByteOfARowOfSevenBits)
{
    const Raster image = pattern(1, 1, 4, 7);
    Planes planes(image);
    const Bytes whole = packed(image);
    ASSERT_EQ(whole.size(), 4U);
    Bytes out(4, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateSamples16bits(planes.data(), out.data(),
                                                    1, 1, 4, 7, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, (Bytes{whole[0], whole[1], whole[2], kUnwritten}));
    out.assign(4, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateTileSamples16bits(
                  planes.data(), out.data(), 1, 1, 1, 1, 4, 7, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, (Bytes{whole[0], whole[1], whole[2], kUnwritten}));
    EXPECT_EQ(errorCount(), 0U);
}

/* One plane of 12 bits is given to the routine for 2 bytes and one of 17 bits
 * to the routine for 3, which garble them.  The bytes are those which they
 * write.
 * See issue #1324. */
TEST_F(TiffcropCombineBytes, GarblesOneWidePlane)
{
    const Raster twelve = pattern(7, 1, 1, 12);
    Planes planesTwelve(twelve);
    Bytes out(packed(twelve).size(), kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateSamples16bits(
                  planesTwelve.data(), out.data(), 7, 1, 1, 12, nullptr, 0, 0),
              0);
    EXPECT_NE(out, packed(twelve));
    EXPECT_EQ(out, (Bytes{0xFF, 0xFD, 0x4F, 0x0E, 0x02, 0x00, 0x00, 0xAA, 0xAA,
                          0xAA, 0xAA}));

    /* Eighteen columns: one bit of the third byte from the end is lost. */
    const Raster seventeen = pattern(18, 1, 1, 17);
    Planes planesSeventeen(seventeen);
    Bytes garbled = packed(seventeen);
    ASSERT_EQ(garbled.size(), 39U);
    ASSERT_EQ(garbled[36], 0xC0);
    garbled[36] = 0x40;
    out.assign(39, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateSamples24bits(planesSeventeen.data(),
                                                    out.data(), 18, 1, 1, 17,
                                                    nullptr, 0, 0),
              0);
    EXPECT_EQ(out, garbled);
    EXPECT_EQ(errorCount(), 0U);
}

/* The routines refuse a missing buffer and rows of no size or of 2^32 bytes,
 * without touching a buffer. */
using TiffcropCombineRefused = TiffcropState;

TEST_F(TiffcropCombineRefused, MissingBuffers)
{
    Bytes buffer(8);
    std::array<uint8_t *, 1> in{buffer.data()};
    std::array<uint8_t *, 1> none{nullptr};
    uint8_t *const out = buffer.data();

    const auto strips = [&](Strips call, const char *module, const char *text)
    {
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(call(none.data(), out, 1, 1, 1, 8, nullptr, 0, 0), 1);
        EXPECT_EQ(call(in.data(), nullptr, 1, 1, 1, 8, nullptr, 0, 0), 1);
        EXPECT_TRUE(reported(module, text));
        EXPECT_EQ(errorCount(), 2U);
    };
    const auto tiles = [&](Tiles call, const char *module, const char *text)
    {
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(call(none.data(), out, 1, 1, 1, 1, 1, 8, nullptr, 0, 0), 1);
        EXPECT_EQ(call(in.data(), nullptr, 1, 1, 1, 1, 1, 8, nullptr, 0, 0), 1);
        EXPECT_TRUE(reported(module, text));
        EXPECT_EQ(errorCount(), 2U);
    };
    const char *const buffers = "Invalid input or output buffer";

    strips(&tiffcrop_combineSeparateSamplesBytes, "combineSeparateSamplesBytes",
           "Invalid buffer address");
    strips(&tiffcrop_combineSeparateSamples8bits, "combineSeparateSamples8bits",
           buffers);
    strips(&tiffcrop_combineSeparateSamples16bits,
           "combineSeparateSamples16bits", buffers);
    strips(&tiffcrop_combineSeparateSamples24bits,
           "combineSeparateSamples24bits", buffers);
    strips(&tiffcrop_combineSeparateSamples32bits,
           "combineSeparateSamples32bits", buffers);
    tiles(&tiffcrop_combineSeparateTileSamples8bits,
          "combineSeparateTileSamples8bits", buffers);
    tiles(&tiffcrop_combineSeparateTileSamples16bits,
          "combineSeparateTileSamples16bits", buffers);
    tiles(&tiffcrop_combineSeparateTileSamples24bits,
          "combineSeparateTileSamples24bits", buffers);
    tiles(&tiffcrop_combineSeparateTileSamples32bits,
          "combineSeparateTileSamples32bits", buffers);

    tifftest::GlobalDiagnostics::errors().clear();
    EXPECT_EQ(tiffcrop_combineSeparateTileSamplesBytes(none.data(), out, 1, 1,
                                                       1, 1, 1, 8),
              1);
    EXPECT_EQ(tiffcrop_combineSeparateTileSamplesBytes(in.data(), nullptr, 1, 1,
                                                       1, 1, 1, 8),
              1);
    EXPECT_TRUE(
        reported("combineSeparateTileSamplesBytes", "Invalid buffer address"));
}

TEST_F(TiffcropCombineRefused, RowsOfNoSizeOrTooLong)
{
    Bytes source(8);
    Bytes target(8, kUnwritten);
    std::array<uint8_t *, 2> in{source.data(), source.data()};
    uint8_t *const out = target.data();
    const char *const text = "Integer overflow detected while calculating row "
                             "size";
    const struct
    {
        Strips strips;
        Tiles tiles;
        const char *stripsName;
        const char *tilesName;
    } routines[] = {
#define NAMED(size)                                                            \
    {&tiffcrop_combineSeparateSamples##size,                                   \
     &tiffcrop_combineSeparateTileSamples##size,                               \
     "combineSeparateSamples" #size, "combineSeparateTileSamples" #size}
        NAMED(8bits),
        NAMED(16bits),
        NAMED(24bits),
        NAMED(32bits),
#undef NAMED
    };

    /* A row of no columns, and one of 2^32 bytes of 32 bits. */
    for (const uint32_t cols : {0U, 0x40000000U})
    {
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(tiffcrop_combineSeparateSamplesBytes(in.data(), out, cols, 1,
                                                       1, 32, nullptr, 0, 0),
                  1);
        EXPECT_TRUE(reported("combineSeparateSamplesBytes", text)) << cols;
        EXPECT_EQ(tiffcrop_combineSeparateTileSamplesBytes(in.data(), out, 1, 1,
                                                           cols, 1, 1, 32),
                  1);
        EXPECT_TRUE(reported("combineSeparateTileSamplesBytes", text)) << cols;
        for (const auto &routine : routines)
        {
            tifftest::GlobalDiagnostics::errors().clear();
            EXPECT_EQ(
                routine.strips(in.data(), out, cols, 1, 1, 32, nullptr, 0, 0),
                1);
            EXPECT_TRUE(reported(routine.stripsName, text)) << cols;
            EXPECT_EQ(routine.tiles(in.data(), out, 1, 1, cols, 1, 1, 32,
                                    nullptr, 0, 0),
                      1);
            EXPECT_TRUE(reported(routine.tilesName, text)) << cols;
        }
    }
    EXPECT_EQ(target, Bytes(8, kUnwritten));
}

/* The raw level 2 dump of a strip: what it holds is the bytes dumped. */
class TiffcropCombineDump : public TiffcropState
{
  protected:
    Bytes dumped(Strips call, uint8_t **in, uint8_t *out, uint32_t cols,
                 uint32_t rows, uint16_t spp, uint16_t bits)
    {
        Bytes bytes;
        std::FILE *file = tifftest::openScratchFile();
        if (file == nullptr)
        {
            ADD_FAILURE() << "no scratch file";
            return bytes;
        }
        EXPECT_EQ(call(in, out, cols, rows, spp, bits, file, DUMP_RAW, 2), 0);
        EXPECT_EQ(std::fflush(file), 0);
        EXPECT_EQ(std::fseek(file, 0, SEEK_END), 0);
        const long size = std::ftell(file);
        bytes = Bytes(size > 0 ? static_cast<size_t>(size) : 0U);
        EXPECT_EQ(std::fseek(file, 0, SEEK_SET), 0);
        EXPECT_EQ(std::fread(bytes.data(), 1, bytes.size(), file),
                  bytes.size());
        (void)std::fclose(file);
        return bytes;
    }
};

/* The planes are dumped as many bytes as there are columns, half a row of 16
 * bits.
 * See issue #1324. */
TEST_F(TiffcropCombineDump, HoldsHalfARowOfEachSixteenBitPlane)
{
    const Raster image = pattern(4, 2, 2, 16);
    Planes planes(image);
    const Bytes first = packed(toolsamples::plane(image, 0));
    const Bytes second = packed(toolsamples::plane(image, 1));
    const Bytes joined = packed(image);
    Bytes expected(48);
    for (size_t row = 0; row < 2; row++)
    {
        auto at = expected.begin() + static_cast<std::ptrdiff_t>(row * 24);
        at = std::copy_n(first.begin() + static_cast<std::ptrdiff_t>(row * 8),
                         4, at);
        at = std::copy_n(second.begin() + static_cast<std::ptrdiff_t>(row * 8),
                         4, at);
        std::copy_n(joined.begin() + static_cast<std::ptrdiff_t>(row * 16), 16,
                    at);
    }
    Bytes out(joined.size());
    EXPECT_EQ(dumped(&tiffcrop_combineSeparateSamplesBytes, planes.data(),
                     out.data(), 4, 2, 2, 16),
              expected);
    EXPECT_EQ(out, joined);
}

/* The routine for 4 bytes dumps the first row for every row.
 * See issue #1324. */
TEST_F(TiffcropCombineDump, HoldsTheFirstRowForEveryRowOfThirtyTwoBits)
{
    const Raster image = pattern(8, 3, 2, 17);
    Planes planes(image);
    const Bytes joined = packed(image);
    const size_t stride = joined.size() / 3;
    Bytes expected(joined.size());
    for (size_t row = 0; row < 3; row++)
    {
        std::copy_n(joined.begin(), stride,
                    expected.begin() +
                        static_cast<std::ptrdiff_t>(row * stride));
    }
    Bytes out(joined.size());
    EXPECT_EQ(dumped(&tiffcrop_combineSeparateSamples32bits, planes.data(),
                     out.data(), 8, 3, 2, 17),
              expected);
    EXPECT_EQ(out, joined);
}

/* The tool gives the routines for tiles no dump file; a dump of level 2 holds
 * each row written and one of level 3 also each sample taken. */
struct TileDump
{
    Tiles call;
    uint16_t bits;
};

TEST_F(TiffcropCombineDump, TellsOfEachRowAndSampleOfATile)
{
    const auto count = [](const std::string &text, const char *what)
    {
        size_t found = 0;
        for (size_t at = text.find(what); at != std::string::npos;
             at = text.find(what, at + 1))
        {
            found++;
        }
        return found;
    };
    for (const TileDump &one :
         {TileDump{&tiffcrop_combineSeparateTileSamples8bits, 2},
          TileDump{&tiffcrop_combineSeparateTileSamples16bits, 3},
          TileDump{&tiffcrop_combineSeparateTileSamples24bits, 12},
          TileDump{&tiffcrop_combineSeparateTileSamples32bits, 17}})
    {
        const Raster image = pattern(8, 2, 3, one.bits);
        const Bytes joined = packed(image);
        for (const int level : {2, 3})
        {
            /* The dump of level 3 shows 8 bytes of a plane at a time, past
             * the bytes which the tool allows. */
            std::vector<Bytes> buffers(3);
            std::array<uint8_t *, 3> planes{};
            for (uint16_t s = 0; s < 3; s++)
            {
                buffers[s] = padded(packed(toolsamples::plane(image, s)), 8);
                planes[s] = buffers[s].data();
            }
            std::FILE *file = tifftest::openScratchFile();
            ASSERT_NE(file, nullptr);
            Bytes out(joined.size(), kUnwritten);
            EXPECT_EQ(one.call(planes.data(), out.data(), 8, 2, 8, 8, 3,
                               one.bits, file, DUMP_TEXT, level),
                      0);
            EXPECT_EQ(out, joined) << one.bits << " bits";
            std::string text;
            char line[256] = {};
            EXPECT_EQ(std::fseek(file, 0, SEEK_SET), 0);
            while (std::fgets(line, sizeof(line), file) != nullptr)
            {
                text += line;
            }
            (void)std::fclose(file);
            /* 2 rows of 8 pixels of 3 samples.  The routine for 1 byte also
             * writes its rows at level 3. */
            EXPECT_EQ(count(text, "Output data"),
                      level == 2 || one.bits == 2 ? 2U : 0U)
                << one.bits << " bits, level " << level;
            EXPECT_EQ(count(text, ", Sample"), level == 3 ? 48U : 0U)
                << one.bits << " bits, level " << level;
        }
    }
    EXPECT_EQ(errorCount(), 0U);
}

/* The routines shift by less than nothing or by 32 or more for some depths,
 * which is undefined.  One test for each place; each asserts the planes
 * joined.
 * TODO(maintainer): enable once issue #1324 is fixed. */
void joinsOnePlane(Strips call, uint16_t bits, uint32_t width)
{
    const Raster image = pattern(width, 1, 1, bits);
    Planes planes(image);
    Bytes out(packed(image).size(), kUnwritten);
    ASSERT_EQ(call(planes.data(), out.data(), width, 1, 1, bits, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, packed(image));
}

void joinsOneTilePlane(Tiles call, uint16_t bits, uint32_t width)
{
    const Raster image = pattern(width, 1, 1, bits);
    Planes planes(image);
    Bytes out(packed(image).size(), kUnwritten);
    ASSERT_EQ(call(planes.data(), out.data(), width, 1, width, width, 1, bits,
                   nullptr, 0, 0),
              0);
    EXPECT_EQ(out, packed(image));
}

using TiffcropCombineDeep = TiffcropState;

/* A wrapped count of a shift in the routine for 1 byte.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_SevenBitsInAStrip)
{
    joinsOnePlane(&tiffcrop_combineSeparateSamples8bits, 7, 20);
}

/* A shift by 32 or more in the routine for 2 bytes.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_NineBitsInAStrip)
{
    joinsOnePlane(&tiffcrop_combineSeparateSamples16bits, 9, 64);
}

/* In the routine for 3 bytes.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_SeventeenBitsInAStrip)
{
    joinsOnePlane(&tiffcrop_combineSeparateSamples24bits, 17, 64);
}

/* In the routine for 4 bytes, past 32 bits.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_ThirtyFourBitsInAStrip)
{
    Bytes plane = padded(Bytes(272, 0x5A), 8);
    std::array<uint8_t *, 1> in{plane.data()};
    Bytes out(272, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateSamples32bits(in.data(), out.data(), 64,
                                                    1, 1, 34, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, Bytes(272, 0x5A));
}

/* TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_SevenBitsInATile)
{
    joinsOneTilePlane(&tiffcrop_combineSeparateTileSamples8bits, 7, 20);
}

/* TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_TwelveBitsInATile)
{
    joinsOneTilePlane(&tiffcrop_combineSeparateTileSamples16bits, 12, 64);
}

/* TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_SeventeenBitsInATile)
{
    joinsOneTilePlane(&tiffcrop_combineSeparateTileSamples24bits, 17, 64);
}

/* A wrapped count of the shift of the mask in the routine for 2 bytes.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_FourteenBitsInAStrip)
{
    joinsOnePlane(&tiffcrop_combineSeparateSamples16bits, 14, 8);
}

/* TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_FourteenBitsInATile)
{
    joinsOneTilePlane(&tiffcrop_combineSeparateTileSamples16bits, 14, 8);
}

/* The same in the routine for 4 bytes.  Eight samples of 63 bits are 63
 * bytes.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_SixtyThreeBitsInAStrip)
{
    Bytes plane = padded(Bytes(63, 0x5A), 8);
    std::array<uint8_t *, 1> in{plane.data()};
    Bytes out(63, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateSamples32bits(in.data(), out.data(), 8, 1,
                                                    1, 63, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, Bytes(63, 0x5A));
}

/* TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_FiftyNineBitsInATile)
{
    Bytes plane = padded(Bytes(59, 0x5A), 8);
    std::array<uint8_t *, 1> in{plane.data()};
    Bytes out(59, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateTileSamples32bits(
                  in.data(), out.data(), 8, 1, 8, 8, 1, 59, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, Bytes(59, 0x5A));
}

/* TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropCombineDeep, DISABLED_ThirtySevenBitsInATile)
{
    Bytes plane = padded(Bytes(296, 0x5A), 8);
    std::array<uint8_t *, 1> in{plane.data()};
    Bytes out(296, kUnwritten);
    ASSERT_EQ(tiffcrop_combineSeparateTileSamples32bits(
                  in.data(), out.data(), 64, 1, 64, 64, 1, 37, nullptr, 0, 0),
              0);
    EXPECT_EQ(out, Bytes(296, 0x5A));
}

} // namespace
