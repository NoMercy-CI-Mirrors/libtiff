/*
 * In-process tests of colormap.c of tiffmedian: the colour cell of a colour,
 * which lists the entries of the colour map that may be nearest to the
 * colours of a cube of 64 values a side, and the mapping of the histogram's
 * bins to the entries.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffmedian_internals.h"
#include "tool_allocation_refusal.h"

using namespace tiffmedianinternals;

namespace
{

/* The entries of a cell: the colour map index and the squared distance. */
using Entries = std::vector<std::pair<int, int>>;

Entries entriesOf(const C_cell &cell)
{
    Entries entries(static_cast<size_t>(cell.num_ents));
    for (int i = 0; i < cell.num_ents; i++)
    {
        entries[static_cast<size_t>(i)] = {cell.entries[i][0],
                                           cell.entries[i][1]};
    }
    return entries;
}

class TiffmedianInternalsColormap : public TiffmedianState
{
  protected:
    void TearDown() override
    {
#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION
        toolalloc::allowAll();
#endif
        TiffmedianState::TearDown();
    }

    /* The cell made for the colour @p colour, with the colour map @p map;
     * the array of cells is empty before. */
    static const C_cell *cellOf(const std::vector<Rgb> &map,
                                const std::array<int, 3> &colour)
    {
        setColours(map);
        allocateCells();
        return tiffmedian_create_colorcell(colour[0], colour[1], colour[2]);
    }
};

/* The entries in the cube of the colour are listed at distance 0.  Those
 * outside are listed, at their distance to the cube, if it is less than the
 * distance from the colour to the far side of the cube as seen from the
 * entries inside: here 3 * 55 * 55 = 9075, so 100 - 63 = 37 and 70 - 63 = 7
 * of red are in and 248 is out.  They are sorted by distance. */
TEST_F(TiffmedianInternalsColormap, ACellListsTheNearEntriesByDistance)
{
    const C_cell *cell = cellOf(
        {{100, 0, 0}, {70, 0, 0}, {8, 8, 8}, {248, 248, 248}}, {0, 0, 0});
    EXPECT_EQ(entriesOf(*cell), (Entries{{2, 0}, {1, 49}, {0, 1369}}));
}

/* The cell is kept at the place of the cube which holds the colour:
 * 200 >> 6 = 3, 70 >> 6 = 1 and 130 >> 6 = 2, so 3 * 16 + 1 * 4 + 2. */
TEST_F(TiffmedianInternalsColormap, ACellIsKeptAtThePlaceOfItsCube)
{
    const C_cell *cell = cellOf({{0, 0, 0}}, {200, 70, 130});
    EXPECT_EQ(tiffmedian_ColorCells[54], cell);
    EXPECT_EQ(cellsMade(), 1);
}

/* With no entry in the cube every entry is listed. */
TEST_F(TiffmedianInternalsColormap, ACellWithoutEntriesOfItsOwnListsAll)
{
    const C_cell *cell = cellOf({{0, 0, 0}, {248, 248, 248}}, {128, 128, 128});
    /* 128 away from the first on each side, 248 - 191 = 57 from the second */
    EXPECT_EQ(entriesOf(*cell), (Entries{{1, 9747}, {0, 49152}}));
}

/*
 * The distances are measured from the colour which first asks for the cell,
 * not from the corner of its cube: for (0, 0, 0) the entry (200, 0, 0) is too
 * far to be listed, and for (56, 0, 0), of the same cube, it is listed.  The
 * cell is then used for every colour of the cube, which is why a pixel can
 * get an entry which is not the nearest.
 *
 * TODO(maintainer): cite the issue number once filed.
 */
TEST_F(TiffmedianInternalsColormap, ACellDependsOnTheColourWhichMadeIt)
{
    const std::vector<Rgb> map = {{0, 0, 0}, {200, 0, 0}};
    EXPECT_EQ(entriesOf(*cellOf(map, {0, 0, 0})), (Entries{{0, 0}}));
    EXPECT_EQ(entriesOf(*cellOf(map, {56, 0, 0})),
              (Entries{{0, 0}, {1, 6561}}));
}

/* Each bin with pixels gets the index of the nearest entry, and each bin
 * without -1.  Bins of the same cube share a cell. */
TEST_F(TiffmedianInternalsColormap, EachBinWithPixelsGetsItsEntry)
{
    setColours({{0, 0, 0}, {248, 248, 248}, {0, 248, 0}});
    allocateCells();
    tiffmedian_histogram[1][1][1] = 5;
    tiffmedian_histogram[2][2][2] = 6;
    tiffmedian_histogram[30][30][30] = 7;
    tiffmedian_histogram[2][28][0] = 8;
    tiffmedian_map_colortable();
    EXPECT_EQ(tiffmedian_histogram[1][1][1], 0U);
    EXPECT_EQ(tiffmedian_histogram[2][2][2], 0U);
    EXPECT_EQ(tiffmedian_histogram[30][30][30], 1U);
    EXPECT_EQ(tiffmedian_histogram[2][28][0], 2U);
    size_t mapped = 0;
    for (const auto &plane : tiffmedian_histogram)
    {
        for (const auto &line : plane)
        {
            for (const uint32_t bin : line)
            {
                mapped += bin != static_cast<uint32_t>(-1) ? 1 : 0;
            }
        }
    }
    EXPECT_EQ(mapped, 4U);
    EXPECT_EQ(cellsMade(), 3);
}

/* Of two entries at the same distance, the one listed first is taken. */
TEST_F(TiffmedianInternalsColormap, OfTwoEntriesAsNearTheFirstIsTaken)
{
    setColours({{16, 0, 0}, {0, 0, 0}});
    allocateCells();
    tiffmedian_histogram[1][0][0] = 1;
    tiffmedian_map_colortable();
    EXPECT_EQ(tiffmedian_histogram[1][0][0], 0U);
}

#if defined(GTEST_HAS_DEATH_TEST) && defined(TIFFTEST_CAN_REFUSE_ALLOCATION)

class TiffmedianInternalsColormapDeathTest : public TiffmedianInternalsColormap
{
};

TEST_F(TiffmedianInternalsColormapDeathTest, ACellWhichCannotBeMadeExits)
{
    const auto size = static_cast<tmsize_t>(sizeof(C_cell));
    setColours({{0, 0, 0}});
    allocateCells();
    toolalloc::count(size);
    tiffmedian_create_colorcell(0, 0, 0);
    const int requests = toolalloc::counted();
    toolalloc::allowAll();
    if (requests != 1)
    {
        GTEST_SKIP() << "the allocation cannot be interposed here";
    }
    allocateCells();
    EXPECT_EXIT(
        {
            toolalloc::refuse(size);
            std::fputs("calling\n", stderr);
            tiffmedian_create_colorcell(0, 0, 0);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nNo space for color cell");
}

#endif

} // namespace
