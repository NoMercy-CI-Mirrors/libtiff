/*
 * Command-line tests of tiff2pdf: JPEG tiles passed through, among them
 * the tiles at the edges of an image.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

class Tiff2PdfJpegPassthroughEdge : public testing::TestWithParam<PackedYcbcr>
{
};

/* The JPEG data of a tile is passed through whole, with -j as without it
 * (see Tiff2PdfJpegPassthroughEdgeDefault), and libtiff codes an edge tile
 * at the full tile size, padded past the image.  tiff2pdf declared the size
 * of the part inside the image in the image dictionary instead, and readers
 * disagreed about the stream: Poppler read its samples in order, shearing
 * every row of a right-edge tile, and Quartz scaled the whole tile into the
 * box of the edge tile, right and bottom alike (#1197).  The dictionary now
 * declares the frame, and the content stream clips the tile to its part.
 * The stream is the source tile, so the part shown is what libtiff
 * decodes. */
TEST_P(Tiff2PdfJpegPassthroughEdge, EdgeTilesShowTheirPart)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_edge_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* JPEG takes packed YCbCr in its default JPEGCOLORMODE_RAW */
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkPassthroughTiles(scratch, in, out, 0.5);
}

constexpr PackedYcbcr kPassthroughEdgeImages[] = {
    /* a full tile and a right-edge tile */
    {"Right24x16", 24, 16, 16, 2, 2, COMPRESSION_JPEG},
    /* three full tiles and a narrow right-edge tile */
    {"Right52x16", 52, 16, 16, 2, 2, COMPRESSION_JPEG},
    /* two full tiles and two bottom-edge tiles */
    {"Bottom32x21", 32, 21, 16, 2, 2, COMPRESSION_JPEG},
    /* right-edge, bottom-edge and corner tiles */
    {"Corner41x27", 41, 27, 16, 2, 2, COMPRESSION_JPEG},
    {"Corner41x27Sub21", 41, 27, 16, 2, 1, COMPRESSION_JPEG},
    {"Corner41x27Sub11", 41, 27, 16, 1, 1, COMPRESSION_JPEG},
    /* one tile, larger than the image */
    {"Small5x3", 5, 3, 16, 2, 2, COMPRESSION_JPEG},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughEdge,
                         testing::ValuesIn(kPassthroughEdgeImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* The tiles of an image written by tiffcp, whose edge tiles libtiff pads
 * with zeros: the part shown is still what libtiff decodes. */
TEST(Tiff2PdfJpegPassthroughEdgeTiffcp, EdgeTilesShowTheirPart)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_cp.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_cp.pdf");
    /* 157x151 in 64x64 tiles */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    checkPassthroughTiles(scratch, in, out, 0.5);
}

/* JPEG data is passed through without -j as well. */
TEST(Tiff2PdfJpegPassthroughEdgeDefault, EdgeTilesShowTheirPartWithoutJ)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_noj.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_noj.pdf");
    const PackedYcbcr image = {"NoJ", 41, 27, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkPassthroughTiles(scratch, in, out, 0.5, std::nullopt, {});
}

/* An image without edge tiles is written as before: no tile is clipped, and
 * each dictionary declares the tile size. */
TEST(Tiff2PdfJpegPassthroughEdgeFull, FullTilesAreNotClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_full.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_full.pdf");
    const PackedYcbcr image = {"Full", 32, 32, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkPassthroughTiles(scratch, in, out, 0.5);
    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, " re W n"));
    for (const std::pair<uint32_t, uint32_t> &size : imageSizes(pdf))
    {
        EXPECT_EQ(size.first, 16u);
        EXPECT_EQ(size.second, 16u);
    }
}

/* Write @p path, @p image tiled and JPEG-compressed like
 * writePackedYcbcr(), but with the raw data of its last tile replaced by
 * @p lastTile. */
testing::AssertionResult replaceLastTile(tifftest::ScratchFiles &scratch,
                                         const std::string &path,
                                         const PackedYcbcr &image,
                                         const std::string &lastTile)
{
    const std::string padded = scratch.add(path + "-padded.tiff");
    if (!writePackedYcbcr(padded, image, YcbcrPattern::Smooth))
    {
        return testing::AssertionFailure() << "cannot write " << padded;
    }
    const std::string tables = jpegTables(padded);
    if (tables.size() <= 4)
    {
        return testing::AssertionFailure() << padded << " has no JPEGTables";
    }
    TIFF *in = TIFFOpen(padded.c_str(), "r");
    if (in == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << padded;
    }
    const uint32_t tiles = TIFFNumberOfTiles(in);
    TIFFClose(in);

    TIFF *out = TIFFOpen(path.c_str(), "w");
    if (out == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(out, TIFFTAG_YCBCRSUBSAMPLING, image.hs, image.vs);
    TIFFSetField(out, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(out, TIFFTAG_TILEWIDTH, image.tile);
    TIFFSetField(out, TIFFTAG_TILELENGTH, image.tile);
    TIFFSetField(out, TIFFTAG_JPEGTABLES, static_cast<uint32_t>(tables.size()),
                 tables.data());
    bool written = true;
    for (uint32_t t = 0; written && t < tiles; t++)
    {
        std::string raw = t + 1 < tiles ? readRawStrile(padded, t) : lastTile;
        written = !raw.empty() &&
                  TIFFWriteRawTile(out, t, raw.data(),
                                   static_cast<tmsize_t>(raw.size())) >= 0;
    }
    TIFFClose(out);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* An edge tile whose frame is not the padded tile is not clipped: libtiff
 * reads a frame of just the part inside the image (with a warning), and
 * tiff2pdf declared that size before #1197, which was right for it. */
TEST(Tiff2PdfJpegPassthroughEdgeFrame, UnpaddedFrameIsNotClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_edge_unpadded";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Unpadded", 24, 16, 16, 2, 2, COMPRESSION_JPEG};
    /* the reference, with the edge tile padded as libtiff pads it */
    const std::string padded = scratch.add(prefix + "-ref.tiff");
    ASSERT_TRUE(writePackedYcbcr(padded, image, YcbcrPattern::Smooth));

    /* The 8x16 frame of the right-edge tile: a one-strip image of the
     * columns 16-23 of the image, from the packed samples of an
     * uncompressed twin, 12 blocks of 2x2 luma and two chroma samples
     * across and 8 down. */
    const PackedYcbcr twinImage = {"Twin", 24, 16, 0, 2, 2, COMPRESSION_NONE};
    const std::string twin = scratch.add(prefix + "-twin.tiff");
    ASSERT_TRUE(writePackedYcbcr(twin, twinImage, YcbcrPattern::Smooth));
    constexpr size_t kBlockSize = 6;
    constexpr size_t kAcross = 12;
    constexpr size_t kDown = 8;
    constexpr size_t kPartAcross = 4;
    const std::string samples = readRawStrile(twin, 0);
    ASSERT_EQ(samples.size(), kAcross * kDown * kBlockSize);
    std::string partSamples(kPartAcross * kDown * kBlockSize, '\0');
    for (size_t row = 0; row < kDown; row++)
    {
        partSamples.replace(
            row * kPartAcross * kBlockSize, kPartAcross * kBlockSize, samples,
            (row * kAcross + 8) * kBlockSize, kPartAcross * kBlockSize);
    }
    const std::string part = scratch.add(prefix + "-part.tiff");
    TIFF *tif = TIFFOpen(part.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 8);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 16);
    const bool written =
        TIFFWriteEncodedStrip(tif, 0, partSamples.data(),
                              static_cast<tmsize_t>(partSamples.size())) >= 0;
    TIFFClose(tif);
    ASSERT_TRUE(written);
    /* coded with the tables of the tiled image */
    ASSERT_EQ(jpegTables(part), jpegTables(padded));
    const std::string rawPart = readRawStrile(part, 0);
    ASSERT_FALSE(rawPart.empty());
    ASSERT_TRUE(replaceLastTile(scratch, in, image, rawPart));

    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, " re W n"));
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = imageSizes(pdf);
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_EQ(sizes[1].first, 8u);
    EXPECT_EQ(sizes[1].second, 16u);
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(padded, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    EXPECT_TRUE(
        passthroughTilesMatch(scratch, out, pdf, *expected, 16, 16, 2.0));
}

/* An edge tile whose frame cannot be read is passed through as before,
 * without a clip: tiff2pdf does not decode it, and must not fail on it. */
TEST(Tiff2PdfJpegPassthroughEdgeFrame, UnreadableFrameIsNotClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_bad.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_bad.pdf");
    const PackedYcbcr image = {"Bad", 24, 16, 16, 2, 2, COMPRESSION_JPEG};
    /* SOI, then an SOF0 segment whose length runs past the data */
    const std::string bad("\xff\xd8\xff\xc0\x00\x11\x08\x00\x10\x00\x10", 11);
    ASSERT_TRUE(replaceLastTile(scratch, in, image, bad));

    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, " re W n"));
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = imageSizes(pdf);
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_EQ(sizes[1].first, 8u);
    EXPECT_EQ(sizes[1].second, 16u);
}

/* Marker segments put before the frame of an edge tile: @p count segments
 * of the marker @p marker and the length @p length, filled with @p fill. */
struct LeadingSegments
{
    const char *name;
    unsigned char marker;
    size_t length;
    size_t count;
    char fill;
};

void PrintTo(const LeadingSegments &segments, std::ostream *os)
{
    *os << segments.name;
}

class Tiff2PdfJpegPassthroughEdgeSegments
    : public testing::TestWithParam<LeadingSegments>
{
};

/* TIFF Technical Note #2 allows marker segments such as comments,
 * application data and a restart interval before the frame of a tile.  The
 * frame of an edge tile is found after them however long they are: tiff2pdf
 * read only the first 64 KiB of the tile to find it, and so did not clip a
 * tile whose segments before the frame ran past that. */
TEST_P(Tiff2PdfJpegPassthroughEdgeSegments, FrameAfterSegmentsIsClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const LeadingSegments &segments = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_edge_seg_") + segments.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* One tile, at the right and bottom edges.  libtiff writes the byte
     * counts of two such small tiles as SHORT, and then cannot write a tile
     * over 64 KiB. */
    const PackedYcbcr image = {"Segments", 5, 3, 16, 2, 2, COMPRESSION_JPEG};
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    ASSERT_TRUE(writePackedYcbcr(reference, image, YcbcrPattern::Smooth));
    std::string tile = readRawStrile(reference, 0);
    ASSERT_GT(tile.size(), 2u);
    std::string bytes;
    for (size_t i = 0; i < segments.count; i++)
    {
        bytes += jpegSegment(segments.marker, segments.length, segments.fill);
    }
    /* after the SOI marker */
    tile.insert(2, bytes);
    ASSERT_TRUE(replaceLastTile(scratch, in, image, tile));
    /* libtiff decodes the tile as before */
    std::string error;
    const std::optional<DecodedImage> before = decodeRGBA(reference, 0, &error);
    ASSERT_TRUE(before.has_value()) << error;
    const std::optional<DecodedImage> after = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(after.has_value()) << error;
    EXPECT_EQ(before->pixels, after->pixels);
    checkPassthroughTiles(scratch, in, out, 0.5);
}

constexpr LeadingSegments kLeadingSegments[] = {
    {"Com", 0xfe, 19, 1, 'c'},
    /* a restart interval of 0: none */
    {"Dri", 0xdd, 4, 1, '\0'},
    {"App1", 0xe1, 10, 1, 'a'},
    /* the longest comment: the frame starts 65539 bytes in */
    {"LongCom", 0xfe, 65535, 1, 'c'},
    /* 80000 bytes of application data, in two segments */
    {"TwoApp1", 0xe1, 40000, 2, 'a'},
    /* 200000 bytes of application data: the tile is read three times */
    {"FourApp1", 0xe1, 50000, 4, 'a'},
};

INSTANTIATE_TEST_SUITE_P(Segments, Tiff2PdfJpegPassthroughEdgeSegments,
                         testing::ValuesIn(kLeadingSegments),
                         [](const testing::TestParamInfo<LeadingSegments> &info)
                         { return std::string(info.param.name); });

/* Write @p path, a one-tile image whose tile, at the right and bottom
 * edges, has 17 application data segments of 65535 bytes before its frame,
 * which starts past the first MiB of the tile, and its reference
 * @p reference without them.  The tile is 256x256, without subsampling, so
 * that libtiff reads the whole of it: it reads no more than ten times the
 * size of the decoded samples of a tile of over 1 MiB. */
testing::AssertionResult writeFrameAfterOneMiB(tifftest::ScratchFiles &scratch,
                                               const std::string &path,
                                               const std::string &reference)
{
    const PackedYcbcr image = {"Limit", 5, 3, 256, 1, 1, COMPRESSION_JPEG};
    if (!writePackedYcbcr(reference, image, YcbcrPattern::Smooth))
    {
        return testing::AssertionFailure() << "cannot write " << reference;
    }
    std::string tile = readRawStrile(reference, 0);
    if (tile.size() <= 2)
    {
        return testing::AssertionFailure() << "cannot read " << reference;
    }
    std::string bytes;
    for (size_t i = 0; i < 17; i++)
    {
        bytes += jpegSegment(0xe1, 65535, 'a');
    }
    /* after the SOI marker */
    tile.insert(2, bytes);
    return replaceLastTile(scratch, path, image, tile);
}

/* -m limits what tiff2pdf allocates, and so how much of an edge tile it
 * reads to find the frame.  A tile whose frame is past the limit is larger
 * than the limit itself, and tiff2pdf fails as for any tile over the limit,
 * but when it looks for the frame, before it writes the page.  It read up
 * to the whole tile, past the limit, and failed only when it came to write
 * the tile. */
TEST(Tiff2PdfJpegPassthroughEdgeLimit, FramePastTheLimitFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_edge_limit";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeFrameAfterOneMiB(scratch, in, reference));

    const ToolResult result =
        runTool("tiff2pdf", {"-j", "-m", "1", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_NE(result.exitCode, 0);
    EXPECT_TRUE(tifftest::contains(result.errors, "Limit is 1048576"))
        << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "Use -m option"))
        << result.errors;
    /* nothing of the page, which writes the dictionary of the tile before
     * its data */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/Subtype /Image"))
        << result.errors;
}

/* The same tile is clipped as usual when the limit allows for it. */
TEST(Tiff2PdfJpegPassthroughEdgeLimit, FrameWithinTheLimitIsClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_edge_limit2";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeFrameAfterOneMiB(scratch, in, reference));
    /* libtiff decodes the tile as before */
    std::string error;
    const std::optional<DecodedImage> expected =
        decodeRGBA(reference, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const std::optional<DecodedImage> after = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(after.has_value()) << error;
    EXPECT_EQ(expected->pixels, after->pixels);
    checkPassthroughTiles(scratch, in, out, 0.5, expected, {"-j", "-m", "2"});
}

class Tiff2PdfJpegPassthroughOwnTables
    : public testing::TestWithParam<PackedYcbcr>
{
};

/* With JPEGTABLESMODE 0, each tile holds its own tables and the image has
 * no JPEGTables, which TIFF Technical Note #2 allows.  Each tile is then a
 * whole JPEG stream, and is passed through unchanged, its edge tiles
 * clipped as those of other images.  tiff2pdf read a tile only with
 * JPEGTables, and wrote every image as an empty stream (#1242). */
TEST_P(Tiff2PdfJpegPassthroughOwnTables, TilesArePassedThroughWhole)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_own_tables_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* neither JPEGTABLESMODE_QUANT nor JPEGTABLESMODE_HUFF */
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, false,
                                 nullptr, 0, 0));
    ASSERT_TRUE(jpegTables(in).empty());
    checkPassthroughTiles(scratch, in, out, 0.5);
    const std::vector<std::string> streams = imageStreams(slurpFile(out));
    for (size_t t = 0; t < streams.size(); t++)
    {
        /* the raw tile, then the end of line before endstream */
        const std::string raw = readRawStrile(in, static_cast<uint32_t>(t));
        ASSERT_FALSE(raw.empty()) << "tile " << t;
        EXPECT_TRUE(streams[t].compare(0, raw.size(), raw) == 0 &&
                    streams[t].size() <= raw.size() + 2)
            << "tile " << t << ": a stream of " << streams[t].size()
            << " bytes is not the raw tile of " << raw.size() << " bytes";
    }
}

constexpr PackedYcbcr kOwnTablesImages[] = {
    /* full tiles only */
    {"Full32x32", 32, 32, 16, 2, 2, COMPRESSION_JPEG},
    /* a full tile and a right-edge tile */
    {"Right24x16", 24, 16, 16, 2, 2, COMPRESSION_JPEG},
    /* right-edge, bottom-edge and corner tiles */
    {"Corner41x27", 41, 27, 16, 2, 2, COMPRESSION_JPEG},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughOwnTables,
                         testing::ValuesIn(kOwnTablesImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* A tiled image of JPEG data coded as RGB (PhotometricInterpretation RGB),
 * with the JPEGTABLESMODE @p tablesMode. */
struct RgbJpegTiles
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint32_t tile; /* square tile size */
    int tablesMode;
};

void PrintTo(const RgbJpegTiles &image, std::ostream *os) { *os << image.name; }

/* Write @p image to @p path.  Each channel varies across the image in its
 * own way, the padding of the edge tiles too, so that the samples shown
 * transformed from YCbCr, or in another order, differ from them. */
testing::AssertionResult writeRgbJpegTiles(const std::string &path,
                                           const RgbJpegTiles &image)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, image.tablesMode);
    TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tile);
    TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tile);
    const tmsize_t size = TIFFTileSize(tif);
    const uint32_t count = TIFFNumberOfTiles(tif);
    const uint32_t across = (image.width + image.tile - 1) / image.tile;
    const auto clamp = [](int value)
    { return static_cast<unsigned char>(std::clamp(value, 0, 255)); };
    std::vector<unsigned char> data(static_cast<size_t>(size));
    bool written = size > 0;
    for (uint32_t t = 0; written && t < count; t++)
    {
        const int ox = static_cast<int>((t % across) * image.tile);
        const int oy = static_cast<int>((t / across) * image.tile);
        for (size_t p = 0; p * 3 + 2 < data.size(); p++)
        {
            const int x = ox + static_cast<int>(p % image.tile);
            const int y = oy + static_cast<int>(p / image.tile);
            data[p * 3] = clamp(200 + x - y);
            data[p * 3 + 1] = clamp(30 + y + x / 2);
            data[p * 3 + 2] = clamp(70 + 2 * y - x / 2);
        }
        written = TIFFWriteEncodedTile(tif, t, data.data(), size) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

class Tiff2PdfJpegPassthroughRgb : public testing::TestWithParam<RgbJpegTiles>
{
};

/* The JPEG data of an image with PhotometricInterpretation RGB codes the R,
 * G and B samples themselves, which the DCTDecode filter of a PDF reader
 * must show as they are.  Its tiles are passed through, as other JPEG tiles
 * are, but their image dictionaries gave /ColorTransform 1, so that every
 * tile was shown transformed from YCbCr, in the wrong colours: with
 * JPEGTables (#1241), and once tiles that carry their own tables were
 * passed through, those too.  (Strips carry an Adobe APP14 marker, which
 * says how to show them: Tiff2PdfJpegPassthrough.RgbMultiStrip.) */
TEST_P(Tiff2PdfJpegPassthroughRgb, TilesShowTheirColours)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const RgbJpegTiles &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_rgb_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeRgbJpegTiles(in, image));
    ASSERT_EQ(jpegTables(in).empty(), image.tablesMode == 0);
    {
        SCOPED_TRACE("-j");
        checkPassthroughTiles(scratch, in, scratch.add(prefix + "-j.pdf"), 0.5);
    }
    {
        SCOPED_TRACE("without -j");
        checkPassthroughTiles(scratch, in, scratch.add(prefix + ".pdf"), 0.5,
                              std::nullopt, {});
    }
}

constexpr RgbJpegTiles kRgbJpegTiles[] = {
    /* full tiles only, with JPEGTables */
    {"Full32x32", 32, 32, 16, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    /* a full tile and a right-edge tile, the tables in each tile, and as
     * JPEGTables of the quantisation tables or of both */
    {"Right24x16OwnTables", 24, 16, 16, 0},
    {"Right24x16Quant", 24, 16, 16, JPEGTABLESMODE_QUANT},
    {"Right24x16", 24, 16, 16, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    /* right-edge, bottom-edge and corner tiles */
    {"Corner41x27OwnTables", 41, 27, 16, 0},
    {"Corner41x27", 41, 27, 16, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughRgb,
                         testing::ValuesIn(kRgbJpegTiles),
                         [](const testing::TestParamInfo<RgbJpegTiles> &info)
                         { return std::string(info.param.name); });

} // namespace
