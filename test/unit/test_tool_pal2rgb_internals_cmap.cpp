/*
 * In-process tests of tools/pal2rgb/cmap.c: whether a colour map is taken to
 * hold 16-bit values, or the 8-bit values of old files.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include <gtest/gtest.h>

#include "pal2rgb_internals.h"
#include "tiff_test_support.h"

using pal2rgbinternals::Pal2rgbState;
using tifftest::capture;
using tifftest::Output;

namespace
{

/* The three tables of a map of four entries. */
struct Map
{
    std::array<uint16_t, 4> red{0, 1, 2, 255};
    std::array<uint16_t, 4> green{255, 3, 2, 1};
    std::array<uint16_t, 4> blue{0, 255, 0, 255};
};

const char *const kAssumes8 = "Warning, assuming 8-bit colormap.\n";

/* What pal2rgb_checkcmap() returns for the first @p n entries, and what it
 * writes to standard error. */
int checked(Map &map, int n, std::string &errors)
{
    int depth = 0;
    const Output output = capture(
        [&]
        {
            depth = pal2rgb_checkcmap(n, map.red.data(), map.green.data(),
                                      map.blue.data());
        });
    EXPECT_EQ(output.out, "");
    errors = output.err;
    return depth;
}

using Pal2rgbInternalsCmap = Pal2rgbState;

TEST_F(Pal2rgbInternalsCmap, ValuesUpTo255AreEightBitAndReported)
{
    Map map;
    std::string errors;
    EXPECT_EQ(checked(map, 4, errors), 8);
    EXPECT_EQ(errors, kAssumes8);
    /* The map is not changed. */
    const Map original;
    EXPECT_EQ(map.red, original.red);
    EXPECT_EQ(map.green, original.green);
    EXPECT_EQ(map.blue, original.blue);
}

/* A value of 256 in any table, in any entry, makes the map a 16-bit one,
 * and nothing is written. */
TEST_F(Pal2rgbInternalsCmap, AValueOf256AnywhereIsSixteenBit)
{
    for (size_t table = 0; table < 3; table++)
    {
        for (size_t entry = 0; entry < 4; entry++)
        {
            for (const uint16_t value : {uint16_t{256}, uint16_t{65535}})
            {
                Map map;
                std::array<uint16_t, 4> &values = table == 0   ? map.red
                                                  : table == 1 ? map.green
                                                               : map.blue;
                values[entry] = value;
                std::string errors;
                EXPECT_EQ(checked(map, 4, errors), 16)
                    << table << ' ' << entry << ' ' << value;
                EXPECT_EQ(errors, "");
            }
        }
    }
}

/* Only the number of entries given is looked at. */
TEST_F(Pal2rgbInternalsCmap, EntriesBeyondTheCountAreNotLookedAt)
{
    for (const int n : {0, 1, 3})
    {
        Map map;
        map.red[static_cast<size_t>(n)] = 65535;
        std::string errors;
        EXPECT_EQ(checked(map, n, errors), 8) << n;
        EXPECT_EQ(errors, kAssumes8) << n;
    }
}

} // namespace
