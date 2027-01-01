/*
 * Command-line tests of tiff2pdf: JPEG strips with tables or headers of
 * their own, and tiles passed through with an orientation.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* ------------------- JPEG strips and their tables -------------------- */

/* The warning of tiff2pdf when the strips of an image cannot be passed
 * through as one JPEG stream because strip 1 has other tables. */
constexpr const char *kOwnStripTablesWarning =
    "strip 1 has tables other than those of the first strip, re-encoding it";

/* The warning when strip 1 has the same tables as the first strip, but its
 * frame or scan header selects others, or otherwise differs. */
constexpr const char *kOtherStripHeaderWarning =
    "strip 1 has a frame or scan header other than that of the first strip, "
    "re-encoding it";

/* The entropy-coded data of the JPEG stream @p jpeg: what follows the
 * header of its scan, without the EOI marker at its end.  Empty if no scan
 * is found. */
std::string jpegScanData(const std::string &jpeg)
{
    size_t i = 2;
    while (i + 4 <= jpeg.size() && static_cast<unsigned char>(jpeg[i]) == 0xff)
    {
        const auto marker = static_cast<unsigned char>(jpeg[i + 1]);
        const size_t length =
            (static_cast<size_t>(static_cast<unsigned char>(jpeg[i + 2]))
             << 8) |
            static_cast<unsigned char>(jpeg[i + 3]);
        i += 2 + length;
        if (marker == 0xda)
        {
            if (i > jpeg.size())
            {
                break;
            }
            size_t end = jpeg.size();
            if (end >= i + 2 && jpeg.compare(end - 2, 2, "\xff\xd9") == 0)
            {
                end -= 2;
            }
            return jpeg.substr(i, end - i);
        }
    }
    return std::string();
}

/* Write @p path, a JPEG-compressed YCbCr image subsampled 2x2, @p width
 * by 40, with the JPEGTables @p tables (none if empty) and the raw strips
 * @p strips of @p rowsPerStrip rows. */
testing::AssertionResult
writeRawJpegStrips(const std::string &path, uint32_t rowsPerStrip,
                   const std::string &tables,
                   const std::vector<std::string> &strips, uint32_t width = 24)
{
    TIFF *out = TIFFOpen(path.c_str(), "w");
    if (out == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, 40);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(out, TIFFTAG_YCBCRSUBSAMPLING, 2, 2);
    TIFFSetField(out, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, rowsPerStrip);
    if (!tables.empty())
    {
        TIFFSetField(out, TIFFTAG_JPEGTABLES,
                     static_cast<uint32_t>(tables.size()), tables.data());
    }
    bool written = true;
    for (size_t s = 0; written && s < strips.size(); s++)
    {
        std::string raw = strips[s];
        written = TIFFWriteRawStrip(out, static_cast<uint32_t>(s), raw.data(),
                                    static_cast<tmsize_t>(raw.size())) >= 0;
    }
    TIFFClose(out);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* Convert the 24x40 JPEG strip image @p in with -j, and check that the JPEG
 * stream of the PDF shows its RGBA rendering, within the loss of a
 * re-encoding.  If @p passedThrough is set, the strips must be passed
 * through as one stream: the scan data of each strip, joined by restart
 * markers.  Otherwise the image must be re-encoded, with the warning that
 * strip 1 has other tables. */
void checkStripTables(tifftest::ScratchFiles &scratch,
                      const std::string &prefix, const std::string &in,
                      bool passedThrough,
                      const char *warning = kOwnStripTablesWarning,
                      double tolerance = 2.0)
{
    const std::string out = scratch.add(prefix + ".pdf");
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    if (passedThrough)
    {
        EXPECT_TRUE(result.errors.empty()) << result.errors;
    }
    else
    {
        EXPECT_TRUE(tifftest::contains(result.errors, warning))
            << "stderr: " << result.errors;
    }

    const std::string pdf = slurpFile(out);
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    const std::string stream = pdf.substr(start, length);
    const auto *jpeg = reinterpret_cast<const unsigned char *>(stream.data());
    StripLayout source;
    ASSERT_TRUE(readStripLayout(in, source));
    if (passedThrough)
    {
        EXPECT_TRUE(checkJpegStructure(jpeg, length, source.strips, false));
        for (uint32_t s = 0; s < source.strips; s++)
        {
            const std::string scan = jpegScanData(readRawStrile(in, s));
            ASSERT_FALSE(scan.empty()) << "strip " << s;
            EXPECT_TRUE(tifftest::contains(stream, scan))
                << "the scan data of strip " << s << " is not passed through";
        }
    }
    else
    {
        /* one scan, without the restart markers that join strips */
        EXPECT_TRUE(checkJpegStructure(jpeg, length, 1, false));
    }

    StripLayout frame;
    ASSERT_TRUE(readJpegFrame(jpeg, length, frame));
    const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
    ASSERT_TRUE(wrapJpegStream(wrapped, frame, jpeg, length));
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const std::optional<DecodedImage> actual = decodeRGBA(wrapped, 0, &error);
    ASSERT_TRUE(actual.has_value()) << error;
    ASSERT_EQ(actual->width, expected->width);
    ASSERT_EQ(actual->height, expected->height);
    EXPECT_LE(meanChannelDifference(*expected, 0, 0, *actual, expected->width,
                                    expected->height),
              tolerance)
        << "mean channel difference from the source";
}

std::string tablesModeName(const testing::TestParamInfo<int> &info)
{
    return "Mode" + std::to_string(info.param);
}

class Tiff2PdfJpegStripTables : public testing::TestWithParam<int>
{
};

/* The JPEG data of the strips of an image is passed through as one stream:
 * the tables and frame of the first strip, then the scan data of every
 * strip, joined by restart markers.  Tables cannot change within a scan, so
 * the later strips are decoded with the tables of the first.  libtiff codes
 * each strip with its own Huffman tables when JPEGTABLESMODE does not
 * include JPEGTABLESMODE_HUFF: 0, or 1, which GDAL writes by default.  Such
 * an image is re-encoded instead (#1243). */
TEST_P(Tiff2PdfJpegStripTables, JpegOutputShowsTheImage)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_jpeg_strip_tables_" + std::to_string(GetParam());
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Strips", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, false,
                                 nullptr, 16, GetParam()));
    checkStripTables(scratch, prefix, in, false);
}

/* Without -j, the image re-encoded is written uncompressed: the RGBA
 * rendering of the source. */
TEST_P(Tiff2PdfJpegStripTables, DefaultOutputIsTheRgbaRendering)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_jpeg_strip_tables_rgb_" + std::to_string(GetParam());
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Strips", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, false,
                                 nullptr, 16, GetParam()));
    checkRgbConversion(in, out, {});
}

INSTANTIATE_TEST_SUITE_P(Modes, Tiff2PdfJpegStripTables, testing::Values(0, 1),
                         tablesModeName);

/* Strips coded with the tables in JPEGTables (JPEGTABLESMODE 3, the
 * default) are still passed through. */
TEST(Tiff2PdfJpegStripTablesShared, StripsArePassedThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_strip_tables_3";
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Strips", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, false,
                                 nullptr, 16, 3));
    ASSERT_FALSE(jpegTables(in).empty());
    checkStripTables(scratch, prefix, in, true);
}

/* So is a single strip with its own tables: it is a whole JPEG stream. */
TEST(Tiff2PdfJpegStripTablesShared, SingleStripIsPassedThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_strip_tables_single";
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Strip", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, false,
                                 nullptr, 0, 0));
    ASSERT_TRUE(jpegTables(in).empty());
    checkStripTables(scratch, prefix, in, true);
}

/* How the strips of a JPEGTABLESMODE 3 image are rewritten: with the
 * tables of JPEGTables in every strip instead, after @p comments comments
 * of @p commentLength bytes in the later strips, and with the first
 * quantisation value of the second strip doubled if @p otherQuant is set. */
struct RepeatedTables
{
    const char *name;
    size_t comments;
    size_t commentLength;
    bool otherQuant;
};

void PrintTo(const RepeatedTables &tables, std::ostream *os)
{
    *os << tables.name;
}

class Tiff2PdfJpegStripTablesRepeated
    : public testing::TestWithParam<RepeatedTables>
{
};

/* A writer may define the same tables in every strip, which is valid to
 * pass through, however far into the strip they are; strips with other
 * tables are re-encoded.  The strips hold all the tables, so the image has
 * no JPEGTables: Technical Note 2 does not allow a strip to redefine a
 * table of JPEGTables. */
TEST_P(Tiff2PdfJpegStripTablesRepeated, OnlyOtherTablesAreReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const RepeatedTables &repeated = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_strip_tables_") + repeated.name;
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Strips", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(reference, image, YcbcrPattern::Smooth, false,
                                 nullptr, 16, 3));
    const std::string tables = jpegTables(reference);
    ASSERT_GT(tables.size(), 4u);
    /* the DQT and DHT segments, without SOI and EOI */
    const std::string segments = tables.substr(2, tables.size() - 4);
    ASSERT_EQ(segments.compare(0, 2, "\xff\xdb"), 0);
    std::string comments;
    for (size_t c = 0; c < repeated.comments; c++)
    {
        comments += jpegSegment(0xfe, repeated.commentLength, 'c');
    }
    std::vector<std::string> strips;
    for (uint32_t s = 0; s < 3; s++)
    {
        std::string strip = readRawStrile(reference, s);
        ASSERT_GT(strip.size(), 2u);
        std::string own = segments;
        if (repeated.otherQuant && s == 1)
        {
            /* after the marker, the length, and the precision and number
             * of the table */
            const auto q = static_cast<unsigned char>(own[5]);
            own[5] = static_cast<char>(q < 128 ? 2 * q : 255);
        }
        strip.insert(2, (s > 0 ? comments : std::string()) + own);
        strips.push_back(strip);
    }
    ASSERT_TRUE(writeRawJpegStrips(in, 16, std::string(), strips));
    checkStripTables(scratch, prefix, in, !repeated.otherQuant);
}

constexpr RepeatedTables kRepeatedTables[] = {
    {"Same", 0, 0, false},
    /* the quantisation tables of the second strip differ */
    {"OtherQuant", 0, 0, true},
    /* 12000 bytes of comments before the tables of the later strips, whose
     * start is then read three times */
    {"SameAfterComments", 2, 6000, false},
    {"OtherQuantAfterComments", 2, 6000, true},
};

INSTANTIATE_TEST_SUITE_P(Tables, Tiff2PdfJpegStripTablesRepeated,
                         testing::ValuesIn(kRepeatedTables),
                         [](const testing::TestParamInfo<RepeatedTables> &info)
                         { return std::string(info.param.name); });

/* The offset of the marker code (after 0xff) of the first segment with the
 * marker @p marker before the scan of the JPEG data @p jpeg, or of the scan
 * header if @p marker is 0xda; 0 if there is none. */
size_t jpegSegmentAt(const std::string &jpeg, unsigned char marker)
{
    size_t i = 2;
    while (i + 4 <= jpeg.size() && static_cast<unsigned char>(jpeg[i]) == 0xff)
    {
        const auto code = static_cast<unsigned char>(jpeg[i + 1]);
        if (code == marker)
        {
            return i + 1;
        }
        if (code == 0xda)
        {
            break;
        }
        i += 2 + ((static_cast<size_t>(static_cast<unsigned char>(jpeg[i + 2]))
                   << 8) |
                  static_cast<unsigned char>(jpeg[i + 3]));
    }
    return 0;
}

/* How the frame or scan header of the second strip is changed: the byte at
 * @p offset after the marker code of the segment @p marker is set to
 * @p value. */
struct OtherSelector
{
    const char *name;
    unsigned char marker;
    size_t offset;
    unsigned char value;
    /* The mean channel difference allowed for the re-encoding: the chroma
     * of the second strip decoded with the luma Huffman tables is noise,
     * which loses more when re-encoded than the smooth image. */
    double tolerance;
};

void PrintTo(const OtherSelector &selector, std::ostream *os)
{
    *os << selector.name;
}

class Tiff2PdfJpegStripSelectors : public testing::TestWithParam<OtherSelector>
{
};

/* The strips are passed through with the frame and scan headers of the
 * first strip, so a later strip with the same tables must also select the
 * same ones: the second strip here has every table of the first, but takes
 * another for the chroma components.  It is re-encoded. */
TEST_P(Tiff2PdfJpegStripSelectors, OtherSelectorsAreReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const OtherSelector &selector = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_strip_selectors_") + selector.name;
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Strips", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(reference, image, YcbcrPattern::Smooth, false,
                                 nullptr, 16, 3));
    const std::string tables = jpegTables(reference);
    ASSERT_GT(tables.size(), 4u);
    /* the DQT and DHT segments, without SOI and EOI */
    const std::string segments = tables.substr(2, tables.size() - 4);
    std::vector<std::string> strips;
    for (uint32_t s = 0; s < 3; s++)
    {
        std::string strip = readRawStrile(reference, s);
        ASSERT_GT(strip.size(), 2u);
        strip.insert(2, segments);
        if (s == 1)
        {
            const size_t at = jpegSegmentAt(strip, selector.marker);
            ASSERT_NE(at, 0u);
            ASSERT_LT(at + selector.offset, strip.size());
            ASSERT_NE(static_cast<unsigned char>(strip[at + selector.offset]),
                      selector.value);
            strip[at + selector.offset] = static_cast<char>(selector.value);
        }
        strips.push_back(strip);
    }
    ASSERT_TRUE(writeRawJpegStrips(in, 16, std::string(), strips));
    checkStripTables(scratch, prefix, in, false, kOtherStripHeaderWarning,
                     selector.tolerance);

    /* It is re-encoded exactly as when re-encoding is forced with -n. */
    const std::string forced = scratch.add(prefix + "-forced.pdf");
    const ToolResult result =
        runTool("tiff2pdf", {"-n", "-j", "-o", forced, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(prefix + ".pdf");
    const std::string forcedPdf = slurpFile(forced);
    size_t start = 0;
    size_t length = 0;
    size_t forcedStart = 0;
    size_t forcedLength = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    ASSERT_TRUE(findJpegInPdf(forcedPdf, forcedStart, forcedLength));
    EXPECT_EQ(pdf.substr(start, length),
              forcedPdf.substr(forcedStart, forcedLength));
}

/* Offsets from the marker code.  The frame header: the marker code (1),
 * length (2), precision (1), height (2), width (2) and number of components
 * (1), then per component its identifier, sampling factors and quantisation
 * table (1 each).  The scan header: the marker code (1), length (2) and
 * number of components (1), then per component its identifier and DC and AC
 * Huffman tables (1 each). */
constexpr OtherSelector kOtherSelectors[] = {
    /* the second (Cb) component takes the luma quantisation table */
    {"Quantisation", 0xc0, 1 + 2 + 1 + 2 + 2 + 1 + 3 + 2, 0x00, 2.0},
    /* ... the luma DC Huffman table, keeping the chroma AC one */
    {"HuffmanDc", 0xda, 1 + 2 + 1 + 2 + 1, 0x01, 4.0},
    /* ... the luma AC Huffman table, keeping the chroma DC one */
    {"HuffmanAc", 0xda, 1 + 2 + 1 + 2 + 1, 0x10, 4.0},
};

INSTANTIATE_TEST_SUITE_P(Selectors, Tiff2PdfJpegStripSelectors,
                         testing::ValuesIn(kOtherSelectors),
                         [](const testing::TestParamInfo<OtherSelector> &info)
                         { return std::string(info.param.name); });

class Tiff2PdfJpegStripTablesTruncated : public testing::TestWithParam<uint32_t>
{
};

/* A strip whose segments before the scan run past its end cannot be shown
 * to have the tables of the first strip, and the image is re-encoded rather
 * than passed through.  libtiff cannot decode that strip either. */
TEST_P(Tiff2PdfJpegStripTablesTruncated, TruncatedStripIsNotPassedThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const uint32_t truncated = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_strip_tables_truncated_" +
                               std::to_string(truncated);
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Strips", 24, 40, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(reference, image, YcbcrPattern::Smooth, false,
                                 nullptr, 16, 3));
    std::vector<std::string> strips = {readRawStrile(reference, 0),
                                       readRawStrile(reference, 1),
                                       readRawStrile(reference, 2)};
    /* SOI, then a DHT segment whose length runs past the strip */
    strips[truncated] = std::string("\xff\xd8\xff\xc4\x01\x00\x00", 7);
    ASSERT_TRUE(writeRawJpegStrips(in, 16, jpegTables(reference), strips));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    const std::string warning = "the tables of strip " +
                                std::to_string(truncated) +
                                " cannot be read, re-encoding it";
    EXPECT_TRUE(tifftest::contains(result.errors, warning))
        << "stderr: " << result.errors;
}

INSTANTIATE_TEST_SUITE_P(Strips, Tiff2PdfJpegStripTablesTruncated,
                         testing::Values<uint32_t>(0, 1, 2),
                         [](const testing::TestParamInfo<uint32_t> &info)
                         { return "Strip" + std::to_string(info.param); });

/* Write @p path, a JPEGTABLESMODE 3 image of three strips whose strip
 * @p strip has 17 comments of 65535 bytes before its scan, which starts
 * past the first MiB of the strip, from the reference @p reference.  It is
 * 512 pixels wide: libtiff writes the byte counts of narrower strips as
 * SHORT, and then cannot write that strip. */
testing::AssertionResult writeScanAfterOneMiB(const std::string &path,
                                              const std::string &reference,
                                              uint32_t strip)
{
    const PackedYcbcr image = {"Strips", 512, 40, 0, 2, 2, COMPRESSION_JPEG};
    if (!writePackedYcbcr(reference, image, YcbcrPattern::Smooth, false,
                          nullptr, 16, 3))
    {
        return testing::AssertionFailure() << "cannot write " << reference;
    }
    std::vector<std::string> strips = {readRawStrile(reference, 0),
                                       readRawStrile(reference, 1),
                                       readRawStrile(reference, 2)};
    if (strips[strip].size() <= 2)
    {
        return testing::AssertionFailure() << "cannot read " << reference;
    }
    std::string comments;
    for (size_t c = 0; c < 17; c++)
    {
        comments += jpegSegment(0xfe, 65535, 'c');
    }
    /* after the SOI marker */
    strips[strip].insert(2, comments);
    return writeRawJpegStrips(path, 16, jpegTables(reference), strips,
                              image.width);
}

class Tiff2PdfJpegStripTablesLimit : public testing::TestWithParam<uint32_t>
{
};

/* -m limits what tiff2pdf allocates, and so how much of a strip it reads to
 * find its tables.  A strip whose scan is past the limit is larger than the
 * limit itself, and tiff2pdf fails as for any image whose data passed
 * through is over the limit, but when it reads the tables, before it writes
 * the page.  It read up to the whole strip, past the limit, and failed only
 * when it came to write the image. */
TEST_P(Tiff2PdfJpegStripTablesLimit, ScanPastTheLimitFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_jpeg_strip_tables_limit_" + std::to_string(GetParam());
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeScanAfterOneMiB(in, reference, GetParam()));

    const ToolResult result =
        runTool("tiff2pdf", {"-j", "-m", "1", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_NE(result.exitCode, 0);
    EXPECT_TRUE(tifftest::contains(result.errors, "Limit is 1048576"))
        << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "Use -m option"))
        << result.errors;
    /* nothing of the page, which writes the dictionary of the image before
     * its data */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/Subtype /Image"))
        << result.errors;
}

/* The same strips are passed through when the limit allows for them: the
 * comments define no tables. */
TEST_P(Tiff2PdfJpegStripTablesLimit, ScanWithinTheLimitIsPassedThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_jpeg_strip_tables_limit2_" + std::to_string(GetParam());
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeScanAfterOneMiB(in, reference, GetParam()));

    const ToolResult result =
        runTool("tiff2pdf", {"-j", "-m", "2", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(result.errors.empty()) << result.errors;
    const std::string pdf = slurpFile(out);
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    const std::string stream = pdf.substr(start, length);
    EXPECT_TRUE(checkJpegStructure(
        reinterpret_cast<const unsigned char *>(stream.data()), length, 3,
        false));
    for (uint32_t s = 0; s < 3; s++)
    {
        const std::string scan = jpegScanData(readRawStrile(in, s));
        ASSERT_FALSE(scan.empty()) << "strip " << s;
        EXPECT_TRUE(tifftest::contains(stream, scan))
            << "the scan data of strip " << s << " is not passed through";
    }
}

/* the first strip, whose tables the others are compared with, and a later
 * strip */
INSTANTIATE_TEST_SUITE_P(Strips, Tiff2PdfJpegStripTablesLimit,
                         testing::Values<uint32_t>(0, 1),
                         [](const testing::TestParamInfo<uint32_t> &info)
                         { return "Strip" + std::to_string(info.param); });

class Tiff2PdfJpegPassthroughOrientation
    : public testing::TestWithParam<uint16_t>
{
};

/* The clip is drawn inside the placement of the tile, which applies the
 * orientation: each tile is placed as the tile of an RGB image with the
 * same geometry and orientation, and an edge tile then clipped in its unit
 * square, so the page shows the clipped tile oriented like the others. */
TEST_P(Tiff2PdfJpegPassthroughOrientation, EdgeTilesAreClippedInPlace)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const uint16_t orientation = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_jpeg_edge_orient_" + std::to_string(orientation);
    const std::string topLeft = scratch.add(prefix + "_o1.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Oriented", 41, 27, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(topLeft, image, YcbcrPattern::Smooth));
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    const ToolResult set = runTool(
        "tiffset", {"-s", "Orientation", std::to_string(orientation), in});
    ASSERT_EQ(set.exitCode, 0) << set.errors;

    /* the stream is in file order: the RGBA rendering of the orientation-1
     * copy */
    std::string error;
    const std::optional<DecodedImage> fileOrder =
        decodeRGBA(topLeft, 0, &error);
    ASSERT_TRUE(fileOrder.has_value()) << error;
    checkPassthroughTiles(scratch, in, out, 0.5, fileOrder);

    const std::string control = scratch.add(prefix + "-control.tiff");
    const std::string controlPdf = scratch.add(prefix + "-control.pdf");
    ASSERT_TRUE(writeRgbControl(control, image.width, image.length, image.tile,
                                image.tile, orientation));
    const ToolResult result = runTool("tiff2pdf", {"-o", controlPdf, control});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::vector<std::string> expected =
        pagePlacements(slurpFile(controlPdf));
    const std::vector<std::string> actual = pagePlacements(slurpFile(out));
    ASSERT_EQ(actual.size(), expected.size());
    for (size_t t = 0; t < actual.size(); t++)
    {
        const std::optional<TilePlacement> a = parsePlacement(actual[t]);
        const std::optional<TilePlacement> e = parsePlacement(expected[t]);
        ASSERT_TRUE(a.has_value()) << actual[t];
        ASSERT_TRUE(e.has_value()) << expected[t];
        EXPECT_EQ(a->box, e->box) << "tile " << t;
        EXPECT_FALSE(e->clipped) << "tile " << t;
        /* tiles 2 and 5 are at the right edge, 3, 4 and 5 at the bottom */
        EXPECT_EQ(a->clipped, t % 3 == 2 || t >= 3) << "tile " << t;
    }
}

INSTANTIATE_TEST_SUITE_P(Orientations, Tiff2PdfJpegPassthroughOrientation,
                         testing::Values<uint16_t>(2, 3, 4, 5, 6, 7, 8),
                         orientationTestName);

} // namespace
