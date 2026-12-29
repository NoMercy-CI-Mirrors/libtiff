/*
 * Tests of tool_samples.h, the references with which the output of the tools
 * which move samples about is compared.  The images, their packed bytes and
 * the results of the operations on them are written out here.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_samples.h"
#include "tool_scratch_file.h"

namespace
{

using toolsamples::ByteOrder;
using toolsamples::Bytes;
using toolsamples::Layout;
using toolsamples::Raster;

/* The bytes written in @p text as pairs of hexadecimal digits, spaces
 * between them. */
Bytes hex(const std::string &text)
{
    Bytes bytes((text.size() + 1) / 3);
    for (size_t i = 0; i < bytes.size(); i++)
    {
        bytes[i] = static_cast<uint8_t>(
            std::stoul(text.substr(3 * i, 2), nullptr, 16));
    }
    return bytes;
}

/* One image and its packed bytes.  The little-endian strings are given for
 * the depths which have a byte order and left null for the others. */
struct Packed
{
    Raster image;
    const char *contig; /* big-endian, or for either order */
    const char *planes;
    const char *contigLittle;
    const char *planesLittle;
};

const std::vector<Packed> &packedImages()
{
    static const std::vector<Packed> all = {
        /* rows of 10 bits */
        {{10, 2, 1, 1, {1, 0, 1, 1, 0, 0, 1, 1, 1, 0,
                        0, 1, 0, 0, 1, 1, 0, 0, 0, 1}},
         "B3 80 4C 40",
         "B3 80 4C 40",
         nullptr,
         nullptr},
        /* rows of 12 bits, and planes of 4 */
        {{2, 2, 3, 2, {3, 0, 1, 2, 1, 3, 0, 1, 2, 3, 3, 0}},
         "C6 70 1B C0",
         "E0 30 10 70 70 80",
         nullptr,
         nullptr},
        {{3, 2, 1, 4, {0xA, 0xB, 0xC, 1, 2, 3}},
         "AB C0 12 30",
         "AB C0 12 30",
         nullptr,
         nullptr},
        /* four samples: rows of 28 bits, and planes of 7 */
        {{1, 2, 4, 7, {0x7F, 0, 0x55, 0x2A, 1, 0x40, 0x7E, 0x3F}},
         "FE 02 AA A0 03 03 F3 F0",
         "FE 02 00 80 AA FC 54 7E",
         nullptr,
         nullptr},
        {{2, 2, 3, 8, {1, 2, 3, 4, 5, 6, 250, 251, 252, 253, 254, 255}},
         "01 02 03 04 05 06 FA FB FC FD FE FF",
         "01 04 FA FD 02 05 FB FE 03 06 FC FF",
         nullptr,
         nullptr},
        /* rows of 27 bits */
        {{3, 2, 1, 9, {0x1FF, 0, 0x155, 1, 0x100, 0xAB}},
         "FF 80 2A A0 00 C0 15 60",
         "FF 80 2A A0 00 C0 15 60",
         nullptr,
         nullptr},
        /* rows of 36 bits, and planes of 12 */
        {{1, 2, 3, 12, {0xABC, 0xDEF, 0x123, 1, 0x800, 0xFFF}},
         "AB CD EF 12 30 00 18 00 FF F0",
         "AB C0 00 10 DE F0 80 00 12 30 FF F0",
         nullptr,
         nullptr},
        {{2, 2, 1, 16, {0x1234, 0xABCD, 0x0001, 0xFF00}},
         "12 34 AB CD 00 01 FF 00",
         "12 34 AB CD 00 01 FF 00",
         "34 12 CD AB 01 00 00 FF",
         "34 12 CD AB 01 00 00 FF"},
        /* rows of 51 bits */
        {{3, 2, 1, 17, {0x1FFFF, 0, 0x15555, 1, 0x10000, 0xABCD}},
         "FF FF 80 00 2A AA A0 00 00 C0 00 15 79 A0",
         "FF FF 80 00 2A AA A0 00 00 C0 00 15 79 A0",
         nullptr,
         nullptr},
        {{1, 2, 3, 24, {0x123456, 0xABCDEF, 0x000102, 0xFFFFFF, 0x800000, 1}},
         "12 34 56 AB CD EF 00 01 02 FF FF FF 80 00 00 00 00 01",
         "12 34 56 FF FF FF AB CD EF 80 00 00 00 01 02 00 00 01",
         "56 34 12 EF CD AB 02 01 00 FF FF FF 00 00 80 01 00 00",
         "56 34 12 FF FF FF EF CD AB 00 00 80 02 01 00 01 00 00"},
        /* rows of 75 bits, and planes of 25 */
        {{1, 2, 3, 25, {0x1FFFFFF, 0, 0x1555555, 1, 0x1000000, 0x0ABCDEF}},
         "FF FF FF 80 00 00 2A AA AA A0 00 00 00 C0 00 00 15 79 BD E0",
         "FF FF FF 80 00 00 00 80 00 00 00 00 80 00 00 00 AA AA AA 80 "
         "55 E6 F7 80",
         nullptr,
         nullptr},
        /* rows of 78 bits, and planes of 26 */
        {{1, 2, 3, 26, {0x3FFFFFF, 0, 0x2AAAAAA, 1, 0x2000000, 0x123456}},
         "FF FF FF C0 00 00 0A AA AA A8 00 00 00 60 00 00 00 48 D1 58",
         "FF FF FF C0 00 00 00 40 00 00 00 00 80 00 00 00 AA AA AA 80 "
         "04 8D 15 80",
         nullptr,
         nullptr},
        /* rows of 93 bits */
        {{3, 2, 1, 31, {0x7FFFFFFF, 0, 0x55555555, 1, 0x40000000, 0x12345678}},
         "FF FF FF FE 00 00 00 02 AA AA AA A8 "
         "00 00 00 03 00 00 00 00 91 A2 B3 C0",
         "FF FF FF FE 00 00 00 02 AA AA AA A8 "
         "00 00 00 03 00 00 00 00 91 A2 B3 C0",
         nullptr,
         nullptr},
        {{1,
          2,
          3,
          32,
          {0x12345678, 0x9ABCDEF0, 1, 0xFFFFFFFF, 0x80000000, 0x01020304}},
         "12 34 56 78 9A BC DE F0 00 00 00 01 "
         "FF FF FF FF 80 00 00 00 01 02 03 04",
         "12 34 56 78 FF FF FF FF 9A BC DE F0 80 00 00 00 "
         "00 00 00 01 01 02 03 04",
         "78 56 34 12 F0 DE BC 9A 01 00 00 00 "
         "FF FF FF FF 00 00 00 80 04 03 02 01",
         "78 56 34 12 FF FF FF FF F0 DE BC 9A 00 00 00 80 "
         "01 00 00 00 04 03 02 01"},
    };
    return all;
}

Bytes contigOf(const Packed &p, ByteOrder order)
{
    return hex(order == ByteOrder::little && p.contigLittle != nullptr
                   ? p.contigLittle
                   : p.contig);
}

Bytes planesOf(const Packed &p, ByteOrder order)
{
    return hex(order == ByteOrder::little && p.planesLittle != nullptr
                   ? p.planesLittle
                   : p.planes);
}

const ByteOrder kOrders[] = {ByteOrder::little, ByteOrder::big};

const char *nameOf(ByteOrder order)
{
    return order == ByteOrder::big ? "big-endian" : "little-endian";
}

/* An image of values which differ from their neighbours and use the whole
 * range of @p bits bits. */
Raster patterned(uint32_t width, uint32_t length, uint16_t samples,
                 uint16_t bits)
{
    Raster image = toolsamples::blank(width, length, samples, bits);
    for (size_t i = 0; i < image.values.size(); i++)
    {
        const uint64_t spread = (uint64_t{i} + 1) * 2654435761U;
        image.values[i] =
            static_cast<uint32_t>(spread) & toolsamples::maxValue(bits);
    }
    return image;
}

const uint16_t kDepths[] = {1, 2, 4, 7, 8, 9, 12, 16, 17, 24, 25, 26, 31, 32};

const uint16_t kPlanar[] = {PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE};

} // namespace

namespace
{

class ToolSamplesPacked : public testing::TestWithParam<size_t>
{
};

} // namespace

TEST_P(ToolSamplesPacked, PacksToTheStatedBytes)
{
    const Packed &p = packedImages()[GetParam()];
    for (const ByteOrder order : kOrders)
    {
        SCOPED_TRACE(nameOf(order));
        EXPECT_EQ(toolsamples::pack(p.image, order), contigOf(p, order));
        EXPECT_EQ(toolsamples::packPlanes(p.image, order), planesOf(p, order));
    }
}

TEST_P(ToolSamplesPacked, UnpacksTheStatedBytes)
{
    const Packed &p = packedImages()[GetParam()];
    const Raster &image = p.image;
    for (const ByteOrder order : kOrders)
    {
        SCOPED_TRACE(nameOf(order));
        EXPECT_EQ(toolsamples::unpack(contigOf(p, order), image.width,
                                      image.length, image.samples, image.bits,
                                      order),
                  image);
        EXPECT_EQ(toolsamples::unpackPlanes(planesOf(p, order), image.width,
                                            image.length, image.samples,
                                            image.bits, order),
                  image);
    }
}

INSTANTIATE_TEST_SUITE_P(Depths, ToolSamplesPacked,
                         testing::Range(size_t{0}, packedImages().size()));

TEST(ToolSamplesPack, TheDepthsOfTheTableAreThoseListed)
{
    ASSERT_EQ(packedImages().size(), std::size(kDepths));
    for (size_t i = 0; i < std::size(kDepths); i++)
    {
        EXPECT_EQ(packedImages()[i].image.bits, kDepths[i]);
    }
}

TEST(ToolSamplesPack, BitsAfterTheEndOfARowAreIgnored)
{
    /* Rows of 10 bits and of 12, with the other bits of each set. */
    EXPECT_EQ(
        toolsamples::unpack(hex("B3 BF 4C 7F"), 10, 2, 1, 1, ByteOrder::big),
        (Raster{10, 2, 1, 1, {1, 0, 1, 1, 0, 0, 1, 1, 1, 0,
                              0, 1, 0, 0, 1, 1, 0, 0, 0, 1}}));
    EXPECT_EQ(toolsamples::unpack(hex("AB CF"), 1, 1, 1, 12, ByteOrder::little),
              (Raster{1, 1, 1, 12, {0xABC}}));
}

TEST(ToolSamplesPack, RowsAreWholeBytes)
{
    EXPECT_EQ(toolsamples::rowBytes(10, 1, 1), 2U);
    EXPECT_EQ(toolsamples::rowBytes(8, 1, 1), 1U);
    EXPECT_EQ(toolsamples::rowBytes(3, 1, 17), 7U);
    EXPECT_EQ(toolsamples::rowBytes(1, 4, 7), 4U);
    EXPECT_EQ(toolsamples::rowBytes(0, 4, 7), 0U);
}

TEST(ToolSamplesPack, RefusesWhatDoesNotFit)
{
    const Raster image{2, 1, 1, 4, {1, 2}};
    EXPECT_THROW(toolsamples::pack(Raster{2, 1, 1, 4, {1}}, ByteOrder::big),
                 std::invalid_argument);
    EXPECT_THROW(toolsamples::pack(Raster{2, 1, 1, 4, {1, 16}}, ByteOrder::big),
                 std::invalid_argument);
    EXPECT_THROW(toolsamples::pack(Raster{1, 1, 1, 33, {1}}, ByteOrder::big),
                 std::invalid_argument);
    EXPECT_THROW(toolsamples::unpack(hex("12 00"), 2, 1, 1, 4, ByteOrder::big),
                 std::invalid_argument);
    EXPECT_THROW(
        toolsamples::unpackPlanes(hex("12"), 2, 1, 2, 4, ByteOrder::big),
        std::invalid_argument);
    EXPECT_THROW(toolsamples::blank(1, 1, 0, 8), std::invalid_argument);
    EXPECT_THROW(toolsamples::blank(1, 1, 1, 0), std::invalid_argument);
    EXPECT_THROW(toolsamples::blank(0xFFFFFFFFU, 0xFFFFFFFFU, 65535, 8),
                 std::length_error);
    EXPECT_THROW((void)image.at(2, 0), std::out_of_range);
    EXPECT_THROW((void)image.at(0, 1), std::out_of_range);
    EXPECT_THROW((void)image.at(0, 0, 1), std::out_of_range);
}

TEST(ToolSamplesTransform, RotatesClockwise)
{
    /* 1 2 3
     * 4 5 6 */
    const Raster image{3, 2, 1, 8, {1, 2, 3, 4, 5, 6}};
    EXPECT_EQ(toolsamples::rotate(image, 90),
              (Raster{2, 3, 1, 8, {4, 1, 5, 2, 6, 3}}));
    EXPECT_EQ(toolsamples::rotate(image, 180),
              (Raster{3, 2, 1, 8, {6, 5, 4, 3, 2, 1}}));
    EXPECT_EQ(toolsamples::rotate(image, 270),
              (Raster{2, 3, 1, 8, {3, 6, 2, 5, 1, 4}}));
    EXPECT_THROW(toolsamples::rotate(image, 0), std::invalid_argument);
    EXPECT_THROW(toolsamples::rotate(image, 45), std::invalid_argument);
}

TEST(ToolSamplesTransform, KeepsTheSamplesOfAPixelTogether)
{
    const Raster image{2, 1, 3, 8, {1, 2, 3, 4, 5, 6}};
    EXPECT_EQ(toolsamples::rotate(image, 90),
              (Raster{1, 2, 3, 8, {1, 2, 3, 4, 5, 6}}));
    EXPECT_EQ(toolsamples::rotate(image, 180),
              (Raster{2, 1, 3, 8, {4, 5, 6, 1, 2, 3}}));
    EXPECT_EQ(toolsamples::rotate(image, 270),
              (Raster{1, 2, 3, 8, {4, 5, 6, 1, 2, 3}}));
    EXPECT_EQ(toolsamples::mirrorHorizontally(image),
              (Raster{2, 1, 3, 8, {4, 5, 6, 1, 2, 3}}));
    EXPECT_EQ(toolsamples::mirrorVertically(image), image);
}

TEST(ToolSamplesTransform, Mirrors)
{
    const Raster image{3, 2, 1, 8, {1, 2, 3, 4, 5, 6}};
    EXPECT_EQ(toolsamples::mirrorHorizontally(image),
              (Raster{3, 2, 1, 8, {3, 2, 1, 6, 5, 4}}));
    EXPECT_EQ(toolsamples::mirrorVertically(image),
              (Raster{3, 2, 1, 8, {4, 5, 6, 1, 2, 3}}));
}

TEST(ToolSamplesTransform, InvertsWithinTheRangeOfTheDepth)
{
    EXPECT_EQ(toolsamples::invert({2, 1, 1, 1, {0, 1}}),
              (Raster{2, 1, 1, 1, {1, 0}}));
    EXPECT_EQ(toolsamples::invert({3, 1, 1, 4, {0, 5, 15}}),
              (Raster{3, 1, 1, 4, {15, 10, 0}}));
    EXPECT_EQ(toolsamples::invert({3, 1, 1, 12, {0, 0x123, 0xFFF}}),
              (Raster{3, 1, 1, 12, {0xFFF, 0xEDC, 0}}));
    EXPECT_EQ(toolsamples::invert({3, 1, 1, 32, {0, 0x12345678, 0xFFFFFFFF}}),
              (Raster{3, 1, 1, 32, {0xFFFFFFFF, 0xEDCBA987, 0}}));
}

TEST(ToolSamplesTransform, Crops)
{
    /*  1  2  3  4
     *  5  6  7  8
     *  9 10 11 12 */
    const Raster image{4, 3, 1, 8, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}};
    EXPECT_EQ(toolsamples::crop(image, 0, 0, 4, 3), image);
    EXPECT_EQ(toolsamples::crop(image, 1, 1, 2, 2),
              (Raster{2, 2, 1, 8, {6, 7, 10, 11}}));
    EXPECT_EQ(toolsamples::crop(image, 0, 0, 1, 1), (Raster{1, 1, 1, 8, {1}}));
    EXPECT_EQ(toolsamples::crop(image, 3, 2, 1, 1), (Raster{1, 1, 1, 8, {12}}));
    EXPECT_EQ(toolsamples::crop(image, 3, 0, 1, 3),
              (Raster{1, 3, 1, 8, {4, 8, 12}}));
    EXPECT_EQ(toolsamples::crop(image, 0, 2, 4, 1),
              (Raster{4, 1, 1, 8, {9, 10, 11, 12}}));
}

TEST(ToolSamplesTransform, RefusesARectangleOffTheImage)
{
    const Raster image = toolsamples::blank(4, 3, 1, 8);
    EXPECT_THROW(toolsamples::crop(image, 1, 0, 4, 3), std::out_of_range);
    EXPECT_THROW(toolsamples::crop(image, 0, 1, 4, 3), std::out_of_range);
    EXPECT_THROW(toolsamples::crop(image, 4, 0, 1, 1), std::out_of_range);
    EXPECT_THROW(toolsamples::crop(image, 0, 3, 1, 1), std::out_of_range);
    EXPECT_THROW(toolsamples::crop(image, 0, 0, 0, 1), std::out_of_range);
    EXPECT_THROW(toolsamples::crop(image, 0, 0, 1, 0), std::out_of_range);
    /* sums which would wrap in 32 bits */
    EXPECT_THROW(toolsamples::crop(image, 0xFFFFFFFFU, 0, 2, 1),
                 std::out_of_range);
    EXPECT_THROW(toolsamples::crop(image, 0, 2, 1, 0xFFFFFFFFU),
                 std::out_of_range);
}

TEST(ToolSamplesCompose, PutsPartsSideBySideOrOneAboveAnother)
{
    const Raster a{2, 2, 1, 8, {1, 2, 3, 4}};
    const Raster b{1, 2, 1, 8, {5, 6}};
    const Raster c{2, 1, 1, 8, {7, 8}};
    EXPECT_EQ(toolsamples::sideBySide({a, b}),
              (Raster{3, 2, 1, 8, {1, 2, 5, 3, 4, 6}}));
    EXPECT_EQ(toolsamples::sideBySide({b, a, b}),
              (Raster{4, 2, 1, 8, {5, 1, 2, 5, 6, 3, 4, 6}}));
    EXPECT_EQ(toolsamples::oneAboveAnother({a, c}),
              (Raster{2, 3, 1, 8, {1, 2, 3, 4, 7, 8}}));
    EXPECT_EQ(toolsamples::oneAboveAnother({c, a}),
              (Raster{2, 3, 1, 8, {7, 8, 1, 2, 3, 4}}));
    EXPECT_EQ(toolsamples::sideBySide({a}), a);
    EXPECT_EQ(toolsamples::oneAboveAnother({a}), a);
}

TEST(ToolSamplesCompose, PastesAPartOntoACanvas)
{
    const Raster canvas{3, 3, 1, 8, {0, 0, 0, 0, 0, 0, 0, 0, 0}};
    const Raster part{2, 1, 1, 8, {7, 8}};
    EXPECT_EQ(toolsamples::paste(canvas, part, 1, 2),
              (Raster{3, 3, 1, 8, {0, 0, 0, 0, 0, 0, 0, 7, 8}}));
    EXPECT_THROW(toolsamples::paste(canvas, part, 2, 0), std::out_of_range);
    EXPECT_THROW(toolsamples::paste(canvas, part, 0, 3), std::out_of_range);
}

TEST(ToolSamplesCompose, RefusesPartsWhichDoNotMatch)
{
    const Raster a{2, 2, 1, 8, {1, 2, 3, 4}};
    const Raster narrow{1, 1, 1, 8, {5}};
    const Raster deep{2, 2, 1, 16, {1, 2, 3, 4}};
    const Raster colour = toolsamples::blank(2, 2, 3, 8);
    EXPECT_THROW(toolsamples::sideBySide({a, narrow}), std::invalid_argument);
    EXPECT_THROW(toolsamples::oneAboveAnother({a, narrow}),
                 std::invalid_argument);
    EXPECT_THROW(toolsamples::sideBySide({a, deep}), std::invalid_argument);
    EXPECT_THROW(toolsamples::oneAboveAnother({a, colour}),
                 std::invalid_argument);
    EXPECT_THROW(toolsamples::sideBySide({}), std::invalid_argument);
    EXPECT_THROW(toolsamples::oneAboveAnother({}), std::invalid_argument);
}

TEST(ToolSamplesFile, StripsAndTilesAreNumberedRowByRowAndPlaneByPlane)
{
    /* 1 2 3
     * 4 5 6
     * 7 8 9, four bits to a sample */
    const Raster image{3, 3, 1, 4, {1, 2, 3, 4, 5, 6, 7, 8, 9}};
    Layout strips;
    strips.rowsPerStrip = 2;
    EXPECT_EQ(toolsamples::chunks(image, strips, ByteOrder::big),
              (std::vector<Bytes>{hex("12 30 45 60"), hex("78 90")}));
    Layout tiles;
    tiles.tileWidth = 2;
    tiles.tileLength = 2;
    EXPECT_EQ(toolsamples::chunks(image, tiles, ByteOrder::big),
              (std::vector<Bytes>{hex("12 45"), hex("30 60"), hex("78 00"),
                                  hex("90 00")}));
    const Raster two{2, 2, 2, 8, {1, 2, 3, 4, 5, 6, 7, 8}};
    Layout planes;
    planes.planar = PLANARCONFIG_SEPARATE;
    planes.rowsPerStrip = 1;
    EXPECT_EQ(toolsamples::chunks(two, planes, ByteOrder::big),
              (std::vector<Bytes>{hex("01 03"), hex("05 07"), hex("02 04"),
                                  hex("06 08")}));
}

namespace
{

class ToolSamplesDecoded : public testing::TestWithParam<size_t>
{
};

} // namespace

/* The strips hold the stated bytes in the byte order of the file; the library
 * decodes them to the stated bytes of the host's order. */
TEST_P(ToolSamplesDecoded, FileAndDecodedBytesAreTheStatedOnes)
{
    const Packed &p = packedImages()[GetParam()];
    for (const ByteOrder order : kOrders)
    {
        for (const uint16_t planar : kPlanar)
        {
            SCOPED_TRACE(std::string(nameOf(order)) + ", planar " +
                         std::to_string(planar));
            const bool separate = planar == PLANARCONFIG_SEPARATE;
            Layout layout;
            layout.order = order;
            layout.planar = planar;
            tifftest::MemoryTiff memory;
            memory.data() = toolsamples::tiffBytes(p.image, layout);
            TIFF *tif = memory.open("rc");
            ASSERT_NE(tif, nullptr);
            EXPECT_EQ(TIFFIsBigEndian(tif) != 0, order == ByteOrder::big);
            const Bytes inFile =
                separate ? planesOf(p, order) : contigOf(p, order);
            const Bytes decoded = separate
                                      ? planesOf(p, toolsamples::hostOrder())
                                      : contigOf(p, toolsamples::hostOrder());
            const auto joined = [](const std::vector<Bytes> &parts)
            {
                size_t size = 0;
                for (const Bytes &part : parts)
                {
                    size += part.size();
                }
                Bytes all(size);
                auto at = all.begin();
                for (const Bytes &part : parts)
                {
                    at = std::copy(part.begin(), part.end(), at);
                }
                return all;
            };
            EXPECT_EQ(joined(convertertool::rawStrips(tif)), inFile);
            EXPECT_EQ(joined(toolsamples::decodedChunks(tif)), decoded);
            EXPECT_EQ(toolsamples::readImage(tif), p.image);
            TIFFClose(tif);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Depths, ToolSamplesDecoded,
                         testing::Range(size_t{0}, packedImages().size()));

TEST(ToolSamplesFile, ReadsBackEveryDepthAndLayout)
{
    /* The last strip is short, and the tiles are padded both ways. */
    for (const uint16_t bits : kDepths)
    {
        for (const uint16_t samples : {uint16_t{1}, uint16_t{3}, uint16_t{4}})
        {
            const Raster image = patterned(19, 18, samples, bits);
            for (const ByteOrder order : kOrders)
            {
                for (const uint16_t planar : kPlanar)
                {
                    for (const bool tiled : {false, true})
                    {
                        SCOPED_TRACE(std::to_string(bits) + " bits, " +
                                     std::to_string(samples) + " samples, " +
                                     nameOf(order) + ", planar " +
                                     std::to_string(planar) +
                                     (tiled ? ", tiles" : ", strips"));
                        Layout layout;
                        layout.order = order;
                        layout.planar = planar;
                        if (tiled)
                        {
                            layout.tileWidth = 16;
                            layout.tileLength = 16;
                        }
                        else
                        {
                            layout.rowsPerStrip = 5;
                        }
                        tifftest::MemoryTiff memory;
                        memory.data() = toolsamples::tiffBytes(image, layout);
                        TIFF *tif = memory.open("rc");
                        ASSERT_NE(tif, nullptr);
                        EXPECT_EQ(TIFFIsTiled(tif) != 0, tiled);
                        EXPECT_EQ(
                            convertertool::tag16(tif, TIFFTAG_PLANARCONFIG),
                            planar);
                        EXPECT_EQ(toolsamples::readImage(tif), image);
                        TIFFClose(tif);
                    }
                }
            }
        }
    }
}

TEST(ToolSamplesFile, WritesEachCompressionWithTheLibrary)
{
    const uint16_t compressions[] = {COMPRESSION_PACKBITS, COMPRESSION_LZW,
                                     COMPRESSION_ADOBE_DEFLATE};
    const uint16_t kLibraryDepths[] = {1, 8, 12, 16, 24, 32};
    int tried = 0;
    for (const uint16_t compression : compressions)
    {
        if (!TIFFIsCODECConfigured(compression))
        {
            continue;
        }
        for (const uint16_t bits : kLibraryDepths)
        {
            const Raster image = patterned(19, 18, 3, bits);
            for (const ByteOrder order : kOrders)
            {
                /* strips and tiles of each planar configuration */
                for (int form = 0; form < 4; form++)
                {
                    const bool tiled = form % 2 != 0;
                    SCOPED_TRACE(std::to_string(compression) + ", " +
                                 std::to_string(bits) + " bits, " +
                                 nameOf(order) + ", form " +
                                 std::to_string(form));
                    Layout layout;
                    if (form >= 2)
                    {
                        layout.planar = PLANARCONFIG_SEPARATE;
                    }
                    layout.order = order;
                    layout.compression = compression;
                    layout.rowsPerStrip = 5;
                    if (tiled)
                    {
                        layout.tileWidth = 16;
                        layout.tileLength = 16;
                    }
                    tifftest::MemoryTiff memory;
                    memory.data() = toolsamples::tiffBytes(image, layout);
                    TIFF *tif = memory.open("rc");
                    ASSERT_NE(tif, nullptr);
                    EXPECT_EQ(convertertool::tag16(tif, TIFFTAG_COMPRESSION),
                              compression);
                    EXPECT_EQ(toolsamples::readImage(tif), image);
                    TIFFClose(tif);
                    tried++;
                }
            }
        }
    }
    if (tried == 0)
    {
        GTEST_SKIP() << "no lossless codec is configured";
    }
}

TEST(ToolSamplesFile, WritesJpegWithItsTablesInEachStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    /* A flat image, which JPEG keeps exactly enough to show the layout. */
    Raster image = toolsamples::blank(16, 16, 1, 8);
    image.values.assign(image.values.size(), 128);
    Layout layout;
    layout.compression = COMPRESSION_JPEG;
    layout.rowsPerStrip = 8;
    tifftest::MemoryTiff memory;
    memory.data() = toolsamples::tiffBytes(image, layout);
    TIFF *tif = memory.open("rc");
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(toolsamples::readImage(tif), image);
    TIFFClose(tif);
}

TEST(ToolSamplesFile, WritesSeveralImagesAndAddedEntries)
{
    const Raster first{2, 2, 1, 8, {1, 2, 3, 4}};
    const Raster second{3, 1, 1, 12, {0xABC, 0xDEF, 0x123}};
    for (const ByteOrder order : kOrders)
    {
        SCOPED_TRACE(nameOf(order));
        tifftest::RawTiff raw = toolsamples::maker(order);
        Layout layout;
        layout.order = order;
        layout.entries = {
            raw.entryRational(TIFFTAG_XRESOLUTION, 300, 1),
            toolsamples::valuesEntry(TIFFTAG_RESOLUTIONUNIT, TIFF_SHORT,
                                     {RESUNIT_CENTIMETER}, order)};
        toolsamples::addImage(raw, first, layout);
        Layout other;
        other.order = order;
        other.photometric = PHOTOMETRIC_MINISWHITE;
        toolsamples::addImage(raw, second, other);

        const toolscratch::ScratchFile file("samples-", ".tif");
        ASSERT_TRUE(
            file.write(std::string(raw.bytes().begin(), raw.bytes().end())));
        EXPECT_EQ(toolsamples::readImage(file.path()), first);
        EXPECT_EQ(toolsamples::readImage(file.path(), 1), second);
        EXPECT_THROW(toolsamples::readImage(file.path(), 2),
                     std::runtime_error);
        const convertertool::Output opened(file.path());
        ASSERT_NE(opened.tif, nullptr);
        float resolution = 0;
        EXPECT_EQ(TIFFGetField(opened.tif, TIFFTAG_XRESOLUTION, &resolution),
                  1);
        EXPECT_EQ(resolution, 300.0F);
        EXPECT_EQ(convertertool::tag16(opened.tif, TIFFTAG_RESOLUTIONUNIT),
                  RESUNIT_CENTIMETER);
    }
}

TEST(ToolSamplesFile, NamesTheSamplesBeyondTheColourAsExtra)
{
    for (uint16_t samples = 1; samples <= 4; samples++)
    {
        SCOPED_TRACE(samples);
        tifftest::MemoryTiff memory;
        memory.data() =
            toolsamples::tiffBytes(patterned(2, 2, samples, 8), Layout{});
        TIFF *tif = memory.open("rc");
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(convertertool::tag16(tif, TIFFTAG_PHOTOMETRIC),
                  samples >= 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK);
        uint16_t count = 0;
        uint16_t *meanings = nullptr;
        const bool has =
            TIFFGetField(tif, TIFFTAG_EXTRASAMPLES, &count, &meanings) == 1;
        EXPECT_EQ(has, samples == 2 || samples == 4);
        EXPECT_EQ(count, samples == 2 || samples == 4 ? 1 : 0);
        TIFFClose(tif);
    }
}

TEST(ToolSamplesFile, DoesNotReadSubsampledImages)
{
    /* Without the tag, YCbCr is subsampled two by two. */
    Layout layout;
    layout.photometric = PHOTOMETRIC_YCBCR;
    tifftest::MemoryTiff memory;
    memory.data() = toolsamples::tiffBytes(patterned(4, 4, 3, 8), layout);
    TIFF *tif = memory.open("rc");
    ASSERT_NE(tif, nullptr);
    EXPECT_THROW(toolsamples::readImage(tif), std::runtime_error);
    TIFFClose(tif);
}

TEST(ToolSamplesFile, CountsThreeColourSamplesForTheLabPhotometrics)
{
    for (const uint16_t photometric :
         {uint16_t{PHOTOMETRIC_CIELAB}, uint16_t{PHOTOMETRIC_ICCLAB},
          uint16_t{PHOTOMETRIC_ITULAB}})
    {
        SCOPED_TRACE(photometric);
        Layout layout;
        layout.photometric = photometric;
        EXPECT_EQ(toolsamples::extraSampleCount(patterned(2, 2, 3, 8), layout),
                  0);
        EXPECT_EQ(toolsamples::extraSampleCount(patterned(2, 2, 4, 8), layout),
                  1);
    }
}

TEST(ToolSamplesFile, ReadsOnlyUnsignedIntegerSamples)
{
    const uint16_t formats[] = {SAMPLEFORMAT_INT, SAMPLEFORMAT_IEEEFP,
                                SAMPLEFORMAT_VOID};
    const Raster image = patterned(2, 2, 1, 32);
    for (const uint16_t format : formats)
    {
        SCOPED_TRACE(format);
        Layout layout;
        layout.entries = {toolsamples::valuesEntry(
            TIFFTAG_SAMPLEFORMAT, TIFF_SHORT, {format}, layout.order)};
        tifftest::MemoryTiff memory;
        memory.data() = toolsamples::tiffBytes(image, layout);
        TIFF *tif = memory.open("rc");
        ASSERT_NE(tif, nullptr);
        EXPECT_THROW(toolsamples::readImage(tif), std::runtime_error);
        TIFFClose(tif);
    }
    /* Stating that the samples are unsigned changes nothing. */
    Layout layout;
    layout.entries = {toolsamples::valuesEntry(
        TIFFTAG_SAMPLEFORMAT, TIFF_SHORT, {SAMPLEFORMAT_UINT}, layout.order)};
    tifftest::MemoryTiff memory;
    memory.data() = toolsamples::tiffBytes(image, layout);
    TIFF *tif = memory.open("rc");
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(toolsamples::readImage(tif), image);
    TIFFClose(tif);
}

TEST(ToolSamplesFile, MakesOnlyShortAndLongEntries)
{
    for (const TIFFDataType type : {TIFF_BYTE, TIFF_RATIONAL, TIFF_LONG8})
    {
        EXPECT_THROW(toolsamples::valuesEntry(TIFFTAG_ORIENTATION, type, {1},
                                              ByteOrder::big),
                     std::invalid_argument);
    }
}

namespace
{

/* The strips or tiles of a layout, one of which cannot be read. */
void expectOneUnreadable(const Raster &image, Layout layout, int bad)
{
    const std::vector<Bytes> plain =
        toolsamples::chunks(image, layout, toolsamples::hostOrder());
    layout.badStrip = bad;
    const Bytes bytes = toolsamples::tiffBytes(image, layout);
    const toolscratch::ScratchFile file("samples-", ".tif");
    ASSERT_TRUE(file.write(std::string(bytes.begin(), bytes.end())));
    /* Mapped, where the build maps files, and not. */
    for (const char *mode : {"rc", "rmc"})
    {
        SCOPED_TRACE(std::string(mode) + ", bad " + std::to_string(bad));
        tifftest::ErrorCapture capture;
        TIFF *tif = TIFFOpenExt(file.path().c_str(), mode, capture.options());
        ASSERT_NE(tif, nullptr);
        const bool tiled = TIFFIsTiled(tif) != 0;
        ASSERT_EQ(tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif),
                  plain.size());
        for (size_t i = 0; i < plain.size(); i++)
        {
            const auto number = static_cast<uint32_t>(i);
            Bytes read(plain[i].size());
            const auto size = static_cast<tmsize_t>(read.size());
            const tmsize_t got =
                tiled ? TIFFReadEncodedTile(tif, number, read.data(), size)
                      : TIFFReadEncodedStrip(tif, number, read.data(), size);
            if (i == static_cast<size_t>(bad))
            {
                EXPECT_EQ(got, -1) << i;
            }
            else
            {
                EXPECT_EQ(got, size) << i;
                EXPECT_EQ(read, plain[i]) << i;
            }
        }
        ASSERT_EQ(capture.errors().size(), 1U);
        EXPECT_NE(capture.errors().front().find("Read error"),
                  std::string::npos)
            << capture.errors().front();
        EXPECT_NE(capture.errors().front().find("got 0 bytes"),
                  std::string::npos)
            << capture.errors().front();
        EXPECT_THROW(toolsamples::readImage(tif), std::runtime_error);
        TIFFClose(tif);
    }
}

} // namespace

TEST(ToolSamplesFile, MakesTheStatedStripOrTileUnreadable)
{
    const Raster image = patterned(19, 18, 2, 8);
    Layout strips;
    strips.planar = PLANARCONFIG_SEPARATE;
    strips.rowsPerStrip = 7;
    Layout tiles = strips;
    tiles.tileWidth = 16;
    tiles.tileLength = 16;
    /* The first, a middle one and the last: 3 strips and 4 tiles a plane. */
    for (const int bad : {0, 3, 5})
    {
        expectOneUnreadable(image, strips, bad);
    }
    for (const int bad : {0, 4, 7})
    {
        expectOneUnreadable(image, tiles, bad);
    }
    /* A whole image of one strip. */
    expectOneUnreadable(patterned(3, 2, 1, 8), Layout{}, 0);
    for (const uint16_t compression :
         {uint16_t{COMPRESSION_PACKBITS}, uint16_t{COMPRESSION_LZW},
          uint16_t{COMPRESSION_ADOBE_DEFLATE}})
    {
        if (!TIFFIsCODECConfigured(compression))
        {
            continue;
        }
        Layout encoded = strips;
        encoded.compression = compression;
        expectOneUnreadable(image, encoded, 3);
        encoded = tiles;
        encoded.compression = compression;
        expectOneUnreadable(image, encoded, 4);
    }
}

namespace
{

/* The raw first strip of the file @p bytes. */
Bytes rawStrip(const Bytes &bytes)
{
    tifftest::MemoryTiff memory;
    memory.data() = bytes;
    TIFF *tif = memory.open("rc");
    if (tif == nullptr)
    {
        return {};
    }
    Bytes strip(static_cast<size_t>(TIFFGetStrileByteCount(tif, 0)));
    const auto size = static_cast<tmsize_t>(strip.size());
    const tmsize_t got = TIFFReadRawStrip(tif, 0, strip.data(), size);
    TIFFClose(tif);
    return got == size ? strip : Bytes();
}

} // namespace

/* One strip of the samples 1, 2, 3, 4 with the bits of each byte reversed. */
TEST(ToolSamplesFile, ReversesTheBitsOfFillOrderTwo)
{
    const Raster image{4, 1, 1, 8, {1, 2, 3, 4}};
    Layout layout;
    layout.fillOrder = FILLORDER_LSB2MSB;
    const Bytes bytes = toolsamples::tiffBytes(image, layout);
    EXPECT_EQ(rawStrip(bytes), (Bytes{0x80, 0x40, 0xC0, 0x20}));
    tifftest::MemoryTiff memory;
    memory.data() = bytes;
    TIFF *tif = memory.open("rc");
    ASSERT_NE(tif, nullptr);
    uint16_t order = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_FILLORDER, &order), 1);
    EXPECT_EQ(order, FILLORDER_LSB2MSB);
    EXPECT_EQ(toolsamples::readImage(tif), image);
    TIFFClose(tif);
    layout.fillOrder = FILLORDER_MSB2LSB;
    EXPECT_EQ(rawStrip(toolsamples::tiffBytes(image, layout)),
              (Bytes{1, 2, 3, 4}));
}

TEST(ToolSamplesFile, EncodesWithAStatedPredictorAndFillOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    const Raster image = patterned(19, 18, 3, 8);
    for (const uint16_t fill :
         {uint16_t{FILLORDER_MSB2LSB}, uint16_t{FILLORDER_LSB2MSB}})
    {
        SCOPED_TRACE(fill);
        Layout layout;
        layout.compression = COMPRESSION_LZW;
        layout.predictor = PREDICTOR_HORIZONTAL;
        layout.fillOrder = fill;
        tifftest::MemoryTiff memory;
        memory.data() = toolsamples::tiffBytes(image, layout);
        TIFF *tif = memory.open("rc");
        ASSERT_NE(tif, nullptr);
        uint16_t predictor = 0;
        EXPECT_EQ(TIFFGetField(tif, TIFFTAG_PREDICTOR, &predictor), 1);
        EXPECT_EQ(predictor, PREDICTOR_HORIZONTAL);
        EXPECT_EQ(toolsamples::readImage(tif), image);
        TIFFClose(tif);
    }
}

TEST(ToolSamplesFile, EncodesWithStatedGroup3Options)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "CCITT Group 3");
    const Raster image = patterned(32, 8, 1, 1);
    Layout layout;
    layout.compression = COMPRESSION_CCITTFAX3;
    layout.group3Options = GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS;
    tifftest::MemoryTiff memory;
    memory.data() = toolsamples::tiffBytes(image, layout);
    TIFF *tif = memory.open("rc");
    ASSERT_NE(tif, nullptr);
    uint32_t options = 0;
    EXPECT_EQ(TIFFGetField(tif, TIFFTAG_GROUP3OPTIONS, &options), 1);
    EXPECT_EQ(options, layout.group3Options);
    EXPECT_EQ(toolsamples::readImage(tif), image);
    TIFFClose(tif);
}

TEST(ToolSamplesFile, RefusesABadStripWhichIsNotThere)
{
    const Raster image{2, 2, 1, 8, {1, 2, 3, 4}};
    Layout layout;
    layout.badStrip = 1;
    EXPECT_THROW(toolsamples::tiffBytes(image, layout), std::invalid_argument);
    layout.badStrip = -2;
    EXPECT_THROW(toolsamples::tiffBytes(image, layout), std::invalid_argument);
}

TEST(ToolSamplesFile, RefusesWhatItCannotWriteOrRead)
{
    const Raster image{2, 2, 1, 8, {1, 2, 3, 4}};
    Layout half;
    half.tileWidth = 16;
    EXPECT_THROW(toolsamples::tiffBytes(image, half), std::invalid_argument);
    EXPECT_THROW(toolsamples::tiffBytes(toolsamples::blank(0, 1, 1, 8)),
                 std::invalid_argument);
    EXPECT_THROW(toolsamples::readImage(nullptr), std::runtime_error);
    /* The library says that the file is not there. */
    const tifftest::GlobalDiagnostics diagnostics;
    EXPECT_THROW(toolsamples::readImage(std::string("no such file")),
                 std::runtime_error);
}

/* decodedStrips() of tool_converter_readback.h, which other tool tests read
 * their outputs with, on separate planes: every strip of every plane, whether
 * the rows of a strip divide the length or the last strip is short. */
TEST(ToolConverterReadback, DecodedStripsReadsEveryPlane)
{
    for (const uint32_t length : {uint32_t{4}, uint32_t{5}})
    {
        for (const uint32_t rowsPerStrip : {uint32_t{2}, uint32_t{0}})
        {
            SCOPED_TRACE(std::to_string(length) + " rows, " +
                         std::to_string(rowsPerStrip) + " to a strip");
            const Raster image = patterned(3, length, 3, 8);
            Layout layout;
            layout.planar = PLANARCONFIG_SEPARATE;
            layout.rowsPerStrip = rowsPerStrip;
            tifftest::MemoryTiff memory;
            memory.data() = toolsamples::tiffBytes(image, layout);
            TIFF *tif = memory.open("rc");
            ASSERT_NE(tif, nullptr);
            EXPECT_EQ(convertertool::decodedStrips(tif),
                      toolsamples::packPlanes(image, ByteOrder::big));
            TIFFClose(tif);
        }
    }
}
