/*
 * Black-box tests of what tiffcrop writes for each way of selecting a part of
 * an image in each export mode (-e), of the rotation of a selection, and of
 * the names it gives the files of the modes which write several.  The
 * expected images are made from the input with tool_samples.h, from
 * rectangles written out here.
 *
 * The inputs are 11 by 7 pixels of 1 or 3 samples, whose values are all
 * different, except those of the names, which are 4 by 3, and of the
 * numbering, which are 1030 images of one pixel.  No run writes more than 1030
 * files, of less than 1 MiB in all, in a directory which the test empties.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_sanitizers.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::filePages;
using tiffcropinputs::grid;
using tiffcropinputs::resolved;
using tiffcroptool::converted;
using tiffcroptool::ExportDir;
using tiffcroptool::exportModes;
using tiffcroptool::Files;
using tiffcroptool::imagesOf;
using tiffcroptool::realTag;
using toolsamples::Raster;

namespace
{

/* A rectangle of the input: the column and row of its top left pixel, its
 * width and its length. */
struct Rect
{
    uint32_t left;
    uint32_t top;
    uint32_t width;
    uint32_t length;
};

/* A selection: the options which make it and the rectangles of the pieces it
 * has, in the order in which they are written, and how they are joined in a
 * composite image. */
struct Selection
{
    const char *name;
    std::vector<std::string> options;
    std::vector<Rect> pieces;
    bool sideways;
    bool whole;
};

const std::vector<Selection> &selections()
{
    static const std::vector<Selection> all = {
        {"WholeImage", {}, {{0, 0, 11, 7}}, false, true},
        /* top, left, bottom, right */
        {"Margins", {"-m", "1,2,2,3"}, {{2, 1, 6, 4}}, false, false},
        {"WidthAndLengthFromTheTop",
         {"-E", "top", "-X", "4", "-Y", "3"},
         {{0, 0, 4, 3}},
         false,
         false},
        {"WidthAndLengthFromTheLeft",
         {"-E", "left", "-X", "4", "-Y", "3"},
         {{0, 0, 4, 3}},
         false,
         false},
        {"WidthAndLengthFromTheBottom",
         {"-E", "bottom", "-X", "4", "-Y", "3"},
         {{0, 4, 4, 3}},
         false,
         false},
        {"WidthAndLengthFromTheRight",
         {"-E", "right", "-X", "4", "-Y", "3"},
         {{7, 0, 4, 3}},
         false,
         false},
        /* Seven rows in three zones are 2, 2 and 3, counted from the top or
         * the bottom; eleven columns are 3, 4 and 4. */
        {"ZonesFromTheTop",
         {"-Z", "1:3,3:3"},
         {{0, 0, 11, 2}, {0, 4, 11, 3}},
         false,
         false},
        {"ZonesFromTheBottom",
         {"-E", "bottom", "-Z", "1:3,2:3"},
         {{0, 5, 11, 2}, {0, 3, 11, 2}},
         false,
         false},
        {"ZonesFromTheLeft",
         {"-E", "left", "-Z", "1:3,2:3"},
         {{0, 0, 3, 7}, {3, 0, 4, 7}},
         true,
         false},
        {"ZonesFromTheRight",
         {"-E", "right", "-Z", "1:3,2:3"},
         {{8, 0, 3, 7}, {4, 0, 4, 7}},
         true,
         false},
        /* The corners count from 1 and both are in the region. */
        {"RegionsFromTheTop",
         {"-z", "1,1,4,3:5,4,8,7"},
         {{0, 0, 4, 3}, {4, 3, 4, 4}},
         false,
         false},
        {"RegionsFromTheLeft",
         {"-E", "left", "-z", "1,1,3,4:7,3,11,6"},
         {{0, 0, 3, 4}, {6, 2, 5, 4}},
         true,
         false},
    };
    return all;
}

std::vector<Raster> piecesOf(const Raster &image, const Selection &selection)
{
    std::vector<Raster> pieces(selection.pieces.size());
    for (size_t i = 0; i < pieces.size(); i++)
    {
        const Rect &r = selection.pieces[i];
        pieces[i] = toolsamples::crop(image, r.left, r.top, r.width, r.length);
    }
    return pieces;
}

Raster compositeOf(const std::vector<Raster> &pieces, bool sideways)
{
    return sideways ? toolsamples::sideBySide(pieces)
                    : toolsamples::oneAboveAnother(pieces);
}

/* What one mode writes of the pieces of one image and their composite, to
 * an output called out.tif in @p dir. */
void expectExport(const ExportDir &dir, const std::string &mode,
                  const std::vector<Raster> &pieces, const Raster &composite,
                  bool whole)
{
    const std::string out = dir.path("out.tif");
    const std::string first = dir.path("out-001.tif");
    /* -e divided on a whole image numbers its file, as the modes which write
     * a file an image do.
     * See issue #1324. */
    if (mode == "combined" || (mode == "divided" && !whole))
    {
        EXPECT_EQ(dir.names(), "out.tif") << mode;
        EXPECT_EQ(imagesOf(out),
                  mode == "combined" ? std::vector<Raster>{composite} : pieces)
            << mode;
    }
    else if (mode == "divided" || mode == "image")
    {
        EXPECT_EQ(dir.names(), "out-001.tif") << mode;
        EXPECT_EQ(imagesOf(first), std::vector<Raster>{composite}) << mode;
    }
    else if (mode == "multiple")
    {
        EXPECT_EQ(dir.names(), "out-001.tif") << mode;
        EXPECT_EQ(imagesOf(first), pieces) << mode;
    }
    else
    {
        std::string expected;
        for (size_t i = 0; i < pieces.size(); i++)
        {
            const std::string name = "out-00" + std::to_string(i + 1) + ".tif";
            expected += (i == 0 ? "" : " ") + name;
            EXPECT_EQ(imagesOf(dir.path(name)), std::vector<Raster>{pieces[i]})
                << mode << " " << name;
        }
        EXPECT_EQ(dir.names(), expected) << mode;
    }
}

/* The parameter numbers each selection with each export mode. */
class TiffcropExport : public testing::TestWithParam<size_t>
{
  public:
    static const Selection &selectionOf(size_t index)
    {
        return selections().at(index / exportModes().size());
    }
    static const std::string &modeOf(size_t index)
    {
        return exportModes().at(index % exportModes().size());
    }
};

TEST_P(TiffcropExport, WritesThePiecesOfTheSelection)
{
    const Selection &selection = selectionOf(GetParam());
    const std::string &mode = modeOf(GetParam());
    for (const uint16_t samples : {uint16_t{1}, uint16_t{3}})
    {
        SCOPED_TRACE(std::to_string(samples) + " samples");
        const Raster image = grid(11, 7, samples);
        Files files;
        ExportDir dir;
        std::vector<std::string> options = selection.options;
        options.insert(options.end(), {"-e", mode});
        EXPECT_EQ(converted(options, files.image(image), dir.path("out.tif")),
                  "");
        const std::vector<Raster> pieces = piecesOf(image, selection);
        expectExport(dir, mode, pieces, compositeOf(pieces, selection.sideways),
                     selection.whole);
    }
}

std::string matrixName(const testing::TestParamInfo<size_t> &info)
{
    return std::string(TiffcropExport::selectionOf(info.param).name) + "_" +
           TiffcropExport::modeOf(info.param);
}

INSTANTIATE_TEST_SUITE_P(Selections, TiffcropExport,
                         testing::Range(size_t{0}, selections().size() *
                                                       exportModes().size()),
                         matrixName);

/* --------------------------- rotation --------------------------- */

/* A quarter turn of two regions of 3 by 2 pixels: the composite, side by
 * side, is turned whole, and each piece is turned in the modes which write
 * them apart.  Two regions of different shape are used, as -z is the
 * selection which is turned without the check of the size which the other
 * selections have (test_tool_tiffcrop_selection.cpp). */
TEST(TiffcropExportRotation, RegionsAreTransposedInEveryMode)
{
    const Raster image = grid(11, 7);
    Files files;
    const std::string in = files.image(image);
    const std::vector<Raster> pieces = {toolsamples::crop(image, 0, 0, 3, 2),
                                        toolsamples::crop(image, 4, 3, 5, 2)};
    const std::vector<Raster> turned = {toolsamples::rotate(pieces[0], 90),
                                        toolsamples::rotate(pieces[1], 90)};
    const Raster composite =
        toolsamples::rotate(toolsamples::sideBySide(pieces), 90);
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        converted(
            {"-E", "left", "-z", "1,1,3,2:5,4,9,5", "-R", "90", "-e", mode}, in,
            dir.path("out.tif"));
        expectExport(dir, mode, turned, composite, false);
    }
}

/* A whole image turned by a quarter has its width and length exchanged, and
 * keeps the resolutions of the input, which are not exchanged.
 * See issue #1324. */
TEST(TiffcropExportRotation, WholeImageIsTransposedAndKeepsItsResolutions)
{
    const Raster image = grid(11, 7);
    Files files;
    const std::string in = files.image(image, resolved({}, 100, 50));
    const std::vector<Raster> turned = {toolsamples::rotate(image, 90)};
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        converted({"-R", "90", "-e", mode}, in, dir.path("out.tif"));
        expectExport(dir, mode, turned, turned[0], true);
        const std::string out =
            dir.path(mode == "combined" ? "out.tif" : "out-001.tif");
        EXPECT_EQ(realTag(out, TIFFTAG_XRESOLUTION), 100.0F);
        EXPECT_EQ(realTag(out, TIFFTAG_YRESOLUTION), 50.0F);
    }
}

/* The check of the size of a turned zone takes the pieces of -e combined
 * together and the others one by one, so that the two zones of half the
 * width each, which are refused together, are turned by -e image, whose
 * composite has the same size.
 * See issue #1324. */
TEST(TiffcropExportRotation, ZonesAreTurnedByImageButNotByCombined)
{
    const Raster image = grid(11, 7);
    Files files;
    const std::string in = files.image(image);
    ExportDir dir;
    const std::vector<std::string> zones = {"-E",      "left", "-Z",
                                            "1:2,2:2", "-R",   "90"};
    std::vector<std::string> options = zones;
    options.insert(options.end(), {"-e", "combined", in, dir.path("out.tif")});
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcroptool::tiffcrop(options), 1, "",
        tiffcroptool::said("getCropOffsets",
                           "The crop size exceeds the image boundary size") +
            tiffcroptool::said("main", "Unable to define crop regions")));
    EXPECT_EQ(dir.names(), "");

    options = zones;
    options.insert(options.end(), {"-e", "image"});
    converted(options, in, dir.path("out.tif"));
    EXPECT_EQ(dir.names(), "out-001.tif");
    const Raster composite =
        toolsamples::sideBySide({toolsamples::crop(image, 0, 0, 5, 7),
                                 toolsamples::crop(image, 5, 0, 6, 7)});
    EXPECT_EQ(imagesOf(dir.path("out-001.tif")),
              std::vector<Raster>{toolsamples::rotate(composite, 90)});
}

/* ------------------------ the far edges ------------------------ */

/* A composite which holds the last zone from the right, in every mode.  The
 * zone makes the tool wrap an unsigned number, harmlessly, so that the test is
 * skipped in sanitizer builds (test_tool_tiffcrop_edges.cpp). */
TEST(TiffcropExportEdges, LastZoneFromTheRightInEveryMode)
{
    SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED();
    const Raster image = grid(11, 7);
    Files files;
    const std::string in = files.image(image);
    const std::vector<Raster> pieces = {toolsamples::crop(image, 8, 0, 3, 7),
                                        toolsamples::crop(image, 0, 0, 4, 7)};
    for (const std::string &mode : exportModes())
    {
        SCOPED_TRACE(mode);
        ExportDir dir;
        converted({"-E", "right", "-Z", "1:3,3:3", "-e", mode}, in,
                  dir.path("out.tif"));
        expectExport(dir, mode, pieces, toolsamples::sideBySide(pieces), false);
    }
}

/* ----------------------------- names ----------------------------- */

/* The number goes before the last part of the name which starts ".tif" or
 * ".TIF", and ".tiff" is added where there is neither.  Only the first such
 * place is looked for, and no more than five characters are kept from it, so
 * that what follows is cut off.
 * See issue #1324. */
TEST(TiffcropExportNames, NumberGoesBeforeTheExtension)
{
    const Raster image = grid(4, 3);
    Files files;
    const std::string in = files.image(image);
    struct Case
    {
        const char *output;
        const char *written;
    };
    for (const Case &c :
         {Case{"out.tif", "out-001.tif"}, Case{"o.tiff", "o-001.tiff"},
          Case{"o.TIF", "o-001.TIF"}, Case{"o.TIFF", "o-001.TIFF"},
          Case{"plain", "plain-001.tiff"}, Case{"o.jpg", "o.jpg-001.tiff"},
          Case{"o.Tif", "o.Tif-001.tiff"}, Case{"o.tif.bak", "o-001.tif."}})
    {
        SCOPED_TRACE(c.output);
        ExportDir dir;
        converted({"-e", "image"}, in, dir.path(c.output));
        std::string written = c.written;
#ifdef _WIN32
        /* Windows drops a full stop at the end of a file name. */
        if (!written.empty() && written.back() == '.')
        {
            written.pop_back();
        }
#endif
        EXPECT_EQ(dir.names(), written);
        EXPECT_EQ(imagesOf(dir.path(written)), std::vector<Raster>{image});
    }
}

/* The name given to a mode which writes one file is used as it is. */
TEST(TiffcropExportNames, CombinedUsesTheNameGiven)
{
    const Raster image = grid(4, 3);
    Files files;
    const std::string in = files.image(image);
    ExportDir dir;
    converted({}, in, dir.path("plain"));
    EXPECT_EQ(dir.names(), "plain");
}

/* An output which cannot be created ends the run with a message which names
 * the file, numbered in the modes which number. */
TEST(TiffcropExportNames, OutputWhichCannotBeCreated)
{
    const Raster image = grid(4, 3);
    Files files;
    const std::string in = files.image(image, resolved());
    ExportDir dir;
    const std::string out = dir.path("none/o.tif");
    const std::vector<std::vector<std::string>> selected = {
        {}, {"-z", "1,1,2,2"}, {"-S", "2"}};
    for (const std::vector<std::string> &selection : selected)
    {
        for (const std::string &mode : exportModes())
        {
            std::vector<std::string> options = selection;
            options.insert(options.end(), {"-e", mode, in, out});
            const tifftest::ToolResult r = tiffcroptool::tiffcrop(options);
            const bool numbered = mode != "combined" &&
                                  !(mode == "divided" && !selection.empty() &&
                                    selection[0] == "-z");
            const std::string name =
                numbered ? dir.path("none/o-001.tif") : out;
            EXPECT_EQ(r.exitCode, 1) << mode << " " << r.errors;
            EXPECT_TRUE(tifftest::contains(
                r.errors,
                tiffcroptool::said("update_output_file",
                                   "Unable to open output file " + name)))
                << mode << " " << r.errors;
        }
    }
    EXPECT_EQ(dir.names(), "");
}

/* Three digits, and four past 999. */
TEST(TiffcropExportNames, NumbersContinuePastThreeDigits)
{
    std::vector<Raster> many(1030);
    for (size_t i = 0; i < many.size(); i++)
    {
        many[i] = grid(1, 1, 1, 8, static_cast<uint32_t>(i % 256));
    }
    Files files;
    const std::string in = files.write(filePages(many), "many.tif");
    ExportDir dir;
    converted({"-N", "1-1002,99999", "-e", "separate"}, in, dir.path("o.tif"));
    EXPECT_EQ(imagesOf(dir.path("o-001.tif")), std::vector<Raster>{many[0]});
    EXPECT_EQ(imagesOf(dir.path("o-999.tif")), std::vector<Raster>{many[998]});
    EXPECT_EQ(imagesOf(dir.path("o-1000.tif")), std::vector<Raster>{many[999]});
    EXPECT_EQ(imagesOf(dir.path("o-1002.tif")),
              std::vector<Raster>{many[1001]});
    EXPECT_FALSE(tifftest::fileExists(dir.path("o-1003.tif")));
}

} // namespace
