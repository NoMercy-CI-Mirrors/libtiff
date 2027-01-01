/*
 * Shared fixtures for the in-process tests of the tiff2pdf modules
 * (test_tool_tiff2pdf_internals*.cpp), which link the tool_tiff2pdf
 * library.  Everything here is header-only; the program is one, and the
 * test files include it once each.
 */

#ifndef TIFF2PDF_INTERNALS_H
#define TIFF2PDF_INTERNALS_H

#ifdef _WIN32
/* tiffio.h can include windows.h, which is to define no min or max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff2pdf.h"
#include "tiff_test_support.h"
#include "tiffio.h"

namespace t2ptest
{

using tifftest::GlobalDiagnostics;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

inline bool contains(const std::string &text, const std::string &phrase)
{
    return text.find(phrase) != std::string::npos;
}

/* The number of times @p phrase occurs in @p text. */
inline size_t countOf(const std::string &text, const std::string &phrase)
{
    size_t n = 0;
    for (size_t at = text.find(phrase); at != std::string::npos;
         at = text.find(phrase, at + phrase.size()))
    {
        n++;
    }
    return n;
}

inline std::string asString(const std::vector<uint8_t> &bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

/* -------------------------------------------------------------------- */
/* Input images                                                          */

/* Byte @p i of the pattern of an image with the given seed. */
inline uint8_t patternByte(size_t i, unsigned seed)
{
    return static_cast<uint8_t>(
        (i * 37 + static_cast<size_t>(seed) * 11 + i / 7) & 0xff);
}

inline std::vector<uint8_t> patternBytes(size_t size, unsigned seed)
{
    std::vector<uint8_t> data(size);
    for (size_t i = 0; i < size; i++)
    {
        data[i] = patternByte(i, seed);
    }
    return data;
}

/* The layout of one input page.  A tile width of zero makes strips. */
struct Image
{
    uint32_t width = 16;
    uint32_t length = 8;
    uint16_t bps = 8;
    uint16_t spp = 1;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t compression = COMPRESSION_NONE;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint32_t rowsPerStrip = 0; /* 0: the whole image */
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
};

/* Write one directory of @p image to @p tif.  @p tags sets further tags
 * after the basic ones and before the data.  The data of each strip or tile
 * is pattern bytes seeded by its index, written with the codec of the image,
 * unless @p raw gives the bytes to store for each strile as they are. */
template <typename Tags>
void writePage(TIFF *tif, const Image &image, const Tags &tags,
               const std::vector<std::vector<uint8_t>> &raw = {})
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, image.bps), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, image.spp), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, image.planar), 1);
    if (image.tileWidth != 0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tileWidth), 1);
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tileLength), 1);
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP,
                               image.rowsPerStrip != 0 ? image.rowsPerStrip
                                                       : image.length),
                  1);
    }
    tags(tif);

    const bool tiled = image.tileWidth != 0;
    const uint32_t count =
        tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    for (uint32_t i = 0; i < count; i++)
    {
        if (!raw.empty())
        {
            ASSERT_LT(i, raw.size());
            std::vector<uint8_t> data = raw[i];
            const tmsize_t n = static_cast<tmsize_t>(data.size());
            ASSERT_EQ(tiled ? TIFFWriteRawTile(tif, i, data.data(), n)
                            : TIFFWriteRawStrip(tif, i, data.data(), n),
                      n);
        }
        else
        {
            tmsize_t size = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
            if (!tiled)
            {
                const uint32_t rows =
                    image.rowsPerStrip != 0 ? image.rowsPerStrip : image.length;
                const uint32_t perPlane =
                    TIFFNumberOfStrips(tif) /
                    (image.planar == PLANARCONFIG_SEPARATE ? image.spp : 1);
                const uint32_t done = (i % perPlane) * rows;
                size = TIFFVStripSize(tif, std::min(rows, image.length - done));
            }
            std::vector<uint8_t> data =
                patternBytes(static_cast<size_t>(size), i);
            ASSERT_EQ(tiled ? TIFFWriteEncodedTile(tif, i, data.data(), size)
                            : TIFFWriteEncodedStrip(tif, i, data.data(), size),
                      size);
        }
    }
    ASSERT_EQ(TIFFWriteDirectory(tif), 1);
}

inline void noTags(TIFF *) {}

/* An 8-bit palette image. */
inline Image palette()
{
    Image image;
    image.photometric = PHOTOMETRIC_PALETTE;
    return image;
}

/* Tags setting a 16-bit color map of @p bits bits: the high bytes of entry
 * i are i, 255 - i and i ^ 0x55. */
struct ColorMap
{
    int bits;

    void operator()(TIFF *tif) const
    {
        const size_t n = static_cast<size_t>(1) << bits;
        std::vector<uint16_t> map(3 * n);
        for (size_t i = 0; i < n; i++)
        {
            map[i] = static_cast<uint16_t>(257 * i);
            map[n + i] = static_cast<uint16_t>(257 * (255 - i));
            map[2 * n + i] = static_cast<uint16_t>(257 * (i ^ 0x55));
        }
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COLORMAP, map.data(),
                               map.data() + n, map.data() + 2 * n),
                  1);
    }
};

inline ColorMap colormap(int bits) { return ColorMap{bits}; }

/* -------------------------------------------------------------------- */
/* The PDF output                                                        */

/* The bytes of the stream of the object which starts at @p from: from the
 * line after "stream" to before "\nendstream". */
inline std::string streamAt(const std::string &pdf, size_t from)
{
    const size_t begin = pdf.find("stream\n", from);
    if (begin == std::string::npos)
    {
        ADD_FAILURE() << "no stream after offset " << from;
        return {};
    }
    const size_t end = pdf.find("\nendstream", begin + 7);
    if (end == std::string::npos)
    {
        ADD_FAILURE() << "no endstream after offset " << from;
        return {};
    }
    return pdf.substr(begin + 7, end - begin - 7);
}

/* The stream of the @p n th image XObject, counting from zero. */
inline std::string imageStream(const std::string &pdf, size_t n = 0)
{
    size_t at = pdf.find("/Subtype /Image");
    for (size_t i = 0; i < n && at != std::string::npos; i++)
    {
        at = pdf.find("/Subtype /Image", at + 1);
    }
    if (at == std::string::npos)
    {
        ADD_FAILURE() << "no image XObject " << n;
        return {};
    }
    return streamAt(pdf, at);
}

/* The offset which the cross-reference table gives each object, from
 * startxref; index 0 is the free entry.  Empty, with a failure, if the
 * table cannot be read. */
inline std::vector<size_t> xrefOffsets(const std::string &pdf)
{
    const size_t at = pdf.rfind("startxref\n");
    if (at == std::string::npos)
    {
        ADD_FAILURE() << "no startxref";
        return {};
    }
    const size_t table = std::strtoul(pdf.c_str() + at + 10, nullptr, 10);
    if (table >= pdf.size() || pdf.compare(table, 7, "xref\n0 ") != 0)
    {
        ADD_FAILURE() << "startxref " << table << " does not point at xref";
        return {};
    }
    char *end = nullptr;
    const unsigned long count = std::strtoul(pdf.c_str() + table + 7, &end, 10);
    const size_t first = static_cast<size_t>(end - pdf.c_str()) + 2; /* " \n" */
    std::vector<size_t> offsets(count);
    for (size_t i = 0; i < count; i++)
    {
        offsets[i] = std::strtoul(pdf.c_str() + first + 20 * i, nullptr, 10);
    }
    return offsets;
}

/* Check the whole file: the header, the cross-reference table pointing at
 * each object in turn, the trailer's size, and each indirect /Length equal
 * to the length of its stream. */
inline void expectValidPdf(const std::string &pdf)
{
    EXPECT_EQ(pdf.compare(0, 7, "%PDF-1."), 0);
    ASSERT_GE(pdf.size(), 7u);
    EXPECT_EQ(pdf.substr(pdf.size() - 7), "\n%%EOF\n");
    const std::vector<size_t> offsets = xrefOffsets(pdf);
    ASSERT_GT(offsets.size(), 1u);
    for (size_t i = 1; i < offsets.size(); i++)
    {
        const std::string start = std::to_string(i) + " 0 obj\n";
        ASSERT_LT(offsets[i], pdf.size()) << "object " << i;
        EXPECT_EQ(pdf.substr(offsets[i], start.size()), start)
            << "object " << i << " at " << offsets[i];
    }
    EXPECT_TRUE(
        contains(pdf, "/Size " + std::to_string(offsets.size()) + "\n"));
    size_t at = 0;
    while ((at = pdf.find("<< \n/Length ", at)) != std::string::npos)
    {
        char *end = nullptr;
        const unsigned long number =
            std::strtoul(pdf.c_str() + at + 12, &end, 10);
        if (std::strncmp(end, " 0 R", 4) == 0 && number < offsets.size())
        {
            const std::string start = std::to_string(number) + " 0 obj\n";
            const unsigned long length = std::strtoul(
                pdf.c_str() + offsets[number] + start.size(), nullptr, 10);
            EXPECT_EQ(length, streamAt(pdf, at).size())
                << "stream of object " << number;
        }
        at++;
    }
}

/* -------------------------------------------------------------------- */
/* Fixtures                                                              */

/* A context with the default settings, with the library's diagnostics
 * captured. */
class Tiff2PdfContext : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        t2p_ = t2p_init();
        ASSERT_NE(t2p_, nullptr);
    }

    void TearDown() override
    {
        t2p_free(t2p_);
        t2p_ = nullptr;
    }

    /* A new context in place of the current one. */
    virtual void renew() { renewContext(); }

    /* The context alone, without whatever a subclass opens for it. */
    void renewContext()
    {
        t2p_free(t2p_);
        t2p_ = t2p_init();
        ASSERT_NE(t2p_, nullptr);
        GlobalDiagnostics::errors().clear();
        GlobalDiagnostics::warnings().clear();
    }

    /* Give the context @p pages empty tile descriptions, as
     * t2p_read_tiff_init() does. */
    void allocatePages(uint16_t pages = 1)
    {
        const tmsize_t tiles = static_cast<tmsize_t>(sizeof(T2P_TILES)) * pages;
        const tmsize_t list = static_cast<tmsize_t>(sizeof(T2P_PAGE)) * pages;
        t2p_->tiff_tiles = static_cast<T2P_TILES *>(_TIFFmalloc(tiles));
        t2p_->tiff_pages = static_cast<T2P_PAGE *>(_TIFFmalloc(list));
        ASSERT_NE(t2p_->tiff_tiles, nullptr);
        ASSERT_NE(t2p_->tiff_pages, nullptr);
        std::memset(t2p_->tiff_tiles, 0, static_cast<size_t>(tiles));
        std::memset(t2p_->tiff_pages, 0, static_cast<size_t>(list));
        t2p_->tiff_pagecount = pages;
    }

    /* Give the first page @p count zeroed tiles. */
    void allocateTiles(ttile_t count)
    {
        const tmsize_t size = static_cast<tmsize_t>(sizeof(T2P_TILE)) *
                              static_cast<tmsize_t>(count);
        t2p_->tiff_tiles[0].tiles_tiles =
            static_cast<T2P_TILE *>(_TIFFmalloc(size));
        ASSERT_NE(t2p_->tiff_tiles[0].tiles_tiles, nullptr);
        std::memset(t2p_->tiff_tiles[0].tiles_tiles, 0,
                    static_cast<size_t>(size));
        t2p_->tiff_tiles[0].tiles_tilecount = count;
    }

    GlobalDiagnostics diag_;
    T2P *t2p_ = nullptr;
};

/* A context whose output handle is opened on the tool's own client
 * procedures over a temporary file, as main() does. */
class Tiff2PdfOutput : public Tiff2PdfContext
{
  protected:
    void SetUp() override
    {
        Tiff2PdfContext::SetUp();
        openOutput();
    }

    void TearDown() override
    {
        closeOutput();
        Tiff2PdfContext::TearDown();
    }

    /* Open a new output, with @p writeProc as the write procedure. */
    void openOutput(TIFFReadWriteProc writeProc = t2p_writeproc)
    {
        file_ = tifftest::openScratchFile();
        ASSERT_NE(file_, nullptr);
        t2p_->outputfile = file_;
        t2p_->outputname = "tiff2pdf-internals";
        t2p_->outputdisable = 1;
        t2p_->output =
            TIFFClientOpen(t2p_->outputname, "w", (thandle_t)t2p_, t2p_readproc,
                           writeProc, t2p_seekproc, t2p_closeproc, t2p_sizeproc,
                           t2p_mapproc, t2p_unmapproc);
        t2p_->outputdisable = 0;
        ASSERT_NE(t2p_->output, nullptr);
    }

    void closeOutput()
    {
        if (t2p_ != nullptr && t2p_->output != nullptr)
        {
            t2p_->outputdisable = 1;
            TIFFClose(t2p_->output);
            t2p_->output = nullptr;
        }
        if (file_ != nullptr)
        {
            std::fclose(file_);
            file_ = nullptr;
        }
        if (t2p_ != nullptr)
        {
            t2p_->outputfile = nullptr;
        }
    }

    /* A new context and output. */
    void renew() override
    {
        closeOutput();
        Tiff2PdfContext::renew();
        openOutput();
    }

    TIFF *out() { return t2p_->output; }

    /* Everything written to the output file so far. */
    std::string written()
    {
        EXPECT_EQ(std::fflush(file_), 0);
        EXPECT_EQ(std::fseek(file_, 0, SEEK_END), 0);
        const long size = std::ftell(file_);
        std::string bytes(static_cast<size_t>(size < 0 ? 0 : size), '\0');
        EXPECT_EQ(std::fseek(file_, 0, SEEK_SET), 0);
        if (!bytes.empty())
        {
            EXPECT_EQ(std::fread(bytes.data(), 1, bytes.size(), file_),
                      bytes.size());
        }
        EXPECT_EQ(std::fseek(file_, 0, SEEK_END), 0);
        return bytes;
    }

    FILE *file_ = nullptr;
};

/* An output, and an input built in memory. */
class Tiff2PdfConvert : public Tiff2PdfOutput
{
  protected:
    void TearDown() override
    {
        /* The context holds pointers into the input's directory. */
        closeOutput();
        closeInput();
        Tiff2PdfOutput::TearDown();
    }

    void closeInput()
    {
        if (in_ != nullptr)
        {
            TIFFClose(in_);
            in_ = nullptr;
        }
    }

    /* Make the input with @p build, which writes its directories to the
     * handle given, and open it for reading. */
    template <typename Build> void makeInput(const Build &build)
    {
        closeInput();
        TIFF *tif = source_.open("w");
        ASSERT_NE(tif, nullptr);
        build(tif);
        TIFFClose(tif);
        openInput();
    }

    /* A single-page input. */
    template <typename Tags>
    void makePage(const Image &image, const Tags &tags,
                  const std::vector<std::vector<uint8_t>> &raw = {})
    {
        makeInput([&](TIFF *tif) { writePage(tif, image, tags, raw); });
    }

    void makePage(const Image &image) { makePage(image, noTags); }

    void openInput()
    {
        in_ = source_.open("r");
        ASSERT_NE(in_, nullptr) << lastError();
    }

    /* Read the tags of the first page, as t2p_write_pdf() does. */
    void readPage()
    {
        t2p_read_tiff_init(t2p_, in_);
        ASSERT_EQ(t2p_->t2p_error, T2P_ERR_OK);
        t2p_->pdf_page = 0;
        t2p_read_tiff_data(t2p_, in_);
    }

    /* Convert the input, as main() does, and return the PDF. */
    std::string convert()
    {
        t2p_validate(t2p_);
        t2pSeekFile(out(), 0, SEEK_SET);
        result_ = t2p_write_pdf(t2p_, in_, out());
        return written();
    }

    /* Convert the input and check that the result is a whole PDF file of
     * the length returned. */
    std::string convertValid()
    {
        const std::string pdf = convert();
        EXPECT_EQ(t2p_->t2p_error, T2P_ERR_OK) << lastError();
        EXPECT_EQ(static_cast<size_t>(result_), pdf.size());
        expectValidPdf(pdf);
        return pdf;
    }

    static std::string lastError()
    {
        return GlobalDiagnostics::errors().empty()
                   ? std::string()
                   : GlobalDiagnostics::errors().back();
    }

    MemoryTiff source_;
    TIFF *in_ = nullptr;
    tsize_t result_ = 0;
};

} // namespace t2ptest

#endif /* TIFF2PDF_INTERNALS_H */
