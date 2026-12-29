/*
 * Black-box tests of tiffcrop with several images: several directories of one
 * file and several input files, images chosen with -N, appending with -a, the
 * page numbers it writes, and what is carried from one image to the next.
 * The expected images are made from the inputs with tool_samples.h.
 *
 * The inputs are at most 2050 images of one pixel, or a few images of at most
 * 50 by 30 pixels.  No run writes more than 2048 images of one pixel, or 17
 * of at most 100 pixels, and the modes which write several files write them in
 * a directory which the test empties.
 *
 * After the last entry of a -N list, main() reads the next, which was never
 * stored; with several input files it goes on through the list.  The lists in
 * these tests therefore hold, for every input, an entry which it lacks
 * (99999), where the run over that input stops.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::filePages;
using tiffcropinputs::grid;
using tiffcropinputs::numberedPage;
using tiffcropinputs::Page;
using tiffcropinputs::patterned;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::ExportDir;
using tiffcroptool::exportModes;
using tiffcroptool::Files;
using tiffcroptool::images;
using tiffcroptool::imagesOf;
using tiffcroptool::pageNumber;
using tiffcroptool::rasterOf;
using tiffcroptool::said;
using tiffcroptool::sizes;
using tiffcroptool::tiffcrop;
using toolsamples::crop;
using toolsamples::Raster;

namespace
{

class TiffcropMulti : public testing::Test
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");
    /* Two images which are different in every dimension. */
    const Raster first = grid(10, 7);
    const Raster second = grid(6, 5, 1, 8, 100);
    const std::string two =
        files.write(filePages(std::vector<Raster>{first, second}), "two.tif");
};

/* The pixels of a selection which every input of these tests has. */
std::vector<Raster> regionsOf(const Raster &image)
{
    return {crop(image, 0, 0, 2, 2), crop(image, 2, 2, 2, 2)};
}

/* ------------------------- directories ------------------------- */

/* Each image of the file has its own selection.  -e divided writes all the
 * pieces of all the images to one file, but the whole images of -e divided go
 * to a file each.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropMulti, WholeImagesInEachExportMode)
{
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        converted({"-e", mode}, two, dir.path("out.tif"));
        if (mode == "combined")
        {
            EXPECT_EQ(dir.names(), "out.tif");
            EXPECT_EQ(imagesOf(dir.path("out.tif")),
                      (std::vector<Raster>{first, second}));
        }
        else
        {
            EXPECT_EQ(dir.names(), "out-001.tif out-002.tif");
            EXPECT_EQ(imagesOf(dir.path("out-001.tif")),
                      std::vector<Raster>{first});
            EXPECT_EQ(imagesOf(dir.path("out-002.tif")),
                      std::vector<Raster>{second});
        }
    }
}

/* The numbers of the files continue from one image to the next. */
TEST_F(TiffcropMulti, SelectionsInEachExportMode)
{
    const std::vector<std::string> regions = {"-z", "1,1,2,2:3,3,4,4"};
    const std::vector<Raster> a = regionsOf(first);
    const std::vector<Raster> b = regionsOf(second);
    const Raster composite[2] = {toolsamples::oneAboveAnother(a),
                                 toolsamples::oneAboveAnother(b)};
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        std::vector<std::string> options = regions;
        options.insert(options.end(), {"-e", mode});
        converted(options, two, dir.path("out.tif"));
        if (mode == "combined")
        {
            EXPECT_EQ(dir.names(), "out.tif");
            EXPECT_EQ(imagesOf(dir.path("out.tif")),
                      (std::vector<Raster>{composite[0], composite[1]}));
        }
        else if (mode == "divided")
        {
            EXPECT_EQ(dir.names(), "out.tif");
            EXPECT_EQ(imagesOf(dir.path("out.tif")),
                      (std::vector<Raster>{a[0], a[1], b[0], b[1]}));
        }
        else if (mode == "image")
        {
            EXPECT_EQ(dir.names(), "out-001.tif out-002.tif");
            EXPECT_EQ(imagesOf(dir.path("out-001.tif")),
                      std::vector<Raster>{composite[0]});
            EXPECT_EQ(imagesOf(dir.path("out-002.tif")),
                      std::vector<Raster>{composite[1]});
        }
        else if (mode == "multiple")
        {
            EXPECT_EQ(dir.names(), "out-001.tif out-002.tif");
            EXPECT_EQ(imagesOf(dir.path("out-001.tif")), a);
            EXPECT_EQ(imagesOf(dir.path("out-002.tif")), b);
        }
        else
        {
            EXPECT_EQ(dir.names(),
                      "out-001.tif out-002.tif out-003.tif out-004.tif");
            const std::vector<Raster> all = {a[0], a[1], b[0], b[1]};
            for (size_t i = 0; i < all.size(); i++)
            {
                EXPECT_EQ(imagesOf(dir.path("out-00" + std::to_string(i + 1) +
                                            ".tif")),
                          std::vector<Raster>{all[i]});
            }
        }
    }
}

/* Margins and zones are worked out on each image. */
TEST_F(TiffcropMulti, MarginsAndZonesAreOfEachImage)
{
    converted({"-m", "1,1,1,1"}, two, out);
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{crop(first, 1, 1, 8, 5),
                                                  crop(second, 1, 1, 4, 3)}));
    converted({"-Z", "1:2"}, two, out);
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{crop(first, 0, 0, 10, 3),
                                                  crop(second, 0, 0, 6, 2)}));
}

/* Each image keeps its own samples, depth, planes, strips and compression,
 * whatever those of the image before it. */
TEST_F(TiffcropMulti, FormOfEachImageIsItsOwn)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "a PackBits input");
    toolsamples::Layout packed;
    packed.compression = COMPRESSION_PACKBITS;
    toolsamples::Layout planes;
    planes.planar = PLANARCONFIG_SEPARATE;
    planes.rowsPerStrip = 2;
    const Raster colour = grid(5, 4, 3, 8, 20);
    const Raster deep = grid(6, 5, 1, 16, 300);
    const std::string in =
        files.write(filePages(std::vector<Page>{
                        {first, packed}, {colour, planes}, {deep, {}}}),
                    "forms.tif");
    converted({}, in, out);
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{first, colour, deep}));
    const convertertool::Output file(out);
    const uint16_t compression[] = {COMPRESSION_PACKBITS, COMPRESSION_NONE,
                                    COMPRESSION_NONE};
    const uint16_t planar[] = {PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE,
                               PLANARCONFIG_CONTIG};
    const uint32_t rows[] = {7, 2, 5};
    for (size_t i = 0; i < 3; i++)
    {
        ASSERT_EQ(TIFFSetDirectory(file.tif, static_cast<uint16_t>(i)), 1);
        uint16_t scheme = 0;
        uint16_t arranged = 0;
        TIFFGetFieldDefaulted(file.tif, TIFFTAG_COMPRESSION, &scheme);
        TIFFGetFieldDefaulted(file.tif, TIFFTAG_PLANARCONFIG, &arranged);
        EXPECT_EQ(scheme, compression[i]) << i;
        EXPECT_EQ(arranged, planar[i]) << i;
        EXPECT_EQ(convertertool::tag32(file.tif, TIFFTAG_ROWSPERSTRIP), rows[i])
            << i;
    }
}

/* Whether the output is in strips or tiles is decided by the first image and
 * kept for those which follow.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropMulti, TilesOrStripsOfTheFirstImageAreKept)
{
    toolsamples::Layout tiles;
    tiles.tileWidth = 16;
    tiles.tileLength = 16;
    const std::string tiledFirst = files.write(
        filePages(std::vector<Page>{{first, tiles}, {second, {}}}), "ts.tif");
    const std::string stripsFirst = files.write(
        filePages(std::vector<Page>{{first, {}}, {second, tiles}}), "st.tif");
    for (const std::string &mode : exportModes())
    {
        for (const bool tiled : {true, false})
        {
            SCOPED_TRACE(mode);
            SCOPED_TRACE(tiled ? "tiled first" : "strips first");
            ExportDir dir;
            converted({"-e", mode}, tiled ? tiledFirst : stripsFirst,
                      dir.path("o.tif"));
            const bool one = mode == "combined";
            const std::string later = dir.path(one ? "o.tif" : "o-002.tif");
            const convertertool::Output file(later);
            ASSERT_NE(file.tif, nullptr);
            if (one)
            {
                ASSERT_EQ(TIFFSetDirectory(file.tif, 1), 1);
            }
            EXPECT_EQ(TIFFIsTiled(file.tif) != 0, tiled);
            EXPECT_EQ(toolsamples::readImage(file.tif), second);
        }
    }
}

/* The buffers of the selections grow with the images which follow. */
TEST_F(TiffcropMulti, SelectionsOfGrowingImages)
{
    const std::string growing = files.write(
        filePages(std::vector<Raster>{second, first}), "growing.tif");
    for (const char *mode : {"combined", "divided"})
    {
        converted({"-Z", "1:2,2:2", "-e", mode}, growing, out);
        const std::vector<Raster> a = {crop(second, 0, 0, 6, 2),
                                       crop(second, 0, 2, 6, 3)};
        const std::vector<Raster> b = {crop(first, 0, 0, 10, 3),
                                       crop(first, 0, 3, 10, 4)};
        if (std::string(mode) == "combined")
        {
            EXPECT_EQ(imagesOf(out), (std::vector<Raster>{second, first}));
        }
        else
        {
            EXPECT_EQ(imagesOf(out),
                      (std::vector<Raster>{a[0], a[1], b[0], b[1]}));
        }
        (void)std::remove(out.c_str());
    }
}

/* A selection which an image cannot have ends the run there, with the images
 * before it written. */
TEST_F(TiffcropMulti, SelectionWhichALaterImageCannotHave)
{
    const std::string narrow = files.write(
        filePages(std::vector<Raster>{first, grid(2, 3, 1, 8, 200)}),
        "narrow.tif");
    const tifftest::ToolResult margins =
        tiffcrop({"-m", "1,1,1,1"}, {narrow, out});
    EXPECT_EQ(margins.exitCode, 1);
    EXPECT_TRUE(
        tifftest::contains(margins.errors, "Invalid left/right margins"))
        << margins.errors;
    EXPECT_EQ(imagesOf(out), std::vector<Raster>{crop(first, 1, 1, 8, 5)});
    /* Regions clamped to different widths cannot be put together. */
    const tifftest::ToolResult regions =
        tiffcrop({"-z", "1,1,3,2:8,6,10,7"}, {two, out});
    EXPECT_EQ(regions.exitCode, 1);
    EXPECT_TRUE(tifftest::contains(regions.errors, "Only equal width regions"))
        << regions.errors;
    EXPECT_EQ(images(out), 1U);
}

/* ---------------------------- -S -P ---------------------------- */

/* The resolution and its unit of the first image are kept for the pages of
 * those which follow, while the unit written is their own: an image of 20 by
 * 30 pixels to the centimetre after one of 10 to the inch is cut in pages of
 * 10 by 10 and written with a resolution of 10 to the centimetre.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropMulti, PageResolutionIsKeptForLaterImages)
{
    const std::string in = files.write(
        filePages(std::vector<Page>{
            {patterned(20, 10), resolved({}, 10, 10, RESUNIT_INCH)},
            {patterned(50, 30), resolved({}, 20, 30, RESUNIT_CENTIMETER)}}),
        "scans.tif");
    const std::string messages = converted({"-P", "1x1"}, in, out);
    /* The numbers of sections of the first image are reported as if the user
     * had given them.
     * TODO(maintainer): cite the issue number once filed. */
    EXPECT_EQ(messages,
              said("computeOutputPixelOffsets",
                   "Number of user input section rows down (1) was changed to "
                   "(3)") +
                  said("computeOutputPixelOffsets",
                       "Number of user input section cols across (2) was "
                       "changed to (5)"));
    EXPECT_EQ(images(out), 17U);
    for (const uint16_t directory : {uint16_t{2}, uint16_t{16}})
    {
        const convertertool::Output file(out);
        ASSERT_EQ(TIFFSetDirectory(file.tif, directory), 1);
        float x = 0.0F;
        uint16_t unit = 0;
        EXPECT_EQ(TIFFGetField(file.tif, TIFFTAG_XRESOLUTION, &x), 1);
        EXPECT_EQ(TIFFGetField(file.tif, TIFFTAG_RESOLUTIONUNIT, &unit), 1);
        EXPECT_EQ(x, 10.0F);
        EXPECT_EQ(unit, RESUNIT_CENTIMETER);
    }
}

/* An image without a resolution is given the previous image's, and an image
 * without one refuses the pages of those after it.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropMulti, PageResolutionOfAnImageWithoutOne)
{
    const toolsamples::Layout none;
    const std::string after = files.write(
        filePages(std::vector<Page>{{grid(5, 5), resolved({}, 10, 10)},
                                    {grid(15, 15), none}}),
        "after.tif");
    (void)converted({"-P", "1x1"}, after, out);
    EXPECT_EQ(sizes(out), "5x5 10x10 5x10 10x5 5x5");
    const std::string before = files.write(
        filePages(std::vector<Page>{{grid(15, 15), none},
                                    {grid(5, 5), resolved({}, 10, 10)}}),
        "before.tif");
    (void)std::remove(out.c_str());
    const tifftest::ToolResult r = tiffcrop({"-P", "1x1"}, {before, out});
    EXPECT_EQ(r.exitCode, 1);
    EXPECT_TRUE(tifftest::contains(r.errors, "Invalid horizontal")) << r.errors;
}

/* The number of rows or columns which was changed for one image is the number
 * asked for on the next: 2 by 3 sections of 6 by 2 pixels become 2 by 2, and
 * those of 6 by 12 pixels that follow are 2 by 2 too.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropMulti, ChangedNumberOfSectionsIsKeptForLaterImages)
{
    const std::string in = files.write(
        filePages(std::vector<Page>{{grid(6, 2), resolved({}, 10, 10)},
                                    {grid(6, 12), resolved({}, 10, 10)}}),
        "sections.tif");
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        EXPECT_EQ(converted({"-S", "2:3", "-e", mode}, in, dir.path("o.tif")),
                  said("computeOutputPixelOffsets",
                       "Number of user input section rows down (3) was "
                       "changed to (2)"));
        const std::string shortPages = "3x1 3x1 3x1 3x1";
        const std::string tallPages = "3x6 3x6 3x6 3x6";
        if (mode == "combined")
        {
            EXPECT_EQ(sizes(dir.path("o.tif")),
                      "3x1 3x1 3x1 3x1 3x6 3x6 3x6 3x6");
            continue;
        }
        EXPECT_EQ(dir.names(), "o-001.tif o-002.tif");
        EXPECT_EQ(sizes(dir.path("o-001.tif")), shortPages);
        EXPECT_EQ(sizes(dir.path("o-002.tif")), tallPages);
    }
}

/* Sections of images of different sizes and depths of colour. */
TEST_F(TiffcropMulti, SectionsOfEachImage)
{
    const Raster colour = grid(4, 3, 3, 8, 100);
    const std::string in = files.write(
        filePages(std::vector<Page>{{first, resolved({}, 10, 10)},
                                    {colour, resolved({}, 10, 10)}}),
        "colour.tif");
    (void)converted({"-S", "2"}, in, out);
    EXPECT_EQ(sizes(out), "5x4 5x4 5x3 5x3 2x2 2x2 2x1 2x1");
    const std::vector<Raster> written = imagesOf(out);
    ASSERT_EQ(written.size(), 8U);
    EXPECT_EQ(written[3], crop(first, 5, 4, 5, 3));
    EXPECT_EQ(written[4], crop(colour, 0, 0, 2, 2));
    EXPECT_EQ(written[7], crop(colour, 2, 2, 2, 1));
}

/* ------------------------------ -N ------------------------------ */

class TiffcropMultiList : public testing::Test
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");
    const std::vector<Raster> four = {grid(3, 2), grid(4, 2), grid(5, 2),
                                      grid(6, 2)};
    const std::string in = files.write(filePages(four), "four.tif");
};

/* The files which each mode writes of the images chosen are numbered from 1,
 * whatever their places in the input. */
TEST_F(TiffcropMultiList, ChosenImagesAreNumberedFromOne)
{
    struct Case
    {
        const char *list;
        std::vector<size_t> chosen;
    };
    for (const Case &c :
         {Case{"2,4,99999", {1, 3}}, Case{"even", {1, 3}}, Case{"odd", {0, 2}},
          Case{"2-3,99999", {1, 2}}, Case{"1,last,99999", {0, 3}},
          Case{"last,1,99999", {3, 0}}})
    {
        for (const char *mode : {"separate", "multiple", "combined"})
        {
            SCOPED_TRACE(std::string(c.list) + " " + mode);
            ExportDir dir;
            converted({"-N", c.list, "-e", mode}, in, dir.path("out.tif"));
            if (std::string(mode) == "combined")
            {
                std::vector<Raster> all(c.chosen.size());
                for (size_t i = 0; i < all.size(); i++)
                {
                    all[i] = four.at(c.chosen[i]);
                }
                EXPECT_EQ(dir.names(), "out.tif");
                EXPECT_EQ(imagesOf(dir.path("out.tif")), all);
                continue;
            }
            EXPECT_EQ(dir.names(), "out-001.tif out-002.tif");
            EXPECT_EQ(imagesOf(dir.path("out-001.tif")),
                      std::vector<Raster>{four.at(c.chosen[0])});
            EXPECT_EQ(imagesOf(dir.path("out-002.tif")),
                      std::vector<Raster>{four.at(c.chosen[1])});
        }
    }
}

/* A later "last" is the last image of the file whatever entry it is, and so
 * is 2048, which is how it is stored. */
TEST_F(TiffcropMultiList, LaterLastAndLaterTwoThousandAndFortyEight)
{
    for (const char *list : {"1,last,99999", "1,2048,99999"})
    {
        converted({"-N", list}, in, out);
        EXPECT_EQ(imagesOf(out), (std::vector<Raster>{four[0], four[3]}))
            << list;
    }
    converted({"-N", "2,last,1,99999"}, in, out);
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{four[1], four[3], four[0]}));
}

/* Without -N a file of more than 2048 images loses those from the 2048th to
 * the one before the last.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropMultiList, FileOfMoreThan2048ImagesLosesImages)
{
    std::vector<Raster> many(2050);
    for (size_t i = 0; i < many.size(); i++)
    {
        many[i] = grid(1, 1, 1, 8, static_cast<uint32_t>(i % 256));
    }
    const std::string large = files.write(filePages(many), "large.tif");
    converted({}, large, out);
    ASSERT_EQ(images(out), 2048U);
    EXPECT_EQ(rasterOf(out, 2046), many[2046]);
    EXPECT_EQ(rasterOf(out, 2047), many[2049]);
}

/* ------------------------ several inputs ------------------------ */

class TiffcropInputFiles : public testing::Test
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");
    const std::vector<Raster> one = {grid(3, 2), grid(4, 2)};
    const std::vector<Raster> other = {grid(5, 2), grid(6, 2), grid(7, 2)};
    const std::string a = files.write(filePages(one), "a.tif");
    const std::string b = files.write(filePages(other), "b.tif");

    std::vector<Raster> all() const
    {
        return {one[0], one[1], other[0], other[1], other[2]};
    }
};

/* The images of every input go to the output in the order of the command
 * line, and the file numbers go on from one input to the next. */
TEST_F(TiffcropInputFiles, InTheOrderGiven)
{
    EXPECT_TRUE(tifftest::ranExactly(tiffcrop({}, {a, b, out}), 0, "", ""));
    EXPECT_EQ(imagesOf(out), all());
    (void)std::remove(out.c_str());
    EXPECT_TRUE(tifftest::ranExactly(tiffcrop({}, {b, a, out}), 0, "", ""));
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{other[0], other[1], other[2],
                                                  one[0], one[1]}));
}

TEST_F(TiffcropInputFiles, FileNumbersGoOn)
{
    for (const char *mode : {"image", "separate"})
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        EXPECT_TRUE(tifftest::ranExactly(
            tiffcrop({"-e", mode}, {a, b, dir.path("o.tif")}), 0, "", ""));
        EXPECT_EQ(dir.names(),
                  "o-001.tif o-002.tif o-003.tif o-004.tif o-005.tif");
        const std::vector<Raster> expected = all();
        for (size_t i = 0; i < expected.size(); i++)
        {
            EXPECT_EQ(
                imagesOf(dir.path("o-00" + std::to_string(i + 1) + ".tif")),
                std::vector<Raster>{expected[i]});
        }
    }
}

/* A list of -N is not begun again for each input: its entries are used up
 * one input after another, so that the odd images of the second input are
 * those from the fifth on, which it does not have.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropInputFiles, ListIsNotBegunAgainForEachInput)
{
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-N", "1,99999,2,99999"}, {a, b, out}), 0, "", ""));
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{one[0], other[1]}));
    struct Case
    {
        const char *list;
        const char *image;
        uint32_t width;
    };
    for (const Case &c : {Case{"odd", "5", 3}, Case{"even", "6", 4}})
    {
        (void)std::remove(out.c_str());
        EXPECT_TRUE(tifftest::ranExactly(
            tiffcrop({"-N", c.list}, {a, b, out}), 1, "",
            said(b, std::string("Invalid image number ") + c.image +
                        ", File contains only 3 images")))
            << c.list;
        EXPECT_EQ(sizes(out), std::to_string(c.width) + "x2") << c.list;
    }
}

/* ---------------------------- page numbers ---------------------------- */

/* The PageNumber of an input is replaced.  The page is the place of the image
 * in the output, but the number of pages is that of the current input, so
 * that pages are numbered past it.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropInputFiles, PageNumberCountsImagesOfTheCurrentInput)
{
    const std::string numberedA =
        files.write(filePages(std::vector<Page>{
                        {one[0], numberedPage({}, 5, 9)}, {one[1], {}}}),
                    "na.tif");
    const std::string numberedB = files.write(
        filePages(std::vector<Page>{{other[0], numberedPage({}, 7, 8)},
                                    {other[1], numberedPage({}, 1, 1)}}),
        "nb.tif");
    converted({}, numberedA, out);
    EXPECT_EQ(pageNumber(out, 0), "0/2");
    EXPECT_EQ(pageNumber(out, 1), "");
    EXPECT_TRUE(tifftest::ranExactly(tiffcrop({}, {numberedA, numberedB, out}),
                                     0, "", ""));
    EXPECT_EQ(pageNumber(out, 0), "0/2");
    EXPECT_EQ(pageNumber(out, 1), "");
    EXPECT_EQ(pageNumber(out, 2), "2/2");
    EXPECT_EQ(pageNumber(out, 3), "3/2");
}

/* Every selection of an image is given the same page number, and the number
 * of pages is that of the images of the input times the selections.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropInputFiles, PageNumberOfSelections)
{
    const std::string numbered = files.write(
        filePages(std::vector<Page>{{one[0], numberedPage({}, 5, 9)},
                                    {one[1], numberedPage({}, 6, 9)}}),
        "n.tif");
    converted({"-z", "1,1,2,2:1,1,2,2", "-e", "divided"}, numbered, out);
    EXPECT_EQ(images(out), 4U);
    EXPECT_EQ(pageNumber(out, 0), "0/4");
    EXPECT_EQ(pageNumber(out, 1), "0/4");
    EXPECT_EQ(pageNumber(out, 2), "1/4");
    EXPECT_EQ(pageNumber(out, 3), "1/4");
    ExportDir dir;
    converted({"-z", "1,1,2,2:1,1,2,2", "-e", "multiple"}, numbered,
              dir.path("out.tif"));
    for (const char *name : {"out-001.tif", "out-002.tif"})
    {
        EXPECT_EQ(pageNumber(dir.path(name), 0), "0/2") << name;
        EXPECT_EQ(pageNumber(dir.path(name), 1), "0/2") << name;
    }
}

/* With sections, one input keeps the PageNumber of each image and several
 * inputs renumber the pages they find from 0, without a total.
 * TODO(maintainer): cite the issue number once filed. */
TEST_F(TiffcropInputFiles, PageNumberOfSections)
{
    const toolsamples::Layout res = resolved({}, 10, 10);
    const std::string numberedA =
        files.write(filePages(std::vector<Page>{
                        {one[0], numberedPage(res, 5, 9)}, {one[1], res}}),
                    "na.tif");
    const std::string numberedB = files.write(
        filePages(std::vector<Page>{{other[0], numberedPage(res, 7, 8)},
                                    {other[1], numberedPage(res, 1, 1)}}),
        "nb.tif");
    converted({"-S", "1"}, numberedA, out);
    EXPECT_EQ(pageNumber(out, 0), "5/9");
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-S", "1"}, {numberedA, numberedB, out}), 0, "", ""));
    EXPECT_EQ(pageNumber(out, 0), "0/0");
    EXPECT_EQ(pageNumber(out, 1), "");
    EXPECT_EQ(pageNumber(out, 2), "1/0");
    EXPECT_EQ(pageNumber(out, 3), "2/0");
}

/* ------------------------------ -a ------------------------------ */

/* -a adds the images to the end of an output which is there, and numbers the
 * pages from 0 again. */
TEST_F(TiffcropMulti, AppendAddsToTheOutput)
{
    const std::string numbered = files.write(
        filePages(std::vector<Page>{{first, numberedPage({}, 5, 9)}}), "n.tif");
    converted({}, numbered, out);
    converted({"-a"}, numbered, out);
    EXPECT_EQ(imagesOf(out), (std::vector<Raster>{first, first}));
    EXPECT_EQ(pageNumber(out, 1), "0/1");
}

/* The files of the numbering modes are appended to as well, and are
 * overwritten without -a.  The numbers start at 1 in each run. */
TEST_F(TiffcropMulti, AppendToTheNumberedFiles)
{
    struct Case
    {
        const char *mode;
        std::vector<std::string> selection;
    };
    for (const Case &c :
         {Case{"image", {}}, Case{"separate", {"-z", "1,1,2,2"}},
          Case{"divided", {}}})
    {
        SCOPED_TRACE(c.mode);
        ExportDir dir;
        std::vector<std::string> options = c.selection;
        options.insert(options.end(), {"-e", c.mode});
        const Raster a = c.selection.empty() ? first : crop(first, 0, 0, 2, 2);
        const Raster b =
            c.selection.empty() ? second : crop(second, 0, 0, 2, 2);
        converted(options, two, dir.path("o.tif"));
        converted(options, two, dir.path("o.tif"));
        EXPECT_EQ(dir.names(), "o-001.tif o-002.tif");
        EXPECT_EQ(imagesOf(dir.path("o-001.tif")), std::vector<Raster>{a});
        options.insert(options.begin(), "-a");
        converted(options, two, dir.path("o.tif"));
        EXPECT_EQ(dir.names(), "o-001.tif o-002.tif");
        EXPECT_EQ(imagesOf(dir.path("o-001.tif")), (std::vector<Raster>{a, a}));
        EXPECT_EQ(imagesOf(dir.path("o-002.tif")), (std::vector<Raster>{b, b}));
    }
}

} // namespace
