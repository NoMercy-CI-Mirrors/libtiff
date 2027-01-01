/*
 * In-process tests of exif.c of tiffcp: which EXIF tags can be copied, and
 * the copy of each kind of value.  See test_tool_tiffcp_internals.cpp, and
 * test_tool_tiffcp_internals_directory.cpp for the copy of an EXIF directory
 * as part of writing a directory.
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::contains;
using tcptest::MemoryTiff;
using tcptest::RawTiff;
using tcptest::TiffcpState;

namespace
{

class TiffcpInternalsExif : public TiffcpState
{
  protected:
    void TearDown() override
    {
        closeAll();
        TiffcpState::TearDown();
    }

    void closeAll()
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
            in_ = nullptr;
        }
        if (out_ != nullptr)
        {
            TIFFClose(out_);
            out_ = nullptr;
        }
    }

    /* An input positioned in an EXIF directory filled by @p exif. */
    template <typename Exif> void openInput(const Exif &exif)
    {
        closeAll();
        tcptest::makeExifFile(inFile_, exif);
        positionInput();
    }

    void positionInput()
    {
        in_ = inFile_.open("r");
        ASSERT_NE(in_, nullptr);
        tcptest::readExif(in_);
        warnings().clear();
    }

    /* An output with one directory, which has a reserved EXIFIFD entry. */
    void openOutput()
    {
        out_ = outFile_.open("w");
        ASSERT_NE(out_, nullptr);
        tcptest::writeDirectory(
            out_, tcptest::makePixels(8, 6, 8, 1), tcptest::strips(),
            [](TIFF *tif)
            { ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXIFIFD, uint64_t{0}), 1); });
    }

    /* Finish the output, and position it in its EXIF directory. */
    void readOutput()
    {
        TIFFClose(out_);
        out_ = outFile_.open("r");
        ASSERT_NE(out_, nullptr);
        tcptest::readExif(out_);
    }

    MemoryTiff inFile_;
    MemoryTiff outFile_;
    TIFF *in_ = nullptr;
    TIFF *out_ = nullptr;
};

void makerNote(TIFF *tif, const std::vector<uint8_t> &note)
{
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_MAKERNOTE,
                           static_cast<int>(note.size()), note.data()),
              1);
}

const float kLens[4] = {24.0F, 70.0F, 2.5F, 4.0F};
const uint16_t kSubject[2] = {100, 200};
const uint16_t kIso[2] = {100, 400};
const uint8_t kVersion[4] = {'0', '2', '3', '1'};
const uint8_t kComment[5] = {'h', 'e', 'l', 'l', 'o'};

/* One tag of each kind of value in libtiff's EXIF table. */
void everyKind(TIFF *tif)
{
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_EXPOSURETIME, 0.25), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_SHUTTERSPEEDVALUE, -1.5), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_EXPOSUREPROGRAM, 2), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_PIXELXDIMENSION, 70000u), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_FILESOURCE, 3), 1);
    ASSERT_EQ(
        TIFFSetField(tif, EXIFTAG_DATETIMEORIGINAL, "2001:02:03 04:05:06"), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_LENSMODEL, "a lens"), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_LENSSPECIFICATION, kLens), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_SUBJECTLOCATION, kSubject), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_EXIFVERSION, kVersion), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_ISOSPEEDRATINGS, 2, kIso), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_USERCOMMENT, 5, kComment), 1);
}

TEST_F(TiffcpInternalsExif, EveryKindOfValueIsCopied)
{
    ASSERT_NO_FATAL_FAILURE(openInput(everyKind));
    openOutput();
    ASSERT_EQ(tiffcp_cpExif(in_, out_, 0), 1);
    EXPECT_TRUE(warnings().empty())
        << (warnings().empty() ? std::string() : warnings().front());
    ASSERT_NO_FATAL_FAILURE(readOutput());

    float f = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_EXPOSURETIME, &f), 1);
    EXPECT_EQ(f, 0.25F);
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_SHUTTERSPEEDVALUE, &f), 1);
    EXPECT_EQ(f, -1.5F);
    uint16_t s = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_EXPOSUREPROGRAM, &s), 1);
    EXPECT_EQ(s, 2);
    uint32_t l = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_PIXELXDIMENSION, &l), 1);
    EXPECT_EQ(l, 70000u);
    uint8_t b = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_FILESOURCE, &b), 1);
    EXPECT_EQ(b, 3);
    char *text = nullptr;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_DATETIMEORIGINAL, &text), 1);
    EXPECT_STREQ(text, "2001:02:03 04:05:06");
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_LENSMODEL, &text), 1);
    EXPECT_STREQ(text, "a lens");
    float *fa = nullptr;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_LENSSPECIFICATION, &fa), 1);
    EXPECT_EQ(std::vector<float>(fa, fa + 4),
              std::vector<float>(kLens, kLens + 4));
    uint16_t *sa = nullptr;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_SUBJECTLOCATION, &sa), 1);
    EXPECT_EQ(std::memcmp(sa, kSubject, sizeof(kSubject)), 0);
    uint8_t *ba = nullptr;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_EXIFVERSION, &ba), 1);
    EXPECT_EQ(std::memcmp(ba, kVersion, sizeof(kVersion)), 0);
    uint16_t count = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_ISOSPEEDRATINGS, &count, &sa), 1);
    ASSERT_EQ(count, 2);
    EXPECT_EQ(std::memcmp(sa, kIso, sizeof(kIso)), 0);
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_USERCOMMENT, &count, &ba), 1);
    ASSERT_EQ(count, 5);
    EXPECT_EQ(std::memcmp(ba, kComment, sizeof(kComment)), 0);
}

TEST_F(TiffcpInternalsExif, ADirectoryWithNothingToCopyIsDropped)
{
    ASSERT_NO_FATAL_FAILURE(
        openInput([](TIFF *tif) { makerNote(tif, {1, 2, 3}); }));
    openOutput();
    ASSERT_EQ(tiffcp_cpExif(in_, out_, 0), 1);
    TIFFClose(out_);
    out_ = outFile_.open("r");
    ASSERT_NE(out_, nullptr);
    uint64_t offset = 0;
    EXPECT_EQ(TIFFGetField(out_, TIFFTAG_EXIFIFD, &offset), 0);
    uint32_t width = 0;
    EXPECT_EQ(TIFFGetField(out_, TIFFTAG_IMAGEWIDTH, &width), 1);
    EXPECT_EQ(width, 8u);
}

TEST_F(TiffcpInternalsExif, AMissingOutputDirectory)
{
    for (const bool useful : {true, false})
    {
        SCOPED_TRACE(useful);
        errors().clear();
        if (useful)
        {
            ASSERT_NO_FATAL_FAILURE(openInput(everyKind));
        }
        else
        {
            ASSERT_NO_FATAL_FAILURE(
                openInput([](TIFF *tif) { makerNote(tif, {1}); }));
        }
        openOutput();
        EXPECT_EQ(tiffcp_cpExif(in_, out_, 99), 0);
        EXPECT_TRUE(tcptest::anyContains(
            errors(), useful ? "Failed to reselect output directory 99 after "
                               "EXIF write"
                             : "Failed to reselect output directory 99"));
    }
}

/* A value which the output cannot take, here for want of memory, is left
 * out with a warning, and the others are copied. */
TEST_F(TiffcpInternalsExif, AValueWhichCannotBeSetIsSkipped)
{
    static const std::vector<uint8_t> comment(40000, 'c');
    ASSERT_NO_FATAL_FAILURE(openInput(
        [](TIFF *tif)
        {
            ASSERT_EQ(TIFFSetField(tif, EXIFTAG_EXPOSUREPROGRAM, 2), 1);
            ASSERT_EQ(
                TIFFSetField(tif, EXIFTAG_USERCOMMENT, 40000, comment.data()),
                1);
        }));
    TIFFOpenOptions *options = TIFFOpenOptionsAlloc();
    ASSERT_NE(options, nullptr);
    TIFFOpenOptionsSetMaxSingleMemAlloc(options, 20000);
    out_ = outFile_.open("w", options);
    TIFFOpenOptionsFree(options);
    ASSERT_NE(out_, nullptr);
    tcptest::writeDirectory(
        out_, tcptest::makePixels(8, 6, 8, 1), tcptest::strips(), [](TIFF *tif)
        { ASSERT_EQ(TIFFSetField(tif, TIFFTAG_EXIFIFD, uint64_t{0}), 1); });
    warnings().clear();
    ASSERT_EQ(tiffcp_cpExif(in_, out_, 0), 1);
    EXPECT_TRUE(tcptest::anyContains(
        warnings(), "Not copying EXIF tag \"UserComment\" (37510): it could "
                    "not be read from the input or written to the output"))
        << (warnings().empty() ? std::string() : warnings().back());
    ASSERT_NO_FATAL_FAILURE(readOutput());
    uint16_t program = 0;
    EXPECT_EQ(TIFFGetField(out_, EXIFTAG_EXPOSUREPROGRAM, &program), 1);
    EXPECT_EQ(program, 2);
    uint16_t count = 0;
    uint8_t *data = nullptr;
    EXPECT_EQ(TIFFGetField(out_, EXIFTAG_USERCOMMENT, &count, &data), 0);
}

/* -------------------------------------------------------------------- */
/* Tags which are not copied                                             */

TEST_F(TiffcpInternalsExif, CopyableTags)
{
    ASSERT_NO_FATAL_FAILURE(openInput(everyKind));
    for (const uint32_t tag : {EXIFTAG_EXPOSURETIME, EXIFTAG_FILESOURCE,
                               EXIFTAG_LENSMODEL, EXIFTAG_ISOSPEEDRATINGS})
    {
        EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, tag, 1), 1) << tag;
    }
    EXPECT_TRUE(warnings().empty());
}

TEST_F(TiffcpInternalsExif, TagsOutsideTheExifTable)
{
    ASSERT_NO_FATAL_FAILURE(openInput(everyKind));
    /* A tag which the library does not know at all. */
    for (const int warn : {0, 1})
    {
        warnings().clear();
        EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, 65000, warn), 0);
        ASSERT_EQ(warnings().size(), static_cast<size_t>(warn));
    }
    EXPECT_TRUE(contains(warnings()[0], "Not copying unknown EXIF tag 65000"));
}

/* In a directory read from a file, the library adds fields for the tags it
 * does not expect: anonymous ones, and known tags of image directories. */
TEST_F(TiffcpInternalsExif, FieldsAddedOnReading)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint8_t data[1] = {0};
    const uint32_t at = static_cast<uint32_t>(raw.addData(data, 1));
    RawTiff::IfdOptions unlinked;
    unlinked.linkFromPrevious = false;
    const uint32_t exif = static_cast<uint32_t>(raw.addIfd(
        {raw.entryShort(TIFFTAG_ORIENTATION, {1}), raw.entryShort(65000, {5})},
        unlinked));
    raw.addIfd({raw.entryShort(TIFFTAG_IMAGEWIDTH, {1}),
                raw.entryShort(TIFFTAG_IMAGELENGTH, {1}),
                raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
                raw.entryShort(TIFFTAG_PHOTOMETRIC, {1}),
                raw.entryLong(TIFFTAG_STRIPOFFSETS, {at}),
                raw.entryShort(TIFFTAG_ROWSPERSTRIP, {1}),
                raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1}),
                raw.entryLong(TIFFTAG_EXIFIFD, {exif})});
    inFile_.data() = raw.bytes();
    ASSERT_NO_FATAL_FAILURE(positionInput());
    EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, 65000, 1), 0);
    EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, TIFFTAG_ORIENTATION, 1), 0);
    ASSERT_EQ(warnings().size(), 2u);
    EXPECT_TRUE(contains(warnings()[0], "Not copying unknown EXIF tag 65000"));
    EXPECT_TRUE(contains(warnings()[1], "Not copying unknown EXIF tag 274"));
}

/* -------------------------------------------------------------------- */
/* Fields registered on the input                                        */

/* The copy takes each value's type and count from the field of the input
 * handle, and only the tag number is looked up in libtiff's EXIF table.  A
 * caller can register another field for such a number on the input; no file
 * does this.  Only types which the output's setter reads from the same
 * argument types are used here. */
class TiffcpInternalsRegisteredField : public TiffcpInternalsExif
{
  protected:
    void openRegistering(const std::vector<TIFFFieldInfo> &fields)
    {
        closeAll();
        in_ = inFile_.open("w");
        ASSERT_NE(in_, nullptr);
        for (const TIFFFieldInfo &field : fields)
        {
            /* Not already a field of an image directory. */
            ASSERT_EQ(TIFFFindField(in_, field.field_tag, TIFF_ANY), nullptr)
                << field.field_tag;
        }
        ASSERT_EQ(TIFFMergeFieldInfo(in_, fields.data(),
                                     static_cast<uint32_t>(fields.size())),
                  0);
        warnings().clear();
    }

    static TIFFFieldInfo field(uint32_t tag, short count, TIFFDataType type,
                               unsigned char passcount = 0)
    {
        static char name[] = "Registered";
        return {tag, count, count, type, FIELD_CUSTOM, 1, passcount, name};
    }
};

TEST_F(TiffcpInternalsRegisteredField, IfdValuedAndUntypedTagsAreRefused)
{
    const struct
    {
        TIFFDataType type;
        const char *message;
    } cases[] = {
        {TIFF_IFD, "Not copying EXIF tag \"Registered\" (42240): IFD-valued "
                   "tags cannot be copied to another file"},
        {TIFF_IFD8, "Not copying EXIF tag \"Registered\" (42240): IFD-valued "
                    "tags cannot be copied to another file"},
        {TIFF_NOTYPE, "Not copying EXIF tag \"Registered\" (42240) with "
                      "unsupported data type 0"},
    };
    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.type);
        ASSERT_NO_FATAL_FAILURE(
            openRegistering({field(EXIFTAG_GAMMA, 1, c.type)}));
        EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_GAMMA, 0), 0);
        EXPECT_TRUE(warnings().empty());
        EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_GAMMA, 1), 0);
        ASSERT_EQ(warnings().size(), 1u);
        EXPECT_TRUE(contains(warnings()[0], c.message)) << warnings()[0];
    }
}

TEST_F(TiffcpInternalsRegisteredField, AMakerNoteWithA32BitCount)
{
    ASSERT_NO_FATAL_FAILURE(openRegistering(
        {field(EXIFTAG_MAKERNOTE, TIFF_VARIABLE2, TIFF_UNDEFINED, 1)}));
    const uint8_t note[3] = {'a', 'b', 'c'};
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_MAKERNOTE, uint32_t{3}, note), 1);
    EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_MAKERNOTE, 1), 0);
    ASSERT_EQ(warnings().size(), 1u);
    EXPECT_TRUE(
        contains(warnings()[0], "Encoded value (3 of 3 bytes): \"abc\""))
        << warnings()[0];
}

/* Signed and unsigned values of up to 32 bits, floating point values, a
 * 32-bit count and a count per sample. */
TEST_F(TiffcpInternalsRegisteredField, OtherKindsOfValueAreCopied)
{
    ASSERT_NO_FATAL_FAILURE(openRegistering({
        field(EXIFTAG_COLORSPACE, 1, TIFF_SBYTE),
        field(EXIFTAG_CUSTOMRENDERED, 1, TIFF_SSHORT),
        field(EXIFTAG_PIXELXDIMENSION, 1, TIFF_SLONG),
        field(EXIFTAG_EXPOSUREMODE, 1, TIFF_BYTE),
        field(EXIFTAG_GAMMA, 1, TIFF_FLOAT),
        field(EXIFTAG_DIGITALZOOMRATIO, 1, TIFF_DOUBLE),
        field(EXIFTAG_USERCOMMENT, TIFF_VARIABLE2, TIFF_UNDEFINED, 1),
        field(EXIFTAG_SOURCEIMAGENUMBEROFCOMPOSITEIMAGE, TIFF_SPP, TIFF_SHORT),
    }));
    ASSERT_EQ(TIFFSetField(in_, TIFFTAG_SAMPLESPERPIXEL, 2), 1);
    const uint8_t comment[4] = {'n', 'o', 't', 'e'};
    const uint16_t numbers[2] = {7, 5};
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_COLORSPACE, 100), 1);
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_CUSTOMRENDERED, 1234), 1);
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_PIXELXDIMENSION, int32_t{100000}), 1);
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_EXPOSUREMODE, 2), 1);
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_GAMMA, 2.5), 1);
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_DIGITALZOOMRATIO, 1.25), 1);
    ASSERT_EQ(TIFFSetField(in_, EXIFTAG_USERCOMMENT, uint32_t{4}, comment), 1);
    ASSERT_EQ(
        TIFFSetField(in_, EXIFTAG_SOURCEIMAGENUMBEROFCOMPOSITEIMAGE, numbers),
        1);
    openOutput();
    warnings().clear();
    ASSERT_EQ(tiffcp_cpExif(in_, out_, 0), 1);
    EXPECT_TRUE(warnings().empty())
        << (warnings().empty() ? std::string() : warnings().front());
    ASSERT_NO_FATAL_FAILURE(readOutput());

    uint16_t s = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_COLORSPACE, &s), 1);
    EXPECT_EQ(s, 100);
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_CUSTOMRENDERED, &s), 1);
    EXPECT_EQ(s, 1234);
    uint32_t l = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_PIXELXDIMENSION, &l), 1);
    EXPECT_EQ(l, 100000u);
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_EXPOSUREMODE, &s), 1);
    EXPECT_EQ(s, 2);
    float f = 0;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_GAMMA, &f), 1);
    EXPECT_EQ(f, 2.5F);
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_DIGITALZOOMRATIO, &f), 1);
    EXPECT_EQ(f, 1.25F);
    uint16_t count = 0;
    uint8_t *bytes = nullptr;
    ASSERT_EQ(TIFFGetField(out_, EXIFTAG_USERCOMMENT, &count, &bytes), 1);
    ASSERT_EQ(count, 4);
    EXPECT_EQ(std::vector<uint8_t>(bytes, bytes + 4),
              std::vector<uint8_t>(comment, comment + 4));
    uint16_t *values = nullptr;
    ASSERT_EQ(
        TIFFGetField(out_, EXIFTAG_SOURCEIMAGENUMBEROFCOMPOSITEIMAGE, &values),
        1);
    EXPECT_EQ(values[0], 7);
    EXPECT_EQ(values[1], 5);
}

/* -------------------------------------------------------------------- */
/* The MakerNote warning                                                 */

/* The warning for a MakerNote of @p note. */
class TiffcpInternalsMakerNote : public TiffcpInternalsExif
{
  protected:
    std::string warningFor(const std::vector<uint8_t> &note)
    {
        openInput([&](TIFF *tif) { makerNote(tif, note); });
        EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_MAKERNOTE, 1), 0);
        EXPECT_EQ(warnings().size(), 1u);
        return warnings().empty() ? std::string() : warnings().front();
    }
};

TEST_F(TiffcpInternalsMakerNote, IsShownEscaped)
{
    const std::string text =
        warningFor({'A', ' ', '\t', '\b', '\r', '\n', '\v', '\f', '\\', '"', 0,
                    1, 0x7f, 0x80, 0xff});
    EXPECT_TRUE(contains(
        text, "Not copying EXIF tag MakerNote (37500) because it might "
              "contain absolute file offsets. Encoded value (15 of 15 "
              "bytes): \"A \\t\\b\\r\\n\\v\\f\\\\\\\"\\000\\001\\177\\200\\377"
              "\""))
        << text;
}

TEST_F(TiffcpInternalsMakerNote, OnlyItsStartIsShown)
{
    const std::string text = warningFor(std::vector<uint8_t>(300, 'x'));
    EXPECT_TRUE(contains(text, "Encoded value (128 of 300 bytes): \"" +
                                   std::string(128, 'x') + "\""))
        << text;
}

/* The buffer for the text is subject to -m. */
TEST_F(TiffcpInternalsMakerNote, WithoutTheMemoryForItsText)
{
    ASSERT_NO_FATAL_FAILURE(
        openInput([](TIFF *tif) { makerNote(tif, {'a', 'b'}); }));
    tiffcp_maxMalloc = 4; /* two characters, two quotes and the end: 5 */
    testing::internal::CaptureStderr();
    EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_MAKERNOTE, 1), 0);
    EXPECT_TRUE(contains(testing::internal::GetCapturedStderr(),
                         "allocation of 5 bytes is forbidden"));
    ASSERT_EQ(warnings().size(), 1u);
    EXPECT_TRUE(contains(warnings()[0], "absolute file offsets"));
    EXPECT_FALSE(contains(warnings()[0], "Encoded value"));
}

TEST_F(TiffcpInternalsMakerNote, IsNotMentionedWithoutAsking)
{
    ASSERT_NO_FATAL_FAILURE(
        openInput([](TIFF *tif) { makerNote(tif, {'a'}); }));
    EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_MAKERNOTE, 0), 0);
    EXPECT_TRUE(warnings().empty());
}

/* A directory without the tag gives the warning without its value. */
TEST_F(TiffcpInternalsMakerNote, Absent)
{
    ASSERT_NO_FATAL_FAILURE(openInput(everyKind));
    EXPECT_EQ(tiffcp_cpExifTagCopyable(in_, EXIFTAG_MAKERNOTE, 1), 0);
    ASSERT_EQ(warnings().size(), 1u);
    EXPECT_FALSE(contains(warnings()[0], "Encoded value"));
}

} // namespace
