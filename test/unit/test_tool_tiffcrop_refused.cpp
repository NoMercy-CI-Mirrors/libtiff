/*
 * Black-box tests of tiffcrop: the option values and the combinations of
 * options which it refuses, with the whole of what it writes and its status,
 * and that it writes no output.
 */

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::filePages;
using tiffcropinputs::grid;
using tiffcroptool::Files;
using tiffcroptool::hint;
using tiffcroptool::refusedWith;
using tiffcroptool::said;
using tiffcroptool::tiffcrop;
using tifftest::contains;
using tifftest::fileExists;
using tifftest::ToolResult;

namespace
{

/* The message and the hint which follows it. */
std::string hinted(const std::string &module, const std::string &text)
{
    return said(module, text) + hint();
}

/* The message about a number, of which @p shown is what the tool prints. */
std::string badNumber(const std::string &shown)
{
    return hinted("Invalid number", shown);
}

/* The usage text, as a run without arguments writes it. */
std::string usageText()
{
    const ToolResult r = tiffcrop({});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    return r.errors;
}

/* Every value in @p values of the option @p option is refused with the usage
 * text on standard error. */
void expectUsage(const std::string &option,
                 const std::vector<std::string> &values)
{
    const std::string usage = usageText();
    ASSERT_TRUE(contains(usage, "usage: tiffcrop [options]")) << usage;
    for (const std::string &value : values)
    {
        EXPECT_TRUE(refusedWith({option, value}, usage))
            << option << " '" << value << "'";
    }
}

/* Each value of @p values of @p option is refused with @p module's message
 * that @p what followed by the value. */
void expectRefused(const std::string &option,
                   const std::vector<std::string> &values,
                   const std::string &what)
{
    for (const std::string &value : values)
    {
        EXPECT_TRUE(refusedWith({option, value}, hinted(what, value)))
            << option << " '" << value << "'";
    }
}

/* ------------------------------ words ------------------------------ */

TEST(TiffcropRefused, CompressionNames)
{
    expectRefused("-c", {"xyz", "g4x", "LZW", "", "packbits2"},
                  "Unknown compression option");
}

TEST(TiffcropRefused, CompressionSuboptions)
{
    expectUsage("-c", {"jpeg:x", "jpeg:", "jpeg:-1", "jpeg:99999999999",
                       "jpeg:50x", "lzw:x", "lzw:", "lzw:65536", "zip:70000",
                       "zip:-1", "g3:x", "g3:", "g3:2d:x"});
}

TEST(TiffcropRefused, ExportModes)
{
    expectRefused("-e", {"x", "", "1"}, "Unknown export mode");
}

TEST(TiffcropRefused, FillOrders)
{
    expectRefused("-f", {"big", "LSB2MSB", "lsb2msbx", ""},
                  "Unknown fill order");
}

TEST(TiffcropRefused, PlanarConfigurations)
{
    expectRefused("-p", {"sep", "Contig", ""}, "Unknown planar configuration");
}

TEST(TiffcropRefused, ReferenceEdges)
{
    expectRefused("-E", {"x", "1", ""},
                  "Edge reference must be top, bottom, left, or right");
}

TEST(TiffcropRefused, MirrorWays)
{
    expectRefused("-F", {"x", "90", ""},
                  "Flip mode must be horiz, vert, or both");
}

TEST(TiffcropRefused, Inversions)
{
    expectRefused("-I", {"dat", "DATA", "blackest", ""},
                  "Missing or unknown option for inverting "
                  "PHOTOMETRIC_INTERPRETATION");
}

TEST(TiffcropRefused, Orientations)
{
    expectRefused("-O", {"x", "1", ""},
                  "Orientation must be portrait, landscape, or auto.");
}

TEST(TiffcropRefused, Units)
{
    expectRefused("-U", {"mm", "IN", "inch", ""}, "Illegal unit of measure");
}

TEST(TiffcropRefused, Rotations)
{
    expectRefused("-R", {"0", "45", "360", "-90", "x", ""},
                  "Rotation must be 90, 180, or 270 degrees clockwise");
}

/* ----------------------------- numbers ----------------------------- */

TEST(TiffcropRefused, DirectoryOffset)
{
    for (const char *value : {"0", "x", ""})
    {
        EXPECT_TRUE(refusedWith(
            {"-d", value},
            hinted("", "Directory offset must be greater than zero")))
            << value;
    }
    expectUsage("-d", {"-1", "-5"});
}

TEST(TiffcropRefused, MemoryLimit)
{
    expectUsage("-k", {"x", "-1", "", "1x", "99999999999999999999"});
    /* 2^44 MiB is 2^64 bytes. */
    EXPECT_TRUE(
        refusedWith({"-k", "17592186044416"},
                    said("memory limit", "Integer overflow in memory limit") +
                        usageText()));
}

TEST(TiffcropRefused, RowsPerStrip)
{
    for (const char *value : {"-2", "4294967296", "x", "2x", "1.5", ""})
    {
        EXPECT_TRUE(refusedWith({"-r", value},
                                badNumber(std::string("for -r ") + value)))
            << value;
    }
}

TEST(TiffcropRefused, TileSizes)
{
    for (const char *option : {"-w", "-l"})
    {
        for (const char *value : {"-1", "4294967296", "x", "16x", ""})
        {
            EXPECT_TRUE(refusedWith(
                {option, value},
                badNumber(std::string("for ") + option + " " + value)))
                << option << ' ' << value;
        }
    }
}

TEST(TiffcropRefused, RealNumbers)
{
    for (const char *option : {"-H", "-V", "-J", "-K", "-X", "-Y"})
    {
        for (const char *value : {"x", "nan", "inf", "1e999", "1x", ""})
        {
            EXPECT_TRUE(refusedWith(
                {option, value},
                badNumber(std::string("for ") + option + " " + value)))
                << option << ' ' << value;
        }
    }
}

/* ------------------------------ lists ------------------------------ */

TEST(TiffcropRefused, Margins)
{
    EXPECT_TRUE(refusedWith({"-m", "x"}, badNumber("for -m x")));
    EXPECT_TRUE(refusedWith({"-m", "1,x,2"}, badNumber("for -m x")));
    EXPECT_TRUE(refusedWith({"-m", "1,2,3,nan"}, badNumber("for -m nan")));
}

TEST(TiffcropRefused, RegionWithoutFourNumbers)
{
    for (const char *value : {"1,1,4", "1,1,4,4,4", "a,b,c,d", "1;1;4;4"})
    {
        EXPECT_TRUE(refusedWith({"-z", value},
                                hinted("Unable to parse coordinates for region",
                                       std::string("0 ") + value)))
            << value;
    }
}

/* The list is cut at each ':' as it is read, so that the message gives the
 * first region, not the one which is wrong or the whole list.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRefused, MessageAboutRegionsShowsTheFirstOnly)
{
    EXPECT_TRUE(refusedWith(
        {"-z", "1,1,4,4:1,x,4,4"},
        hinted("Unable to parse coordinates for region", "1 1,1,4,4")));
    std::string list = "1,1,4,4";
    for (int i = 1; i < 9; i++)
    {
        list += ":2,2,5,5";
    }
    EXPECT_TRUE(refusedWith({"-z", list}, hinted("Region list exceeds limit of",
                                                 "8 regions 1,1,4,4")));
}

TEST(TiffcropRefused, ZoneWithoutColonAndNineZones)
{
    const std::string syntax =
        said("Wrong parameter syntax for -Z", "tiffcrop -h");
    EXPECT_TRUE(refusedWith({"-Z", "1"}, syntax));
    EXPECT_TRUE(refusedWith({"-Z", "1:2,3"}, syntax));
    std::string list = "1:2";
    for (int i = 1; i < 9; i++)
    {
        list += ",1:2";
    }
    EXPECT_TRUE(
        refusedWith({"-Z", list}, said("Zone list exceeds region limit", "8")));
}

/* The entry is cut at its ':' before the numbers are read, so that the
 * message gives the position alone, also where the total is wrong.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRefused, MessageAboutAZoneShowsThePositionOnly)
{
    for (const char *value : {"1:x", "1:2:3", "1:", "1:2147483648"})
    {
        EXPECT_TRUE(refusedWith({"-Z", value}, badNumber("for -Z 1"))) << value;
    }
    EXPECT_TRUE(refusedWith({"-Z", "x:2"}, badNumber("for -Z x")));
}

TEST(TiffcropRefused, ImageNumbers)
{
    struct Case
    {
        const char *list;
        const char *shown;
    };
    for (const Case &c :
         {Case{"x", "x"}, Case{"1,x", "x"}, Case{"2-x", "x"},
          Case{"1.5", "1.5"}, Case{"-1", ""}, Case{"1-2-3", "2-3"},
          Case{"last-1", "last"}, Case{"4294967296", "4294967296"}})
    {
        EXPECT_TRUE(refusedWith({"-N", c.list},
                                badNumber(std::string("for -N ") + c.shown)))
            << c.list;
    }
}

/* "1-2048" stores 1024 entries, and "odd" and "even" need 1024 more. */
TEST(TiffcropRefused, ImageListPastItsLimit)
{
    for (const char *list : {"1-2048,1,odd", "1-2048,1,even"})
    {
        EXPECT_TRUE(refusedWith(
            {"-N", list},
            said("tiffcrop input error",
                 "Image selection list exceeds maximum limit (2048).")))
            << list;
    }
}

/* The first entry of the list is checked against the file, after it has been
 * opened: a number more than one past the last image is refused by number;
 * the number just past the last passes that check and fails with another
 * message.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRefused, FirstImageWhichTheFileDoesNotHave)
{
    Files files;
    const std::string in = files.write(filePages({grid(8, 6), grid(10, 6)}));
    const std::string out = files.other("out.tif");
    struct Case
    {
        const char *list;
        const char *error;
    };
    for (const Case &c :
         {Case{"4", "Invalid image number 4, File contains only 2 images"},
          Case{"3", "Error, setting subdirectory at 2"}})
    {
        const ToolResult r = tiffcrop({"-N", c.list}, {in, out});
        EXPECT_EQ(r.exitCode, 1) << c.list << ' ' << r.errors;
        EXPECT_TRUE(contains(r.errors, said(in, c.error)))
            << c.list << ' ' << r.errors;
        EXPECT_FALSE(fileExists(out)) << c.list;
    }
}

/* ------------------------------ -D ------------------------------ */

TEST(TiffcropRefused, DumpOptions)
{
    for (const char *value : {"input", "format:txt,nosuch"})
    {
        const std::string shown =
            std::string(value).substr(0, std::string(value).find(','));
        /* The list is cut at each ',' as it is read, so that the message
         * gives the word up to the first; see
         * MessageAboutADumpOptionShowsTheFirstWord. */
        EXPECT_TRUE(refusedWith(
            {"-D", value},
            hinted("Invalid dump option", shown == "input" ? shown : "format")))
            << value;
    }
    for (const char *value : {"format:tx", "format:", "for:hex"})
    {
        const std::string shown =
            std::string(value).substr(std::string(value).find(':') + 1);
        EXPECT_TRUE(
            refusedWith({"-D", value}, hinted("parse_command_opts",
                                              "Unknown dump format " + shown)))
            << value;
    }
    for (const char *value : {"input:x", "output:x", "output:x,level:2"})
    {
        const std::string notice =
            value == std::string("output:x,level:2")
                ? std::string()
                : said("", "Defaulting to dump level 1, no data.");
        EXPECT_TRUE(refusedWith(
            {"-D", value},
            notice + hinted("", "You must specify a dump format for dump "
                                "files")))
            << value;
    }
}

/* What the tool prints of a -D value is what is left of it after it was cut at
 * ',' and at the ':' or '=' of the last word read: the word "level" or "debug"
 * only where it is the first, and never the value.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRefused, MessageAboutADumpOptionShowsTheFirstWord)
{
    EXPECT_TRUE(refusedWith({"-D", "format:txt,level:x"},
                            badNumber("for -D lev format")));
    EXPECT_TRUE(
        refusedWith({"-D", "debug:x"}, badNumber("for -D debug debug")));
    EXPECT_TRUE(refusedWith({"-D", "lev=2x"}, badNumber("for -D lev lev")));
}

/* 0 is refused as a first entry, after main() has taken 1 from it as an
 * unsigned number:
 *
 *   tiffcrop -N 0 two.tif out.tif
 *
 * CI's sanitizer build stops there: tiffcrop.c:3299:53: runtime error:
 * unsigned integer overflow: 0 - 1 cannot be represented in type
 * 'unsigned int'.
 * TODO(maintainer): cite the issue number once filed, and enable. */
TEST(TiffcropRefused, DISABLED_ImageNumberZero)
{
    Files files;
    const std::string in = files.write(filePages({grid(8, 6), grid(10, 6)}));
    const std::string out = files.other("out.tif");
    const ToolResult r = tiffcrop({"-N", "0"}, {in, out});
    EXPECT_EQ(r.exitCode, 1) << r.errors;
    EXPECT_TRUE(contains(
        r.errors,
        said(in, "Invalid image number 0, File contains only 2 images")))
        << r.errors;
    EXPECT_FALSE(fileExists(out));
}

/* ------------------------------ -S -P ------------------------------ */

TEST(TiffcropRefused, SectionCounts)
{
    for (const char *value : {"0", "2:0", "0,2"})
    {
        EXPECT_TRUE(refusedWith(
            {"-S", value},
            said("Invalid subdivisions", "Rows and columns must be non-zero")))
            << value;
    }
    for (const char *value : {"33", "6:6", "1:33", "33:1", "4294967295"})
    {
        EXPECT_TRUE(refusedWith(
            {"-S", value},
            said("Limit for subdivisions, ie rows x columns, exceeded", "32")))
            << value;
    }
    struct Case
    {
        const char *value;
        const char *shown;
    };
    for (const Case &c :
         {Case{"-1", "-1"}, Case{"2:x", "x"}, Case{"x:2", "x"}, Case{"", ""},
          Case{"2:2:2", "2:2"}, Case{"4294967296", "4294967296"}})
    {
        EXPECT_TRUE(refusedWith({"-S", c.value},
                                badNumber(std::string("for -S ") + c.shown)))
            << c.value;
    }
}

/* Sections need the resolution of the input, although they divide its
 * pixels.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRefused, SectionsOfAnImageWithoutResolution)
{
    const std::string refusal =
        said("computeOutputPixelOffsets",
             "Invalid horizontal or vertical resolution specified or read "
             "from input image") +
        said("main", "Unable to compute output section data");
    EXPECT_TRUE(refusedWith({"-S", "2"}, refusal));
    EXPECT_TRUE(refusedWith({"-H", "100"}, refusal));
}

/* The table which -P list prints, and which follows the message about an
 * unknown page: a heading and 48 names.  The request for the list ends with
 * status 1.
 * TODO(maintainer): cite the issue number once filed. */
TEST(TiffcropRefused, PaperList)
{
    const ToolResult list = tiffcrop({"-P", "list"}, {"a.tif", "b.tif"});
    EXPECT_EQ(list.exitCode, 1);
    EXPECT_EQ(list.output, "");
    EXPECT_EQ(tifftest::countOf(list.errors, "\n"), 49U) << list.errors;
    const std::string start =
        said("", "Name            Width   Length (in inches)") +
        said("", "default          8.50   14.00") +
        said("", "pa4              8.26   11.00") +
        said("", "letter           8.50   11.00");
    EXPECT_EQ(list.errors.compare(0, start.size(), start), 0) << list.errors;
    EXPECT_TRUE(
        contains(list.errors, said("", "a4               8.27   11.69")))
        << list.errors;
    EXPECT_TRUE(
        contains(list.errors, said("", "envelope-c5      6.39    9.03")))
        << list.errors;
    const std::string end = said("", "c6               4.49    6.38");
    ASSERT_GE(list.errors.size(), end.size());
    EXPECT_EQ(list.errors.substr(list.errors.size() - end.size()), end);

    /* The name is read in either case. */
    EXPECT_EQ(tiffcrop({"-P", "LIST"}, {"a.tif", "b.tif"}).errors, list.errors);

    for (const char *value :
         {"nosuch", "NoSuch", "8x", "x8", "0x0", "1e999x1", "8.5x11x1"})
    {
        std::string lowered = value;
        for (char &c : lowered)
        {
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        }
        EXPECT_TRUE(refusedWith({"-P", value},
                                said("Invalid paper size", lowered) +
                                    said("", "Select one of:") + list.errors))
            << value;
    }
}

/* -------------------------- combinations -------------------------- */

/* -X or -Y, -Z, -z and -S exclude one another. */
TEST(TiffcropRefused, OnlyOneWayOfDividingTheImage)
{
    const std::string refusal =
        said("tiffcrop input error",
             "The crop options(-X|-Y), -Z, -z and -S are mutually "
             "exclusive.->exit");
    const std::vector<std::vector<std::string>> ways = {{"-X", "1"},
                                                        {"-Y", "1"},
                                                        {"-Z", "1:2"},
                                                        {"-z", "1,1,4,4"},
                                                        {"-S", "2"}};
    for (size_t i = 0; i < ways.size(); i++)
    {
        for (size_t j = i + 1; j < ways.size(); j++)
        {
            if (i == 0 && j == 1)
            {
                continue; /* -X with -Y is one way */
            }
            const std::vector<std::string> both = {ways[i][0], ways[i][1],
                                                   ways[j][0], ways[j][1]};
            EXPECT_TRUE(refusedWith(both, refusal))
                << ways[i][0] << ' ' << ways[j][0];
        }
    }
}

/* -X, -Y, -Z and -z exclude the options of the output page. */
TEST(TiffcropRefused, SelectionsWithOptionsOfTheOutputPage)
{
    const std::string refusal =
        said("tiffcrop input error",
             "Any of the crop options -X, -Y, -Z and -z together with other "
             "PAGE_MODE_x options such as - H, -V, -P, -J or -K is not "
             "supported and may cause buffer overflows..->exit");
    const std::vector<std::vector<std::string>> selections = {
        {"-X", "1"}, {"-Y", "1"}, {"-Z", "1:2"}, {"-z", "1,1,4,4"}};
    const std::vector<std::vector<std::string>> pages = {
        {"-H", "100"}, {"-V", "100"}, {"-P", "a4"},
        {"-P", "1x1"}, {"-J", "1"},   {"-K", "1"}};
    for (const auto &selection : selections)
    {
        for (const auto &page : pages)
        {
            EXPECT_TRUE(refusedWith(
                {selection[0], selection[1], page[0], page[1]}, refusal))
                << selection[0] << ' ' << page[0];
        }
    }
}

} // namespace
