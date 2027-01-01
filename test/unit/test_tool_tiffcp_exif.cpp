/*
 * Black-box tests of the tiffcp command-line tool: copying of
 * EXIF directories.
 */

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_tiffcp.h"

using tifftest::directoryCount;
using tifftest::runTool;
using tifftest::ToolResult;

/* ===================================================================== */
/* EXIF copying (issue #793): tiffcp copies the EXIF IFD of each source  */
/* directory to the output, best-effort — EXIF content that cannot be    */
/* reproduced (unknown private tags, IFD-valued links, the MakerNote, an */
/* unreadable EXIF directory) is skipped with a warning rather than      */
/* failing the whole copy.  The TiffcpExif tests cover typed values,     */
/* byte order/BigTIFF variants and precise warning checks; the           */
/* TiffcpExifChain tests port the multi-page, self-link, zero-entry and  */
/* -o SubIFD-chain cells of the retired test/test_tiffcp_exif.c, whose   */
/* hand-built little-endian fixture is kept because the SubIFD chain     */
/* needs fixed forward offsets.                                          */
/* ===================================================================== */

namespace
{
using tifftest::RawTiff;
using Handle = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

struct Layout
{
    RawTiff::ByteOrder order;
    RawTiff::Variant variant;
};

class TiffcpExif : public ::testing::TestWithParam<Layout>
{
  protected:
    std::string input;
    std::string output;

    void SetUp() override
    {
        input = tifftest::internal::captureName("exif-input");
        output = tifftest::internal::captureName("exif-output");
    }

    void TearDown() override
    {
        (void)std::remove(input.c_str());
        (void)std::remove(output.c_str());
    }

    RawTiff raw() const
    {
        return RawTiff(GetParam().order, GetParam().variant);
    }

    void writeImage(RawTiff &file, uint64_t exifOffset)
    {
        const uint8_t pixel = 42;
        const uint64_t offset = file.addData(&pixel, 1);
        std::vector<RawTiff::Entry> fields{
            file.entryLong(TIFFTAG_IMAGEWIDTH, {1}),
            file.entryLong(TIFFTAG_IMAGELENGTH, {1}),
            file.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
            file.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
            file.entryShort(TIFFTAG_COMPRESSION, {COMPRESSION_NONE}),
            file.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
            file.entryLong(TIFFTAG_STRIPOFFSETS,
                           {static_cast<uint32_t>(offset)}),
            file.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1}),
            file.entryLong(TIFFTAG_ROWSPERSTRIP, {1})};
        if (exifOffset)
        {
            auto link = file.entryLong8(TIFFTAG_EXIFIFD, {exifOffset});
            if (GetParam().variant == RawTiff::Variant::classic)
            {
                link = file.entryLong(TIFFTAG_EXIFIFD,
                                      {static_cast<uint32_t>(exifOffset)});
                link.type = TIFF_IFD;
            }
            else
            {
                link.type = TIFF_IFD8;
            }
            fields.push_back(link);
        }
        file.addIfd(std::move(fields));
        std::ofstream stream(input, std::ios::binary);
        ASSERT_TRUE(stream);
        const auto &bytes = file.bytes();
        stream.write(reinterpret_cast<const char *>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        stream.close();
        ASSERT_TRUE(stream);
    }

    void writeExif(RawTiff &file, const std::vector<RawTiff::Entry> &fields)
    {
        RawTiff::IfdOptions opts;
        opts.linkFromPrevious = false;
        const uint64_t offset = file.addIfd(fields, opts);
        writeImage(file, offset);
    }

    tifftest::ToolResult copy()
    {
        return tifftest::runTool(tifftest::toolPath("tiffcp"),
                                 {"-c", "none", input, output});
    }

    void checkImage(TIFF *tif)
    {
        ASSERT_EQ(TIFFNumberOfDirectories(tif), 1u);
        ASSERT_EQ(TIFFSetDirectory(tif, 0), 1);
        uint8_t pixel = 0;
        ASSERT_EQ(TIFFReadEncodedStrip(tif, 0, &pixel, 1), 1);
        EXPECT_EQ(pixel, 42);
    }

    static RawTiff::Entry version()
    {
        return RawTiff::entryRaw(EXIFTAG_EXIFVERSION, TIFF_UNDEFINED, 4,
                                 {'0', '2', '3', '1'});
    }
};

TEST_P(TiffcpExif, CopiesTypedValuesAndRewritesMainDirectoryInPlace)
{
    auto file = raw();
    auto shutter = file.entryRational(EXIFTAG_SHUTTERSPEEDVALUE,
                                      static_cast<uint32_t>(-3), 2);
    shutter.type = TIFF_SRATIONAL;
    writeExif(file,
              {version(),
               file.entryAscii(EXIFTAG_DATETIMEORIGINAL, "2026:12:02 12:34:56"),
               file.entryShort(EXIFTAG_ISOSPEEDRATINGS, {100, 200}),
               file.entryShort(EXIFTAG_EXPOSUREPROGRAM, {3}),
               file.entryLong(EXIFTAG_PIXELXDIMENSION, {1234}),
               file.entryRational(EXIFTAG_FNUMBER, 28, 10),
               file.entryRational(EXIFTAG_SUBJECTDISTANCE, 3, 2),
               std::move(shutter)});
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 1);
    EXPECT_LT(TIFFCurrentDirOffset(tif.get()), exif);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), exif), 1);
    const char *text = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_DATETIMEORIGINAL, &text), 1);
    EXPECT_STREQ(text, "2026:12:02 12:34:56");
    const uint8_t *bytes = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_EXIFVERSION, &bytes), 1);
    EXPECT_EQ(std::vector<uint8_t>(bytes, bytes + 4),
              (std::vector<uint8_t>{'0', '2', '3', '1'}));
    uint16_t count = 0;
    const uint16_t *iso = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_ISOSPEEDRATINGS, &count, &iso),
              1);
    ASSERT_EQ(count, 2);
    EXPECT_EQ(iso[0], 100);
    EXPECT_EQ(iso[1], 200);
    uint16_t program = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_EXPOSUREPROGRAM, &program), 1);
    EXPECT_EQ(program, 3);
    uint32_t width = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_PIXELXDIMENSION, &width), 1);
    EXPECT_EQ(width, 1234u);
    float fnumber = 0, speed = 0;
    float distance = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_FNUMBER, &fnumber), 1);
    EXPECT_FLOAT_EQ(fnumber, 2.8f);
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_SHUTTERSPEEDVALUE, &speed), 1);
    EXPECT_FLOAT_EQ(speed, -1.5f);
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_SUBJECTDISTANCE, &distance), 1);
    EXPECT_FLOAT_EQ(distance, 1.5f);
}

TEST_P(TiffcpExif, EscapesAndBoundsMakerNoteWarningWithoutDroppingOtherTags)
{
    auto file = raw();
    const std::vector<uint8_t> prefix{'A',  '\t', '\b', '\r', '\n', '\v',
                                      '\f', '\\', '"',  0,    31,   255};
    std::vector<uint8_t> note(140, 'A');
    std::copy(prefix.begin(), prefix.end(), note.begin());
    std::fill(note.begin() + 128, note.end(), 'Z');
    writeExif(file,
              {version(), RawTiff::entryRaw(EXIFTAG_MAKERNOTE, TIFF_UNDEFINED,
                                            note.size(), note)});
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string encoded = "\"A\\t\\b\\r\\n\\v\\f\\\\\\\"\\000\\037\\377" +
                                std::string(128 - prefix.size(), 'A') + "\"";
    EXPECT_NE(
        result.errors.find("Encoded value (128 of 140 bytes): " + encoded),
        std::string::npos)
        << result.errors;
    EXPECT_EQ(result.errors.find("ZZZZ"), std::string::npos);
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), exif), 1);
    ASSERT_EQ(TIFFGetTagListCount(tif.get()), 1);
    EXPECT_EQ(TIFFGetTagListEntry(tif.get(), 0), EXIFTAG_EXIFVERSION);
}

TEST_P(TiffcpExif, WarnsAboutPrivateAndIfdTagsAndKeepsSupportedTags)
{
    auto file = raw();
    auto link = file.entryLong(40965, {123456});
    link.type = TIFF_IFD;
    writeExif(file, {version(), file.entryShort(65000, {77}), std::move(link)});
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.errors.find("Not copying unknown EXIF tag 65000"),
              std::string::npos)
        << result.errors;
    EXPECT_NE(result.errors.find("40965"), std::string::npos);
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), exif), 1);
    ASSERT_EQ(TIFFGetTagListCount(tif.get()), 1);
    EXPECT_EQ(TIFFGetTagListEntry(tif.get(), 0), EXIFTAG_EXIFVERSION);
}

TEST_P(TiffcpExif, SkipsNonExifDefaultFieldsIncludingDotRange)
{
    auto file = raw();
    writeExif(file, {version(), file.entryShort(TIFFTAG_DOTRANGE, {0, 255}),
                     RawTiff::entryRaw(TIFFTAG_DNGVERSION, TIFF_BYTE, 4,
                                       {1, 4, 0, 0})});
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.errors.find("Not copying unknown EXIF tag 336"),
              std::string::npos)
        << result.errors;
    EXPECT_NE(result.errors.find("Not copying unknown EXIF tag 50706"),
              std::string::npos)
        << result.errors;
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), exif), 1);
    ASSERT_EQ(TIFFGetTagListCount(tif.get()), 1);
    EXPECT_EQ(TIFFGetTagListEntry(tif.get(), 0), EXIFTAG_EXIFVERSION);
}

TEST_P(TiffcpExif, CopiesImageWithoutExif)
{
    auto file = raw();
    writeImage(file, 0);
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(result.errors.empty()) << result.errors;
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 0);
}

TEST_P(TiffcpExif, UnreadableExifDoesNotPreventImageCopy)
{
    auto file = raw();
    writeImage(file, 100000);
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.errors.find("Ignoring unreadable EXIF directory"),
              std::string::npos)
        << result.errors;
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 0);
}

TEST_P(TiffcpExif, MakerNoteOnlyDoesNotLeaveEmptyExifOrExtraImage)
{
    auto file = raw();
    writeExif(file, {RawTiff::entryRaw(EXIFTAG_MAKERNOTE, TIFF_UNDEFINED, 4,
                                       {'A', 'B', 'C', 'D'})});
    ASSERT_FALSE(HasFatalFailure());
    const auto result = copy();
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_NE(result.errors.find("Encoded value (4 of 4 bytes): \"ABCD\""),
              std::string::npos)
        << result.errors;
    EXPECT_NE(result.errors.find("it has no copyable tags"), std::string::npos);
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    checkImage(tif.get());
    uint64_t exif = 0;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exif), 0);
}

INSTANTIATE_TEST_SUITE_P(FileLayouts, TiffcpExif,
                         ::testing::Values(Layout{RawTiff::ByteOrder::little,
                                                  RawTiff::Variant::classic},
                                           Layout{RawTiff::ByteOrder::big,
                                                  RawTiff::Variant::classic},
                                           Layout{RawTiff::ByteOrder::little,
                                                  RawTiff::Variant::bigtiff}));

/* ported from test/test_tiffcp_exif.c (multi-page, self-link, zero-entry
 * and -o SubIFD-chain cells; the others are covered by TiffcpExif
 * above). */

constexpr int kExcSize = 8;
constexpr uint32_t kExcRawSize = 4096;

const char *excDatetime(int page)
{
    return page ? "2026:01:02 12:00:00" : "2026:01:01 12:00:00";
}

float excFnumber(int page) { return page ? 4.0f : 2.8f; }

float excDistance(int page) { return page ? 2.5f : 1.5f; }

uint16_t excIso(int page) { return (uint16_t)(100 + 100 * page); }

unsigned char excPixel(int page) { return (unsigned char)(0x11 * (page + 1)); }

void excWriteExifFields(TIFF *tif, int page)
{
    static const uint8_t exifVersion[4] = {'0', '2', '3', '1'};
    uint16_t iso[2] = {excIso(page), 400};
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_EXIFVERSION, exifVersion), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_DATETIMEORIGINAL, excDatetime(page)),
              1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_FNUMBER, (double)excFnumber(page)), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_ISOSPEEDRATINGS, (uint16_t)2, iso), 1);
    ASSERT_EQ(TIFFSetField(tif, EXIFTAG_PIXELXDIMENSION, (uint32_t)kExcSize),
              1);
    ASSERT_EQ(
        TIFFSetField(tif, EXIFTAG_SUBJECTDISTANCE, (double)excDistance(page)),
        1);
}

void excWriteImagePage(TIFF *tif, int page)
{
    unsigned char row[kExcSize];
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kExcSize);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kExcSize);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kExcSize);
    memset(row, excPixel(page), sizeof(row));
    for (uint32_t y = 0; y < kExcSize; y++)
    {
        ASSERT_GE(TIFFWriteScanline(tif, row, y, 0), 0) << "row " << y;
    }
}

/* API-written input: npages pages, each with a well-formed EXIF IFD. */
void excWriteApiInput(const std::string &path, int npages)
{
    Handle tif(TIFFOpen(path.c_str(), "w"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    for (int page = 0; page < npages; page++)
    {
        ASSERT_NO_FATAL_FAILURE(excWriteImagePage(tif.get(), page));
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
    for (int page = 0; page < npages; page++)
    {
        uint64_t exifOffset = 0;
        ASSERT_EQ(TIFFCreateEXIFDirectory(tif.get()), 0);
        ASSERT_NO_FATAL_FAILURE(excWriteExifFields(tif.get(), page));
        ASSERT_EQ(TIFFWriteCustomDirectory(tif.get(), &exifOffset), 1);
        ASSERT_EQ(TIFFSetDirectory(tif.get(), (tdir_t)page), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_EXIFIFD, exifOffset), 1);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
}

/* The hand-built little-endian classic fixture of the retired program:
 * fixed offsets, because the SubIFD chain needs forward cross-links. */
void excPut16(uint8_t *buf, uint32_t off, uint16_t v)
{
    buf[off] = (uint8_t)(v & 0xff);
    buf[off + 1] = (uint8_t)(v >> 8);
}

void excPut32(uint8_t *buf, uint32_t off, uint32_t v)
{
    buf[off] = (uint8_t)(v & 0xff);
    buf[off + 1] = (uint8_t)((v >> 8) & 0xff);
    buf[off + 2] = (uint8_t)((v >> 16) & 0xff);
    buf[off + 3] = (uint8_t)((v >> 24) & 0xff);
}

struct ExcRawTag
{
    uint16_t tag;
    uint16_t type;
    uint32_t count;
    uint32_t value; /* inline value, little-endian */
};

void excRawIfd(uint8_t *buf, uint32_t off, const ExcRawTag *tags, int n,
               uint32_t next)
{
    excPut16(buf, off, (uint16_t)n);
    for (int i = 0; i < n; i++)
    {
        const uint32_t entry = off + 2 + 12 * (uint32_t)i;
        excPut16(buf, entry, tags[i].tag);
        excPut16(buf, entry + 2, tags[i].type);
        excPut32(buf, entry + 4, tags[i].count);
        excPut32(buf, entry + 8, tags[i].value);
    }
    excPut32(buf, off + 2 + 12 * (uint32_t)n, next);
}

/* A 1x1 8-bit grey image IFD; the single pixel lives at pixpos. */
void excRawImageIfd(uint8_t *buf, uint32_t off, uint32_t pixpos, uint8_t pixel,
                    uint32_t next, uint32_t exif, uint32_t subifd)
{
    ExcRawTag tags[12];
    int n = 0;
    tags[n++] = {256, 4, 1, 1};      /* ImageWidth */
    tags[n++] = {257, 4, 1, 1};      /* ImageLength */
    tags[n++] = {258, 3, 1, 8};      /* BitsPerSample */
    tags[n++] = {259, 3, 1, 1};      /* Compression */
    tags[n++] = {262, 3, 1, 1};      /* Photometric */
    tags[n++] = {273, 4, 1, pixpos}; /* StripOffsets */
    tags[n++] = {277, 3, 1, 1};      /* SamplesPerPixel */
    tags[n++] = {278, 4, 1, 1};      /* RowsPerStrip */
    tags[n++] = {279, 4, 1, 1};      /* StripByteCounts */
    tags[n++] = {284, 3, 1, 1};      /* PlanarConfig */
    if (subifd != 0)
    {
        tags[n++] = {330, 4, 1, subifd}; /* SubIFD */
    }
    if (exif != 0)
    {
        tags[n++] = {34665, 4, 1, exif}; /* ExifIFD */
    }
    buf[pixpos] = pixel;
    excRawIfd(buf, off, tags, n, next);
}

enum class ExcRawKind
{
    selfLink,
    zeroEntry,
    subChain
};

constexpr uint32_t kExcExifVersionValue = (uint32_t)'0' | ((uint32_t)'2' << 8) |
                                          ((uint32_t)'3' << 16) |
                                          ((uint32_t)'1' << 24);

void excWriteRawFixture(const std::string &path, ExcRawKind kind)
{
    uint8_t buf[kExcRawSize];
    memset(buf, 0, sizeof(buf));
    buf[0] = 'I';
    buf[1] = 'I';
    excPut16(buf, 2, 42);
    excPut32(buf, 4, 8);

    if (kind == ExcRawKind::subChain)
    {
        /* Main chain: pixels 1, 20.  SubIFD chain at 400: pixels 10, 30,
         * with an EXIF IFD on the first SubIFD image. */
        excRawImageIfd(buf, 8, 3000, 1, 600, 0, 400);
        excRawImageIfd(buf, 400, 3001, 10, 1000, 800, 0);
        excRawImageIfd(buf, 600, 3002, 20, 0, 0, 0);
        excRawImageIfd(buf, 1000, 3003, 30, 0, 0, 0);
        const ExcRawTag exif[1] = {
            {36864, 7, 4, kExcExifVersionValue}}; /* ExifVersion */
        excRawIfd(buf, 800, exif, 1, 0);
    }
    else
    {
        /* selfLink points the EXIF link back at IFD0; zeroEntry links to
         * an EXIF IFD with no entries. */
        const uint32_t exifLink = kind == ExcRawKind::selfLink ? 8 : 800;
        excRawImageIfd(buf, 8, 3000, 42, 0, exifLink, 0);
        if (kind == ExcRawKind::zeroEntry)
        {
            excRawIfd(buf, 800, nullptr, 0, 0);
        }
    }

    std::ofstream stream(path, std::ios::binary);
    ASSERT_TRUE(stream);
    stream.write(reinterpret_cast<const char *>(buf),
                 static_cast<std::streamsize>(sizeof(buf)));
    stream.close();
    ASSERT_TRUE(stream);
}

class TiffcpExifChain : public ::testing::Test
{
  protected:
    std::string input;
    std::string output;

    void SetUp() override
    {
        input = tifftest::internal::captureName("exifchain-input");
        output = tifftest::internal::captureName("exifchain-output");
    }

    void TearDown() override
    {
        (void)std::remove(input.c_str());
        (void)std::remove(output.c_str());
    }
};

/* Read the single pixel of 1x1 page `dir`, or the first pixel of an
 * kExcSize-wide page. */
void excReadPixel(const std::string &path, tdir_t dir, unsigned char *pixel)
{
    Handle tif(TIFFOpen(path.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    unsigned char row[kExcSize] = {0};
    ASSERT_EQ(TIFFSetDirectory(tif.get(), dir), 1);
    ASSERT_GE(TIFFReadScanline(tif.get(), row, 0, 0), 0);
    *pixel = row[0];
}

TEST_F(TiffcpExifChain, MultiPageExifIsCopiedPerPage)
{
    ASSERT_NO_FATAL_FAILURE(excWriteApiInput(input, 2));
    const ToolResult result =
        runTool(tifftest::toolPath("tiffcp"), {input, output});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    ASSERT_EQ(directoryCount(output), 2);
    for (int page = 0; page < 2; page++)
    {
        unsigned char pixel = 0;
        ASSERT_NO_FATAL_FAILURE(excReadPixel(output, (tdir_t)page, &pixel));
        EXPECT_EQ(pixel, excPixel(page)) << "page " << page;

        Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetDirectory(tif.get(), (tdir_t)page), 1);
        const uint64_t mainOffset = TIFFCurrentDirOffset(tif.get());
        uint64_t exifOffset = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exifOffset), 1)
            << "page " << page;
        /* The main IFD is written before the EXIF IFD and then rewritten
         * with the final EXIFIFD value; the rewrite must reuse its
         * reserved slot instead of orphaning a stale copy of itself. */
        EXPECT_LT(mainOffset, exifOffset) << "page " << page;
        ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), exifOffset), 1)
            << "page " << page;

        const uint8_t *version = nullptr;
        ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_EXIFVERSION, &version), 1);
        EXPECT_EQ(memcmp(version, "0231", 4), 0) << "page " << page;
        const char *datetime = nullptr;
        ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_DATETIMEORIGINAL, &datetime),
                  1);
        EXPECT_STREQ(datetime, excDatetime(page)) << "page " << page;
        float fnumber = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_FNUMBER, &fnumber), 1);
        EXPECT_NEAR(fnumber, excFnumber(page), 0.01) << "page " << page;
        uint16_t isoCount = 0;
        uint16_t *iso = nullptr;
        ASSERT_EQ(
            TIFFGetField(tif.get(), EXIFTAG_ISOSPEEDRATINGS, &isoCount, &iso),
            1);
        ASSERT_EQ(isoCount, 2) << "page " << page;
        EXPECT_EQ(iso[0], excIso(page)) << "page " << page;
        EXPECT_EQ(iso[1], 400) << "page " << page;
        uint32_t xdim = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_PIXELXDIMENSION, &xdim), 1);
        EXPECT_EQ(xdim, (uint32_t)kExcSize) << "page " << page;
        float distance = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_SUBJECTDISTANCE, &distance),
                  1);
        EXPECT_NEAR(distance, excDistance(page), 0.01) << "page " << page;
    }
}

/* EXIF IFDs with nothing copyable: the image must be copied without an
 * EXIFIFD tag, with no empty EXIF directory and no bogus extra page. */
void excCheckNothingCopyable(const std::string &input,
                             const std::string &output)
{
    const ToolResult result =
        runTool(tifftest::toolPath("tiffcp"), {input, output});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    ASSERT_EQ(directoryCount(output), 1);
    unsigned char pixel = 0;
    ASSERT_NO_FATAL_FAILURE(excReadPixel(output, 0, &pixel));
    EXPECT_EQ(pixel, 42);
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    uint64_t exifOffset = 0;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exifOffset), 0)
        << "output still has an EXIFIFD tag";
}

TEST_F(TiffcpExifChain, SelfLinkedExifIsSkipped)
{
    ASSERT_NO_FATAL_FAILURE(excWriteRawFixture(input, ExcRawKind::selfLink));
    ASSERT_NO_FATAL_FAILURE(excCheckNothingCopyable(input, output));
}

TEST_F(TiffcpExifChain, ZeroEntryExifIsSkipped)
{
    ASSERT_NO_FATAL_FAILURE(excWriteRawFixture(input, ExcRawKind::zeroEntry));
    ASSERT_NO_FATAL_FAILURE(excCheckNothingCopyable(input, output));
}

TEST_F(TiffcpExifChain, SubIfdChainCopyContinuesInTheChain)
{
    /* tiffcp -o into a SubIFD chain: the EXIF copy must restore the
     * input position by offset so that the copy continues in the SubIFD
     * chain, not in the main chain. */
    ASSERT_NO_FATAL_FAILURE(excWriteRawFixture(input, ExcRawKind::subChain));
    const ToolResult result =
        runTool(tifftest::toolPath("tiffcp"), {"-o", "400", input, output});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    ASSERT_EQ(directoryCount(output), 2);
    unsigned char pixel = 0;
    ASSERT_NO_FATAL_FAILURE(excReadPixel(output, 0, &pixel));
    EXPECT_EQ(pixel, 10) << "first SubIFD chain image was not copied";
    ASSERT_NO_FATAL_FAILURE(excReadPixel(output, 1, &pixel));
    EXPECT_EQ(pixel, 30) << "copy did not continue in the SubIFD chain";
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    uint64_t exifOffset = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &exifOffset), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), exifOffset), 1);
    const uint8_t *version = nullptr;
    ASSERT_EQ(TIFFGetField(tif.get(), EXIFTAG_EXIFVERSION, &version), 1);
    EXPECT_EQ(memcmp(version, "0231", 4), 0);
}

/* ------------------- more types, GPS and chaining -------------------- */

class TiffcpExifMore : public ::testing::Test
{
  protected:
    tifftest::ScratchFiles scratch;
    std::string input = scratch.add("tool_tiffcp_exifmore_in.tif");
    std::string output = scratch.add("tool_tiffcp_exifmore_out.tif");

    /* Write a 1x1 image whose directory has the given extra entries. */
    void writeFile(RawTiff &file, const std::vector<RawTiff::Entry> &extra)
    {
        const uint8_t pixel = 42;
        const uint64_t offset = file.addData(&pixel, 1);
        std::vector<RawTiff::Entry> fields{
            file.entryLong(TIFFTAG_IMAGEWIDTH, {1}),
            file.entryLong(TIFFTAG_IMAGELENGTH, {1}),
            file.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
            file.entryShort(TIFFTAG_SAMPLESPERPIXEL, {1}),
            file.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
            file.entryLong(TIFFTAG_STRIPOFFSETS,
                           {static_cast<uint32_t>(offset)}),
            file.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1}),
            file.entryLong(TIFFTAG_ROWSPERSTRIP, {1})};
        fields.insert(fields.end(), extra.begin(), extra.end());
        file.addIfd(std::move(fields));
        ASSERT_TRUE(tifftest::writeTextFile(
            input, std::string(file.bytes().begin(), file.bytes().end())));
    }

    /* Add a directory which is not in the chain of images. */
    static uint32_t addDirectory(RawTiff &file,
                                 const std::vector<RawTiff::Entry> &fields,
                                 uint64_t next = 0)
    {
        RawTiff::IfdOptions opts;
        opts.linkFromPrevious = false;
        opts.nextIfdOffset = next;
        return static_cast<uint32_t>(file.addIfd(fields, opts));
    }
};

/* One tag of each shape which the EXIF tags of libtiff have. */
TEST_F(TiffcpExifMore, EveryShapeOfTagIsCopied)
{
    RawTiff file(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    auto srational = [&file](uint16_t tag, int32_t n, uint32_t d)
    {
        auto entry = file.entryRational(tag, static_cast<uint32_t>(n), d);
        entry.type = TIFF_SRATIONAL;
        return entry;
    };
    /* Four rationals, little-endian as the file is. */
    const uint32_t terms[8] = {24, 1, 70, 1, 28, 10, 4, 1};
    std::vector<uint8_t> lens(sizeof(terms));
    for (size_t i = 0; i < lens.size(); i++)
    {
        lens[i] = static_cast<uint8_t>(terms[i / 4] >> (8 * (i % 4)));
    }
    const uint32_t exif = addDirectory(
        file,
        {RawTiff::entryRaw(EXIFTAG_FILESOURCE, TIFF_UNDEFINED, 1, {3}),
         RawTiff::entryRaw(EXIFTAG_USERCOMMENT, TIFF_UNDEFINED, 5,
                           {'a', 'b', 0, 'c', 'd'}),
         file.entryShort(EXIFTAG_SUBJECTAREA, {1, 2, 3}),
         file.entryShort(EXIFTAG_SUBJECTLOCATION, {7, 8}),
         RawTiff::entryRaw(EXIFTAG_LENSSPECIFICATION, TIFF_RATIONAL, 4, lens),
         file.entryAscii(EXIFTAG_LENSMODEL, "a lens"),
         file.entryLong(EXIFTAG_ISOSPEED, {6400}),
         srational(EXIFTAG_EXPOSUREBIASVALUE, -1, 2),
         file.entryRational(EXIFTAG_EXPOSURETIME, 1, 4)});
    ASSERT_NO_FATAL_FAILURE(
        writeFile(file, {file.entryLong(TIFFTAG_EXIFIFD, {exif})}));
    const ToolResult result = runTool("tiffcp", {input, output});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");

    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    uint64_t offset = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &offset), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), offset), 1);
    TIFF *t = tif.get();
    uint8_t source = 0;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_FILESOURCE, &source), 1);
    EXPECT_EQ(source, 3);
    uint16_t count = 0;
    const uint8_t *comment = nullptr;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_USERCOMMENT, &count, &comment), 1);
    ASSERT_EQ(count, 5);
    EXPECT_EQ(std::memcmp(comment, "ab\0cd", 5), 0);
    const uint16_t *area = nullptr;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_SUBJECTAREA, &count, &area), 1);
    ASSERT_EQ(count, 3);
    EXPECT_EQ(area[2], 3);
    const uint16_t *location = nullptr;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_SUBJECTLOCATION, &location), 1);
    EXPECT_EQ(location[1], 8);
    const float *specification = nullptr;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_LENSSPECIFICATION, &specification), 1);
    EXPECT_FLOAT_EQ(specification[1], 70.0F);
    EXPECT_FLOAT_EQ(specification[2], 2.8F);
    const char *model = nullptr;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_LENSMODEL, &model), 1);
    EXPECT_STREQ(model, "a lens");
    uint32_t speed = 0;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_ISOSPEED, &speed), 1);
    EXPECT_EQ(speed, 6400U);
    float value = 0;
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_EXPOSUREBIASVALUE, &value), 1);
    EXPECT_FLOAT_EQ(value, -0.5F);
    ASSERT_EQ(TIFFGetField(t, EXIFTAG_EXPOSURETIME, &value), 1);
    EXPECT_FLOAT_EQ(value, 0.25F);
}

/* Only the first directory of a chain of EXIF directories is copied. */
TEST_F(TiffcpExifMore, ChainedExifDirectoryIsNotFollowed)
{
    RawTiff file(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t second =
        addDirectory(file, {file.entryLong(EXIFTAG_ISOSPEED, {100})});
    const uint32_t first = addDirectory(
        file, {file.entryLong(EXIFTAG_PIXELXDIMENSION, {1})}, second);
    ASSERT_NO_FATAL_FAILURE(
        writeFile(file, {file.entryLong(TIFFTAG_EXIFIFD, {first})}));
    const ToolResult result = runTool("tiffcp", {input, output});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(TIFFNumberOfDirectories(tif.get()), 1U);
    uint64_t offset = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &offset), 1);
    ASSERT_EQ(TIFFReadEXIFDirectory(tif.get(), offset), 1);
    EXPECT_EQ(TIFFGetTagListCount(tif.get()), 1);
    EXPECT_EQ(TIFFGetTagListEntry(tif.get(), 0),
              static_cast<uint32_t>(EXIFTAG_PIXELXDIMENSION));
    EXPECT_EQ(TIFFLastDirectory(tif.get()), 1);
}

/* See issue #1323.  The GPS directory
 * is dropped without a diagnostic. */
TEST_F(TiffcpExifMore, GpsDirectoryIsDropped)
{
    RawTiff file(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
    const uint32_t gps = addDirectory(
        file,
        {RawTiff::entryRaw(GPSTAG_VERSIONID, TIFF_BYTE, 4, {2, 3, 0, 0})});
    ASSERT_NO_FATAL_FAILURE(
        writeFile(file, {file.entryLong(TIFFTAG_GPSIFD, {gps})}));
    const ToolResult result = runTool("tiffcp", {input, output});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_EQ(result.errors, "");
    Handle tif(TIFFOpen(output.c_str(), "r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    uint64_t offset = 0;
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_GPSIFD, &offset), 0);
    EXPECT_EQ(TIFFGetField(tif.get(), TIFFTAG_EXIFIFD, &offset), 0);
}

} // namespace
