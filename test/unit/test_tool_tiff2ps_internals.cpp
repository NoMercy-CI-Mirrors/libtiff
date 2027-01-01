/*
 * In-process tests of the tiff2ps modules (tools/tiff2ps/), linked against the
 * tool_tiff2ps library.  This file checks the reset of the tool's variables,
 * and tests options.c and the pure functions of image.c and convert.c.  The
 * other modules are tested in test_tool_tiff2ps_internals_ascii85.cpp,
 * _dsc.cpp, _layout.cpp, _level1.cpp and _level2.cpp, and the failures of the
 * writers in _failure.cpp.
 *
 * These tests are of what the command line cannot reach and of each pure
 * function.  The command-line behaviour is tested by test_tool_tiff2ps*.cpp,
 * which run the program.  main() is not in the library: its option loop, its
 * checks of the options together and its loop over the files are tested only
 * by running the program.
 */

#include <cstdio>
#include <string>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"

using namespace tiff2psinternals;

namespace
{

TOOLSTATE_TESTS(Tiff2PsInternalsState, TIFF2PS_STATE,
                TIFFTEST_TIFF2PS_SOURCE_DIR, "tiff2ps.h", "ascii85buf",
                "ascii85count", "ps_bytesperrow", "encoded", "npages");

using Tiff2PsInternalsOptions = Tiff2psState;

TEST_F(Tiff2PsInternalsOptions, AllocationsOverTheLimitAreRefused)
{
    tiff2ps_maxMalloc = 10;
    const auto allocate = [](tmsize_t size)
    {
        void *block = tiff2ps_limitMalloc(size);
        const bool made = block != nullptr;
        _TIFFfree(block);
        return made;
    };
    const tifftest::Output within = tifftest::capture(
        [&]
        {
            EXPECT_TRUE(allocate(9));
            EXPECT_TRUE(allocate(10));
        });
    EXPECT_EQ(within.err, "");
    const tifftest::Output over =
        tifftest::capture([&] { EXPECT_FALSE(allocate(11)); });
    EXPECT_NE(over.err.find("allocation of 11 bytes is forbidden. Limit is "
                            "10."),
              std::string::npos)
        << over.err;
    const tifftest::Output negative =
        tifftest::capture([&] { EXPECT_FALSE(allocate(-1)); });
    EXPECT_NE(negative.err.find("allocation of -1 bytes is forbidden"),
              std::string::npos)
        << negative.err;
    /* 0 is no limit. */
    tiff2ps_maxMalloc = 0;
    EXPECT_TRUE(allocate(11));
}

#ifdef GTEST_HAS_DEATH_TEST

TEST(Tiff2PsInternalsUsageDeathTest, ExitsWithTheGivenStatus)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiff2ps_usage(2);
        },
        ::testing::ExitedWithCode(2), "calling\nLIBTIFF, Version ");
}

#endif /* GTEST_HAS_DEATH_TEST */

using Tiff2PsInternalsImage = Tiff2psState;

TEST_F(Tiff2PsInternalsImage, ColourSamplesOfEachPhotometric)
{
    EXPECT_EQ(tiff2ps_colourSamplesNeeded(PHOTOMETRIC_RGB), 3);
    EXPECT_EQ(tiff2ps_colourSamplesNeeded(PHOTOMETRIC_YCBCR), 3);
    EXPECT_EQ(tiff2ps_colourSamplesNeeded(PHOTOMETRIC_SEPARATED), 4);
    EXPECT_EQ(tiff2ps_colourSamplesNeeded(PHOTOMETRIC_PALETTE), 1);
    EXPECT_EQ(tiff2ps_colourSamplesNeeded(PHOTOMETRIC_MINISBLACK), 1);
    EXPECT_EQ(tiff2ps_colourSamplesNeeded(PHOTOMETRIC_MINISWHITE), 1);
}

TEST_F(Tiff2PsInternalsImage, NameOfEachPhotometric)
{
    EXPECT_STREQ(tiff2ps_photometricName(PHOTOMETRIC_RGB), "RGB");
    EXPECT_STREQ(tiff2ps_photometricName(PHOTOMETRIC_YCBCR), "YCbCr");
    EXPECT_STREQ(tiff2ps_photometricName(PHOTOMETRIC_SEPARATED), "CMYK");
    EXPECT_STREQ(tiff2ps_photometricName(PHOTOMETRIC_PALETTE), "palette");
    EXPECT_STREQ(tiff2ps_photometricName(PHOTOMETRIC_MINISBLACK), "greyscale");
    EXPECT_STREQ(tiff2ps_photometricName(PHOTOMETRIC_CIELAB), "greyscale");
}

/* The tag is read from the file, which opens whether or not the build has the
 * codec. */
TEST_F(Tiff2PsInternalsImage, TheCcittSchemes)
{
    const struct
    {
        uint16_t compression;
        bool ccitt;
    } cases[] = {{COMPRESSION_NONE, false},     {COMPRESSION_CCITTRLE, true},
                 {COMPRESSION_CCITTFAX3, true}, {COMPRESSION_CCITTFAX4, true},
                 {COMPRESSION_LZW, false},      {COMPRESSION_PACKBITS, false},
                 {COMPRESSION_CCITTRLEW, true}, {COMPRESSION_JPEG, false}};
    for (const auto &item : cases)
    {
        Image image;
        image.entries = {
            toolinputs::shortEntry(TIFFTAG_COMPRESSION, {item.compression})};
        const toolinputs::MemoryInput input("in.tif", {image});
        ASSERT_NE(input.get(), nullptr);
        EXPECT_EQ(tiff2ps_isCCITTCompression(input.get()) != 0, item.ccitt)
            << item.compression;
    }
}

/* main() gives res_unit only the values of -x and -y, and the library refuses
 * a file whose ResolutionUnit is not one of its three: any other value is
 * taken as inches, without a conversion. */
TEST_F(Tiff2PsInternalsImage, AnUnknownResolutionUnitIsTakenForInches)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    tiff2ps_res_unit = 4;
    const toolinputs::MemoryInput input("in.tif", {tiff2psinputs::wide()});
    ASSERT_NE(input.get(), nullptr);
    int pages = 0;
    const std::string text =
        writtenBy([&](std::FILE *fd)
                  { pages = tiff2ps_TIFF2PS(fd, input.get(), 0, 0, 0, 0, 0); });
    /* The count of pages is that of every call of the process. */
    EXPECT_GT(pages, 0);
    EXPECT_EQ(tiff2ps_res_unit, 4);
    EXPECT_TRUE(steps(text.substr(text.find("gsave"), text.find("%ImageData:") -
                                                          text.find("gsave")),
                      {tiff2pstool::scale(144, 72)}));
}

} // namespace
