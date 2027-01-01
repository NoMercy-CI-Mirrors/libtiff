/*
 * In-process tests of the JPEG helpers of tiff2pdf (tools/tiff2pdf/jpeg.c):
 * see test_tool_tiff2pdf_internals.cpp.
 */

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2pdf_internals.h"

#ifdef JPEG_SUPPORT

using namespace t2ptest;

namespace
{

using Bytes = std::vector<uint8_t>;

/* The concatenation of @p parts. */
Bytes join(std::initializer_list<Bytes> parts)
{
    size_t size = 0;
    for (const Bytes &part : parts)
    {
        size += part.size();
    }
    Bytes all(size);
    size_t at = 0;
    for (const Bytes &part : parts)
    {
        std::copy(part.begin(), part.end(),
                  all.begin() + static_cast<long>(at));
        at += part.size();
    }
    return all;
}

Bytes soi() { return Bytes{0xff, 0xd8}; }
Bytes eoi() { return Bytes{0xff, 0xd9}; }

/* A marker segment: the marker, the length word and @p payload. */
Bytes segment(uint8_t marker, const Bytes &payload)
{
    const size_t length = payload.size() + 2;
    return join({{0xff, marker, static_cast<uint8_t>(length >> 8),
                  static_cast<uint8_t>(length & 0xff)},
                 payload});
}

/* A frame header: precision 8, then the size and the components, each with
 * the given sampling factors. */
Bytes frame(uint8_t marker, uint16_t height, uint16_t width,
            const Bytes &sampling = {0x11})
{
    Bytes payload(6 + 3 * sampling.size(), 0);
    payload[0] = 8;
    payload[1] = static_cast<uint8_t>(height >> 8);
    payload[2] = static_cast<uint8_t>(height & 0xff);
    payload[3] = static_cast<uint8_t>(width >> 8);
    payload[4] = static_cast<uint8_t>(width & 0xff);
    payload[5] = static_cast<uint8_t>(sampling.size());
    for (size_t i = 0; i < sampling.size(); i++)
    {
        payload[6 + 3 * i] = static_cast<uint8_t>(i + 1);
        payload[7 + 3 * i] = sampling[i];
    }
    return segment(marker, payload);
}

Bytes dqt() { return segment(0xdb, {0, 1, 2, 3}); }
Bytes dht() { return segment(0xc4, {0x10, 4, 5}); }
Bytes scanHeader() { return segment(0xda, {1, 1, 0, 0, 0x3f, 0}); }
Bytes scanData() { return Bytes{0x12, 0x34, 0x56}; }

/* -------------------------------------------------------------------- */
/* t2p_jpeg_frame_size() and t2p_jpeg_data_has_marker()                  */

struct FrameSize
{
    int result;
    uint32_t width;
    uint32_t length;
    uint64_t needed;
};

FrameSize frameSize(const Bytes &data)
{
    FrameSize f = {0, 0, 0, 0};
    f.result =
        t2p_jpeg_frame_size(data.data(), static_cast<tsize_t>(data.size()),
                            &f.width, &f.length, &f.needed);
    return f;
}

TEST(Tiff2PdfJpeg, FrameSizeOfEveryStartOfFrame)
{
    for (const int marker : {0xc0, 0xc1, 0xc2, 0xc3, 0xc5, 0xc6, 0xc7, 0xc9,
                             0xca, 0xcb, 0xcd, 0xce, 0xcf})
    {
        const Bytes data =
            join({soi(), frame(static_cast<uint8_t>(marker), 0x1234, 0x0567),
                  scanHeader()});
        const FrameSize f = frameSize(data);
        EXPECT_EQ(f.result, 1) << marker;
        EXPECT_EQ(f.width, 0x0567u) << marker;
        EXPECT_EQ(f.length, 0x1234u) << marker;
    }
}

/* DHT, JPG and DAC share the SOF range but are not frame headers. */
TEST(Tiff2PdfJpeg, FrameSizeSkipsDhtJpgAndDac)
{
    for (const int marker : {0xc4, 0xc8, 0xcc})
    {
        const Bytes data =
            join({soi(), frame(static_cast<uint8_t>(marker), 5, 6),
                  scanHeader(), scanData()});
        EXPECT_EQ(frameSize(data).result, 0) << marker;
    }
}

TEST(Tiff2PdfJpeg, FrameSizeWithoutAFrame)
{
    const Bytes noSof = join({soi(), dqt(), dht(), scanHeader(), scanData()});
    EXPECT_EQ(frameSize(noSof).result, 0);
    EXPECT_EQ(frameSize(join({soi(), eoi()})).result, 0);
    EXPECT_EQ(frameSize({0x00, 0x01}).result, 0);
    /* a stuffed byte is not a marker */
    EXPECT_EQ(frameSize(join({soi(), {0xff, 0x00}})).result, 0);
}

TEST(Tiff2PdfJpeg, FrameSizeSkipsFillBytesRestartsAndTem)
{
    const Bytes data = join({soi(),
                             {0xff, 0xff, 0xff},
                             soi(),
                             {0xff, 0x01, 0xff, 0xd0},
                             {0xff, 0xd7},
                             segment(0xe0, {1, 2}),
                             {0xff, 0xff},
                             frame(0xc0, 7, 9),
                             scanHeader()});
    const FrameSize f = frameSize(data);
    EXPECT_EQ(f.result, 1);
    EXPECT_EQ(f.width, 9u);
    EXPECT_EQ(f.length, 7u);
}

/* A frame header too short to hold the size. */
TEST(Tiff2PdfJpeg, FrameSizeOfAShortHeaderIsNotFound)
{
    const Bytes data =
        join({soi(), segment(0xc0, {8, 0, 1, 0}), scanHeader(), scanData()});
    EXPECT_EQ(frameSize(data).result, 0);
}

TEST(Tiff2PdfJpeg, FrameSizeOfTruncatedData)
{
    const struct
    {
        Bytes data;
        uint64_t needed;
    } cases[] = {
        {{}, 1},
        {{0xff}, 2},
        {{0xff, 0xd8}, 3},
        {{0xff, 0xff}, 3},
        {{0xff, 0xd8, 0xff, 0xc0}, 6},       /* in the length word */
        {{0xff, 0xd8, 0xff, 0xc0, 0x00}, 6}, /* in the length word */
        /* a segment of 16 bytes of which 2 are there, and the marker after
         * it */
        {{0xff, 0xd8, 0xff, 0xc0, 0x00, 0x10}, 3 + 16 + 3},
    };
    for (const auto &c : cases)
    {
        const FrameSize f = frameSize(c.data);
        EXPECT_EQ(f.result, -1) << c.data.size();
        EXPECT_EQ(f.needed, c.needed) << c.data.size();
    }
}

TEST(Tiff2PdfJpeg, SegmentLengthBelowTwoIsBad)
{
    for (const uint8_t length : {uint8_t{0}, uint8_t{1}})
    {
        const Bytes data = {0xff, 0xd8, 0xff, 0xc0, 0x00, length, 0, 0, 0};
        EXPECT_EQ(frameSize(data).result, 0) << int(length);
        EXPECT_EQ(t2p_jpeg_data_has_marker(
                      data.data(), static_cast<tsize_t>(data.size()), 0xc0),
                  0)
            << int(length);
    }
}

bool hasMarker(const Bytes &data, uint8_t marker)
{
    return t2p_jpeg_data_has_marker(
               data.data(), static_cast<tsize_t>(data.size()), marker) != 0;
}

TEST(Tiff2PdfJpeg, HasMarkerStopsAtTheScan)
{
    const Bytes data =
        join({soi(), dqt(), segment(0xee, {1, 2, 3}), scanHeader(), scanData(),
              segment(0xfe, {9}), eoi()});
    EXPECT_TRUE(hasMarker(data, 0xdb));
    EXPECT_TRUE(hasMarker(data, 0xee));
    EXPECT_TRUE(hasMarker(data, 0xda)); /* the scan header itself */
    EXPECT_FALSE(hasMarker(data, 0xfe));
    EXPECT_FALSE(hasMarker(data, 0xc4));
    EXPECT_FALSE(hasMarker({}, 0xee));
}

/* -------------------------------------------------------------------- */
/* t2p_jpeg_same_tables()                                                */

int sameTables(const Bytes &data, const Bytes &first, uint8_t marker)
{
    return t2p_jpeg_same_tables(data.data(), static_cast<tsize_t>(data.size()),
                                first.data(),
                                static_cast<tsize_t>(first.size()), marker);
}

Bytes withTables(std::initializer_list<Bytes> tables)
{
    return join({soi(), join(tables), scanHeader(), scanData(), eoi()});
}

TEST(Tiff2PdfJpeg, SameTables)
{
    const Bytes other = segment(0xdb, {0, 1, 2, 4});
    const Bytes longer = segment(0xdb, {0, 1, 2, 3, 4});
    const Bytes one = withTables({dqt()});
    const Bytes two = withTables({dqt(), other});
    const Bytes none = withTables({});

    EXPECT_EQ(sameTables(one, one, 0xdb), 1);
    EXPECT_EQ(sameTables(two, two, 0xdb), 1);
    EXPECT_EQ(sameTables(one, withTables({dht(), dqt()}), 0xdb), 1);
    EXPECT_EQ(sameTables(none, one, 0xdb), 1);
    EXPECT_EQ(sameTables(none, none, 0xdb), 1);
    EXPECT_EQ(sameTables(one, none, 0xdb), 0);
    EXPECT_EQ(sameTables(one, two, 0xdb), 0);
    EXPECT_EQ(sameTables(two, one, 0xdb), 0);
    EXPECT_EQ(sameTables(one, withTables({other}), 0xdb), 0);
    EXPECT_EQ(sameTables(one, withTables({longer}), 0xdb), 0);
    EXPECT_EQ(sameTables(two, withTables({other, dqt()}), 0xdb), 0);
    /* data which ends before its scan */
    EXPECT_EQ(sameTables(join({soi(), dqt()}), one, 0xdb), 0);
}

/* -------------------------------------------------------------------- */
/* t2p_process_jpeg_strip()                                              */

struct Stream
{
    Bytes bytes;
    int result = 0;
};

/* Append @p strip, number @p no of @p stripes, to a buffer of @p size bytes
 * holding @p start already. */
Stream process(Bytes strip, tstrip_t no, tstrip_t stripes, uint32_t height,
               size_t size = 256, const Bytes &start = {})
{
    Bytes buffer(size, 0);
    std::copy(start.begin(), start.end(), buffer.begin());
    tsize_t length = static_cast<tsize_t>(strip.size());
    tsize_t offset = static_cast<tsize_t>(start.size());
    Stream s;
    s.result = t2p_process_jpeg_strip(strip.data(), &length, buffer.data(),
                                      static_cast<tsize_t>(size), &offset, no,
                                      stripes, height);
    s.bytes.assign(buffer.begin(), buffer.begin() + static_cast<long>(offset));
    return s;
}

Bytes app0() { return segment(0xe0, {'J', 'F', 'I', 'F', 0}); }
Bytes app14() { return segment(0xee, {'A', 'd'}); }
Bytes aComment() { return segment(0xfe, {'x'}); }
Bytes oldDri() { return segment(0xdd, {0, 5}); }
Bytes otherSegment() { return segment(0xe1, {1}); }

/* A 16 by 8 pixel strip of one component. */
Bytes wholeStrip()
{
    return join({soi(),
                 app0(),
                 aComment(),
                 app14(),
                 oldDri(),
                 otherSegment(),
                 dqt(),
                 dht(),
                 {0xff, 0xff},
                 frame(0xc0, 8, 16),
                 scanHeader(),
                 scanData(),
                 eoi()});
}

/* The DRI segment which gives @p interval MCUs. */
Bytes dri(uint16_t interval)
{
    return segment(0xdd, {static_cast<uint8_t>(interval >> 8),
                          static_cast<uint8_t>(interval & 0xff)});
}

TEST(Tiff2PdfJpeg, FirstStripOfSeveralSetsTheHeightAndARestartInterval)
{
    const Stream s = process(wholeStrip(), 0, 2, 16, 256, soi());
    EXPECT_EQ(s.result, 1);
    /* the DRI of the strip is replaced, the second SOI and the unknown
     * marker are dropped, and 2 MCUs make the restart interval */
    EXPECT_EQ(s.bytes,
              join({soi(), app0(), aComment(), app14(), dqt(), dht(),
                    frame(0xc0, 16, 16), dri(2), scanHeader(), scanData()}));
}

TEST(Tiff2PdfJpeg, FirstStripOfOneKeepsItsRestartIntervalAndAddsNone)
{
    const Stream s = process(wholeStrip(), 0, 1, 8);
    EXPECT_EQ(s.result, 1);
    EXPECT_EQ(s.bytes,
              join({app0(), aComment(), app14(), oldDri(), dqt(), dht(),
                    frame(0xc0, 8, 16), scanHeader(), scanData()}));
}

TEST(Tiff2PdfJpeg, LaterStripsAddOnlyARestartMarkerAndTheData)
{
    for (const tstrip_t no : {1u, 2u, 8u, 9u, 10u})
    {
        const Stream s = process(wholeStrip(), no, 12, 96, 256, soi());
        EXPECT_EQ(s.result, 1) << no;
        const uint8_t restart = static_cast<uint8_t>(0xd0 + (no - 1) % 8);
        EXPECT_EQ(s.bytes, join({soi(), {0xff, restart}, scanData()})) << no;
    }
}

/* The interval uses the sampling of the frame: 4:2:0 has 16 by 16 pixel
 * MCUs, and a strip 24 wide and 8 high is 2 by 1 of them. */
TEST(Tiff2PdfJpeg, RestartIntervalFollowsTheSampling)
{
    const Bytes sof = frame(0xc1, 8, 24, {0x22, 0x11, 0x11});
    const Bytes strip = join({soi(), sof, scanHeader(), scanData()});
    const Stream s = process(strip, 0, 2, 100);
    EXPECT_EQ(s.result, 1);
    EXPECT_EQ(s.bytes, join({frame(0xc1, 100, 24, {0x22, 0x11, 0x11}), dri(2),
                             scanHeader(), scanData()}));
}

TEST(Tiff2PdfJpeg, ScanDataWithoutAnEoiIsCopiedWhole)
{
    const Bytes strip =
        join({soi(), frame(0xc0, 8, 8), scanHeader(), {0xff, 0x00, 0xd9}});
    const Stream s = process(strip, 0, 1, 8);
    EXPECT_EQ(s.result, 1);
    EXPECT_EQ(s.bytes,
              join({frame(0xc0, 8, 8), scanHeader(), {0xff, 0x00, 0xd9}}));
    /* one byte, and none, after the scan header */
    for (const Bytes &rest : {Bytes{0x42}, Bytes{}})
    {
        const Stream r = process(
            join({soi(), frame(0xc0, 8, 8), scanHeader(), rest}), 1, 2, 16);
        EXPECT_EQ(r.result, 1);
        EXPECT_EQ(r.bytes, join({{0xff, 0xd0}, rest}));
    }
}

/* Every strip which the function cannot use. */
TEST(Tiff2PdfJpeg, ProcessRefusesBadStrips)
{
    const Bytes scan = join({scanHeader(), scanData()});
    const struct
    {
        const char *what;
        Bytes strip;
        uint32_t height;
    } cases[] = {
        {"empty", {}, 8},
        {"no marker", {0x00, 0x01}, 8},
        {"marker only", {0xff}, 8},
        {"fill only", {0xff, 0xff, 0xff}, 8},
        {"no length word", {0xff, 0xdb}, 8},
        {"half a length word", {0xff, 0xdb, 0x00}, 8},
        {"length 0", {0xff, 0xdb, 0x00, 0x00, 0x00}, 8},
        {"length 1", {0xff, 0xdb, 0x00, 0x01, 0x00}, 8},
        {"length past the end", {0xff, 0xdb, 0x00, 0x05, 1, 2}, 8},
        {"no scan", join({soi(), dqt(), frame(0xc0, 8, 8)}), 8},
        {"no components", join({soi(), frame(0xc0, 8, 8, {}), scan}), 8},
        {"five components",
         join({soi(), frame(0xc0, 8, 8, {0x11, 0x11, 0x11, 0x11, 0x11}), scan}),
         8},
        {"height too large", join({soi(), frame(0xc0, 8, 8), scan}), 65536},
        {"zero width", join({soi(), frame(0xc0, 8, 0), scan}), 8},
        {"interval too large", join({soi(), frame(0xc0, 65535, 65535), scan}),
         65535},
        {"restart in the data",
         join({soi(), frame(0xc0, 8, 8), scanHeader(), {0xff, 0xd3, 0x01}}), 8},
    };
    for (const auto &c : cases)
    {
        EXPECT_EQ(process(c.strip, 0, 2, c.height).result, 0) << c.what;
    }
}

TEST(Tiff2PdfJpeg, ProcessRefusesASofCutShortInTheBuffer)
{
    /* The sampling of a third component would lie past the buffer. */
    const Bytes strip =
        join({soi(), frame(0xc0, 8, 8, {0x11, 0x11, 0x11}), scanHeader()});
    for (size_t size = 10; size < 24; size++)
    {
        EXPECT_EQ(process(strip, 0, 2, 8, size).result, 0) << size;
    }
}

/* A frame header whose length is too short for the components it declares:
 * the check of the sampling factors uses the count, not the length. */
TEST(Tiff2PdfJpeg, ProcessRefusesMoreComponentsThanTheFrameHolds)
{
    const Bytes strip = join(
        {soi(), segment(0xc0, {8, 0, 8, 0, 8, 4, 1, 0x11, 0}), scanHeader()});
    EXPECT_EQ(process(strip, 0, 2, 8, 19).result, 0);
    EXPECT_EQ(process(strip, 0, 2, 8, 20).result, 0);
}

/* Every truncation of a strip, in a buffer of exactly its length, so the
 * address checker would report a read past it.  Only one cut after the scan
 * header can be used. */
TEST(Tiff2PdfJpeg, TruncatedStripsAreReadWithinTheirLength)
{
    const Bytes strip = wholeStrip();
    /* the data, and the EOI marker, follow the scan header */
    const size_t header = strip.size() - scanData().size() - eoi().size();
    for (size_t n = 0; n <= strip.size(); n++)
    {
        const Bytes cut(strip.begin(), strip.begin() + static_cast<long>(n));
        EXPECT_EQ(process(cut, 0, 2, 16).result, n >= header ? 1 : 0) << n;
        (void)frameSize(cut);
        (void)hasMarker(cut, 0xda);
        (void)sameTables(cut, strip, 0xdb);
        (void)sameTables(strip, cut, 0xc4);
    }
}

/* Each buffer size short of the whole output is refused, without writing
 * past it, which the address checker would report. */
TEST(Tiff2PdfJpeg, ProcessNeverWritesPastTheBuffer)
{
    const Bytes strip = wholeStrip();
    for (const tstrip_t no : {0u, 1u})
    {
        const size_t whole = process(strip, no, 2, 16).bytes.size();
        for (size_t size = 0; size < whole; size++)
        {
            EXPECT_EQ(process(strip, no, 2, 16, size).result, 0)
                << no << " " << size;
        }
    }
}

/* SOF2, progressive DCT, is not in the list of frame headers which are
 * copied, so the frame header is dropped and the output is not a decodable
 * JPEG.  tiff2pdf passes the data of a progressive JPEG TIFF through this.
 * See issue #1319. */
TEST(Tiff2PdfJpeg, ProgressiveFrameHeaderIsDropped)
{
    const Bytes strip = join(
        {soi(), dqt(), frame(0xc2, 8, 8), scanHeader(), scanData(), eoi()});
    const Stream s = process(strip, 0, 1, 8);
    EXPECT_EQ(s.result, 1);
    EXPECT_EQ(s.bytes, join({dqt(), scanHeader(), scanData()}));
}

/* -------------------------------------------------------------------- */
/* t2p_jpeg_subsampling_ok()                                             */

TEST(Tiff2PdfJpeg, SubsamplingOk)
{
    const struct
    {
        uint16_t hor;
        uint16_t ver;
        int ok;
    } cases[] = {{1, 1, 1}, {2, 1, 1}, {1, 2, 1}, {2, 2, 1},        {4, 1, 1},
                 {4, 2, 1}, {2, 4, 1}, {4, 4, 0}, {0, 1, 0},        {1, 0, 0},
                 {3, 1, 0}, {1, 3, 0}, {5, 1, 0}, {65535, 65535, 0}};
    for (const auto &c : cases)
    {
        EXPECT_EQ(t2p_jpeg_subsampling_ok(c.hor, c.ver), c.ok)
            << c.hor << "x" << c.ver;
    }
}

/* -------------------------------------------------------------------- */
/* Strips and tiles of an input                                          */

class Tiff2PdfJpegInput : public Tiff2PdfConvert
{
  protected:
    static Image jpegImage(uint32_t width, uint32_t length,
                           uint32_t rowsPerStrip)
    {
        Image image;
        image.width = width;
        image.length = length;
        image.compression = COMPRESSION_JPEG;
        image.rowsPerStrip = rowsPerStrip;
        return image;
    }

    /* Three 8 by 8 strips, or as many as @p strips. */
    void makeStrips(const std::vector<Bytes> &strips)
    {
        const uint32_t n = static_cast<uint32_t>(strips.size());
        makePage(jpegImage(8, 8 * n, 8), noTags, strips);
    }

    /* The result of t2p_jpeg_strips_share_tables(), and the strip. */
    std::pair<int, tstrip_t> share(tmsize_t limit = 0)
    {
        tstrip_t strip = 999;
        const int result = t2p_jpeg_strips_share_tables(in_, &strip, limit);
        return {result, strip};
    }
};

Bytes simpleStrip(const Bytes &quantisation = dqt(),
                  const Bytes &sof = frame(0xc0, 8, 8),
                  const Bytes &sos = scanHeader(), const Bytes &first = {})
{
    return join(
        {soi(), first, quantisation, dht(), sof, sos, scanData(), eoi()});
}

TEST_F(Tiff2PdfJpegInput, StripsWithTheSameHeadersShare)
{
    /* the height of the frame may differ */
    ASSERT_NO_FATAL_FAILURE(makeStrips(
        {simpleStrip(), simpleStrip(), simpleStrip(dqt(), frame(0xc0, 4, 8))}));
    EXPECT_EQ(share(), std::make_pair(1, tstrip_t{3}));
}

TEST_F(Tiff2PdfJpegInput, OtherTablesAndOtherHeadersAreToldApart)
{
    const struct
    {
        const char *what;
        Bytes strip;
        int result;
    } cases[] = {
        {"DQT", simpleStrip(segment(0xdb, {9, 9})), 0},
        {"DHT",
         join({soi(), dqt(), segment(0xc4, {9}), frame(0xc0, 8, 8),
               scanHeader(), scanData()}),
         0},
        {"width", simpleStrip(dqt(), frame(0xc0, 8, 9)), 2},
        {"sampling", simpleStrip(dqt(), frame(0xc0, 8, 8, {0x21})), 2},
        {"components", simpleStrip(dqt(), frame(0xc0, 8, 8, {0x11, 0x11})), 2},
        {"precision",
         simpleStrip(dqt(), join({{0xff, 0xc0, 0x00, 0x0b, 12, 0, 8, 0, 8, 1, 1,
                                   0x11, 0}})),
         2},
        {"short frames", simpleStrip(dqt(), segment(0xc0, {8, 0, 8, 0, 8})), 2},
        {"scan",
         simpleStrip(dqt(), frame(0xc0, 8, 8),
                     segment(0xda, {1, 1, 0x11, 0, 0x3f, 0})),
         2},
        {"scan length",
         simpleStrip(dqt(), frame(0xc0, 8, 8),
                     segment(0xda, {1, 1, 0, 0, 0x3f})),
         2},
        {"no frame", join({soi(), dqt(), dht(), scanHeader(), scanData()}), 2},
        {"no scan", join({soi(), dqt(), dht(), frame(0xc0, 8, 8)}), -1},
        {"garbage", {1, 2, 3}, -1},
    };
    for (const auto &c : cases)
    {
        ASSERT_NO_FATAL_FAILURE(makeStrips({simpleStrip(), c.strip}));
        EXPECT_EQ(share(), std::make_pair(c.result, tstrip_t{1})) << c.what;
    }
}

TEST_F(Tiff2PdfJpegInput, AFirstStripWhichCannotBeReadIsReported)
{
    ASSERT_NO_FATAL_FAILURE(makeStrips({{1, 2, 3}, simpleStrip()}));
    EXPECT_EQ(share(), std::make_pair(-1, tstrip_t{0}));
    ASSERT_NO_FATAL_FAILURE(makeStrips({simpleStrip(), simpleStrip()}));
    source_.failReadsAfter(0);
    EXPECT_EQ(share(), std::make_pair(-1, tstrip_t{0}));
    source_.resetFaults();
}

/* Marker segments before the scan longer than the first read of 4096 bytes
 * are read in further steps. */
TEST_F(Tiff2PdfJpegInput, LongHeadersAreReadInSteps)
{
    const Bytes comment = segment(0xfe, Bytes(5000, 'c'));
    const Bytes twoComments = join({comment, comment, comment});
    ASSERT_NO_FATAL_FAILURE(makeStrips(
        {simpleStrip(dqt(), frame(0xc0, 8, 8), scanHeader(), comment),
         simpleStrip(dqt(), frame(0xc0, 8, 8), scanHeader(), twoComments)}));
    EXPECT_EQ(share(), std::make_pair(1, tstrip_t{2}));
}

TEST_F(Tiff2PdfJpegInput, ReadingPastTheLimitFails)
{
    const Bytes comment = segment(0xfe, Bytes(5000, 'c'));
    const Bytes longStrip =
        simpleStrip(dqt(), frame(0xc0, 8, 8), scanHeader(), comment);
    ASSERT_NO_FATAL_FAILURE(makeStrips({longStrip, simpleStrip()}));
    EXPECT_EQ(share(5000), std::make_pair(-2, tstrip_t{0}));
    EXPECT_TRUE(diag_.errorsContain("bytes is forbidden. Limit is 5000. Use "
                                    "-m option to change limit"));
    ASSERT_NO_FATAL_FAILURE(makeStrips({simpleStrip(), longStrip}));
    EXPECT_EQ(share(5000), std::make_pair(-2, tstrip_t{1}));
}

/* t2p_read_tiff_data() warns and re-encodes a multi-strip image whose
 * strips do not share their headers. */
TEST_F(Tiff2PdfJpegInput, StripsWithOtherHeadersAreReencoded)
{
    const struct
    {
        const char *warning;
        Bytes strip;
    } cases[] = {
        {"strip 1 has tables other than those of the first strip",
         simpleStrip(segment(0xdb, {9}))},
        {"strip 1 has a frame or scan header other than that of the first",
         simpleStrip(dqt(), frame(0xc0, 8, 16))},
        {"the tables of strip 1 cannot be read", Bytes{1, 2, 3}},
    };
    for (const auto &c : cases)
    {
        renew();
        ASSERT_NO_FATAL_FAILURE(makeStrips({simpleStrip(), c.strip}));
        ASSERT_NO_FATAL_FAILURE(readPage());
        EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE) << c.warning;
        ASSERT_FALSE(diag_.warnings().empty());
        EXPECT_TRUE(contains(diag_.warnings().back(), c.warning))
            << diag_.warnings().back();
    }
}

TEST_F(Tiff2PdfJpegInput, HeadersOverTheLimitStopTheConversion)
{
    const Bytes comment = segment(0xfe, Bytes(5000, 'c'));
    ASSERT_NO_FATAL_FAILURE(makeStrips(
        {simpleStrip(dqt(), frame(0xc0, 8, 8), scanHeader(), comment),
         simpleStrip()}));
    t2p_->tiff_maxdatasize = 4500;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
}

/* -------------------------------------------------------------------- */
/* t2p_read_jpeg_padded_tiles()                                          */

class Tiff2PdfJpegTiles : public Tiff2PdfJpegInput
{
  protected:
    /* A 24 by 20 image of 16 by 16 tiles: two by two, the right column and
     * bottom row partial.  Each tile codes a frame of the size given. */
    void makeTiles(uint16_t width, uint16_t length, const Bytes &first = {})
    {
        const Bytes tile =
            join({soi(), first, dqt(), frame(0xc0, length, width), scanHeader(),
                  scanData(), eoi()});
        makeRawTiles(tile);
    }

    /* The same image, with the bytes of each tile given.  It is assembled
     * by hand because libtiff stores the byte counts of small tiles as
     * SHORT, which cannot hold the long tiles of some tests. */
    void makeRawTiles(const Bytes &tile)
    {
        RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
        uint32_t offsets[4] = {0, 0, 0, 0};
        for (uint32_t &offset : offsets)
        {
            offset =
                static_cast<uint32_t>(raw.addData(tile.data(), tile.size()));
        }
        const uint32_t n = static_cast<uint32_t>(tile.size());
        raw.addIfd(
            {raw.entryLong(TIFFTAG_IMAGEWIDTH, {24}),
             raw.entryLong(TIFFTAG_IMAGELENGTH, {20}),
             raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
             raw.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_JPEG}),
             raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
             raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
             raw.entryLong(TIFFTAG_TILEWIDTH, {16}),
             raw.entryLong(TIFFTAG_TILELENGTH, {16}),
             raw.entryLong(TIFFTAG_TILEOFFSETS,
                           {offsets[0], offsets[1], offsets[2], offsets[3]}),
             raw.entryLong(TIFFTAG_TILEBYTECOUNTS, {n, n, n, n})});
        closeInput();
        source_.data() = raw.bytes();
        openInput();
    }

    std::vector<std::pair<int, int>> marks()
    {
        std::vector<std::pair<int, int>> m(4);
        for (size_t i = 0; i < 4; i++)
        {
            const T2P_TILE &tile = t2p_->tiff_tiles[0].tiles_tiles[i];
            m[i] = {tile.tile_padwidth, tile.tile_padlength};
        }
        return m;
    }
};

using Marks = std::vector<std::pair<int, int>>;

TEST_F(Tiff2PdfJpegTiles, EdgeTilesCodingThePaddedSizeAreMarked)
{
    ASSERT_NO_FATAL_FAILURE(makeTiles(16, 16));
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_RAW);
    EXPECT_EQ(marks(), (Marks{{0, 0}, {1, 0}, {0, 1}, {1, 1}}));
}

TEST_F(Tiff2PdfJpegTiles, TilesOfTheSizeOfThePartInsideAreNotMarked)
{
    ASSERT_NO_FATAL_FAILURE(makeTiles(8, 4));
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(marks(), Marks(4, {0, 0}));
}

TEST_F(Tiff2PdfJpegTiles, TilesWithoutAFrameAreNotMarked)
{
    ASSERT_NO_FATAL_FAILURE(
        makeRawTiles(join({soi(), scanHeader(), scanData()})));
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(marks(), Marks(4, {0, 0}));
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
}

TEST_F(Tiff2PdfJpegTiles, TilesWhichCannotBeReadAreNotMarked)
{
    ASSERT_NO_FATAL_FAILURE(makeTiles(16, 16));
    ASSERT_NO_FATAL_FAILURE(readPage());
    source_.failReadsAfter(0);
    for (auto i = 0; i < 4; i++)
    {
        t2p_->tiff_tiles[0].tiles_tiles[i] = T2P_TILE();
    }
    t2p_read_jpeg_padded_tiles(t2p_, in_);
    source_.resetFaults();
    EXPECT_EQ(marks(), Marks(4, {0, 0}));
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
}

/* A frame header past the first 65536 bytes is found by reading more. */
TEST_F(Tiff2PdfJpegTiles, FramesAfterLongHeadersAreFound)
{
    const Bytes comment = segment(0xfe, Bytes(40000, 'c'));
    ASSERT_NO_FATAL_FAILURE(makeTiles(16, 16, join({comment, comment})));
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(marks(), (Marks{{0, 0}, {1, 0}, {0, 1}, {1, 1}}));
}

TEST_F(Tiff2PdfJpegTiles, ReadingTilesPastTheLimitFails)
{
    const Bytes comment = segment(0xfe, Bytes(40000, 'c'));
    ASSERT_NO_FATAL_FAILURE(makeTiles(16, 16, join({comment, comment})));
    t2p_->tiff_maxdatasize = 70000;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("bytes is forbidden. Limit is 70000. Use "
                                    "-m option to change limit"));
}

/* Only passed-through JPEG tiles are looked at. */
TEST_F(Tiff2PdfJpegTiles, OtherTilesAreLeftAlone)
{
    ASSERT_NO_FATAL_FAILURE(makeTiles(16, 16));
    t2p_->pdf_nopassthrough = 1;
    ASSERT_NO_FATAL_FAILURE(readPage());
    EXPECT_EQ(t2p_->pdf_transcode, T2P_TRANSCODE_ENCODE);
    EXPECT_EQ(marks(), Marks(4, {0, 0}));
}

} // namespace

#endif /* JPEG_SUPPORT */
