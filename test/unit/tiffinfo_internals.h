/*
 * Shared fixtures for the in-process tests of the tiffinfo modules
 * (test_tool_tiffinfo_internals*.cpp), which link the tool_tiffinfo library.
 * Everything here is header-only; the program is one, and the test files
 * include it once each.
 *
 * The tool keeps its options, exit status and memory limits in file-scope
 * variables.  Every test uses a fixture derived from TiffinfoState, which
 * gives each of them its start-up value before and after the test.  The
 * variables and their start-up values are listed once, in TIFFINFO_STATE;
 * TiffinfoInternalsState (in test_tool_tiffinfo_internals.cpp) checks the
 * list against the tool.
 */

#ifndef TIFFINFO_INTERNALS_H
#define TIFFINFO_INTERNALS_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffinfo.h"
#include "tiffinfo_images.h"
#include "tiffio.h"

/* X(name, start-up value) for every variable which tiffinfo.h declares. */
#define TIFFINFO_STATE(X)                                                      \
    X(tiffinfo_old_error_handler, static_cast<TIFFErrorHandler>(nullptr))      \
    X(tiffinfo_status, EXIT_SUCCESS)                                           \
    X(tiffinfo_showdata, 0)                                                    \
    X(tiffinfo_rawdata, 0)                                                     \
    X(tiffinfo_showwords, 0)                                                   \
    X(tiffinfo_readdata, 0)                                                    \
    X(tiffinfo_stoponerr, 1)                                                   \
    X(tiffinfo_maxMalloc, static_cast<tmsize_t>(256) * 1024 * 1024)            \
    X(tiffinfo_maxCumulatedMalloc, static_cast<tmsize_t>(0))

namespace tinfotest
{

using tiffinfoimages::addImage;
using tiffinfoimages::Bytes;
using tiffinfoimages::kOpaque;
using tiffinfoimages::Layout;
using tifftest::GlobalDiagnostics;
using tifftest::MemoryTiff;
using tifftest::RawTiff;

inline void resetState()
{
#define TIFFINFO_RESET(name, value) name = value;
    TIFFINFO_STATE(TIFFINFO_RESET)
#undef TIFFINFO_RESET
}

/* What @p call writes to standard output and to standard error. */
struct Output
{
    std::string out;
    std::string err;
};

template <typename Call> Output capture(const Call &call)
{
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    call();
    Output output;
    output.err = testing::internal::GetCapturedStderr();
    output.out = testing::internal::GetCapturedStdout();
    return output;
}

inline std::string repeated(const std::string &piece, unsigned times)
{
    std::string text;
    for (unsigned i = 0; i < times; i++)
    {
        text += piece;
    }
    return text;
}

/* @p size bytes counting up from @p first. */
inline Bytes counting(uint8_t first, size_t size)
{
    Bytes bytes(size);
    for (size_t i = 0; i < size; i++)
    {
        bytes[i] = static_cast<uint8_t>(first + i);
    }
    return bytes;
}

/*
 * The tool's start-up state, with the library's diagnostics captured, and
 * an image in memory opened as the tool opens its inputs.
 */
class TiffinfoState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override
    {
        close();
        resetState();
    }

    static std::vector<std::string> &errors()
    {
        return GlobalDiagnostics::errors();
    }

    /* Install the tool's error handler over the capturing one, as main()
     * does.  diag_ restores the original handlers. */
    static void installHandler()
    {
        tiffinfo_old_error_handler =
            TIFFSetErrorHandler(tiffinfo_PrivateErrorHandler);
    }

    void close()
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
            tif_ = nullptr;
        }
    }

    /* Open a file of one image, without strip chopping.  The chunks whose
     * index is in @p missing lie past the end of the file. */
    TIFF *openImage(const Layout &layout, const std::vector<Bytes> &chunks,
                    const std::vector<size_t> &missing = {})
    {
        close();
        RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::classic);
        addImage(raw, layout, chunks, missing);
        file_.data() = raw.bytes();
        tif_ = file_.open("rc");
        EXPECT_NE(tif_, nullptr);
        /* Load the strile arrays now, as an open without deferred loading
         * does, so that the tests count only the reads of data. */
        if (tif_ != nullptr)
        {
            (void)TIFFGetStrileByteCount(tif_, 0);
        }
        return tif_;
    }

    GlobalDiagnostics diag_;
    MemoryTiff file_;
    TIFF *tif_ = nullptr;
};

/* 4 x 3 8-bit pixels in two strips of two rows. */
inline Layout stripLayout()
{
    Layout layout;
    layout.length = 3;
    layout.rowsPerStrip = 2;
    return layout;
}

inline std::vector<Bytes> stripChunks()
{
    return {counting(1, 8), counting(9, 4)};
}

/* 2 x 2 pixels of two separate planes, a row in each strip: strips 0 and 1
 * are the first plane's. */
inline Layout separateLayout()
{
    Layout layout;
    layout.width = 2;
    layout.spp = 2;
    layout.planar = PLANARCONFIG_SEPARATE;
    layout.rowsPerStrip = 1;
    return layout;
}

inline std::vector<Bytes> separateChunks()
{
    return {{1, 2}, {3, 4}, {5, 6}, {7, 8}};
}

/* 32 x 32 1-bit pixels in four 16 x 16 tiles of 32 bytes each. */
inline Layout tileLayout()
{
    Layout layout;
    layout.width = 32;
    layout.length = 32;
    layout.bps = 1;
    layout.tileWidth = 16;
    layout.tileLength = 16;
    return layout;
}

inline std::vector<Bytes> tileChunks(unsigned count, uint8_t first)
{
    std::vector<Bytes> chunks(count);
    for (unsigned i = 0; i < count; i++)
    {
        chunks[i] = Bytes(32, static_cast<uint8_t>(first + i));
    }
    return chunks;
}

/* The decoded dump of one of tileChunks()'s tiles filled with @p byte,
 * headed "Tile (@p position):". */
inline std::string decodedTile(const std::string &position,
                               const std::string &byte)
{
    return "Tile (" + position + "):\n" +
           repeated(" " + byte + " " + byte + "\n", 16);
}

/* The raw dump of a tile of 32 bytes. */
inline std::string rawTile(unsigned number, const std::string &byte)
{
    return "Tile " + std::to_string(number) + ":\n " +
           repeated(" " + byte, 24) + "\n " + repeated(" " + byte, 8) + "\n";
}

} // namespace tinfotest

#endif /* TIFFINFO_INTERNALS_H */
