/*
 * Shared fixture for the in-process tests of the tiff2ps modules
 * (test_tool_tiff2ps_internals*.cpp), which link the tool_tiff2ps library.
 *
 * The tool keeps its options, the tags of the current image, the strip
 * geometry and the ASCII85 line state in file-scope variables.  Every test uses
 * a fixture derived from Tiff2psState, which gives every variable its start-up
 * value before and after the test.  The variables and their start-up values are
 * listed once, in TIFF2PS_STATE; Tiff2PsInternalsState (in
 * test_tool_tiff2ps_internals.cpp) checks the list against the tool.
 *
 * filename, title and creator point at argv strings in main(); the tool
 * allocates none of them, so the reset frees nothing.
 *
 * The variables which are static in a module cannot be reset.  Each is written
 * again before it is read (ascii85buf and ascii85count by Ascii85Init(), which
 * a test calls first; ps_bytesperrow by the writers of level 1; the buffer of
 * Ascii85Encode() by each call), except npages of TIFF2PS(), which counts the
 * pages of every call of the process.  A test which calls TIFF2PS() therefore
 * asserts no absolute page number.
 *
 * The writers take a FILE *: writtenBy() gives one and returns what was
 * written to it, and ReadOnlyStream one on which every write fails.
 */

#ifndef TIFF2PS_INTERNALS_H
#define TIFF2PS_INTERNALS_H

#ifdef _WIN32
/* tif_config.h lets tiffio.h include windows.h, which is to define no min or
 * max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "tif_config.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include <gtest/gtest.h>

#include "tiff2ps.h"
#include "tiff2ps_inputs.h"
#include "tiff2ps_steps.h"
#include "tiff_test_support.h"
#include "tool_memory_input.h"
#include "tool_postscript.h"
#include "tool_scratch_file.h"
#include "tool_state_scan.h"

namespace tiff2psinternals
{

/* The start-up value of tiff2ps_hex, which is constant-initialised. */
inline const char *const kHexAtStart = tiff2ps_hex;
inline constexpr std::array<char, 12> kNoOrientation{};
inline constexpr tmsize_t kDefaultMaxMalloc = 256 * 1024 * 1024;

} // namespace tiff2psinternals

/* X(name, start-up value) for every variable which tiff2ps.h declares. */
#define TIFF2PS_STATE(X)                                                       \
    X(tiff2ps_maxMalloc, tiff2psinternals::kDefaultMaxMalloc)                  \
    X(tiff2ps_ascii85_g, 0)                                                    \
    X(tiff2ps_interpolate, 1)                                                  \
    X(tiff2ps_level2, 0)                                                       \
    X(tiff2ps_level3, 0)                                                       \
    X(tiff2ps_printAll, 0)                                                     \
    X(tiff2ps_generateEPSF, 1)                                                 \
    X(tiff2ps_PSduplex, 0)                                                     \
    X(tiff2ps_PStumble, 0)                                                     \
    X(tiff2ps_PSavoiddeadzone, 1)                                              \
    X(tiff2ps_maxPageHeight, 0.0)                                              \
    X(tiff2ps_maxPageWidth, 0.0)                                               \
    X(tiff2ps_splitOverlap, 0.0)                                               \
    X(tiff2ps_rotation_g, 0)                                                   \
    X(tiff2ps_auto_rotate_g, 0)                                                \
    X(tiff2ps_filename, nullptr)                                               \
    X(tiff2ps_title, nullptr)                                                  \
    X(tiff2ps_creator, nullptr)                                                \
    X(tiff2ps_pageOrientation, tiff2psinternals::kNoOrientation)               \
    X(tiff2ps_useImagemask, 0)                                                 \
    X(tiff2ps_res_unit, 0)                                                     \
    X(tiff2ps_ascii85breaklen, 0)                                              \
    X(tiff2ps_samplesperpixel, 0)                                              \
    X(tiff2ps_bitspersample, 0)                                                \
    X(tiff2ps_planarconfiguration, 0)                                          \
    X(tiff2ps_photometric, 0)                                                  \
    X(tiff2ps_compression, 0)                                                  \
    X(tiff2ps_extrasamples, 0)                                                 \
    X(tiff2ps_alpha, 0)                                                        \
    X(tiff2ps_tf_bytesperrow, 0)                                               \
    X(tiff2ps_tf_rowsperstrip, 0U)                                             \
    X(tiff2ps_tf_numberstrips, 0U)                                             \
    X(tiff2ps_hex, tiff2psinternals::kHexAtStart)

namespace tiff2psinternals
{

using toolinputs::Bytes;
using toolinputs::Image;

/* The tool's start-up state, with its diagnostics captured. */
class Tiff2psState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

    static void reset()
    {
#define TIFF2PS_RESET(name, value) toolstate::restore(name, value);
        TIFF2PS_STATE(TIFF2PS_RESET)
#undef TIFF2PS_RESET
    }

    /* The errors and warnings of the tool, which has no handle of its own. */
    tifftest::GlobalDiagnostics diagnostics_;
};

/* What @p call(stream) writes to the stream. */
template <class Call> std::string writtenBy(const Call &call)
{
    std::FILE *stream = tifftest::openScratchFile();
    if (stream == nullptr)
    {
        ADD_FAILURE() << "no scratch file";
        return std::string();
    }
    call(stream);
    std::string text;
    if (std::fflush(stream) != 0 || std::fseek(stream, 0, SEEK_END) != 0)
    {
        ADD_FAILURE() << "cannot read the scratch file";
    }
    else
    {
        const long size = std::ftell(stream);
        text.assign(size > 0 ? static_cast<size_t>(size) : 0U, '\0');
        EXPECT_EQ(std::fseek(stream, 0, SEEK_SET), 0);
        EXPECT_EQ(std::fread(text.data(), 1, text.size(), stream), text.size());
    }
    (void)std::fclose(stream);
    return text;
}

/* A stream on which every write fails and sets the error indicator, because
 * its file is open for reading only, as POSIX requires (the tiff2pdf tests do
 * the same).  The file is removed with the object. */
class ReadOnlyStream
{
  public:
    ReadOnlyStream() : file_("tool_tiff2ps_internals_readonly_")
    {
        if (file_.write(std::string()))
        {
            stream_ = std::fopen(file_.path().c_str(), "rb");
        }
        EXPECT_NE(stream_, nullptr);
    }
    ~ReadOnlyStream()
    {
        if (stream_ != nullptr)
        {
            (void)std::fclose(stream_);
        }
    }
    ReadOnlyStream(const ReadOnlyStream &) = delete;
    ReadOnlyStream &operator=(const ReadOnlyStream &) = delete;

    std::FILE *get() const { return stream_; }

  private:
    toolscratch::ScratchFile file_;
    std::FILE *stream_ = nullptr;
};

/* Give the variables of the current image the tags of @p image, held by
 * @p tif, as TIFF2PS() does for a file which has them all. */
inline void adopt(TIFF *tif, const Image &image)
{
    tiff2ps_samplesperpixel = image.samples;
    tiff2ps_bitspersample = image.bits;
    tiff2ps_planarconfiguration = image.planar;
    tiff2ps_photometric = image.photometric;
    tiff2ps_compression = COMPRESSION_NONE;
    tiff2ps_tf_bytesperrow = TIFFScanlineSize(tif);
    tiff2ps_tf_numberstrips = TIFFNumberOfStrips(tif);
    tiff2ps_tf_rowsperstrip =
        image.rowsPerStrip != 0 ? image.rowsPerStrip : image.length;
}

/* An image of @p width by @p length whose bytes count up from 1. */
inline Image counted(uint32_t width, uint32_t length, uint16_t samples = 1,
                     uint16_t photometric = PHOTOMETRIC_MINISBLACK)
{
    Image image;
    image.width = width;
    image.length = length;
    image.samples = samples;
    image.photometric = photometric;
    const size_t count = toolinputs::imageBytes(image);
    Bytes data(count);
    for (size_t i = 0; i < count; i++)
    {
        data[i] = static_cast<uint8_t>(i * 7 + 1);
    }
    image.data = data;
    return image;
}

/* The placement operators of @p text are @p expected. */
inline testing::AssertionResult
steps(const std::string &text, const std::vector<tiff2pstool::Step> &expected)
{
    const std::vector<tiff2pstool::Step> found = tiff2pstool::stepsOf(text);
    if (tiff2pstool::sameSteps(found, expected))
    {
        return testing::AssertionSuccess();
    }
    testing::AssertionResult failure = testing::AssertionFailure();
    for (const tiff2pstool::Step &step : found)
    {
        failure << step << "; ";
    }
    return failure;
}

} // namespace tiff2psinternals

#endif /* TIFF2PS_INTERNALS_H */
