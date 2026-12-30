/*
 * Black-box tests of the tags which tiffcrop copies from the input: each of
 * those of its list, by type, and those it reads itself, for a whole image
 * (tiffcrop_writeCroppedImage()) and for a section (writeSingleSection()).
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_inputs.h"
#include "tool_sanitizers.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::noise;
using tiffcroptool::converted;
using tiffcroptool::Files;
using toolinputs::arrayEntry;
using toolinputs::asciiEntry;
using toolinputs::rationalEntry;
using toolinputs::shortEntry;
using toolsamples::Layout;
using toolsamples::Raster;

namespace
{

using tifftest::RawTiff;
using toolsamples::Entry;

/* An entry of rationals, each a numerator and a denominator. */
Entry rationals(uint16_t tag, const std::vector<uint32_t> &parts)
{
    return RawTiff::entryRaw(tag, TIFF_RATIONAL, parts.size() / 2,
                             toolinputs::littleEndian(parts, 4));
}

Entry doubles(uint16_t tag, const std::vector<double> &values)
{
    toolinputs::Bytes bytes(values.size() * 8);
    for (size_t i = 0; i < values.size(); i++)
    {
        uint64_t pattern = 0;
        std::memcpy(&pattern, &values[i], 8);
        for (size_t b = 0; b < 8; b++)
        {
            bytes[i * 8 + b] = static_cast<uint8_t>(pattern >> (8 * b));
        }
    }
    return RawTiff::entryRaw(tag, TIFF_DOUBLE, values.size(), bytes);
}

/* The options of a whole image and of a section of it. */
const std::vector<std::vector<std::string>> &bothWriters()
{
    static const std::vector<std::vector<std::string>> all = {{},
                                                              {"-S", "1:1"}};
    return all;
}

std::string text(TIFF *tif, uint32_t tag)
{
    const char *value = nullptr;
    return TIFFGetField(tif, tag, &value) == 1 ? std::string(value) : "(none)";
}

uint16_t shortOf(TIFF *tif, uint32_t tag)
{
    return convertertool::tag16(tif, tag);
}

float floatOf(TIFF *tif, uint32_t tag)
{
    float value = -1.0F;
    TIFFGetField(tif, tag, &value);
    return value;
}

double doubleOf(TIFF *tif, uint32_t tag)
{
    double value = -1.0;
    TIFFGetField(tif, tag, &value);
    return value;
}

std::vector<float> floats(TIFF *tif, uint32_t tag, size_t count)
{
    const float *values = nullptr;
    if (TIFFGetField(tif, tag, &values) != 1)
    {
        return {};
    }
    return {values, values + count};
}

/* The samples of 8 bits of an RGB image with every tag of the list which
 * takes such an image. */
Layout taggedRgb()
{
    Layout layout;
    layout.entries = {
        arrayEntry(TIFFTAG_SUBFILETYPE, TIFF_LONG, {1}),
        shortEntry(TIFFTAG_THRESHHOLDING, {2}),
        asciiEntry(TIFFTAG_DOCUMENTNAME, "document"),
        asciiEntry(TIFFTAG_IMAGEDESCRIPTION, "description"),
        asciiEntry(TIFFTAG_MAKE, "make"),
        asciiEntry(TIFFTAG_MODEL, "model"),
        shortEntry(TIFFTAG_MINSAMPLEVALUE, {3, 3, 3}),
        shortEntry(TIFFTAG_MAXSAMPLEVALUE, {200, 200, 200}),
        rationalEntry(TIFFTAG_XRESOLUTION, 300),
        rationalEntry(TIFFTAG_YRESOLUTION, 150),
        asciiEntry(TIFFTAG_PAGENAME, "page"),
        rationalEntry(TIFFTAG_XPOSITION, 1, 2),
        rationalEntry(TIFFTAG_YPOSITION, 3, 4),
        shortEntry(TIFFTAG_RESOLUTIONUNIT, {RESUNIT_CENTIMETER}),
        asciiEntry(TIFFTAG_SOFTWARE, "software"),
        asciiEntry(TIFFTAG_DATETIME, "2026:01:02 03:04:05"),
        asciiEntry(TIFFTAG_ARTIST, "artist"),
        asciiEntry(TIFFTAG_HOSTCOMPUTER, "host"),
        rationals(TIFFTAG_WHITEPOINT, {1, 4, 3, 8}),
        rationals(TIFFTAG_PRIMARYCHROMATICITIES,
                  {5, 8, 1, 4, 1, 4, 5, 8, 1, 8, 1, 16}),
        shortEntry(TIFFTAG_HALFTONEHINTS, {1, 7}),
        shortEntry(TIFFTAG_INKSET, {2}),
        shortEntry(TIFFTAG_DOTRANGE, {4, 9}),
        asciiEntry(TIFFTAG_TARGETPRINTER, "printer"),
        shortEntry(TIFFTAG_SAMPLEFORMAT, {1, 1, 1}),
        rationals(TIFFTAG_YCBCRCOEFFICIENTS, {1, 4, 5, 8, 1, 8}),
        shortEntry(TIFFTAG_YCBCRSUBSAMPLING, {1, 1}),
        shortEntry(TIFFTAG_YCBCRPOSITIONING, {2}),
        rationals(TIFFTAG_REFERENCEBLACKWHITE,
                  {1, 1, 200, 1, 2, 1, 201, 1, 3, 1, 202, 1}),
        doubles(TIFFTAG_SMINSAMPLEVALUE, {2, 2, 2}),
        doubles(TIFFTAG_SMAXSAMPLEVALUE, {9, 9, 9}),
        doubles(TIFFTAG_STONITS, {2.5}),
    };
    return layout;
}

TEST(TiffcropTags, ThoseOfTheListAreCopied)
{
    Files files;
    const Raster image = noise(8, 6, 3, 8);
    const std::string in = files.image(image, taggedRgb());
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options : bothWriters())
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        EXPECT_EQ(converted(options, in, out), "");
        EXPECT_EQ(tiffcroptool::rasterOf(out), image);
        const convertertool::Output file(out);
        ASSERT_NE(file.tif, nullptr);
        TIFF *tif = file.tif;
        EXPECT_EQ(convertertool::tag32(tif, TIFFTAG_SUBFILETYPE), 1U);
        EXPECT_EQ(shortOf(tif, TIFFTAG_THRESHHOLDING), 2);
        EXPECT_EQ(text(tif, TIFFTAG_DOCUMENTNAME), "document");
        EXPECT_EQ(text(tif, TIFFTAG_IMAGEDESCRIPTION), "description");
        EXPECT_EQ(text(tif, TIFFTAG_MAKE), "make");
        EXPECT_EQ(text(tif, TIFFTAG_MODEL), "model");
        EXPECT_EQ(shortOf(tif, TIFFTAG_MINSAMPLEVALUE), 3);
        EXPECT_EQ(shortOf(tif, TIFFTAG_MAXSAMPLEVALUE), 200);
        EXPECT_EQ(floatOf(tif, TIFFTAG_XRESOLUTION), 300.0F);
        EXPECT_EQ(floatOf(tif, TIFFTAG_YRESOLUTION), 150.0F);
        EXPECT_EQ(text(tif, TIFFTAG_PAGENAME), "page");
        EXPECT_EQ(floatOf(tif, TIFFTAG_XPOSITION), 0.5F);
        EXPECT_EQ(floatOf(tif, TIFFTAG_YPOSITION), 0.75F);
        EXPECT_EQ(shortOf(tif, TIFFTAG_RESOLUTIONUNIT), RESUNIT_CENTIMETER);
        EXPECT_EQ(text(tif, TIFFTAG_SOFTWARE), "software");
        EXPECT_EQ(text(tif, TIFFTAG_DATETIME), "2026:01:02 03:04:05");
        EXPECT_EQ(text(tif, TIFFTAG_ARTIST), "artist");
        EXPECT_EQ(text(tif, TIFFTAG_HOSTCOMPUTER), "host");
        EXPECT_EQ(floats(tif, TIFFTAG_WHITEPOINT, 2),
                  (std::vector<float>{0.25F, 0.375F}));
        EXPECT_EQ(floats(tif, TIFFTAG_PRIMARYCHROMATICITIES, 6),
                  (std::vector<float>{0.625F, 0.25F, 0.25F, 0.625F, 0.125F,
                                      0.0625F}));
        uint16_t low = 0;
        uint16_t high = 0;
        EXPECT_EQ(TIFFGetField(tif, TIFFTAG_HALFTONEHINTS, &low, &high), 1);
        EXPECT_EQ(low, 1);
        EXPECT_EQ(high, 7);
        EXPECT_EQ(shortOf(tif, TIFFTAG_INKSET), 2);
        EXPECT_EQ(TIFFGetField(tif, TIFFTAG_DOTRANGE, &low, &high), 1);
        EXPECT_EQ(low, 4);
        EXPECT_EQ(high, 9);
        EXPECT_EQ(text(tif, TIFFTAG_TARGETPRINTER), "printer");
        EXPECT_EQ(shortOf(tif, TIFFTAG_SAMPLEFORMAT), SAMPLEFORMAT_UINT);
        EXPECT_EQ(floats(tif, TIFFTAG_YCBCRCOEFFICIENTS, 3),
                  (std::vector<float>{0.25F, 0.625F, 0.125F}));
        EXPECT_EQ(TIFFGetField(tif, TIFFTAG_YCBCRSUBSAMPLING, &low, &high), 1);
        EXPECT_EQ(low, 1);
        EXPECT_EQ(high, 1);
        EXPECT_EQ(shortOf(tif, TIFFTAG_YCBCRPOSITIONING), 2);
        EXPECT_EQ(floats(tif, TIFFTAG_REFERENCEBLACKWHITE, 6),
                  (std::vector<float>{1, 200, 2, 201, 3, 202}));
        EXPECT_EQ(doubleOf(tif, TIFFTAG_SMINSAMPLEVALUE), 2.0);
        EXPECT_EQ(doubleOf(tif, TIFFTAG_SMAXSAMPLEVALUE), 9.0);
        EXPECT_EQ(doubleOf(tif, TIFFTAG_STONITS), 2.5);
    }
}

TEST(TiffcropTags, ExtraSamplesAreCopied)
{
    Files files;
    Layout layout;
    layout.photometric = PHOTOMETRIC_RGB;
    layout.entries = {
        shortEntry(TIFFTAG_EXTRASAMPLES, {EXTRASAMPLE_UNASSALPHA})};
    const std::string in =
        files.image(noise(8, 6, 4, 8), tiffcropinputs::resolved(layout));
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options : bothWriters())
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        EXPECT_EQ(converted(options, in, out), "");
        const convertertool::Output file(out);
        uint16_t count = 0;
        const uint16_t *meanings = nullptr;
        ASSERT_EQ(
            TIFFGetField(file.tif, TIFFTAG_EXTRASAMPLES, &count, &meanings), 1);
        ASSERT_EQ(count, 1);
        EXPECT_EQ(meanings[0], EXTRASAMPLE_UNASSALPHA);
    }
}

/* The colour map of a palette image, the transfer function of one and of
 * three samples, and the ICC profile. */
TEST(TiffcropTags, TablesAreCopied)
{
    Files files;
    const std::string out = files.other("out.tif");
    std::vector<uint32_t> ramp(768);
    for (size_t i = 0; i < ramp.size(); i++)
    {
        ramp[i] = static_cast<uint32_t>((i * 85) % 65536);
    }
    const std::vector<uint32_t> single(ramp.begin(), ramp.begin() + 256);
    const toolinputs::Bytes profile = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    Layout palette;
    palette.photometric = PHOTOMETRIC_PALETTE;
    palette.entries = {arrayEntry(TIFFTAG_COLORMAP, TIFF_SHORT, ramp),
                       RawTiff::entryRaw(TIFFTAG_ICCPROFILE, TIFF_UNDEFINED,
                                         profile.size(), profile)};
    Layout grey;
    grey.entries = {arrayEntry(TIFFTAG_TRANSFERFUNCTION, TIFF_SHORT, single)};
    Layout colour;
    colour.entries = {arrayEntry(TIFFTAG_TRANSFERFUNCTION, TIFF_SHORT, ramp)};
    const std::string mapped = files.image(
        noise(8, 6, 1, 8), tiffcropinputs::resolved(palette), "p.tif");
    const std::string one =
        files.image(noise(8, 6, 1, 8), tiffcropinputs::resolved(grey), "g.tif");
    const std::string three = files.image(
        noise(8, 6, 3, 8), tiffcropinputs::resolved(colour), "c.tif");

    /* Whether the three tables of @p values hold @p expected, one after
     * another. */
    const auto same = [](const std::vector<const uint16_t *> &values,
                         const std::vector<uint32_t> &expected)
    {
        for (size_t i = 0; i < expected.size(); i++)
        {
            if (values[i / 256] == nullptr ||
                values[i / 256][i % 256] != expected[i])
            {
                return false;
            }
        }
        return true;
    };
    for (const std::vector<std::string> &options : bothWriters())
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        const std::vector<std::string> strips =
            tiffcroptool::joined(options, {"-s"});
        std::vector<const uint16_t *> tables(3);
        converted(strips, mapped, out);
        {
            const convertertool::Output file(out);
            ASSERT_EQ(TIFFGetField(file.tif, TIFFTAG_COLORMAP, tables.data(),
                                   &tables[1], &tables[2]),
                      1);
            EXPECT_TRUE(same(tables, ramp));
            uint32_t length = 0;
            const uint8_t *data = nullptr;
            ASSERT_EQ(
                TIFFGetField(file.tif, TIFFTAG_ICCPROFILE, &length, &data), 1);
            EXPECT_EQ(toolinputs::Bytes(data, data + length), profile);
        }
        converted(strips, one, out);
        {
            /* The library gives three pointers for one table too. */
            const convertertool::Output file(out);
            ASSERT_EQ(TIFFGetField(file.tif, TIFFTAG_TRANSFERFUNCTION,
                                   tables.data(), &tables[1], &tables[2]),
                      1);
            EXPECT_TRUE(same(tables, single));
            EXPECT_EQ(tables[1], nullptr);
        }
        converted(strips, three, out);
        {
            const convertertool::Output file(out);
            ASSERT_EQ(TIFFGetField(file.tif, TIFFTAG_TRANSFERFUNCTION,
                                   tables.data(), &tables[1], &tables[2]),
                      1);
            EXPECT_TRUE(same(tables, ramp));
        }
    }
}

/* NumberOfInks and InkNames of a separated image. */
TEST(TiffcropTags, InkNamesAreCopied)
{
    Files files;
    const std::string names("cyan\0magenta\0yellow\0black\0", 26);
    Layout layout;
    layout.photometric = PHOTOMETRIC_SEPARATED;
    layout.entries = {
        shortEntry(TIFFTAG_NUMBEROFINKS, {4}),
        RawTiff::entryRaw(TIFFTAG_INKNAMES, TIFF_ASCII, names.size(),
                          toolinputs::Bytes(names.begin(), names.end()))};
    const std::string in =
        files.image(noise(8, 6, 4, 8), tiffcropinputs::resolved(layout));
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options : bothWriters())
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        EXPECT_EQ(converted(options, in, out), "");
        const convertertool::Output file(out);
        EXPECT_EQ(shortOf(file.tif, TIFFTAG_NUMBEROFINKS), 4);
        const char *stored = nullptr;
        ASSERT_EQ(TIFFGetField(file.tif, TIFFTAG_INKNAMES, &stored), 1);
        EXPECT_EQ(std::string(stored, names.size()), names);
    }
}

/* What a fax reader records is copied where the output is CCITT. */
TEST(TiffcropTags, FaxTagsAreCopied)
{
    SKIP_WHERE_AN_UNINITIALISED_READ_IS_REPORTED(
        "CleanFaxData is copied through a variable which is not set");
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX3, "the input and output");
    Files files;
    const Raster image = noise(32, 16, 1, 1);
    const std::string out = files.other("out.tif");
    for (const uint16_t compression :
         {uint16_t{COMPRESSION_CCITTFAX3}, uint16_t{COMPRESSION_CCITTFAX4}})
    {
        Layout layout;
        layout.compression = compression;
        layout.entries = {
            arrayEntry(TIFFTAG_BADFAXLINES, TIFF_LONG, {2}),
            shortEntry(TIFFTAG_CLEANFAXDATA, {1}),
            arrayEntry(TIFFTAG_CONSECUTIVEBADFAXLINES, TIFF_LONG, {1}),
            arrayEntry(TIFFTAG_FAXRECVPARAMS, TIFF_LONG, {96}),
            arrayEntry(TIFFTAG_FAXRECVTIME, TIFF_LONG, {42}),
            asciiEntry(TIFFTAG_FAXSUBADDRESS, "subaddress")};
        const std::string in =
            files.image(image, tiffcropinputs::resolved(layout));
        for (const std::vector<std::string> &options : bothWriters())
        {
            SCOPED_TRACE(std::to_string(compression) +
                         (options.empty() ? " whole image" : " section"));
            EXPECT_EQ(converted(options, in, out), "");
            const convertertool::Output file(out);
            EXPECT_EQ(convertertool::tag32(file.tif, TIFFTAG_BADFAXLINES), 2U);
            EXPECT_EQ(shortOf(file.tif, TIFFTAG_CLEANFAXDATA), 1);
            EXPECT_EQ(
                convertertool::tag32(file.tif, TIFFTAG_CONSECUTIVEBADFAXLINES),
                1U);
            EXPECT_EQ(convertertool::tag32(file.tif, TIFFTAG_FAXRECVPARAMS),
                      96U);
            EXPECT_EQ(convertertool::tag32(file.tif, TIFFTAG_FAXRECVTIME), 42U);
            EXPECT_EQ(text(file.tif, TIFFTAG_FAXSUBADDRESS), "subaddress");
        }
    }
}

/* The documentation says that all the tags understood are copied; these are
 * understood by the library and are not in the list.
 * See issue #1324. */
TEST(TiffcropTags, CopyrightAndXmpAreDropped)
{
    Files files;
    Layout layout;
    const toolinputs::Bytes packet = {'<', 'x', '/', '>'};
    layout.entries = {
        asciiEntry(TIFFTAG_COPYRIGHT, "copyright"),
        RawTiff::entryRaw(TIFFTAG_XMLPACKET, TIFF_BYTE, packet.size(), packet)};
    const std::string in =
        files.image(noise(8, 6, 1, 8), tiffcropinputs::resolved(layout));
    const std::string out = files.other("out.tif");
    for (const std::vector<std::string> &options : bothWriters())
    {
        SCOPED_TRACE(options.empty() ? "whole image" : "section");
        EXPECT_EQ(converted(options, in, out), "");
        const convertertool::Output file(out);
        EXPECT_EQ(text(file.tif, TIFFTAG_COPYRIGHT), "(none)");
        uint32_t length = 0;
        const void *data = nullptr;
        EXPECT_EQ(TIFFGetField(file.tif, TIFFTAG_XMLPACKET, &length, &data), 0);
    }
}

/* Signed and floating-point samples are moved as the bytes they are. */
TEST(TiffcropTags, SampleFormatIsCopiedWithTheSamples)
{
    Files files;
    const Raster image = noise(8, 6, 1, 32);
    const std::string out = files.other("out.tif");
    for (const uint16_t format :
         {uint16_t{SAMPLEFORMAT_INT}, uint16_t{SAMPLEFORMAT_IEEEFP}})
    {
        Layout layout;
        layout.entries = {shortEntry(TIFFTAG_SAMPLEFORMAT, {format})};
        const std::string in = files.image(image, layout);
        EXPECT_EQ(converted({}, in, out), "");
        const convertertool::Output file(out);
        EXPECT_EQ(shortOf(file.tif, TIFFTAG_SAMPLEFORMAT), format);
        EXPECT_EQ(toolsamples::decodedChunks(file.tif),
                  std::vector<toolsamples::Bytes>{
                      toolsamples::pack(image, toolsamples::hostOrder())});
    }
}

} // namespace
