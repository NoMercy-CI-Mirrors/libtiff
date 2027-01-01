/*
 * In-process tests of tools/tiffcrop/extract.c, the routines which take
 * samples out of interleaved rows.  Each of the routines for 1, 2, 3 and 4
 * bytes and for whole bytes is called for the depths which the tool gives it,
 * and the pixels of its rows cross byte boundaries wherever the depth allows.
 * See tiffcrop_internals.h.
 */

#include "tiffcrop_internals.h"

#include <cstdio>

using namespace tiffcropinternals;

namespace
{

/* One dump_opts which writes no dump. */
dump_opts noDump()
{
    dump_opts dump = {};
    tiffcrop_initDumpOptions(&dump);
    return dump;
}

/*
 * tiffcrop_extractContigSamplesToBuffer() and ...ToTileBuffer() choose the
 * routine from the depth and the samples of a pixel: the one for bytes when
 * the depth is a multiple of 8, else the one for 1, 2, 3 or 4 bytes.
 */
class TiffcropExtract : public TiffcropState,
                        public ::testing::WithParamInterface<Depth>
{
};

TEST_P(TiffcropExtract, TakesOneSampleOfEachPixelOfAStrip)
{
    const Depth depth = GetParam();
    /* 35 pixels, so that most rows of fewer than 8 bits a sample end within
     * a byte. */
    const Raster image = pattern(35, 3, depth.spp, depth.bits);
    Bytes in = padded(packedWithPadding(image));
    for (const uint16_t sample :
         {uint16_t{0}, static_cast<uint16_t>(depth.spp - 1)})
    {
        const Bytes expected = packed(channels(image, sample, 1, 0, 35));
        Bytes out(expected.size(), kUnwritten);
        dump_opts dump = noDump();
        ASSERT_EQ(tiffcrop_extractContigSamplesToBuffer(
                      out.data(), in.data(), 3, 35, sample, depth.spp,
                      depth.bits, &dump),
                  0);
        EXPECT_EQ(out, expected) << "sample " << sample;
    }
    EXPECT_EQ(errorCount(), 0U);
}

TEST_P(TiffcropExtract, TakesSamplesIntoATileBuffer)
{
    const Depth depth = GetParam();
    const uint16_t count = depth.spp >= 3 ? 2 : depth.spp;
    const uint16_t sample = depth.spp >= 3 ? 1 : 0;
    /* 13 columns in a tile of 16, of an image wider than them and of one
     * which they fill, whose padding bits then follow the last sample. */
    for (const uint32_t imageWidth : {20U, 13U})
    {
        const Raster image = pattern(imageWidth, 3, depth.spp, depth.bits);
        Bytes in = padded(packedWithPadding(image));
        const Bytes rows = packed(channels(image, sample, count, 0, 13));
        const size_t used = toolsamples::rowBytes(13, count, depth.bits);
        const size_t stride = toolsamples::rowBytes(16, count, depth.bits);
        Bytes expected(stride * 3, kUnwritten);
        for (size_t row = 0; row < 3; row++)
        {
            std::copy_n(
                rows.begin() + static_cast<std::ptrdiff_t>(row * used), used,
                expected.begin() + static_cast<std::ptrdiff_t>(row * stride));
        }
        Bytes out(expected.size(), kUnwritten);
        dump_opts dump = noDump();
        ASSERT_EQ(tiffcrop_extractContigSamplesToTileBuffer(
                      out.data(), in.data(), 3, 13, imageWidth, 16, sample,
                      count, depth.spp, depth.bits, &dump),
                  0);
        EXPECT_EQ(out, expected) << "image " << imageWidth << " wide";
    }
    EXPECT_EQ(errorCount(), 0U);
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropExtract,
                         ::testing::Values(
                             /* The routine for 1 byte: 1 bit. */
                             Depth{1, 1}, Depth{1, 8},
                             /* The routine for 2 bytes. */
                             Depth{2, 4}, Depth{3, 2}, Depth{4, 2}, Depth{5, 1},
                             Depth{7, 1},
                             /* The routine for 3 bytes. */
                             Depth{2, 5}, Depth{4, 3}, Depth{7, 3}, Depth{9, 1},
                             Depth{12, 1}, Depth{15, 1},
                             /* The routine for 4 bytes. */
                             Depth{10, 2}, Depth{12, 3}, Depth{17, 1},
                             Depth{23, 3}, Depth{25, 1}, Depth{31, 2},
                             /* The routine for whole bytes. */
                             Depth{8, 3}, Depth{16, 2}, Depth{24, 2},
                             Depth{32, 3}),
                         depthName);

/* The routines of the Shifted family, which append to bits already in the
 * buffer. */
using Shifted = int (*)(uint8_t *, uint8_t *, uint32_t, tsample_t, uint16_t,
                        uint16_t, tsample_t, uint32_t, uint32_t, int);

struct ShiftedRoutine
{
    const char *name;
    Shifted call;
    /* Two depths which the routine handles; the first routine has one. */
    uint16_t lowBits;
    uint16_t highBits;
};

void PrintTo(const ShiftedRoutine &routine, std::ostream *out)
{
    *out << routine.name;
}

class TiffcropExtractShifted
    : public TiffcropState,
      public ::testing::WithParamInterface<ShiftedRoutine>
{
  protected:
    /* The first of these routines ORs whole bytes into the buffer, which the
     * tool therefore zeroes; the others replace them. */
    bool ors() const
    {
        return GetParam().call == &tiffcrop_extractContigSamplesShifted8bits;
    }
};

TEST_P(TiffcropExtractShifted, AppendsColumnsAfterTheBitsAlreadyThere)
{
    const ShiftedRoutine routine = GetParam();
    std::vector<uint16_t> depths(routine.lowBits == routine.highBits ? 1 : 2,
                                 routine.lowBits);
    depths.back() = routine.highBits;
    for (const uint16_t bits : depths)
    {
        const Raster image = pattern(11, 1, 3, bits);
        Bytes in = padded(packedWithPadding(image));
        /* From column 2 to the end of the row, where the padding bits follow
         * the last sample taken, and to column 10: 8 columns of two samples
         * end on a byte when nothing is before them. */
        for (const uint32_t end : {11U, 10U})
        {
            /* Two samples of each pixel from the second. */
            const Raster taken = channels(image, 1, 2, 2, end);
            const size_t count = size_t{end - 2} * 2 * bits;
            for (const int shift : {0, 3, 7})
            {
                const uint8_t head = 0xB5;
                const uint8_t kept =
                    static_cast<uint8_t>(head & (0xFF00 >> shift));
                const Bytes expected = appended(
                    head, static_cast<unsigned>(shift), packed(taken), count);
                Bytes out(expected.size(), ors() ? uint8_t{0} : kUnwritten);
                out[0] = ors() ? kept : head;
                ASSERT_EQ(routine.call(in.data(), out.data(), 11, 1, 3, bits, 2,
                                       2, end, shift),
                          0);
                EXPECT_EQ(out, expected) << bits << " bits, to column " << end
                                         << ", shift " << shift;
            }
        }
    }
    EXPECT_EQ(errorCount(), 0U);
}

/* A start after the end and an end after the last column or of 0 are
 * reported and replaced.  The number of columns first asked for is kept, so
 * an end of 0 copies none. */
TEST_P(TiffcropExtractShifted, ReplacesColumnsOutsideTheRow)
{
    const ShiftedRoutine routine = GetParam();
    const uint16_t bits = routine.lowBits;
    const Raster image = pattern(8, 1, 1, bits);
    Bytes in = padded(packed(image));
    const std::string module =
        std::string("extractContigSamplesShifted") + routine.name;

    const Bytes whole = packed(image);
    Bytes out(whole.size(), 0);
    ASSERT_EQ(routine.call(in.data(), out.data(), 8, 0, 1, bits, 1, 0, 9, 0),
              0);
    EXPECT_EQ(out, whole);
    EXPECT_TRUE(reported(module, "Invalid end column value 9 ignored"));

    out.assign(whole.size(), kUnwritten);
    ASSERT_EQ(routine.call(in.data(), out.data(), 8, 0, 1, bits, 1, 0, 0, 0),
              0);
    EXPECT_EQ(out, Bytes(whole.size(), kUnwritten));
    EXPECT_TRUE(reported(module, "Invalid end column value 0 ignored"));

    /* From 5 to 3 takes the first two columns. */
    const Bytes two = packed(channels(image, 0, 1, 0, 2));
    out.assign(two.size(), 0);
    ASSERT_EQ(routine.call(in.data(), out.data(), 8, 0, 1, bits, 1, 5, 3, 0),
              0);
    EXPECT_EQ(out, two);
    EXPECT_TRUE(reported(module, "Invalid start column value 5 ignored"));
}

TEST_P(TiffcropExtractShifted, RefusesMissingBuffersAndOffsetsPast32Bits)
{
    const ShiftedRoutine routine = GetParam();
    const std::string name =
        std::string("extractContigSamplesShifted") + routine.name;
    Bytes buffer(8);
    EXPECT_EQ(routine.call(nullptr, buffer.data(), 8, 0, 1, 1, 1, 0, 8, 0), 1);
    EXPECT_EQ(routine.call(buffer.data(), nullptr, 8, 0, 1, 1, 1, 0, 8, 0), 1);
    EXPECT_TRUE(reported(name, "Invalid input or output buffer"));

    /* Column 0xC0000000 of 2 bits starts past bit 2^32: nothing is read. */
    EXPECT_EQ(routine.call(buffer.data(), buffer.data(), UINT32_MAX, 0, 1, 2, 1,
                           0xC0000000U, 0xC0000001U, 0),
              1);
    EXPECT_TRUE(reported(name,
                         "Integer overflow detected while calculating bit "
                         "offset"));
    /* Column 715827882 of three samples of 2 bits starts at bit 2^32 - 4,
     * and its third sample at bit 2^32. */
    tifftest::GlobalDiagnostics::errors().clear();
    EXPECT_EQ(routine.call(buffer.data(), buffer.data(), UINT32_MAX, 2, 3, 2, 1,
                           715827882U, 715827883U, 0),
              1);
    EXPECT_TRUE(reported(name,
                         "Integer overflow detected while calculating sample "
                         "bit offset"));
}

INSTANTIATE_TEST_SUITE_P(
    Routines, TiffcropExtractShifted,
    ::testing::Values(
        /* The tool gives the first routine 1 bit only. */
        ShiftedRoutine{"8bits", &tiffcrop_extractContigSamplesShifted8bits, 1,
                       1},
        ShiftedRoutine{"16bits", &tiffcrop_extractContigSamplesShifted16bits, 3,
                       7},
        ShiftedRoutine{"24bits", &tiffcrop_extractContigSamplesShifted24bits, 5,
                       13},
        ShiftedRoutine{"32bits", &tiffcrop_extractContigSamplesShifted32bits, 7,
                       31}),
    [](const ::testing::TestParamInfo<ShiftedRoutine> &info)
    { return std::string("Routine") + info.param.name; });

/* tiffcrop_extractContigSamplesBytes() takes whole samples, the whole pixel
 * with one copy. */
using TiffcropExtractBytes = TiffcropState;

TEST_F(TiffcropExtractBytes, TakesColumnsAndSamples)
{
    for (const uint16_t bits : {uint16_t{8}, uint16_t{16}, uint16_t{32}})
    {
        const Raster image = pattern(9, 1, 3, bits);
        Bytes in = padded(packed(image));
        for (const uint16_t count : {uint16_t{2}, uint16_t{3}})
        {
            const uint16_t sample = static_cast<uint16_t>(3 - count);
            const Bytes expected = packed(channels(image, sample, count, 4, 9));
            Bytes out(expected.size(), kUnwritten);
            ASSERT_EQ(tiffcrop_extractContigSamplesBytes(in.data(), out.data(),
                                                         9, sample, 3, bits,
                                                         count, 4, 9),
                      0);
            EXPECT_EQ(out, expected) << bits << " bits, count " << count;
        }
    }
    EXPECT_EQ(errorCount(), 0U);
}

TEST_F(TiffcropExtractBytes, ReplacesColumnsOutsideTheRow)
{
    const Raster image = pattern(8, 1, 1, 8);
    Bytes in = padded(packed(image));
    const char *const module = "extractContigSamplesBytes";

    Bytes out(8, kUnwritten);
    ASSERT_EQ(tiffcrop_extractContigSamplesBytes(in.data(), out.data(), 8, 0, 1,
                                                 8, 1, 0, 9),
              0);
    EXPECT_EQ(out, packed(image));
    EXPECT_TRUE(reported(module, "Invalid end column value 9 ignored"));

    /* An end of 0 leaves no column, and a row of none is refused. */
    out.assign(8, kUnwritten);
    EXPECT_EQ(tiffcrop_extractContigSamplesBytes(in.data(), out.data(), 8, 0, 1,
                                                 8, 1, 0, 0),
              1);
    EXPECT_EQ(out, Bytes(8, kUnwritten));
    EXPECT_TRUE(reported(module, "Invalid end column value 0 ignored"));

    /* From 6 to 3 takes the first three columns. */
    out.assign(3, kUnwritten);
    ASSERT_EQ(tiffcrop_extractContigSamplesBytes(in.data(), out.data(), 8, 0, 1,
                                                 8, 1, 6, 3),
              0);
    EXPECT_EQ(out, packed(channels(image, 0, 1, 0, 3)));
    EXPECT_TRUE(reported(module, "Invalid start column value 6 ignored"));
}

TEST_F(TiffcropExtractBytes, RefusesWhatItCannotCopy)
{
    Bytes buffer(8);
    EXPECT_EQ(tiffcrop_extractContigSamplesBytes(nullptr, buffer.data(), 8, 0,
                                                 1, 8, 1, 0, 8),
              1);
    EXPECT_EQ(tiffcrop_extractContigSamplesBytes(buffer.data(), nullptr, 8, 0,
                                                 1, 8, 1, 0, 8),
              1);
    EXPECT_TRUE(reported("extractContigSamplesBytes",
                         "Invalid input or output buffer"));
    /* A row of no samples. */
    EXPECT_EQ(tiffcrop_extractContigSamplesBytes(buffer.data(), buffer.data(),
                                                 8, 0, 1, 8, 0, 0, 8),
              1);
    EXPECT_TRUE(reported("extractContigSamplesBytes",
                         "Integer overflow detected while calculating row "
                         "size"));
    /* Column 0xC0000000 of 16 bits starts past bit 2^32, as one copy and
     * sample by sample: nothing is read. */
    for (const uint16_t spp : {uint16_t{1}, uint16_t{2}})
    {
        tifftest::GlobalDiagnostics::errors().clear();
        EXPECT_EQ(tiffcrop_extractContigSamplesBytes(
                      buffer.data(), buffer.data(), UINT32_MAX, 0, spp, 16, 1,
                      0xC0000000U, 0xC0000001U),
                  1);
        EXPECT_TRUE(reported("extractContigSamplesBytes",
                             "Integer overflow detected while calculating"));
    }
}

/* The two functions which fill a strip or a tile refuse rows of no size and
 * depths above 40 bits, without touching a buffer. */
using TiffcropExtractRefused = TiffcropState;

TEST_F(TiffcropExtractRefused, StripAndTileBuffers)
{
    Bytes buffer(64);
    dump_opts dump = noDump();
    const auto strip = [&](uint32_t cols, uint16_t spp, uint16_t bits)
    {
        tifftest::GlobalDiagnostics::errors().clear();
        return tiffcrop_extractContigSamplesToBuffer(
            buffer.data(), buffer.data(), 1, cols, 0, spp, bits, &dump);
    };
    const auto tile = [&](uint32_t width, uint16_t spp, uint16_t bits)
    {
        tifftest::GlobalDiagnostics::errors().clear();
        return tiffcrop_extractContigSamplesToTileBuffer(
            buffer.data(), buffer.data(), 1, 1, width, 16, 0, 1, spp, bits,
            &dump);
    };

    EXPECT_EQ(strip(8, 0, 8), 1);
    EXPECT_TRUE(reported("extractContigSamplesToBuffer",
                         "Integer overflow detected while calculating row "
                         "size"));
    EXPECT_EQ(tile(8, 0, 8), 1);
    EXPECT_TRUE(reported("extractContigSamplesToTileBuffer",
                         "Integer overflow detected while calculating row "
                         "size"));
    EXPECT_EQ(strip(0, 1, 8), 1);
    EXPECT_TRUE(reported("extractContigSamplesToBuffer",
                         "Integer overflow detected while calculating row "
                         "size"));
    EXPECT_EQ(tile(0, 1, 8), 1);
    EXPECT_TRUE(reported("extractContigSamplesToTileBuffer",
                         "Integer overflow detected while calculating row "
                         "size"));
    EXPECT_EQ(strip(1, 1, 41), 1);
    EXPECT_TRUE(
        reported("extractContigSamplesToBuffer", "Unsupported bit depth: 41"));
    EXPECT_EQ(tile(1, 1, 41), 1);
    EXPECT_TRUE(reported("extractContigSamplesToTileBuffer",
                         "Unsupported bit depth: 41"));
}

/* The heading of a level 4 dump of three rows says four.
 * See issue #1324. */
TEST_F(TiffcropExtractRefused, LevelFourDumpSaysOneRowMoreThanThereIs)
{
    const Raster image = pattern(8, 3, 2, 8);
    Bytes in = padded(packed(image));
    Bytes out(24);
    dump_opts dump = noDump();
    dump.format = DUMP_TEXT;
    dump.level = 4;

    const auto headingOf = [&](const auto &call)
    {
        std::FILE *file = tifftest::openScratchFile();
        if (file == nullptr)
        {
            ADD_FAILURE() << "no scratch file";
            return std::string();
        }
        dump.outfile = file;
        EXPECT_EQ(call(), 0);
        char line[128] = {};
        EXPECT_EQ(std::fseek(file, 0, SEEK_SET), 0);
        EXPECT_NE(std::fgets(line, sizeof(line), file), nullptr);
        (void)std::fclose(file);
        return std::string(line);
    };

    EXPECT_EQ(headingOf(
                  [&]
                  {
                      return tiffcrop_extractContigSamplesToBuffer(
                          out.data(), in.data(), 3, 8, 1, 2, 8, &dump);
                  }),
              "extractContigSamplesToBuffer Sample 2, 4 rows\n");
    EXPECT_EQ(headingOf(
                  [&]
                  {
                      return tiffcrop_extractContigSamplesToTileBuffer(
                          out.data(), in.data(), 3, 8, 8, 8, 0, 1, 2, 8, &dump);
                  }),
              "extractContigSamplesToTileBuffer Sample 1, 4 rows\n");
}

/* Deeper than 32 bits, one sample to a pixel, so the samples taken are the
 * row itself. */
using TiffcropExtractDeep = TiffcropState;

/* Two samples of 39 bits, 78 bits in 10 bytes, of which the routine for 4
 * bytes loses the last: it writes 0 for the 0x58 which holds the last 6.
 * See issue #1324. */
TEST_F(TiffcropExtractDeep, ThirtyNineBitsLoseTheLastByte)
{
    const Bytes row = {0x0B, 0x30, 0x55, 0x7A, 0x9F,
                       0xC4, 0xE9, 0x0E, 0x33, 0x58};
    Bytes in = padded(row, 8);
    Bytes out(row.size(), kUnwritten);
    dump_opts dump = noDump();
    ASSERT_EQ(tiffcrop_extractContigSamplesToBuffer(out.data(), in.data(), 1, 2,
                                                    0, 1, 39, &dump),
              0);
    EXPECT_EQ(out, (Bytes{0x0B, 0x30, 0x55, 0x7A, 0x9F, 0xC4, 0xE9, 0x0E, 0x33,
                          0x00}));
    EXPECT_EQ(errorCount(), 0U);
}

/* A row of 64 samples of 34 bits, copied through the routine for 4 bytes,
 * which shifts a 64-bit value by 64 bits and more.
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropExtractDeep, DISABLED_ThirtyFourBitsOfAStrip)
{
    Bytes row(272);
    for (size_t i = 0; i < row.size(); i++)
    {
        row[i] = static_cast<uint8_t>(i * 37 + 11);
    }
    Bytes in = padded(row, 8);
    Bytes out(row.size(), kUnwritten);
    dump_opts dump = noDump();
    ASSERT_EQ(tiffcrop_extractContigSamplesToBuffer(out.data(), in.data(), 1,
                                                    64, 0, 1, 34, &dump),
              0);
    EXPECT_EQ(out, row);
}

/* The same through tiffcrop_extractContigSamplesShifted32bits().
 * TODO(maintainer): enable once issue #1324 is fixed. */
TEST_F(TiffcropExtractDeep, DISABLED_ThirtyFourBitsShifted)
{
    Bytes row(272);
    for (size_t i = 0; i < row.size(); i++)
    {
        row[i] = static_cast<uint8_t>(i * 37 + 11);
    }
    Bytes in = padded(row, 8);
    Bytes out(row.size(), 0);
    ASSERT_EQ(tiffcrop_extractContigSamplesShifted32bits(
                  in.data(), out.data(), 64, 0, 1, 34, 1, 0, 64, 0),
              0);
    EXPECT_EQ(out, row);
}

} // namespace
