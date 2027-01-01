/*
 * In-process tests of the writers of PostScript level 1 of tiff2ps
 * (tools/tiff2ps/level1.c): see test_tool_tiff2ps_internals.cpp.  Those here
 * are the hexadecimal digits of a byte, and the checks of tags which the
 * check of the image keeps the command line from reaching.
 */

#include <array>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"

using namespace tiff2psinternals;

namespace
{

using Tiff2PsInternalsLevel1 = Tiff2psState;

TEST_F(Tiff2PsInternalsLevel1, EveryByteIsTwoHexadecimalDigits)
{
    EXPECT_STREQ(tiff2ps_hex, "0123456789abcdef");
    std::string expected;
    for (unsigned int c = 0; c < 256; c++)
    {
        std::array<char, 3> digits{};
        std::snprintf(digits.data(), digits.size(), "%02x", c);
        expected += digits.data();
    }
    EXPECT_EQ(writtenBy(
                  [](std::FILE *fd)
                  {
                      for (unsigned int c = 0; c < 256; c++)
                      {
                          tiff2ps_puthex(c, fd);
                      }
                  }),
              expected);
}

/* The page of level 1 of @p image, whose variables are changed by
 * @p change. */
template <class Change>
std::string page(const Image &image, const Change &change)
{
    const toolinputs::MemoryInput input("in.tif", {image});
    if (input.get() == nullptr)
    {
        return std::string();
    }
    adopt(input.get(), image);
    change();
    return writtenBy(
        [&](std::FILE *fd)
        { tiff2ps_PSpage(fd, input.get(), image.width, image.length); });
}

/* No data follows the operator which reads it. */
void expectNoData(const std::string &text)
{
    const std::optional<std::string_view> data =
        pstool::after(text, "false 3 colorimage");
    ASSERT_TRUE(data) << text;
    EXPECT_EQ(data->find_first_not_of("\r\n"), std::string_view::npos) << text;
}

/* checkImage() refuses an RGB image of two samples. */
TEST_F(Tiff2PsInternalsLevel1, FewerSamplesThanColoursHaveNoData)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    expectNoData(page(counted(4, 2, 2, PHOTOMETRIC_RGB), [] {}));
    EXPECT_TRUE(diagnostics_.errorsContain("Inconsistent value of es: -1"));
}

/* The library refuses a palette file without a colour map, or gives it one. */
TEST_F(Tiff2PsInternalsLevel1, APaletteWithoutItsMapHasNoData)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    expectNoData(
        page(counted(4, 2), [] { tiff2ps_photometric = PHOTOMETRIC_PALETTE; }));
    EXPECT_TRUE(
        diagnostics_.errorsContain("Palette image w/o \"Colormap\" tag"));
}

/* No file has a row so long that three times its size overflows. */
TEST_F(Tiff2PsInternalsLevel1, APaletteRowWhichOverflowsEndsThePage)
{
    const std::string text =
        page(counted(4, 2),
             []
             {
                 tiff2ps_photometric = PHOTOMETRIC_PALETTE;
                 tiff2ps_tf_bytesperrow =
                     std::numeric_limits<tmsize_t>::max() / 2;
             });
    EXPECT_EQ(text.find("/scanLine"), std::string::npos) << text;
    EXPECT_NE(text.find("%ImageData: "), std::string::npos) << text;
    EXPECT_TRUE(diagnostics_.errorsContain(
        "Integer overflow detected while calculating palette row size"));
}

} // namespace
