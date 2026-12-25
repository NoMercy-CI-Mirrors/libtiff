/*
 * In-process tests of the tiff2pdf modules (tools/tiff2pdf/), linked
 * against the tool_tiff2pdf library.  The command-line behaviour is tested
 * by test_tool_tiff2pdf.cpp.
 *
 * This file has the options, size, sample and context modules;
 * test_tool_tiff2pdf_internals_jpeg.cpp the JPEG helpers;
 * test_tool_tiff2pdf_internals_page.cpp the page composition;
 * test_tool_tiff2pdf_internals_pdf.cpp the PDF writers;
 * test_tool_tiff2pdf_internals_read.cpp the reading paths;
 * test_tool_tiff2pdf_internals_image.cpp the image paths; and
 * test_tool_tiff2pdf_internals_failure.cpp the failures.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2pdf_internals.h"

using namespace t2ptest;

namespace
{

/* -------------------------------------------------------------------- */
/* options.c                                                             */

struct PaperSize
{
    const char *name;
    float width;
    float length;
};

/* The table of tiff2pdf_match_paper_size(), in points.  "LETTER", "LEGAL"
 * and "A4" are in it twice, with the same size.
 *
 * C1 has the size of C2; ISO 216 gives 648 x 917 mm, 1837 x 2599 points.
 * See issue #1319. */
const PaperSize kPaperSizes[] = {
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

/* The name is converted to upper case in place, so it is copied. */
int matchPaper(const std::string &name, float &width, float &length,
               std::string *upper = nullptr)
{
    std::vector<char> copy(name.begin(), name.end());
    copy.push_back('\0');
    const int found = tiff2pdf_match_paper_size(&width, &length, copy.data());
    if (upper != nullptr)
    {
        *upper = copy.data();
    }
    return found;
}

TEST(Tiff2PdfOptions, EveryPaperNameGivesItsSize)
{
    for (const PaperSize &paper : kPaperSizes)
    {
        float width = -1.0f;
        float length = -1.0f;
        EXPECT_EQ(matchPaper(paper.name, width, length), 1) << paper.name;
        EXPECT_EQ(width, paper.width) << paper.name;
        EXPECT_EQ(length, paper.length) << paper.name;
    }
}

TEST(Tiff2PdfOptions, PaperNamesIgnoreCase)
{
    const struct
    {
        const char *given;
        const char *upper;
        float width;
    } cases[] = {{"letter", "LETTER", 612},
                 {"Executive", "EXECUTIVE", 522},
                 {"jisb4", "JISB4", 729},
                 {"2a0", "2A0", 3370},
                 {"a4Extra", "A4EXTRA", 667}};
    for (const auto &c : cases)
    {
        float width = 0.0f;
        float length = 0.0f;
        std::string upper;
        EXPECT_EQ(matchPaper(c.given, width, length, &upper), 1) << c.given;
        EXPECT_EQ(upper, c.upper);
        EXPECT_EQ(width, c.width) << c.given;
    }
}

TEST(Tiff2PdfOptions, UnknownPaperNamesLeaveTheSizeAlone)
{
    for (const char *name : {"", "A11", "LETTERS", "LETTE", "a4 "})
    {
        float width = -1.0f;
        float length = -2.0f;
        EXPECT_EQ(matchPaper(name, width, length), 0) << name;
        EXPECT_EQ(width, -1.0f) << name;
        EXPECT_EQ(length, -2.0f) << name;
    }
}

/* The usage text, checked at its start and end, and for options. */
void expectUsageText(const std::string &text)
{
    const std::string version = std::string(TIFFGetVersion()) + "\n\n";
    EXPECT_EQ(text.compare(0, version.size(), version), 0) << text;
    EXPECT_TRUE(contains(text, "Convert a TIFF image to a PDF document\n\n"
                               "usage:  tiff2pdf [options] input.tiff\n"));
    EXPECT_TRUE(contains(text, " -o: output to file name\n"));
    EXPECT_TRUE(contains(text, " -m: set memory allocation limit (in MiB). "
                               "set to 0 to disable limit\n -h: usage\n"));
#ifdef JPEG_SUPPORT
    EXPECT_TRUE(contains(text, " -j: compress with JPEG\n"));
#else
    EXPECT_FALSE(contains(text, " -j: "));
#endif
#ifdef ZIP_SUPPORT
    EXPECT_TRUE(contains(text, " -z: compress with Zip/Deflate\n"));
#else
    EXPECT_FALSE(contains(text, " -z: "));
#endif
}

TEST(Tiff2PdfOptions, UsageForSuccessGoesToStdout)
{
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    t2p_usage_info(EXIT_SUCCESS);
    const std::string out = testing::internal::GetCapturedStdout();
    const std::string err = testing::internal::GetCapturedStderr();
    EXPECT_EQ(err, "");
    expectUsageText(out);
}

TEST(Tiff2PdfOptions, UsageForFailureGoesToStderr)
{
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    t2p_usage_info(EXIT_FAILURE);
    const std::string out = testing::internal::GetCapturedStdout();
    const std::string err = testing::internal::GetCapturedStderr();
    EXPECT_EQ(out, "");
    expectUsageText(err);
}

/* -------------------------------------------------------------------- */
/* size.c                                                                */

class Tiff2PdfSize : public Tiff2PdfContext
{
};

/* The value of @p n as tmsize_t; only for values which it can hold. */
tmsize_t asSize(uint64_t n) { return static_cast<tmsize_t>(n); }

constexpr bool kWideSize = sizeof(tmsize_t) > 4;

TEST_F(Tiff2PdfSize, CastKeepsTheValuesOfTheRange)
{
    EXPECT_EQ(t2p_cast_ssize_to_uint32(0, "test"), 0u);
    EXPECT_EQ(t2p_cast_ssize_to_uint32(12345, "test"), 12345u);
    if constexpr (kWideSize)
    {
        EXPECT_EQ(t2p_cast_ssize_to_uint32(asSize(UINT32_MAX), "test"),
                  UINT32_MAX);
    }
    else
    {
        EXPECT_EQ(t2p_cast_ssize_to_uint32(TIFF_TMSIZE_T_MAX, "test"),
                  static_cast<uint32_t>(INT32_MAX));
    }
    EXPECT_TRUE(diag_.errors().empty());
}

TEST_F(Tiff2PdfSize, CastRefusesANegativeValue)
{
    EXPECT_EQ(t2p_cast_ssize_to_uint32(-1, "test"), 0u);
    ASSERT_EQ(diag_.errors().size(), 1u);
    EXPECT_EQ(diag_.errors()[0], "test: Unsigned integer underflow (negative)");
}

TEST_F(Tiff2PdfSize, CastRefusesAValueAboveUInt32)
{
    if constexpr (!kWideSize)
    {
        GTEST_SKIP() << "tmsize_t cannot exceed UINT32_MAX";
    }
    else
    {
        EXPECT_EQ(
            t2p_cast_ssize_to_uint32(asSize(uint64_t{UINT32_MAX} + 1), "test"),
            0u);
        ASSERT_EQ(diag_.errors().size(), 1u);
        EXPECT_EQ(diag_.errors()[0], "test: Integer overflow");
    }
}

TEST_F(Tiff2PdfSize, RgbSizeIsThreeTimesTheSampleCount)
{
    EXPECT_EQ(t2p_sample_count_to_rgb_size(0, "test"), 0);
    EXPECT_EQ(t2p_sample_count_to_rgb_size(1, "test"), 3);
    EXPECT_EQ(t2p_sample_count_to_rgb_size(1000, "test"), 3000);
    EXPECT_TRUE(diag_.errors().empty());
}

TEST_F(Tiff2PdfSize, RgbSizeAtTheLimit)
{
    if constexpr (kWideSize)
    {
        /* Every uint32_t count fits. */
        EXPECT_EQ(t2p_sample_count_to_rgb_size(UINT32_MAX, "test"),
                  asSize(uint64_t{UINT32_MAX} * 3));
        EXPECT_TRUE(diag_.errors().empty());
    }
    else
    {
        const uint32_t last = INT32_MAX / 3;
        EXPECT_EQ(t2p_sample_count_to_rgb_size(last, "test"),
                  asSize(uint64_t{last} * 3));
        EXPECT_TRUE(diag_.errors().empty());
        EXPECT_EQ(t2p_sample_count_to_rgb_size(last + 1, "test"), 0);
        EXPECT_TRUE(diag_.errorsContain("Integer overflow"));
    }
}

TEST_F(Tiff2PdfSize, ByteCountOfZeroIsAccepted)
{
    EXPECT_EQ(t2p_check_sample_byte_count(0, 0, "test"), 1);
    EXPECT_EQ(t2p_check_sample_byte_count(0, 4, "test"), 1);
    EXPECT_EQ(t2p_check_sample_byte_count(4, 0, "test"), 1);
    EXPECT_TRUE(diag_.errors().empty());
}

TEST_F(Tiff2PdfSize, ByteCountAtTheLimit)
{
    /* The largest count which fits, and the factor. */
    const uint32_t bytes = kWideSize ? UINT32_MAX : 4;
    const uint32_t last =
        static_cast<uint32_t>(static_cast<uint64_t>(TIFF_TMSIZE_T_MAX) / bytes);
    EXPECT_EQ(t2p_check_sample_byte_count(last, bytes, "test"), 1);
    EXPECT_TRUE(diag_.errors().empty());
    EXPECT_EQ(t2p_check_sample_byte_count(last + 1, bytes, "test"), 0);
    EXPECT_TRUE(diag_.errorsContain("Integer overflow"));
}

struct TransferSizes
{
    int result;
    uint32_t entries;
    tmsize_t stream;
    t2p_err_t error;
};

TransferSizes transferSizes(T2P *t2p, uint16_t bps, uint16_t curves)
{
    t2p->tiff_bitspersample = bps;
    t2p->tiff_transferfunctioncount = curves;
    t2p->t2p_error = T2P_ERR_OK;
    TransferSizes sizes = {0, 0, 0, T2P_ERR_OK};
    sizes.result =
        t2p_transfer_function_sizes(t2p, &sizes.entries, &sizes.stream);
    sizes.error = t2p->t2p_error;
    return sizes;
}

/* The number of curves does not change the size of each. */
TEST_F(Tiff2PdfSize, TransferSizesForEachDepthAndCurveCount)
{
    for (const uint16_t curves : {uint16_t{1}, uint16_t{3}})
    {
        for (const int bps : {0, 1, 2, 4, 8, 16})
        {
            const TransferSizes sizes =
                transferSizes(t2p_, static_cast<uint16_t>(bps), curves);
            EXPECT_EQ(sizes.result, 1) << bps;
            EXPECT_EQ(sizes.entries, 1u << bps) << bps;
            EXPECT_EQ(sizes.stream, static_cast<tmsize_t>(2) << bps) << bps;
            EXPECT_EQ(sizes.error, T2P_ERR_OK) << bps;
        }
    }
}

TEST_F(Tiff2PdfSize, TransferSizesAtTheWidestDepth)
{
    const TransferSizes sizes = transferSizes(t2p_, 31, 1);
    if constexpr (kWideSize)
    {
        EXPECT_EQ(sizes.result, 1);
        EXPECT_EQ(sizes.entries, 1u << 31);
        EXPECT_EQ(static_cast<uint64_t>(sizes.stream), uint64_t{1} << 32);
    }
    else
    {
        EXPECT_EQ(sizes.result, 0);
        EXPECT_EQ(sizes.error, T2P_ERR_ERROR);
    }
}

TEST_F(Tiff2PdfSize, TransferSizesRefuse32Bits)
{
    for (const uint16_t bps : {uint16_t{32}, uint16_t{64}, uint16_t{65535}})
    {
        const TransferSizes sizes = transferSizes(t2p_, bps, 1);
        EXPECT_EQ(sizes.result, 0) << bps;
        EXPECT_EQ(sizes.error, T2P_ERR_ERROR) << bps;
    }
    EXPECT_TRUE(diag_.errorsContain(
        "Integer overflow computing transfer function size"));
}

/* -------------------------------------------------------------------- */
/* sample.c                                                              */

class Tiff2PdfSample : public Tiff2PdfContext
{
};

using Bytes = std::vector<uint8_t>;

tdata_t data(Bytes &bytes) { return static_cast<tdata_t>(bytes.data()); }

TEST_F(Tiff2PdfSample, PlanarSeparateBecomesContiguous)
{
    t2p_->tiff_samplesperpixel = 3;
    Bytes planes = {10, 11, 20, 21, 30, 31};
    Bytes out(planes.size(), 0);
    EXPECT_EQ(t2p_sample_planar_separate_to_contig(t2p_, out.data(),
                                                   planes.data(), 6),
              6);
    EXPECT_EQ(out, (Bytes{10, 20, 30, 11, 21, 31}));
}

TEST_F(Tiff2PdfSample, PlanarSeparateOfOneSampleAndOfNone)
{
    t2p_->tiff_samplesperpixel = 4;
    Bytes planes = {1, 2, 3, 4};
    Bytes out(4, 0);
    EXPECT_EQ(t2p_sample_planar_separate_to_contig(t2p_, out.data(),
                                                   planes.data(), 4),
              4);
    EXPECT_EQ(out, planes);
    out.assign(4, 9);
    EXPECT_EQ(t2p_sample_planar_separate_to_contig(t2p_, out.data(),
                                                   planes.data(), 0),
              0);
    EXPECT_EQ(out, Bytes(4, 9));
}

/* A context set up to realise a palette of @p entries of @p components. */
void setPalette(T2P *t2p, uint32_t width, uint32_t length, uint16_t components,
                const Bytes &palette, tsize_t datasize)
{
    t2p->tiff_width = width;
    t2p->tiff_length = length;
    t2p->tiff_samplesperpixel = components;
    t2p->tiff_datasize = datasize;
    t2p->t2p_error = T2P_ERR_OK;
    _TIFFfree(t2p->pdf_palette);
    t2p->pdf_palette = static_cast<unsigned char *>(
        _TIFFmalloc(static_cast<tmsize_t>(palette.size())));
    ASSERT_NE(t2p->pdf_palette, nullptr);
    std::memcpy(t2p->pdf_palette, palette.data(), palette.size());
    t2p->pdf_palettesize = static_cast<uint16_t>(palette.size());
}

TEST_F(Tiff2PdfSample, PaletteIndexesBecomeRgb)
{
    const Bytes palette = {1, 2, 3, 11, 12, 13, 21, 22, 23, 31, 32, 33};
    ASSERT_NO_FATAL_FAILURE(setPalette(t2p_, 2, 2, 3, palette, 12));
    Bytes buffer = {0, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0};
    EXPECT_EQ(t2p_sample_realize_palette(t2p_, buffer.data()), 0);
    EXPECT_EQ(buffer, (Bytes{1, 2, 3, 31, 32, 33, 11, 12, 13, 21, 22, 23}));
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
}

TEST_F(Tiff2PdfSample, PaletteOfFourComponentsAndOnePixel)
{
    const Bytes palette = {1, 2, 3, 4, 5, 6, 7, 8};
    ASSERT_NO_FATAL_FAILURE(setPalette(t2p_, 1, 1, 4, palette, 4));
    Bytes buffer = {1, 0, 0, 0};
    EXPECT_EQ(t2p_sample_realize_palette(t2p_, buffer.data()), 0);
    EXPECT_EQ(buffer, (Bytes{5, 6, 7, 8}));
}

TEST_F(Tiff2PdfSample, PaletteOfNoPixelsIsReportedAsOverflow)
{
    ASSERT_NO_FATAL_FAILURE(setPalette(t2p_, 0, 4, 3, {0, 0, 0}, 12));
    Bytes buffer(12, 7);
    EXPECT_EQ(t2p_sample_realize_palette(t2p_, buffer.data()), 1);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(
        diag_.errorsContain("Integer overflow computing palette sample count"));
    EXPECT_EQ(buffer, Bytes(12, 7));
}

TEST_F(Tiff2PdfSample, PaletteRefusesABufferTooSmall)
{
    for (const tsize_t datasize : {tsize_t{11}, tsize_t{0}, tsize_t{-1}})
    {
        ASSERT_NO_FATAL_FAILURE(setPalette(t2p_, 2, 2, 3, {0, 0, 0}, datasize));
        Bytes buffer(12, 0);
        EXPECT_EQ(t2p_sample_realize_palette(t2p_, buffer.data()), 1)
            << datasize;
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR) << datasize;
    }
    EXPECT_TRUE(diag_.errorsContain(
        "sample_count * component_count > t2p->tiff_datasize"));
}

/* A palette index beyond the palette stops the conversion, with a message,
 * but the error state is not set, so a caller which ignores the return
 * value goes on with a part-converted buffer.  tiff2pdf itself always
 * makes a palette with an entry for every index of the sample depth, and
 * ignores the return value.
 * See issue #1319. */
TEST_F(Tiff2PdfSample, PaletteIndexBeyondThePaletteLeavesTheErrorClear)
{
    const Bytes palette = {1, 2, 3, 11, 12, 13};
    ASSERT_NO_FATAL_FAILURE(setPalette(t2p_, 2, 1, 3, palette, 6));
    Bytes buffer = {2, 1, 9, 9, 9, 9};
    EXPECT_EQ(t2p_sample_realize_palette(t2p_, buffer.data()), 1);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    EXPECT_TRUE(diag_.errorsContain(
        "palette_offset + component_count > t2p->pdf_palettesize"));
    /* The last pixel was converted before the first failed. */
    EXPECT_EQ(buffer, (Bytes{2, 1, 9, 11, 12, 13}));
}

/* The words are those which TIFFReadRGBAImage() returns, with red in the
 * low byte, so the expected bytes do not depend on the byte order. */
uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(a) << 24);
}

Bytes firstBytes(const std::vector<uint32_t> &words, size_t n)
{
    const auto *p = reinterpret_cast<const uint8_t *>(words.data());
    return Bytes(p, p + n);
}

TEST_F(Tiff2PdfSample, AbgrWordsBecomeRgbBytes)
{
    std::vector<uint32_t> words = {abgr(1, 2, 3, 0), abgr(4, 5, 6, 255),
                                   abgr(7, 8, 9, 128)};
    EXPECT_EQ(t2p_sample_abgr_to_rgb(words.data(), 3), 9);
    EXPECT_EQ(firstBytes(words, 9), (Bytes{1, 2, 3, 4, 5, 6, 7, 8, 9}));
    std::vector<uint32_t> one = {abgr(200, 100, 50, 0)};
    EXPECT_EQ(t2p_sample_abgr_to_rgb(one.data(), 1), 3);
    EXPECT_EQ(firstBytes(one, 3), (Bytes{200, 100, 50}));
    std::vector<uint32_t> none = {abgr(1, 1, 1, 1)};
    EXPECT_EQ(t2p_sample_abgr_to_rgb(none.data(), 0), 0);
    EXPECT_EQ(none[0], abgr(1, 1, 1, 1));
}

TEST_F(Tiff2PdfSample, PremultipliedAlphaIsDropped)
{
    for (uint32_t n = 0; n <= 5; n++)
    {
        Bytes rgba(20, 0);
        Bytes expected;
        for (uint32_t i = 0; i < 5; i++)
        {
            for (uint32_t c = 0; c < 4; c++)
            {
                rgba[4 * i + c] = static_cast<uint8_t>(10 * i + c);
                if (c < 3 && i < n)
                {
                    expected.push_back(rgba[4 * i + c]);
                }
            }
        }
        const Bytes before = rgba;
        EXPECT_EQ(t2p_sample_rgbaa_to_rgb(data(rgba), n),
                  static_cast<tsize_t>(3 * n));
        EXPECT_EQ(Bytes(rgba.begin(), rgba.begin() + 3 * static_cast<long>(n)),
                  expected)
            << n;
        if (n == 0)
        {
            EXPECT_EQ(rgba, before);
        }
    }
}

/* The function adds 255 - alpha to each colour, which composites
 * premultiplied colour on white.  t2p_read_tiff_data() uses it for
 * unassociated alpha (ExtraSamples 2), and drops the alpha of associated
 * alpha, so the two are the wrong way round: unassociated colour greater
 * than alpha wraps round modulo 256.
 * See issue #1319. */
TEST_F(Tiff2PdfSample, UnassociatedAlphaAddsTheComplementAndWraps)
{
    std::vector<uint32_t> words = {
        abgr(10, 20, 30, 255), /* opaque: unchanged */
        abgr(0, 0, 0, 0),      /* transparent black: white */
        abgr(200, 1, 255, 0),  /* transparent colour: wraps, not white */
        abgr(100, 50, 25, 155)};
    EXPECT_EQ(t2p_sample_rgba_to_rgb(words.data(), 4), 12);
    EXPECT_EQ(firstBytes(words, 12),
              (Bytes{10, 20, 30, 255, 255, 255, 199, 0, 254, 200, 150, 125}));
    std::vector<uint32_t> none = {abgr(1, 2, 3, 4)};
    EXPECT_EQ(t2p_sample_rgba_to_rgb(none.data(), 0), 0);
    EXPECT_EQ(none[0], abgr(1, 2, 3, 4));
}

TEST_F(Tiff2PdfSample, LabSignedChromaBecomesUnsigned)
{
    Bytes lab = {0,   0x00, 0x7f, 255,  0x80, 0xff,
                 128, 0x01, 0x81, 0x12, 0x34, 0xc0};
    EXPECT_EQ(t2p_sample_lab_signed_to_unsigned(data(lab), 4), 12);
    EXPECT_EQ(lab, (Bytes{0, 0x80, 0xff, 255, 0x00, 0x7f, 128, 0x81, 0x01, 0x12,
                          0xb4, 0x40}));
    Bytes none = {1, 2, 3};
    EXPECT_EQ(t2p_sample_lab_signed_to_unsigned(data(none), 0), 0);
    EXPECT_EQ(none, (Bytes{1, 2, 3}));
}

/* -------------------------------------------------------------------- */
/* t2p.c                                                                 */

class Tiff2PdfT2p : public Tiff2PdfContext
{
};

TEST_F(Tiff2PdfT2p, DefaultContext)
{
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK);
    EXPECT_EQ(t2p_->pdf_majorversion, 1);
    EXPECT_EQ(t2p_->pdf_minorversion, 1);
    EXPECT_EQ(t2p_->pdf_defaultxres, 300.0f);
    EXPECT_EQ(t2p_->pdf_defaultyres, 300.0f);
    EXPECT_EQ(t2p_->pdf_defaultpagewidth, 612.0f);
    EXPECT_EQ(t2p_->pdf_defaultpagelength, 792.0f);
    EXPECT_EQ(t2p_->pdf_xrefcount, 3u);
    EXPECT_EQ(t2p_->tiff_maxdatasize, static_cast<tsize_t>(256) * 1024 * 1024);
    EXPECT_EQ(t2p_->pdf_defaultcompression, T2P_COMPRESS_NONE);
    EXPECT_EQ(t2p_->pdf_palette, nullptr);
    EXPECT_EQ(t2p_->pdf_xrefoffsets, nullptr);
    EXPECT_EQ(t2p_->tiff_pagecount, 0);
}

TEST_F(Tiff2PdfT2p, ValidateLeavesNoCompressionAlone)
{
    t2p_->pdf_defaultcompressionquality = 7777;
    t2p_validate(t2p_);
    EXPECT_EQ(t2p_->pdf_defaultcompressionquality, 7777);
    EXPECT_EQ(t2p_->pdf_minorversion, 1);
    EXPECT_TRUE(diag_.errors().empty());
}

#ifdef JPEG_SUPPORT
TEST_F(Tiff2PdfT2p, ValidateKeepsJpegQualitiesFrom1To100)
{
    t2p_->pdf_defaultcompression = T2P_COMPRESS_JPEG;
    const uint16_t cases[][2] = {{0, 0},     {1, 1},   {50, 50},
                                 {100, 100}, {101, 0}, {65535, 0}};
    for (const auto &c : cases)
    {
        t2p_->pdf_defaultcompressionquality = c[0];
        t2p_validate(t2p_);
        EXPECT_EQ(t2p_->pdf_defaultcompressionquality, c[1]) << c[0];
    }
    EXPECT_EQ(t2p_->pdf_minorversion, 1);
    EXPECT_TRUE(diag_.errors().empty());
}
#endif

#ifdef ZIP_SUPPORT
struct ZipQuality
{
    uint16_t given;
    uint16_t result;
    bool predictorWarning;
};

/* A quality is 100 * the zlib level + the PNG predictor.  A predictor of
 * 2 to 9 or above 15, or a level above 9, rejects the whole value; a
 * predictor is not implemented, and is dropped with a message.  The final
 * "%= 100" also drops the level, so a zlib level given with -q never
 * reaches the encoder: the usage text says to add 100 to 900 for it.
 * See issue #1319. */
TEST_F(Tiff2PdfT2p, ValidateNormalisesZipQualities)
{
    const ZipQuality cases[] = {
        {0, 0, false},   {1, 0, true},     {2, 0, false},    {9, 0, false},
        {10, 0, true},   {15, 0, true},    {16, 0, false},   {100, 0, false},
        {101, 0, true},  {110, 0, true},   {900, 0, false},  {915, 0, true},
        {916, 0, false}, {1000, 0, false}, {1010, 0, false},
    };
    t2p_->pdf_defaultcompression = T2P_COMPRESS_ZIP;
    for (const ZipQuality &c : cases)
    {
        GlobalDiagnostics::errors().clear();
        t2p_->pdf_minorversion = 1;
        t2p_->pdf_defaultcompressionquality = c.given;
        t2p_validate(t2p_);
        EXPECT_EQ(t2p_->pdf_defaultcompressionquality, c.result) << c.given;
        EXPECT_EQ(diag_.errorsContain("PNG Group predictor differencing not "
                                      "implemented"),
                  c.predictorWarning)
            << c.given;
        EXPECT_EQ(t2p_->pdf_minorversion, 2) << c.given;
    }
}

TEST_F(Tiff2PdfT2p, ValidateNeverLowersTheVersion)
{
    t2p_->pdf_defaultcompression = T2P_COMPRESS_ZIP;
    t2p_->pdf_minorversion = 3;
    t2p_validate(t2p_);
    EXPECT_EQ(t2p_->pdf_minorversion, 3);
}
#endif

TEST_F(Tiff2PdfT2p, FreeAcceptsNull) { t2p_free(nullptr); }

/* The leak and address checkers confirm that everything is freed, once. */
TEST_F(Tiff2PdfT2p, FreeAcceptsAPartFilledContext)
{
    t2p_->pdf_xrefoffsets =
        static_cast<uint32_t *>(_TIFFmalloc(8 * sizeof(uint32_t)));
    t2p_->pdf_palette = static_cast<unsigned char *>(_TIFFmalloc(768));
    ASSERT_NO_FATAL_FAILURE(allocatePages(3));
    ASSERT_NO_FATAL_FAILURE(allocateTiles(4)); /* only the first has tiles */
    renew();
    /* pages without a tile list: the pagecount stays zero */
    t2p_->tiff_pages = static_cast<T2P_PAGE *>(_TIFFmalloc(sizeof(T2P_PAGE)));
    ASSERT_NE(t2p_->tiff_pages, nullptr);
    renew();
}

} // namespace
