/*
 * Command-line tests of tiff2pdf: its options and the document
 * information.
 */

#include "tool_tiff2pdf.h"

using namespace tiff2pdftool;

namespace
{

/* Every name tiff2pdf_match_paper_size() knows, with the size in points. */
struct Paper
{
    const char *name;
    int width;
    int length;
};

/* See issue #1319.  C1 has the size of
 * C2; ISO 269 C1 is 1837 x 2599 points. */
const Paper kPapers[] = {
    {"LETTER", 612, 792},    {"A4", 595, 842},        {"LEGAL", 612, 1008},
    {"EXECUTIVE", 522, 756}, {"LEDGER", 792, 1224},   {"TABLOID", 792, 1224},
    {"A", 612, 792},         {"B", 792, 1224},        {"C", 1224, 1584},
    {"D", 1584, 2448},       {"E", 2448, 3168},       {"F", 2016, 2880},
    {"G", 792, 6480},        {"H", 2016, 10296},      {"J", 2448, 12672},
    {"K", 2880, 10296},      {"A10", 74, 105},        {"A9", 105, 147},
    {"A8", 147, 210},        {"A7", 210, 298},        {"A6", 298, 420},
    {"A5", 420, 595},        {"A3", 842, 1191},       {"A2", 1191, 1684},
    {"A1", 1684, 2384},      {"A0", 2384, 3370},      {"2A0", 3370, 4768},
    {"4A0", 4768, 6741},     {"2A", 3370, 4768},      {"4A", 4768, 6741},
    {"B10", 88, 125},        {"B9", 125, 176},        {"B8", 176, 249},
    {"B7", 249, 354},        {"B6", 354, 499},        {"B5", 499, 709},
    {"B4", 709, 1001},       {"B3", 1001, 1417},      {"B2", 1417, 2004},
    {"B1", 2004, 2835},      {"B0", 2835, 4008},      {"JISB10", 91, 128},
    {"JISB9", 128, 181},     {"JISB8", 181, 258},     {"JISB7", 258, 363},
    {"JISB6", 363, 516},     {"JISB5", 516, 729},     {"JISB4", 729, 1032},
    {"JISB3", 1032, 1460},   {"JISB2", 1460, 2064},   {"JISB1", 2064, 2920},
    {"JISB0", 2920, 4127},   {"C10", 79, 113},        {"C9", 113, 162},
    {"C8", 162, 230},        {"C7", 230, 323},        {"C6", 323, 459},
    {"C5", 459, 649},        {"C4", 649, 918},        {"C3", 918, 1298},
    {"C2", 1298, 1837},      {"C1", 1298, 1837},      {"C0", 2599, 3677},
    {"RA2", 1219, 1729},     {"RA1", 1729, 2438},     {"RA0", 2438, 3458},
    {"SRA4", 638, 907},      {"SRA3", 907, 1276},     {"SRA2", 1276, 1814},
    {"SRA1", 1814, 2551},    {"SRA0", 2551, 3628},    {"A3EXTRA", 914, 1262},
    {"A4EXTRA", 667, 914},   {"STATEMENT", 396, 612}, {"FOLIO", 612, 936},
    {"QUARTO", 609, 780},
};

TEST(Tiff2PdfOptions, PaperSizes)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_paper.tiff");
    ASSERT_TRUE(writeImage(in, Img()));
    for (const Paper &paper : kPapers)
    {
        SCOPED_TRACE(paper.name);
        const Conversion out =
            convert(scratch, "tool_tiff2pdf_paper", {"-p", paper.name}, in);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        char box[64];
        (void)std::snprintf(box, sizeof(box),
                            "[0.0000 0.0000 %d.0000 %d.0000] ", paper.width,
                            paper.length);
        EXPECT_EQ(mediaBoxes(out.pdf), std::vector<std::string>{box});
    }
}

TEST(Tiff2PdfOptions, PaperSizeNameIsNotCaseSensitive)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(scratch, "tool_tiff2pdf_papercase",
                                        Img(), {"-p", "jIsB5"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(mediaBoxes(out.pdf),
              std::vector<std::string>{"[0.0000 0.0000 516.0000 729.0000] "});
}

/* ------------------------------ options ------------------------------ */

TEST(Tiff2PdfOptions, StdoutOutputMatchesTheOutputFile)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_stdout.tiff");
    ASSERT_TRUE(writeImage(in, rgbImage()));
    /* The date is fixed, so the outputs can be compared byte for byte. */
    const std::vector<std::string> args = {"-e", "20200102030405"};
    const Conversion file = convert(scratch, "tool_tiff2pdf_stdout", args, in);
    ASSERT_EQ(file.result.exitCode, 0) << file.result.errors;
    std::vector<std::string> piped = args;
    piped.push_back(in);
    const ToolResult result = runToolRaw("tiff2pdf", piped);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    std::string expected = file.pdf;
#ifdef _WIN32
    /* TODO(maintainer): cite the issue number once filed.  Nothing in the
     * tool sets binary mode on standard output, so from reading the code,
     * text mode is expected to expand each LF of the PDF and leave its
     * cross-reference offsets wrong.  Not yet verified on Windows. */
    for (size_t at = expected.find('\n'); at != std::string::npos;
         at = expected.find('\n', at + 2))
    {
        expected.insert(at, 1, '\r');
    }
#endif
    EXPECT_EQ(result.output, expected);
}

/* As Tiff2PdfCli.FailedWriteFails, but writing to standard output.  With
 * all but the last byte written, only the final flush fails. */
TEST(Tiff2PdfOptions, FailedWriteToStandardOutputFails)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    const std::vector<std::string> args = {imagePath("minisblack-1c-8b.tiff")};
    const ToolResult full = runToolRaw("tiff2pdf", args);
    ASSERT_EQ(full.exitCode, 0) << full.errors;
    ASSERT_GT(full.output.size(), 2000u);
    const ToolResult result = tifftest::runToolWithFileSizeLimit(
        "tiff2pdf", args, full.output.size() - 1);
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(
        tifftest::contains(result.errors, "Error writing output PDF file -"))
        << result.errors;
}

TEST(Tiff2PdfOptions, JpegWithoutTheCodecIsIgnoredWithAWarning)
{
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        GTEST_SKIP() << "JPEG support is configured";
    }
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_nojpeg", Img(), {"-j"});
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(out.result.errors,
                                   "JPEG support in libtiff required for JPEG "
                                   "compression, ignoring option"))
        << out.result.errors;
}

TEST(Tiff2PdfOptions, ZipWithoutTheCodecIsIgnoredWithAWarning)
{
    if (TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE))
    {
        GTEST_SKIP() << "Zip support is configured";
    }
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_nozip", Img(), {"-z"});
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(out.result.errors,
                                   "Zip support in libtiff required for Zip "
                                   "compression, ignoring option"))
        << out.result.errors;
}

/* Convert @p in with a fixed date and @p options, returning the PDF. */
std::string fixedDatePdf(tifftest::ScratchFiles &scratch,
                         const std::string &prefix, const std::string &in,
                         std::vector<std::string> options)
{
    options.emplace_back("-e");
    options.emplace_back("20200102030405");
    const Conversion out = convert(scratch, prefix, options, in);
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    return out.pdf;
}

TEST(Tiff2PdfOptions, JpegQuality)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jq.tiff");
    Img image;
    image.width = 64;
    image.length = 64;
    ASSERT_TRUE(writeImage(in, image));
    const std::string prefix = "tool_tiff2pdf_jq";
    const std::string standard = fixedDatePdf(scratch, prefix, in, {"-j"});
    const std::string low =
        fixedDatePdf(scratch, prefix, in, {"-j", "-q", "10"});
    const std::string high =
        fixedDatePdf(scratch, prefix, in, {"-j", "-q", "95"});
    EXPECT_LT(low.size(), standard.size());
    EXPECT_GT(high.size(), standard.size());
    /* Out of range values select the default quality, silently. */
    for (const char *value : {"0", "101", "65535"})
    {
        SCOPED_TRACE(value);
        EXPECT_EQ(fixedDatePdf(scratch, prefix, in, {"-j", "-q", value}),
                  standard);
    }
}

TEST(Tiff2PdfOptions, ZipQuality)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_zq.tiff");
    Img image;
    image.width = 64;
    image.length = 64;
    ASSERT_TRUE(writeImage(in, image));
    const std::string prefix = "tool_tiff2pdf_zq";
    const std::string standard = fixedDatePdf(scratch, prefix, in, {"-z"});
    /* See issue #1319.  The zlib level
     * in the hundreds is cleared before it is used, so no value of -q
     * changes the output.  Levels over 9 and predictors 2 to 9 are dropped
     * silently. */
    for (const char *value : {"100", "900", "5", "1600"})
    {
        SCOPED_TRACE(value);
        const Conversion out = convert(
            scratch, prefix, {"-z", "-q", value, "-e", "20200102030405"}, in);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(out.result.errors, "");
        EXPECT_EQ(out.pdf, standard);
    }
}

/* A predictor is not implemented for re-encoded data. */
TEST(Tiff2PdfOptions, ZipPredictorIsNotImplemented)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const std::vector<std::pair<const char *, const char *>> cases = {
        {"1", "0"}, {"12", "0"}, {"912", "900"}};
    for (const auto &[value, assumed] : cases)
    {
        SCOPED_TRACE(value);
        tifftest::ScratchFiles scratch;
        const Conversion out = convertImage(scratch, "tool_tiff2pdf_zp", Img(),
                                            {"-z", "-q", value});
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_TRUE(tifftest::contains(
            out.result.errors,
            std::string("PNG Group predictor differencing not implemented, "
                        "assuming compression quality ") +
                assumed + "."))
            << out.result.errors;
        EXPECT_FALSE(tifftest::contains(out.pdf, "/Predictor"));
    }
}

TEST(Tiff2PdfOptions, QualityWithoutCompressionIsIgnored)
{
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_qnone", Img(), {"-q", "50"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_FALSE(tifftest::contains(out.pdf, "/Filter"));
}

/* Deflate data in one strip is passed through, with its predictor, unless
 * -n is given; -d does not stop that. */
TEST(Tiff2PdfOptions, DeflatePassThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    for (const int fillOrder : {FILLORDER_MSB2LSB, FILLORDER_LSB2MSB})
    {
        SCOPED_TRACE(fillOrder);
        tifftest::ScratchFiles scratch;
        const std::string in = scratch.add("tool_tiff2pdf_dpt.tiff");
        Img image;
        image.compression = COMPRESSION_ADOBE_DEFLATE;
        ASSERT_TRUE(writeImage(in, image,
                               [fillOrder](TIFF *tif)
                               {
                                   TIFFSetField(tif, TIFFTAG_PREDICTOR, 2);
                                   TIFFSetField(tif, TIFFTAG_FILLORDER,
                                                fillOrder);
                               }));
        std::string stored = readRawStrile(in, 0);
        if (fillOrder == FILLORDER_LSB2MSB)
        {
            TIFFReverseBits(reinterpret_cast<uint8_t *>(stored.data()),
                            static_cast<tmsize_t>(stored.size()));
        }
        for (const std::vector<std::string> &options :
             {std::vector<std::string>{}, std::vector<std::string>{"-d"}})
        {
            const Conversion out =
                convert(scratch, "tool_tiff2pdf_dpt", options, in);
            ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
            EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
            EXPECT_EQ(pdfValue(out.pdf, "/DecodeParms << /Predictor "),
                      "2 /Columns 16 /Colors 1 /BitsPerComponent 8>>");
            EXPECT_EQ(imageData(out.pdf), std::vector<std::string>{stored});
        }
        const Conversion decoded =
            convert(scratch, "tool_tiff2pdf_dpt", {"-n"}, in);
        ASSERT_EQ(decoded.result.exitCode, 0) << decoded.result.errors;
        EXPECT_FALSE(tifftest::contains(decoded.pdf, "/Filter"));
        EXPECT_EQ(imageData(decoded.pdf),
                  std::vector<std::string>{asString(patternSamples(image))});
    }
}

TEST(Tiff2PdfOptions, Group4PassThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    for (const int fillOrder : {FILLORDER_MSB2LSB, FILLORDER_LSB2MSB})
    {
        SCOPED_TRACE(fillOrder);
        tifftest::ScratchFiles scratch;
        const std::string in = scratch.add("tool_tiff2pdf_g4.tiff");
        Img image;
        image.width = 64;
        image.length = 16;
        image.bps = 1;
        image.photometric = PHOTOMETRIC_MINISWHITE;
        image.compression = COMPRESSION_CCITTFAX4;
        ASSERT_TRUE(
            writeImage(in, image, [fillOrder](TIFF *tif)
                       { TIFFSetField(tif, TIFFTAG_FILLORDER, fillOrder); }));
        std::string stored = readRawStrile(in, 0);
        if (fillOrder == FILLORDER_LSB2MSB)
        {
            TIFFReverseBits(reinterpret_cast<uint8_t *>(stored.data()),
                            static_cast<tmsize_t>(stored.size()));
        }
        const Conversion out = convert(scratch, "tool_tiff2pdf_g4", {"-d"}, in);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(imageData(out.pdf), std::vector<std::string>{stored});
    }
}

/* -i adds a Decode array to colour and grey images, cancels the one of
 * min-is-white grey images, and toggles BlackIs1 of bilevel ones. */
TEST(Tiff2PdfOptions, Invert)
{
    tifftest::ScratchFiles scratch;
    const Conversion grey =
        convertImage(scratch, "tool_tiff2pdf_inv_g", Img(), {"-i"});
    EXPECT_EQ(pdfValue(grey.pdf, "/Decode "), "[ 1 0 ]");
    const Conversion rgb =
        convertImage(scratch, "tool_tiff2pdf_inv_rgb", rgbImage(), {"-i"});
    EXPECT_EQ(pdfValue(rgb.pdf, "/Decode "), "[ 1 0 1 0 1 0 ]");
    Img white;
    white.photometric = PHOTOMETRIC_MINISWHITE;
    const Conversion negative =
        convertImage(scratch, "tool_tiff2pdf_inv_w", white, {"-i"});
    EXPECT_FALSE(tifftest::contains(negative.pdf, "/Decode ["));
    /* The samples are not inverted. */
    EXPECT_EQ(imageData(negative.pdf),
              std::vector<std::string>{asString(patternSamples(white))});
}

TEST(Tiff2PdfOptions, InvertBilevel)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    tifftest::ScratchFiles scratch;
    Img image;
    image.bps = 1;
    image.photometric = PHOTOMETRIC_MINISWHITE;
    const Conversion white =
        convertImage(scratch, "tool_tiff2pdf_inv_1w", image, {"-i"});
    EXPECT_TRUE(tifftest::contains(white.pdf, "/BlackIs1 true"));
    image.photometric = PHOTOMETRIC_MINISBLACK;
    const Conversion black =
        convertImage(scratch, "tool_tiff2pdf_inv_1b", image, {"-i"});
    EXPECT_FALSE(tifftest::contains(black.pdf, "/BlackIs1 true"));
    EXPECT_FALSE(tifftest::contains(black.pdf, "/Decode ["));
}

TEST(Tiff2PdfOptions, FitWindowAndInterpolate)
{
    tifftest::ScratchFiles scratch;
    const Conversion plain =
        convertImage(scratch, "tool_tiff2pdf_fb0", Img(), {});
    EXPECT_FALSE(tifftest::contains(plain.pdf, "/ViewerPreferences"));
    EXPECT_FALSE(tifftest::contains(plain.pdf, "/Interpolate"));
    const Conversion set =
        convertImage(scratch, "tool_tiff2pdf_fb1", Img(), {"-f", "-b"});
    ASSERT_EQ(set.result.exitCode, 0) << set.result.errors;
    EXPECT_TRUE(
        tifftest::contains(set.pdf, "/ViewerPreferences <</FitWindow true>>"));
    EXPECT_TRUE(tifftest::contains(set.pdf, "\n/Interpolate true"));
}

/* -u and -r look at the first letter only, and any other value is taken as
 * the default, silently.
 * See issue #1319. */
TEST(Tiff2PdfOptions, UnknownUnitAndResolutionModeAreIgnored)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 100;
    image.length = 50;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_ur", image,
                     {"-u", "furlong", "-r", "x", "-x", "100", "-y", "100"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(mediaBoxes(out.pdf),
              std::vector<std::string>{"[0.0000 0.0000 72.0000 36.0000] "});
}

/* See issue #1319.  An invalid -m value
 * prints the usage text but, unlike the other options, the conversion goes
 * on and succeeds. */
TEST(Tiff2PdfOptions, InvalidMemoryLimitShowsUsageAndContinues)
{
    for (const char *value : {"abc", "-1", "1x"})
    {
        SCOPED_TRACE(value);
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertImage(scratch, "tool_tiff2pdf_badm", Img(), {"-m", value});
        EXPECT_EQ(out.result.exitCode, 0);
        EXPECT_TRUE(tifftest::contains(out.result.errors, kCliUsage))
            << out.result.errors;
        EXPECT_EQ(out.pdf.rfind("%PDF-", 0), 0u);
        EXPECT_TRUE(tifftest::contains(out.pdf, "%%EOF"));
    }
}

/* ------------------------ document information ----------------------- */

/* Set the tags tiff2pdf takes document information from. */
void setDocumentTags(TIFF *tif)
{
    TIFFSetField(tif, TIFFTAG_SOFTWARE, "tag software");
    TIFFSetField(tif, TIFFTAG_ARTIST, "tag artist");
    TIFFSetField(tif, TIFFTAG_COPYRIGHT, "tag copyright");
    TIFFSetField(tif, TIFFTAG_DOCUMENTNAME, "tag name");
    TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, "tag description");
    TIFFSetField(tif, TIFFTAG_DATETIME, "2001:02:03 04:05:06");
}

const char *const kInfoKeys[] = {"/Creator ", "/Author ", "/Title ",
                                 "/Subject ", "/Keywords "};

std::vector<std::string> infoValues(const std::string &pdf)
{
    std::vector<std::string> values;
    for (const char *key : kInfoKeys)
    {
        values.push_back(pdfValue(pdf, key));
    }
    return values;
}

TEST(Tiff2PdfDocInfo, TagsAreUsedWithoutOptions)
{
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tags", Img(), {}, setDocumentTags);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(infoValues(out.pdf),
              (std::vector<std::string>{"(tag software)", "(tag artist)",
                                        "(tag name)", "(tag description)",
                                        "(absent)"}));
    EXPECT_EQ(pdfValue(out.pdf, "/CreationDate "), "(D:20010203040506)");
    EXPECT_EQ(pdfValue(out.pdf, "/ModDate "), "(D:20010203040506)");
    EXPECT_EQ(pdfValue(out.pdf, "/Producer "),
              "(libtiff / tiff2pdf - " + std::to_string(TIFFLIB_VERSION) + ")");
}

TEST(Tiff2PdfDocInfo, CopyrightIsTheAuthorWithoutArtist)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_copyright", Img(), {}, [](TIFF *tif)
        { TIFFSetField(tif, TIFFTAG_COPYRIGHT, "tag copyright"); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(infoValues(out.pdf),
              (std::vector<std::string>{"(absent)", "(tag copyright)",
                                        "(absent)", "(absent)", "(absent)"}));
}

TEST(Tiff2PdfDocInfo, OptionsOverrideTags)
{
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_over", Img(),
                     {"-c", "creator", "-a", "author", "-t", "title", "-s",
                      "subject", "-k", "key words", "-e", "19990807060504"},
                     setDocumentTags);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(infoValues(out.pdf),
              (std::vector<std::string>{"(creator)", "(author)", "(title)",
                                        "(subject)", "(key words)"}));
    EXPECT_EQ(pdfValue(out.pdf, "/CreationDate "), "(D:19990807060504)");
}

/* An empty value leaves the field out, except for -e, which then takes the
 * DateTime tag.
 * See issue #1319.  The documentation
 * says an empty -e leaves the date out too. */
TEST(Tiff2PdfDocInfo, EmptyValuesSuppressFields)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_empty", Img(),
        {"-c", "", "-a", "", "-t", "", "-s", "", "-k", "", "-e", ""},
        setDocumentTags);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(infoValues(out.pdf), (std::vector<std::string>(5, "(absent)")));
    EXPECT_EQ(pdfValue(out.pdf, "/CreationDate "), "(D:20010203040506)");
}

TEST(Tiff2PdfDocInfo, OptionStringsAreEscaped)
{
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_esc", Img(),
                     {"-c", "a(b)c", "-a", "d\\e", "-t", "f\x7fg", "-s", "h\ti",
                      "-k", "k(\\)\x7f"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(pdfValue(out.pdf, "/Creator "), "(a\\(b\\)c)");
    EXPECT_EQ(pdfValue(out.pdf, "/Author "), "(d\\\\e)");
    EXPECT_EQ(pdfValue(out.pdf, "/Title "), "(f\\177g)");
    EXPECT_EQ(pdfValue(out.pdf, "/Subject "), "(h\\011i)");
    EXPECT_EQ(pdfValue(out.pdf, "/Keywords "), "(k\\(\\\\\\)\\177)");
}

/* Bytes above 0x7E come from the tags: the command line of Windows would
 * convert them. */
TEST(Tiff2PdfDocInfo, TagStringsAreEscaped)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_tagesc", Img(), {},
        [](TIFF *tif)
        {
            TIFFSetField(tif, TIFFTAG_DOCUMENTNAME, "caf\xe9 (x)");
            TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, "a\\b\nc\xff");
        });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(pdfValue(out.pdf, "/Title "), "(caf\\351 \\(x\\))");
    EXPECT_EQ(pdfValue(out.pdf, "/Subject "), "(a\\\\b\\012c\\377)");
}

TEST(Tiff2PdfDocInfo, LongStringsAreTruncated)
{
    tifftest::ScratchFiles scratch;
    const std::string text(600, 'k');
    const Conversion out = convertImage(scratch, "tool_tiff2pdf_long", Img(),
                                        {"-k", text, "-t", text});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::string expected = "(" + std::string(511, 'k') + ")";
    EXPECT_EQ(pdfValue(out.pdf, "/Keywords "), expected);
    EXPECT_EQ(pdfValue(out.pdf, "/Title "), expected);
}

/* -e is copied as it is, up to 14 characters, without being checked.
 * See issue #1319.  "not a date" is
 * written as a date. */
TEST(Tiff2PdfDocInfo, DateOption)
{
    const std::vector<std::pair<std::string, std::string>> cases = {
        {"20200102030405", "(D:20200102030405)"},
        {"2020", "(D:2020)"},
        {"not a date", "(D:not a date)"},
        {"20200102030405+01'00'", "(D:20200102030405)"}};
    for (const auto &[value, expected] : cases)
    {
        SCOPED_TRACE(value);
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertImage(scratch, "tool_tiff2pdf_date", Img(), {"-e", value},
                         setDocumentTags);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(pdfValue(out.pdf, "/CreationDate "), expected);
    }
}

testing::AssertionResult isPdfDate(const std::string &value)
{
    if (value.size() != 18 || value.rfind("(D:2", 0) != 0 ||
        value.back() != ')' ||
        !std::all_of(value.begin() + 3, value.end() - 1,
                     [](char c) { return c >= '0' && c <= '9'; }))
    {
        return testing::AssertionFailure() << value << " is not a date";
    }
    return testing::AssertionSuccess();
}

/* Without -e, a DateTime tag, or with one that is too short, the current
 * time is used. */
TEST(Tiff2PdfDocInfo, CurrentTimeWithoutAUsableDateTime)
{
    tifftest::ScratchFiles scratch;
    const Conversion none =
        convertImage(scratch, "tool_tiff2pdf_nodate", Img(), {});
    ASSERT_EQ(none.result.exitCode, 0) << none.result.errors;
    EXPECT_TRUE(isPdfDate(pdfValue(none.pdf, "/CreationDate ")));
    const Conversion shortDate = convertImage(
        scratch, "tool_tiff2pdf_shortdate", Img(), {},
        [](TIFF *tif) { TIFFSetField(tif, TIFFTAG_DATETIME, "2001:02:03"); });
    ASSERT_EQ(shortDate.result.exitCode, 0) << shortDate.result.errors;
    EXPECT_TRUE(isPdfDate(pdfValue(shortDate.pdf, "/CreationDate ")));
}

/* See issue #1319.  A DateTime of 19 or
 * more characters is cut into fields without being checked. */
TEST(Tiff2PdfDocInfo, MalformedDateTimeIsCopied)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_baddate", Img(), {}, [](TIFF *tif)
        { TIFFSetField(tif, TIFFTAG_DATETIME, "abcdefghijklmnopqrstuvw"); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(pdfValue(out.pdf, "/CreationDate "), "(D:abcdfgijlmoprs)");
}

} // namespace
