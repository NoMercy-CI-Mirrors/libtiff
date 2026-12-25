/*
 * Command-line tests of tiff2pdf: input which it does not support, and
 * malformed input.
 */

#include "tif_config.h"
#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* An image of a class tiff2pdf does not support fails with a diagnostic
 * naming the reason. */
struct Unsupported
{
    const char *name;
    uint16_t photometric;
    uint16_t bps;
    uint16_t spp;
    uint16_t planar;
    void (*tags)(TIFF *);
    const char *message;
};

void PrintTo(const Unsupported &u, std::ostream *os) { *os << u.name; }

void paletteTags(TIFF *tif) { setColorMap(tif, 8, 257); }

void indexedTags(TIFF *tif)
{
    TIFFSetField(tif, TIFFTAG_INDEXED, 1);
    setColorMap(tif, 8, 257);
}

constexpr Unsupported kUnsupported[] = {
    {"SixteenBits", PHOTOMETRIC_MINISBLACK, 16, 1, PLANARCONFIG_CONTIG, nullptr,
     "with 16 bits per sample"},
    {"FiveSamples", PHOTOMETRIC_RGB, 8, 5, PLANARCONFIG_CONTIG, nullptr,
     "with 5 samples per pixel"},
    {"FloatSamples", PHOTOMETRIC_MINISBLACK, 8, 1, PLANARCONFIG_CONTIG,
     [](TIFF *tif)
     { TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP); },
     "with sample format 3"},
    {"SeparateFourBits", PHOTOMETRIC_RGB, 4, 3, PLANARCONFIG_SEPARATE, nullptr,
     "with separated planar configuration and 4 bits per sample"},
    {"RgbTwoSamples", PHOTOMETRIC_RGB, 8, 2, PLANARCONFIG_CONTIG, nullptr,
     "with 2 samples per pixel"},
    {"FourBitAssociatedAlpha", PHOTOMETRIC_RGB, 4, 4, PLANARCONFIG_CONTIG,
     associatedAlpha, "No support for BitsPerSample=4 for RGBA"},
    {"FourBitUnassociatedAlpha", PHOTOMETRIC_RGB, 4, 4, PLANARCONFIG_CONTIG,
     unassociatedAlpha, "No support for BitsPerSample=4 for RGBA"},
    {"PaletteThreeSamples", PHOTOMETRIC_PALETTE, 8, 3, PLANARCONFIG_CONTIG,
     paletteTags, "with not one sample per pixel"},
    {"InkSet", PHOTOMETRIC_SEPARATED, 8, 4, PLANARCONFIG_CONTIG,
     [](TIFF *tif) { TIFFSetField(tif, TIFFTAG_INKSET, INKSET_MULTIINK); },
     "because its inkset is not CMYK"},
    {"SeparatedThreeSamples", PHOTOMETRIC_SEPARATED, 8, 3, PLANARCONFIG_CONTIG,
     nullptr, "because it has 3 samples per pixel"},
    /* See issue #1319.  An indexed CMYK
     * image can never be converted: a ColorMap holds three curves, and
     * four are asked for. */
    {"IndexedCmyk", PHOTOMETRIC_SEPARATED, 8, 1, PLANARCONFIG_CONTIG,
     indexedTags, "Error getting 4 components from color map"},
    {"IndexedCmykFourSamples", PHOTOMETRIC_SEPARATED, 8, 4, PLANARCONFIG_CONTIG,
     indexedTags, "No support for palettized CMYK image"},
    {"CieLabOneSample", PHOTOMETRIC_CIELAB, 8, 1, PLANARCONFIG_CONTIG, nullptr,
     "Unsupported samplesperpixel = 1 for CIELAB"},
    {"CieLabFourBits", PHOTOMETRIC_CIELAB, 4, 3, PLANARCONFIG_CONTIG, nullptr,
     "Invalid bitspersample = 4 for CIELAB"},
    {"ItuLabOneSample", PHOTOMETRIC_ITULAB, 8, 1, PLANARCONFIG_CONTIG, nullptr,
     "Unsupported samplesperpixel = 1 for ITULAB"},
    {"ItuLabFourBits", PHOTOMETRIC_ITULAB, 4, 3, PLANARCONFIG_CONTIG, nullptr,
     "Invalid bitspersample = 4 for ITULAB"},
};

class Tiff2PdfUnsupported : public testing::TestWithParam<Unsupported>
{
};

TEST_P(Tiff2PdfUnsupported, FailsWithItsDiagnostic)
{
    const Unsupported &u = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix = std::string("tool_tiff2pdf_bad_") + u.name;
    Img image;
    image.photometric = u.photometric;
    image.bps = u.bps;
    image.spp = u.spp;
    image.planar = u.planar;
    const Conversion out =
        convertImage(scratch, prefix, image, {},
                     u.tags != nullptr ? TagSetup(u.tags) : TagSetup());
    EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(out.result.errors, u.message))
        << out.result.errors;
    EXPECT_TRUE(tifftest::contains(
        out.result.errors, "An error occurred creating output PDF file"))
        << out.result.errors;
}

INSTANTIATE_TEST_SUITE_P(Classes, Tiff2PdfUnsupported,
                         testing::ValuesIn(kUnsupported),
                         [](const testing::TestParamInfo<Unsupported> &info)
                         { return std::string(info.param.name); });

/* JPEG data in separate planes is refused. */
TEST(Tiff2PdfBadInput, SeparateJpegPlanesFail)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    Img image = rgbImage();
    image.planar = PLANARCONFIG_SEPARATE;
    image.compression = COMPRESSION_JPEG;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_sepjpeg", image, {});
    EXPECT_EQ(out.result.exitCode, 1);
    EXPECT_TRUE(tifftest::contains(
        out.result.errors,
        "with JPEG compression and separated planar configuration"))
        << out.result.errors;
}

/* A hand-built image of 16x12 8-bit samples, for what libtiff would not
 * write.  The strip data follow the IFD, so that they can be cut short. */
struct RawImage
{
    uint32_t width = 16;
    uint32_t length = 12;
    uint16_t compression = COMPRESSION_NONE;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    bool hasPhotometric = true;
    bool twoStrips = false;
    uint32_t byteCount = 16 * 12; /* of the only or the last strip */
    size_t stored = 16 * 12;      /* data bytes in the file */
    uint16_t bps = 8;
    uint16_t oldSubfileType = 0; /* 0 for no SubfileType tag */
    bool lastPastEnd = false;    /* of two strips: the last is not in it */
};

std::vector<uint8_t> rawImageBytes(const RawImage &image)
{
    using tifftest::RawTiff;
    const std::vector<uint8_t> data(image.stored, 0x5a);
    uint32_t offset = 0;
    /* The first pass finds where the data will be. */
    for (;;)
    {
        RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
        std::vector<RawTiff::Entry> entries = {
            raw.entryLong(TIFFTAG_IMAGEWIDTH, {image.width}),
            raw.entryLong(TIFFTAG_IMAGELENGTH, {image.length}),
            raw.entryShort(TIFFTAG_BITSPERSAMPLE, {image.bps}),
            raw.entryShort(TIFFTAG_COMPRESSION, {image.compression}),
            raw.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1})};
        if (image.twoStrips)
        {
            const uint32_t second =
                image.lastPastEnd ? 0x7FFFFFF0U : offset + 96;
            entries.push_back(
                raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset, second}));
            entries.push_back(raw.entryLong(TIFFTAG_ROWSPERSTRIP, {6}));
            entries.push_back(
                raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {96, image.byteCount}));
        }
        else
        {
            entries.push_back(raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset}));
            entries.push_back(raw.entryLong(TIFFTAG_ROWSPERSTRIP, {12}));
            entries.push_back(
                raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {image.byteCount}));
        }
        if (image.hasPhotometric)
        {
            entries.push_back(
                raw.entryShort(TIFFTAG_PHOTOMETRIC, {image.photometric}));
        }
        if (image.oldSubfileType != 0)
        {
            entries.push_back(
                raw.entryShort(TIFFTAG_OSUBFILETYPE, {image.oldSubfileType}));
        }
        raw.addIfd(std::move(entries));
        const auto end = static_cast<uint32_t>(raw.bytes().size());
        if (offset == end)
        {
            raw.addData(data.data(), data.size());
            return raw.bytes();
        }
        offset = end;
    }
}

Conversion convertRaw(tifftest::ScratchFiles &scratch,
                      const std::string &prefix, const RawImage &image,
                      const std::vector<std::string> &options = {})
{
    const std::string in = scratch.add(prefix + ".tiff");
    const std::vector<uint8_t> bytes = rawImageBytes(image);
    std::ofstream file(in, std::ios::binary);
    file.write(reinterpret_cast<const char *>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good()) << in;
    file.close();
    Conversion out = convert(scratch, prefix, options, in);
    EXPECT_FALSE(out.result.signalled) << out.result.errors;
    return out;
}

/* What only a hand-built file can show, with the diagnostic.  libtiff
 * itself refuses the empty images, so tiff2pdf's own checks of the width and
 * length are not reached. */
struct BadFile
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint16_t compression;
    uint16_t photometric;
    bool hasPhotometric;
    const char *message;
};

void PrintTo(const BadFile &bad, std::ostream *os) { *os << bad.name; }

const BadFile kBadFiles[] = {
    {"ZeroWidth", 0, 12, COMPRESSION_NONE, PHOTOMETRIC_MINISBLACK, true,
     "Cannot handle zero scanline size"},
    {"ZeroLength", 16, 0, COMPRESSION_NONE, PHOTOMETRIC_MINISBLACK, true,
     "Cannot handle zero number of strips"},
    {"LogL", 16, 12, COMPRESSION_NONE, PHOTOMETRIC_LOGL, true,
     "with photometric interpretation LogL/LogLuv"},
    {"UnknownPhotometric", 16, 12, COMPRESSION_NONE, 9999, true,
     "with photometric interpretation 9999"},
    {"NoPhotometric", 16, 12, COMPRESSION_NONE, 0, false,
     "with no photometric interpretation tag"},
    {"UnknownCompression", 16, 12, 65000, PHOTOMETRIC_MINISBLACK, true,
     "with compression type 65000:  not configured"},
};

class Tiff2PdfBadFile : public testing::TestWithParam<BadFile>
{
};

TEST_P(Tiff2PdfBadFile, FailsWithItsDiagnostic)
{
    const BadFile &bad = GetParam();
    RawImage image;
    image.width = bad.width;
    image.length = bad.length;
    image.compression = bad.compression;
    image.photometric = bad.photometric;
    image.hasPhotometric = bad.hasPhotometric;
    tifftest::ScratchFiles scratch;
    const Conversion out = convertRaw(
        scratch, std::string("tool_tiff2pdf_raw_") + bad.name, image);
    EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(out.result.errors, bad.message))
        << out.result.errors;
}

INSTANTIATE_TEST_SUITE_P(Files, Tiff2PdfBadFile, testing::ValuesIn(kBadFiles),
                         [](const testing::TestParamInfo<BadFile> &info)
                         { return std::string(info.param.name); });

/* libtiff ignores the old SubfileType tag, so a reduced image marked only
 * with it is a page; tiff2pdf's own test of the tag is not reached. */
TEST(Tiff2PdfBadInput, OldSubfileTypeIsIgnored)
{
    RawImage image;
    image.oldSubfileType = OFILETYPE_REDUCEDIMAGE;
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertRaw(scratch, "tool_tiff2pdf_oldsubfile", image);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(pdfValue(out.pdf, "/Count "), "1 ");
}

/* libtiff replaces the byte count of a single uncompressed strip when it is
 * zero or too small. */
TEST(Tiff2PdfBadInput, ByteCountOfASingleStripIsRepaired)
{
    for (const uint32_t count : {0u, 50u})
    {
        SCOPED_TRACE(count);
        RawImage image;
        image.byteCount = count;
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertRaw(scratch, "tool_tiff2pdf_bytecount", image);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_TRUE(
            tifftest::contains(out.result.errors, "Bogus \"StripByteCounts\""))
            << out.result.errors;
        EXPECT_EQ(imageData(out.pdf),
                  std::vector<std::string>{std::string(16 * 12, 0x5a)});
    }
}

TEST(Tiff2PdfBadInput, EmptyStripFails)
{
    RawImage image;
    image.twoStrips = true;
    image.byteCount = 0;
    /* A build without mmap reads a whole uncompressed strip without regard
     * to its byte count, so the strip must not be in the file either. */
    image.lastPastEnd = true;
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertRaw(scratch, "tool_tiff2pdf_emptystrip", image);
    EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
    EXPECT_TRUE(
        tifftest::contains(out.result.errors, "Error on decoding strip 1"))
        << out.result.errors;
    /* The library's message: with mmap, then without. */
    EXPECT_TRUE(
        tifftest::contains(out.result.errors,
                           "Invalid strip byte count 0, strip 1") ||
        tifftest::contains(out.result.errors, "got 0 bytes, expected 96"))
        << out.result.errors;
#if defined(HAVE_MMAP) || defined(USE_WIN32_FILEIO)
    /* Where the library maps the file, the byte count alone refuses a strip
     * whose data is there. */
    image.lastPastEnd = false;
    const Conversion mapped =
        convertRaw(scratch, "tool_tiff2pdf_emptystrip_mapped", image);
    EXPECT_EQ(mapped.result.exitCode, 1) << mapped.result.errors;
    EXPECT_TRUE(tifftest::contains(mapped.result.errors,
                                   "Invalid strip byte count 0, strip 1"))
        << mapped.result.errors;
#endif
}

TEST(Tiff2PdfBadInput, TruncatedStripFails)
{
    for (const bool twoStrips : {false, true})
    {
        SCOPED_TRACE(twoStrips);
        RawImage image;
        image.twoStrips = twoStrips;
        image.byteCount = twoStrips ? 96 : 16 * 12;
        image.stored = 100;
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertRaw(scratch, "tool_tiff2pdf_truncated", image);
        EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
        EXPECT_TRUE(
            tifftest::contains(out.result.errors, "Error on decoding strip"))
            << out.result.errors;
    }
}

/* See issue #1319.  A strip which is
 * passed through and cannot be read is reported, but the run succeeds and
 * leaves a PDF with an empty image. */
TEST(Tiff2PdfBadInput, TruncatedPassThroughStripSucceeds)
{
    struct Codec
    {
        const char *name;
        uint16_t compression;
    };
    int tried = 0;
    for (const Codec &codec : {Codec{"Deflate", COMPRESSION_ADOBE_DEFLATE},
                               Codec{"CCITT", COMPRESSION_CCITTFAX4}})
    {
        if (!TIFFIsCODECConfigured(codec.compression))
        {
            continue;
        }
        tried++;
        SCOPED_TRACE(codec.name);
        RawImage image;
        image.compression = codec.compression;
        image.bps = codec.compression == COMPRESSION_CCITTFAX4 ? 1 : 8;
        image.stored = 100;
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertRaw(scratch, "tool_tiff2pdf_truncpass", image);
        EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_TRUE(
            tifftest::contains(out.result.errors, "TIFFReadRawStrip() failed"))
            << out.result.errors;
        EXPECT_EQ(imageData(out.pdf), std::vector<std::string>{""});
    }
    if (tried == 0)
    {
        GTEST_SKIP() << "no codec that is passed through is configured";
    }
}

} // namespace
