/*
 * In-process tests of the PDF writers of tiff2pdf (tools/tiff2pdf/pdf.c and
 * xobject.c): see test_tool_tiff2pdf_internals.cpp.  The tests of output
 * failures are in test_tool_tiff2pdf_internals_failure.cpp.
 */

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2pdf_internals.h"

using namespace t2ptest;

namespace
{

/* -------------------------------------------------------------------- */
/* pdf.c: the simple writers                                             */

class Tiff2PdfPdf : public Tiff2PdfConvert
{
  protected:
    /* What one writer call wrote, checking that it returned the length. */
    template <typename Call> std::string emitted(const Call &call)
    {
        const std::string before = written();
        const tsize_t n = call();
        const std::string after = written();
        EXPECT_EQ(static_cast<size_t>(n), after.size() - before.size());
        return after.substr(before.size());
    }

    std::string pdfString(const std::string &text)
    {
        return emitted([&]
                       { return t2p_write_pdf_string(text.c_str(), out()); });
    }
};

TEST_F(Tiff2PdfPdf, HeaderGivesTheVersionAndABinaryComment)
{
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_header(t2p_, out()); }),
              "%PDF-1.1 \n%\342\343\317\323\n");
    t2p_->pdf_majorversion = 0x102; /* only the low byte is used */
    t2p_->pdf_minorversion = 0x203;
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_header(t2p_, out()); }),
              "%PDF-2.3 \n%\342\343\317\323\n");
}

TEST_F(Tiff2PdfPdf, ObjectStartAndEnd)
{
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_obj_start(7, out()); }),
              "7 0 obj\n");
    EXPECT_EQ(
        emitted([&] { return t2p_write_pdf_obj_start(UINT32_MAX, out()); }),
        "4294967295 0 obj\n");
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_obj_end(out()); }),
              "endobj\n");
}

TEST_F(Tiff2PdfPdf, StreamLength)
{
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_stream_length(0, out()); }),
              "0\n");
    EXPECT_EQ(
        emitted([&] { return t2p_write_pdf_stream_length(123456, out()); }),
        "123456\n");
}

TEST_F(Tiff2PdfPdf, StreamDictGivesALengthOrAReference)
{
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_stream_dict(42, 9, out()); }),
              "/Length 42\n");
    EXPECT_EQ(emitted([&] { return t2p_write_pdf_stream_dict(0, 9, out()); }),
              "/Length 9 0 R \n");
}

TEST_F(Tiff2PdfPdf, StringsOfPrintableText)
{
    EXPECT_EQ(pdfString("Hello, world!"), "(Hello, world!)");
    EXPECT_EQ(pdfString(""), "()");
    EXPECT_EQ(pdfString("~ }"), "(~ })");
}

TEST_F(Tiff2PdfPdf, StringsEscapeParenthesesAndBackslashes)
{
    EXPECT_EQ(pdfString("a(b)c\\d"), "(a\\(b\\)c\\\\d)");
}

TEST_F(Tiff2PdfPdf, StringsWriteOtherBytesAsOctal)
{
    EXPECT_EQ(pdfString("\x01\t\n\r\x1f"), "(\\001\\011\\012\\015\\037)");
    EXPECT_EQ(pdfString("\x7f\x80\xc3\xff"), "(\\177\\200\\303\\377)");
}

TEST_F(Tiff2PdfPdf, StringsLongerThanTheBuffer)
{
    const std::string text(2000, 'x');
    EXPECT_EQ(pdfString(text), "(" + text + ")");
}

TEST_F(Tiff2PdfPdf, CrossReferenceTables)
{
    const std::string head = "xref\n0 ";
    const std::string free = " \n0000000000 65535 f \n";
    for (const uint32_t count : {0u, 1u, 3u, 100u})
    {
        _TIFFfree(t2p_->pdf_xrefoffsets);
        t2p_->pdf_xrefoffsets = static_cast<uint32_t *>(
            _TIFFmalloc((static_cast<tmsize_t>(count) + 1) * 4));
        ASSERT_NE(t2p_->pdf_xrefoffsets, nullptr);
        t2p_->pdf_xrefcount = count;
        std::string expected = head;
        expected += std::to_string(count + 1);
        expected += free;
        for (uint32_t i = 0; i < count; i++)
        {
            t2p_->pdf_xrefoffsets[i] = 1000000u * i + 15u;
            char line[32];
            std::snprintf(line, sizeof(line), "%010u 00000 n \n",
                          t2p_->pdf_xrefoffsets[i]);
            expected += line;
        }
        EXPECT_EQ(emitted([&] { return t2p_write_pdf_xreftable(t2p_, out()); }),
                  expected)
            << count;
    }
}

TEST_F(Tiff2PdfPdf, Trailer)
{
    for (const uint32_t count : {0u, 1u, 100u})
    {
        t2p_->pdf_xrefcount = count;
        const std::string text =
            emitted([&] { return t2p_write_pdf_trailer(t2p_, out()); });
        std::string start = "trailer\n<<\n/Size ";
        start += std::to_string(count + 1);
        start += '\n';
        EXPECT_EQ(text.substr(0, start.size()), start) << count;
    }
    t2p_->pdf_xrefcount = 7;
    t2p_->pdf_catalog = 1;
    t2p_->pdf_info = 2;
    t2p_->pdf_startxref = 4321;
    const std::string trailer =
        emitted([&] { return t2p_write_pdf_trailer(t2p_, out()); });
    /* the file identifier is random: 32 upper-case hexadecimal digits */
    const std::string id = t2p_->pdf_fileid;
    ASSERT_EQ(id.size(), 32u);
    EXPECT_EQ(id.find_first_not_of("0123456789ABCDEF"), std::string::npos);
    EXPECT_EQ(trailer, "trailer\n<<\n/Size 8\n/Root 1 0 R \n/Info 2 0 R \n"
                       "/ID[<" +
                           id + "><" + id + ">]\n>>\nstartxref\n4321\n%%EOF\n");
}

/* The date which t2p_pdf_tifftime() takes from an input with @p datetime,
 * or without a DateTime tag if it is null. */
class Tiff2PdfTime : public Tiff2PdfPdf
{
  protected:
    std::string dateOf(const char *datetime)
    {
        makePage(Image(),
                 [&](TIFF *tif)
                 {
                     if (datetime != nullptr)
                     {
                         ASSERT_EQ(
                             TIFFSetField(tif, TIFFTAG_DATETIME, datetime), 1);
                     }
                 });
        std::memset(t2p_->pdf_datetime, 0, sizeof(t2p_->pdf_datetime));
        t2p_pdf_tifftime(t2p_, in_);
        return t2p_->pdf_datetime;
    }

    /* "D:" and 14 digits of a time between @p before and now. */
    static void expectNow(const std::string &date, time_t before)
    {
        ASSERT_EQ(date.size(), 16u) << date;
        EXPECT_EQ(date.substr(0, 2), "D:");
        EXPECT_EQ(date.find_first_not_of("0123456789", 2), std::string::npos)
            << date;
        const time_t after = std::time(nullptr);
        char low[32];
        char high[32];
        ASSERT_NE(std::strftime(low, sizeof(low), "D:%Y%m%d%H%M%S",
                                std::localtime(&before)),
                  0u);
        ASSERT_NE(std::strftime(high, sizeof(high), "D:%Y%m%d%H%M%S",
                                std::localtime(&after)),
                  0u);
        EXPECT_GE(date, low);
        EXPECT_LE(date, high);
    }
};

TEST_F(Tiff2PdfTime, ADateTimeIsReformatted)
{
    EXPECT_EQ(dateOf("2024:01:02 03:04:05"), "D:20240102030405");
    EXPECT_EQ(dateOf("2024:01:02 03:04:05 +01:00"), "D:20240102030405");
    /* The positions are copied without any check of what is in them. */
    EXPECT_EQ(dateOf("abcdefghijklmnopqrs"), "D:abcdfgijlmoprs");
}

TEST_F(Tiff2PdfTime, AShortOrAbsentDateTimeGivesTheCurrentTime)
{
    const time_t before = std::time(nullptr);
    expectNow(dateOf("2024:01:02 03:04:0"), before);
    expectNow(dateOf(""), before);
    expectNow(dateOf(nullptr), before);
}

/* -------------------------------------------------------------------- */
/* pdf.c: the document information, through t2p_write_pdf()              */

class Tiff2PdfDocument : public Tiff2PdfPdf
{
  protected:
    void makeTagged()
    {
        makePage(Image(),
                 [](TIFF *tif)
                 {
                     TIFFSetField(tif, TIFFTAG_DATETIME, "2024:01:02 03:04:05");
                     TIFFSetField(tif, TIFFTAG_SOFTWARE, "soft(ware)");
                     TIFFSetField(tif, TIFFTAG_ARTIST, "an artist");
                     TIFFSetField(tif, TIFFTAG_DOCUMENTNAME, "a title");
                     TIFFSetField(tif, TIFFTAG_IMAGEDESCRIPTION, "a subject");
                 });
    }

    /* The information dictionary, object 2. */
    static std::string info(const std::string &pdf)
    {
        const size_t at = pdf.find("2 0 obj\n");
        return at == std::string::npos
                   ? std::string()
                   : pdf.substr(at, pdf.find("endobj", at) - at);
    }

    static std::string producer()
    {
        return "/Producer (libtiff / tiff2pdf - " +
               std::to_string(TIFFLIB_VERSION) + ")\n";
    }
};

TEST_F(Tiff2PdfDocument, InformationComesFromTheTags)
{
    ASSERT_NO_FATAL_FAILURE(makeTagged());
    const std::string pdf = convertValid();
    EXPECT_EQ(info(pdf), "2 0 obj\n<< \n/CreationDate (D:20240102030405)\n"
                         "/ModDate (D:20240102030405)\n" +
                             producer() +
                             "/Creator (soft\\(ware\\))\n"
                             "/Author (an artist)\n"
                             "/Title (a title)\n"
                             "/Subject (a subject)\n"
                             ">> \n");
}

TEST_F(Tiff2PdfDocument, SettingsReplaceTheTags)
{
    ASSERT_NO_FATAL_FAILURE(makeTagged());
    std::snprintf(t2p_->pdf_datetime, sizeof(t2p_->pdf_datetime), "D:1999");
    const auto set = [](char *field, const char *text, int &flag)
    {
        std::snprintf(field, 8, "%s", text);
        flag = 1;
    };
    set(t2p_->pdf_creator, "c", t2p_->pdf_creator_set);
    set(t2p_->pdf_author, "a", t2p_->pdf_author_set);
    set(t2p_->pdf_title, "t", t2p_->pdf_title_set);
    set(t2p_->pdf_subject, "s", t2p_->pdf_subject_set);
    set(t2p_->pdf_keywords, "k", t2p_->pdf_keywords_set);
    EXPECT_EQ(info(convertValid()), "2 0 obj\n<< \n/CreationDate (D:1999)\n"
                                    "/ModDate (D:1999)\n" +
                                        producer() +
                                        "/Creator (c)\n/Author (a)\n"
                                        "/Title (t)\n/Subject (s)\n"
                                        "/Keywords (k)\n>> \n");
}

TEST_F(Tiff2PdfDocument, EmptySettingsLeaveOutTheEntry)
{
    ASSERT_NO_FATAL_FAILURE(makeTagged());
    t2p_->pdf_creator_set = 1;
    t2p_->pdf_author_set = 1;
    t2p_->pdf_title_set = 1;
    t2p_->pdf_subject_set = 1;
    t2p_->pdf_keywords_set = 1;
    EXPECT_EQ(info(convertValid()),
              "2 0 obj\n<< \n/CreationDate (D:20240102030405)\n"
              "/ModDate (D:20240102030405)\n" +
                  producer() + ">> \n");
}

/* The usage text and main() say that an empty date, as given by -e "",
 * leaves out the date, but an empty date is taken as not set.
 * See issue #1319. */
TEST_F(Tiff2PdfDocument, AnEmptyDateIsReplacedByTheInputDate)
{
    ASSERT_NO_FATAL_FAILURE(makeTagged());
    t2p_->pdf_datetime[0] = '\0';
    EXPECT_TRUE(
        contains(info(convertValid()), "/CreationDate (D:20240102030405)"));
}

TEST_F(Tiff2PdfDocument, CopyrightIsTheAuthorWithoutAnArtist)
{
    makePage(Image(), [](TIFF *tif)
             { TIFFSetField(tif, TIFFTAG_COPYRIGHT, "the owner"); });
    EXPECT_TRUE(contains(info(convertValid()), "/Author (the owner)\n"));
}

/* Without any tag, only the date and producer are written. */
TEST_F(Tiff2PdfDocument, NoTags)
{
    makePage(Image());
    const std::string dictionary = info(convertValid());
    EXPECT_EQ(countOf(dictionary, "/Creator"), 0u);
    EXPECT_EQ(countOf(dictionary, "/Author"), 0u);
    EXPECT_TRUE(contains(dictionary, producer()));
}

TEST_F(Tiff2PdfDocument, CatalogFitWindow)
{
    makePage(Image());
    t2p_->pdf_fitwindow = 1;
    EXPECT_TRUE(contains(convertValid(),
                         "1 0 obj\n<< \n/Type /Catalog \n/Pages 3 0 R \n"
                         "/ViewerPreferences <</FitWindow true>>\n>>\nendobj"));
    renew();
    makePage(Image());
    EXPECT_TRUE(contains(convertValid(),
                         "1 0 obj\n<< \n/Type /Catalog \n/Pages 3 0 R \n>>\n"));
}

/* Twenty pages: the list of kids is broken after each eighth. */
TEST_F(Tiff2PdfDocument, ManyPages)
{
    makeInput(
        [](TIFF *tif)
        {
            Image image;
            image.width = 2;
            image.length = 2;
            for (int i = 0; i < 20; i++)
            {
                writePage(tif, image, noTags);
            }
        });
    const std::string pdf = convertValid();
    EXPECT_TRUE(contains(pdf, "/Type /Pages \n/Kids [ 4 0 R "));
    EXPECT_TRUE(contains(pdf, "] \n/Count 20 \n>> \n"));
    EXPECT_TRUE(contains(pdf, "39 0 R \n"));
    EXPECT_EQ(countOf(pdf, "/Type /Page \n"), 20u);
    EXPECT_TRUE(contains(pdf, "/Im20 "));
}

TEST_F(Tiff2PdfDocument, ASingleImagePage)
{
    Image image;
    image.width = 16;
    image.length = 8;
    makePage(image);
    const std::string pdf = convertValid();
    EXPECT_TRUE(contains(
        pdf, "<<\n/Type /Page \n/Parent 3 0 R \n/MediaBox [0.0000 0.0000 "
             "3.8400 1.9200] \n/Contents 5 0 R \n/Resources << \n/XObject "
             "<<\n/Im1 7 0 R >>\n/ProcSet [ /ImageB ]\n>>\n>>\n"));
    EXPECT_TRUE(contains(
        pdf, "q  3.8400 0.0000 0.0000 1.9200 0.0000 0.0000 cm /Im1 Do Q\n"));
    EXPECT_EQ(imageStream(pdf), asString(patternBytes(128, 0)));
}

TEST_F(Tiff2PdfDocument, ATiledPage)
{
    Image image;
    image.width = 40;
    image.length = 20;
    image.tileWidth = 16;
    image.tileLength = 16;
    makePage(image);
    const std::string pdf = convertValid();
    /* three tiles by two, five objects to a line of four */
    EXPECT_TRUE(contains(pdf, "/XObject <<\n/Im1_1 7 0 R /Im1_2 9 0 R "
                              "/Im1_3 11 0 R /Im1_4 13 0 R \n/Im1_5 15 0 R "
                              "/Im1_6 17 0 R >>\n"));
    EXPECT_EQ(countOf(pdf, " Do Q\n"), 6u);
    EXPECT_TRUE(contains(pdf, " cm /Im1_6 Do Q\n"));
}

TEST_F(Tiff2PdfDocument, ProcSetsOfColourImages)
{
    Image image;
    image.spp = 3;
    image.photometric = PHOTOMETRIC_RGB;
    makePage(image);
    EXPECT_TRUE(contains(convertValid(), "/ProcSet [ /ImageC ]\n"));
    renew();
    makePage(palette(), colormap(8));
    EXPECT_TRUE(contains(convertValid(), "/ProcSet [ /ImageC /ImageI ]\n"));
}

/* -------------------------------------------------------------------- */
/* xobject.c                                                             */

class Tiff2PdfXobject : public Tiff2PdfPdf
{
  protected:
    void SetUp() override
    {
        Tiff2PdfPdf::SetUp();
        ASSERT_NO_FATAL_FAILURE(allocatePages(1));
        t2p_->tiff_width = 16;
        t2p_->tiff_length = 8;
        t2p_->tiff_bitspersample = 8;
        t2p_->tiff_samplesperpixel = 1;
        t2p_->tiff_photometric = PHOTOMETRIC_MINISBLACK;
        t2p_->pdf_colorspace = T2P_CS_GRAY;
        t2p_->pdf_compression = T2P_COMPRESS_NONE;
        t2p_->pdf_xrefcount = 4;
    }

    std::string dictionary(ttile_t tile = 0)
    {
        return emitted(
            [&]
            { return t2p_write_pdf_xobject_stream_dict(tile, t2p_, out()); });
    }

    /* The dictionary of the settings of SetUp(), with @p end after the
     * colour space. */
    static std::string expected(const std::string &colorspace,
                                const std::string &end = "")
    {
        return "/Length 5 0 R \n/Type /XObject \n/Subtype /Image \n"
               "/Name /Im1\n/Width 16\n/Height 8\n/BitsPerComponent 8\n"
               "/ColorSpace " +
               colorspace + end;
    }

    /* Only the colour space. */
    std::string colorSpace()
    {
        const std::string d = dictionary();
        const size_t at = d.find("/ColorSpace ");
        return at == std::string::npos ? d : d.substr(at + 12);
    }
};

t2p_cs_t cs(int bits) { return static_cast<t2p_cs_t>(bits); }

/* The numbers of the array which follows @p key, up to its ']'. */
std::vector<double> numbersAfter(const std::string &text,
                                 const std::string &key)
{
    std::vector<double> numbers;
    const size_t at = text.find(key);
    if (at == std::string::npos)
    {
        return numbers;
    }
    const char *next = text.c_str() + at + key.size();
    for (;;)
    {
        char *end = nullptr;
        const double value = std::strtod(next, &end);
        if (end == next)
        {
            return numbers;
        }
        numbers.push_back(value);
        next = end;
    }
}

TEST_F(Tiff2PdfXobject, APlainGrayImage)
{
    EXPECT_EQ(dictionary(), expected("/DeviceGray \n"));
    t2p_->pdf_image_interpolate = 1;
    EXPECT_EQ(dictionary(), expected("/DeviceGray \n", "\n/Interpolate true"));
}

TEST_F(Tiff2PdfXobject, DeviceColourSpaces)
{
    const std::pair<int, const char *> cases[] = {
        {T2P_CS_BILEVEL, "/DeviceGray \n"},
        {T2P_CS_GRAY, "/DeviceGray \n"},
        {T2P_CS_RGB, "/DeviceRGB \n"},
        {T2P_CS_CMYK, "/DeviceCMYK \n"}};
    for (const auto &c : cases)
    {
        t2p_->pdf_colorspace = cs(c.first);
        EXPECT_EQ(colorSpace(), c.second) << c.first;
    }
}

TEST_F(Tiff2PdfXobject, AnIndexedColourSpace)
{
    t2p_->pdf_colorspace = cs(T2P_CS_RGB | T2P_CS_PALETTE);
    t2p_->pdf_palettecs = 12;
    EXPECT_EQ(colorSpace(), "[ /Indexed /DeviceRGB \n255 12 0 R ]\n");
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_PALETTE));
    t2p_->tiff_bitspersample = 4;
    t2p_->pdf_colorspace = cs(T2P_CS_CMYK | T2P_CS_PALETTE);
    EXPECT_EQ(colorSpace(), "[ /Indexed /DeviceCMYK \n15 12 0 R ]\n");
}

TEST_F(Tiff2PdfXobject, AnIccColourSpaceRefersToTheProfile)
{
    t2p_->pdf_colorspace = cs(T2P_CS_GRAY | T2P_CS_ICCBASED);
    t2p_->pdf_icccs = 21;
    EXPECT_EQ(colorSpace(), "[/ICCBased 21 0 R] \n");
}

TEST_F(Tiff2PdfXobject, ALabColourSpace)
{
    t2p_->pdf_colorspace = T2P_CS_LAB;
    t2p_->tiff_whitechromaticities[0] = 0.3127f;
    t2p_->tiff_whitechromaticities[1] = 0.3290f;
    const int range[4] = {-127, 127, -100, 100};
    std::memcpy(t2p_->pdf_labrange, range, sizeof(range));
    EXPECT_EQ(colorSpace(), "[/Lab << \n/WhitePoint [0.9505 1.0000 1.0891] \n"
                            "/Range [-127 127 -100 100] \n>>] \n");
}

/* A white point with no y is not normalised. */
TEST_F(Tiff2PdfXobject, ADegenerateWhitePointIsLeftAsItIs)
{
    t2p_->pdf_colorspace = T2P_CS_LAB;
    t2p_->tiff_whitechromaticities[0] = 0.25f;
    t2p_->tiff_whitechromaticities[1] = 0.0f;
    EXPECT_TRUE(
        contains(colorSpace(), "/WhitePoint [0.2500 0.0000 0.7500] \n"));
}

TEST_F(Tiff2PdfXobject, ACalibratedGrayColourSpace)
{
    t2p_->pdf_colorspace = cs(T2P_CS_GRAY | T2P_CS_CALGRAY);
    t2p_->tiff_whitechromaticities[0] = 0.3127f;
    t2p_->tiff_whitechromaticities[1] = 0.3290f;
    EXPECT_EQ(colorSpace(), "[/CalGray << \n/WhitePoint [0.9505 1.0000 "
                            "1.0891] \n/Gamma 2.2 \n>>] \n");
}

/* The sRGB primaries and D65 white point give the sRGB to XYZ matrix. */
TEST_F(Tiff2PdfXobject, ACalibratedRgbColourSpace)
{
    t2p_->pdf_colorspace = cs(T2P_CS_RGB | T2P_CS_CALRGB);
    t2p_->tiff_whitechromaticities[0] = 0.3127f;
    t2p_->tiff_whitechromaticities[1] = 0.3290f;
    const float primaries[6] = {0.64f, 0.33f, 0.30f, 0.60f, 0.15f, 0.06f};
    std::memcpy(t2p_->tiff_primarychromaticities, primaries, sizeof(primaries));
    const std::string space = colorSpace();
    EXPECT_EQ(space.compare(0, 14, "[/CalRGB << \n/"), 0) << space;
    const std::vector<double> w = numbersAfter(space, "/WhitePoint [");
    const std::vector<double> m = numbersAfter(space, "/Matrix [");
    ASSERT_EQ(w.size(), 3u) << space;
    ASSERT_EQ(m.size(), 9u) << space;
    const double white[3] = {0.9505, 1.0, 1.0891};
    const double matrix[9] = {0.4124, 0.2126, 0.0193, 0.3576, 0.7152,
                              0.1192, 0.1805, 0.0722, 0.9505};
    for (int i = 0; i < 3; i++)
    {
        EXPECT_NEAR(w[i], white[i], 0.0002) << i;
    }
    for (int i = 0; i < 9; i++)
    {
        EXPECT_NEAR(m[i], matrix[i], 0.0002) << i;
    }
    EXPECT_TRUE(contains(space, "/Gamma [2.2 2.2 2.2] \n>>] \n"));
}

TEST_F(Tiff2PdfXobject, DecodeArrayInvertsEachSample)
{
    t2p_->pdf_switchdecode = 1;
    t2p_->tiff_samplesperpixel = 3;
    t2p_->pdf_colorspace = T2P_CS_RGB;
    EXPECT_EQ(dictionary(),
              expected("/DeviceRGB \n", "/Decode [ 1 0 1 0 1 0 ]\n"));
}

/* A tile: the name has its number, and the size is that of the part inside
 * the image unless the whole padded tile is passed through. */
TEST_F(Tiff2PdfXobject, TileSizes)
{
    T2P_TILES &tiles = t2p_->tiff_tiles[0];
    ASSERT_NO_FATAL_FAILURE(allocateTiles(4));
    tiles.tiles_tilecountx = 2;
    tiles.tiles_tilewidth = 16;
    tiles.tiles_tilelength = 16;
    tiles.tiles_edgetilewidth = 8;
    tiles.tiles_edgetilelength = 4;
    const auto size = [&](ttile_t tile, int width, int height)
    {
        const std::string d = dictionary(tile);
        EXPECT_TRUE(contains(d, "/Name /Im1_" + std::to_string(tile) + "\n"));
        EXPECT_TRUE(contains(d, "/Width " + std::to_string(width) +
                                    "\n/Height " + std::to_string(height) +
                                    "\n"))
            << d;
    };
    size(1, 16, 16);
    size(2, 8, 16);
    size(3, 16, 4);
    size(4, 8, 4);
    tiles.tiles_tiles[3].tile_padwidth = 1;
    size(4, 16, 4);
    tiles.tiles_tiles[3].tile_padlength = 1;
    size(4, 16, 16);
}

#ifdef CCITT_SUPPORT
TEST_F(Tiff2PdfXobject, Group4Parameters)
{
    t2p_->pdf_colorspace = T2P_CS_BILEVEL;
    t2p_->tiff_bitspersample = 1;
    t2p_->pdf_compression = T2P_COMPRESS_G4;
    const std::string head = "/Filter /CCITTFaxDecode /DecodeParms << /K -1 ";
    EXPECT_TRUE(contains(dictionary(),
                         head + "/Columns 16 /Rows 8 /BlackIs1 true >>\n"));
    /* switched decoding of bilevel Group 4 is expressed by BlackIs1, and
     * there is no Decode array */
    t2p_->pdf_switchdecode = 1;
    const std::string d = dictionary();
    EXPECT_TRUE(contains(d, head + "/Columns 16 /Rows 8>>\n")) << d;
    EXPECT_FALSE(contains(d, "/Decode [")) << d;

    T2P_TILES &tiles = t2p_->tiff_tiles[0];
    ASSERT_NO_FATAL_FAILURE(allocateTiles(4));
    tiles.tiles_tilecountx = 2;
    tiles.tiles_tilewidth = 32;
    tiles.tiles_tilelength = 16;
    tiles.tiles_edgetilewidth = 8;
    tiles.tiles_edgetilelength = 4;
    EXPECT_TRUE(contains(dictionary(1), head + "/Columns 32 /Rows 16>>\n"));
    EXPECT_TRUE(contains(dictionary(4), head + "/Columns 8 /Rows 4>>\n"));
}
#endif

#ifdef ZIP_SUPPORT
TEST_F(Tiff2PdfXobject, DeflateParameters)
{
    t2p_->pdf_compression = T2P_COMPRESS_ZIP;
    t2p_->pdf_compressionquality = 900; /* no predictor */
    EXPECT_EQ(dictionary(),
              expected("/DeviceGray \n", "/Filter /FlateDecode "));
    t2p_->pdf_compressionquality = 2;
    t2p_->tiff_samplesperpixel = 3;
    EXPECT_EQ(dictionary(),
              expected("/DeviceGray \n",
                       "/Filter /FlateDecode /DecodeParms << /Predictor 2 "
                       "/Columns 16 /Colors 3 /BitsPerComponent 8>>\n"));
}
#endif

#ifdef JPEG_SUPPORT
TEST_F(Tiff2PdfXobject, DctColorTransform)
{
    t2p_->pdf_compression = T2P_COMPRESS_JPEG;
    const std::string none = "/Filter /DCTDecode ";
    const std::string zero =
        "/Filter /DCTDecode /DecodeParms << /ColorTransform 0 >>\n";
    const std::string one =
        "/Filter /DCTDecode /DecodeParms << /ColorTransform 1 >>\n";
    const auto filter = [&](ttile_t tile)
    {
        const std::string d = dictionary(tile);
        const size_t at = d.find("/Filter ");
        return at == std::string::npos ? d : d.substr(at);
    };
    EXPECT_EQ(filter(0), one);
    t2p_->tiff_photometric = PHOTOMETRIC_YCBCR;
    EXPECT_EQ(filter(0), none);
    t2p_->pdf_colorspace = T2P_CS_CMYK;
    EXPECT_EQ(filter(0), zero);
    /* the tiles of RGB data passed through code RGB, the strips carry a
     * marker which says so */
    ASSERT_NO_FATAL_FAILURE(allocateTiles(1));
    t2p_->tiff_tiles[0].tiles_tilecountx = 1;
    t2p_->tiff_tiles[0].tiles_tilewidth = 16;
    t2p_->tiff_tiles[0].tiles_tilelength = 16;
    t2p_->pdf_colorspace = T2P_CS_RGB;
    t2p_->tiff_photometric = PHOTOMETRIC_RGB;
    t2p_->pdf_transcode = T2P_TRANSCODE_RAW;
    EXPECT_EQ(filter(1), zero);
    EXPECT_EQ(filter(0), one);
    t2p_->pdf_transcode = T2P_TRANSCODE_ENCODE;
    EXPECT_EQ(filter(1), one);
}
#endif

TEST_F(Tiff2PdfXobject, TransferDictionary)
{
    const auto dict = [&]
    { return emitted([&] { return t2p_write_pdf_transfer(t2p_, out()); }); };
    t2p_->pdf_xrefcount = 7;
    t2p_->tiff_transferfunctioncount = 1;
    EXPECT_EQ(dict(), "<< /Type /ExtGState \n/TR 8 0 R  >> \n");
    t2p_->tiff_transferfunctioncount = 3;
    EXPECT_EQ(dict(), "<< /Type /ExtGState \n/TR [ 8 0 R 9 0 R 10 0 R "
                      "/Identity ]  >> \n");
}

TEST_F(Tiff2PdfXobject, TransferFunctionDictionaryAndSamples)
{
    t2p_->tiff_bitspersample = 2;
    EXPECT_EQ(
        emitted([&] { return t2p_write_pdf_transfer_dict(t2p_, out(), 0); }),
        "/FunctionType 0 \n/Domain [0.0 1.0] \n/Range [0.0 1.0] \n"
        "/Size [4] \n/BitsPerSample 16 \n/Length 8\n");
    uint16_t curves[3][4] = {
        {0x0102, 0x0304, 0x0506, 0x0708}, {1, 2, 3, 4}, {5, 6, 7, 8}};
    for (uint16_t i = 0; i < 3; i++)
    {
        t2p_->tiff_transferfunction[i] = curves[i];
    }
    /* PDF takes 16-bit samples with the high byte first, but they are
     * written as they are in memory, which is the wrong way round on a
     * little-endian host.
     * See issue #1319. */
    for (uint16_t i = 0; i < 3; i++)
    {
        const std::string samples = emitted(
            [&] { return t2p_write_pdf_transfer_stream(t2p_, out(), i); });
        EXPECT_EQ(samples,
                  std::string(reinterpret_cast<const char *>(curves[i]),
                              sizeof(curves[i])))
            << i;
    }
}

TEST_F(Tiff2PdfXobject, TransferFunctionsOfTooManyBitsWriteNothing)
{
    t2p_->tiff_bitspersample = 32;
    EXPECT_EQ(
        emitted([&] { return t2p_write_pdf_transfer_dict(t2p_, out(), 0); }),
        "");
    EXPECT_EQ(
        emitted([&] { return t2p_write_pdf_transfer_stream(t2p_, out(), 0); }),
        "");
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
}

TEST_F(Tiff2PdfXobject, IccProfileDictionaryAndData)
{
    unsigned char profile[5] = {'a', 0, 'b', 0xff, 'c'};
    t2p_->tiff_iccprofile = profile;
    t2p_->tiff_iccprofilelength = 5;
    t2p_->tiff_samplesperpixel = 3;
    t2p_->pdf_colorspace = cs(T2P_CS_RGB | T2P_CS_ICCBASED);
    EXPECT_EQ(
        emitted([&] { return t2p_write_pdf_xobject_icccs_dict(t2p_, out()); }),
        "/N 3 \n/Alternate /DeviceRGB \n/Length 5\n");
    EXPECT_EQ(t2p_->pdf_colorspace, cs(T2P_CS_RGB | T2P_CS_ICCBASED));
    EXPECT_EQ(
        emitted([&]
                { return t2p_write_pdf_xobject_icccs_stream(t2p_, out()); }),
        std::string(reinterpret_cast<char *>(profile), 5));
}

TEST_F(Tiff2PdfXobject, PaletteStream)
{
    t2p_->pdf_palette = static_cast<unsigned char *>(_TIFFmalloc(6));
    ASSERT_NE(t2p_->pdf_palette, nullptr);
    std::memcpy(t2p_->pdf_palette, "\0\1\2\3\4\5", 6);
    t2p_->pdf_palettesize = 6;
    EXPECT_EQ(
        emitted(
            [&]
            { return t2p_write_pdf_xobject_palettecs_stream(t2p_, out()); }),
        std::string("\0\1\2\3\4\5", 6));
}

/* -------------------------------------------------------------------- */
/* Whole documents with the optional objects                             */

TEST_F(Tiff2PdfDocument, PaletteImage)
{
    makePage(palette(), colormap(8));
    const std::string pdf = convertValid();
    EXPECT_TRUE(contains(pdf, "/ColorSpace [ /Indexed /DeviceRGB \n255 "));
    std::string table;
    for (int i = 0; i < 256; i++)
    {
        table += static_cast<char>(i);
        table += static_cast<char>(255 - i);
        table += static_cast<char>(i ^ 0x55);
    }
    EXPECT_TRUE(
        contains(pdf, "/Length 768\n >>\nstream\n" + table + "\nendstream\n"));
    EXPECT_EQ(imageStream(pdf), asString(patternBytes(128, 0)));
}

TEST_F(Tiff2PdfDocument, TransferFunctions)
{
    static uint16_t curve[3][256];
    for (int c = 0; c < 3; c++)
    {
        for (int i = 0; i < 256; i++)
        {
            curve[c][i] = static_cast<uint16_t>(257 * i + c);
        }
    }
    for (const uint16_t spp : {uint16_t{1}, uint16_t{3}})
    {
        renew();
        Image image;
        image.spp = spp;
        image.photometric = spp == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB;
        makePage(image,
                 [&](TIFF *tif)
                 {
                     ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION,
                                            curve[0], curve[1], curve[2]),
                               1);
                 });
        const std::string pdf = convertValid();
        EXPECT_TRUE(contains(pdf, "%PDF-1.2 ")) << spp;
        EXPECT_TRUE(contains(pdf, "/ExtGState <</GS1 7 0 R >> \n")) << spp;
        EXPECT_TRUE(contains(pdf, "q /GS1 gs  ")) << spp;
        EXPECT_EQ(countOf(pdf, "/FunctionType 0 \n"), spp) << spp;
        EXPECT_EQ(contains(pdf, "/Identity ]"), spp == 3);
    }
}

TEST_F(Tiff2PdfDocument, TransferFunctionsOfATiledPage)
{
    static uint16_t curve[256] = {0, 1, 2};
    Image image;
    image.width = 32;
    image.length = 16;
    image.tileWidth = 16;
    image.tileLength = 16;
    makePage(
        image, [&](TIFF *tif)
        { ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve), 1); });
    const std::string pdf = convertValid();
    EXPECT_EQ(countOf(pdf, "q /GS1 gs  "), 2u);
}

/* The transfer functions must be of the same number on every page. */
TEST_F(Tiff2PdfDocument, PagesWithDifferentTransferFunctionsAreRefused)
{
    static uint16_t curve[256] = {0, 1, 2};
    makeInput(
        [](TIFF *tif)
        {
            writePage(tif, Image(), [](TIFF *t)
                      { TIFFSetField(t, TIFFTAG_TRANSFERFUNCTION, curve); });
            writePage(tif, Image(), noTags);
        });
    convert();
    EXPECT_EQ(result_, 0);
    EXPECT_EQ(t2p_->t2p_error, T2P_ERR_ERROR);
    EXPECT_TRUE(diag_.errorsContain("Different transfer function on page 1"));
}

TEST_F(Tiff2PdfDocument, IccProfile)
{
    const std::string profile = "not a real profile";
    makePage(Image(),
             [&](TIFF *tif)
             {
                 ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ICCPROFILE,
                                        static_cast<uint32_t>(profile.size()),
                                        profile.data()),
                           1);
             });
    const std::string pdf = convertValid();
    EXPECT_TRUE(contains(pdf, "%PDF-1.3 "));
    EXPECT_TRUE(contains(pdf, "<< \n/N 1 \n/Alternate /DeviceGray "
                              "\n/Length 18\n >>\nstream\n" +
                                  profile + "\nendstream\n"));
    EXPECT_TRUE(contains(pdf, "/ColorSpace [/ICCBased 7 0 R] \n"));
}

} // namespace
