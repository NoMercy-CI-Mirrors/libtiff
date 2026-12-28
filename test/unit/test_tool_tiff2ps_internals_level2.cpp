/*
 * In-process tests of the writers of PostScript levels 2 and 3 of tiff2ps
 * (tools/tiff2ps/level2.c): see test_tool_tiff2ps_internals.cpp.  Those here
 * are the depth of a colour map, the swapping of 16-bit samples, and the checks
 * which no file opened for reading, and no image which the check of the tags
 * passes, can reach.
 */

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"

using namespace tiff2psinternals;

namespace
{

using Tiff2PsInternalsLevel2 = Tiff2psState;

std::string flipped(std::string bytes, tsize_t count, uint16_t bits = 16)
{
    tiff2ps_bitspersample = bits;
    tiff2ps_PS_FlipBytes(reinterpret_cast<unsigned char *>(bytes.data()),
                         count);
    return bytes;
}

/* A map is of 16-bit values if one of the first n of any of its three tables
 * is 256 or more, and else of 8-bit values, with a warning. */
TEST_F(Tiff2PsInternalsLevel2, DepthOfAColorMap)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    const std::array<uint16_t, 3> low = {0, 255, 1};
    const std::array<uint16_t, 3> high = {0, 1, 256};
    const auto depth = [&](const std::array<uint16_t, 3> &red,
                           const std::array<uint16_t, 3> &green,
                           const std::array<uint16_t, 3> &blue, int n = 3)
    {
        std::array<uint16_t, 3> r = red;
        std::array<uint16_t, 3> g = green;
        std::array<uint16_t, 3> b = blue;
        return tiff2ps_checkcmap(nullptr, n, r.data(), g.data(), b.data());
    };
    EXPECT_EQ(depth(high, low, low), 16);
    EXPECT_EQ(depth(low, high, low), 16);
    EXPECT_EQ(depth(low, low, high), 16);
    EXPECT_TRUE(tifftest::GlobalDiagnostics::warnings().empty());
    EXPECT_EQ(depth(low, low, low), 8);
    /* The entries from n on are not read. */
    EXPECT_EQ(depth(high, high, high, 2), 8);
    EXPECT_EQ(depth(high, high, high, 0), 8);
    ASSERT_EQ(tifftest::GlobalDiagnostics::warnings().size(), 3U);
    EXPECT_NE(tifftest::GlobalDiagnostics::warnings()[0].find(
                  "Assuming 8-bit colormap"),
              std::string::npos);
}

/* Whole pairs are swapped, for samples of more than 8 bits only. */
TEST_F(Tiff2PsInternalsLevel2, BytesAreSwappedInPairs)
{
    EXPECT_EQ(flipped("abcd", 4), "badc");
    EXPECT_EQ(flipped("abcde", 5), "badce");
    EXPECT_EQ(flipped("ab", 1), "ab");
    EXPECT_EQ(flipped("ab", 0), "ab");
    EXPECT_EQ(flipped("ab", -1), "ab");
    EXPECT_EQ(flipped("abcd", 4, 8), "abcd");
}

/* The level 2 page of @p image, which is written; @p result is what the writer
 * returns. */
template <class Change>
std::string page(const Image &image, const Change &change, int result = TRUE)
{
    const toolinputs::MemoryInput input("in.tif", {image});
    if (input.get() == nullptr)
    {
        return std::string();
    }
    adopt(input.get(), image);
    tiff2ps_level2 = TRUE;
    change();
    return writtenBy(
        [&](std::FILE *fd)
        {
            EXPECT_EQ(
                tiff2ps_PS_Lvl2page(fd, input.get(), image.width, image.length),
                result);
        });
}

/* The library refuses a palette file without a colour map, or gives it one. */
TEST_F(Tiff2PsInternalsLevel2, APaletteWithoutItsMapHasNoColourSpace)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    const std::string text =
        page(counted(4, 2), [] { tiff2ps_photometric = PHOTOMETRIC_PALETTE; });
    EXPECT_EQ(text.find("setcolorspace"), std::string::npos) << text;
    EXPECT_NE(text.find("/ImageType 1"), std::string::npos) << text;
    EXPECT_TRUE(
        diagnostics_.errorsContain("Palette image w/o \"Colormap\" tag"));
}

/* An image of one colour sample which is neither grey nor a palette, which
 * checkImage() refuses. */
TEST_F(Tiff2PsInternalsLevel2, ASingleSampleOfAnotherKindIsDecodedAsGrey)
{
    const std::string text = page(
        counted(4, 2), [] { tiff2ps_photometric = PHOTOMETRIC_SEPARATED; });
    EXPECT_NE(text.find("/DeviceCMYK setcolorspace"), std::string::npos)
        << text;
    EXPECT_NE(text.find("/Decode [0 1]\n"), std::string::npos) << text;
}

/* Two colour samples and an alpha channel.  For a grey image the library
 * takes the second colour sample as a further extra sample, so there is then
 * no alpha.  It does not do so for LogL: a LogL file of three samples with
 * associated alpha passes checkImage() with two colour samples, but the codec
 * refuses to decode it, so no data reaches the matting.  The samples are
 * matted against white and, as for RGB (Tiff2PsLevel2.RgbAlphaIsCutToAThird),
 * only as many bytes as there are pixels are written. */
TEST_F(Tiff2PsInternalsLevel2, TwoColourSamplesWithAlphaAreMatted)
{
    Image image = counted(4, 1, 3);
    image.data = {10, 20, 155, 30, 40, 255, 50, 60, 255, 70, 80, 255};
    const std::string text = page(image,
                                  []
                                  {
                                      tiff2ps_extrasamples = 1;
                                      tiff2ps_alpha = TRUE;
                                  });
    const std::optional<std::string_view> data = pstool::after(text, "exec");
    ASSERT_TRUE(data) << text;
    const std::optional<Bytes> bytes = pstool::decodeHex(*data);
    ASSERT_TRUE(bytes) << text;
    EXPECT_EQ(*bytes, (Bytes{110, 120, 30, 40}));
}

/* A handle on which no strip or tile has been written has no byte counts. */
TEST_F(Tiff2PsInternalsLevel2, WithoutByteCountsThereIsNoData)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    for (const bool tiled : {false, true})
    {
        tifftest::MemoryTiff memory;
        TIFF *tif = memory.open("w");
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 16U), 1);
        EXPECT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 16U), 1);
        if (tiled)
        {
            EXPECT_EQ(TIFFSetField(tif, TIFFTAG_TILEWIDTH, 16U), 1);
            EXPECT_EQ(TIFFSetField(tif, TIFFTAG_TILELENGTH, 16U), 1);
        }
        tiff2ps_level2 = TRUE;
        tiff2ps_samplesperpixel = 1;
        tiff2ps_bitspersample = 8;
        tiff2ps_photometric = PHOTOMETRIC_MINISBLACK;
        tiff2ps_compression = COMPRESSION_NONE;
        tiff2ps_tf_numberstrips = 1;
        tiff2ps_tf_rowsperstrip = 16;
        const std::string text = writtenBy(
            [&](std::FILE *fd)
            { EXPECT_EQ(tiff2ps_PS_Lvl2page(fd, tif, 16, 16), FALSE); });
        EXPECT_EQ(text.substr(text.size() < 5 ? 0 : text.size() - 5), "exec\n")
            << text;
        TIFFClose(tif);
        EXPECT_TRUE(diagnostics_.errorsContain(
            tiled ? "Can't read bytecounts of tiles"
                  : "Can't read bytecounts of strips"));
    }
}

} // namespace
