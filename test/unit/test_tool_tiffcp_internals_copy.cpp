/*
 * In-process tests of copy.c of tiffcp: the choice of copy routine, and each
 * routine run on a small image, with the decoded output compared sample by
 * sample.  The routines are static, so each is reached through
 * tiffcp_pickCopyFunc().  See test_tool_tiffcp_internals.cpp.
 */

#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::contains;
using tcptest::Layout;
using tcptest::makePixels;
using tcptest::MemoryTiff;
using tcptest::Pixels;
using tcptest::strips;
using tcptest::TiffcpState;
using tcptest::tiles;

namespace
{

constexpr uint16_t kContig = PLANARCONFIG_CONTIG;
constexpr uint16_t kSeparate = PLANARCONFIG_SEPARATE;

/* An input, an output with its tags set, and the variables of the tool as
 * tiffcp_tiffcp() would leave them for that output. */
class CopyFixture : public TiffcpState
{
  protected:
    void TearDown() override
    {
        closeAll();
        TiffcpState::TearDown();
    }

    void closeAll()
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
            in_ = nullptr;
        }
        if (out_ != nullptr)
        {
            TIFFClose(out_);
            out_ = nullptr;
        }
    }

    void open(const Pixels &source, const Layout &from, const Layout &to)
    {
        closeAll();
        tcptest::makeFile(inFile_, source, from);
        in_ = inFile_.open("r");
        ASSERT_NE(in_, nullptr);
        out_ = outFile_.open("w");
        ASSERT_NE(out_, nullptr);
        tcptest::setTags(out_, source, to);
        tiffcp_config = to.planar;
        tiffcp_rowsperstrip = to.tiled() ? 0 : to.rowsPerStrip;
        tiffcp_tilewidth = to.tileWidth;
        tiffcp_tilelength = to.tileLength;
        source_ = source;
    }

    copyFunc pick()
    {
        return tiffcp_pickCopyFunc(in_, out_, source_.bps, source_.spp);
    }

    /* Choose and run the routine; returns its result. */
    int copy()
    {
        const copyFunc routine = pick();
        if (routine == nullptr)
        {
            ADD_FAILURE() << "no routine";
            return 0;
        }
        return routine(in_, out_, source_.length, source_.width, source_.spp);
    }

    /* Finish the output and decode it. */
    Pixels output()
    {
        Pixels got;
        EXPECT_EQ(TIFFWriteDirectory(out_), 1);
        TIFFClose(out_);
        out_ = nullptr;
        tcptest::readFile(outFile_, got);
        return got;
    }

    /* Copy @p source between the two layouts and expect the same samples. */
    void expectCopy(const Pixels &source, const Layout &from, const Layout &to)
    {
        ASSERT_NO_FATAL_FAILURE(open(source, from, to));
        errors().clear();
        ASSERT_EQ(copy(), 1)
            << (errors().empty() ? std::string() : errors().front());
        const Pixels got = output();
        EXPECT_TRUE(got == source);
    }

    MemoryTiff inFile_;
    MemoryTiff outFile_;
    TIFF *in_ = nullptr;
    TIFF *out_ = nullptr;
    Pixels source_;
};

using TiffcpInternalsCopy = CopyFixture;

/* The four ways of holding an image; the input ones differ from the output
 * ones in rows per strip and tile size. */
struct Named
{
    const char *name;
    Layout layout;
};

std::vector<Named> inputLayouts()
{
    return {{"contig strips", strips(kContig, 4)},
            {"separate strips", strips(kSeparate, 4)},
            {"contig tiles", tiles(kContig, 16, 16)},
            {"separate tiles", tiles(kSeparate, 16, 16)}};
}

std::vector<Named> outputLayouts()
{
    return {{"contig strips", strips(kContig, 6)},
            {"separate strips", strips(kSeparate, 6)},
            {"contig tiles", tiles(kContig, 32, 16)},
            {"separate tiles", tiles(kSeparate, 32, 16)}};
}

/* 37 x 19: an odd width, and partial tiles at both edges. */
TEST_F(TiffcpInternalsCopy, EveryLayoutToEveryLayout)
{
    const Pixels source = makePixels(37, 19, 8, 3);
    for (const Named &from : inputLayouts())
    {
        for (const Named &to : outputLayouts())
        {
            SCOPED_TRACE(std::string(from.name) + " to " + to.name);
            expectCopy(source, from.layout, to.layout);
        }
    }
}

/* The same chunks on both sides ("bychunk"). */
TEST_F(TiffcpInternalsCopy, MatchingChunks)
{
    const Pixels source = makePixels(32, 19, 8, 3);
    for (const uint16_t planar : {kContig, kSeparate})
    {
        SCOPED_TRACE(planar);
        expectCopy(source, strips(planar, 6), strips(planar, 6));
        expectCopy(source, tiles(planar, 16, 16), tiles(planar, 16, 16));
        /* Strips of one row group to tiles as wide as the image. */
        expectCopy(source, strips(planar, 16), tiles(planar, 32, 16));
        expectCopy(source, tiles(planar, 32, 16), strips(planar, 16));
    }
}

TEST_F(TiffcpInternalsCopy, TheTableHasARoutineForEveryCombination)
{
    const Pixels source = makePixels(32, 19, 8, 3);
    std::set<copyFunc> routines;
    for (const Named &from : inputLayouts())
    {
        for (const Named &to : outputLayouts())
        {
            SCOPED_TRACE(std::string(from.name) + " to " + to.name);
            ASSERT_NO_FATAL_FAILURE(open(source, from.layout, to.layout));
            const copyFunc routine = pick();
            ASSERT_NE(routine, nullptr);
            routines.insert(routine);
        }
    }
    EXPECT_EQ(routines.size(), 16u);

    /* Contiguous strips to contiguous strips has two more: decoded strips
     * when the rows per strip agree, and a biased copy. */
    ASSERT_NO_FATAL_FAILURE(
        open(source, strips(kContig, 6), strips(kContig, 6)));
    routines.insert(pick());
    EXPECT_EQ(routines.size(), 17u);

    /* Any handle will do: the choice only tests for NULL. */
    tiffcp_bias = in_;
    routines.insert(pick());
    EXPECT_EQ(routines.size(), 18u);
    tiffcp_bias = nullptr;
}

/* Depths of whole bytes and of bits, where the planes are not changed. */
TEST_F(TiffcpInternalsCopy, OtherDepthsInTheSamePlanarConfiguration)
{
    const Pixels samples[] = {
        makePixels(37, 19, 16, 1), makePixels(37, 19, 16, 3),
        makePixels(37, 19, 32, 1), makePixels(37, 19, 32, 3),
        makePixels(37, 19, 1, 1),  makePixels(37, 19, 4, 1),
    };
    for (const Pixels &source : samples)
    {
        for (const uint16_t planar : {kContig, kSeparate})
        {
            SCOPED_TRACE("bps " + std::to_string(source.bps) + " spp " +
                         std::to_string(source.spp) + " planar " +
                         std::to_string(planar));
            expectCopy(source, strips(planar, 4), strips(planar, 6));
            expectCopy(source, strips(planar, 6), strips(planar, 6));
            if (planar == kSeparate && source.bps < 8)
            {
                continue; /* see SeparateSubByteImagesCannotBeRearranged */
            }
            expectCopy(source, strips(planar, 4), tiles(planar, 16, 16));
            expectCopy(source, tiles(planar, 16, 16), strips(planar, 6));
            expectCopy(source, tiles(planar, 16, 16), tiles(planar, 32, 16));
        }
    }
}

/* See issue #1323.  With separate planes,
 * an image of fewer than 8 bits cannot be written from a buffer, that is to
 * or from tiles, although a single sample per pixel needs no rearranging. */
TEST_F(TiffcpInternalsCopy, SeparateSubByteImagesCannotBeRearranged)
{
    for (const uint16_t bps : {uint16_t{1}, uint16_t{4}})
    {
        SCOPED_TRACE(bps);
        const Pixels source = makePixels(37, 19, bps, 1);
        const std::pair<Layout, Layout> cases[] = {
            {strips(kSeparate, 4), tiles(kSeparate, 16, 16)},
            {tiles(kSeparate, 16, 16), strips(kSeparate, 6)},
            {tiles(kSeparate, 16, 16), tiles(kSeparate, 32, 16)},
        };
        for (const auto &c : cases)
        {
            ASSERT_NO_FATAL_FAILURE(open(source, c.first, c.second));
            errors().clear();
            EXPECT_EQ(copy(), 0);
            ASSERT_EQ(errors().size(), 1u);
            EXPECT_TRUE(contains(errors()[0],
                                 "Error, cannot handle BitsPerSample that is "
                                 "not a multiple of 8"))
                << errors()[0];
        }
    }
}

/* Several sub-byte samples in a pixel, packed in contiguous rows. */
TEST_F(TiffcpInternalsCopy, SubByteSamplesInContiguousPixels)
{
    const Pixels source = makePixels(37, 19, 4, 3);
    expectCopy(source, strips(kContig, 4), strips(kContig, 6));
    expectCopy(source, strips(kContig, 6), strips(kContig, 6));
    expectCopy(source, strips(kContig, 4), tiles(kContig, 16, 16));
    expectCopy(source, tiles(kContig, 16, 16), strips(kContig, 6));
    expectCopy(source, tiles(kContig, 16, 16), tiles(kContig, 32, 16));
}

/* One sample per pixel is the same in both planar configurations, at any
 * depth which the routine chosen accepts. */
TEST_F(TiffcpInternalsCopy, OneSampleBetweenPlanarConfigurations)
{
    for (const uint16_t bps : {uint16_t{8}, uint16_t{16}})
    {
        SCOPED_TRACE(bps);
        const Pixels source = makePixels(37, 19, bps, 1);
        expectCopy(source, strips(kSeparate, 4), tiles(kContig, 16, 16));
        expectCopy(source, strips(kContig, 4), tiles(kSeparate, 16, 16));
        expectCopy(source, tiles(kSeparate, 16, 16), strips(kContig, 6));
        expectCopy(source, tiles(kContig, 16, 16), strips(kSeparate, 6));
    }
}

TEST_F(TiffcpInternalsCopy, DifferentPlanarConfigurationNeedsEightBits)
{
    const Pixels source = makePixels(8, 6, 16, 3);
    ASSERT_NO_FATAL_FAILURE(open(source, strips(kContig), strips(kSeparate)));
    testing::internal::CaptureStderr();
    EXPECT_EQ(pick(), nullptr);
    EXPECT_EQ(testing::internal::GetCapturedStderr(),
              std::string(TIFFFileName(in_)) +
                  ": Cannot handle different planar configuration w/ "
                  "bits/sample != 8\n");
}

/* See issue #1323.  A single sample of
 * 16 bits is accepted by the choice of routine, but the routine for strips
 * of different planar configurations then refuses it. */
TEST_F(TiffcpInternalsCopy, ScanlineRoutinesBetweenPlanesNeedEightBits)
{
    const Pixels source = makePixels(8, 6, 16, 1);
    ASSERT_NO_FATAL_FAILURE(open(source, strips(kContig), strips(kSeparate)));
    EXPECT_EQ(copy(), 0);
    ASSERT_NO_FATAL_FAILURE(open(source, strips(kSeparate), strips(kContig)));
    EXPECT_EQ(copy(), 0);
    ASSERT_EQ(errors().size(), 2u);
    EXPECT_TRUE(contains(errors()[0],
                         "Error, can only handle BitsPerSample=8 in "
                         "cpContig2SeparateByRow"))
        << errors()[0];
    EXPECT_TRUE(contains(errors()[1],
                         "Error, can only handle BitsPerSample=8 in "
                         "cpSeparate2ContigByRow"))
        << errors()[1];
}

/* A planar configuration which is neither of the two cannot be chosen. */
TEST_F(TiffcpInternalsCopy, AnUnknownConfigurationHasNoRoutine)
{
    const Pixels source = makePixels(8, 6, 8, 1);
    ASSERT_NO_FATAL_FAILURE(open(source, strips(), strips()));
    tiffcp_config = 3;
    testing::internal::CaptureStderr();
    EXPECT_EQ(pick(), nullptr);
    EXPECT_EQ(testing::internal::GetCapturedStderr(),
              "tiffcp: " + std::string(TIFFFileName(in_)) +
                  ": Don't know how to copy/convert image.\n");
}

/* -------------------------------------------------------------------- */
/* Read and write failures                                               */

struct FailureCase
{
    const char *name;
    Layout from;
    Layout to;
    const char *readError;
    const char *writeError;
};

std::vector<FailureCase> failureCases()
{
    const Layout cs = strips(kContig, 4);
    const Layout ss = strips(kSeparate, 4);
    const Layout cs6 = strips(kContig, 6);
    const Layout ss6 = strips(kSeparate, 6);
    const Layout ct = tiles(kContig);
    const Layout st = tiles(kSeparate);
    const Layout ct2 = tiles(kContig, 32, 16);
    const Layout st2 = tiles(kSeparate, 32, 16);
    const char *const line = "can't read scanline";
    const char *const strip = "can't read strip";
    const char *const tile = "can't read tile";
    const char *const wline = "can't write scanline";
    const char *const wstrip = "can't write strip";
    const char *const wtile = "can't write tile";
    return {
        {"ContigByRow", cs, cs6, line, wline},
        {"DecodedStrips", cs, cs, strip, wstrip},
        {"SeparateByRow", ss, ss6, line, wline},
        {"ContigToSeparateByRow", cs, ss6, line, wline},
        {"SeparateToContigByRow", ss, cs6, line, wline},
        {"ContigStripsToContigTiles", cs, ct, line, wtile},
        {"ContigStripsToSeparateTiles", cs, st, line, wtile},
        {"SeparateStripsToContigTiles", ss, ct, line, wtile},
        {"SeparateStripsToSeparateTiles", ss, st, line, wtile},
        {"ContigTilesToContigTiles", ct, ct2, tile, wtile},
        {"ContigTilesToSeparateTiles", ct, st2, tile, wtile},
        {"SeparateTilesToContigTiles", st, ct2, tile, wtile},
        {"SeparateTilesToSeparateTiles", st, st2, tile, wtile},
        {"ContigTilesToContigStrips", ct, cs6, tile, wstrip},
        {"ContigTilesToSeparateStrips", ct, ss6, tile, wstrip},
        {"SeparateTilesToContigStrips", st, cs6, tile, wstrip},
        {"SeparateTilesToSeparateStrips", st, ss6, tile, wstrip},
    };
}

TEST_F(TiffcpInternalsCopy, AReadFailureStopsEveryRoutine)
{
    const Pixels source = makePixels(37, 19, 8, 3);
    for (const FailureCase &c : failureCases())
    {
        SCOPED_TRACE(c.name);
        ASSERT_NO_FATAL_FAILURE(open(source, c.from, c.to));
        errors().clear();
        inFile_.failReadsAfter(0);
        EXPECT_EQ(copy(), 0);
        EXPECT_TRUE(tcptest::anyContains(errors(), c.readError))
            << (errors().empty() ? std::string() : errors().back());
        inFile_.resetFaults();
    }
}

/* With -i, the copy goes on and succeeds. */
TEST_F(TiffcpInternalsCopy, AReadFailureIsIgnoredOnRequest)
{
    const Pixels source = makePixels(37, 19, 8, 3);
    for (const FailureCase &c : failureCases())
    {
        SCOPED_TRACE(c.name);
        ASSERT_NO_FATAL_FAILURE(open(source, c.from, c.to));
        errors().clear();
        tiffcp_ignore = 1;
        inFile_.failReadsAfter(0);
        EXPECT_EQ(copy(), 1);
        EXPECT_FALSE(errors().empty()); /* the library's own messages */
        EXPECT_FALSE(tcptest::anyContains(errors(), c.readError));
        inFile_.resetFaults();
    }
}

TEST_F(TiffcpInternalsCopy, AWriteFailureStopsEveryRoutine)
{
    const Pixels source = makePixels(37, 19, 8, 3);
    for (const FailureCase &c : failureCases())
    {
        SCOPED_TRACE(c.name);
        ASSERT_NO_FATAL_FAILURE(open(source, c.from, c.to));
        errors().clear();
        outFile_.failWritesAfter(0);
        EXPECT_EQ(copy(), 0);
        EXPECT_TRUE(tcptest::anyContains(errors(), c.writeError))
            << (errors().empty() ? std::string() : errors().back());
        outFile_.resetFaults();
    }
}

/* With -i, what cannot be read is written as zeroes, which the library
 * leaves in the buffer of a failed read: here all but the first strip, both
 * for a copy by row and for one through a buffer of the whole image. */
TEST_F(TiffcpInternalsCopy, IgnoredRowsAreZero)
{
    const Pixels source = makePixels(16, 32, 8, 1);
    for (const Layout &to : {strips(kContig, 6), tiles(kContig, 16, 16)})
    {
        SCOPED_TRACE(to.tiled());
        ASSERT_NO_FATAL_FAILURE(open(source, strips(kContig, 4), to));
        tiffcp_ignore = 1;
        /* A library which defers loading the strile arrays would otherwise
         * load them with the first read counted here. */
        (void)TIFFGetStrileByteCount(in_, 0);
        inFile_.failReadsAfter(1);
        ASSERT_EQ(copy(), 1);
        inFile_.resetFaults();
        const Pixels got = output();
        ASSERT_EQ(got.samples.size(), source.samples.size());
        for (uint32_t y = 0; y < 32; y++)
        {
            for (uint32_t x = 0; x < 16; x++)
            {
                ASSERT_EQ(got.at(x, y, 0), y < 4 ? source.at(x, y, 0) : 0u)
                    << x << "," << y;
            }
        }
    }
}

/* The first allocation of each routine can be refused.  A limit of one byte
 * stops there, so the later ones are not reached here; those of the
 * buffered routines, after the image buffer, are refused in
 * TiffcpInternalsBuffer.TheirOwnBuffersAreLimited. */
TEST_F(TiffcpInternalsCopy, TheFirstAllocationIsLimited)
{
    const Pixels source = makePixels(37, 19, 8, 3);
    for (const FailureCase &c : failureCases())
    {
        SCOPED_TRACE(c.name);
        ASSERT_NO_FATAL_FAILURE(open(source, c.from, c.to));
        errors().clear();
        tiffcp_maxMalloc = 1;
        testing::internal::CaptureStderr();
        EXPECT_EQ(copy(), 0);
        EXPECT_TRUE(contains(testing::internal::GetCapturedStderr(),
                             "MemoryLimitError"));
        tiffcp_maxMalloc = 0;
    }
}

/* -------------------------------------------------------------------- */
/* The biased copy (-b)                                                  */

class TiffcpInternalsBias : public CopyFixture
{
  protected:
    /* Make @p bias the bias image, in strips of the input's size. */
    void setBias(const Pixels &bias)
    {
        tcptest::makeFile(biasFile_, bias, strips(kContig, 6));
        tiffcp_bias = biasFile_.open("r");
        ASSERT_NE(tiffcp_bias, nullptr);
    }

    void TearDown() override
    {
        if (tiffcp_bias != nullptr)
        {
            TIFFClose(tiffcp_bias);
            tiffcp_bias = nullptr;
        }
        CopyFixture::TearDown();
    }

    MemoryTiff biasFile_;
};

TEST_F(TiffcpInternalsBias, SubtractsAndStopsAtZero)
{
    for (const uint16_t bps : {uint16_t{8}, uint16_t{16}, uint16_t{32}})
    {
        SCOPED_TRACE(bps);
        const Pixels source = makePixels(37, 19, bps, 1);
        const Pixels bias = makePixels(37, 19, bps, 1, 5);
        if (tiffcp_bias != nullptr)
        {
            TIFFClose(tiffcp_bias);
            tiffcp_bias = nullptr;
        }
        ASSERT_NO_FATAL_FAILURE(setBias(bias));
        ASSERT_NO_FATAL_FAILURE(
            open(source, strips(kContig, 6), strips(kContig, 6)));
        ASSERT_EQ(copy(), 1);
        const Pixels got = output();
        ASSERT_EQ(got.samples.size(), source.samples.size());
        size_t clipped = 0;
        for (size_t i = 0; i < source.samples.size(); i++)
        {
            const uint32_t a = source.samples[i];
            const uint32_t b = bias.samples[i];
            clipped += a < b ? 1 : 0;
            ASSERT_EQ(got.samples[i], a > b ? a - b : 0) << i;
        }
        EXPECT_GT(clipped, 0u);
        /* The bias image is left ready for the next input. */
        EXPECT_EQ(TIFFCurrentDirectory(tiffcp_bias), 0u);
    }
}

TEST_F(TiffcpInternalsBias, Refusals)
{
    ASSERT_NO_FATAL_FAILURE(setBias(makePixels(8, 6, 8, 1)));

    /* A different size. */
    ASSERT_NO_FATAL_FAILURE(
        open(makePixels(8, 7, 8, 1), strips(), strips(kContig, 5)));
    EXPECT_EQ(copy(), 0);
    ASSERT_NO_FATAL_FAILURE(
        open(makePixels(9, 6, 8, 1), strips(), strips(kContig, 5)));
    EXPECT_EQ(copy(), 0);
    ASSERT_EQ(errors().size(), 2u);
    EXPECT_TRUE(contains(errors()[0], "is not the same size as"));
    EXPECT_TRUE(contains(errors()[1], "is not the same size as"));

    /* More than one sample. */
    errors().clear();
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 8, 3), strips(), strips()));
    EXPECT_EQ(copy(), 0);
    ASSERT_EQ(errors().size(), 1u);
    EXPECT_TRUE(contains(errors()[0], "as it has >1 Sample/Pixel"));

    /* A depth which cannot be subtracted, with scanlines of the same size
     * as the bias image's. */
    errors().clear();
    ASSERT_NO_FATAL_FAILURE(open(makePixels(8, 6, 1, 1), strips(), strips()));
    TIFFClose(tiffcp_bias);
    tiffcp_bias = nullptr;
    ASSERT_NO_FATAL_FAILURE(setBias(makePixels(8, 6, 1, 1)));
    EXPECT_EQ(copy(), 0);
    ASSERT_EQ(errors().size(), 1u);
    EXPECT_TRUE(contains(errors()[0], "No support for biasing 1 bit pixels"))
        << errors()[0];
}

TEST_F(TiffcpInternalsBias, NotWithTiles)
{
    ASSERT_NO_FATAL_FAILURE(setBias(makePixels(16, 16, 8, 1)));
    ASSERT_NO_FATAL_FAILURE(open(makePixels(16, 16, 8, 1), strips(), tiles()));
    testing::internal::CaptureStderr();
    EXPECT_EQ(pick(), nullptr);
    EXPECT_EQ(testing::internal::GetCapturedStderr(),
              std::string(TIFFFileName(in_)) +
                  ": Cannot handle tiled configuration w/bias image\n");
}

TEST_F(TiffcpInternalsBias, Failures)
{
    const Pixels source = makePixels(8, 12, 8, 1);
    ASSERT_NO_FATAL_FAILURE(setBias(makePixels(8, 12, 8, 1, 5)));
    const Layout layout = strips(kContig, 6);

    ASSERT_NO_FATAL_FAILURE(open(source, layout, layout));
    inFile_.failReadsAfter(0);
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(tcptest::anyContains(errors(), "can't read scanline 0"));
    inFile_.resetFaults();

    errors().clear();
    ASSERT_NO_FATAL_FAILURE(open(source, layout, layout));
    TIFFSetDirectory(tiffcp_bias, 0);
    biasFile_.failReadsAfter(0);
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(tcptest::anyContains(errors(), "can't read biased scanline 0"));
    biasFile_.resetFaults();

    errors().clear();
    ASSERT_NO_FATAL_FAILURE(open(source, layout, layout));
    TIFFSetDirectory(tiffcp_bias, 0);
    outFile_.failWritesAfter(0);
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(tcptest::anyContains(errors(), "can't write scanline"));
    outFile_.resetFaults();

    /* With -i, both kinds of read failure are passed over. */
    tiffcp_ignore = 1;
    ASSERT_NO_FATAL_FAILURE(open(source, layout, layout));
    TIFFSetDirectory(tiffcp_bias, 0);
    inFile_.failReadsAfter(0);
    biasFile_.failReadsAfter(0);
    EXPECT_EQ(copy(), 1);
    inFile_.resetFaults();
    biasFile_.resetFaults();

    /* The first of the two scanline buffers is refused; they are of one
     * size, so no limit refuses only the second. */
    tiffcp_maxMalloc = 1;
    ASSERT_NO_FATAL_FAILURE(open(source, layout, layout));
    testing::internal::CaptureStderr();
    EXPECT_EQ(copy(), 0);
    EXPECT_TRUE(
        contains(testing::internal::GetCapturedStderr(), "MemoryLimitError"));
}

} // namespace
