/*
 * Shared fixtures for the in-process tests of the tiffset modules
 * (test_tool_tiffset_internals*.cpp), which link the tool_tiffset library.
 * Everything here is header-only; the program is one, and the test files
 * include it once each.
 *
 * The tool has one file-scope variable which changes, the memory limit.
 * Every test uses a fixture derived from TiffsetState, which gives it its
 * start-up value before and after the test.  The variables and their
 * start-up values are listed once, in TIFFSET_STATE; TiffsetInternalsState
 * (in test_tool_tiffset_internals.cpp) checks the list against the tool.
 */

#ifndef TIFFSET_INTERNALS_H
#define TIFFSET_INTERNALS_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffset.h"

/* X(name, start-up value) for every variable which tiffset.h declares. */
#define TIFFSET_STATE(X)                                                       \
    X(tiffset_maxMalloc, static_cast<tmsize_t>(256 * 1024 * 1024))

namespace tiffsetinternals
{

using tifftest::capture;
using tifftest::Output;

inline void resetState()
{
#define TIFFSET_RESET(name, value) name = value;
    TIFFSET_STATE(TIFFSET_RESET)
#undef TIFFSET_RESET
}

/*
 * A field descriptor of the tests' own, for the combinations of counts and
 * types which no field of libtiff has.  The tool reads it through the
 * TIFFField...() accessors and set_get_field_type only.
 */
class FakeField
{
  public:
    FakeField(TIFFDataType type, TIFFSetGetFieldType setGet,
              short writeCount = 1, unsigned char passCount = 0,
              uint32_t tag = 65000)
    {
        field_.field_tag = tag;
        field_.field_writecount = writeCount;
        field_.field_type = type;
        field_.set_get_field_type = setGet;
        field_.field_passcount = passCount;
        field_.field_name = name_;
    }
    FakeField(const FakeField &) = delete;
    FakeField &operator=(const FakeField &) = delete;

    const TIFFField *get() const { return &field_; }

  private:
    char name_[5] = "Fake";
    TIFFField field_{};
};

/* The tool's start-up state. */
class TiffsetState : public ::testing::Test
{
  protected:
    void SetUp() override { resetState(); }
    void TearDown() override { resetState(); }
};

struct TiffCloser
{
    void operator()(TIFF *tif) const { TIFFClose(tif); }
};
using TiffPtr = std::unique_ptr<TIFF, TiffCloser>;

/*
 * The start-up state, and an image being written in memory.  What the
 * library reports for it goes to library_, so that standard error holds only
 * what the tool wrote.
 */
class TiffsetImage : public TiffsetState
{
  protected:
    void SetUp() override
    {
        TiffsetState::SetUp();
        tif_.reset(memory_.open("w", library_.options()));
        ASSERT_NE(tif_, nullptr);
    }
    void TearDown() override
    {
        tif_.reset();
        TiffsetState::TearDown();
    }

    const TIFFField *field(uint32_t tag)
    {
        return TIFFFieldWithTag(tif_.get(), tag);
    }

    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TiffPtr tif_;
};

} // namespace tiffsetinternals

#endif /* TIFFSET_INTERNALS_H */
