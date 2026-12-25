/*
 * Black-box tests of the tiff2pdf command-line tool (tools/tiff2pdf.c),
 * run as a child process through tool_runner.h.
 *
 * The CLI and conversion tests check the command line, and that a
 * conversion prints no diagnostics, for single-page, multi-page and tiled
 * input.
 *
 * These tests replace:
 *  - tiff2pdf.sh / add_stdout_test(tiff2pdf)  -> Tiff2PdfSmoke, upgraded
 *    from exit-status-only to pinning the PDF header and trailer on the
 *    raw stdout bytes;
 *  - tiff2pdf-jpeg-passthrough.sh, Tiff2PdfJpegPassthroughTest.cmake and
 *    the test_tiff2pdf_jpeg helper program (merge request !811, issue
 *    #756)                                     -> Tiff2PdfJpegPassthrough.
 *
 * The passthrough checks are a faithful port of test_tiff2pdf_jpeg.c:
 * extract the DCTDecode stream from the PDF, validate its JPEG marker
 * structure against the strip layout of the input (single SOI/EOI, one
 * SOF, a DRI and sequentially numbered restart markers between strips,
 * at most one APP14 and exactly one for RGB), wrap it into a
 * single-strip JPEG TIFF, and require it to decode to the pixels of the
 * input — exactly, except within two rows of the strip boundaries of a
 * subsampled multi-strip image, where the decoder cannot interpolate
 * across strips and up to 64 of channel difference is allowed.
 */

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"
#include "tool_test_images.h"

using tifftest::DecodedImage;
using tifftest::decodeRGBA;
using tifftest::imagePath;
using tifftest::runTool;
using tifftest::runToolRaw;
using tifftest::ToolImage;
using tifftest::ToolResult;

namespace
{

/* GTEST_SKIP() only returns from the function it appears in, so the
 * guard must be a macro used directly in the test body. */
#define SKIP_WITHOUT_CODEC(compression, name)                                  \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << (name) << " support is not configured";            \
    } while (0)

std::string slurpFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/* Find the JPEG (DCTDecode) stream in a PDF (test_tiff2pdf_jpeg.c
 * find_jpeg_in_pdf). */
testing::AssertionResult findJpegInPdf(const std::string &pdf, size_t &start,
                                       size_t &length)
{
    size_t i = pdf.find("/DCTDecode");
    if (i == std::string::npos)
    {
        return testing::AssertionFailure() << "no /DCTDecode stream in PDF";
    }
    i = pdf.find("stream", i);
    if (i == std::string::npos)
    {
        return testing::AssertionFailure()
               << "no stream keyword after /DCTDecode";
    }
    i += 6;
    if (i < pdf.size() && pdf[i] == '\r')
    {
        i++;
    }
    if (i < pdf.size() && pdf[i] == '\n')
    {
        i++;
    }
    start = i;
    size_t end = pdf.find("endstream", i);
    if (end == std::string::npos)
    {
        return testing::AssertionFailure()
               << "no endstream keyword after stream";
    }
    while (end > start && (pdf[end - 1] == '\n' || pdf[end - 1] == '\r'))
    {
        end--;
    }
    if (end <= start)
    {
        return testing::AssertionFailure() << "empty JPEG stream in PDF";
    }
    length = end - start;
    return testing::AssertionSuccess();
}

/* Check the structure of a JPEG stream written by tiff2pdf for an image
 * with the given number of strips (test_tiff2pdf_jpeg.c
 * check_jpeg_structure). */
testing::AssertionResult checkJpegStructure(const unsigned char *d, size_t len,
                                            uint32_t strips, bool expectApp14)
{
    size_t i;
    unsigned int nsof = 0, ndri = 0, napp14 = 0, nrst = 0;
    bool haveEoi = false;

    if (len < 4 || d[0] != 0xff || d[1] != 0xd8)
    {
        return testing::AssertionFailure()
               << "JPEG stream does not start with SOI";
    }
    i = 2;
    /* marker segments up to the start of scan */
    while (!haveEoi)
    {
        if (i >= len || d[i] != 0xff)
        {
            return testing::AssertionFailure()
                   << "expected marker at offset " << i;
        }
        size_t j = i + 1;
        while (j < len && d[j] == 0xff)
        {
            j++;
        }
        if (j >= len)
        {
            return testing::AssertionFailure()
                   << "truncated marker at offset " << i;
        }
        const unsigned char marker = d[j];
        if (marker == 0xd8)
        {
            return testing::AssertionFailure()
                   << "duplicate SOI marker at offset " << i;
        }
        if (marker == 0xd9)
        {
            return testing::AssertionFailure()
                   << "EOI marker before start of scan";
        }
        if (marker >= 0xd0 && marker <= 0xd7)
        {
            return testing::AssertionFailure()
                   << "restart marker outside a scan";
        }
        if (j + 2 >= len)
        {
            return testing::AssertionFailure() << "truncated marker segment";
        }
        const size_t datalen = (static_cast<size_t>(d[j + 1]) << 8) | d[j + 2];
        if (datalen < 2 || j + 1 + datalen > len)
        {
            return testing::AssertionFailure() << "bad marker segment length";
        }
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 &&
            marker != 0xc8 && marker != 0xcc)
        {
            nsof++;
        }
        else if (marker == 0xdd)
        {
            if (datalen != 4)
            {
                return testing::AssertionFailure() << "bad DRI marker length";
            }
            const unsigned int interval =
                (static_cast<unsigned int>(d[j + 3]) << 8) | d[j + 4];
            if (strips > 1 && interval == 0)
            {
                return testing::AssertionFailure() << "zero restart interval";
            }
            ndri++;
        }
        else if (marker == 0xee)
        {
            napp14++;
        }
        i = j + 1 + datalen;
        if (marker == 0xda)
        {
            break; /* start of scan */
        }
    }
    /* entropy-coded data */
    while (i < len)
    {
        if (d[i] != 0xff)
        {
            i++;
            continue;
        }
        if (i + 1 >= len)
        {
            return testing::AssertionFailure() << "truncated marker in scan";
        }
        if (d[i + 1] == 0x00)
        {
            i += 2; /* stuffed 0xff data byte */
        }
        else if (d[i + 1] >= 0xd0 && d[i + 1] <= 0xd7)
        {
            if (static_cast<unsigned int>(d[i + 1] - 0xd0) != nrst % 8)
            {
                return testing::AssertionFailure()
                       << "restart marker out of sequence";
            }
            nrst++;
            i += 2;
        }
        else if (d[i + 1] == 0xd9)
        {
            haveEoi = true;
            i += 2;
            break;
        }
        else
        {
            return testing::AssertionFailure()
                   << "unexpected marker in scan: " << std::hex
                   << static_cast<int>(d[i + 1]);
        }
    }
    if (!haveEoi)
    {
        return testing::AssertionFailure() << "missing EOI marker";
    }
    if (i != len)
    {
        return testing::AssertionFailure() << "trailing data after EOI marker";
    }
    if (nsof != 1)
    {
        return testing::AssertionFailure()
               << nsof << " SOF markers instead of 1";
    }
    if (napp14 > 1 || (expectApp14 && napp14 != 1))
    {
        return testing::AssertionFailure() << napp14 << " APP14 markers";
    }
    if (strips > 1)
    {
        if (ndri != 1)
        {
            return testing::AssertionFailure()
                   << ndri << " DRI markers instead of 1";
        }
        if (nrst != strips - 1)
        {
            return testing::AssertionFailure()
                   << nrst << " restart markers instead of " << strips - 1;
        }
    }
    else if (nrst != 0)
    {
        return testing::AssertionFailure()
               << nrst << " restart markers in a single-strip image";
    }
    return testing::AssertionSuccess();
}

/* The layout of the tiffcp-produced input the checks depend on. */
struct StripLayout
{
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t bps = 0;
    uint16_t spp = 0;
    uint16_t photometric = 0;
    uint16_t planar = 0;
    uint32_t rowsPerStrip = 1;
    uint32_t strips = 0;
    uint16_t subsampling[2] = {1, 1};
};

bool readStripLayout(const std::string &path, StripLayout &layout)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return false;
    }
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &layout.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &layout.height);
    TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &layout.bps);
    TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &layout.spp);
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &layout.photometric);
    TIFFGetField(tif, TIFFTAG_PLANARCONFIG, &layout.planar);
    TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &layout.rowsPerStrip);
    if (layout.rowsPerStrip == 0 || layout.rowsPerStrip > layout.height)
    {
        layout.rowsPerStrip = layout.height;
    }
    layout.strips = TIFFNumberOfStrips(tif);
    if (layout.photometric == PHOTOMETRIC_YCBCR)
    {
        TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING,
                              &layout.subsampling[0], &layout.subsampling[1]);
    }
    TIFFClose(tif);
    return true;
}

/* Wrap the extracted JPEG stream into a single-strip TIFF with the
 * input's layout (test_tiff2pdf_jpeg.c check(), middle part). */
bool wrapJpegStream(const std::string &path, const StripLayout &layout,
                    const unsigned char *jpeg, size_t jpeglen)
{
    TIFF *tmp = TIFFOpen(path.c_str(), "w");
    if (tmp == nullptr)
    {
        return false;
    }
    TIFFSetField(tmp, TIFFTAG_IMAGEWIDTH, layout.width);
    TIFFSetField(tmp, TIFFTAG_IMAGELENGTH, layout.height);
    TIFFSetField(tmp, TIFFTAG_BITSPERSAMPLE, layout.bps);
    TIFFSetField(tmp, TIFFTAG_SAMPLESPERPIXEL, layout.spp);
    TIFFSetField(tmp, TIFFTAG_PHOTOMETRIC, layout.photometric);
    TIFFSetField(tmp, TIFFTAG_PLANARCONFIG, layout.planar);
    TIFFSetField(tmp, TIFFTAG_ROWSPERSTRIP, layout.height);
    TIFFSetField(tmp, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    if (layout.photometric == PHOTOMETRIC_YCBCR)
    {
        TIFFSetField(tmp, TIFFTAG_YCBCRSUBSAMPLING, layout.subsampling[0],
                     layout.subsampling[1]);
    }
    const bool written =
        TIFFWriteRawStrip(tmp, 0, const_cast<unsigned char *>(jpeg),
                          static_cast<tmsize_t>(jpeglen)) >= 0;
    TIFFClose(tmp);
    return written;
}

/* Compare the rewrapped stream's decode with the input's
 * (test_tiff2pdf_jpeg.c check(), final part): identical, except that
 * for a subsampled multi-strip image the decoder cannot interpolate
 * chroma across the strip boundaries it decoded separately, so within
 * two rows of a boundary up to 64 of difference is allowed. */
testing::AssertionResult decodesIdentically(const DecodedImage &expected,
                                            const DecodedImage &actual,
                                            const StripLayout &layout)
{
    if (expected.width != actual.width || expected.height != actual.height)
    {
        return testing::AssertionFailure() << "dimensions differ";
    }
    const bool boundaryTolerance =
        layout.photometric == PHOTOMETRIC_YCBCR && layout.strips > 1 &&
        (layout.subsampling[0] > 1 || layout.subsampling[1] > 1);
    const unsigned char *pe =
        reinterpret_cast<const unsigned char *>(expected.pixels.data());
    const unsigned char *pa =
        reinterpret_cast<const unsigned char *>(actual.pixels.data());
    const size_t bytes = expected.pixels.size() * 4;
    for (size_t off = 0; off < bytes; off++)
    {
        const int diff =
            std::abs(static_cast<int>(pe[off]) - static_cast<int>(pa[off]));
        if (diff == 0)
        {
            continue;
        }
        const uint32_t row = static_cast<uint32_t>(off / 4 / expected.width);
        const uint32_t dist = row % layout.rowsPerStrip;
        if (!boundaryTolerance || (dist >= 2 && dist < layout.rowsPerStrip - 2))
        {
            return testing::AssertionFailure()
                   << "JPEG stream decodes differently away from a strip "
                      "boundary (row "
                   << row << ")";
        }
        if (diff > 64)
        {
            return testing::AssertionFailure()
                   << "JPEG stream decodes too differently at a strip "
                      "boundary (row "
                   << row << ", difference " << diff << ")";
        }
    }
    return testing::AssertionSuccess();
}

/* One passthrough round trip: tiffcp re-encodes the image with the
 * given options, tiff2pdf wraps it, and the PDF's JPEG stream must be
 * structurally valid and decode to the input's pixels. */
void checkPassthrough(const char *name,
                      const std::vector<std::string> &tiffcpOptions,
                      const char *image)
{
    const std::string prefix = std::string("tool_tiff2pdf_") + name;
    const std::string tiffFile = prefix + ".tiff";
    const std::string pdfFile = prefix + ".pdf";
    const std::string wrappedFile = prefix + "-wrapped.tiff";

    std::vector<std::string> cpArgs = tiffcpOptions;
    cpArgs.push_back(imagePath(image));
    cpArgs.push_back(tiffFile);
    ToolResult cp = runTool("tiffcp", cpArgs);
    ASSERT_EQ(cp.exitCode, 0) << "tiffcp failed; stderr:\n" << cp.errors;

    ToolResult pdf = runTool("tiff2pdf", {"-o", pdfFile, tiffFile});
    ASSERT_EQ(pdf.exitCode, 0) << "tiff2pdf failed; stderr:\n" << pdf.errors;

    const std::string pdfBytes = slurpFile(pdfFile);
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdfBytes, start, length));
    const unsigned char *jpeg =
        reinterpret_cast<const unsigned char *>(pdfBytes.data()) + start;

    StripLayout layout;
    ASSERT_TRUE(readStripLayout(tiffFile, layout));
    EXPECT_TRUE(checkJpegStructure(jpeg, length, layout.strips,
                                   layout.photometric == PHOTOMETRIC_RGB));

    ASSERT_TRUE(wrapJpegStream(wrappedFile, layout, jpeg, length));
    std::string error;
    std::optional<DecodedImage> expected = decodeRGBA(tiffFile, 0, &error);
    ASSERT_TRUE(expected.has_value()) << tiffFile << ": " << error;
    std::optional<DecodedImage> actual = decodeRGBA(wrappedFile, 0, &error);
    ASSERT_TRUE(actual.has_value()) << wrappedFile << ": " << error;
    EXPECT_TRUE(decodesIdentically(*expected, *actual, layout));

    (void)std::remove(tiffFile.c_str());
    (void)std::remove(pdfFile.c_str());
    (void)std::remove(wrappedFile.c_str());
}

/* ------------------------------ smoke ------------------------------- */

TEST(Tiff2PdfSmoke, StdoutIsAPdfDocument)
{
    /* The old tiff2pdf.sh ran the tool with stdout redirected to a file
     * and checked only the exit status; pin the PDF header and trailer
     * on the raw bytes (runToolRaw: no CRLF folding on Windows). */
    ToolResult result =
        runToolRaw("tiff2pdf", {imagePath("miniswhite-1c-1b.tiff")});
    ASSERT_EQ(result.exitCode, 0) << "tiff2pdf failed; stderr:\n"
                                  << result.errors;
    EXPECT_EQ(result.output.rfind("%PDF-", 0), 0u)
        << "stdout does not start with a PDF header";
    EXPECT_NE(result.output.find("%%EOF"), std::string::npos)
        << "stdout has no PDF trailer";
}

/* -------------------------- JPEG passthrough ------------------------- */

TEST(Tiff2PdfJpegPassthrough, YcbcrSingleStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkPassthrough("ycbcr_single", {"-c", "jpeg", "-r", "256"},
                     "rgb-3c-8b.tiff");
}

TEST(Tiff2PdfJpegPassthrough, YcbcrMultiStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkPassthrough("ycbcr_multi", {"-c", "jpeg", "-r", "16"},
                     "rgb-3c-8b.tiff");
}

TEST(Tiff2PdfJpegPassthrough, RgbMultiStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkPassthrough("rgb_multi", {"-c", "jpeg:r", "-r", "16"},
                     "rgb-3c-8b.tiff");
}

TEST(Tiff2PdfJpegPassthrough, GreyMultiStrip)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkPassthrough("gray_multi", {"-c", "jpeg", "-r", "8"},
                     "minisblack-1c-8b.tiff");
}

TEST(Tiff2PdfJpegPassthrough, DegenerateStripDoesNotCrash)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");

    /* A JPEG strip whose SOS segment is the last thing in the strip and
     * whose final two header bytes are 0xff 0xd9, so that a naive search
     * for a trailing EOI marker finds the end of the SOS header instead;
     * tiff2pdf used to compute a negative remainder from it (issue
     * #756). */
    static const unsigned char strip[] = {
        0xff, 0xd8,             /* SOI */
        0xff, 0xda, 0x00, 0x08, /* SOS, length 8 */
        0x01, 0x01, 0x00,       /* Ns=1, Cs=1, Td/Ta=0 */
        0x00, 0xff, 0xd9};      /* Ss=0, Se=0xff, Ah/Al=0xd9 */

    const std::string tiffFile = "tool_tiff2pdf_degenerate.tiff";
    const std::string pdfFile = "tool_tiff2pdf_degenerate.pdf";
    TIFF *t = TIFFOpen(tiffFile.c_str(), "w");
    ASSERT_NE(t, nullptr);
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, 8);
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, 8);
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 8);
    TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    ASSERT_GE(TIFFWriteRawStrip(t, 0, const_cast<unsigned char *>(strip),
                                sizeof(strip)),
              0);
    TIFFClose(t);

    /* The script accepted exit status 0 or 1, but never a crash.  On
     * Windows a crash surfaces as a negative exit code (no signalled
     * flag), and -1 is the runner's could-not-run sentinel, so the code
     * must be exactly 0 or 1. */
    ToolResult result = runTool("tiff2pdf", {"-o", pdfFile, tiffFile});
    EXPECT_FALSE(result.signalled) << "tiff2pdf crashed; stderr:\n"
                                   << result.errors;
    EXPECT_GE(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_LE(result.exitCode, 1) << "stderr:\n" << result.errors;

    (void)std::remove(tiffFile.c_str());
    (void)std::remove(pdfFile.c_str());
}

/* --------------------------- YCbCr to RGB ---------------------------- */

/* The byte offsets of the data of the image XObject streams in @p pdf, in
 * the order tiff2pdf writes them: one per tile, or one for an untiled
 * page. */
std::vector<size_t> imageStreamOffsets(const std::string &pdf)
{
    std::vector<size_t> offsets;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        size_t i = pdf.find("stream", at);
        if (i == std::string::npos)
        {
            break;
        }
        i += 6;
        if (i < pdf.size() && pdf[i] == '\r')
        {
            i++;
        }
        if (i < pdf.size() && pdf[i] == '\n')
        {
            i++;
        }
        offsets.push_back(i);
    }
    return offsets;
}

/* The data of the image XObject streams in @p pdf, as imageStreamOffsets()
 * finds them, each up to its endstream keyword (so possibly with the end
 * of line that precedes it). */
std::vector<std::string> imageStreams(const std::string &pdf)
{
    std::vector<std::string> streams;
    for (const size_t offset : imageStreamOffsets(pdf))
    {
        const size_t end = pdf.find("endstream", offset);
        if (end == std::string::npos)
        {
            break;
        }
        streams.push_back(pdf.substr(offset, end - offset));
    }
    return streams;
}

/* Check that the image data @p tiles hold the RGB of @p expected, cut into
 * tiles of @p tileWidth by @p tileLength (the image size for an untiled
 * image), each tile cropped at the right and bottom edges of the image. */
testing::AssertionResult rgbTilesMatch(const std::vector<std::string> &tiles,
                                       const DecodedImage &expected,
                                       uint32_t tileWidth, uint32_t tileLength)
{
    const uint32_t across = (expected.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected.height + tileLength - 1) / tileLength;
    if (tiles.size() != static_cast<size_t>(across) * down)
    {
        return testing::AssertionFailure()
               << tiles.size() << " image streams instead of "
               << static_cast<size_t>(across) * down;
    }
    for (size_t t = 0; t < tiles.size(); t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected.width - x0);
        const uint32_t h = std::min(tileLength, expected.height - y0);
        if (tiles[t].size() < static_cast<size_t>(w) * h * 3)
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " holds " << tiles[t].size()
                   << " bytes instead of " << static_cast<size_t>(w) * h * 3;
        }
        const auto *bytes =
            reinterpret_cast<const unsigned char *>(tiles[t].data());
        for (uint32_t y = 0; y < h; y++)
        {
            for (uint32_t x = 0; x < w; x++)
            {
                const uint32_t p =
                    expected
                        .pixels[static_cast<size_t>(y0 + y) * expected.width +
                                x0 + x];
                const unsigned char *d =
                    bytes + (static_cast<size_t>(y) * w + x) * 3;
                if (d[0] != TIFFGetR(p) || d[1] != TIFFGetG(p) ||
                    d[2] != TIFFGetB(p))
                {
                    return testing::AssertionFailure()
                           << "pixel (" << x0 + x << ", " << y0 + y
                           << ") differs from the RGBA rendering";
                }
            }
        }
    }
    return testing::AssertionSuccess();
}

/* Check that the uncompressed DeviceRGB image streams of a one-page PDF
 * hold the RGB of @p expected, as rgbTilesMatch() describes. */
testing::AssertionResult rgbStreamsMatch(const std::string &pdf,
                                         const DecodedImage &expected,
                                         uint32_t tileWidth,
                                         uint32_t tileLength)
{
    if (!tifftest::contains(pdf, "/DeviceRGB"))
    {
        return testing::AssertionFailure() << "no /DeviceRGB colour space";
    }
    return rgbTilesMatch(imageStreams(pdf), expected, tileWidth, tileLength);
}

/* Convert @p source with tiff2pdf and @p options into the PDF @p pdfFile,
 * and check that the uncompressed RGB it holds is the RGBA rendering of
 * @p expectedSource (by default the source itself), tiled as the source
 * is.  The RGBA rendering is in top-left order, which is the file order
 * of an image with orientation 1: for a source with another orientation,
 * pass an orientation-1 copy of it, as the PDF holds the file order. */
void checkRgbConversion(const std::string &source, const std::string &pdfFile,
                        const std::vector<std::string> &options,
                        const std::string &expectedSource = std::string())
{
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    if (TIFFIsTiled(tif))
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    }
    else
    {
        TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &tileLength);
    }
    TIFFClose(tif);
    ASSERT_NE(tileWidth, 0u);
    ASSERT_NE(tileLength, 0u);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);

    const std::string pdf = slurpFile(pdfFile);
    EXPECT_EQ(pdf.rfind("%PDF-", 0), 0u);
    EXPECT_FALSE(tifftest::contains(pdf, "/DCTDecode"));
    const std::string &reference =
        expectedSource.empty() ? source : expectedSource;
    std::string error;
    const std::optional<DecodedImage> expected =
        decodeRGBA(reference, 0, &error);
    ASSERT_TRUE(expected.has_value()) << reference << ": " << error;
    EXPECT_TRUE(rgbStreamsMatch(pdf, *expected, tileWidth, tileLength));
}

/* Overwrite the first 16 bytes of strip or tile @p index of the TIFF file
 * at @p path with zeros, so that a JPEG strip or tile loses its SOI marker
 * and no longer decodes. */
testing::AssertionResult corruptStrile(const std::string &path, uint32_t index)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    const uint64_t offset = TIFFGetStrileOffset(tif, index);
    const uint64_t length = TIFFGetStrileByteCount(tif, index);
    TIFFClose(tif);
    if (offset == 0 || length < 16)
    {
        return testing::AssertionFailure()
               << path << " has no strip or tile " << index;
    }
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    file.seekp(static_cast<std::streamoff>(offset));
    const std::string zeros(16, '\0');
    file.write(zeros.data(), static_cast<std::streamsize>(zeros.size()));
    if (!file.good())
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* A subsampled YCbCr image whose length is not a multiple of the vertical
 * subsampling ends in a fractional block row.  tiff2pdf decoded the
 * strips into a buffer sized for whole rows before converting the image
 * with the RGBA interface, and that failed (#1146). */
TEST(Tiff2PdfYcbcrToRgb, OddLengthSubsampledStripsConvert)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_odd.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_odd.pdf");
    /* 157x151, YCbCr subsampled 2x2 */
    const ToolResult cp = runTool(
        "tiffcp", {"-c", "jpeg", "-r", "16", imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    checkRgbConversion(in, out, {"-n"});
}

/* Tiled YCbCr images were refused with "No support for YCbCr to RGB in
 * tile" (#1146).  The right and bottom tiles are partial. */
TEST(Tiff2PdfYcbcrToRgb, TiledImageConverts)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_tiled.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_tiled.pdf");
    /* 157x151 in 64x64 tiles, YCbCr subsampled 2x2 */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    checkRgbConversion(in, out, {"-n"});
}

/* A YCbCr tile that does not decode fails the conversion. */
TEST(Tiff2PdfYcbcrToRgb, UndecodableTileFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_badtile.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_badtile.pdf");
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    ASSERT_TRUE(corruptStrile(in, 4));

    const ToolResult result = runTool("tiff2pdf", {"-n", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "tiff2pdf:"))
        << result.errors;
}

/* A YCbCr strip that does not decode still fails the conversion, rather
 * than leaving a hole in the image. */
TEST(Tiff2PdfYcbcrToRgb, UndecodableStripFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_bad.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_bad.pdf");
    const ToolResult cp = runTool(
        "tiffcp", {"-c", "jpeg", "-r", "16", imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    ASSERT_TRUE(corruptStrile(in, 1));

    const ToolResult result = runTool("tiff2pdf", {"-n", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "tiff2pdf:"))
        << result.errors;
}

/* ---------------------------- orientation ---------------------------- */

/* The image placements of the uncompressed page content streams of
 * @p pdf, in order: the "q ... cm /Im... Do Q" lines, each giving the
 * transformation that places an image or a tile on the page. */
std::vector<std::string> pagePlacements(const std::string &pdf)
{
    static const std::string kDo = " Do Q";
    std::vector<std::string> placements;
    for (size_t at = pdf.find("\nq "); at != std::string::npos;
         at = pdf.find("\nq ", at + 1))
    {
        const size_t end = pdf.find('\n', at + 1);
        if (end == std::string::npos)
        {
            break;
        }
        const std::string line = pdf.substr(at + 1, end - at - 1);
        if (tifftest::contains(line, " cm /Im") && line.size() > kDo.size() &&
            line.compare(line.size() - kDo.size(), kDo.size(), kDo) == 0)
        {
            placements.push_back(line);
        }
    }
    return placements;
}

/* Write an uncompressed RGB image of @p width by @p length with
 * Orientation @p orientation, in tiles of @p tileWidth by @p tileLength,
 * or in one strip if @p tileWidth is 0.  Its pixels do not matter: it is
 * a control whose placement on the page tiff2pdf is known to get right. */
testing::AssertionResult
writeRgbControl(const std::string &path, uint32_t width, uint32_t length,
                uint32_t tileWidth, uint32_t tileLength, uint16_t orientation)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tif, TIFFTAG_ORIENTATION, orientation);
    bool written = true;
    if (tileWidth != 0)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, tileWidth);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, tileLength);
        std::vector<unsigned char> tile(static_cast<size_t>(TIFFTileSize(tif)));
        for (uint32_t t = 0; t < TIFFNumberOfTiles(tif); t++)
        {
            written = written && TIFFWriteEncodedTile(
                                     tif, t, tile.data(),
                                     static_cast<tmsize_t>(tile.size())) >= 0;
        }
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, length);
        std::vector<unsigned char> strip(
            static_cast<size_t>(TIFFStripSize(tif)));
        written =
            TIFFWriteEncodedStrip(tif, 0, strip.data(),
                                  static_cast<tmsize_t>(strip.size())) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* Check that tiff2pdf placed the image @p source on the page of the PDF
 * @p pdfFile as it places an RGB image of the same size, tiling and
 * orientation, so that the orientation is applied once, by the page.
 * @p prefix names the scratch files. */
void checkPlacedLikeRgb(tifftest::ScratchFiles &scratch,
                        const std::string &source, const std::string &pdfFile,
                        const std::string &prefix)
{
    uint32_t width = 0;
    uint32_t length = 0;
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    if (TIFFIsTiled(tif))
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    }
    TIFFGetFieldDefaulted(tif, TIFFTAG_ORIENTATION, &orientation);
    TIFFClose(tif);

    const std::string control = scratch.add(prefix + "-control.tiff");
    const std::string controlPdf = scratch.add(prefix + "-control.pdf");
    ASSERT_TRUE(writeRgbControl(control, width, length, tileWidth, tileLength,
                                orientation));
    const ToolResult result = runTool("tiff2pdf", {"-o", controlPdf, control});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::vector<std::string> expected =
        pagePlacements(slurpFile(controlPdf));
    ASSERT_FALSE(expected.empty()) << "no image placements in the control";
    EXPECT_EQ(pagePlacements(slurpFile(pdfFile)), expected);
}

std::string orientationTestName(const testing::TestParamInfo<uint16_t> &info)
{
    return "Orientation" + std::to_string(info.param);
}

/* JPEG YCbCr data of rgb-3c-8b.tiff, written by tiffcp with
 * @p cpOptions and given Orientation @p orientation, is converted to RGB
 * with -n.  The PDF must hold the data in file order, which is the RGBA
 * rendering of an orientation-1 copy, and place it on the page like RGB
 * data: the page applies the orientation, so the conversion must not
 * apply it as well (#1198). */
void checkOrientedYcbcr(const std::string &layout,
                        const std::vector<std::string> &cpOptions,
                        uint16_t orientation)
{
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_orient_" + layout + "_" + std::to_string(orientation);
    const std::string topLeft = scratch.add(prefix + "_o1.tiff");
    const std::string oriented = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    for (const std::string &file : {topLeft, oriented})
    {
        std::vector<std::string> args = cpOptions;
        args.push_back(imagePath("rgb-3c-8b.tiff"));
        args.push_back(file);
        const ToolResult cp = runTool("tiffcp", args);
        ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    }
    const ToolResult set =
        runTool("tiffset",
                {"-s", "Orientation", std::to_string(orientation), oriented});
    ASSERT_EQ(set.exitCode, 0) << set.errors;

    checkRgbConversion(oriented, out, {"-n"}, topLeft);
    checkPlacedLikeRgb(scratch, oriented, out, prefix);
}

class Tiff2PdfYcbcrOrientation : public testing::TestWithParam<uint16_t>
{
};

/* Untiled YCbCr images were converted with the RGBA interface in top-left
 * order, and the page then applied the orientation again: mirrored or
 * upside down for 2-4 and 6-8.  5 was right only by accident, since the
 * RGBA interface cannot transpose. */
TEST_P(Tiff2PdfYcbcrOrientation, UntiledStreamIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkOrientedYcbcr("strips", {"-c", "jpeg", "-r", "16"}, GetParam());
}

/* Tiled YCbCr images are converted in file order. */
TEST_P(Tiff2PdfYcbcrOrientation, TiledStreamIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    checkOrientedYcbcr("tiles", {"-c", "jpeg", "-t", "-w", "64", "-l", "64"},
                       GetParam());
}

INSTANTIATE_TEST_SUITE_P(Orientations, Tiff2PdfYcbcrOrientation,
                         testing::Values<uint16_t>(2, 3, 4, 5, 6, 7, 8),
                         orientationTestName);

/* ------------------------ Deflate pass-through ------------------------ */

/* A YCbCr image written by writePackedYcbcr(). */
struct PackedYcbcr
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint32_t tile; /* square tile size, or 0 for one strip */
    uint16_t hs;   /* horizontal subsampling */
    uint16_t vs;   /* vertical subsampling */
    uint16_t compression;
};

/* Name the image in the failure messages of the parameterised tests. */
void PrintTo(const PackedYcbcr &image, std::ostream *os) { *os << image.name; }

/* The samples writePackedYcbcr() writes. */
enum class YcbcrPattern
{
    /* Samples that vary with the position in the strip or tile and between
     * strips or tiles, with no relation between neighbours. */
    Noise,
    /* A gradient over the image, Y = 32+5x+3y, Cb = 100+3x-y and
     * Cr = 150-2x+2y, clamped to 16-240, with the chroma of each block
     * taken at its top-left pixel.  JPEG compresses it with little loss. */
    Smooth,
    /* Y = 80 and Cb = Cr = 128 everywhere. */
    Flat,
    /* Y alternating 15 and 235 between neighbouring pixels, with Cb = 220
     * and Cr = 230: colours outside the RGB gamut, which the RGB
     * conversion clips. */
    Saturated
};

/* The ReferenceBlackWhite writePackedYcbcr() can set: luma 64-196, so that
 * the RGB differs clearly from that of the default 0-255. */
constexpr float kReferenceBlackWhite[6] = {64.0F,  196.0F, 128.0F,
                                           255.0F, 128.0F, 255.0F};

/* Write an 8-bit contiguous YCbCr image with the geometry and compression
 * of @p image, the ReferenceBlackWhite kReferenceBlackWhite if
 * @p referenceBlackWhite is set, and the YCbCrCoefficients @p coefficients
 * if not null.  A stripped image has @p rowsPerStrip rows per strip, or
 * one strip if that is 0 or at least the image length.  JPEG compression
 * uses the JPEGTABLESMODE @p jpegTablesMode if it is not negative.  Each
 * strip or tile holds packed blocks of hs * vs luma and two chroma samples,
 * filled as @p pattern describes.  The luma of the noise stays within
 * 16-235 and its chroma away from the extremes, so that little of the RGB
 * is clipped. */
testing::AssertionResult
writePackedYcbcr(const std::string &path, const PackedYcbcr &image,
                 YcbcrPattern pattern = YcbcrPattern::Noise,
                 bool referenceBlackWhite = false,
                 const float *coefficients = nullptr, uint32_t rowsPerStrip = 0,
                 int jpegTablesMode = -1)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, image.hs, image.vs);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression);
    if (referenceBlackWhite)
    {
        TIFFSetField(tif, TIFFTAG_REFERENCEBLACKWHITE, kReferenceBlackWhite);
    }
    if (coefficients != nullptr)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRCOEFFICIENTS, coefficients);
    }
    if (jpegTablesMode >= 0)
    {
        TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, jpegTablesMode);
    }
    const uint32_t rps = rowsPerStrip != 0 && rowsPerStrip < image.length
                             ? rowsPerStrip
                             : image.length;
    const bool tiled = image.tile != 0;
    if (tiled)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tile);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tile);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rps);
    }
    const tmsize_t size = tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
    const uint32_t count =
        tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    const size_t luma = static_cast<size_t>(image.hs) * image.vs;
    /* the blocks in a row of a strip or tile, and the tiles in a row */
    const uint32_t blocksAcross =
        ((tiled ? image.tile : image.width) + image.hs - 1) / image.hs;
    const uint32_t tilesAcross =
        tiled ? (image.width + image.tile - 1) / image.tile : 1;
    const auto clamp = [](int value)
    { return static_cast<unsigned char>(std::clamp(value, 16, 240)); };
    std::vector<unsigned char> data(static_cast<size_t>(size));
    bool written = size > 0;
    for (uint32_t s = 0; written && s < count; s++)
    {
        const size_t strile = s;
        /* the image position of the top-left pixel of the strip or tile */
        const int ox =
            tiled ? static_cast<int>((s % tilesAcross) * image.tile) : 0;
        const int oy = tiled ? static_cast<int>((s / tilesAcross) * image.tile)
                             : static_cast<int>(s * rps);
        for (size_t i = 0; i < data.size(); i++)
        {
            const size_t block = i / (luma + 2);
            const size_t sample = i % (luma + 2);
            const int x =
                ox + static_cast<int>((block % blocksAcross) * image.hs);
            const int y =
                oy + static_cast<int>((block / blocksAcross) * image.vs);
            switch (pattern)
            {
                case YcbcrPattern::Noise:
                    data[i] = static_cast<unsigned char>(
                        sample < luma ? 16 + (strile * 37 + i * 7) % 220
                                      : 64 + (strile * 11 + i * 5) % 128);
                    break;
                case YcbcrPattern::Smooth:
                    if (sample < luma)
                    {
                        const int px = x + static_cast<int>(sample % image.hs);
                        const int py = y + static_cast<int>(sample / image.hs);
                        data[i] = clamp(32 + 5 * px + 3 * py);
                    }
                    else
                    {
                        data[i] = clamp(sample == luma ? 100 + 3 * x - y
                                                       : 150 - 2 * x + 2 * y);
                    }
                    break;
                case YcbcrPattern::Flat:
                    data[i] = sample < luma ? 80 : 128;
                    break;
                case YcbcrPattern::Saturated:
                    if (sample < luma)
                    {
                        const size_t px = sample % image.hs;
                        const size_t py = sample / image.hs;
                        data[i] = ((px + py) & 1) != 0 ? 235 : 15;
                    }
                    else
                    {
                        data[i] = sample == luma ? 220 : 230;
                    }
                    break;
            }
        }
        const uint32_t rows = tiled ? 0 : std::min(rps, image.length - s * rps);
        written =
            (tiled ? TIFFWriteEncodedTile(tif, s, data.data(), size)
                   : TIFFWriteEncodedStrip(tif, s, data.data(),
                                           TIFFVStripSize(tif, rows))) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

class Tiff2PdfDeflateYcbcr : public testing::TestWithParam<PackedYcbcr>
{
};

/* tiff2pdf passed tiled and single-strip Deflate data through into image
 * streams declared as RGB, also for YCbCr images, whose data is packed,
 * possibly subsampled YCbCr (#1199).  Such images are converted to RGB
 * like those of the other codecs, which are never passed through: the
 * default output is then uncompressed. */
TEST_P(Tiff2PdfDeflateYcbcr, DefaultOutputIsTheRgbaRendering)
{
    const PackedYcbcr &image = GetParam();
    if (!TIFFIsCODECConfigured(image.compression))
    {
        GTEST_SKIP() << "compression " << image.compression
                     << " is not configured";
    }
    tifftest::ScratchFiles scratch;
    const std::string prefix = std::string("tool_tiff2pdf_ycbcr_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image));
    checkRgbConversion(in, out, {});
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/FlateDecode"));
}

/* With -j, a YCbCr image is re-encoded as JPEG, and its Deflate data must
 * not be passed through either: it was, into a FlateDecode stream declared
 * as RGB (#1199).  This image needs no conversion, so it is re-encoded from
 * its YCbCr samples, which DCTDecode converts by default; the RGB
 * conversion, whose stream carries /ColorTransform 1, is for the images
 * that need it (#1213). */
TEST(Tiff2PdfDeflateYcbcrJpeg, StripIsReencodedAsJpeg)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_zip_j.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_zip_j.pdf");
    const PackedYcbcr image = {"StripSubsampledJpeg",    24, 20, 0, 2, 2,
                               COMPRESSION_ADOBE_DEFLATE};
    ASSERT_TRUE(writePackedYcbcr(in, image));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, "/FlateDecode"));
    EXPECT_FALSE(tifftest::contains(pdf, "/ColorTransform"));
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    EXPECT_TRUE(checkJpegStructure(
        reinterpret_cast<const unsigned char *>(pdf.data()) + start, length, 1,
        false));
}

constexpr PackedYcbcr kPackedYcbcrImages[] = {
    /* one full and three partial tiles (the review case of !1200) */
    {"TiledMixedFullAndPartial", 25, 21, 16, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    /* full tiles only: passed through on master as well */
    {"TiledAllFull", 32, 32, 16, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    {"TiledMixed21", 25, 21, 16, 2, 1, COMPRESSION_ADOBE_DEFLATE},
    /* the right size, but YCbCr */
    {"TiledNotSubsampled", 25, 21, 16, 1, 1, COMPRESSION_ADOBE_DEFLATE},
    {"StripSubsampled", 24, 20, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    /* a fractional block row at the bottom */
    {"StripOddSubsampled", 25, 21, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    {"StripNotSubsampled", 25, 21, 0, 1, 1, COMPRESSION_ADOBE_DEFLATE},
    /* the other Deflate tag value */
    {"DeflateTiledMixedFullAndPartial", 25, 21, 16, 2, 2, COMPRESSION_DEFLATE},
    /* codecs that are never passed through take the same conversion */
    {"LzwTiledMixedFullAndPartial", 25, 21, 16, 2, 2, COMPRESSION_LZW},
    {"PackBitsTiledMixedFullAndPartial", 25, 21, 16, 2, 2,
     COMPRESSION_PACKBITS},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfDeflateYcbcr,
                         testing::ValuesIn(kPackedYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* Inflate the zlib stream @p data, which must hold at least @p size bytes,
 * by reading it back as the one strip of a Deflate TIFF written to
 * @p path: the unit tests do not link zlib themselves. */
std::optional<std::string> inflatePdfStream(const std::string &path,
                                            const std::string &data,
                                            uint32_t size)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, size);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE);
    std::string raw = data;
    const bool written =
        TIFFWriteRawStrip(tif, 0, raw.data(),
                          static_cast<tmsize_t>(raw.size())) >= 0;
    TIFFClose(tif);
    if (!written)
    {
        return std::nullopt;
    }
    tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    std::string inflated(size, '\0');
    const tmsize_t read = TIFFReadEncodedStrip(tif, 0, inflated.data(),
                                               static_cast<tmsize_t>(size));
    TIFFClose(tif);
    if (read != static_cast<tmsize_t>(size))
    {
        return std::nullopt;
    }
    return inflated;
}

/* With -z, the converted tiles are Deflate-compressed by tiff2pdf, and
 * each must inflate to the RGB of its part of the image. */
TEST(Tiff2PdfDeflateYcbcrZip, CompressedOutputInflatesToTheRgbaRendering)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    const PackedYcbcr &image = kPackedYcbcrImages[0];
    const uint32_t tile = image.tile;
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_zip.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_zip.pdf");
    const std::string wrapper = scratch.add("tool_tiff2pdf_ycbcr_zip-w.tiff");
    ASSERT_TRUE(writePackedYcbcr(in, image));
    const ToolResult result = runTool("tiff2pdf", {"-z", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    const std::vector<std::string> streams = imageStreams(pdf);
    const uint32_t across = (image.width + tile - 1) / tile;
    std::vector<std::string> tiles;
    for (size_t t = 0; t < streams.size(); t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tile;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tile;
        const uint32_t size = std::min(tile, image.width - x0) *
                              std::min(tile, image.length - y0) * 3;
        const std::optional<std::string> inflated =
            inflatePdfStream(wrapper, streams[t], size);
        ASSERT_TRUE(inflated.has_value())
            << "image stream " << t << " does not inflate to " << size
            << " bytes";
        tiles.push_back(*inflated);
    }
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    EXPECT_TRUE(rgbTilesMatch(tiles, *expected, tile, tile));
}

/* Read the raw data of strip or tile @p index of @p path. */
std::string readRawStrile(const std::string &path, uint32_t index)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::string();
    }
    std::string raw(static_cast<size_t>(TIFFGetStrileByteCount(tif, index)),
                    '\0');
    const tmsize_t size = static_cast<tmsize_t>(raw.size());
    const tmsize_t read = TIFFIsTiled(tif)
                              ? TIFFReadRawTile(tif, index, raw.data(), size)
                              : TIFFReadRawStrip(tif, index, raw.data(), size);
    TIFFClose(tif);
    return read == size ? raw : std::string();
}

/* RGB Deflate data needs no conversion and is still passed through: the
 * stream of each full tile is the tile's raw data. */
TEST(Tiff2PdfDeflatePassthrough, RgbTilesStillPassThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_rgb_zip_tiled.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_rgb_zip_tiled.pdf");
    /* 157x151 in 64x64 tiles: tiles 0, 1, 3 and 4 are full */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "zip", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_TRUE(tifftest::contains(pdf, "/FlateDecode"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 9u);
    for (const uint32_t t : {0u, 1u, 3u, 4u})
    {
        const std::string raw = readRawStrile(in, t);
        ASSERT_FALSE(raw.empty()) << "tile " << t;
        EXPECT_EQ(streams[t].compare(0, raw.size(), raw), 0)
            << "tile " << t << " is not passed through";
    }
}

/* The same for a single-strip image. */
TEST(Tiff2PdfDeflatePassthrough, RgbStripStillPassesThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_rgb_zip_strip.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_rgb_zip_strip.pdf");
    const ToolResult cp = runTool(
        "tiffcp", {"-c", "zip", "-r", "1000", imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_TRUE(tifftest::contains(pdf, "/FlateDecode"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 1u);
    const std::string raw = readRawStrile(in, 0);
    ASSERT_FALSE(raw.empty());
    EXPECT_EQ(streams[0].compare(0, raw.size(), raw), 0)
        << "the strip is not passed through";
}

/* ------------------------- old-style JPEG ---------------------------- */

std::string imageTestName(const testing::TestParamInfo<ToolImage> &info)
{
    std::string name = info.param.name;
    for (char &c : name)
    {
        if (c == '.' || c == '-')
        {
            c = '_';
        }
    }
    return name;
}

class Tiff2PdfOjpeg : public testing::TestWithParam<ToolImage>
{
};

/* tiff2pdf passed OJPEG data through by default, and that failed for
 * every image with "Bad JPEGQTables field" (#1146).  The image is now
 * decoded: the default output is uncompressed RGB, which must be the
 * RGBA rendering of the source. */
TEST_P(Tiff2PdfOjpeg, DecodesToTheRgbaRenderingOfTheSource)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    tifftest::ScratchFiles scratch;
    const std::string out =
        scratch.add(std::string("tool_tiff2pdf_") + GetParam().name + ".pdf");
    checkRgbConversion(imagePath(GetParam().name), out, {});
}

/* Fill @p layout for wrapJpegStream() from the SOF marker of the
 * baseline JPEG stream @p d: its size, and the sampling of the first
 * component as the YCbCr subsampling. */
bool readJpegFrame(const unsigned char *d, size_t len, StripLayout &layout)
{
    for (size_t i = 2; i + 9 < len;)
    {
        if (d[i] != 0xff)
        {
            return false;
        }
        const unsigned char marker = d[i + 1];
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (marker == 0xc0 || marker == 0xc1)
        {
            if (seglen < 11 || i + 2 + seglen > len || d[i + 9] != 3)
            {
                return false;
            }
            layout.height = (static_cast<uint32_t>(d[i + 5]) << 8) | d[i + 6];
            layout.width = (static_cast<uint32_t>(d[i + 7]) << 8) | d[i + 8];
            layout.bps = 8;
            layout.spp = 3;
            layout.photometric = PHOTOMETRIC_YCBCR;
            layout.planar = PLANARCONFIG_CONTIG;
            layout.rowsPerStrip = layout.height;
            layout.strips = 1;
            layout.subsampling[0] = static_cast<uint16_t>(d[i + 11] >> 4);
            layout.subsampling[1] = static_cast<uint16_t>(d[i + 11] & 0x0f);
            return true;
        }
        if (marker == 0xda)
        {
            return false;
        }
        i += 2 + seglen;
    }
    return false;
}

/* The mean absolute difference of the R, G and B channels of the
 * @p width by @p height pixels at the top left of @p actual from those at
 * (@p x0, @p y0) of @p expected, which must both hold them. */
double meanChannelDifference(const DecodedImage &expected, uint32_t x0,
                             uint32_t y0, const DecodedImage &actual,
                             uint32_t width, uint32_t height)
{
    uint64_t total = 0;
    for (uint32_t y = 0; y < height; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            const uint32_t a =
                expected.pixels[static_cast<size_t>(y0 + y) * expected.width +
                                x0 + x];
            const uint32_t b =
                actual.pixels[static_cast<size_t>(y) * actual.width + x];
            total +=
                static_cast<uint64_t>(std::abs(static_cast<int>(TIFFGetR(a)) -
                                               static_cast<int>(TIFFGetR(b))) +
                                      std::abs(static_cast<int>(TIFFGetG(a)) -
                                               static_cast<int>(TIFFGetG(b))) +
                                      std::abs(static_cast<int>(TIFFGetB(a)) -
                                               static_cast<int>(TIFFGetB(b))));
        }
    }
    return static_cast<double>(total) /
           (3.0 * static_cast<double>(width) * static_cast<double>(height));
}

/* Convert @p source with -j, which re-encodes the decoded data as one JPEG
 * stream, and check that the stream is valid, keeps the chroma subsampling
 * of the source and decodes to the pixels of @p expectedSource.  @p prefix
 * names the scratch files. */
void checkJpegOutput(const std::string &source,
                     const std::string &expectedSource,
                     const std::string &prefix)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add(prefix + ".pdf");
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, source});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_FALSE(tifftest::contains(result.errors, "JPEGQTables"))
        << result.errors;

    const std::string pdf = slurpFile(out);
    size_t start = 0;
    size_t length = 0;
    ASSERT_TRUE(findJpegInPdf(pdf, start, length));
    const auto *jpeg =
        reinterpret_cast<const unsigned char *>(pdf.data()) + start;
    EXPECT_TRUE(checkJpegStructure(jpeg, length, 1, false));

    /* The stream must decode to the source's pixels, within the loss of
     * a JPEG re-encoding.  Converting packed subsampled data as if it
     * were pixels (partial right-edge tiles) or dropping the source's
     * ReferenceBlackWhite shows as a much larger mean difference. */
    StripLayout layout;
    ASSERT_TRUE(readJpegFrame(jpeg, length, layout));
    /* Re-encoding from RGB subsampled 2x2 by default (#1213). */
    StripLayout sourceLayout;
    ASSERT_TRUE(readStripLayout(source, sourceLayout));
    EXPECT_EQ(layout.subsampling[0], sourceLayout.subsampling[0]);
    EXPECT_EQ(layout.subsampling[1], sourceLayout.subsampling[1]);
    const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
    ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, length));
    std::string error;
    const std::optional<DecodedImage> expected =
        decodeRGBA(expectedSource, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const std::optional<DecodedImage> actual = decodeRGBA(wrapped, 0, &error);
    ASSERT_TRUE(actual.has_value()) << error;
    ASSERT_EQ(actual->width, expected->width);
    ASSERT_EQ(actual->height, expected->height);
    EXPECT_LE(meanChannelDifference(*expected, 0, 0, *actual, expected->width,
                                    expected->height),
              4.0)
        << "mean channel difference from the source";
}

/* -j re-encodes the decoded data as one JPEG stream. */
TEST_P(Tiff2PdfOjpeg, JpegOutputIsAValidJpegStream)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const std::string source = imagePath(GetParam().name);
    checkJpegOutput(source, source,
                    std::string("tool_tiff2pdf_j_") + GetParam().name);
}

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfOjpeg,
                         testing::ValuesIn(tifftest::kOjpegImages),
                         imageTestName);

/* Set the Orientation of the classic TIFF file @p path to @p orientation,
 * by rewriting the value of the entry in its first directory in place:
 * tiffset cannot rewrite an OJPEG directory, as libtiff cannot write its
 * JPEGInterchangeFormat tags. */
testing::AssertionResult setOrientationInPlace(const std::string &path,
                                               uint16_t orientation)
{
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    unsigned char header[8] = {};
    file.read(reinterpret_cast<char *>(header), sizeof(header));
    if (!file.good() || (header[0] != 'I' && header[0] != 'M'))
    {
        return testing::AssertionFailure() << path << " is not a TIFF file";
    }
    const bool big = header[0] == 'M';
    const auto get16 = [big](const unsigned char *p)
    {
        return static_cast<uint16_t>(big ? (p[0] << 8) | p[1]
                                         : (p[1] << 8) | p[0]);
    };
    const auto get32 = [big](const unsigned char *p)
    {
        return big ? (static_cast<uint32_t>(p[0]) << 24) |
                         (static_cast<uint32_t>(p[1]) << 16) |
                         (static_cast<uint32_t>(p[2]) << 8) | p[3]
                   : (static_cast<uint32_t>(p[3]) << 24) |
                         (static_cast<uint32_t>(p[2]) << 16) |
                         (static_cast<uint32_t>(p[1]) << 8) | p[0];
    };
    if (get16(header + 2) != 42)
    {
        return testing::AssertionFailure() << path << " is not classic TIFF";
    }
    const uint32_t ifd = get32(header + 4);
    unsigned char countBytes[2] = {};
    file.seekg(ifd);
    file.read(reinterpret_cast<char *>(countBytes), sizeof(countBytes));
    const uint16_t count = get16(countBytes);
    for (uint16_t i = 0; file.good() && i < count; i++)
    {
        unsigned char entry[12] = {};
        file.read(reinterpret_cast<char *>(entry), sizeof(entry));
        if (get16(entry) != TIFFTAG_ORIENTATION)
        {
            continue;
        }
        if (get16(entry + 2) != TIFF_SHORT || get32(entry + 4) != 1)
        {
            return testing::AssertionFailure()
                   << path << " has an unexpected Orientation entry";
        }
        const unsigned char value[2] = {
            static_cast<unsigned char>(big ? orientation >> 8
                                           : orientation & 0xff),
            static_cast<unsigned char>(big ? orientation & 0xff
                                           : orientation >> 8)};
        file.seekp(static_cast<std::streamoff>(ifd) + 2 +
                   static_cast<std::streamoff>(i) * 12 + 8);
        file.write(reinterpret_cast<const char *>(value), sizeof(value));
        return file.good()
                   ? testing::AssertionSuccess()
                   : testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionFailure() << path << " has no Orientation entry";
}

/* An OJPEG image (2x1 subsampled, in strips) with Orientation
 * GetParam(): one of each flip class, H, V, transpose and H, transpose
 * and V. */
class Tiff2PdfOjpegOrientation : public testing::TestWithParam<uint16_t>
{
  protected:
    static constexpr const char *kImage =
        "ojpeg_chewey_subsamp21_multi_strip.tiff";

    /* Copy kImage to @p path with Orientation GetParam(). */
    testing::AssertionResult writeOriented(const std::string &path) const
    {
        std::error_code ec;
        std::filesystem::copy_file(
            imagePath(kImage), path,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
        {
            return testing::AssertionFailure()
                   << "cannot copy " << kImage << ": " << ec.message();
        }
        return setOrientationInPlace(path, GetParam());
    }
};

/* OJPEG is decoded since !1200, and so took the untiled conversion that
 * applied the orientation twice (#1198). */
TEST_P(Tiff2PdfOjpegOrientation, DefaultOutputIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_ojpeg_o" + std::to_string(GetParam());
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeOriented(in));
    checkRgbConversion(in, out, {}, imagePath(kImage));
    checkPlacedLikeRgb(scratch, in, out, prefix);
}

/* -j re-encodes from the same conversion. */
TEST_P(Tiff2PdfOjpegOrientation, JpegOutputIsInFileOrder)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        "tool_tiff2pdf_ojpeg_j_o" + std::to_string(GetParam());
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeOriented(in));
    checkJpegOutput(in, imagePath(kImage), prefix);
}

INSTANTIATE_TEST_SUITE_P(Orientations, Tiff2PdfOjpegOrientation,
                         testing::Values<uint16_t>(2, 4, 6, 8),
                         orientationTestName);

/* OJPEG with separate planes stays refused, without reaching the
 * decoder. */
TEST(Tiff2PdfOjpegSeparate, SeparatePlanesFailCleanly)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_OJPEG, "OJPEG");
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_ojpeg_separate.pdf");
    const ToolResult result = runTool(
        "tiff2pdf",
        {"-o", out, imagePath("ojpeg_separate_planes_missing_sos.tiff")});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_TRUE(tifftest::contains(
        result.errors,
        "with OJPEG compression and separated planar configuration"))
        << result.errors;
}

/* ----------------------- YCbCr re-encoded as JPEG ---------------------- */

/* Check that the image streams of @p pdf are JPEG streams holding
 * @p expected, cut as rgbTilesMatch() describes, each decoding to its part
 * of @p expected within a mean channel difference of @p maxMean: the loss
 * of a JPEG re-encoding.  Each stream is decoded through a single-strip
 * JPEG TIFF that wraps it, named after @p prefix.  The message gives the
 * mean of every stream. */
testing::AssertionResult
jpegTilesMatch(tifftest::ScratchFiles &scratch, const std::string &prefix,
               const std::string &pdf, const DecodedImage &expected,
               uint32_t tileWidth, uint32_t tileLength, double maxMean)
{
    if (!tifftest::contains(pdf, "/DCTDecode"))
    {
        return testing::AssertionFailure() << "no /DCTDecode image stream";
    }
    const std::vector<std::string> streams = imageStreams(pdf);
    const uint32_t across = (expected.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected.height + tileLength - 1) / tileLength;
    if (streams.size() != static_cast<size_t>(across) * down)
    {
        return testing::AssertionFailure()
               << streams.size() << " image streams instead of "
               << static_cast<size_t>(across) * down;
    }
    std::ostringstream means;
    means << std::fixed << std::setprecision(2);
    bool match = true;
    for (size_t t = 0; t < streams.size(); t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected.width - x0);
        const uint32_t h = std::min(tileLength, expected.height - y0);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[t].data());
        StripLayout layout;
        if (!readJpegFrame(jpeg, streams[t].size(), layout))
        {
            return testing::AssertionFailure()
                   << "image stream " << t
                   << " is not a baseline three-component JPEG stream";
        }
        const std::string wrapped =
            scratch.add(prefix + "-" + std::to_string(t) + ".tiff");
        std::string error;
        if (!wrapJpegStream(wrapped, layout, jpeg, streams[t].size()))
        {
            return testing::AssertionFailure()
                   << "cannot wrap image stream " << t;
        }
        const std::optional<DecodedImage> actual =
            decodeRGBA(wrapped, 0, &error);
        if (!actual.has_value())
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " does not decode: " << error;
        }
        if (actual->width < w || actual->height < h)
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " is " << actual->width << "x"
                   << actual->height << " instead of " << w << "x" << h;
        }
        const double mean =
            meanChannelDifference(expected, x0, y0, *actual, w, h);
        means << " " << t << ": " << mean;
        match = match && mean <= maxMean;
    }
    if (!match)
    {
        return testing::AssertionFailure()
               << "mean channel difference per image stream above " << maxMean
               << " for some:" << means.str();
    }
    return testing::AssertionSuccess()
           << "mean channel difference per image stream:" << means.str();
}

/* Decode the single-strip, 8-bit contiguous YCbCr image @p path written by
 * writePackedYcbcr() with TIFFYCbCrtoRGB(), block by block, independently
 * of the RGBA interface. */
std::optional<DecodedImage> decodePackedYcbcr(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    uint32_t width = 0;
    uint32_t length = 0;
    uint16_t hs = 0;
    uint16_t vs = 0;
    float *coefficients = nullptr;
    float *refBlackWhite = nullptr;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &length);
    TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRSUBSAMPLING, &hs, &vs);
    TIFFGetFieldDefaulted(tif, TIFFTAG_YCBCRCOEFFICIENTS, &coefficients);
    TIFFGetFieldDefaulted(tif, TIFFTAG_REFERENCEBLACKWHITE, &refBlackWhite);
    std::vector<unsigned char> data(static_cast<size_t>(TIFFStripSize(tif)));
    TIFFYCbCrToRGB *ycbcr = TIFFYCbCrToRGBAlloc();
    const bool ok =
        !TIFFIsTiled(tif) && TIFFNumberOfStrips(tif) == 1 && ycbcr != nullptr &&
        TIFFYCbCrToRGBInit(ycbcr, coefficients, refBlackWhite) >= 0 &&
        TIFFReadEncodedStrip(tif, 0, data.data(),
                             static_cast<tmsize_t>(data.size())) >= 0;
    TIFFClose(tif);
    if (!ok)
    {
        TIFFYCbCrToRGBFree(ycbcr);
        return std::nullopt;
    }
    DecodedImage image;
    image.width = width;
    image.height = length;
    image.pixels.resize(static_cast<size_t>(width) * length);
    const uint32_t blocksAcross = (width + hs - 1) / hs;
    const size_t blockSize = static_cast<size_t>(hs) * vs + 2;
    for (uint32_t y = 0; y < length; y++)
    {
        for (uint32_t x = 0; x < width; x++)
        {
            const unsigned char *block =
                data.data() +
                (static_cast<size_t>(y / vs) * blocksAcross + x / hs) *
                    blockSize;
            uint32_t r = 0;
            uint32_t g = 0;
            uint32_t b = 0;
            TIFFYCbCrtoRGB(ycbcr, block[(y % vs) * hs + x % hs],
                           block[blockSize - 2], block[blockSize - 1], &r, &g,
                           &b);
            image.pixels[static_cast<size_t>(y) * width + x] =
                r | (g << 8) | (b << 16) | 0xff000000U;
        }
    }
    TIFFYCbCrToRGBFree(ycbcr);
    return image;
}

/* Convert @p source with tiff2pdf and @p options into @p pdfFile, and check
 * as jpegTilesMatch() does that the PDF holds @p reference, or the RGBA
 * rendering of @p source if that is not set, tiled as the source is,
 * within a mean channel difference of @p maxMean per tile. */
void checkJpegTiles(tifftest::ScratchFiles &scratch, const std::string &source,
                    const std::string &pdfFile,
                    const std::vector<std::string> &options,
                    double maxMean = 4.0,
                    const std::optional<DecodedImage> &reference = std::nullopt)
{
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    if (TIFFIsTiled(tif))
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    }
    else
    {
        TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &tileWidth);
        TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &tileLength);
    }
    TIFFClose(tif);
    ASSERT_NE(tileWidth, 0u);
    ASSERT_NE(tileLength, 0u);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << "stderr:\n" << result.errors;
    EXPECT_FALSE(result.signalled);

    std::string error;
    const std::optional<DecodedImage> expected =
        reference.has_value() ? reference : decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << source << ": " << error;
    EXPECT_TRUE(jpegTilesMatch(scratch, pdfFile, slurpFile(pdfFile), *expected,
                               tileWidth, tileLength, maxMean));
}

class Tiff2PdfYcbcrJpeg : public testing::TestWithParam<PackedYcbcr>
{
  protected:
    /* Skip unless JPEG and the compression of the image are configured. */
    static bool configured()
    {
        return TIFFIsCODECConfigured(COMPRESSION_JPEG) != 0 &&
               TIFFIsCODECConfigured(GetParam().compression) != 0;
    }
};

/* With -j, tiff2pdf re-encoded YCbCr from its packed samples, and cropped
 * those of a partial right-edge tile as if they were rows of pixels: the
 * blocks of a subsampled image were cut apart, and the tile decoded to
 * noise (#1213).  The edge tiles are now cropped by whole blocks and
 * re-encoded from their samples.  The smooth image survives the
 * re-encoding at -q 100 with a mean channel difference of about 1.5 at
 * most; the broken edge tiles were 30-40 off. */
TEST_P(Tiff2PdfYcbcrJpeg, PartialRightEdgeTilesMatchTheRgbaRendering)
{
    if (!configured())
    {
        GTEST_SKIP() << "JPEG or compression " << GetParam().compression
                     << " is not configured";
    }
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_j_") + GetParam().name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, GetParam(), YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
    /* re-encoded from the cropped YCbCr samples, not converted to RGB */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/ColorTransform"));
}

/* With -j, tiff2pdf copied the ReferenceBlackWhite of the source into the
 * JPEG data only as a TIFF tag, which DCTDecode never sees: the PDF showed
 * the YCbCr as if it were full range (#1213). */
TEST_P(Tiff2PdfYcbcrJpeg, ReferenceBlackWhiteIsApplied)
{
    if (!configured())
    {
        GTEST_SKIP() << "JPEG or compression " << GetParam().compression
                     << " is not configured";
    }
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_rbw_") + GetParam().name;
    const std::string plain = scratch.add(prefix + "-plain.tiff");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(plain, GetParam(), YcbcrPattern::Smooth));
    ASSERT_TRUE(writePackedYcbcr(in, GetParam(), YcbcrPattern::Smooth, true));

    /* The control: the ReferenceBlackWhite changes the rendering. */
    std::string error;
    const std::optional<DecodedImage> withRbw = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(withRbw.has_value()) << error;
    const std::optional<DecodedImage> withoutRbw = decodeRGBA(plain, 0, &error);
    ASSERT_TRUE(withoutRbw.has_value()) << error;
    ASSERT_GT(meanChannelDifference(*withoutRbw, 0, 0, *withRbw, withRbw->width,
                                    withRbw->height),
              10.0)
        << "the ReferenceBlackWhite of the fixture makes no difference";

    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
}

constexpr PackedYcbcr kSmoothYcbcrImages[] = {
    /* one full, a partial right-edge, a partial bottom and a corner tile */
    {"DeflateTiled22", 25, 21, 16, 2, 2, COMPRESSION_ADOBE_DEFLATE},
    {"DeflateTiled21", 25, 21, 16, 2, 1, COMPRESSION_ADOBE_DEFLATE},
    {"LzwTiled22", 25, 21, 16, 2, 2, COMPRESSION_LZW},
    {"PackBitsTiled22", 25, 21, 16, 2, 2, COMPRESSION_PACKBITS},
    {"NoneTiled22", 25, 21, 16, 2, 2, COMPRESSION_NONE},
    /* strips are never cropped across */
    {"DeflateStripOdd22", 25, 21, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpeg,
                         testing::ValuesIn(kSmoothYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* The case the review of !1200 gave: Y = 80 with luma
 * ReferenceBlackWhite 64-196 is RGB 30, and -j made it 80 (#1213). */
TEST(Tiff2PdfYcbcrJpegLevel, FlatReferenceBlackWhiteKeepsItsLevel)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_flat_rbw";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {
        "Flat", 24, 20, 0, 2, 2, COMPRESSION_ADOBE_DEFLATE};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Flat, true));

    /* The control: (80 - 64) * 255 / (196 - 64) is 30.9. */
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const uint32_t p = expected->pixels[0];
    EXPECT_NEAR(TIFFGetR(p), 30, 1);
    EXPECT_NEAR(TIFFGetG(p), 30, 1);
    EXPECT_NEAR(TIFFGetB(p), 30, 1);

    const ToolResult result =
        runTool("tiff2pdf", {"-j", "-q", "100", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(out);
    /* the image needs the RGB conversion, whose YCbCr DCTDecode converts */
    EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 1u);
    const auto *jpeg =
        reinterpret_cast<const unsigned char *>(streams[0].data());
    StripLayout layout;
    ASSERT_TRUE(readJpegFrame(jpeg, streams[0].size(), layout));
    const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
    ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, streams[0].size()));
    const std::optional<DecodedImage> actual = decodeRGBA(wrapped, 0, &error);
    ASSERT_TRUE(actual.has_value()) << error;
    ASSERT_EQ(actual->pixels.size(), expected->pixels.size());
    for (size_t i = 0; i < actual->pixels.size(); i++)
    {
        const uint32_t q = actual->pixels[i];
        for (const uint32_t channel : {TIFFGetR(q), TIFFGetG(q), TIFFGetB(q)})
        {
            ASSERT_NEAR(channel, 30, 3) << "pixel " << i;
        }
    }
}

/* New-style JPEG that is not passed through (-n) took the same path as the
 * other codecs, and its partial right-edge tiles broke the same way
 * (#1197, #1213).  Its tiles are now re-encoded from their cropped
 * samples.  The reference is the RGBA interface, which has libjpeg convert
 * this image, as it keeps the default colour tags (#1225). */
TEST(Tiff2PdfYcbcrJpegNewStyle, ReencodedTilesMatch)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_jpeg_jn";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* JPEG takes packed YCbCr in its default JPEGCOLORMODE_RAW */
    const PackedYcbcr image = {"Jpeg", 25, 21, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-n", "-q", "100"}, 1.0);
    /* re-encoded from the cropped YCbCr samples, not converted to RGB */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/ColorTransform"));
}

/* New-style JPEG with luma ReferenceBlackWhite 64-196 that is not passed
 * through (-n) is converted to RGB by the RGBA interface, which now applies
 * the colour tags to JPEG data as to other codecs: Y = 80 is level 30,
 * where libjpeg's JFIF conversion gave 80 (#1225).  With -j, the RGB is
 * re-encoded as YCbCr JPEG for DCTDecode; without, it is written as it
 * is. */
TEST(Tiff2PdfYcbcrJpegNewStyle, ColourTagsAppliedWithN)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_jpeg_rbw";
    const std::string in = scratch.add(prefix + ".tiff");
    const PackedYcbcr image = {"Jpeg", 32, 32, 0, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Flat, true));

    {
        SCOPED_TRACE("-j -n -q 100");
        const std::string out = scratch.add(prefix + "-jn.pdf");
        const ToolResult result =
            runTool("tiff2pdf", {"-j", "-n", "-q", "100", "-o", out, in});
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::string pdf = slurpFile(out);
        EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
        const std::vector<std::string> streams = imageStreams(pdf);
        ASSERT_EQ(streams.size(), 1u);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[0].data());
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(jpeg, streams[0].size(), layout));
        const std::string wrapped = scratch.add(prefix + "-jn-wrapped.tiff");
        ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, streams[0].size()));
        std::string error;
        const std::optional<DecodedImage> actual =
            decodeRGBA(wrapped, 0, &error);
        ASSERT_TRUE(actual.has_value()) << error;
        ASSERT_EQ(actual->pixels.size(), 32u * 32u);
        std::string levels;
        for (const uint32_t q : actual->pixels)
        {
            for (const uint32_t channel :
                 {TIFFGetR(q), TIFFGetG(q), TIFFGetB(q)})
            {
                if (channel < 29 || channel > 31)
                {
                    levels += " " + std::to_string(channel);
                }
            }
        }
        EXPECT_TRUE(levels.empty())
            << "levels other than 30:" << levels.substr(0, 40);
    }
    {
        SCOPED_TRACE("-n");
        const std::string out = scratch.add(prefix + "-n.pdf");
        const ToolResult result = runTool("tiff2pdf", {"-n", "-o", out, in});
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::vector<std::string> streams = imageStreams(slurpFile(out));
        ASSERT_EQ(streams.size(), 1u);
        /* uncompressed RGB, possibly followed by an end of line */
        constexpr size_t kRgbBytes = size_t{32} * 32 * 3;
        ASSERT_GE(streams[0].size(), kRgbBytes);
        std::string levels;
        for (size_t i = 0; i < kRgbBytes; i++)
        {
            const unsigned char level =
                static_cast<unsigned char>(streams[0][i]);
            if (level != 30)
            {
                levels += " " + std::to_string(level);
            }
        }
        EXPECT_TRUE(levels.empty())
            << "levels other than 30:" << levels.substr(0, 40);
    }
}

/* JPEG data that is passed through with -j is unchanged: the stream of each
 * full tile holds the tile's raw data after the JPEGTables, and keeps its
 * YCbCr, so it needs no colour transform. */
TEST(Tiff2PdfYcbcrJpegNewStyle, PassedThroughTilesAreUnchanged)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_jpeg_j.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_jpeg_j.pdf");
    /* 157x151 in 64x64 tiles: tiles 0, 1, 3 and 4 are full */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, "/ColorTransform"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), 9u);
    for (const uint32_t t : {0u, 1u, 3u, 4u})
    {
        const std::string raw = readRawStrile(in, t);
        ASSERT_GT(raw.size(), 2u) << "tile " << t;
        /* the raw tile without its SOI marker */
        EXPECT_NE(streams[t].find(raw.substr(2)), std::string::npos)
            << "tile " << t << " is not passed through";
    }
}

/* ------------------- JPEG pass-through of edge tiles ------------------- */

/* The width and height that the image XObject dictionaries of @p pdf
 * declare, in the order of imageStreams(). */
std::vector<std::pair<uint32_t, uint32_t>> imageSizes(const std::string &pdf)
{
    std::vector<std::pair<uint32_t, uint32_t>> sizes;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        const size_t end = pdf.find("stream", at);
        const size_t width = pdf.find("/Width ", at);
        const size_t height = pdf.find("/Height ", at);
        if (end == std::string::npos || width > end || height > end)
        {
            break;
        }
        sizes.emplace_back(static_cast<uint32_t>(std::strtoul(
                               pdf.c_str() + width + 7, nullptr, 10)),
                           static_cast<uint32_t>(std::strtoul(
                               pdf.c_str() + height + 8, nullptr, 10)));
    }
    return sizes;
}

/* The /ColorTransform that the image XObject dictionaries of @p pdf give
 * their DCTDecode filter, in the order of imageStreams(), or -1 where a
 * dictionary gives none. */
std::vector<long> imageColorTransforms(const std::string &pdf)
{
    std::vector<long> transforms;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        const size_t end = pdf.find("stream", at);
        if (end == std::string::npos)
        {
            break;
        }
        const size_t key = pdf.find("/ColorTransform ", at);
        transforms.push_back(
            key < end ? std::strtol(pdf.c_str() + key + 16, nullptr, 10) : -1);
    }
    return transforms;
}

/* The transform flag of the Adobe APP14 marker segment before the scan of
 * the JPEG stream @p d of @p len bytes (0 none, 1 YCbCr, 2 YCCK), or -1 if
 * it has none. */
int jpegAdobeTransform(const unsigned char *d, size_t len)
{
    static const std::string kAdobe = "Adobe";
    for (size_t i = 2; i + 4 <= len;)
    {
        if (d[i] != 0xff || d[i + 1] == 0xda)
        {
            return -1;
        }
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        /* the marker, the length word, "Adobe", three version and flag
         * words, and the transform */
        if (d[i + 1] == 0xee && seglen >= 14 && i + 2 + seglen <= len &&
            kAdobe.compare(0, kAdobe.size(),
                           reinterpret_cast<const char *>(d + i + 4),
                           kAdobe.size()) == 0)
        {
            return d[i + 15];
        }
        i += 2 + seglen;
    }
    return -1;
}

/* A placement line of a page content stream, as pagePlacements() finds it,
 * taken apart: the part up to the matrix that maps the unit square onto the
 * box of the tile on the page, and whether the image is clipped to that
 * square ("0 0 1 1 re W n") and then drawn with the matrix
 * "sx 0 0 sy 0 ty cm". */
struct TilePlacement
{
    std::string box;
    bool clipped = false;
    double sx = 1.0;
    double sy = 1.0;
    double ty = 0.0;
};

std::optional<TilePlacement> parsePlacement(const std::string &line)
{
    static const std::string kClip = "0 0 1 1 re W n ";
    TilePlacement placement;
    const size_t cm = line.find(" cm ");
    if (cm == std::string::npos)
    {
        return std::nullopt;
    }
    placement.box = line.substr(0, cm + 3);
    std::string rest = line.substr(cm + 4);
    if (rest.compare(0, kClip.size(), kClip) == 0)
    {
        std::istringstream matrix(rest.substr(kClip.size()));
        double b = 0.0;
        double c = 0.0;
        double e = 0.0;
        std::string op;
        matrix >> placement.sx >> b >> c >> placement.sy >> e >> placement.ty >>
            op;
        if (!matrix || op != "cm" || b != 0.0 || c != 0.0 || e != 0.0)
        {
            return std::nullopt;
        }
        placement.clipped = true;
        std::getline(matrix, rest);
        const size_t name = rest.find_first_not_of(' ');
        if (name == std::string::npos)
        {
            return std::nullopt;
        }
        rest = rest.substr(name);
    }
    if (rest.compare(0, 3, "/Im") != 0)
    {
        return std::nullopt;
    }
    return placement;
}

/* How a PDF reader shows a JPEG stream whose frame is larger than the image
 * dictionary declares.  Poppler takes the decoded samples in order, rows of
 * the declared width; Quartz scales the frame to the declared size. */
enum class ReaderModel
{
    InOrder,
    Scaled
};

/* The pixel (@p x, @p y) of an image declared @p width by @p height whose
 * stream decodes to @p frame, as @p model reads it; 0 if past the data. */
uint32_t shownPixel(const DecodedImage &frame, uint32_t width, uint32_t height,
                    uint32_t x, uint32_t y, ReaderModel model)
{
    if (model == ReaderModel::InOrder)
    {
        const size_t i = static_cast<size_t>(y) * width + x;
        return i < frame.pixels.size() ? frame.pixels[i] : 0;
    }
    const uint64_t fx = (2 * static_cast<uint64_t>(x) + 1) * frame.width /
                        (2 * static_cast<uint64_t>(width));
    const uint64_t fy = (2 * static_cast<uint64_t>(y) + 1) * frame.height /
                        (2 * static_cast<uint64_t>(height));
    return frame.pixels[static_cast<size_t>(fy * frame.width + fx)];
}

/* The mean channel difference of the @p w by @p h pixels at the top left of
 * the image declared @p width by @p height over @p frame, read as @p model
 * does, from those at (@p x0, @p y0) of @p expected. */
double shownDifference(const DecodedImage &expected, uint32_t x0, uint32_t y0,
                       const DecodedImage &frame, uint32_t width,
                       uint32_t height, uint32_t w, uint32_t h,
                       ReaderModel model)
{
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; y++)
    {
        for (uint32_t x = 0; x < w; x++)
        {
            pixels[static_cast<size_t>(y) * w + x] =
                shownPixel(frame, width, height, x, y, model);
        }
    }
    DecodedImage shown;
    shown.width = w;
    shown.height = h;
    shown.pixels = std::move(pixels);
    return meanChannelDifference(expected, x0, y0, shown, w, h);
}

/* Check that the JPEG tiles of @p pdf, passed through from an image tiled
 * @p tileWidth by @p tileLength that decodes to @p expected, show their part
 * of it.  Each image dictionary must declare the size of the frame of its
 * stream, and the content stream must show exactly the part of the tile
 * inside the image: a full tile whole, and an edge tile, whose frame is the
 * padded tile, clipped to its top-left part.  The part shown, read both as
 * Poppler and as Quartz read an image (ReaderModel), must match within a
 * mean channel difference of @p maxMean per tile.  The streams are decoded
 * as jpegTilesMatch() does, from YCbCr or not as a DCTDecode filter does:
 * as an Adobe APP14 marker in the stream says, or else as the /ColorTransform
 * of the dictionary says, which is YCbCr by default for three components.
 * The message gives the means of every tile. */
testing::AssertionResult
passthroughTilesMatch(tifftest::ScratchFiles &scratch,
                      const std::string &prefix, const std::string &pdf,
                      const DecodedImage &expected, uint32_t tileWidth,
                      uint32_t tileLength, double maxMean)
{
    const std::vector<std::string> streams = imageStreams(pdf);
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = imageSizes(pdf);
    const std::vector<long> transforms = imageColorTransforms(pdf);
    const std::vector<std::string> placements = pagePlacements(pdf);
    const uint32_t across = (expected.width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected.height + tileLength - 1) / tileLength;
    const size_t count = static_cast<size_t>(across) * down;
    if (streams.size() != count || sizes.size() != count ||
        transforms.size() != count || placements.size() != count)
    {
        return testing::AssertionFailure()
               << streams.size() << " image streams, " << sizes.size()
               << " image dictionaries and " << placements.size()
               << " placements instead of " << count;
    }
    std::ostringstream report;
    report << std::fixed << std::setprecision(2);
    bool match = true;
    for (size_t t = 0; t < count; t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected.width - x0);
        const uint32_t h = std::min(tileLength, expected.height - y0);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[t].data());
        StripLayout frame;
        if (!readJpegFrame(jpeg, streams[t].size(), frame))
        {
            return testing::AssertionFailure()
                   << "image stream " << t
                   << " is not a baseline three-component JPEG stream";
        }
        const int adobe = jpegAdobeTransform(jpeg, streams[t].size());
        const bool ycbcr = adobe >= 0 ? adobe != 0 : transforms[t] != 0;
        frame.photometric =
            static_cast<uint16_t>(ycbcr ? PHOTOMETRIC_YCBCR : PHOTOMETRIC_RGB);
        const std::string wrapped =
            scratch.add(prefix + "-" + std::to_string(t) + ".tiff");
        std::string error;
        if (!wrapJpegStream(wrapped, frame, jpeg, streams[t].size()))
        {
            return testing::AssertionFailure()
                   << "cannot wrap image stream " << t;
        }
        const std::optional<DecodedImage> decoded =
            decodeRGBA(wrapped, 0, &error);
        if (!decoded.has_value())
        {
            return testing::AssertionFailure()
                   << "image stream " << t << " does not decode: " << error;
        }
        const std::optional<TilePlacement> placement =
            parsePlacement(placements[t]);
        if (!placement.has_value())
        {
            return testing::AssertionFailure()
                   << "cannot read placement " << t << ": " << placements[t];
        }
        const uint32_t width = sizes[t].first;
        const uint32_t height = sizes[t].second;
        report << "\n  " << t << ": declared " << width << "x" << height
               << ", frame " << frame.width << "x" << frame.height
               << (ycbcr ? " from YCbCr" : " not transformed")
               << (placement->clipped ? ", clipped" : "");
        if (width != frame.width || height != frame.height)
        {
            report << " (size mismatch)";
            match = false;
        }
        if (placement->clipped != (w < frame.width || h < frame.height))
        {
            report << (placement->clipped ? " (should not be clipped)"
                                          : " (should be clipped)");
            match = false;
        }
        if (width == 0 || height == 0)
        {
            report << " (empty)";
            match = false;
            continue;
        }
        /* the part of the declared image that the unit square shows */
        const double shownWidth = width / placement->sx;
        const double shownHeight = height / placement->sy;
        if (std::abs(shownWidth - w) > 1e-3 ||
            std::abs(shownHeight - h) > 1e-3 ||
            std::abs(placement->ty - (1.0 - placement->sy)) > 1e-4)
        {
            report << " (shows " << shownWidth << "x" << shownHeight
                   << " at ty " << placement->ty << " instead of the top-left "
                   << w << "x" << h << ")";
            match = false;
            continue;
        }
        if (w > width || h > height)
        {
            report << " (smaller than " << w << "x" << h << ")";
            match = false;
            continue;
        }
        const double inOrder =
            shownDifference(expected, x0, y0, *decoded, width, height, w, h,
                            ReaderModel::InOrder);
        const double scaled =
            shownDifference(expected, x0, y0, *decoded, width, height, w, h,
                            ReaderModel::Scaled);
        report << ", mean " << inOrder << " in order, " << scaled << " scaled";
        match = match && inOrder <= maxMean && scaled <= maxMean;
    }
    if (!match)
    {
        return testing::AssertionFailure()
               << "tiles not shown as their part of the image (mean at most "
               << maxMean << "):" << report.str();
    }
    return testing::AssertionSuccess() << report.str();
}

/* Convert the JPEG-compressed tiled image @p source with -j, or with
 * @p options, and check as passthroughTilesMatch() does that the PDF shows
 * @p reference, or the RGBA rendering of @p source if that is not set. */
void checkPassthroughTiles(
    tifftest::ScratchFiles &scratch, const std::string &source,
    const std::string &pdfFile, double maxMean,
    const std::optional<DecodedImage> &reference = std::nullopt,
    const std::vector<std::string> &options = {"-j"})
{
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    uint16_t photometric = 0;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photometric);
    TIFFClose(tif);
    ASSERT_NE(tileWidth, 0u);
    ASSERT_NE(tileLength, 0u);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(pdfFile);
    if (photometric == PHOTOMETRIC_YCBCR)
    {
        /* passed through: the YCbCr of the tiles needs no colour transform */
        EXPECT_FALSE(tifftest::contains(pdf, "/ColorTransform"));
    }

    std::string error;
    const std::optional<DecodedImage> expected =
        reference.has_value() ? reference : decodeRGBA(source, 0, &error);
    ASSERT_TRUE(expected.has_value()) << source << ": " << error;
    EXPECT_TRUE(passthroughTilesMatch(scratch, pdfFile, pdf, *expected,
                                      tileWidth, tileLength, maxMean));
}

class Tiff2PdfJpegPassthroughEdge : public testing::TestWithParam<PackedYcbcr>
{
};

/* The JPEG data of a tile is passed through whole, with -j as without it
 * (see Tiff2PdfJpegPassthroughEdgeDefault), and libtiff codes an edge tile
 * at the full tile size, padded past the image.  tiff2pdf declared the size
 * of the part inside the image in the image dictionary instead, and readers
 * disagreed about the stream: Poppler read its samples in order, shearing
 * every row of a right-edge tile, and Quartz scaled the whole tile into the
 * box of the edge tile, right and bottom alike (#1197).  The dictionary now
 * declares the frame, and the content stream clips the tile to its part.
 * The stream is the source tile, so the part shown is what libtiff
 * decodes. */
TEST_P(Tiff2PdfJpegPassthroughEdge, EdgeTilesShowTheirPart)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_edge_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* JPEG takes packed YCbCr in its default JPEGCOLORMODE_RAW */
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkPassthroughTiles(scratch, in, out, 0.5);
}

constexpr PackedYcbcr kPassthroughEdgeImages[] = {
    /* a full tile and a right-edge tile */
    {"Right24x16", 24, 16, 16, 2, 2, COMPRESSION_JPEG},
    /* three full tiles and a narrow right-edge tile */
    {"Right52x16", 52, 16, 16, 2, 2, COMPRESSION_JPEG},
    /* two full tiles and two bottom-edge tiles */
    {"Bottom32x21", 32, 21, 16, 2, 2, COMPRESSION_JPEG},
    /* right-edge, bottom-edge and corner tiles */
    {"Corner41x27", 41, 27, 16, 2, 2, COMPRESSION_JPEG},
    {"Corner41x27Sub21", 41, 27, 16, 2, 1, COMPRESSION_JPEG},
    {"Corner41x27Sub11", 41, 27, 16, 1, 1, COMPRESSION_JPEG},
    /* one tile, larger than the image */
    {"Small5x3", 5, 3, 16, 2, 2, COMPRESSION_JPEG},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughEdge,
                         testing::ValuesIn(kPassthroughEdgeImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* The tiles of an image written by tiffcp, whose edge tiles libtiff pads
 * with zeros: the part shown is still what libtiff decodes. */
TEST(Tiff2PdfJpegPassthroughEdgeTiffcp, EdgeTilesShowTheirPart)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_cp.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_cp.pdf");
    /* 157x151 in 64x64 tiles */
    const ToolResult cp =
        runTool("tiffcp", {"-c", "jpeg", "-t", "-w", "64", "-l", "64",
                           imagePath("rgb-3c-8b.tiff"), in});
    ASSERT_EQ(cp.exitCode, 0) << cp.errors;
    checkPassthroughTiles(scratch, in, out, 0.5);
}

/* JPEG data is passed through without -j as well. */
TEST(Tiff2PdfJpegPassthroughEdgeDefault, EdgeTilesShowTheirPartWithoutJ)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_noj.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_noj.pdf");
    const PackedYcbcr image = {"NoJ", 41, 27, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkPassthroughTiles(scratch, in, out, 0.5, std::nullopt, {});
}

/* An image without edge tiles is written as before: no tile is clipped, and
 * each dictionary declares the tile size. */
TEST(Tiff2PdfJpegPassthroughEdgeFull, FullTilesAreNotClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_full.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_full.pdf");
    const PackedYcbcr image = {"Full", 32, 32, 16, 2, 2, COMPRESSION_JPEG};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkPassthroughTiles(scratch, in, out, 0.5);
    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, " re W n"));
    for (const std::pair<uint32_t, uint32_t> &size : imageSizes(pdf))
    {
        EXPECT_EQ(size.first, 16u);
        EXPECT_EQ(size.second, 16u);
    }
}

/* The JPEGTables of the JPEG-compressed image @p path, empty if it has
 * none. */
std::string jpegTables(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::string();
    }
    uint32_t count = 0;
    void *tables = nullptr;
    std::string result;
    if (TIFFGetField(tif, TIFFTAG_JPEGTABLES, &count, &tables) != 0 &&
        tables != nullptr)
    {
        result.assign(static_cast<const char *>(tables), count);
    }
    TIFFClose(tif);
    return result;
}

/* Write @p path, @p image tiled and JPEG-compressed like
 * writePackedYcbcr(), but with the raw data of its last tile replaced by
 * @p lastTile. */
testing::AssertionResult replaceLastTile(tifftest::ScratchFiles &scratch,
                                         const std::string &path,
                                         const PackedYcbcr &image,
                                         const std::string &lastTile)
{
    const std::string padded = scratch.add(path + "-padded.tiff");
    if (!writePackedYcbcr(padded, image, YcbcrPattern::Smooth))
    {
        return testing::AssertionFailure() << "cannot write " << padded;
    }
    const std::string tables = jpegTables(padded);
    if (tables.size() <= 4)
    {
        return testing::AssertionFailure() << padded << " has no JPEGTables";
    }
    TIFF *in = TIFFOpen(padded.c_str(), "r");
    if (in == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << padded;
    }
    const uint32_t tiles = TIFFNumberOfTiles(in);
    TIFFClose(in);

    TIFF *out = TIFFOpen(path.c_str(), "w");
    if (out == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(out, TIFFTAG_YCBCRSUBSAMPLING, image.hs, image.vs);
    TIFFSetField(out, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(out, TIFFTAG_TILEWIDTH, image.tile);
    TIFFSetField(out, TIFFTAG_TILELENGTH, image.tile);
    TIFFSetField(out, TIFFTAG_JPEGTABLES, static_cast<uint32_t>(tables.size()),
                 tables.data());
    bool written = true;
    for (uint32_t t = 0; written && t < tiles; t++)
    {
        std::string raw = t + 1 < tiles ? readRawStrile(padded, t) : lastTile;
        written = !raw.empty() &&
                  TIFFWriteRawTile(out, t, raw.data(),
                                   static_cast<tmsize_t>(raw.size())) >= 0;
    }
    TIFFClose(out);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* An edge tile whose frame is not the padded tile is not clipped: libtiff
 * reads a frame of just the part inside the image (with a warning), and
 * tiff2pdf declared that size before #1197, which was right for it. */
TEST(Tiff2PdfJpegPassthroughEdgeFrame, UnpaddedFrameIsNotClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_edge_unpadded";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Unpadded", 24, 16, 16, 2, 2, COMPRESSION_JPEG};
    /* the reference, with the edge tile padded as libtiff pads it */
    const std::string padded = scratch.add(prefix + "-ref.tiff");
    ASSERT_TRUE(writePackedYcbcr(padded, image, YcbcrPattern::Smooth));

    /* The 8x16 frame of the right-edge tile: a one-strip image of the
     * columns 16-23 of the image, from the packed samples of an
     * uncompressed twin, 12 blocks of 2x2 luma and two chroma samples
     * across and 8 down. */
    const PackedYcbcr twinImage = {"Twin", 24, 16, 0, 2, 2, COMPRESSION_NONE};
    const std::string twin = scratch.add(prefix + "-twin.tiff");
    ASSERT_TRUE(writePackedYcbcr(twin, twinImage, YcbcrPattern::Smooth));
    constexpr size_t kBlockSize = 6;
    constexpr size_t kAcross = 12;
    constexpr size_t kDown = 8;
    constexpr size_t kPartAcross = 4;
    const std::string samples = readRawStrile(twin, 0);
    ASSERT_EQ(samples.size(), kAcross * kDown * kBlockSize);
    std::string partSamples(kPartAcross * kDown * kBlockSize, '\0');
    for (size_t row = 0; row < kDown; row++)
    {
        partSamples.replace(
            row * kPartAcross * kBlockSize, kPartAcross * kBlockSize, samples,
            (row * kAcross + 8) * kBlockSize, kPartAcross * kBlockSize);
    }
    const std::string part = scratch.add(prefix + "-part.tiff");
    TIFF *tif = TIFFOpen(part.c_str(), "w");
    ASSERT_NE(tif, nullptr);
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 8);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 2, 2);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 16);
    const bool written =
        TIFFWriteEncodedStrip(tif, 0, partSamples.data(),
                              static_cast<tmsize_t>(partSamples.size())) >= 0;
    TIFFClose(tif);
    ASSERT_TRUE(written);
    /* coded with the tables of the tiled image */
    ASSERT_EQ(jpegTables(part), jpegTables(padded));
    const std::string rawPart = readRawStrile(part, 0);
    ASSERT_FALSE(rawPart.empty());
    ASSERT_TRUE(replaceLastTile(scratch, in, image, rawPart));

    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, " re W n"));
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = imageSizes(pdf);
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_EQ(sizes[1].first, 8u);
    EXPECT_EQ(sizes[1].second, 16u);
    std::string error;
    const std::optional<DecodedImage> expected = decodeRGBA(padded, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    EXPECT_TRUE(
        passthroughTilesMatch(scratch, out, pdf, *expected, 16, 16, 2.0));
}

/* An edge tile whose frame cannot be read is passed through as before,
 * without a clip: tiff2pdf does not decode it, and must not fail on it. */
TEST(Tiff2PdfJpegPassthroughEdgeFrame, UnreadableFrameIsNotClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_jpeg_edge_bad.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_jpeg_edge_bad.pdf");
    const PackedYcbcr image = {"Bad", 24, 16, 16, 2, 2, COMPRESSION_JPEG};
    /* SOI, then an SOF0 segment whose length runs past the data */
    const std::string bad("\xff\xd8\xff\xc0\x00\x11\x08\x00\x10\x00\x10", 11);
    ASSERT_TRUE(replaceLastTile(scratch, in, image, bad));

    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(out);
    EXPECT_FALSE(tifftest::contains(pdf, " re W n"));
    const std::vector<std::pair<uint32_t, uint32_t>> sizes = imageSizes(pdf);
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_EQ(sizes[1].first, 8u);
    EXPECT_EQ(sizes[1].second, 16u);
}

/* Marker segments put before the frame of an edge tile: @p count segments
 * of the marker @p marker and the length @p length, filled with @p fill. */
struct LeadingSegments
{
    const char *name;
    unsigned char marker;
    size_t length;
    size_t count;
    char fill;
};

void PrintTo(const LeadingSegments &segments, std::ostream *os)
{
    *os << segments.name;
}

/* A JPEG marker segment: the marker @p marker, the length word
 * @p length, and @p length - 2 bytes of @p fill. */
std::string jpegSegment(unsigned char marker, size_t length, char fill)
{
    std::string segment;
    segment += '\xff';
    segment += static_cast<char>(marker);
    segment += static_cast<char>((length >> 8) & 0xff);
    segment += static_cast<char>(length & 0xff);
    segment.append(length - 2, fill);
    return segment;
}

class Tiff2PdfJpegPassthroughEdgeSegments
    : public testing::TestWithParam<LeadingSegments>
{
};

/* TIFF Technical Note #2 allows marker segments such as comments,
 * application data and a restart interval before the frame of a tile.  The
 * frame of an edge tile is found after them however long they are: tiff2pdf
 * read only the first 64 KiB of the tile to find it, and so did not clip a
 * tile whose segments before the frame ran past that. */
TEST_P(Tiff2PdfJpegPassthroughEdgeSegments, FrameAfterSegmentsIsClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const LeadingSegments &segments = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_edge_seg_") + segments.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* One tile, at the right and bottom edges.  libtiff writes the byte
     * counts of two such small tiles as SHORT, and then cannot write a tile
     * over 64 KiB. */
    const PackedYcbcr image = {"Segments", 5, 3, 16, 2, 2, COMPRESSION_JPEG};
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    ASSERT_TRUE(writePackedYcbcr(reference, image, YcbcrPattern::Smooth));
    std::string tile = readRawStrile(reference, 0);
    ASSERT_GT(tile.size(), 2u);
    std::string bytes;
    for (size_t i = 0; i < segments.count; i++)
    {
        bytes += jpegSegment(segments.marker, segments.length, segments.fill);
    }
    /* after the SOI marker */
    tile.insert(2, bytes);
    ASSERT_TRUE(replaceLastTile(scratch, in, image, tile));
    /* libtiff decodes the tile as before */
    std::string error;
    const std::optional<DecodedImage> before = decodeRGBA(reference, 0, &error);
    ASSERT_TRUE(before.has_value()) << error;
    const std::optional<DecodedImage> after = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(after.has_value()) << error;
    EXPECT_EQ(before->pixels, after->pixels);
    checkPassthroughTiles(scratch, in, out, 0.5);
}

constexpr LeadingSegments kLeadingSegments[] = {
    {"Com", 0xfe, 19, 1, 'c'},
    /* a restart interval of 0: none */
    {"Dri", 0xdd, 4, 1, '\0'},
    {"App1", 0xe1, 10, 1, 'a'},
    /* the longest comment: the frame starts 65539 bytes in */
    {"LongCom", 0xfe, 65535, 1, 'c'},
    /* 80000 bytes of application data, in two segments */
    {"TwoApp1", 0xe1, 40000, 2, 'a'},
    /* 200000 bytes of application data: the tile is read three times */
    {"FourApp1", 0xe1, 50000, 4, 'a'},
};

INSTANTIATE_TEST_SUITE_P(Segments, Tiff2PdfJpegPassthroughEdgeSegments,
                         testing::ValuesIn(kLeadingSegments),
                         [](const testing::TestParamInfo<LeadingSegments> &info)
                         { return std::string(info.param.name); });

/* Write @p path, a one-tile image whose tile, at the right and bottom
 * edges, has 17 application data segments of 65535 bytes before its frame,
 * which starts past the first MiB of the tile, and its reference
 * @p reference without them.  The tile is 256x256, without subsampling, so
 * that libtiff reads the whole of it: it reads no more than ten times the
 * size of the decoded samples of a tile of over 1 MiB. */
testing::AssertionResult writeFrameAfterOneMiB(tifftest::ScratchFiles &scratch,
                                               const std::string &path,
                                               const std::string &reference)
{
    const PackedYcbcr image = {"Limit", 5, 3, 256, 1, 1, COMPRESSION_JPEG};
    if (!writePackedYcbcr(reference, image, YcbcrPattern::Smooth))
    {
        return testing::AssertionFailure() << "cannot write " << reference;
    }
    std::string tile = readRawStrile(reference, 0);
    if (tile.size() <= 2)
    {
        return testing::AssertionFailure() << "cannot read " << reference;
    }
    std::string bytes;
    for (size_t i = 0; i < 17; i++)
    {
        bytes += jpegSegment(0xe1, 65535, 'a');
    }
    /* after the SOI marker */
    tile.insert(2, bytes);
    return replaceLastTile(scratch, path, image, tile);
}

/* -m limits what tiff2pdf allocates, and so how much of an edge tile it
 * reads to find the frame.  A tile whose frame is past the limit is larger
 * than the limit itself, and tiff2pdf fails as for any tile over the limit,
 * but when it looks for the frame, before it writes the page.  It read up
 * to the whole tile, past the limit, and failed only when it came to write
 * the tile. */
TEST(Tiff2PdfJpegPassthroughEdgeLimit, FramePastTheLimitFails)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_edge_limit";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeFrameAfterOneMiB(scratch, in, reference));

    const ToolResult result =
        runTool("tiff2pdf", {"-j", "-m", "1", "-o", out, in});
    EXPECT_FALSE(result.signalled) << result.errors;
    EXPECT_NE(result.exitCode, 0);
    EXPECT_TRUE(tifftest::contains(result.errors, "Limit is 1048576"))
        << result.errors;
    EXPECT_TRUE(tifftest::contains(result.errors, "Use -m option"))
        << result.errors;
    /* nothing of the page, which writes the dictionary of the tile before
     * its data */
    EXPECT_FALSE(tifftest::contains(slurpFile(out), "/Subtype /Image"))
        << result.errors;
}

/* The same tile is clipped as usual when the limit allows for it. */
TEST(Tiff2PdfJpegPassthroughEdgeLimit, FrameWithinTheLimitIsClipped)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_jpeg_edge_limit2";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string reference = scratch.add(prefix + "-ref.tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writeFrameAfterOneMiB(scratch, in, reference));
    /* libtiff decodes the tile as before */
    std::string error;
    const std::optional<DecodedImage> expected =
        decodeRGBA(reference, 0, &error);
    ASSERT_TRUE(expected.has_value()) << error;
    const std::optional<DecodedImage> after = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(after.has_value()) << error;
    EXPECT_EQ(expected->pixels, after->pixels);
    checkPassthroughTiles(scratch, in, out, 0.5, expected, {"-j", "-m", "2"});
}

class Tiff2PdfJpegPassthroughOwnTables
    : public testing::TestWithParam<PackedYcbcr>
{
};

/* With JPEGTABLESMODE 0, each tile holds its own tables and the image has
 * no JPEGTables, which TIFF Technical Note #2 allows.  Each tile is then a
 * whole JPEG stream, and is passed through unchanged, its edge tiles
 * clipped as those of other images.  tiff2pdf read a tile only with
 * JPEGTables, and wrote every image as an empty stream (#1242). */
TEST_P(Tiff2PdfJpegPassthroughOwnTables, TilesArePassedThroughWhole)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_own_tables_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    /* neither JPEGTABLESMODE_QUANT nor JPEGTABLESMODE_HUFF */
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, false,
                                 nullptr, 0, 0));
    ASSERT_TRUE(jpegTables(in).empty());
    checkPassthroughTiles(scratch, in, out, 0.5);
    const std::vector<std::string> streams = imageStreams(slurpFile(out));
    for (size_t t = 0; t < streams.size(); t++)
    {
        /* the raw tile, then the end of line before endstream */
        const std::string raw = readRawStrile(in, static_cast<uint32_t>(t));
        ASSERT_FALSE(raw.empty()) << "tile " << t;
        EXPECT_TRUE(streams[t].compare(0, raw.size(), raw) == 0 &&
                    streams[t].size() <= raw.size() + 2)
            << "tile " << t << ": a stream of " << streams[t].size()
            << " bytes is not the raw tile of " << raw.size() << " bytes";
    }
}

constexpr PackedYcbcr kOwnTablesImages[] = {
    /* full tiles only */
    {"Full32x32", 32, 32, 16, 2, 2, COMPRESSION_JPEG},
    /* a full tile and a right-edge tile */
    {"Right24x16", 24, 16, 16, 2, 2, COMPRESSION_JPEG},
    /* right-edge, bottom-edge and corner tiles */
    {"Corner41x27", 41, 27, 16, 2, 2, COMPRESSION_JPEG},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughOwnTables,
                         testing::ValuesIn(kOwnTablesImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* A tiled image of JPEG data coded as RGB (PhotometricInterpretation RGB),
 * with the JPEGTABLESMODE @p tablesMode. */
struct RgbJpegTiles
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint32_t tile; /* square tile size */
    int tablesMode;
};

void PrintTo(const RgbJpegTiles &image, std::ostream *os) { *os << image.name; }

/* Write @p image to @p path.  Each channel varies across the image in its
 * own way, the padding of the edge tiles too, so that the samples shown
 * transformed from YCbCr, or in another order, differ from them. */
testing::AssertionResult writeRgbJpegTiles(const std::string &path,
                                           const RgbJpegTiles &image)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, image.tablesMode);
    TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tile);
    TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tile);
    const tmsize_t size = TIFFTileSize(tif);
    const uint32_t count = TIFFNumberOfTiles(tif);
    const uint32_t across = (image.width + image.tile - 1) / image.tile;
    const auto clamp = [](int value)
    { return static_cast<unsigned char>(std::clamp(value, 0, 255)); };
    std::vector<unsigned char> data(static_cast<size_t>(size));
    bool written = size > 0;
    for (uint32_t t = 0; written && t < count; t++)
    {
        const int ox = static_cast<int>((t % across) * image.tile);
        const int oy = static_cast<int>((t / across) * image.tile);
        for (size_t p = 0; p * 3 + 2 < data.size(); p++)
        {
            const int x = ox + static_cast<int>(p % image.tile);
            const int y = oy + static_cast<int>(p / image.tile);
            data[p * 3] = clamp(200 + x - y);
            data[p * 3 + 1] = clamp(30 + y + x / 2);
            data[p * 3 + 2] = clamp(70 + 2 * y - x / 2);
        }
        written = TIFFWriteEncodedTile(tif, t, data.data(), size) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

class Tiff2PdfJpegPassthroughRgb : public testing::TestWithParam<RgbJpegTiles>
{
};

/* The JPEG data of an image with PhotometricInterpretation RGB codes the R,
 * G and B samples themselves, which the DCTDecode filter of a PDF reader
 * must show as they are.  Its tiles are passed through, as other JPEG tiles
 * are, but their image dictionaries gave /ColorTransform 1, so that every
 * tile was shown transformed from YCbCr, in the wrong colours: with
 * JPEGTables (#1241), and once tiles that carry their own tables were
 * passed through, those too.  (Strips carry an Adobe APP14 marker, which
 * says how to show them: Tiff2PdfJpegPassthrough.RgbMultiStrip.) */
TEST_P(Tiff2PdfJpegPassthroughRgb, TilesShowTheirColours)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const RgbJpegTiles &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_rgb_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeRgbJpegTiles(in, image));
    ASSERT_EQ(jpegTables(in).empty(), image.tablesMode == 0);
    {
        SCOPED_TRACE("-j");
        checkPassthroughTiles(scratch, in, scratch.add(prefix + "-j.pdf"), 0.5);
    }
    {
        SCOPED_TRACE("without -j");
        checkPassthroughTiles(scratch, in, scratch.add(prefix + ".pdf"), 0.5,
                              std::nullopt, {});
    }
}

constexpr RgbJpegTiles kRgbJpegTiles[] = {
    /* full tiles only, with JPEGTables */
    {"Full32x32", 32, 32, 16, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    /* a full tile and a right-edge tile, the tables in each tile, and as
     * JPEGTables of the quantisation tables or of both */
    {"Right24x16OwnTables", 24, 16, 16, 0},
    {"Right24x16Quant", 24, 16, 16, JPEGTABLESMODE_QUANT},
    {"Right24x16", 24, 16, 16, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    /* right-edge, bottom-edge and corner tiles */
    {"Corner41x27OwnTables", 41, 27, 16, 0},
    {"Corner41x27", 41, 27, 16, JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughRgb,
                         testing::ValuesIn(kRgbJpegTiles),
                         [](const testing::TestParamInfo<RgbJpegTiles> &info)
                         { return std::string(info.param.name); });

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

/* ---------------------------- CMYK JPEG data ---------------------------- */

/* A CMYK image (four samples, PhotometricInterpretation @p photometric:
 * Separated, or RGB, which tiff2pdf takes as inverse CMYK) with
 * @p compression, in square tiles of @p tile, or in strips of
 * @p rowsPerStrip rows if @p tile is 0, and for JPEG with the
 * JPEGTABLESMODE @p tablesMode. */
struct CmykImage
{
    const char *name;
    uint32_t width;
    uint32_t length;
    uint32_t tile;
    uint32_t rowsPerStrip;
    uint16_t compression;
    int tablesMode;
    uint16_t photometric = PHOTOMETRIC_SEPARATED;
};

void PrintTo(const CmykImage &image, std::ostream *os) { *os << image.name; }

/* The 8-bit samples of a CMYK image, four to a pixel, row by row. */
struct CmykSamples
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<unsigned char> samples;
};

/* Write @p image to @p path.  Each ink varies across the image in its own
 * way, the padding of the edge tiles too, so that the samples shown
 * transformed from YCCK, or in another order, differ from them. */
testing::AssertionResult writeCmykImage(const std::string &path,
                                        const CmykImage &image)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 4);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression);
    if (image.compression == COMPRESSION_JPEG)
    {
        TIFFSetField(tif, TIFFTAG_JPEGTABLESMODE, image.tablesMode);
    }
    const uint32_t blockWidth = image.tile != 0 ? image.tile : image.width;
    const uint32_t blockLength =
        image.tile != 0 ? image.tile : image.rowsPerStrip;
    if (image.tile != 0)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tile);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tile);
    }
    else
    {
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, image.rowsPerStrip);
    }
    const uint32_t count =
        image.tile != 0 ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    const uint32_t across = (image.width + blockWidth - 1) / blockWidth;
    const auto clamp = [](int value)
    { return static_cast<unsigned char>(std::clamp(value, 0, 255)); };
    std::vector<unsigned char> data(static_cast<size_t>(blockWidth) *
                                    blockLength * 4);
    bool written = true;
    for (uint32_t b = 0; written && b < count; b++)
    {
        const uint32_t ox = (b % across) * blockWidth;
        const uint32_t oy = (b / across) * blockLength;
        /* a strip ends at the end of the image, a tile is padded */
        const uint32_t rows = image.tile != 0
                                  ? blockLength
                                  : std::min(blockLength, image.length - oy);
        for (size_t p = 0; p < static_cast<size_t>(blockWidth) * rows; p++)
        {
            const int x = static_cast<int>(ox + p % blockWidth);
            const int y = static_cast<int>(oy + p / blockWidth);
            data[p * 4] = clamp(20 + x + y);
            data[p * 4 + 1] = clamp(200 - x + y / 2);
            data[p * 4 + 2] = clamp(100 + 2 * y - x / 2);
            data[p * 4 + 3] = clamp(10 + (x + y) / 2);
        }
        const size_t bytes = static_cast<size_t>(blockWidth) * rows * 4;
        const auto size = static_cast<tmsize_t>(bytes);
        written = image.tile != 0
                      ? TIFFWriteEncodedTile(tif, b, data.data(), size) >= 0
                      : TIFFWriteEncodedStrip(tif, b, data.data(), size) >= 0;
    }
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    return testing::AssertionSuccess();
}

/* The CMYK samples that libtiff decodes from the image @p path, written by
 * writeCmykImage(). */
std::optional<CmykSamples> readCmykSamples(const std::string &path)
{
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    CmykSamples image;
    uint32_t blockWidth = 0;
    uint32_t blockLength = 0;
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &image.width);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &image.height);
    const bool tiled = TIFFIsTiled(tif) != 0;
    if (tiled)
    {
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &blockWidth);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &blockLength);
    }
    else
    {
        blockWidth = image.width;
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP, &blockLength);
        blockLength = std::min(blockLength, image.height);
    }
    if (blockWidth == 0 || blockLength == 0)
    {
        TIFFClose(tif);
        return std::nullopt;
    }
    image.samples.assign(static_cast<size_t>(image.width) * image.height * 4,
                         0);
    std::vector<unsigned char> block(static_cast<size_t>(blockWidth) *
                                     blockLength * 4);
    const uint32_t across = (image.width + blockWidth - 1) / blockWidth;
    const uint32_t count =
        tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
    bool read = true;
    for (uint32_t b = 0; read && b < count; b++)
    {
        const tmsize_t size = static_cast<tmsize_t>(block.size());
        read = tiled ? TIFFReadEncodedTile(tif, b, block.data(), size) >= 0
                     : TIFFReadEncodedStrip(tif, b, block.data(), size) >= 0;
        const uint32_t ox = (b % across) * blockWidth;
        const uint32_t oy = (b / across) * blockLength;
        const uint32_t w = std::min(blockWidth, image.width - ox);
        const uint32_t h = std::min(blockLength, image.height - oy);
        for (uint32_t y = 0; read && y < h; y++)
        {
            std::copy_n(block.data() + static_cast<size_t>(y) * blockWidth * 4,
                        static_cast<size_t>(w) * 4,
                        image.samples.data() +
                            ((static_cast<size_t>(oy) + y) * image.width + ox) *
                                4);
        }
    }
    TIFFClose(tif);
    if (!read)
    {
        return std::nullopt;
    }
    return image;
}

/* The CMYK samples that a DCTDecode filter shows for the four-component
 * baseline JPEG stream @p jpeg, with the /ColorTransform @p dictTransform
 * of its image dictionary (-1 if it gives none).  As the PDF specification
 * describes the filter, an Adobe APP14 marker in the stream says whether
 * the components are YCCK, and otherwise the /ColorTransform, which is 0
 * by default for four components; YCCK is transformed to CMYK.  The stream
 * is decoded by libtiff, which gives its components untransformed.  @p how
 * says which transform was applied. */
std::optional<CmykSamples>
decodeCmykStream(tifftest::ScratchFiles &scratch, const std::string &wrapped,
                 const std::string &jpeg, long dictTransform, std::string &how)
{
    const auto *d = reinterpret_cast<const unsigned char *>(jpeg.data());
    const size_t len = jpeg.size();
    CmykSamples image;
    for (size_t i = 2; i + 9 < len && image.width == 0;)
    {
        if (d[i] != 0xff || d[i + 1] == 0xda)
        {
            return std::nullopt;
        }
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (d[i + 1] == 0xc0 || d[i + 1] == 0xc1)
        {
            /* four components, none subsampled */
            if (seglen != 8 + 3 * 4 || i + 2 + seglen > len || d[i + 9] != 4)
            {
                return std::nullopt;
            }
            for (size_t c = 0; c < 4; c++)
            {
                if (d[i + 11 + 3 * c] != 0x11)
                {
                    return std::nullopt;
                }
            }
            image.height = (static_cast<uint32_t>(d[i + 5]) << 8) | d[i + 6];
            image.width = (static_cast<uint32_t>(d[i + 7]) << 8) | d[i + 8];
        }
        i += 2 + seglen;
    }
    if (image.width == 0 || image.height == 0)
    {
        return std::nullopt;
    }

    TIFF *tif = TIFFOpen(scratch.add(wrapped).c_str(), "w");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.height);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 4);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_SEPARATED);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, image.height);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    const bool written =
        TIFFWriteRawStrip(tif, 0, const_cast<char *>(jpeg.data()),
                          static_cast<tmsize_t>(len)) >= 0;
    TIFFClose(tif);
    if (!written)
    {
        return std::nullopt;
    }
    tif = TIFFOpen(wrapped.c_str(), "r");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    image.samples.assign(static_cast<size_t>(image.width) * image.height * 4,
                         0);
    const bool read =
        TIFFReadEncodedStrip(tif, 0, image.samples.data(),
                             static_cast<tmsize_t>(image.samples.size())) ==
        static_cast<tmsize_t>(image.samples.size());
    TIFFClose(tif);
    if (!read)
    {
        return std::nullopt;
    }

    const int adobe = jpegAdobeTransform(d, len);
    const bool ycck = adobe >= 0 ? adobe != 0 : dictTransform == 1;
    how = std::string(ycck ? "from YCCK" : "not transformed") + " (APP14 " +
          std::to_string(adobe) + ", /ColorTransform " +
          std::to_string(dictTransform) + ")";
    if (ycck)
    {
        const auto ink = [](double value)
        {
            /* the ink is the complement of the colour component */
            return static_cast<unsigned char>(
                255 - std::clamp(static_cast<int>(std::lround(value)), 0, 255));
        };
        for (size_t p = 0; p + 3 < image.samples.size(); p += 4)
        {
            const double y = image.samples[p];
            const double cb = image.samples[p + 1] - 128.0;
            const double cr = image.samples[p + 2] - 128.0;
            image.samples[p] = ink(y + 1.402 * cr);
            image.samples[p + 1] = ink(y - 0.344136 * cb - 0.714136 * cr);
            image.samples[p + 2] = ink(y + 1.772 * cb);
        }
    }
    return image;
}

/* Convert the CMYK image @p source with @p options, and check that each
 * image of the PDF shows its part of the CMYK that libtiff decodes from
 * @p source, as a DCTDecode filter shows it (decodeCmykStream()), within a
 * mean sample difference of @p maxMean.  An image is the whole page of an
 * image in strips, or a tile; the top-left part of the image shown, as
 * large as the part of the tile inside the image, is compared, as
 * Tiff2PdfJpegPassthroughEdge checks how edge tiles are shown. */
void checkCmykStreams(tifftest::ScratchFiles &scratch,
                      const std::string &source, const std::string &pdfFile,
                      const std::vector<std::string> &options, double maxMean)
{
    const std::optional<CmykSamples> expected = readCmykSamples(source);
    ASSERT_TRUE(expected.has_value()) << source;
    uint32_t tileWidth = expected->width;
    uint32_t tileLength = expected->height;
    TIFF *tif = TIFFOpen(source.c_str(), "r");
    ASSERT_NE(tif, nullptr) << source;
    TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tif, TIFFTAG_TILELENGTH, &tileLength);
    TIFFClose(tif);

    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(pdfFile);
    args.push_back(source);
    const ToolResult result = runTool("tiff2pdf", args);
    ASSERT_EQ(result.exitCode, 0) << result.errors;
    const std::string pdf = slurpFile(pdfFile);
    const std::vector<std::string> streams = imageStreams(pdf);
    const std::vector<long> transforms = imageColorTransforms(pdf);
    const uint32_t across = (expected->width + tileWidth - 1) / tileWidth;
    const uint32_t down = (expected->height + tileLength - 1) / tileLength;
    const size_t count = static_cast<size_t>(across) * down;
    ASSERT_EQ(streams.size(), count);
    ASSERT_EQ(transforms.size(), count);
    ASSERT_TRUE(tifftest::contains(pdf, "/DCTDecode"));

    std::ostringstream report;
    report << std::fixed << std::setprecision(2);
    bool match = true;
    for (size_t t = 0; t < count; t++)
    {
        const uint32_t x0 = static_cast<uint32_t>(t % across) * tileWidth;
        const uint32_t y0 = static_cast<uint32_t>(t / across) * tileLength;
        const uint32_t w = std::min(tileWidth, expected->width - x0);
        const uint32_t h = std::min(tileLength, expected->height - y0);
        std::string how;
        const std::optional<CmykSamples> shown = decodeCmykStream(
            scratch, pdfFile + "-" + std::to_string(t) + ".tiff", streams[t],
            transforms[t], how);
        ASSERT_TRUE(shown.has_value())
            << "image stream " << t
            << " is not a four-component baseline JPEG stream that decodes";
        ASSERT_GE(shown->width, w) << "image stream " << t;
        ASSERT_GE(shown->height, h) << "image stream " << t;
        uint64_t total = 0;
        for (uint32_t y = 0; y < h; y++)
        {
            for (uint32_t x = 0; x < w; x++)
            {
                const size_t e =
                    ((static_cast<size_t>(y0) + y) * expected->width + x0 + x) *
                    4;
                const size_t s =
                    (static_cast<size_t>(y) * shown->width + x) * 4;
                for (size_t c = 0; c < 4; c++)
                {
                    total += static_cast<uint64_t>(
                        std::abs(static_cast<int>(expected->samples[e + c]) -
                                 static_cast<int>(shown->samples[s + c])));
                }
            }
        }
        const double mean =
            static_cast<double>(total) / (4.0 * static_cast<double>(w) * h);
        report << "\n  " << t << ": " << how << ", mean " << mean;
        match = match && mean <= maxMean;
    }
    EXPECT_TRUE(match) << "images not shown as their part of the CMYK (mean "
                          "at most "
                       << maxMean << "):" << report.str();
}

class Tiff2PdfJpegPassthroughCmyk : public testing::TestWithParam<CmykImage>
{
};

/* The JPEG data of a CMYK image codes the C, M, Y and K samples themselves:
 * libtiff writes no Adobe APP14 marker that could say so.  Its strips and
 * tiles are passed through, with -j as without it, but their image
 * dictionaries gave /ColorTransform 1, which tells the DCTDecode filter
 * that the components are YCCK, so that Poppler showed them in the wrong
 * colours (#1252). */
TEST_P(Tiff2PdfJpegPassthroughCmyk, StreamsShowTheirInks)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const CmykImage &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_cmyk_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeCmykImage(in, image));
    ASSERT_EQ(jpegTables(in).empty(), image.tablesMode == 0);
    /* passed through, the data decodes exactly as libtiff decodes it */
    {
        SCOPED_TRACE("-j");
        checkCmykStreams(scratch, in, scratch.add(prefix + "-j.pdf"), {"-j"},
                         0.5);
    }
    {
        SCOPED_TRACE("without -j");
        checkCmykStreams(scratch, in, scratch.add(prefix + ".pdf"), {}, 0.5);
    }
}

constexpr CmykImage kCmykJpegImages[] = {
    /* one strip, with JPEGTables or holding its own tables */
    {"Strip24x16", 24, 16, 0, 16, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    {"Strip24x16OwnTables", 24, 16, 0, 16, COMPRESSION_JPEG, 0},
    /* strips joined into one stream */
    {"Strips24x16", 24, 16, 0, 8, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    /* full tiles only */
    {"Tiles32x32", 32, 32, 16, 0, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    {"Tiles32x32OwnTables", 32, 32, 16, 0, COMPRESSION_JPEG, 0},
    /* a full tile and a right-edge tile */
    {"Tiles24x16", 24, 16, 16, 0, COMPRESSION_JPEG,
     JPEGTABLESMODE_QUANT | JPEGTABLESMODE_HUFF},
    {"Tiles24x16OwnTables", 24, 16, 16, 0, COMPRESSION_JPEG, 0},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegPassthroughCmyk,
                         testing::ValuesIn(kCmykJpegImages),
                         [](const testing::TestParamInfo<CmykImage> &info)
                         { return std::string(info.param.name); });

class Tiff2PdfJpegCmykEncoded : public testing::TestWithParam<CmykImage>
{
};

/* With -j, the samples of a CMYK image that is not JPEG-compressed are
 * encoded as JPEG by libtiff, which codes them as they are, as it codes
 * those of CMYK JPEG images (Tiff2PdfJpegPassthroughCmyk), and their image
 * dictionaries gave /ColorTransform 1 as well.  So did those of an RGB
 * image with four samples and no ExtraSamples, which tiff2pdf shows as
 * inverse CMYK. */
TEST_P(Tiff2PdfJpegCmykEncoded, StreamsShowTheirInks)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const CmykImage &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_jpeg_cmyk_encoded_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    ASSERT_TRUE(writeCmykImage(in, image));
    /* within the loss of the default JPEG quality */
    checkCmykStreams(scratch, in, scratch.add(prefix + ".pdf"), {"-j"}, 2.0);
}

constexpr CmykImage kCmykUncompressedImages[] = {
    {"Strips24x16", 24, 16, 0, 8, COMPRESSION_NONE, 0},
    /* a full tile and a right-edge tile */
    {"Tiles24x16", 24, 16, 16, 0, COMPRESSION_NONE, 0},
    {"InverseStrips24x16", 24, 16, 0, 8, COMPRESSION_NONE, 0, PHOTOMETRIC_RGB},
    {"InverseTiles24x16", 24, 16, 16, 0, COMPRESSION_NONE, 0, PHOTOMETRIC_RGB},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfJpegCmykEncoded,
                         testing::ValuesIn(kCmykUncompressedImages),
                         [](const testing::TestParamInfo<CmykImage> &info)
                         { return std::string(info.param.name); });

class Tiff2PdfYcbcrJpegSubsampling : public testing::TestWithParam<PackedYcbcr>
{
};

/* The JPEG data re-encoded with -j keeps the chroma subsampling of the
 * source, including in the partial right-edge tiles, which are cropped by
 * whole blocks.  Re-encoding from RGB would subsample 2x2 by default, and
 * so halve the chroma resolution of a 2x1 source (#1213); the OJPEG tests,
 * whose 2x1 strips are converted to RGB, guard against that. */
TEST_P(Tiff2PdfYcbcrJpegSubsampling, SourceSubsamplingIsKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_sub_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::vector<std::string> streams = imageStreams(slurpFile(out));
    ASSERT_EQ(streams.size(), 4u);
    for (size_t t = 0; t < streams.size(); t++)
    {
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(
            reinterpret_cast<const unsigned char *>(streams[t].data()),
            streams[t].size(), layout))
            << "image stream " << t;
        EXPECT_EQ(layout.subsampling[0], image.hs) << "image stream " << t;
        EXPECT_EQ(layout.subsampling[1], image.vs) << "image stream " << t;
    }
}

constexpr PackedYcbcr kSubsampledYcbcrImages[] = {
    {"Lzw11", 25, 21, 16, 1, 1, COMPRESSION_LZW},
    {"Lzw21", 25, 21, 16, 2, 1, COMPRESSION_LZW},
    {"Lzw22", 25, 21, 16, 2, 2, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegSubsampling,
                         testing::ValuesIn(kSubsampledYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

class Tiff2PdfYcbcrJpegConvertedSubsampling
    : public testing::TestWithParam<PackedYcbcr>
{
};

/* The same for an image converted to RGB, here for its ReferenceBlackWhite:
 * libjpeg subsamples the RGB with the factors of the source, not its
 * default of 2x2, in strips and in tiles. */
TEST_P(Tiff2PdfYcbcrJpegConvertedSubsampling, SourceSubsamplingIsKept)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_conv_sub_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth, true));
    const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
    ASSERT_EQ(result.exitCode, 0) << result.errors;

    const std::string pdf = slurpFile(out);
    /* the stream holds the YCbCr libjpeg made from the RGB */
    EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
    const std::vector<std::string> streams = imageStreams(pdf);
    ASSERT_EQ(streams.size(), image.tile != 0 ? 4u : 1u);
    for (size_t t = 0; t < streams.size(); t++)
    {
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(
            reinterpret_cast<const unsigned char *>(streams[t].data()),
            streams[t].size(), layout))
            << "image stream " << t;
        EXPECT_EQ(layout.subsampling[0], image.hs) << "image stream " << t;
        EXPECT_EQ(layout.subsampling[1], image.vs) << "image stream " << t;
    }
}

constexpr PackedYcbcr kConvertedSubsampledYcbcrImages[] = {
    {"Lzw11", 25, 21, 0, 1, 1, COMPRESSION_LZW},
    {"Lzw21", 25, 21, 0, 2, 1, COMPRESSION_LZW},
    {"LzwTiled11", 25, 21, 16, 1, 1, COMPRESSION_LZW},
    {"LzwTiled21", 25, 21, 16, 2, 1, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegConvertedSubsampling,
                         testing::ValuesIn(kConvertedSubsampledYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* libjpeg takes at most 10 blocks per MCU, so 4x4 subsampling (16 luma
 * blocks) cannot be kept: such an image is re-encoded with the default
 * subsampling instead of failing with "Sampling factors too large for
 * interleaved scan". */
TEST(Tiff2PdfYcbcrJpegSubsamplingLimit, FourByFourIsReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_sub_Lzw44";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Lzw44", 25, 21, 16, 4, 4, COMPRESSION_LZW};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
}

/* The same for a strip, whose samples would otherwise be re-encoded as
 * they are, needing no conversion for any other reason. */
TEST(Tiff2PdfYcbcrJpegSubsamplingLimit, FourByFourStripIsReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_sub_Lzw44Strip";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Lzw44Strip", 32, 32, 0, 4, 4, COMPRESSION_LZW};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"});
}

/* Images smaller than one subsampling block, which TIFF Technical Note #2
 * allows (the samples are padded to whole blocks).  With -j those that
 * need no conversion are re-encoded from their YCbCr samples, strips as
 * before #1213 sent every image through the RGB conversion, and tiles
 * cropped by whole blocks, where -j cropped through the blocks and wrote
 * noise before #1213. */
class Tiff2PdfYcbcrJpegSmall : public testing::TestWithParam<PackedYcbcr>
{
};

TEST_P(Tiff2PdfYcbcrJpegSmall, SmallerThanOneBlockIsReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_small_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Smooth));
    /* the reference decodes the strip; the tiled image has one full tile
     * whose samples the strip twin holds in the same order */
    PackedYcbcr strip = image;
    strip.tile = 0;
    const std::string twin = scratch.add(prefix + "-strip.tiff");
    ASSERT_TRUE(writePackedYcbcr(twin, strip, YcbcrPattern::Smooth));
    const std::optional<DecodedImage> expected = decodePackedYcbcr(twin);
    ASSERT_TRUE(expected.has_value());
    /* the control: the RGBA interface reads the image as the reference
     * does (#1226) */
    std::string error;
    const std::optional<DecodedImage> rgba = decodeRGBA(in, 0, &error);
    ASSERT_TRUE(rgba.has_value()) << error;
    EXPECT_TRUE(tifftest::imagesIdentical(*expected, *rgba));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 1.5, expected);
}

constexpr PackedYcbcr kSmallYcbcrImages[] = {
    {"Lzw1x16", 1, 16, 0, 2, 2, COMPRESSION_LZW},
    {"Lzw16x1", 16, 1, 0, 2, 2, COMPRESSION_LZW},
    {"Lzw1x1", 1, 1, 0, 2, 2, COMPRESSION_LZW},
    {"Lzw3x16Sub42", 3, 16, 0, 4, 2, COMPRESSION_LZW},
    /* one full tile, which needs no cropping */
    {"LzwTiled16x1", 16, 1, 16, 2, 2, COMPRESSION_LZW},
    /* one partial right-edge tile, cropped to its first block column */
    {"LzwTiled1x16", 1, 16, 16, 2, 2, COMPRESSION_LZW},
    {"LzwTiled3x5Sub42", 3, 5, 16, 4, 2, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegSmall,
                         testing::ValuesIn(kSmallYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* An image smaller than one block that needs the RGB conversion, here for
 * its ReferenceBlackWhite, converts to its level, 30, with and without -j.
 * Before #1213 -j re-encoded its samples and lost the ReferenceBlackWhite
 * (RGB 80); after it, the RGBA interface refused the image both ways
 * (#1226). */
TEST(Tiff2PdfYcbcrJpegSmallConverted, ConvertsToItsLevel)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string prefix = "tool_tiff2pdf_ycbcr_small_rbw";
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const PackedYcbcr image = {"Lzw1x16Rbw", 1, 16, 0, 2, 2, COMPRESSION_LZW};
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Flat, true));

    /* -j: the RGB conversion, whose YCbCr DCTDecode converts */
    {
        const ToolResult result =
            runTool("tiff2pdf", {"-j", "-q", "100", "-o", out, in});
        EXPECT_FALSE(result.signalled) << result.errors;
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::string pdf = slurpFile(out);
        EXPECT_TRUE(tifftest::contains(pdf, "/ColorTransform 1"));
        const std::vector<std::string> streams = imageStreams(pdf);
        ASSERT_EQ(streams.size(), 1u);
        const auto *jpeg =
            reinterpret_cast<const unsigned char *>(streams[0].data());
        StripLayout layout;
        ASSERT_TRUE(readJpegFrame(jpeg, streams[0].size(), layout));
        const std::string wrapped = scratch.add(prefix + "-wrapped.tiff");
        ASSERT_TRUE(wrapJpegStream(wrapped, layout, jpeg, streams[0].size()));
        std::string error;
        const std::optional<DecodedImage> actual =
            decodeRGBA(wrapped, 0, &error);
        ASSERT_TRUE(actual.has_value()) << error;
        ASSERT_EQ(actual->pixels.size(), 16u);
        for (size_t i = 0; i < actual->pixels.size(); i++)
        {
            const uint32_t q = actual->pixels[i];
            for (const uint32_t channel :
                 {TIFFGetR(q), TIFFGetG(q), TIFFGetB(q)})
            {
                EXPECT_NEAR(channel, 30, 1) << "-j pixel " << i;
            }
        }
    }

    /* without -j: uncompressed RGB */
    {
        const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
        EXPECT_FALSE(result.signalled) << result.errors;
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::string pdf = slurpFile(out);
        EXPECT_TRUE(tifftest::contains(pdf, "/DeviceRGB"));
        const std::vector<std::string> streams = imageStreams(pdf);
        ASSERT_EQ(streams.size(), 1u);
        const size_t samples = size_t{16} * 3; /* 1x16 RGB */
        ASSERT_GE(streams[0].size(), samples);
        for (size_t i = 0; i < samples; i++)
        {
            EXPECT_NEAR(static_cast<unsigned char>(streams[0][i]), 30, 1)
                << "sample " << i;
        }
    }
}

class Tiff2PdfYcbcrJpegSaturated : public testing::TestWithParam<PackedYcbcr>
{
};

/* The review of !1205: the RGB conversion clips colours outside the RGB
 * gamut pixel by pixel, and libjpeg then subsamples the chroma of the
 * clipped pixels, which is not that of the source: at -q 100 the image of
 * luma alternating 15 and 235 with Cb = 220 and Cr = 230 was 7.17 levels
 * off.  Images that need no conversion are re-encoded from their YCbCr
 * samples, which keep the chroma, and so are partial right-edge tiles,
 * cropped by whole blocks: a partial tile sent the whole image through
 * the conversion, also 7.17 off.  Only the images that need the conversion
 * for their colour tags, OJPEG, 4x4 subsampling or RowsPerStrip still pay
 * this cost. */
TEST_P(Tiff2PdfYcbcrJpegSaturated, ChromaIsKeptAtFullQuality)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const PackedYcbcr &image = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix =
        std::string("tool_tiff2pdf_ycbcr_sat_") + image.name;
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    ASSERT_TRUE(writePackedYcbcr(in, image, YcbcrPattern::Saturated));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 0.5);
}

constexpr PackedYcbcr kSaturatedYcbcrImages[] = {
    {"LzwStrip22", 32, 32, 0, 2, 2, COMPRESSION_LZW},
    {"LzwTiledFull22", 32, 32, 16, 2, 2, COMPRESSION_LZW},
    /* one full and one partial right-edge tile */
    {"LzwTiledPartial22", 24, 16, 16, 2, 2, COMPRESSION_LZW},
};

INSTANTIATE_TEST_SUITE_P(Images, Tiff2PdfYcbcrJpegSaturated,
                         testing::ValuesIn(kSaturatedYcbcrImages),
                         [](const testing::TestParamInfo<PackedYcbcr> &info)
                         { return std::string(info.param.name); });

/* The samples of separate-plane YCbCr are not packed blocks, so the crop of
 * the partial right-edge tiles by whole subsampling blocks (#1213), which
 * is for contiguous data, must not take them, with or without -j.  It did,
 * and failed with "Can't crop tile" when the subsampling does not divide
 * the tile, here 3x1 in 16x16 tiles, which tiff2pdf converted before.
 * tiff2pdf does not convert separate-plane YCbCr correctly in any mode
 * (#1232); the test checks only that its edge tiles take the crop they took
 * before. */
TEST(Tiff2PdfYcbcrSeparate, EdgeTilesAreNotCroppedAsPackedBlocks)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_separate.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_separate.pdf");
    {
        TIFF *tif = TIFFOpen(in.c_str(), "w");
        ASSERT_NE(tif, nullptr);
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 40);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 40);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE);
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, 3, 1);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
        const tmsize_t size = TIFFTileSize(tif);
        ASSERT_GT(size, 0);
        std::vector<unsigned char> samples(static_cast<size_t>(size), 128);
        bool written = true;
        for (ttile_t t = 0; t < TIFFNumberOfTiles(tif); t++)
        {
            written = written && TIFFWriteEncodedTile(tif, t, samples.data(),
                                                      size) == size;
        }
        TIFFClose(tif);
        ASSERT_TRUE(written);
    }
    const auto check = [&](const std::vector<std::string> &args)
    {
        const ToolResult result = runTool("tiff2pdf", args);
        EXPECT_FALSE(result.signalled) << result.errors;
        EXPECT_EQ(result.exitCode, 0) << result.errors;
        EXPECT_FALSE(tifftest::contains(result.errors, "Can't crop tile"))
            << result.errors;
    };
    check({"-o", out, in});
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        check({"-j", "-o", out, in});
    }
}

/* The sampling factors of every component in the SOF marker of the
 * baseline JPEG stream @p jpeg, as {horizontal, vertical} pairs. */
testing::AssertionResult
jpegSamplingFactors(const std::string &jpeg,
                    std::vector<std::pair<int, int>> &factors)
{
    const auto *d = reinterpret_cast<const unsigned char *>(jpeg.data());
    const size_t len = jpeg.size();
    for (size_t i = 2; i + 9 < len;)
    {
        if (d[i] != 0xff || d[i + 1] == 0xda)
        {
            break;
        }
        const size_t seglen = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (d[i + 1] == 0xc0 || d[i + 1] == 0xc1)
        {
            const size_t ncomp = d[i + 9];
            if (seglen != 8 + 3 * ncomp || i + 2 + seglen > len)
            {
                return testing::AssertionFailure() << "malformed SOF marker";
            }
            factors.clear();
            for (size_t c = 0; c < ncomp; c++)
            {
                const unsigned char hv = d[i + 11 + 3 * c];
                factors.emplace_back(hv >> 4, hv & 0x0f);
            }
            return testing::AssertionSuccess();
        }
        i += 2 + seglen;
    }
    return testing::AssertionFailure() << "no baseline SOF marker";
}

class Tiff2PdfYcbcrSubsamplingTag : public testing::TestWithParam<bool>
{
};

/* YCbCrSubsampling values other than 1, 2 and 4, which TIFF does not
 * allow, are not passed to the JPEG encoder (the review of !1205).  libtiff
 * refuses to open contiguous YCbCr with such values, but not separate-plane
 * YCbCr, which tiff2pdf -j re-encodes from its samples, and whose
 * subsampling it copied to the output unchecked.  That did not change the
 * output, since only the first plane is encoded, as one component:
 * tiff2pdf does not convert separate-plane YCbCr correctly (#1232, see
 * Tiff2PdfYcbcrSeparate above), and this test does not pin that.  So the
 * test passes without the check too: it pins that the conversion succeeds
 * and that every component is sampled as TIFF and libjpeg allow, and,
 * under UBSan, that the factors are checked before they are multiplied,
 * since 65535 squared overflows int. */
TEST_P(Tiff2PdfYcbcrSubsamplingTag, InvalidValuesConvert)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    const bool tiled = GetParam();
    tifftest::ScratchFiles scratch;
    const std::string prefix = std::string("tool_tiff2pdf_ycbcr_sub_tag_") +
                               (tiled ? "tiled" : "strip");
    const std::string in = scratch.add(prefix + ".tiff");
    const std::string out = scratch.add(prefix + ".pdf");
    const uint16_t kInvalid[][2] = {{3, 2}, {8, 1}, {1, 3}, {65535, 65535}};
    for (const auto &sub : kInvalid)
    {
        SCOPED_TRACE(testing::Message()
                     << "YCbCrSubsampling " << sub[0] << "," << sub[1]);
        {
            TIFF *tif = TIFFOpen(in.c_str(), "w");
            ASSERT_NE(tif, nullptr);
            TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 32);
            TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 32);
            TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
            TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3);
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
            TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE);
            TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, sub[0], sub[1]);
            TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
            if (tiled)
            {
                TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16);
                TIFFSetField(tif, TIFFTAG_TILELENGTH, 16);
            }
            else
            {
                TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 32);
            }
            const tmsize_t size =
                tiled ? TIFFTileSize(tif) : TIFFStripSize(tif);
            ASSERT_GT(size, 0);
            std::vector<unsigned char> samples(static_cast<size_t>(size), 128);
            const uint32_t count =
                tiled ? TIFFNumberOfTiles(tif) : TIFFNumberOfStrips(tif);
            bool written = true;
            for (uint32_t s = 0; s < count; s++)
            {
                written =
                    written &&
                    (tiled ? TIFFWriteEncodedTile(tif, s, samples.data(), size)
                           : TIFFWriteEncodedStrip(tif, s, samples.data(),
                                                   size)) == size;
            }
            TIFFClose(tif);
            ASSERT_TRUE(written);
        }
        const ToolResult result = runTool("tiff2pdf", {"-j", "-o", out, in});
        EXPECT_FALSE(result.signalled) << result.errors;
        ASSERT_EQ(result.exitCode, 0) << result.errors;
        const std::vector<std::string> streams = imageStreams(slurpFile(out));
        ASSERT_EQ(streams.size(), tiled ? 4u : 1u);
        for (size_t t = 0; t < streams.size(); t++)
        {
            std::vector<std::pair<int, int>> factors;
            ASSERT_TRUE(jpegSamplingFactors(streams[t], factors))
                << "image stream " << t;
            int blocks = 0;
            for (const auto &[h, v] : factors)
            {
                EXPECT_TRUE(h == 1 || h == 2 || h == 4)
                    << "image stream " << t << ": horizontal factor " << h;
                EXPECT_TRUE(v == 1 || v == 2 || v == 4)
                    << "image stream " << t << ": vertical factor " << v;
                blocks += h * v;
            }
            EXPECT_LE(blocks, 10) << "image stream " << t;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Layouts, Tiff2PdfYcbcrSubsamplingTag, testing::Bool(),
                         [](const testing::TestParamInfo<bool> &info)
                         {
                             return std::string(info.param ? "Tiled" : "Strip");
                         });

/* DCTDecode assumes the JFIF coefficients, so an image with others is
 * converted to RGB, whatever its layout. */
TEST(Tiff2PdfYcbcrJpegCoefficients, OtherCoefficientsAreApplied)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_709.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_709.pdf");
    const PackedYcbcr image = {"Lzw709", 25, 21, 0, 2, 2, COMPRESSION_LZW};
    const float rec709[3] = {0.2126F, 0.7152F, 0.0722F};
    ASSERT_TRUE(
        writePackedYcbcr(in, image, YcbcrPattern::Smooth, false, rec709));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 2.5);
    /* the stream holds the YCbCr libjpeg made from the RGB */
    EXPECT_TRUE(tifftest::contains(slurpFile(out), "/ColorTransform 1"));
}

/* A RowsPerStrip that is not a multiple of the vertical subsampling, which
 * Technical Note #2 forbids, leaves a partial block row in each strip, so
 * the strips cannot be joined as packed samples: such an image is
 * converted to RGB. */
TEST(Tiff2PdfYcbcrJpegStrips, UnalignedRowsPerStripIsConverted)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_LZW, "LZW");
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_ycbcr_rps5.tiff");
    const std::string out = scratch.add("tool_tiff2pdf_ycbcr_rps5.pdf");
    const PackedYcbcr image = {"LzwRps5", 25, 21, 0, 2, 2, COMPRESSION_LZW};
    ASSERT_TRUE(
        writePackedYcbcr(in, image, YcbcrPattern::Smooth, false, nullptr, 5));
    checkJpegTiles(scratch, in, out, {"-j", "-q", "100"}, 3.0);
    /* the stream holds the YCbCr libjpeg made from the RGB */
    EXPECT_TRUE(tifftest::contains(slurpFile(out), "/ColorTransform 1"));
}

} /* namespace */

/* ---------------------- command-line argument tests ---------------------- */
/* The rows of the argument matrix in tool_cli.h that apply to tiff2pdf. */

namespace
{
const char *const kCliUsage = "usage:  tiff2pdf [options] input.tiff";
} // namespace

TEST(Tiff2PdfCli, NoArgumentsShowsUsageAndFails)
{
    const ToolResult result = runTool("tiff2pdf", {});
    EXPECT_TRUE(
        tifftest::showsUsage(result, 1, tifftest::Stream::Err, kCliUsage));
    EXPECT_TRUE(tifftest::contains(result.errors, "No input file specified"))
        << result.errors;
}

TEST(Tiff2PdfCli, HelpPrintsUsageOnStdoutAndSucceeds)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2pdf", {"-h"}), 0,
                                     tifftest::Stream::Out, kCliUsage));
}

TEST(Tiff2PdfCli, UnknownOptionShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiff2pdf", {"-Q", imagePath("minisblack-1c-8b.tiff")}), 1,
        tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2PdfCli, MissingOptionValueShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2pdf", {"-o"}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2PdfCli, UnknownPaperSizeFails)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_cli_paper_out.pdf");
    const ToolResult result =
        runTool("tiff2pdf",
                {"-p", "bogus", "-o", out, imagePath("minisblack-1c-8b.tiff")});
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(tifftest::contains(result.errors, "Unknown paper size BOGUS"))
        << result.errors;
    EXPECT_FALSE(tifftest::fileExists(out));
}

TEST(Tiff2PdfCli, SuccessfulRunIsQuiet)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_cli_quiet_out.pdf");
    const ToolResult result =
        runTool("tiff2pdf", {"-o", out, imagePath("minisblack-1c-8b.tiff")});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << result.errors;
}

namespace
{

/* Write @p pages 8-bit greyscale 32x32 pages to @p path, tiled 16x16
 * when @p tiled, else in one strip. */
void writeGreyPages(const std::string &path, int pages, bool tiled)
{
    constexpr uint32_t kSide = 32;
    constexpr uint32_t kTile = 16;
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    ASSERT_NE(tif, nullptr) << path;
    for (int page = 0; page < pages; page++)
    {
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kSide);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kSide);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
        TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        std::vector<uint8_t> data(static_cast<size_t>(kSide) * kSide);
        for (size_t i = 0; i < data.size(); i++)
        {
            data[i] = static_cast<uint8_t>(i + static_cast<size_t>(page));
        }
        if (tiled)
        {
            TIFFSetField(tif, TIFFTAG_TILEWIDTH, kTile);
            TIFFSetField(tif, TIFFTAG_TILELENGTH, kTile);
            std::vector<uint8_t> tile(static_cast<size_t>(kTile) * kTile);
            for (uint32_t ty = 0; ty < kSide; ty += kTile)
            {
                for (uint32_t tx = 0; tx < kSide; tx += kTile)
                {
                    for (uint32_t y = 0; y < kTile; y++)
                    {
                        for (uint32_t x = 0; x < kTile; x++)
                        {
                            tile[static_cast<size_t>(y) * kTile + x] =
                                data[static_cast<size_t>(ty + y) * kSide + tx +
                                     x];
                        }
                    }
                    ASSERT_EQ(TIFFWriteTile(tif, tile.data(), tx, ty, 0, 0),
                              static_cast<tmsize_t>(tile.size()));
                }
            }
        }
        else
        {
            TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kSide);
            ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, data.data(),
                                            static_cast<tmsize_t>(data.size())),
                      static_cast<tmsize_t>(data.size()));
        }
        ASSERT_EQ(TIFFWriteDirectory(tif), 1);
    }
    TIFFClose(tif);
}

} // namespace

TEST(Tiff2PdfConvert, MultiPageInputIsQuiet)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_multi_in.tif");
    const std::string out = scratch.add("tool_tiff2pdf_multi_out.pdf");
    writeGreyPages(in, 2, false);
    const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << result.errors;
    EXPECT_TRUE(tifftest::contains(slurpFile(out), "/Count 2")) << out;
}

TEST(Tiff2PdfConvert, TiledInputIsQuiet)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tiled_in.tif");
    const std::string out = scratch.add("tool_tiff2pdf_tiled_out.pdf");
    writeGreyPages(in, 2, true);
    const ToolResult result = runTool("tiff2pdf", {"-o", out, in});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(result.signalled);
    EXPECT_TRUE(result.errors.empty()) << result.errors;
    const std::string pdf = slurpFile(out);
    EXPECT_TRUE(tifftest::contains(pdf, "/Count 2")) << out;
    /* One image XObject per tile: 2 pages of 4 tiles. */
    size_t images = 0;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos;
         at = pdf.find("/Subtype /Image", at + 1))
    {
        images++;
    }
    EXPECT_EQ(images, 8u);
}

TEST(Tiff2PdfCli, TwoInputsShowUsageAndFail)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_cli_two_out.pdf");
    const ToolResult result =
        runTool("tiff2pdf", {"-o", out, imagePath("minisblack-1c-8b.tiff"),
                             imagePath("minisblack-1c-8b.tiff")});
    EXPECT_TRUE(
        tifftest::showsUsage(result, 1, tifftest::Stream::Err, kCliUsage));
    EXPECT_TRUE(
        tifftest::contains(result.errors, "No support for multiple input"))
        << result.errors;
}

TEST(Tiff2PdfCli, MissingInputFails)
{
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_cli_missing_out.pdf");
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2pdf", {"-o", out, "tool_tiff2pdf_cli_no_such.tif"}), 1,
        "Can't open input file tool_tiff2pdf_cli_no_such.tif"));
}

TEST(Tiff2PdfCli, NonTiffInputFails)
{
    tifftest::ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiff2pdf_cli_junk.tif");
    const std::string out = scratch.add("tool_tiff2pdf_cli_junk_out.pdf");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    EXPECT_TRUE(tifftest::failsWith(runTool("tiff2pdf", {"-o", out, junk}), 1,
                                    "Not a TIFF"));
}

TEST(Tiff2PdfCli, UnwritableOutputFails)
{
    EXPECT_TRUE(tifftest::failsWith(
        runTool("tiff2pdf", {"-o", "tool_tiff2pdf_cli_no_such_dir/out.pdf",
                             imagePath("minisblack-1c-8b.tiff")}),
        1, "Can't open output file"));
}

TEST(Tiff2PdfCli, FailedWriteFails)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2pdf_full_out.pdf");
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiff2pdf", {"-o", out, imagePath("minisblack-1c-8b.tiff")}, out,
        true));
}

/* A numeric option argument that is not a number, has trailing
 * characters, or does not fit its type, is rejected rather than taken as
 * a different value. */
TEST(Tiff2PdfCli, InvalidNumbersShowUsageAndFail)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-q", "abc"}, {"-q", "65536"}, {"-x", "300dpi"},
        {"-y", ""},    {"-w", "8.5x"},  {"-l", "11in"}};
    for (const auto &args : cases)
    {
        std::vector<std::string> argv = args;
        argv.emplace_back("-o");
        argv.emplace_back("out.pdf");
        argv.emplace_back(imagePath("minisblack-1c-8b.tiff"));
        EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2pdf", argv), 1,
                                         tifftest::Stream::Err, kCliUsage))
            << args[0] << " " << args[1];
    }
}

/* ------------------------------------------------------------------------
 * Pins of the options, image classes, colour metadata, page geometry,
 * document structure and limits, taken before tiff2pdf is split into
 * modules.  Each test writes its own input, so they describe what the tool
 * does, including behaviour that looks wrong (marked TODO(maintainer)).
 * ------------------------------------------------------------------------ */

namespace
{

/* The layout of a test image.  The samples are a fixed byte pattern. */
struct Img
{
    uint32_t width = 16;
    uint32_t length = 12;
    uint16_t bps = 8;
    uint16_t spp = 1;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint32_t tileWidth = 0; /* 0 for strips */
    uint32_t tileLength = 0;
    uint32_t rowsPerStrip = 0; /* 0 for a single strip */
    uint16_t compression = COMPRESSION_NONE;
    bool smooth = false; /* gentle gradients, for lossy compression */
};

using TagSetup = std::function<void(TIFF *)>;

size_t rowBytes(uint32_t width, uint16_t spp, uint16_t bps)
{
    return (static_cast<size_t>(width) * spp * bps + 7) / 8;
}

/* The contiguous, byte-aligned rows of @p image. */
std::vector<uint8_t> patternSamples(const Img &image)
{
    std::vector<uint8_t> data(rowBytes(image.width, image.spp, image.bps) *
                              image.length);
    for (size_t i = 0; i < data.size(); i++)
    {
        data[i] = static_cast<uint8_t>(i * 7 + 3);
    }
    if (image.smooth)
    {
        /* For 8-bit samples only.  Each channel is a gradient of its own,
         * 20 above the previous one, and stays below 128, so that a changed
         * sign bit or channel order shows clearly. */
        for (size_t i = 0; i < data.size(); i++)
        {
            const size_t channel = i % image.spp;
            const size_t pixel = i / image.spp;
            data[i] = static_cast<uint8_t>(
                40 + 20 * channel + pixel % image.width + pixel / image.width);
        }
    }
    return data;
}

/* Write the current directory of @p tif, which must have been opened for
 * writing.  Separate planes are only supported for 8-bit strips, tiles only
 * for tile widths that fall on byte boundaries. */
testing::AssertionResult writeDirectoryImage(TIFF *tif, const Img &image,
                                             const TagSetup &setup)
{
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, image.bps);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, image.spp);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, image.planar);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, image.compression);
    if (setup)
    {
        setup(tif);
    }
    const std::vector<uint8_t> data = patternSamples(image);
    const size_t row = rowBytes(image.width, image.spp, image.bps);
    bool ok = true;
    if (image.tileWidth != 0)
    {
        TIFFSetField(tif, TIFFTAG_TILEWIDTH, image.tileWidth);
        TIFFSetField(tif, TIFFTAG_TILELENGTH, image.tileLength);
        const uint16_t planes =
            image.planar == PLANARCONFIG_SEPARATE ? image.spp : 1;
        const uint16_t perTile = static_cast<uint16_t>(image.spp / planes);
        const size_t tileRow = rowBytes(image.tileWidth, perTile, image.bps);
        uint32_t index = 0;
        for (uint16_t plane = 0; plane < planes; plane++)
        {
            for (uint32_t ty = 0; ty < image.length; ty += image.tileLength)
            {
                for (uint32_t tx = 0; tx < image.width; tx += image.tileWidth)
                {
                    std::vector<uint8_t> tile(tileRow * image.tileLength, 0);
                    for (uint32_t y = 0;
                         y < image.tileLength && ty + y < image.length; y++)
                    {
                        const uint8_t *src = data.data() + (ty + y) * row;
                        uint8_t *dst = tile.data() + y * tileRow;
                        if (planes == 1)
                        {
                            const size_t x0 =
                                rowBytes(tx, image.spp, image.bps);
                            std::copy_n(src + x0, std::min(tileRow, row - x0),
                                        dst);
                        }
                        else
                        {
                            for (uint32_t x = 0;
                                 x < image.tileWidth && tx + x < image.width;
                                 x++)
                            {
                                dst[x] = src[static_cast<size_t>(tx + x) *
                                                 image.spp +
                                             plane];
                            }
                        }
                    }
                    ok = ok && TIFFWriteEncodedTile(
                                   tif, index++, tile.data(),
                                   static_cast<tmsize_t>(tile.size())) >= 0;
                }
            }
        }
    }
    else
    {
        const uint32_t rps =
            image.rowsPerStrip != 0 ? image.rowsPerStrip : image.length;
        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rps);
        uint32_t index = 0;
        const uint16_t planes =
            image.planar == PLANARCONFIG_SEPARATE ? image.spp : 1;
        for (uint16_t plane = 0; plane < planes; plane++)
        {
            for (uint32_t y0 = 0; y0 < image.length; y0 += rps)
            {
                const uint32_t rows = std::min(rps, image.length - y0);
                std::vector<uint8_t> strip;
                if (planes == 1)
                {
                    strip.assign(
                        data.begin() + static_cast<std::ptrdiff_t>(y0 * row),
                        data.begin() +
                            static_cast<std::ptrdiff_t>((y0 + rows) * row));
                }
                else
                {
                    std::vector<uint8_t> one(
                        static_cast<size_t>(rows) *
                        rowBytes(image.width, 1, image.bps));
                    for (size_t i = 0; i < one.size(); i++)
                    {
                        /* Only 8-bit planes hold the samples of the pattern;
                         * other depths are for images that are refused. */
                        one[i] = data[(y0 * row + i * image.spp + plane) %
                                      data.size()];
                    }
                    strip = std::move(one);
                }
                ok = ok && TIFFWriteEncodedStrip(
                               tif, index++, strip.data(),
                               static_cast<tmsize_t>(strip.size())) >= 0;
            }
        }
    }
    if (!ok)
    {
        return testing::AssertionFailure() << "cannot write image data";
    }
    return testing::AssertionSuccess();
}

/* A directory of a multi-page file. */
struct Page
{
    Img image;
    TagSetup setup;
};

testing::AssertionResult writePages(const std::string &path,
                                    const std::vector<Page> &pages)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    testing::AssertionResult result = testing::AssertionSuccess();
    for (const Page &page : pages)
    {
        result = writeDirectoryImage(tif, page.image, page.setup);
        if (result && TIFFWriteDirectory(tif) != 1)
        {
            result = testing::AssertionFailure() << "cannot write directory";
        }
        if (!result)
        {
            break;
        }
    }
    TIFFClose(tif);
    return result;
}

testing::AssertionResult writeImage(const std::string &path, const Img &image,
                                    const TagSetup &setup = TagSetup())
{
    return writePages(path, {{image, setup}});
}

/* One tiff2pdf run: the result and the PDF it left, if any. */
struct Conversion
{
    ToolResult result;
    std::string pdf;
};

/* Run tiff2pdf with @p options on @p input, writing to a scratch PDF. */
Conversion convert(tifftest::ScratchFiles &scratch, const std::string &prefix,
                   const std::vector<std::string> &options,
                   const std::string &input)
{
    const std::string out = scratch.add(prefix + ".pdf");
    std::vector<std::string> args = options;
    args.emplace_back("-o");
    args.push_back(out);
    args.push_back(input);
    Conversion conversion;
    conversion.result = runTool("tiff2pdf", args);
    conversion.pdf = slurpFile(out);
    return conversion;
}

/* Write @p image and convert it, expecting success. */
Conversion convertImage(tifftest::ScratchFiles &scratch,
                        const std::string &prefix, const Img &image,
                        const std::vector<std::string> &options,
                        const TagSetup &setup = TagSetup())
{
    const std::string in = scratch.add(prefix + ".tiff");
    const testing::AssertionResult written = writeImage(in, image, setup);
    EXPECT_TRUE(written);
    Conversion conversion = convert(scratch, prefix, options, in);
    EXPECT_FALSE(conversion.result.signalled) << conversion.result.errors;
    return conversion;
}

/* Every text following @p key in @p pdf up to the next newline. */
std::vector<std::string> pdfValues(const std::string &pdf,
                                   const std::string &key)
{
    std::vector<std::string> values;
    for (size_t at = pdf.find(key); at != std::string::npos;
         at = pdf.find(key, at + 1))
    {
        const size_t begin = at + key.size();
        values.push_back(pdf.substr(begin, pdf.find('\n', begin) - begin));
    }
    return values;
}

std::string pdfValue(const std::string &pdf, const std::string &key)
{
    const std::vector<std::string> values = pdfValues(pdf, key);
    return values.empty() ? std::string("(absent)") : values.front();
}

/* The MediaBox of each page. */
std::vector<std::string> mediaBoxes(const std::string &pdf)
{
    return pdfValues(pdf, "/MediaBox ");
}

/* The /ColorSpace of the first image XObject, with runs of white space
 * collapsed to one space. */
std::string colorSpaceOf(const std::string &pdf)
{
    const size_t at = pdf.find("/ColorSpace ");
    if (at == std::string::npos)
    {
        return "(absent)";
    }
    size_t end = pdf.find(" >>\nstream", at);
    for (const char *next : {"/Interpolate", "/Decode [", "/Filter"})
    {
        end = std::min(end, pdf.find(next, at));
    }
    std::string text;
    for (size_t i = at + 12; i < end && i < pdf.size(); i++)
    {
        if (std::isspace(static_cast<unsigned char>(pdf[i])))
        {
            if (!text.empty() && text.back() != ' ')
            {
                text += ' ';
            }
        }
        else
        {
            text += pdf[i];
        }
    }
    while (!text.empty() && text.back() == ' ')
    {
        text.pop_back();
    }
    return text;
}

/* The data of the stream whose dictionary contains @p marker, or of the
 * stream of the object after it, without the trailing newline. */
std::string streamAfter(const std::string &pdf, const std::string &marker)
{
    size_t at = pdf.find(marker);
    if (at == std::string::npos)
    {
        return "(absent)";
    }
    at = pdf.find("stream\n", at);
    const size_t end = pdf.find("\nendstream", at);
    if (at == std::string::npos || end == std::string::npos)
    {
        return "(absent)";
    }
    return pdf.substr(at + 7, end - at - 7);
}

/* The uncompressed data of every image XObject. */
std::vector<std::string> imageData(const std::string &pdf)
{
    std::vector<std::string> data = imageStreams(pdf);
    for (std::string &stream : data)
    {
        if (!stream.empty() && stream.back() == '\n')
        {
            stream.pop_back();
        }
    }
    return data;
}

std::string asString(const std::vector<uint8_t> &bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

/* -------------------------- image classes --------------------------- */

/* What the tool does to the samples of an image when it decodes it. */
enum class Convert
{
    None,
    DropAlpha,       /* the first three samples */
    AddInverseAlpha, /* each colour plus 255 - alpha, modulo 256 */
    FlipLabSigns     /* a* and b* from signed to offset binary */
};

std::vector<uint8_t> converted(const std::vector<uint8_t> &data,
                               Convert conversion)
{
    if (conversion == Convert::None)
    {
        return data;
    }
    const size_t in = conversion == Convert::FlipLabSigns ? 3 : 4;
    std::vector<uint8_t> out(data.size() / in * 3);
    for (size_t p = 0; p < data.size() / in; p++)
    {
        for (size_t c = 0; c < 3; c++)
        {
            uint8_t value = data[p * in + c];
            if (conversion == Convert::AddInverseAlpha)
            {
                value = static_cast<uint8_t>(value + 255 - data[p * in + 3]);
            }
            else if (conversion == Convert::FlipLabSigns && c != 0)
            {
                value = static_cast<uint8_t>(value ^ 0x80);
            }
            out[p * 3 + c] = value;
        }
    }
    return out;
}

/* A palette whose entry i is (i, 255 - i, 3i), stored as 16-bit values
 * (scaled by 257) or as 8-bit ones. */
void setColorMap(TIFF *tif, uint16_t bps, uint16_t scale)
{
    const size_t count = static_cast<size_t>(1) << bps;
    std::vector<uint16_t> r(count);
    std::vector<uint16_t> g(count);
    std::vector<uint16_t> b(count);
    for (size_t i = 0; i < count; i++)
    {
        r[i] = static_cast<uint16_t>((i & 0xff) * scale);
        g[i] = static_cast<uint16_t>((255 - (i & 0xff)) * scale);
        b[i] = static_cast<uint16_t>(((i * 3) & 0xff) * scale);
    }
    TIFFSetField(tif, TIFFTAG_COLORMAP, r.data(), g.data(), b.data());
}

std::string paletteTable(uint16_t bps)
{
    std::string table;
    for (size_t i = 0; i < (static_cast<size_t>(1) << bps); i++)
    {
        table += static_cast<char>(i & 0xff);
        table += static_cast<char>(255 - (i & 0xff));
        table += static_cast<char>((i * 3) & 0xff);
    }
    return table;
}

/* One row of the image-class matrix. */
struct ImageClass
{
    std::string name;
    Img image;
    uint16_t extraSample; /* 0xffff for no ExtraSamples tag */
    const char *colorSpace;
    Convert conversion;
    const char *decode;    /* "" for no /Decode array */
    const char *warning;   /* "" for a quiet run */
    const char *jpegError; /* "" if -j succeeds */
    int colorTransform;    /* of the -j output */
    int bitsPerComponent;
};

void PrintTo(const ImageClass &image, std::ostream *os) { *os << image.name; }

constexpr uint16_t kNoExtra = 0xffff;

ImageClass imageClass(const std::string &name, uint16_t photometric,
                      uint16_t bps, uint16_t spp, const char *colorSpace)
{
    Img image;
    image.photometric = photometric;
    image.bps = bps;
    image.spp = spp;
    return {name, image, kNoExtra, colorSpace, Convert::None,
            "",   "",    "",       1,          bps};
}

const char *const kD50Lab127 =
    "[/Lab << /WhitePoint [0.9643 1.0000 0.8251] /Range [-127 127 -127 127] "
    ">>]";
const char *const kD50LabIcc =
    "[/Lab << /WhitePoint [0.9643 1.0000 0.8251] /Range [0 255 0 255] >>]";
const char *const kD50LabItu =
    "[/Lab << /WhitePoint [0.9643 1.0000 0.8251] /Range [-85 85 -75 124] >>]";

std::vector<ImageClass> imageClasses()
{
    std::vector<ImageClass> classes;
    auto add = [&classes](const ImageClass &c) { classes.push_back(c); };

    ImageClass c = imageClass("BilevelMinIsWhite", PHOTOMETRIC_MINISWHITE, 1, 1,
                              "/DeviceGray");
    add(c);
    c = imageClass("BilevelMinIsBlack", PHOTOMETRIC_MINISBLACK, 1, 1,
                   "/DeviceGray");
    add(c);
    c = imageClass("Grey2", PHOTOMETRIC_MINISBLACK, 2, 1, "/DeviceGray");
    c.jpegError = "BitsPerSample 2 not allowed for JPEG";
    add(c);
    c = imageClass("Grey4", PHOTOMETRIC_MINISBLACK, 4, 1, "/DeviceGray");
    c.jpegError = "BitsPerSample 4 not allowed for JPEG";
    add(c);
    c = imageClass("Grey8", PHOTOMETRIC_MINISBLACK, 8, 1, "/DeviceGray");
    add(c);
    c = imageClass("Grey8MinIsWhite", PHOTOMETRIC_MINISWHITE, 8, 1,
                   "/DeviceGray");
    c.decode = "/Decode [ 1 0 ]";
    add(c);
    c = imageClass("Palette4", PHOTOMETRIC_PALETTE, 4, 1,
                   "[ /Indexed /DeviceRGB 15 7 0 R ]");
    /* TODO(maintainer): cite the issue number once filed.  A 4-bit palette
     * is not expanded to RGB for -j, which then fails. */
    c.jpegError = "sample_count * component_count > t2p->tiff_datasize";
    add(c);
    c = imageClass("Palette8", PHOTOMETRIC_PALETTE, 8, 1,
                   "[ /Indexed /DeviceRGB 255 7 0 R ]");
    add(c);
    c = imageClass("Rgb", PHOTOMETRIC_RGB, 8, 3, "/DeviceRGB");
    add(c);
    /* TODO(maintainer): cite the issue number once filed.  Premultiplied
     * (associated) colours should be composited over white by adding
     * 255 - alpha, but the alpha is dropped instead, and the addition is
     * applied to unassociated colours, where it overflows. */
    c = imageClass("RgbaAssociated", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.extraSample = EXTRASAMPLE_ASSOCALPHA;
    c.conversion = Convert::DropAlpha;
    /* TODO(maintainer): cite the issue number once filed.  The converted
     * data is encoded as four samples, which libjpeg refuses. */
    c.jpegError = "Bogus input colorspace";
    add(c);
    c = imageClass("RgbaUnassociated", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.extraSample = EXTRASAMPLE_UNASSALPHA;
    c.conversion = Convert::AddInverseAlpha;
    c.jpegError = "Bogus input colorspace";
    add(c);
    /* TODO(maintainer): cite the issue number once filed.  All four samples
     * are written as the data of a three-component DeviceRGB image. */
    c = imageClass("RgbaUnspecified", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.extraSample = EXTRASAMPLE_UNSPECIFIED;
    c.warning = "assuming RGBA";
    c.jpegError = "Error writing encoded strip";
    add(c);
    c = imageClass("RgbFourSamples", PHOTOMETRIC_RGB, 8, 4, "/DeviceCMYK");
    c.decode = "/Decode [ 1 0 1 0 1 0 1 0 ]";
    c.warning = "assuming inverse CMYK";
    c.colorTransform = 0;
    add(c);
    c = imageClass("Cmyk", PHOTOMETRIC_SEPARATED, 8, 4, "/DeviceCMYK");
    c.colorTransform = 0;
    add(c);
    c = imageClass("CieLab", PHOTOMETRIC_CIELAB, 8, 3, kD50Lab127);
    c.conversion = Convert::FlipLabSigns;
    add(c);
    c = imageClass("IccLab", PHOTOMETRIC_ICCLAB, 8, 3, kD50LabIcc);
    add(c);
    c = imageClass("ItuLab", PHOTOMETRIC_ITULAB, 8, 3, kD50LabItu);
    c.conversion = Convert::FlipLabSigns;
    add(c);
    c = imageClass("RgbSeparate", PHOTOMETRIC_RGB, 8, 3, "/DeviceRGB");
    c.image.planar = PLANARCONFIG_SEPARATE;
    add(c);
    c = imageClass("CmykSeparate", PHOTOMETRIC_SEPARATED, 8, 4, "/DeviceCMYK");
    c.image.planar = PLANARCONFIG_SEPARATE;
    c.colorTransform = 0;
    add(c);
    /* TODO(maintainer): cite the issue number once filed.  Separate planes
     * are only interleaved: the Lab sign conversion and the alpha removal
     * are replaced rather than combined with the interleaving. */
    c = imageClass("CieLabSeparate", PHOTOMETRIC_CIELAB, 8, 3, kD50Lab127);
    c.image.planar = PLANARCONFIG_SEPARATE;
    add(c);
    c = imageClass("RgbaSeparate", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.image.planar = PLANARCONFIG_SEPARATE;
    c.extraSample = EXTRASAMPLE_ASSOCALPHA;
    add(c);
    return classes;
}

enum class Mode
{
    Plain,
    Uncompressed, /* -d -n */
    Jpeg,         /* -j */
    Zip           /* -z */
};

class Tiff2PdfImageClass
    : public testing::TestWithParam<std::tuple<ImageClass, Mode>>
{
};

/* Check the bilevel Group 4 stream by decoding it again. */
testing::AssertionResult g4Holds(tifftest::ScratchFiles &scratch,
                                 const std::string &prefix,
                                 const std::string &stream, const Img &image,
                                 const std::vector<uint8_t> &expected)
{
    const std::string path = scratch.add(prefix + "-g4.tiff");
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot create " << path;
    }
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, image.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, image.length);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, image.photometric);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, image.length);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
    std::string raw = stream;
    const bool written =
        TIFFWriteRawStrip(tif, 0, raw.data(),
                          static_cast<tmsize_t>(raw.size())) >= 0;
    TIFFClose(tif);
    if (!written)
    {
        return testing::AssertionFailure() << "cannot write " << path;
    }
    tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return testing::AssertionFailure() << "cannot open " << path;
    }
    std::vector<uint8_t> actual(expected.size());
    const tmsize_t read = TIFFReadEncodedStrip(
        tif, 0, actual.data(), static_cast<tmsize_t>(actual.size()));
    TIFFClose(tif);
    if (read != static_cast<tmsize_t>(actual.size()))
    {
        return testing::AssertionFailure() << "cannot decode the stream";
    }
    /* The bits past the image width are not defined. */
    const size_t row = rowBytes(image.width, 1, 1);
    for (size_t i = 0; i < actual.size(); i++)
    {
        const uint32_t tail = image.width % 8;
        const unsigned mask = (i % row == row - 1 && tail != 0)
                                  ? (0xffU << (8 - tail)) & 0xffU
                                  : 0xffU;
        if ((actual[i] & mask) != (expected[i] & mask))
        {
            return testing::AssertionFailure() << "byte " << i << " differs";
        }
    }
    return testing::AssertionSuccess();
}

/* The frame header of a JPEG stream. */
struct JpegFrame
{
    uint32_t width;
    uint32_t height;
    uint16_t precision;
    uint16_t components;
    uint16_t horizontal; /* sampling factors of the first component */
    uint16_t vertical;
};

std::optional<JpegFrame> jpegFrame(const std::string &stream)
{
    const auto byte = [&stream](size_t i)
    { return static_cast<unsigned>(static_cast<unsigned char>(stream[i])); };
    for (size_t i = 2; i + 11 < stream.size() && byte(i) == 0xff;)
    {
        const unsigned marker = byte(i + 1);
        if (marker == 0xc0 || marker == 0xc1)
        {
            return JpegFrame{byte(i + 7) << 8 | byte(i + 8),
                             byte(i + 5) << 8 | byte(i + 6),
                             static_cast<uint16_t>(byte(i + 4)),
                             static_cast<uint16_t>(byte(i + 9)),
                             static_cast<uint16_t>(byte(i + 11) >> 4),
                             static_cast<uint16_t>(byte(i + 11) & 0x0f)};
        }
        if (marker == 0xda)
        {
            break;
        }
        i += 2 + (byte(i + 2) << 8 | byte(i + 3));
    }
    return std::nullopt;
}

/* The samples of the JPEG stream @p stream, with frame header @p frame, as
 * a DCTDecode filter gives them: three components are converted from YCbCr,
 * the others are not transformed.  The stream is read back as the one strip
 * of a TIFF written to @p path. */
std::optional<std::string> decodeJpegStream(const std::string &path,
                                            const std::string &stream,
                                            const JpegFrame &frame)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    const bool ycbcr = frame.components == 3;
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, frame.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, frame.height);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, frame.components);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                 ycbcr                   ? PHOTOMETRIC_YCBCR
                 : frame.components == 4 ? PHOTOMETRIC_SEPARATED
                                         : PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, frame.height);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    if (ycbcr)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, frame.horizontal,
                     frame.vertical);
    }
    std::string raw = stream;
    const bool written =
        TIFFWriteRawStrip(tif, 0, raw.data(),
                          static_cast<tmsize_t>(raw.size())) >= 0;
    TIFFClose(tif);
    tif = written ? TIFFOpen(path.c_str(), "r") : nullptr;
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    if (ycbcr)
    {
        TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    std::string samples(static_cast<size_t>(frame.width) * frame.height *
                            frame.components,
                        '\0');
    const tmsize_t read = TIFFReadEncodedStrip(
        tif, 0, samples.data(), static_cast<tmsize_t>(samples.size()));
    TIFFClose(tif);
    if (read != static_cast<tmsize_t>(samples.size()))
    {
        return std::nullopt;
    }
    return samples;
}

/* The largest difference between two bytes of @p a and @p b, or 256 if their
 * sizes differ. */
int largestDifference(const std::string &a, const std::string &b)
{
    if (a.size() != b.size())
    {
        return 256;
    }
    int largest = 0;
    for (size_t i = 0; i < a.size(); i++)
    {
        const int difference =
            static_cast<int>(static_cast<unsigned char>(a[i])) -
            static_cast<int>(static_cast<unsigned char>(b[i]));
        largest = std::max(largest, std::abs(difference));
    }
    return largest;
}

TEST_P(Tiff2PdfImageClass, ConvertsWithItsColorSpaceAndSamples)
{
    const ImageClass &c = std::get<0>(GetParam());
    const Mode mode = std::get<1>(GetParam());
    if (c.image.bps == 1)
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    }
    if (mode == Mode::Jpeg)
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    }
    if (mode == Mode::Zip)
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    }
    const bool bilevel = c.image.bps == 1;
    std::vector<std::string> options;
    if (mode == Mode::Uncompressed)
    {
        options = {"-d", "-n"};
    }
    else if (mode == Mode::Jpeg)
    {
        options = {"-j"};
        if (c.image.planar == PLANARCONFIG_SEPARATE)
        {
            /* Separate planes give one grey stream of interleaved samples
             * (below), which only the best quality keeps close enough to
             * tell their order. */
            options.insert(options.end(), {"-q", "100"});
        }
    }
    else if (mode == Mode::Zip)
    {
        options = {"-z"};
    }

    tifftest::ScratchFiles scratch;
    Img image = c.image;
    /* JPEG is lossy, so its input is smooth; -j refuses the other depths. */
    image.smooth = mode == Mode::Jpeg && image.bps == 8;
    const TagSetup setup = [&c](TIFF *tif)
    {
        if (c.image.photometric == PHOTOMETRIC_PALETTE)
        {
            setColorMap(tif, c.image.bps, 257);
        }
        if (c.extraSample != kNoExtra)
        {
            const uint16_t extra = c.extraSample;
            TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
        }
    };
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_class_" + c.name, image, options, setup);

    if (mode == Mode::Jpeg && !bilevel && c.jpegError[0] != '\0')
    {
        EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
        EXPECT_TRUE(tifftest::contains(out.result.errors, c.jpegError))
            << out.result.errors;
        return;
    }
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    if (c.warning[0] == '\0')
    {
        EXPECT_EQ(out.result.errors, "");
    }
    else
    {
        EXPECT_TRUE(tifftest::contains(out.result.errors, c.warning))
            << out.result.errors;
    }
    if (mode == Mode::Jpeg && c.image.photometric == PHOTOMETRIC_PALETTE)
    {
        /* The palette is expanded to RGB. */
        EXPECT_EQ(colorSpaceOf(out.pdf), "/DeviceRGB");
    }
    else
    {
        EXPECT_EQ(colorSpaceOf(out.pdf), c.colorSpace);
    }
    if (c.decode[0] == '\0')
    {
        EXPECT_FALSE(tifftest::contains(out.pdf, "/Decode ["));
    }
    else
    {
        EXPECT_TRUE(tifftest::contains(out.pdf, c.decode));
    }

    EXPECT_EQ(pdfValue(out.pdf, "\n/Width "), std::to_string(image.width));
    EXPECT_EQ(pdfValue(out.pdf, "\n/Height "), std::to_string(image.length));
    EXPECT_EQ(pdfValue(out.pdf, "\n/BitsPerComponent "),
              std::to_string(c.bitsPerComponent));

    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 1u);
    const std::string expected =
        asString(converted(patternSamples(image), c.conversion));
    if (bilevel)
    {
        /* Bilevel images are always written as Group 4, whatever the
         * compression options say. */
        EXPECT_TRUE(tifftest::contains(out.pdf, "/Filter /CCITTFaxDecode "));
        EXPECT_EQ(tifftest::contains(out.pdf, "/BlackIs1 true"),
                  c.image.photometric == PHOTOMETRIC_MINISBLACK);
        EXPECT_TRUE(g4Holds(scratch, "tool_tiff2pdf_class_" + c.name,
                            streams[0], c.image, patternSamples(c.image)));
    }
    else if (mode == Mode::Jpeg)
    {
        EXPECT_TRUE(tifftest::contains(out.pdf, "/Filter /DCTDecode "));
        EXPECT_EQ(pdfValue(out.pdf, "/DecodeParms << /ColorTransform "),
                  std::to_string(c.colorTransform) + " >>");
        std::string samples = expected;
        if (image.photometric == PHOTOMETRIC_PALETTE)
        {
            const std::string table = paletteTable(image.bps);
            samples.clear();
            for (const char index : expected)
            {
                samples += table.substr(
                    size_t{3} * static_cast<unsigned char>(index), 3);
            }
        }
        /* TODO(maintainer): cite the issue number once filed.  With separate
         * planes the JPEG stream has one component, and holds as many of
         * the interleaved samples as one plane does.  The rest are lost,
         * the colour space still has three or four components, and the run
         * succeeds. */
        if (image.planar == PLANARCONFIG_SEPARATE)
        {
            samples.resize(static_cast<size_t>(image.width) * image.length);
        }
        const std::optional<JpegFrame> frame = jpegFrame(streams[0]);
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->width, image.width);
        EXPECT_EQ(frame->height, image.length);
        EXPECT_EQ(frame->precision, c.bitsPerComponent);
        EXPECT_EQ(frame->components,
                  samples.size() / image.width / image.length);
        const std::optional<std::string> decoded = decodeJpegStream(
            scratch.add("tool_tiff2pdf_class_" + c.name + "-j.tiff"),
            streams[0], *frame);
        ASSERT_TRUE(decoded.has_value());
        /* The default quality, with the chroma of YCbCr halved in both
         * directions (and the best quality for separate planes), moves a sample
         * of these gradients by at most 6 here, and JPEG libraries differ.  A
         * swapped channel is 20 steps out, and an unconverted sign 128. */
        EXPECT_LE(largestDifference(*decoded, samples), 10);
    }
    else if (mode == Mode::Zip)
    {
        EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
        EXPECT_TRUE(tifftest::contains(out.pdf, "/Filter /FlateDecode "));
        const std::string wrapper =
            scratch.add("tool_tiff2pdf_class_" + c.name + "-w.tiff");
        const std::optional<std::string> inflated = inflatePdfStream(
            wrapper, streams[0], static_cast<uint32_t>(expected.size()));
        ASSERT_TRUE(inflated.has_value());
        EXPECT_EQ(*inflated, expected);
    }
    else
    {
        EXPECT_FALSE(tifftest::contains(out.pdf, "/Filter"));
        EXPECT_EQ(streams[0], expected);
    }
    if (c.image.photometric == PHOTOMETRIC_PALETTE && mode != Mode::Jpeg)
    {
        EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(c.image.bps));
    }
}

std::string imageClassTestName(
    const testing::TestParamInfo<std::tuple<ImageClass, Mode>> &info)
{
    static const char *const modes[] = {"Plain", "Uncompressed", "Jpeg", "Zip"};
    return std::get<0>(info.param).name + "_" +
           modes[static_cast<int>(std::get<1>(info.param))];
}

INSTANTIATE_TEST_SUITE_P(
    Classes, Tiff2PdfImageClass,
    testing::Combine(testing::ValuesIn(imageClasses()),
                     testing::Values(Mode::Plain, Mode::Uncompressed,
                                     Mode::Jpeg, Mode::Zip)),
    imageClassTestName);

/* A palette with 8-bit values is used unscaled, with a warning naming the
 * input file. */
TEST(Tiff2PdfImageKind, EightBitColorMapIsAssumed)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_PALETTE;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_cm8", image, {},
                     [](TIFF *tif) { setColorMap(tif, 8, 1); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(
        out.result.errors,
        "tool_tiff2pdf_cm8.tiff: Warning, Assuming 8-bit colormap"))
        << out.result.errors;
    EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(8));
}

/* An RGB image with one sample per pixel is palette colour if Indexed is
 * set. */
TEST(Tiff2PdfImageKind, IndexedRgbIsPaletteColor)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_RGB;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_indexed", image, {},
                     [](TIFF *tif)
                     {
                         TIFFSetField(tif, TIFFTAG_INDEXED, 1);
                         setColorMap(tif, 8, 257);
                     });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(colorSpaceOf(out.pdf), "[ /Indexed /DeviceRGB 255 7 0 R ]");
    EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(8));
}

/* YCbCr with one sample per pixel is treated as greyscale.  libtiff only
 * opens such a file with separate planes. */
TEST(Tiff2PdfImageKind, OneSampleYcbcrIsGrey)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_YCBCR;
    image.planar = PLANARCONFIG_SEPARATE;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_ycc1", image, {"-n", "-d"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(colorSpaceOf(out.pdf), "/DeviceGray");
}

/* -------------------------- colour metadata -------------------------- */

/* The numbers in a PDF array such as "[0.9505 1.0000 1.0891] ". */
std::vector<double> pdfNumbers(const std::string &text)
{
    std::istringstream in(text);
    std::vector<double> numbers;
    std::string word;
    while (in >> word)
    {
        const size_t begin = word.find_first_not_of('[');
        const size_t end = word.find_last_not_of(']');
        if (begin == std::string::npos || end == std::string::npos ||
            begin > end)
        {
            continue;
        }
        numbers.push_back(
            std::strtod(word.substr(begin, end - begin + 1).c_str(), nullptr));
    }
    return numbers;
}

testing::AssertionResult near4(const std::vector<double> &actual,
                               const std::vector<double> &expected)
{
    if (actual.size() != expected.size())
    {
        return testing::AssertionFailure()
               << actual.size() << " numbers instead of " << expected.size();
    }
    for (size_t i = 0; i < actual.size(); i++)
    {
        if (std::abs(actual[i] - expected[i]) > 0.0002)
        {
            return testing::AssertionFailure()
                   << "number " << i << " is " << actual[i] << ", not "
                   << expected[i];
        }
    }
    return testing::AssertionSuccess();
}

const float kD65[2] = {0.3127F, 0.3290F};
const float kSrgbPrimaries[6] = {0.64F, 0.33F, 0.30F, 0.60F, 0.15F, 0.06F};

Img rgbImage()
{
    Img image;
    image.photometric = PHOTOMETRIC_RGB;
    image.spp = 3;
    return image;
}

TEST(Tiff2PdfColour, WhitePointMakesGreyCalGray)
{
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_calgray", Img(), {}, [](TIFF *tif)
                     { TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(colorSpaceOf(out.pdf).rfind("[/CalGray << /WhitePoint [", 0), 0u)
        << colorSpaceOf(out.pdf);
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/WhitePoint ")),
                      {0.9505, 1.0, 1.0891}));
    EXPECT_EQ(pdfValue(out.pdf, "/Gamma "), "2.2 ");
}

TEST(Tiff2PdfColour, ChromaticitiesMakeRgbCalRgb)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_calrgb", rgbImage(), {},
        [](TIFF *tif)
        {
            TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65);
            TIFFSetField(tif, TIFFTAG_PRIMARYCHROMATICITIES, kSrgbPrimaries);
        });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(colorSpaceOf(out.pdf).rfind("[/CalRGB << /WhitePoint [", 0), 0u)
        << colorSpaceOf(out.pdf);
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/WhitePoint ")),
                      {0.9505, 1.0, 1.0891}));
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/Matrix ")),
                      {0.4124, 0.2126, 0.0193, 0.3576, 0.7152, 0.1192, 0.1805,
                       0.0722, 0.9505}));
    EXPECT_EQ(pdfValue(out.pdf, "/Gamma "), "[2.2 2.2 2.2] ");
}

/* TODO(maintainer): cite the issue number once filed.  With only one of the
 * WhitePoint and PrimaryChromaticities tags the other is taken as zero, and
 * the CalRGB numbers are divisions by zero.
 *
 * Disabled because such a division by zero in floating point is undefined
 * behaviour, which CI's sanitizer job traps.  To reproduce it, run
 * "tiff2pdf -o out.pdf in.tif" on an RGB file with a WhitePoint tag and no
 * PrimaryChromaticities: without a sanitizer the tool exits 0 and writes
 * "nan" in the CalRGB /Matrix.  Re-enable this test, with the expectation
 * corrected, when the tool is fixed. */
TEST(Tiff2PdfColour, DISABLED_WhitePointAloneOnRgbIsNotANumber)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_wponly", rgbImage(), {},
        [](TIFF *tif) { TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(pdfValue(out.pdf, "/Matrix "), "nan"))
        << pdfValue(out.pdf, "/Matrix ");
}

/* WhitePoint also sets the white point of Lab images. */
TEST(Tiff2PdfColour, WhitePointOfLab)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_ICCLAB;
    image.spp = 3;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_labwp", image, {}, [](TIFF *tif)
                     { TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/WhitePoint ")),
                      {0.9505, 1.0, 1.0891}));
}

/* A transfer curve of 1 << bps entries, different for each @p seed. */
std::vector<uint16_t> transferCurve(uint16_t bps, unsigned seed)
{
    std::vector<uint16_t> curve(static_cast<size_t>(1) << bps);
    for (size_t i = 0; i < curve.size(); i++)
    {
        curve[i] = static_cast<uint16_t>(i * 257 + seed);
    }
    return curve;
}

/* The curve as tiff2pdf writes it: in the byte order of the host, although
 * PDF samples of more than 8 bits are big-endian.
 * TODO(maintainer): cite the issue number once filed. */
std::string curveBytes(const std::vector<uint16_t> &curve)
{
    return std::string(reinterpret_cast<const char *>(curve.data()),
                       curve.size() * sizeof(uint16_t));
}

TEST(Tiff2PdfColour, OneTransferCurve)
{
    tifftest::ScratchFiles scratch;
    const std::vector<uint16_t> curve = transferCurve(8, 1);
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_tf1", Img(), {}, [&curve](TIFF *tif)
        { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve.data()); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
    EXPECT_EQ(pdfValue(out.pdf, "/TR "), "8 0 R  >> ");
    EXPECT_EQ(pdfValue(out.pdf, "/ExtGState <<"), "/GS1 7 0 R >> ");
    EXPECT_EQ(pdfValue(out.pdf, "/FunctionType "), "0 ");
    EXPECT_EQ(pdfValue(out.pdf, "/Size ["), "256] ");
    EXPECT_EQ(pdfValue(out.pdf, "/BitsPerSample "), "16 ");
    EXPECT_EQ(streamAfter(out.pdf, "8 0 obj"), curveBytes(curve));
    const std::vector<std::string> placements = pagePlacements(out.pdf);
    ASSERT_EQ(placements.size(), 1u);
    EXPECT_EQ(placements[0].rfind("q /GS1 gs  ", 0), 0u) << placements[0];
}

/* The size of the function follows BitsPerSample. */
TEST(Tiff2PdfColour, FourBitTransferCurve)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.bps = 4;
    const std::vector<uint16_t> curve = transferCurve(4, 2);
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_tf4", image, {}, [&curve](TIFF *tif)
        { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve.data()); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(pdfValue(out.pdf, "/Size ["), "16] ");
    EXPECT_EQ(streamAfter(out.pdf, "8 0 obj"), curveBytes(curve));
}

TEST(Tiff2PdfColour, ThreeTransferCurves)
{
    tifftest::ScratchFiles scratch;
    const std::vector<uint16_t> r = transferCurve(8, 1);
    const std::vector<uint16_t> g = transferCurve(8, 2);
    const std::vector<uint16_t> b = transferCurve(8, 3);
    Img image = rgbImage();
    image.tileWidth = 16;
    image.tileLength = 16;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tf3", image, {},
                     [&](TIFF *tif)
                     {
                         TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, r.data(),
                                      g.data(), b.data());
                     });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
    EXPECT_EQ(pdfValue(out.pdf, "/TR "),
              "[ 8 0 R 9 0 R 10 0 R /Identity ]  >> ");
    EXPECT_EQ(streamAfter(out.pdf, "8 0 obj"), curveBytes(r));
    EXPECT_EQ(streamAfter(out.pdf, "9 0 obj"), curveBytes(g));
    EXPECT_EQ(streamAfter(out.pdf, "10 0 obj"), curveBytes(b));
    const std::vector<std::string> placements = pagePlacements(out.pdf);
    ASSERT_EQ(placements.size(), 1u);
    EXPECT_EQ(placements[0].rfind("q /GS1 gs  ", 0), 0u) << placements[0];
}

/* All pages must have the same number of curves. */
TEST(Tiff2PdfColour, DifferentTransferFunctionsBetweenPagesFail)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tfmix.tiff");
    const std::vector<uint16_t> curve = transferCurve(8, 1);
    ASSERT_TRUE(writePages(
        in, {{Img(), [&curve](TIFF *tif)
              { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve.data()); }},
             {Img(), TagSetup()}}));
    const Conversion out = convert(scratch, "tool_tiff2pdf_tfmix", {}, in);
    EXPECT_EQ(out.result.exitCode, 1);
    EXPECT_TRUE(tifftest::contains(out.result.errors,
                                   "Different transfer function on page 1"))
        << out.result.errors;
}

/* An ICC profile becomes an ICCBased colour space with the device space as
 * the alternative, in a stream object holding the profile. */
void checkIcc(const std::string &name, const Img &image,
              const std::string &alternate)
{
    tifftest::ScratchFiles scratch;
    std::vector<uint8_t> profile(131);
    for (size_t i = 0; i < profile.size(); i++)
    {
        profile[i] = static_cast<uint8_t>(i * 3 + 1);
    }
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_icc_" + name, image, {},
        [&profile](TIFF *tif)
        {
            TIFFSetField(tif, TIFFTAG_ICCPROFILE,
                         static_cast<uint32_t>(profile.size()), profile.data());
        });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.pdf.rfind("%PDF-1.3", 0), 0u);
    EXPECT_EQ(colorSpaceOf(out.pdf), "[/ICCBased 7 0 R]");
    EXPECT_EQ(pdfValue(out.pdf, "/N "), std::to_string(image.spp) + " ");
    EXPECT_EQ(pdfValue(out.pdf, "/Alternate "), alternate + " ");
    EXPECT_EQ(streamAfter(out.pdf, "/Alternate "), asString(profile));
}

TEST(Tiff2PdfColour, IccProfileOnGrey)
{
    checkIcc("grey", Img(), "/DeviceGray");
}

TEST(Tiff2PdfColour, IccProfileOnRgb)
{
    checkIcc("rgb", rgbImage(), "/DeviceRGB");
}

TEST(Tiff2PdfColour, IccProfileOnCmyk)
{
    Img image;
    image.photometric = PHOTOMETRIC_SEPARATED;
    image.spp = 4;
    checkIcc("cmyk", image, "/DeviceCMYK");
}

/* -------------------------- page geometry --------------------------- */

/* A 40x20 image at 100 dpi, which is 28.8 x 14.4 points, on letter paper,
 * with every Orientation. */
struct Placement
{
    uint16_t orientation;
    const char *mediaBox;
    const char *cm;     /* without -F */
    const char *fillCm; /* with -F */
};

void PrintTo(const Placement &placement, std::ostream *os)
{
    *os << placement.orientation;
}

/* TODO(maintainer): cite the issue number once filed.  With Orientation 5
 * to 8 the page is turned but the image is centred on the unturned page: it
 * is off centre, and with -F partly off the page. */
const Placement kPlacements[] = {
    {1, "[0.0000 0.0000 612.0000 792.0000] ",
     "28.8000 0.0000 0.0000 14.4000 291.6000 388.8000",
     "612.0000 0.0000 0.0000 306.0000 0.0000 243.0000"},
    {2, "[0.0000 0.0000 612.0000 792.0000] ",
     "-28.8000 0.0000 0.0000 14.4000 320.4000 388.8000",
     "-612.0000 0.0000 0.0000 306.0000 612.0000 243.0000"},
    {3, "[0.0000 0.0000 612.0000 792.0000] ",
     "-28.8000 0.0000 0.0000 -14.4000 320.4000 403.2000",
     "-612.0000 0.0000 0.0000 -306.0000 612.0000 549.0000"},
    {4, "[0.0000 0.0000 612.0000 792.0000] ",
     "28.8000 0.0000 0.0000 -14.4000 291.6000 403.2000",
     "612.0000 0.0000 0.0000 -306.0000 0.0000 549.0000"},
    {5, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 -28.8000 -14.4000 0.0000 306.0000 417.6000",
     "0.0000 -612.0000 -306.0000 0.0000 306.0000 855.0000"},
    {6, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 -28.8000 14.4000 0.0000 291.6000 417.6000",
     "0.0000 -612.0000 306.0000 0.0000 0.0000 855.0000"},
    {7, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 28.8000 14.4000 0.0000 291.6000 388.8000",
     "0.0000 612.0000 306.0000 0.0000 0.0000 243.0000"},
    {8, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 28.8000 -14.4000 0.0000 306.0000 388.8000",
     "0.0000 612.0000 -306.0000 0.0000 306.0000 243.0000"},
};

class Tiff2PdfOrientationGeometry : public testing::TestWithParam<Placement>
{
};

std::vector<std::string> orientedOutput(tifftest::ScratchFiles &scratch,
                                        const std::string &prefix,
                                        const Img &image, uint16_t orientation,
                                        const std::vector<std::string> &options)
{
    const Conversion out =
        convertImage(scratch, prefix, image, options,
                     [orientation](TIFF *tif)
                     {
                         TIFFSetField(tif, TIFFTAG_ORIENTATION, orientation);
                         TIFFSetField(tif, TIFFTAG_XRESOLUTION, 100.0);
                         TIFFSetField(tif, TIFFTAG_YRESOLUTION, 100.0);
                     });
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    std::vector<std::string> lines = mediaBoxes(out.pdf);
    for (const std::string &line : pagePlacements(out.pdf))
    {
        lines.push_back(line);
    }
    return lines;
}

TEST_P(Tiff2PdfOrientationGeometry, MatrixOfAnUntiledImage)
{
    const Placement &p = GetParam();
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 40;
    image.length = 20;
    const std::string prefix =
        "tool_tiff2pdf_geo_" + std::to_string(p.orientation);
    for (const bool fill : {false, true})
    {
        std::vector<std::string> options = {"-p", "letter"};
        if (fill)
        {
            options.emplace_back("-F");
        }
        const std::vector<std::string> lines =
            orientedOutput(scratch, prefix, image, p.orientation, options);
        const std::vector<std::string> expected = {
            p.mediaBox,
            std::string("q  ") + (fill ? p.fillCm : p.cm) + " cm /Im1 Do Q"};
        EXPECT_EQ(lines, expected) << (fill ? "-F" : "");
    }
}

INSTANTIATE_TEST_SUITE_P(
    Orientations, Tiff2PdfOrientationGeometry, testing::ValuesIn(kPlacements),
    [](const testing::TestParamInfo<Placement> &info)
    { return "Orientation" + std::to_string(info.param.orientation); });

/* A 40x24 image in 32x16 tiles, on its own page: two columns of which the
 * right one is 8 wide, two rows of which the bottom one is 8 long. */
struct TiledPlacement
{
    uint16_t orientation;
    const char *lines[5]; /* the MediaBox and the four tiles */
};

void PrintTo(const TiledPlacement &placement, std::ostream *os)
{
    *os << placement.orientation;
}

const TiledPlacement kTiledPlacements[] = {
    {1,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  23.0400 0.0000 0.0000 11.5200 0.0000 5.7600 cm /Im1_1 Do Q",
      "q  5.7600 0.0000 0.0000 11.5200 23.0400 5.7600 cm /Im1_2 Do Q",
      "q  23.0400 0.0000 0.0000 5.7600 0.0000 0.0000 cm /Im1_3 Do Q",
      "q  5.7600 0.0000 0.0000 5.7600 23.0400 0.0000 cm /Im1_4 Do Q"}},
    {2,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  -23.0400 0.0000 0.0000 11.5200 28.8000 5.7600 cm /Im1_1 Do Q",
      "q  -5.7600 0.0000 0.0000 11.5200 5.7600 5.7600 cm /Im1_2 Do Q",
      "q  -23.0400 0.0000 0.0000 5.7600 28.8000 0.0000 cm /Im1_3 Do Q",
      "q  -5.7600 0.0000 0.0000 5.7600 5.7600 0.0000 cm /Im1_4 Do Q"}},
    {3,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  -23.0400 0.0000 0.0000 -11.5200 28.8000 11.5200 cm /Im1_1 Do Q",
      "q  -5.7600 0.0000 0.0000 -11.5200 5.7600 11.5200 cm /Im1_2 Do Q",
      "q  -23.0400 0.0000 0.0000 -5.7600 28.8000 17.2800 cm /Im1_3 Do Q",
      "q  -5.7600 0.0000 0.0000 -5.7600 5.7600 17.2800 cm /Im1_4 Do Q"}},
    {4,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  23.0400 0.0000 0.0000 -11.5200 0.0000 11.5200 cm /Im1_1 Do Q",
      "q  5.7600 0.0000 0.0000 -11.5200 23.0400 11.5200 cm /Im1_2 Do Q",
      "q  23.0400 0.0000 0.0000 -5.7600 0.0000 17.2800 cm /Im1_3 Do Q",
      "q  5.7600 0.0000 0.0000 -5.7600 23.0400 17.2800 cm /Im1_4 Do Q"}},
    {5,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 -23.0400 -11.5200 0.0000 11.5200 28.8000 cm /Im1_1 Do Q",
      "q  0.0000 -5.7600 -11.5200 0.0000 11.5200 5.7600 cm /Im1_2 Do Q",
      "q  0.0000 -23.0400 -5.7600 0.0000 17.2800 28.8000 cm /Im1_3 Do Q",
      "q  0.0000 -5.7600 -5.7600 0.0000 17.2800 5.7600 cm /Im1_4 Do Q"}},
    {6,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 -23.0400 11.5200 0.0000 5.7600 28.8000 cm /Im1_1 Do Q",
      "q  0.0000 -5.7600 11.5200 0.0000 5.7600 5.7600 cm /Im1_2 Do Q",
      "q  0.0000 -23.0400 5.7600 0.0000 0.0000 28.8000 cm /Im1_3 Do Q",
      "q  0.0000 -5.7600 5.7600 0.0000 0.0000 5.7600 cm /Im1_4 Do Q"}},
    {7,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 23.0400 11.5200 0.0000 5.7600 0.0000 cm /Im1_1 Do Q",
      "q  0.0000 5.7600 11.5200 0.0000 5.7600 23.0400 cm /Im1_2 Do Q",
      "q  0.0000 23.0400 5.7600 0.0000 0.0000 0.0000 cm /Im1_3 Do Q",
      "q  0.0000 5.7600 5.7600 0.0000 0.0000 23.0400 cm /Im1_4 Do Q"}},
    {8,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 23.0400 -11.5200 0.0000 11.5200 0.0000 cm /Im1_1 Do Q",
      "q  0.0000 5.7600 -11.5200 0.0000 11.5200 23.0400 cm /Im1_2 Do Q",
      "q  0.0000 23.0400 -5.7600 0.0000 17.2800 0.0000 cm /Im1_3 Do Q",
      "q  0.0000 5.7600 -5.7600 0.0000 17.2800 23.0400 cm /Im1_4 Do Q"}},
};

class Tiff2PdfOrientationTiles : public testing::TestWithParam<TiledPlacement>
{
};

TEST_P(Tiff2PdfOrientationTiles, MatrixOfEveryTile)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 40;
    image.length = 24;
    image.tileWidth = 32;
    image.tileLength = 16;
    EXPECT_EQ(orientedOutput(scratch,
                             "tool_tiff2pdf_geot_" +
                                 std::to_string(GetParam().orientation),
                             image, GetParam().orientation, {}),
              std::vector<std::string>(std::begin(GetParam().lines),
                                       std::end(GetParam().lines)));
}

INSTANTIATE_TEST_SUITE_P(
    Orientations, Tiff2PdfOrientationTiles, testing::ValuesIn(kTiledPlacements),
    [](const testing::TestParamInfo<TiledPlacement> &info)
    { return "Orientation" + std::to_string(info.param.orientation); });

/* The resolution tags of a 100x50 image (no tag for a zero), the options,
 * and the page size they give. */
struct Resolution
{
    const char *name;
    uint16_t unit; /* 0 for no ResolutionUnit tag */
    float xres;
    float yres;
    std::array<const char *, 6> options; /* unused elements are null */
    const char *mediaBox;
};

void PrintTo(const Resolution &r, std::ostream *os) { *os << r.name; }

const Resolution kResolutions[] = {
    {"Inch", RESUNIT_INCH, 100, 50, {}, "[0.0000 0.0000 72.0000 72.0000] "},
    /* ResolutionUnit defaults to inches */
    {"NoUnitTag", 0, 100, 50, {}, "[0.0000 0.0000 72.0000 72.0000] "},
    {"Centimetre",
     RESUNIT_CENTIMETER,
     100,
     100,
     {},
     "[0.0000 0.0000 28.3465 14.1732] "},
    /* TODO(maintainer): cite the issue number once filed.  Without a unit
     * the resolution gives the page size in points, not in inches, so 100
     * pixels at a resolution of 100 are 1 point wide. */
    {"None", RESUNIT_NONE, 100, 50, {}, "[0.0000 0.0000 1.0000 1.0000] "},
    {"NoneCentimetres",
     RESUNIT_NONE,
     100,
     50,
     {"-u", "m"},
     "[0.0000 0.0000 0.3937 0.3937] "},
    {"InchCentimetres",
     RESUNIT_INCH,
     100,
     50,
     {"-u", "m"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"NoResolution",
     RESUNIT_INCH,
     0,
     0,
     {},
     "[0.0000 0.0000 24.0000 12.0000] "},
    {"XAndYDefault",
     RESUNIT_INCH,
     0,
     0,
     {"-x", "200", "-y", "100"},
     "[0.0000 0.0000 36.0000 36.0000] "},
    {"DefaultsDoNotOverrideTags",
     RESUNIT_INCH,
     100,
     50,
     {"-x", "200", "-y", "200"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"OverrideWithRo",
     RESUNIT_INCH,
     100,
     50,
     {"-r", "o", "-x", "200", "-y", "100"},
     "[0.0000 0.0000 36.0000 36.0000] "},
    {"ResolutionDefaultWithRd",
     RESUNIT_INCH,
     100,
     50,
     {"-r", "d", "-x", "200", "-y", "100"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"NoneNoResolution",
     RESUNIT_NONE,
     0,
     0,
     {},
     "[0.0000 0.0000 0.3333 0.1667] "},
    {"NoneDefaults",
     RESUNIT_NONE,
     0,
     0,
     {"-x", "2", "-y", "1"},
     "[0.0000 0.0000 50.0000 50.0000] "},
    {"InchDefaults",
     RESUNIT_INCH,
     0,
     0,
     {"-u", "i", "-x", "100", "-y", "50"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    /* TODO(maintainer): cite the issue number once filed.  -u i does not
     * undo an earlier -u m. */
    {"InchAfterCentimetres",
     RESUNIT_NONE,
     100,
     50,
     {"-u", "m", "-u", "i"},
     "[0.0000 0.0000 0.3937 0.3937] "},
    /* -x and -y are converted from the unit of an earlier -u only */
    {"CentimetreDefaults",
     RESUNIT_INCH,
     0,
     0,
     {"-u", "m", "-x", "100", "-y", "50"},
     "[0.0000 0.0000 182.8800 182.8800] "},
    /* TODO(maintainer): cite the issue number once filed.  -u applies only
     * to the numbers given after it. */
    {"CentimetresAfterDefaults",
     RESUNIT_INCH,
     0,
     0,
     {"-x", "100", "-y", "50", "-u", "m"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"Width",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "2"},
     "[0.0000 0.0000 144.0000 792.0000] "},
    {"Length",
     RESUNIT_INCH,
     100,
     50,
     {"-l", "3"},
     "[0.0000 0.0000 612.0000 216.0000] "},
    {"WidthAndLengthCentimetres",
     RESUNIT_INCH,
     100,
     50,
     {"-u", "m", "-w", "2.54", "-l", "5.08"},
     "[0.0000 0.0000 72.0000 144.0000] "},
    {"WidthBeforeCentimetres",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "2", "-u", "m"},
     "[0.0000 0.0000 144.0000 792.0000] "},
    {"PaperAfterWidth",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "2", "-p", "a4"},
     "[0.0000 0.0000 595.0000 842.0000] "},
    {"WidthAfterPaper",
     RESUNIT_INCH,
     100,
     50,
     {"-p", "a4", "-w", "2"},
     "[0.0000 0.0000 144.0000 842.0000] "},
    /* TODO(maintainer): cite the issue number once filed.  A width of zero
     * is accepted, and gives a page of no width. */
    {"ZeroWidth",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "0"},
     "[0.0000 0.0000 0.0000 792.0000] "},
    /* TODO(maintainer): cite the issue number once filed.  Negative sizes
     * are accepted. */
    {"NegativeWidth",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "-1"},
     "[0.0000 0.0000 -72.0000 792.0000] "},
    {"FillPage",
     RESUNIT_INCH,
     100,
     50,
     {"-F"},
     "[0.0000 0.0000 612.0000 306.0000] "},
    {"FillTallerPage",
     RESUNIT_INCH,
     100,
     50,
     {"-F", "-w", "20", "-l", "1"},
     "[0.0000 0.0000 1440.0000 72.0000] "},
};

std::vector<std::string> optionList(const std::array<const char *, 6> &options)
{
    std::vector<std::string> list;
    for (const char *option : options)
    {
        if (option != nullptr)
        {
            list.emplace_back(option);
        }
    }
    return list;
}

class Tiff2PdfResolution : public testing::TestWithParam<Resolution>
{
};

TEST_P(Tiff2PdfResolution, PageSize)
{
    const Resolution &r = GetParam();
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 100;
    image.length = 50;
    const Conversion out =
        convertImage(scratch, std::string("tool_tiff2pdf_res_") + r.name, image,
                     optionList(r.options),
                     [&r](TIFF *tif)
                     {
                         if (r.unit != 0)
                         {
                             TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, r.unit);
                         }
                         if (r.xres > 0)
                         {
                             TIFFSetField(tif, TIFFTAG_XRESOLUTION,
                                          static_cast<double>(r.xres));
                             TIFFSetField(tif, TIFFTAG_YRESOLUTION,
                                          static_cast<double>(r.yres));
                         }
                     });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(mediaBoxes(out.pdf), std::vector<std::string>{r.mediaBox});
}

INSTANTIATE_TEST_SUITE_P(Cases, Tiff2PdfResolution,
                         testing::ValuesIn(kResolutions),
                         [](const testing::TestParamInfo<Resolution> &info)
                         { return std::string(info.param.name); });

/* Every name tiff2pdf_match_paper_size() knows, with the size in points. */
struct Paper
{
    const char *name;
    int width;
    int length;
};

/* TODO(maintainer): cite the issue number once filed.  C1 has the size of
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
    /* TODO(maintainer): cite the issue number once filed.  The zlib level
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
 * TODO(maintainer): cite the issue number once filed. */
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

/* TODO(maintainer): cite the issue number once filed.  An invalid -m value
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
 * TODO(maintainer): cite the issue number once filed.  The documentation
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
 * TODO(maintainer): cite the issue number once filed.  "not a date" is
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

/* TODO(maintainer): cite the issue number once filed.  A DateTime of 19 or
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

/* ----------------------------- structure ----------------------------- */

TEST(Tiff2PdfStructure, StripsAreJoined)
{
    for (const uint32_t rows : {1u, 5u, 12u})
    {
        SCOPED_TRACE(rows);
        tifftest::ScratchFiles scratch;
        Img image = rgbImage();
        image.rowsPerStrip = rows;
        const Conversion out =
            convertImage(scratch, "tool_tiff2pdf_strips", image, {});
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(imageData(out.pdf),
                  std::vector<std::string>{asString(patternSamples(image))});
    }
}

/* The part of @p data, of @p bytes bytes per pixel, covered by the tile of
 * @p image at (@p x0, @p y0) cropped to the image. */
std::string cropTile(const std::string &data, const Img &image, size_t bytes,
                     uint32_t x0, uint32_t y0)
{
    std::string tile;
    const uint32_t width = std::min(image.tileWidth, image.width - x0);
    const uint32_t length = std::min(image.tileLength, image.length - y0);
    for (uint32_t y = 0; y < length; y++)
    {
        tile += data.substr((static_cast<size_t>(y0 + y) * image.width + x0) *
                                bytes,
                            width * bytes);
    }
    return tile;
}

/* A 40x24 image in 32x16 tiles. */
Img tiledImage(uint16_t photometric, uint16_t spp)
{
    Img image;
    image.width = 40;
    image.length = 24;
    image.tileWidth = 32;
    image.tileLength = 16;
    image.photometric = photometric;
    image.spp = spp;
    return image;
}

void associatedAlpha(TIFF *tif)
{
    const uint16_t extra = EXTRASAMPLE_ASSOCALPHA;
    TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
}

void unassociatedAlpha(TIFF *tif)
{
    const uint16_t extra = EXTRASAMPLE_UNASSALPHA;
    TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
}

struct TiledClass
{
    const char *name;
    uint16_t photometric;
    uint16_t spp;
    Convert conversion;
};

void PrintTo(const TiledClass &c, std::ostream *os) { *os << c.name; }

class Tiff2PdfTiledClass : public testing::TestWithParam<TiledClass>
{
};

/* Tiles, of which the right and bottom ones are cropped to the image. */
TEST_P(Tiff2PdfTiledClass, TilesHoldTheirPartOfTheImage)
{
    const TiledClass &c = GetParam();
    tifftest::ScratchFiles scratch;
    const Img image = tiledImage(c.photometric, c.spp);
    const Conversion out =
        convertImage(scratch, std::string("tool_tiff2pdf_tiled_") + c.name,
                     image, {"-d", "-n"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    const std::string data =
        asString(converted(patternSamples(image), c.conversion));
    const size_t bytes = data.size() / image.width / image.length;
    EXPECT_EQ(imageData(out.pdf),
              (std::vector<std::string>{cropTile(data, image, bytes, 0, 0),
                                        cropTile(data, image, bytes, 32, 0),
                                        cropTile(data, image, bytes, 0, 16),
                                        cropTile(data, image, bytes, 32, 16)}));
    EXPECT_EQ(pdfValues(out.pdf, "/Width "),
              (std::vector<std::string>{"32", "8", "32", "8"}));
    EXPECT_EQ(pdfValues(out.pdf, "/Height "),
              (std::vector<std::string>{"16", "16", "8", "8"}));
}

const TiledClass kTiledClasses[] = {
    {"Grey", PHOTOMETRIC_MINISBLACK, 1, Convert::None},
    {"Rgb", PHOTOMETRIC_RGB, 3, Convert::None},
    {"Cmyk", PHOTOMETRIC_SEPARATED, 4, Convert::None},
    {"CieLab", PHOTOMETRIC_CIELAB, 3, Convert::FlipLabSigns},
};

INSTANTIATE_TEST_SUITE_P(Classes, Tiff2PdfTiledClass,
                         testing::ValuesIn(kTiledClasses),
                         [](const testing::TestParamInfo<TiledClass> &info)
                         { return std::string(info.param.name); });

TEST(Tiff2PdfStructure, BilevelTiles)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 80;
    image.length = 24;
    image.bps = 1;
    image.photometric = PHOTOMETRIC_MINISWHITE;
    image.tileWidth = 64;
    image.tileLength = 16;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tiled_g4", image, {"-b", "-i"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 4u);
    EXPECT_EQ(pdfValues(out.pdf, "/Interpolate ").size(), 4u);
    /* -i inverts every tile: min-is-white has no BlackIs1 without it. */
    EXPECT_EQ(pdfValues(out.pdf, "/BlackIs1 true").size(), 4u);
    const std::vector<uint8_t> data = patternSamples(image);
    const uint32_t xs[] = {0, 64, 0, 64};
    const uint32_t ys[] = {0, 0, 16, 16};
    for (size_t t = 0; t < 4; t++)
    {
        SCOPED_TRACE(t);
        Img tile = image;
        tile.width = t % 2 == 0 ? 64 : 16;
        tile.length = t < 2 ? 16 : 8;
        std::vector<uint8_t> expected;
        for (uint32_t y = 0; y < tile.length; y++)
        {
            const uint8_t *row =
                data.data() + static_cast<size_t>(ys[t] + y) * 10 + xs[t] / 8;
            expected.insert(expected.end(), row, row + tile.width / 8);
        }
        EXPECT_TRUE(g4Holds(scratch, "tool_tiff2pdf_tiled_g4", streams[t], tile,
                            expected));
    }
}

/* Deflate tiles are passed through whole, but not the cropped edge ones. */
TEST(Tiff2PdfStructure, DeflateEdgeTilesAreReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tiled_dz.tiff");
    Img image = tiledImage(PHOTOMETRIC_MINISBLACK, 1);
    image.compression = COMPRESSION_ADOBE_DEFLATE;
    ASSERT_TRUE(writeImage(in, image));
    const Conversion out =
        convert(scratch, "tool_tiff2pdf_tiled_dz", {"-b", "-i"}, in);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 4u);
    EXPECT_EQ(streams[0], readRawStrile(in, 0));
    const std::string data = asString(patternSamples(image));
    const std::pair<uint32_t, uint32_t> origins[] = {
        {32, 0}, {0, 16}, {32, 16}};
    for (size_t t = 1; t < 4; t++)
    {
        SCOPED_TRACE(t);
        const std::string expected = cropTile(
            data, image, 1, origins[t - 1].first, origins[t - 1].second);
        const std::optional<std::string> inflated = inflatePdfStream(
            scratch.add("tool_tiff2pdf_tiled_dz-w.tiff"), streams[t],
            static_cast<uint32_t>(expected.size()));
        ASSERT_TRUE(inflated.has_value());
        EXPECT_EQ(*inflated, expected);
    }
    EXPECT_EQ(pdfValues(out.pdf, "/Decode [").size(), 4u);
    EXPECT_EQ(pdfValues(out.pdf, "/Interpolate ").size(), 4u);
}

/* Whole Group 4 tiles are passed through. */
TEST(Tiff2PdfStructure, Group4TilesArePassedThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    for (const int fillOrder : {FILLORDER_MSB2LSB, FILLORDER_LSB2MSB})
    {
        SCOPED_TRACE(fillOrder);
        tifftest::ScratchFiles scratch;
        const std::string in = scratch.add("tool_tiff2pdf_g4tiles.tiff");
        Img image;
        image.width = 128;
        image.length = 32;
        image.bps = 1;
        image.tileWidth = 64;
        image.tileLength = 16;
        image.compression = COMPRESSION_CCITTFAX4;
        ASSERT_TRUE(
            writeImage(in, image, [fillOrder](TIFF *tif)
                       { TIFFSetField(tif, TIFFTAG_FILLORDER, fillOrder); }));
        std::vector<std::string> stored;
        for (uint32_t t = 0; t < 4; t++)
        {
            stored.push_back(readRawStrile(in, t));
            if (fillOrder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(
                    reinterpret_cast<uint8_t *>(stored.back().data()),
                    static_cast<tmsize_t>(stored.back().size()));
            }
        }
        const Conversion out =
            convert(scratch, "tool_tiff2pdf_g4tiles", {}, in);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(imageData(out.pdf), stored);
    }
}

/* TODO(maintainer): cite the issue number once filed.  Tiles of separate
 * planes are interleaved, but only as many bytes are written as one plane
 * holds, and the run succeeds. */
TEST(Tiff2PdfStructure, SeparatePlaneTilesAreTruncated)
{
    tifftest::ScratchFiles scratch;
    Img image = tiledImage(PHOTOMETRIC_RGB, 3);
    image.planar = PLANARCONFIG_SEPARATE;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tiled_sep", image, {});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 4u);
    const std::string data = asString(patternSamples(image));
    EXPECT_EQ(streams[0], cropTile(data, image, 3, 0, 0).substr(0, 32 * 16));
    EXPECT_EQ(streams[1].size(), 8u * 16u);
    EXPECT_EQ(streams[2].size(), 32u * 8u);
    EXPECT_EQ(streams[3].size(), 8u * 8u);
}

/* TODO(maintainer): cite the issue number once filed.  Tiled RGBA images
 * cannot be converted: the output still has four samples per pixel after the
 * alpha has been removed from the data. */
TEST(Tiff2PdfStructure, TiledRgbaFails)
{
    for (void (*alpha)(TIFF *) : {associatedAlpha, unassociatedAlpha})
    {
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertImage(scratch, "tool_tiff2pdf_tiled_rgba",
                         tiledImage(PHOTOMETRIC_RGB, 4), {}, alpha);
        EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
        EXPECT_TRUE(tifftest::contains(out.result.errors,
                                       "Size mismatch input 1536, output 2048"))
            << out.result.errors;
    }
}

/* The palette is shared by the tiles; -j cannot expand it for tiles.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PdfStructure, PaletteTiles)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tiled_pal.tiff");
    const Img image = tiledImage(PHOTOMETRIC_PALETTE, 1);
    ASSERT_TRUE(
        writeImage(in, image, [](TIFF *tif) { setColorMap(tif, 8, 257); }));
    const Conversion out = convert(scratch, "tool_tiff2pdf_tiled_pal", {}, in);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::string data = asString(patternSamples(image));
    EXPECT_EQ(imageData(out.pdf),
              (std::vector<std::string>{cropTile(data, image, 1, 0, 0),
                                        cropTile(data, image, 1, 32, 0),
                                        cropTile(data, image, 1, 0, 16),
                                        cropTile(data, image, 1, 32, 16)}));
    /* One lookup table, object 7, which every tile refers to. */
    EXPECT_EQ(pdfValues(out.pdf, "/ColorSpace "),
              std::vector<std::string>(4, "[ /Indexed /DeviceRGB "));
    EXPECT_EQ(pdfValues(out.pdf, "\n255 "),
              std::vector<std::string>(4, "7 0 R ]"));
    EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(8));
    EXPECT_TRUE(tifftest::contains(out.pdf, "/ImageI "));
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        const Conversion jpeg =
            convert(scratch, "tool_tiff2pdf_tiled_pal", {"-j"}, in);
        EXPECT_EQ(jpeg.result.exitCode, 1);
        EXPECT_TRUE(
            tifftest::contains(jpeg.result.errors, "Size mismatch input"))
            << jpeg.result.errors;
    }
}

/* One page of @p width pixels at 72 dpi, so that its page is as wide in
 * points, with @p tags. */
Page widthPage(uint32_t width, const TagSetup &tags = TagSetup())
{
    Img image;
    image.width = width;
    return {image, [tags](TIFF *tif)
            {
                TIFFSetField(tif, TIFFTAG_XRESOLUTION, 72.0);
                TIFFSetField(tif, TIFFTAG_YRESOLUTION, 72.0);
                if (tags)
                {
                    tags(tif);
                }
            }};
}

/* The widths of the pages of the PDF of @p pages, in order. */
std::vector<int> pageWidths(const std::vector<Page> &pages)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_pages.tiff");
    EXPECT_TRUE(writePages(in, pages));
    const Conversion out = convert(scratch, "tool_tiff2pdf_pages", {}, in);
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    std::vector<int> widths;
    for (const std::string &box : mediaBoxes(out.pdf))
    {
        const std::vector<double> numbers = pdfNumbers(box);
        widths.push_back(numbers.size() == 4 ? static_cast<int>(numbers[2])
                                             : -1);
    }
    EXPECT_EQ(pdfValue(out.pdf, "/Count "),
              std::to_string(widths.size()) + " ");
    return widths;
}

TagSetup pageNumber(uint16_t page, uint16_t total)
{
    return [page, total](TIFF *tif)
    { TIFFSetField(tif, TIFFTAG_PAGENUMBER, page, total); };
}

TagSetup subfileType(uint32_t type)
{
    return [type](TIFF *tif) { TIFFSetField(tif, TIFFTAG_SUBFILETYPE, type); };
}

TEST(Tiff2PdfStructure, PagesFollowTheDirectories)
{
    EXPECT_EQ(pageWidths({widthPage(10), widthPage(20), widthPage(30)}),
              (std::vector<int>{10, 20, 30}));
}

TEST(Tiff2PdfStructure, PagesAreSortedByPageNumber)
{
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(2, 3)),
                          widthPage(20, pageNumber(0, 3)),
                          widthPage(30, pageNumber(1, 3))}),
              (std::vector<int>{20, 30, 10}));
    /* equal numbers keep the order of the file */
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(1, 0)),
                          widthPage(20, pageNumber(1, 0)),
                          widthPage(30, pageNumber(0, 0))}),
              (std::vector<int>{30, 10, 20}));
    /* a page number beyond the total is replaced by the total */
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(9, 1)),
                          widthPage(20, pageNumber(2, 3)),
                          widthPage(30, pageNumber(0, 3))}),
              (std::vector<int>{30, 10, 20}));
}

TEST(Tiff2PdfStructure, SubfileTypeSelectsThePages)
{
    EXPECT_EQ(
        pageWidths(
            {widthPage(10, subfileType(0)),
             widthPage(20, subfileType(FILETYPE_REDUCEDIMAGE)),
             widthPage(30, subfileType(FILETYPE_PAGE | FILETYPE_REDUCEDIMAGE)),
             widthPage(40, subfileType(FILETYPE_MASK)), widthPage(50)}),
        (std::vector<int>{10, 30, 50}));
    /* PageNumber makes a page of a reduced image */
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(0, 2)),
                          widthPage(20,
                                    [](TIFF *tif)
                                    {
                                        TIFFSetField(tif, TIFFTAG_PAGENUMBER, 1,
                                                     2);
                                        TIFFSetField(tif, TIFFTAG_SUBFILETYPE,
                                                     FILETYPE_REDUCEDIMAGE);
                                    })}),
              (std::vector<int>{10, 20}));
}

/* A SubIFD is not a page, whatever it holds. */
TEST(Tiff2PdfStructure, SubIfdsAreNotPages)
{
    for (const uint32_t type : {static_cast<uint32_t>(FILETYPE_PAGE),
                                static_cast<uint32_t>(FILETYPE_REDUCEDIMAGE)})
    {
        SCOPED_TRACE(type);
        const uint64_t offset = 0;
        EXPECT_EQ(
            pageWidths(
                {widthPage(10, [&offset](TIFF *tif)
                           { TIFFSetField(tif, TIFFTAG_SUBIFD, 1, &offset); }),
                 widthPage(20, subfileType(type)), widthPage(30)}),
            (std::vector<int>{10, 30}));
    }
}

/* TODO(maintainer): cite the issue number once filed.  A file with no page
 * gives a PDF with no page, and success. */
TEST(Tiff2PdfStructure, NoPageAtAll)
{
    EXPECT_EQ(pageWidths({widthPage(10, subfileType(FILETYPE_REDUCEDIMAGE))}),
              std::vector<int>{});
}

/* Each page has its own colour space, tiles and palette. */
TEST(Tiff2PdfStructure, MixedPages)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_mixed.tiff");
    const Img tiled = tiledImage(PHOTOMETRIC_RGB, 3);
    Img palette;
    palette.photometric = PHOTOMETRIC_PALETTE;
    ASSERT_TRUE(
        writePages(in, {{tiled, TagSetup()},
                        {palette, [](TIFF *tif) { setColorMap(tif, 8, 257); }},
                        {Img(), TagSetup()}}));
    const Conversion out = convert(scratch, "tool_tiff2pdf_mixed", {}, in);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(pdfValue(out.pdf, "/Count "), "3 ");
    const std::string rgb = asString(patternSamples(tiled));
    EXPECT_EQ(imageData(out.pdf),
              (std::vector<std::string>{cropTile(rgb, tiled, 3, 0, 0),
                                        cropTile(rgb, tiled, 3, 32, 0),
                                        cropTile(rgb, tiled, 3, 0, 16),
                                        cropTile(rgb, tiled, 3, 32, 16),
                                        asString(patternSamples(palette)),
                                        asString(patternSamples(Img()))}));
    std::vector<std::string> spaces(4, "/DeviceRGB ");
    spaces.emplace_back("[ /Indexed /DeviceRGB ");
    spaces.emplace_back("/DeviceGray ");
    EXPECT_EQ(pdfValues(out.pdf, "/ColorSpace "), spaces);
    const std::vector<std::string> lookups = pdfValues(out.pdf, "\n255 ");
    ASSERT_EQ(lookups.size(), 1u);
    const std::string table = lookups[0].substr(0, lookups[0].find(' '));
    EXPECT_EQ(streamAfter(out.pdf, "\n" + table + " 0 obj"), paletteTable(8));
}

/* JPEG strips whose restart interval does not fit in 16 bits, here 512 x 129
 * blocks, are re-encoded. */
TEST(Tiff2PdfStructure, JpegStripsTooLargeToJoinAreReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 4096;
    image.length = 1040;
    image.rowsPerStrip = 1032;
    image.compression = COMPRESSION_JPEG;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_bigstrips", image, {});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(
        out.result.errors,
        "the restart interval or image height is not representable, "
        "re-encoding it"))
        << out.result.errors;
    EXPECT_FALSE(tifftest::contains(out.pdf, "/Filter"));
    ASSERT_EQ(imageData(out.pdf).size(), 1u);
    EXPECT_EQ(imageData(out.pdf)[0].size(), 4096u * 1040u);
}

/* ------------------------- limits and bad input ---------------------- */

/* The page image needs 1100000 bytes, the tile 1081600. */
TEST(Tiff2PdfLimits, ImageOverTheMemoryLimitFails)
{
    for (const bool tiled : {false, true})
    {
        SCOPED_TRACE(tiled);
        tifftest::ScratchFiles scratch;
        Img image;
        image.width = 1100;
        image.length = 1000;
        if (tiled)
        {
            image.width = image.length = 1040;
            image.tileWidth = image.tileLength = 1040;
        }
        const std::string size = tiled ? "1081600" : "1100000";
        const std::string in = scratch.add("tool_tiff2pdf_limit.tiff");
        ASSERT_TRUE(writeImage(in, image));
        const Conversion out =
            convert(scratch, "tool_tiff2pdf_limit", {"-m", "1"}, in);
        EXPECT_EQ(out.result.exitCode, 1);
        EXPECT_TRUE(tifftest::contains(
            out.result.errors,
            "Allocation of " + size +
                " bytes is forbidden. Limit is 1048576. Use -m option to "
                "change limit"))
            << out.result.errors;
        for (const char *limit : {"0", "2"})
        {
            SCOPED_TRACE(limit);
            const Conversion ok =
                convert(scratch, "tool_tiff2pdf_limit", {"-m", limit}, in);
            EXPECT_EQ(ok.result.exitCode, 0) << ok.result.errors;
        }
    }
}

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
    /* TODO(maintainer): cite the issue number once filed.  An indexed CMYK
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
            entries.push_back(
                raw.entryLong(TIFFTAG_STRIPOFFSETS, {offset, offset + 96}));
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
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertRaw(scratch, "tool_tiff2pdf_emptystrip", image);
    EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(out.result.errors,
                                   "Invalid strip byte count 0, strip 1"))
        << out.result.errors;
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

/* TODO(maintainer): cite the issue number once filed.  A strip which is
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
