/*
 * Tests of the readers of tool_tiff2ps.h which find the image data and the
 * dictionaries in the output of tiff2ps, on PostScript written out here.
 * No tool is run.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;

TEST(Tiff2PsDataReader, Level2HexChunksAreDecodedOneByOne)
{
    const std::string text = "%!PS\n"
                             "% PostScript Level 2 only.\n"
                             "/DeviceGray setcolorspace\n"
                             "exec\n"
                             "0102\n03>\n"
                             ">\n"
                             "abcd>\n"
                             "end\n"
                             "grestore\n";
    const std::optional<std::vector<Level2Image>> images =
        level2Images(text, false);
    ASSERT_TRUE(images);
    ASSERT_EQ(images->size(), 1u);
    EXPECT_EQ((*images)[0].setup, "% PostScript Level 2 only.\n"
                                  "/DeviceGray setcolorspace\n");
    EXPECT_EQ((*images)[0].chunks,
              (std::vector<Bytes>{{1, 2, 3}, {}, {0xab, 0xcd}}));
}

/* "exec" inside a line of data does not start an image, and the data of one
 * image does not reach into the next. */
TEST(Tiff2PsDataReader, Level2Ascii85AndTwoImages)
{
    const std::string one = "% PostScript Level 2 only.\n"
                            "exec\n"
                            "zz~>\n"
                            "end\n";
    const std::optional<std::vector<Level2Image>> images =
        level2Images(one + one, true);
    ASSERT_TRUE(images);
    ASSERT_EQ(images->size(), 2u);
    EXPECT_EQ((*images)[1].chunks, (std::vector<Bytes>{Bytes(8, 0)}));
}

TEST(Tiff2PsDataReader, Level2DataWhichIsNotOfTheFormIsRefused)
{
    const std::string head = "% PostScript Level 2 only.\nexec\n";
    EXPECT_FALSE(level2Images(head + "0102\nend\n", false));
    EXPECT_FALSE(level2Images(head + "01zz>\nend\n", false));
    EXPECT_FALSE(level2Images(head + "01>02\nend\n", false));
    EXPECT_FALSE(level2Images("exec\n01>\nend\n", false));
}

TEST(Tiff2PsDataReader, Level1ImageFromItsBanner)
{
    const std::string text = "%ImageData: 2 2 8 1 0 1 2 \"image\"\n"
                             "/scanLine 2 string def\n"
                             "{currentfile a readhexstring pop} bind\n"
                             "{currentfile b readhexstring pop} bind\n"
                             "image\n"
                             "0102\n0304\n"
                             "end\n";
    const std::optional<std::vector<Level1Image>> images = level1Images(text);
    ASSERT_TRUE(images);
    ASSERT_EQ(images->size(), 1u);
    EXPECT_EQ((*images)[0].banner, "%ImageData: 2 2 8 1 0 1 2 \"image\"");
    EXPECT_EQ((*images)[0].preamble,
              "/scanLine 2 string def\n"
              "{currentfile a readhexstring pop} bind\n"
              "{currentfile b readhexstring pop} bind\n");
    EXPECT_EQ((*images)[0].op, "image");
    EXPECT_EQ((*images)[0].data, "0102\n0304\n");
    EXPECT_EQ(dataOf((*images)[0]), (Bytes{1, 2, 3, 4}));
    EXPECT_FALSE(level1Images("%ImageData: x\n{currentfile p}\nimage\n01\n"));
    EXPECT_FALSE(level1Images("%ImageData: x\nimage\nend\n"));
}

TEST(Tiff2PsDataReader, DictionaryValuesAndTheFilterParameters)
{
    const std::string text =
        " <<\n  /ImageType 1\n  /Height im_h\n"
        "  /ImageMatrix [ 4 0 0 -2 im_x neg 2 im_y sub ]\n"
        "  /DataSource currentfile /ASCIIHexDecode filter\t % a comment\n"
        "\t<<\n\t /K -1\n\t>> /CCITTFaxDecode filter\n >> imagemask\n";
    const std::optional<Dictionary> entries = dictionaryOf(text);
    ASSERT_TRUE(entries);
    EXPECT_EQ(*entries,
              (Dictionary{{"/ImageType", "1"},
                          {"/Height", "im_h"},
                          {"/ImageMatrix", "[ 4 0 0 -2 im_x neg 2 im_y sub ]"},
                          {"/DataSource",
                           "currentfile /ASCIIHexDecode filter << /K -1 >> "
                           "/CCITTFaxDecode filter"}}));
    EXPECT_EQ(operatorAfterDictionary(text), "imagemask");
    EXPECT_FALSE(dictionaryOf("image"));
    EXPECT_FALSE(dictionaryOf("<< /Width 1"));
    EXPECT_FALSE(dictionaryOf("<< 1 2 >>"));
}

TEST(Tiff2PsDataReader, ColourTableInBothForms)
{
    const std::optional<ColourTable> hex =
        colourTable("[ /Indexed /DeviceRGB 1 <\n  000102 030405>\n"
                    "] setcolorspace\n",
                    false);
    ASSERT_TRUE(hex);
    EXPECT_EQ(hex->hival, 1);
    EXPECT_EQ(hex->bytes, (Bytes{0, 1, 2, 3, 4, 5}));
    const std::optional<ColourTable> ascii =
        colourTable("[ /Indexed /DeviceRGB 3\n<~zz~>\n] setcolorspace\n", true);
    ASSERT_TRUE(ascii);
    EXPECT_EQ(ascii->hival, 3);
    EXPECT_EQ(ascii->bytes, Bytes(8, 0));
    EXPECT_FALSE(colourTable("/DeviceGray setcolorspace", false));
}

} // namespace
