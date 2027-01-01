/*
 * Shared fixture and helpers for the in-process tests of the tiffcrop modules
 * (test_tool_tiffcrop_internals*.cpp), which link the tool_tiffcrop library.
 *
 * The tool keeps its options and the size of its read buffer in file-scope
 * variables.  Every test uses a fixture derived from TiffcropState, which
 * gives every variable its start-up value before and after the test.  The
 * variables and their start-up values are listed once, in TIFFCROP_STATE;
 * TiffcropInternalsState (in test_tool_tiffcrop_internals.cpp) checks the
 * list against the tool.  The variables hold no memory which the tool
 * allocated, so the reset frees nothing.
 *
 * The statics of functions cannot be reset: prev_sectsize and prev_cropsize
 * of regions.c and findex of write.c.  A test which calls a function which
 * holds one does not depend on its starting value: it first makes the call
 * which sets it, compares two numbers, or runs in a child process of its own.
 *
 * Expectations come from the references of tool_samples.h, or are worked out
 * in the test.  The buffers given to the tool are as long as the data needs,
 * with the three further bytes which the tool allows for
 * (NUM_BUFF_OVERSIZE_BYTES), so that AddressSanitizer reports a longer read
 * or write.
 */

#ifndef TIFFCROP_INTERNALS_H
#define TIFFCROP_INTERNALS_H

#ifdef _WIN32
/* tif_config.h lets tiffio.h include windows.h, which is to define no min or
 * max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "tif_config.h"

#include <algorithm>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffcrop.h"
#include "tool_samples.h"
#include "tool_state_scan.h"

namespace tiffcropinternals
{

inline constexpr tmsize_t kDefaultMaxMalloc = 256 * 1024 * 1024;

} // namespace tiffcropinternals

/* X(name, start-up value) for every variable which tiffcrop.h declares. */
#define TIFFCROP_STATE(X)                                                      \
    X(tiffcrop_outtiled, -1)                                                   \
    X(tiffcrop_tilewidth, 0U)                                                  \
    X(tiffcrop_tilelength, 0U)                                                 \
    X(tiffcrop_config, 0)                                                      \
    X(tiffcrop_compression, 0)                                                 \
    X(tiffcrop_predictor, 0)                                                   \
    X(tiffcrop_fillorder, 0)                                                   \
    X(tiffcrop_rowsperstrip, 0U)                                               \
    X(tiffcrop_g3opts, 0U)                                                     \
    X(tiffcrop_ignore, 0)                                                      \
    X(tiffcrop_defg3opts, UINT32_MAX)                                          \
    X(tiffcrop_quality, 100)                                                   \
    X(tiffcrop_jpegcolormode, -1)                                              \
    X(tiffcrop_defcompression, static_cast<uint16_t>(-1))                      \
    X(tiffcrop_defpredictor, static_cast<uint16_t>(-1))                        \
    X(tiffcrop_pageNum, 0)                                                     \
    X(tiffcrop_check_buffsize, 0)                                              \
    X(tiffcrop_maxMalloc, tiffcropinternals::kDefaultMaxMalloc)

namespace tiffcropinternals
{

using toolsamples::Raster;
using Bytes = toolsamples::Bytes;

/* The bytes which the tool allows beyond an image. */
inline constexpr size_t kSpare = NUM_BUFF_OVERSIZE_BYTES;

/* A value which a routine that writes a byte replaces. */
inline constexpr uint8_t kUnwritten = 0xAA;

/* The tool's start-up state, with its diagnostics captured. */
class TiffcropState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

    static void reset()
    {
#define TIFFCROP_RESET(name, value) toolstate::restore(name, value);
        TIFFCROP_STATE(TIFFCROP_RESET)
#undef TIFFCROP_RESET
    }

    /* The one error reported holds @p module, at its start, and @p text. */
    ::testing::AssertionResult reported(const std::string &module,
                                        const std::string &text) const
    {
        const std::vector<std::string> &errors =
            tifftest::GlobalDiagnostics::errors();
        for (const std::string &error : errors)
        {
            if (error.compare(0, module.size() + 2, module + ": ") == 0 &&
                error.find(text) != std::string::npos)
            {
                return ::testing::AssertionSuccess();
            }
        }
        ::testing::AssertionResult failure = ::testing::AssertionFailure();
        failure << "no \"" << module << ": ..." << text << "\" among:";
        for (const std::string &error : errors)
        {
            failure << "\n  " << error;
        }
        return failure;
    }

    size_t errorCount() const
    {
        return tifftest::GlobalDiagnostics::errors().size();
    }

    /* The errors and warnings of the tool, which has no handle of its own. */
    tifftest::GlobalDiagnostics diagnostics_;
};

/* Print an error or warning of the tool or the library on standard error, as
 * the program does: the parent of a death test reads it there.  Call in the
 * statement of the death test, where the capturing handlers of the fixture
 * would keep the message. */
inline void printDiagnostic(const char *module, const char *format, va_list ap)
{
    if (module != nullptr)
    {
        std::fprintf(stderr, "%s: ", module);
    }
    std::vfprintf(stderr, format, ap);
    std::fputs(".\n", stderr);
}

/* The start of the statement of a death test: the marker, which shows that
 * the call was reached, and the messages on standard error. */
inline void callingWithMessages()
{
    std::fputs("calling\n", stderr);
    TIFFSetErrorHandler(printDiagnostic);
    TIFFSetWarningHandler(printDiagnostic);
}

/* The description of an upright image of the given size, its samples
 * together, at 72 pixels to the inch. */
inline struct image_data imageData(uint32_t width, uint32_t length,
                                   uint16_t spp = 1, uint16_t bps = 8)
{
    struct image_data image;
    tiffcrop_initImageData(&image);
    image.width = width;
    image.length = length;
    image.spp = spp;
    image.bps = bps;
    image.planar = PLANARCONFIG_CONTIG;
    image.photometric = spp >= 3 ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK;
    image.orientation = ORIENTATION_TOPLEFT;
    image.res_unit = RESUNIT_INCH;
    image.xres = 72.0F;
    image.yres = 72.0F;
    return image;
}

/* An image whose samples vary in every bit.  The first sample of a row is
 * the largest value of the depth and the last has its top bit alone, so that
 * a lost or misplaced end of a row shows. */
inline Raster pattern(uint32_t width, uint32_t length, uint16_t spp,
                      uint16_t bits)
{
    Raster image = toolsamples::blank(width, length, spp, bits);
    for (size_t i = 0; i < image.values.size(); i++)
    {
        uint32_t mixed = static_cast<uint32_t>(i + 1) * 0x9E3779B1U;
        mixed ^= mixed >> 15;
        mixed *= 0x85EBCA77U;
        mixed ^= mixed >> 13;
        image.values[i] = mixed >> (32U - bits);
    }
    const size_t row = size_t{width} * spp;
    for (uint32_t y = 0; y < length; y++)
    {
        image.values[y * row] = toolsamples::maxValue(bits);
        image.values[y * row + row - 1] = uint32_t{1} << (bits - 1U);
    }
    return image;
}

/* The packed rows of @p image, in the byte order of the host. */
inline Bytes packed(const Raster &image)
{
    return toolsamples::pack(image, toolsamples::hostOrder());
}

/* @p data followed by @p spare bytes of @p fill. */
inline Bytes padded(const Bytes &data, size_t spare = kSpare, uint8_t fill = 0)
{
    Bytes buffer(data.size() + spare, fill);
    std::copy(data.begin(), data.end(), buffer.begin());
    return buffer;
}

/* The first @p count bytes of @p buffer. */
inline Bytes first(const Bytes &buffer, size_t count)
{
    return Bytes(buffer.begin(),
                 buffer.begin() + static_cast<std::ptrdiff_t>(count));
}

/* Set every bit of the packed rows of @p image which follows the last sample
 * of its row, so that a routine which takes one into its output shows. */
inline void setPadBits(Bytes &data, const Raster &image)
{
    const size_t stride =
        toolsamples::rowBytes(image.width, image.samples, image.bits);
    const size_t used = size_t{image.width} * image.samples * image.bits;
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (size_t bit = used; bit < stride * 8; bit++)
        {
            uint8_t &byte = data.at(y * stride + bit / 8);
            byte = static_cast<uint8_t>(byte | (0x80U >> (bit % 8)));
        }
    }
}

/* The packed rows of @p image with every padding bit set. */
inline Bytes packedWithPadding(const Raster &image)
{
    Bytes data = packed(image);
    setPadBits(data, image);
    return data;
}

/* The samples @p from to @p from + @p count - 1 of the pixels in the columns
 * @p start to @p end - 1. */
inline Raster channels(const Raster &image, uint16_t from, uint16_t count,
                       uint32_t start, uint32_t end)
{
    Raster out =
        toolsamples::blank(end - start, image.length, count, image.bits);
    for (uint32_t y = 0; y < image.length; y++)
    {
        for (uint32_t x = start; x < end; x++)
        {
            for (uint16_t s = 0; s < count; s++)
            {
                out.at(x - start, y, s) =
                    image.at(x, y, static_cast<uint16_t>(from + s));
            }
        }
    }
    return out;
}

/* The bytes holding the top @p shift bits of @p head and after them the first
 * @p bits bits of @p data, the rest of the last byte being zero. */
inline Bytes appended(uint8_t head, unsigned shift, const Bytes &data,
                      size_t bits)
{
    Bytes out((shift + bits + 7) / 8);
    for (size_t i = 0; i < shift + bits; i++)
    {
        const bool set = i < shift ? (head & (0x80U >> i)) != 0
                                   : (data.at((i - shift) / 8) &
                                      (0x80U >> ((i - shift) % 8))) != 0;
        if (set)
        {
            out[i / 8] = static_cast<uint8_t>(out[i / 8] | (0x80U >> (i % 8)));
        }
    }
    return out;
}

/* A depth and a number of samples, and the routine which the tool uses for
 * them. */
struct Depth
{
    uint16_t bits;
    uint16_t spp;
};

inline void PrintTo(const Depth &depth, std::ostream *out)
{
    *out << depth.bits << " bits, " << depth.spp << " samples";
}

/* A test name such as "Bits12Samples3". */
inline std::string depthName(const ::testing::TestParamInfo<Depth> &info)
{
    return "Bits" + std::to_string(info.param.bits) + "Samples" +
           std::to_string(info.param.spp);
}

} // namespace tiffcropinternals

#endif /* TIFFCROP_INTERNALS_H */
