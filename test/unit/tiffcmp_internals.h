/*
 * Shared fixtures for the in-process tests of the tiffcmp modules
 * (test_tool_tiffcmp_internals*.cpp), which link the tool_tiffcmp library.
 * Everything here is header-only; the program is one, and the test files
 * include it once each.
 *
 * The tool keeps its options, the geometry of the first file's image and the
 * results of the comparison in file-scope variables.  Every test uses a
 * fixture derived from TiffcmpState, which gives them their start-up values
 * before and after the test.  The variables and their start-up values are
 * listed once, in TIFFCMP_STATE; TiffcmpInternalsState (in
 * test_tool_tiffcmp_internals.cpp) checks the list against the tool.
 */

#ifndef TIFFCMP_INTERNALS_H
#define TIFFCMP_INTERNALS_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffcmp.h"
#include "tiffcmp_inputs.h"
#include "tiffio.h"

/* X(name, start-up value) for every variable which tiffcmp.h declares. */
#define TIFFCMP_STATE(X)                                                       \
    X(tiffcmp_stopondiff, 1)                                                   \
    X(tiffcmp_stoponfirsttag, 1)                                               \
    X(tiffcmp_bitspersample, static_cast<uint16_t>(1))                         \
    X(tiffcmp_samplesperpixel, static_cast<uint16_t>(1))                       \
    X(tiffcmp_sampleformat, static_cast<uint16_t>(SAMPLEFORMAT_UINT))          \
    X(tiffcmp_imagewidth, static_cast<uint32_t>(0))                            \
    X(tiffcmp_imagelength, static_cast<uint32_t>(0))                           \
    X(tiffcmp_differences, 0)                                                  \
    X(tiffcmp_comparefailed, 0)

namespace tiffcmpinternals
{

using tiffcmptool::Image;
using tifftest::capture;
using tifftest::Output;

inline void resetState()
{
#define TIFFCMP_RESET(name, value) name = value;
    TIFFCMP_STATE(TIFFCMP_RESET)
#undef TIFFCMP_RESET
}

/*
 * A file of images held in memory and open for reading under the name given,
 * which the tool prints.  What the library reports for it goes to library_,
 * so that standard error holds only what the tool wrote.
 */
class Input
{
  public:
    Input(const char *name, const std::vector<Image> &images)
    {
        memory_.data() = tiffcmptool::fileBytes(images);
        tif_ = memory_.open("r", library_.options());
        if (tif_ != nullptr)
        {
            TIFFSetFileName(tif_, name);
        }
        else
        {
            ADD_FAILURE() << "cannot open " << name;
        }
    }
    ~Input()
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
        }
    }
    Input(const Input &) = delete;
    Input &operator=(const Input &) = delete;

    TIFF *get() const { return tif_; }

    bool libraryReported(const char *text) const
    {
        return library_.errorsContain(text);
    }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

/* The two files of one test, "a.tif" and "b.tif". */
struct Inputs
{
    Inputs(const std::vector<Image> &first, const std::vector<Image> &second)
        : a("a.tif", first), b("b.tif", second)
    {
    }
    Input a;
    Input b;
};

/* The tool's start-up state. */
class TiffcmpState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

} // namespace tiffcmpinternals

#endif /* TIFFCMP_INTERNALS_H */
