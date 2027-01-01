/*
 * Shared fixture for the in-process tests of the tiffmedian modules
 * (test_tool_tiffmedian_internals*.cpp), which link the tool_tiffmedian
 * library.
 *
 * The tool keeps its options, the facts of its input, the histogram, the
 * colour boxes, the colour map and the colour cells in file-scope variables.
 * Every test uses a fixture derived from TiffmedianState, which frees what
 * was allocated and gives every variable its start-up value before and after
 * the test.  The variables and their start-up values are listed once, in
 * TIFFMEDIAN_STATE; TiffmedianInternalsState (in
 * test_tool_tiffmedian_internals.cpp) checks the list against the tool.
 */

#ifndef TIFFMEDIAN_INTERNALS_H
#define TIFFMEDIAN_INTERNALS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffmedian.h"
#include "tiffmedian_inputs.h"
#include "tool_converter_internals.h"
#include "tool_converter_readback.h"
#include "tool_state_scan.h"

namespace tiffmedianinternals
{

using namespace tiffmediantool;

/* The histogram and the colour map before anything has been counted. */
constexpr std::array<std::array<std::array<uint32_t, B_LEN>, B_LEN>, B_LEN>
    kNoPixels = {};
constexpr std::array<uint16_t, MAX_CMAP_SIZE> kNoColours = {};

/* The number of colour cells. */
constexpr int kCells = C_LEN * C_LEN * C_LEN;

} // namespace tiffmedianinternals

/* X(name, start-up value) for every variable which tiffmedian.h declares. */
#define TIFFMEDIAN_STATE(X)                                                    \
    X(tiffmedian_rm, tiffmedianinternals::kNoColours)                          \
    X(tiffmedian_gm, tiffmedianinternals::kNoColours)                          \
    X(tiffmedian_bm, tiffmedianinternals::kNoColours)                          \
    X(tiffmedian_num_colors, 0)                                                \
    X(tiffmedian_histogram, tiffmedianinternals::kNoPixels)                    \
    X(tiffmedian_freeboxes, static_cast<Colorbox *>(nullptr))                  \
    X(tiffmedian_usedboxes, static_cast<Colorbox *>(nullptr))                  \
    X(tiffmedian_ColorCells, static_cast<C_cell **>(nullptr))                  \
    X(tiffmedian_in, static_cast<TIFF *>(nullptr))                             \
    X(tiffmedian_out, static_cast<TIFF *>(nullptr))                            \
    X(tiffmedian_rowsperstrip, static_cast<uint32_t>(-1))                      \
    X(tiffmedian_compression, static_cast<uint16_t>(-1))                       \
    X(tiffmedian_bitspersample, static_cast<uint16_t>(1))                      \
    X(tiffmedian_samplesperpixel, static_cast<uint16_t>(0))                    \
    X(tiffmedian_imagewidth, 0U)                                               \
    X(tiffmedian_imagelength, 0U)                                              \
    X(tiffmedian_predictor, static_cast<uint16_t>(0))

namespace tiffmedianinternals
{

/* Free the colour cells and their array, as main() does. */
inline void freeCells()
{
    if (tiffmedian_ColorCells != nullptr)
    {
        for (int i = 0; i < kCells; i++)
        {
            _TIFFfree(tiffmedian_ColorCells[i]);
        }
        _TIFFfree(static_cast<void *>(tiffmedian_ColorCells));
        tiffmedian_ColorCells = nullptr;
    }
}

/* Make the empty array of colour cells, as main() does. */
inline void allocateCells()
{
    freeCells();
    tiffmedian_ColorCells = static_cast<C_cell **>(
        _TIFFmalloc(kCells * static_cast<tmsize_t>(sizeof(C_cell *))));
    if (tiffmedian_ColorCells == nullptr)
    {
        ADD_FAILURE() << "cannot allocate the colour cells";
        return;
    }
    _TIFFmemset(static_cast<void *>(tiffmedian_ColorCells), 0,
                kCells * static_cast<tmsize_t>(sizeof(C_cell *)));
}

/* The number of colour cells which have been made. */
inline int cellsMade()
{
    int made = 0;
    for (int i = 0; i < kCells; i++)
    {
        made += tiffmedian_ColorCells[i] != nullptr ? 1 : 0;
    }
    return made;
}

/* Make @p colours the colour map, as main() does after the median cut. */
inline void setColours(const std::vector<Rgb> &colours)
{
    tiffmedian_num_colors = static_cast<int>(colours.size());
    for (size_t i = 0; i < colours.size(); i++)
    {
        tiffmedian_rm[i] = colours[i][0];
        tiffmedian_gm[i] = colours[i][1];
        tiffmedian_bm[i] = colours[i][2];
    }
}

/* What main() reads of the input. */
inline void describe(const Image &image)
{
    tiffmedian_imagewidth = image.width;
    tiffmedian_imagelength = image.length;
    tiffmedian_samplesperpixel = image.samples;
}

/* Every bin of the histogram as tiffmedian_map_colortable() leaves a bin
 * without pixels. */
inline void mapNoBin()
{
    for (auto &plane : tiffmedian_histogram)
    {
        for (auto &line : plane)
        {
            for (uint32_t &bin : line)
            {
                bin = static_cast<uint32_t>(-1);
            }
        }
    }
}

/* The tool's start-up state. */
class TiffmedianState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

    /*
     * Make @p count colour boxes, all free, linked as main() links them.
     * The fixture frees them.
     */
    void makeBoxes(size_t count)
    {
        boxes_ = std::vector<Colorbox>(count);
        for (size_t i = 0; i < count; i++)
        {
            boxes_[i].next = i + 1 < count ? &boxes_[i + 1] : nullptr;
            boxes_[i].prev = i > 0 ? &boxes_[i - 1] : nullptr;
        }
        tiffmedian_freeboxes = count != 0 ? boxes_.data() : nullptr;
        tiffmedian_usedboxes = nullptr;
    }

    /* Move the first free box to the front of the used ones, as main() does
     * with the first box. */
    static Colorbox *useBox()
    {
        Colorbox *box = tiffmedian_freeboxes;
        tiffmedian_freeboxes = box->next;
        if (tiffmedian_freeboxes != nullptr)
        {
            tiffmedian_freeboxes->prev = nullptr;
        }
        box->next = tiffmedian_usedboxes;
        box->prev = nullptr;
        tiffmedian_usedboxes = box;
        if (box->next != nullptr)
        {
            box->next->prev = box;
        }
        return box;
    }

  private:
    void reset()
    {
        freeCells();
#define TIFFMEDIAN_RESET(name, value) toolstate::restore(name, value);
        TIFFMEDIAN_STATE(TIFFMEDIAN_RESET)
#undef TIFFMEDIAN_RESET
        boxes_.clear();
    }

    std::vector<Colorbox> boxes_;
};

} // namespace tiffmedianinternals

#endif /* TIFFMEDIAN_INTERNALS_H */
