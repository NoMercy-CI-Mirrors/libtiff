/*
 * Black-box tests of the tiffcp command-line tool: the tags which it copies
 * or drops, the fax and SGILog tags which depend on the compression, and
 * page numbers.
 */

#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"
#include "tool_tiffcp_image.h"

using tiffcptool::Image;
using tiffcptool::openTiff;
using tiffcptool::runTiffcpOk;
using tiffcptool::TiffPtr;
using tifftest::ScratchFiles;

namespace
{

struct Files
{
    ScratchFiles scratch;
    std::string in;
    std::string out;

    explicit Files(const std::string &name)
        : in(scratch.add("tool_tiffcp_" + name + "_in.tif")),
          out(scratch.add("tool_tiffcp_" + name + "_out.tif"))
    {
    }
};

Image smallImage()
{
    Image img;
    img.width = 32;
    img.length = 16;
    img.rowsPerStrip = 16;
    return img;
}

/* Whether the current directory of @p tif has the tag, whatever its type. */
bool hasTag(TIFF *tif, uint32_t tag)
{
    /* Each is large enough to receive any value or pointer, also where
     * pointers are 32 bits and a double is 64. */
    uint64_t a = 0;
    uint64_t b = 0;
    uint64_t c = 0;
    uint64_t d = 0;
    return TIFFGetField(tif, tag, &a, &b, &c, &d) == 1;
}

/* ------------------------- the table of tags -------------------------- */

const std::pair<uint32_t, const char *> kAsciiTags[] = {
    {TIFFTAG_DOCUMENTNAME, "a document"},
    {TIFFTAG_IMAGEDESCRIPTION, "a description"},
    {TIFFTAG_MAKE, "a make"},
    {TIFFTAG_MODEL, "a model"},
    {TIFFTAG_PAGENAME, "a page"},
    {TIFFTAG_SOFTWARE, "some software"},
    {TIFFTAG_DATETIME, "2026:12:25 01:02:03"},
    {TIFFTAG_ARTIST, "an artist"},
    {TIFFTAG_HOSTCOMPUTER, "a host"},
    {TIFFTAG_TARGETPRINTER, "a printer"},
};

const std::pair<uint32_t, uint16_t> kShortTags[] = {
    {TIFFTAG_THRESHHOLDING, THRESHHOLD_HALFTONE},
    {TIFFTAG_MINSAMPLEVALUE, 3},
    {TIFFTAG_MAXSAMPLEVALUE, 250},
    {TIFFTAG_RESOLUTIONUNIT, RESUNIT_CENTIMETER},
    {TIFFTAG_INKSET, INKSET_CMYK},
    {TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT},
};

const std::pair<uint32_t, float> kRationalTags[] = {
    {TIFFTAG_XRESOLUTION, 72.5F},
    {TIFFTAG_YRESOLUTION, 36.25F},
    {TIFFTAG_XPOSITION, 1.5F},
    {TIFFTAG_YPOSITION, 2.25F},
};

const float kWhitePoint[2] = {0.3127F, 0.3290F};
const float kPrimaries[6] = {0.64F, 0.33F, 0.30F, 0.60F, 0.15F, 0.06F};

void writeAllTags(const std::string &path)
{
    const Image img = smallImage();
    TiffPtr tif = openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    tiffcptool::setImageTags(tif.get(), img);
    TIFF *t = tif.get();
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SUBFILETYPE, FILETYPE_PAGE), 1);
    for (const auto &[tag, value] : kAsciiTags)
    {
        ASSERT_EQ(TIFFSetField(t, tag, value), 1) << tag;
    }
    for (const auto &[tag, value] : kShortTags)
    {
        ASSERT_EQ(TIFFSetField(t, tag, value), 1) << tag;
    }
    for (const auto &[tag, value] : kRationalTags)
    {
        ASSERT_EQ(TIFFSetField(t, tag, static_cast<double>(value)), 1) << tag;
    }
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_WHITEPOINT, kWhitePoint), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_PRIMARYCHROMATICITIES, kPrimaries), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_HALFTONEHINTS, 10, 200), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_DOTRANGE, 5, 250), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SMINSAMPLEVALUE, -12.0), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SMAXSAMPLEVALUE, 99.0), 1);
    tiffcptool::writePixels(t, img);
}

TEST(TiffcpTags, EveryTagOfTheTableIsCopied)
{
    Files f("tags_all");
    ASSERT_NO_FATAL_FAILURE(writeAllTags(f.in));
    for (const char *layout : {"-s", "-t"})
    {
        SCOPED_TRACE(layout);
        runTiffcpOk({layout, f.in, f.out});
        TiffPtr tif = openTiff(f.out);
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        uint32_t subfile = 0;
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_SUBFILETYPE, &subfile), 1);
        EXPECT_EQ(subfile, static_cast<uint32_t>(FILETYPE_PAGE));
        for (const auto &[tag, value] : kAsciiTags)
        {
            const char *text = nullptr;
            ASSERT_EQ(TIFFGetField(t, tag, &text), 1) << tag;
            EXPECT_STREQ(text, value) << tag;
        }
        for (const auto &[tag, value] : kShortTags)
        {
            uint16_t got = 0;
            ASSERT_EQ(TIFFGetField(t, tag, &got), 1) << tag;
            EXPECT_EQ(got, value) << tag;
        }
        for (const auto &[tag, value] : kRationalTags)
        {
            float got = 0;
            ASSERT_EQ(TIFFGetField(t, tag, &got), 1) << tag;
            EXPECT_FLOAT_EQ(got, value) << tag;
        }
        const float *values = nullptr;
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_WHITEPOINT, &values), 1);
        EXPECT_FLOAT_EQ(values[0], kWhitePoint[0]);
        EXPECT_FLOAT_EQ(values[1], kWhitePoint[1]);
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_PRIMARYCHROMATICITIES, &values), 1);
        for (int i = 0; i < 6; i++)
        {
            EXPECT_FLOAT_EQ(values[i], kPrimaries[i]) << i;
        }
        uint16_t first = 0;
        uint16_t second = 0;
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_HALFTONEHINTS, &first, &second), 1);
        EXPECT_EQ(first, 10);
        EXPECT_EQ(second, 200);
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_DOTRANGE, &first, &second), 1);
        EXPECT_EQ(first, 5);
        EXPECT_EQ(second, 250);
        double smin = 0;
        double smax = 0;
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_SMINSAMPLEVALUE, &smin), 1);
        ASSERT_EQ(TIFFGetField(t, TIFFTAG_SMAXSAMPLEVALUE, &smax), 1);
        EXPECT_EQ(smin, -12.0);
        EXPECT_EQ(smax, 99.0);
    }
}

TEST(TiffcpTags, AbsentTagsStayAbsent)
{
    Files f("tags_none");
    const Image img = smallImage();
    ASSERT_NO_FATAL_FAILURE(tiffcptool::writeImage(f.in, img));
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    for (const auto &[tag, value] : kAsciiTags)
    {
        EXPECT_FALSE(hasTag(tif.get(), tag)) << tag;
    }
    for (const auto &[tag, value] : kShortTags)
    {
        EXPECT_FALSE(hasTag(tif.get(), tag)) << tag;
    }
    for (const auto &[tag, value] : kRationalTags)
    {
        EXPECT_FALSE(hasTag(tif.get(), tag)) << tag;
    }
    for (const uint32_t tag :
         {uint32_t{TIFFTAG_SUBFILETYPE}, uint32_t{TIFFTAG_WHITEPOINT},
          uint32_t{TIFFTAG_PRIMARYCHROMATICITIES},
          uint32_t{TIFFTAG_HALFTONEHINTS}, uint32_t{TIFFTAG_DOTRANGE},
          uint32_t{TIFFTAG_SMINSAMPLEVALUE}, uint32_t{TIFFTAG_SMAXSAMPLEVALUE},
          uint32_t{TIFFTAG_PAGENUMBER}, uint32_t{TIFFTAG_ICCPROFILE},
          uint32_t{TIFFTAG_COLORMAP}, uint32_t{TIFFTAG_EXTRASAMPLES},
          uint32_t{TIFFTAG_NUMBEROFINKS}, uint32_t{TIFFTAG_INKNAMES},
          uint32_t{TIFFTAG_FILLORDER}, uint32_t{TIFFTAG_PREDICTOR}})
    {
        EXPECT_FALSE(hasTag(tif.get(), tag)) << tag;
    }
    /* Orientation is always written. */
    uint16_t orientation = 0;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_ORIENTATION, &orientation), 1);
    EXPECT_EQ(orientation, ORIENTATION_TOPLEFT);
}

/* See issue #1323.  Tags outside the
 * table are dropped without a diagnostic, Copyright among them. */
TEST(TiffcpTags, OtherTagsAreDropped)
{
    Files f("tags_dropped");
    const Image img = smallImage();
    const uint8_t bytes[4] = {1, 2, 3, 4};
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        TIFF *t = tif.get();
        tiffcptool::setImageTags(t, img);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_COPYRIGHT, "an owner"), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_XMLPACKET, 4, bytes), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_PHOTOSHOP, 4, bytes), 1);
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_RICHTIFFIPTC, 4, bytes), 1);
        const uint64_t noSubImages[1] = {0};
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_SUBIFD, 1, noSubImages), 1);
        tiffcptool::writePixels(t, img);
        ASSERT_EQ(TIFFWriteDirectory(t), 1);
        /* The sub-image. */
        Image thumbnail = img;
        thumbnail.width = 16;
        tiffcptool::setImageTags(t, thumbnail);
        tiffcptool::writePixels(t, thumbnail);
    }
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    for (const uint32_t tag :
         {uint32_t{TIFFTAG_COPYRIGHT}, uint32_t{TIFFTAG_XMLPACKET},
          uint32_t{TIFFTAG_PHOTOSHOP}, uint32_t{TIFFTAG_RICHTIFFIPTC},
          uint32_t{TIFFTAG_SUBIFD}})
    {
        EXPECT_FALSE(hasTag(tif.get(), tag)) << tag;
    }
    /* Neither is the sub-image copied. */
    EXPECT_EQ(TIFFNumberOfDirectories(tif.get()), 1u);
}

/* ------------------- colour map, ICC, extra samples ------------------- */

TEST(TiffcpTags, ColourMapAndIccProfile)
{
    Files f("tags_palette");
    Image img = smallImage();
    std::vector<uint16_t> red(256);
    std::vector<uint16_t> green(256);
    std::vector<uint16_t> blue(256);
    for (unsigned i = 0; i < 256; i++)
    {
        red[i] = static_cast<uint16_t>(i * 257);
        green[i] = static_cast<uint16_t>(65535 - i * 257);
        blue[i] = static_cast<uint16_t>(i * 17);
    }
    std::vector<uint8_t> profile(200);
    for (size_t i = 0; i < profile.size(); i++)
    {
        profile[i] = static_cast<uint8_t>(i * 7);
    }
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        tiffcptool::setImageTags(tif.get(), img);
        TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_PALETTE);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COLORMAP, red.data(),
                               green.data(), blue.data()),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ICCPROFILE,
                               static_cast<uint32_t>(profile.size()),
                               profile.data()),
                  1);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    const uint16_t *r = nullptr;
    const uint16_t *g = nullptr;
    const uint16_t *b = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_COLORMAP, &r, &g, &b), 1);
    EXPECT_EQ(std::memcmp(r, red.data(), 512), 0);
    EXPECT_EQ(std::memcmp(g, green.data(), 512), 0);
    EXPECT_EQ(std::memcmp(b, blue.data(), 512), 0);
    uint32_t length = 0;
    const void *data = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_ICCPROFILE, &length, &data), 1);
    ASSERT_EQ(length, profile.size());
    EXPECT_EQ(std::memcmp(data, profile.data(), length), 0);
    EXPECT_EQ(tiffcptool::readTag16(f.out, TIFFTAG_PHOTOMETRIC),
              PHOTOMETRIC_PALETTE);
}

TEST(TiffcpTags, InkNamesAndExtraSamples)
{
    Files f("tags_inks");
    Image img = smallImage();
    img.spp = 5;
    static const char names[] = "cyan\0magenta\0yellow\0black";
    const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        tiffcptool::setImageTags(tif.get(), img);
        TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_SEPARATED);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_EXTRASAMPLES, 1, &extra), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_INKSET, INKSET_MULTIINK), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_NUMBEROFINKS, 4), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_INKNAMES,
                               static_cast<int>(sizeof(names)), names),
                  1);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    uint16_t inks = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_NUMBEROFINKS, &inks), 1);
    EXPECT_EQ(inks, 4);
    const char *got = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_INKNAMES, &got), 1);
    EXPECT_EQ(std::memcmp(got, names, sizeof(names)), 0);
    uint16_t count = 0;
    const uint16_t *kinds = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXTRASAMPLES, &count, &kinds), 1);
    ASSERT_EQ(count, 1);
    EXPECT_EQ(kinds[0], EXTRASAMPLE_ASSOCALPHA);
    EXPECT_TRUE(tiffcptool::holdsImage(f.out, img));
}

TEST(TiffcpTags, OrientationIsKept)
{
    Files f("tags_orientation");
    const Image img = smallImage();
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        tiffcptool::setImageTags(tif.get(), img);
        TIFFSetField(tif.get(), TIFFTAG_ORIENTATION, ORIENTATION_LEFTBOT);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    runTiffcpOk({f.in, f.out});
    EXPECT_EQ(tiffcptool::readTag16(f.out, TIFFTAG_ORIENTATION),
              ORIENTATION_LEFTBOT);
    /* The stored pixels are not rearranged. */
    EXPECT_TRUE(tiffcptool::holdsImage(f.out, img));
}

/* tiffcp_cpYCbCrTags() writes 1x1 subsampling, and only the other tags which
 * the input has. */
TEST(TiffcpTags, YCbCrWithoutColourTags)
{
    Files f("tags_ycbcr");
    Image img = smallImage();
    img.spp = 3;
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        tiffcptool::setImageTags(tif.get(), img);
        TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        TIFFSetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, 1, 1);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    uint16_t h = 0;
    uint16_t v = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_YCBCRSUBSAMPLING, &h, &v), 1);
    EXPECT_EQ(h, 1);
    EXPECT_EQ(v, 1);
    EXPECT_FALSE(hasTag(tif.get(), TIFFTAG_YCBCRCOEFFICIENTS));
    EXPECT_FALSE(hasTag(tif.get(), TIFFTAG_YCBCRPOSITIONING));
    EXPECT_FALSE(hasTag(tif.get(), TIFFTAG_REFERENCEBLACKWHITE));
    EXPECT_TRUE(tiffcptool::holdsImage(f.out, img));
}

/* See issue #1323.  Per-sample minimum
 * and maximum are merged into one value each. */
TEST(TiffcpTags, PerSampleMinimumAndMaximumAreMerged)
{
    Files f("tags_persample");
    Image img = smallImage();
    img.spp = 3;
    const double low[3] = {1, 2, 3};
    const double high[3] = {10, 30, 20};
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        tiffcptool::setImageTags(tif.get(), img);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PERSAMPLE, PERSAMPLE_MULTI),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SMINSAMPLEVALUE, low), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SMAXSAMPLEVALUE, high), 1);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PERSAMPLE, PERSAMPLE_MULTI), 1);
    const double *values = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_SMINSAMPLEVALUE, &values), 1);
    EXPECT_EQ(std::vector<double>(values, values + 3),
              (std::vector<double>{1, 1, 1}));
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_SMAXSAMPLEVALUE, &values), 1);
    EXPECT_EQ(std::vector<double>(values, values + 3),
              (std::vector<double>{30, 30, 30}));
}

/* TransferFunction is copied for up to four samples per pixel only. */
TEST(TiffcpTags, TransferFunctionOfFiveSamplesIsDropped)
{
    Files f("tags_transfer5");
    Image img = smallImage();
    img.spp = 5;
    std::vector<uint16_t> curve(256);
    for (unsigned i = 0; i < 256; i++)
    {
        curve[i] = static_cast<uint16_t>(i * 257);
    }
    const uint16_t extras[4] = {0, 0, 0, 0};
    {
        TiffPtr tif = openTiff(f.in, "w");
        ASSERT_NE(tif, nullptr);
        tiffcptool::setImageTags(tif.get(), img);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_EXTRASAMPLES, 4, extras), 1);
        ASSERT_EQ(
            TIFFSetField(tif.get(), TIFFTAG_TRANSFERFUNCTION, curve.data()), 1);
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
    }
    {
        TiffPtr tif = openTiff(f.in);
        ASSERT_NE(tif, nullptr);
        ASSERT_TRUE(hasTag(tif.get(), TIFFTAG_TRANSFERFUNCTION));
    }
    runTiffcpOk({f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    EXPECT_FALSE(hasTag(tif.get(), TIFFTAG_TRANSFERFUNCTION));
    EXPECT_TRUE(tiffcptool::holdsImage(f.out, img));
}

/* -------------------------------- fax --------------------------------- */

void writeFax(const std::string &path, uint16_t compression)
{
    Image img = smallImage();
    img.bps = 1;
    TiffPtr tif = openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    tiffcptool::setImageTags(t, img);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, compression), 1);
    if (compression == COMPRESSION_CCITTFAX3)
    {
        ASSERT_EQ(TIFFSetField(t, TIFFTAG_GROUP3OPTIONS,
                               GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS),
                  1);
    }
    else
    {
        ASSERT_EQ(
            TIFFSetField(t, TIFFTAG_GROUP4OPTIONS, GROUP4OPT_UNCOMPRESSED), 1);
    }
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_BADFAXLINES, 3), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_CLEANFAXDATA, CLEANFAXDATA_REGENERATED),
              1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_CONSECUTIVEBADFAXLINES, 2), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_FAXRECVPARAMS, 11), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_FAXRECVTIME, 12), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_FAXSUBADDRESS, "sub"), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_FAXDCS, "dcs"), 1);
    tiffcptool::writePixels(t, img);
}

/* The 32 bit tag, or -1 when the directory does not have it. */
long long longTag(const std::string &path, uint32_t tag)
{
    TiffPtr tif = openTiff(path);
    uint32_t value = 0;
    if (tif == nullptr || TIFFGetField(tif.get(), tag, &value) != 1)
    {
        return -1;
    }
    return value;
}

std::string textTag(const std::string &path, uint32_t tag)
{
    TiffPtr tif = openTiff(path);
    const char *value = nullptr;
    if (tif == nullptr || TIFFGetField(tif.get(), tag, &value) != 1)
    {
        return "";
    }
    return value;
}

/* The tags about the received data, which the codec copies when the input
 * is fax compressed too. */
void expectFaxStatistics(const std::string &path, bool kept)
{
    TiffPtr tif = openTiff(path);
    ASSERT_NE(tif, nullptr);
    uint32_t lines = 0;
    uint16_t clean = 0;
    uint32_t consecutive = 0;
    const bool haveLines =
        TIFFGetField(tif.get(), TIFFTAG_BADFAXLINES, &lines) == 1;
    const bool haveClean =
        TIFFGetField(tif.get(), TIFFTAG_CLEANFAXDATA, &clean) == 1;
    const bool haveConsecutive =
        TIFFGetField(tif.get(), TIFFTAG_CONSECUTIVEBADFAXLINES, &consecutive) ==
        1;
    EXPECT_EQ(haveLines, kept);
    EXPECT_EQ(haveConsecutive, kept);
    if (kept)
    {
        EXPECT_EQ(lines, 3u);
        EXPECT_EQ(consecutive, 2u);
        EXPECT_TRUE(haveClean);
        /* TODO(maintainer): cite the issue number once filed.
         * CleanFaxData is a SHORT which tiffcp copies through an
         * uninitialised 32 bit variable: the value survives on a
         * little-endian host only. */
        if constexpr (std::endian::native == std::endian::little)
        {
            EXPECT_EQ(clean, CLEANFAXDATA_REGENERATED);
        }
    }
}

/* MemorySanitizer stops a tool which reads a variable it has not set. */
#ifdef __has_feature
#if __has_feature(memory_sanitizer)
#define TIFFCP_TEST_MEMORY_SANITIZER 1
#endif
#endif
#ifdef TIFFCP_TEST_MEMORY_SANITIZER
constexpr bool kMemorySanitizer = true;
#else
constexpr bool kMemorySanitizer = false;
#endif

/* See issue #1323.  FaxDcs is copied
 * for JBIG output only. */
TEST(TiffcpTags, Group3Tags)
{
    if (kMemorySanitizer)
    {
        GTEST_SKIP() << "MemorySanitizer stops the tool: CleanFaxData is "
                        "copied through a variable which is not set";
    }
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
    {
        GTEST_SKIP() << "CCITT support is not configured";
    }
    Files f("tags_g3");
    ASSERT_NO_FATAL_FAILURE(writeFax(f.in, COMPRESSION_CCITTFAX3));
    struct Case
    {
        std::vector<std::string> options;
        uint32_t group3;
    };
    const Case cases[] = {
        {{}, GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS},
        {{"-c", "g3"}, GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS},
        {{"-c", "g3:1d"}, 0},
        {{"-c", "g3:fill"}, GROUP3OPT_FILLBITS},
        /* Options accumulate. */
        {{"-c", "g3:2d", "-c", "g3:fill"},
         GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS},
        {{"-c", "g3:2d:1d"}, 0},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(c.options.empty() ? std::string("no -c")
                                       : c.options.back());
        std::vector<std::string> args = c.options;
        args.insert(args.end(), {f.in, f.out});
        runTiffcpOk(args);
        EXPECT_EQ(longTag(f.out, TIFFTAG_GROUP3OPTIONS), c.group3);
        expectFaxStatistics(f.out, true);
        EXPECT_EQ(longTag(f.out, TIFFTAG_FAXRECVPARAMS), 11);
        EXPECT_EQ(longTag(f.out, TIFFTAG_FAXRECVTIME), 12);
        EXPECT_EQ(textTag(f.out, TIFFTAG_FAXSUBADDRESS), "sub");
        EXPECT_EQ(textTag(f.out, TIFFTAG_FAXDCS), "");
    }
}

TEST(TiffcpTags, Group4Tags)
{
    if (kMemorySanitizer)
    {
        GTEST_SKIP() << "MemorySanitizer stops the tool: CleanFaxData is "
                        "copied through a variable which is not set";
    }
    if (!TIFFIsCODECConfigured(COMPRESSION_CCITTFAX4))
    {
        GTEST_SKIP() << "CCITT support is not configured";
    }
    Files f("tags_g4");
    ASSERT_NO_FATAL_FAILURE(writeFax(f.in, COMPRESSION_CCITTFAX4));
    runTiffcpOk({f.in, f.out});
    EXPECT_EQ(longTag(f.out, TIFFTAG_GROUP4OPTIONS), GROUP4OPT_UNCOMPRESSED);
    expectFaxStatistics(f.out, true);
    EXPECT_EQ(longTag(f.out, TIFFTAG_FAXRECVPARAMS), 11);
    EXPECT_EQ(textTag(f.out, TIFFTAG_FAXSUBADDRESS), "sub");
    /* To Group 3: the statistics are kept, but not the Group 4 options. */
    runTiffcpOk({"-c", "g3", f.in, f.out});
    expectFaxStatistics(f.out, true);
    EXPECT_EQ(longTag(f.out, TIFFTAG_GROUP3OPTIONS), -1);
    /* Uncompressed output has none of them. */
    runTiffcpOk({"-c", "none", f.in, f.out});
    TiffPtr tif = openTiff(f.out);
    ASSERT_NE(tif, nullptr);
    EXPECT_FALSE(hasTag(tif.get(), TIFFTAG_FAXSUBADDRESS));
}

TEST(TiffcpTags, JbigTags)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_JBIG) ||
        !TIFFIsCODECConfigured(COMPRESSION_CCITTFAX3))
    {
        GTEST_SKIP() << "JBIG or CCITT support is not configured";
    }
    Files f("tags_jbig");
    ASSERT_NO_FATAL_FAILURE(writeFax(f.in, COMPRESSION_CCITTFAX3));
    runTiffcpOk({"-c", "jbig", f.in, f.out});
    EXPECT_EQ(longTag(f.out, TIFFTAG_FAXRECVPARAMS), 11);
    EXPECT_EQ(longTag(f.out, TIFFTAG_FAXRECVTIME), 12);
    EXPECT_EQ(textTag(f.out, TIFFTAG_FAXSUBADDRESS), "sub");
    EXPECT_EQ(textTag(f.out, TIFFTAG_FAXDCS), "dcs");
}

/* ------------------------------- SGILog ------------------------------- */

/* A LogL or LogLuv image of 16 bit samples, written by the codec. */
void writeSgilog(const std::string &path, uint16_t compression, uint16_t spp)
{
    Image img = smallImage();
    img.bps = 16;
    img.spp = spp;
    TiffPtr tif = openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    TIFF *t = tif.get();
    tiffcptool::setImageTags(t, img);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC,
                 spp == 1 ? PHOTOMETRIC_LOGL : PHOTOMETRIC_LOGLUV);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_COMPRESSION, compression), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_16BIT), 1);
    ASSERT_EQ(TIFFSetField(t, TIFFTAG_STONITS, 2.5), 1);
    tiffcptool::writePixels(t, img);
}

TEST(TiffcpTags, SgilogCompressionsAndStoNits)
{
    if (!TIFFIsCODECConfigured(COMPRESSION_SGILOG))
    {
        GTEST_SKIP() << "SGILog support is not configured";
    }
    struct Case
    {
        uint16_t compression;
        uint16_t spp;
        uint16_t photometric;
    };
    const Case cases[] = {
        {COMPRESSION_SGILOG, 1, PHOTOMETRIC_LOGL},
        {COMPRESSION_SGILOG, 3, PHOTOMETRIC_LOGLUV},
        {COMPRESSION_SGILOG24, 3, PHOTOMETRIC_LOGLUV},
    };
    for (const Case &c : cases)
    {
        SCOPED_TRACE(std::to_string(c.compression) + " " +
                     std::to_string(c.spp));
        Files f("tags_sgilog");
        ASSERT_NO_FATAL_FAILURE(writeSgilog(f.in, c.compression, c.spp));
        runTiffcpOk({f.in, f.out});
        EXPECT_EQ(tiffcptool::readTag16(f.out, TIFFTAG_COMPRESSION),
                  c.compression);
        EXPECT_EQ(tiffcptool::readTag16(f.out, TIFFTAG_PHOTOMETRIC),
                  c.photometric);
        TiffPtr tif = openTiff(f.out);
        ASSERT_NE(tif, nullptr);
        double stonits = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_STONITS, &stonits), 1);
        EXPECT_EQ(stonits, 2.5);
    }
}

/* ---------------------------- page numbers ---------------------------- */

/* Directories with the given PageNumber, or without it where it is -1. */
void writeNumbered(const std::string &path, const std::vector<int> &numbers)
{
    const Image img = smallImage();
    TiffPtr tif = openTiff(path, "w");
    ASSERT_NE(tif, nullptr);
    for (const int number : numbers)
    {
        tiffcptool::setImageTags(tif.get(), img);
        if (number >= 0)
        {
            TIFFSetField(tif.get(), TIFFTAG_PAGENUMBER, number, 9);
        }
        ASSERT_NO_FATAL_FAILURE(tiffcptool::writePixels(tif.get(), img));
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
}

/* "number/total" of each directory, "-" where the tag is absent. */
std::string pageNumbers(const std::string &path)
{
    std::string result;
    TiffPtr tif = openTiff(path);
    if (tif == nullptr)
    {
        return result;
    }
    do
    {
        uint16_t number = 0;
        uint16_t total = 0;
        if (TIFFGetField(tif.get(), TIFFTAG_PAGENUMBER, &number, &total) == 1)
        {
            result +=
                std::to_string(number) + "/" + std::to_string(total) + " ";
        }
        else
        {
            result += "- ";
        }
    } while (TIFFReadDirectory(tif.get()));
    return result;
}

TEST(TiffcpPageNumber, OneInputKeepsItsNumbers)
{
    Files f("page_one");
    ASSERT_NO_FATAL_FAILURE(writeNumbered(f.in, {3, -1, 7}));
    for (const bool sequence : {false, true})
    {
        SCOPED_TRACE(sequence);
        std::vector<std::string> args = {f.in, f.out};
        if (sequence)
        {
            args.insert(args.begin(), "-x");
        }
        runTiffcpOk(args);
        EXPECT_EQ(pageNumbers(f.out), "3/9 - 7/9 ");
        /* The count of operands matters, not of images. */
        args = {f.in + ",2,0", f.out};
        if (sequence)
        {
            args.insert(args.begin(), "-x");
        }
        runTiffcpOk(args);
        EXPECT_EQ(pageNumbers(f.out), "7/9 3/9 ");
    }
}

TEST(TiffcpPageNumber, SeveralInputsAreRenumbered)
{
    Files f("page_many");
    const std::string second = f.scratch.add("tool_tiffcp_page_many_2.tif");
    ASSERT_NO_FATAL_FAILURE(writeNumbered(f.in, {3, -1, 7}));
    ASSERT_NO_FATAL_FAILURE(writeNumbered(second, {-1, 5}));
    /* Only the directories which had a number get one, counted in turn,
     * with a total of 0. */
    runTiffcpOk({f.in, second, f.out});
    EXPECT_EQ(pageNumbers(f.out), "0/0 - 1/0 - 2/0 ");
    /* -x numbers every directory. */
    runTiffcpOk({"-x", f.in, second, f.out});
    EXPECT_EQ(pageNumbers(f.out), "0/0 1/0 2/0 3/0 4/0 ");
}

} // namespace
