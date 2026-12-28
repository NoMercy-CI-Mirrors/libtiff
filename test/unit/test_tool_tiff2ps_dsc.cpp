/*
 * Tests of the DSC comments of the PostScript of tiff2ps (tools/tiff2ps.c):
 * the header and the trailer of EPS and of other output, the levels, the
 * options which change the setup, the comments and page size of each page,
 * and what the options of the data encoding change before the data.  -t and
 * -C are tested in test_tool_tiff2ps.cpp as well.
 */

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using tiff2psinputs::tall;
using tiff2psinputs::wide;

/* The names of the comments of @p output, in order. */
std::vector<std::string> commentNames(const std::string &output)
{
    const std::vector<pstool::Comment> all =
        pstool::comments(pstool::withoutAscii85Data(output));
    std::vector<std::string> names(all.size());
    for (size_t i = 0; i < all.size(); i++)
    {
        names[i] = all[i].name;
    }
    return names;
}

/* The first line of @p output. */
std::string firstLine(const std::string &output)
{
    return output.substr(0, output.find_first_of("\r\n"));
}

/* ------------------------------ the header ---------------------------- */

TEST(Tiff2PsHeader, EncapsulatedByDefault)
{
    Files files;
    const std::string input = files.write({wide()});
    const std::string output = outputOf(tiff2ps({}, {input}));
    EXPECT_EQ(firstLine(output), "%!PS-Adobe-3.0 EPSF-3.0");
    EXPECT_EQ(commentNames(output),
              (std::vector<std::string>{"Creator", "Title", "CreationDate",
                                        "DocumentData", "Origin", "BoundingBox",
                                        "LanguageLevel", "Pages", "EndComments",
                                        "Page", "Trailer", "EOF"}));
    EXPECT_EQ(value(output, "Creator"), "tiff2ps");
    EXPECT_EQ(value(output, "Title"), input);
    EXPECT_EQ(value(output, "DocumentData"), "Clean7Bit");
    EXPECT_EQ(value(output, "Origin"), "0 0");
    EXPECT_EQ(value(output, "BoundingBox"), "0 0 144 72");
    EXPECT_EQ(value(output, "LanguageLevel"), "1");
    EXPECT_EQ(value(output, "Pages"), "1 1");
    EXPECT_EQ(value(output, "Page"), "1 1");
}

TEST(Tiff2PsHeader, TitleAndCreatorAreThoseGiven)
{
    Files files;
    const std::string output = outputOf(
        tiff2ps({"-t", "first", "-C", "one", "-t", "Second Title", "-C", "two"},
                {files.write({wide()})}));
    EXPECT_EQ(value(output, "Title"), "Second Title");
    EXPECT_EQ(value(output, "Creator"), "two");
}

TEST(Tiff2PsHeader, RegularPostScript)
{
    Files files;
    const std::string output =
        outputOf(tiff2ps({"-p"}, {files.write({wide()})}));
    EXPECT_EQ(firstLine(output), "%!PS-Adobe-3.0");
    EXPECT_EQ(commentNames(output),
              (std::vector<std::string>{"Creator", "Title", "CreationDate",
                                        "DocumentData", "Origin", "BoundingBox",
                                        "LanguageLevel", "Pages", "EndComments",
                                        "BeginSetup", "EndSetup", "Page",
                                        "Trailer", "Pages", "EOF"}));
    EXPECT_EQ(values(output, "Pages"),
              (std::vector<std::string>{"(atend)", "1"}));
}

/* -e restores the EPS header after -p, and -p drops it after -e. */
TEST(Tiff2PsHeader, TheLastOfEAndPCounts)
{
    Files files;
    const std::string input = files.write({wide()});
    EXPECT_EQ(firstLine(outputOf(tiff2ps({"-p", "-e"}, {input}))),
              "%!PS-Adobe-3.0 EPSF-3.0");
    EXPECT_EQ(firstLine(outputOf(tiff2ps({"-e", "-p"}, {input}))),
              "%!PS-Adobe-3.0");
}

TEST(Tiff2PsHeader, LevelOfEachOption)
{
    Files files;
    const std::string input = files.write({wide()});
    struct Case
    {
        std::vector<std::string> options;
        const char *level;
    };
    const Case cases[] = {{{"-1"}, "1"},       {{"-2"}, "2"},
                          {{"-3"}, "3"},       {{"-2", "-3"}, "3"},
                          {{"-3", "-2"}, "3"}, {{"-3", "-1"}, "1"},
                          {{"-2", "-1"}, "1"}, {{"-8"}, "1"}};
    for (const Case &c : cases)
    {
        EXPECT_EQ(value(outputOf(tiff2ps(c.options, {input})), "LanguageLevel"),
                  c.level)
            << c.options[0];
    }
}

/* The XPosition and YPosition tags are floats, but the tool reads them into
 * doubles: the float's bytes fill one half of the double, so the comment is
 * not the position.  Where the low-order bytes are at the low address it is
 * 0 0.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsHeader, OriginIsNotThePosition)
{
    toolinputs::Image image = wide();
    image.entries.push_back(toolinputs::rationalEntry(TIFFTAG_XPOSITION, 10));
    image.entries.push_back(toolinputs::rationalEntry(TIFFTAG_YPOSITION, 20));
    double x = 0;
    double y = 0;
    const float tenth = 10.0f;
    const float twentieth = 20.0f;
    std::memcpy(&x, &tenth, sizeof(tenth));
    std::memcpy(&y, &twentieth, sizeof(twentieth));

    Files files;
    const std::string output = outputOf(tiff2ps({}, {files.write({image})}));
    EXPECT_EQ(value(output, "Origin"), std::to_string(static_cast<int>(x)) +
                                           " " +
                                           std::to_string(static_cast<int>(y)));
}

/* ------------------------------- warnings ----------------------------- */

constexpr const char *kEpsAll =
    " -e and -a: Warning: Cannot generate Encapsulated Postscript for "
    "multiple images";
constexpr const char *kEpsDuplex =
    " -e and -D: Warning: Encapsulated Postscript does not support Duplex "
    "option";
constexpr const char *kEpsTumble =
    " -e and -T: Warning: Encapsulated Postscript does not support Top Edge "
    "Binding option";

/* EPS is the default, so -a, -D and -T warn without -e; -a leaves EPS and
 * the others are dropped. */
TEST(Tiff2PsHeader, AllPagesLeaveEncapsulatedPostScript)
{
    Files files;
    const ToolResult result = tiff2ps({"-a"}, {files.write({wide()})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, kEpsAll)) << result.errors;
    EXPECT_EQ(firstLine(result.output), "%!PS-Adobe-3.0");
}

TEST(Tiff2PsHeader, DuplexAndTumbleAreIgnoredInEncapsulatedPostScript)
{
    Files files;
    const ToolResult result = tiff2ps({"-D", "-T"}, {files.write({wide()})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors, kEpsDuplex)) << result.errors;
    EXPECT_TRUE(contains(result.errors, kEpsTumble)) << result.errors;
    EXPECT_FALSE(contains(result.output, "*Duplex"));
    EXPECT_FALSE(contains(result.output, "*Tumble"));
    EXPECT_FALSE(contains(result.output, "BeginSetup"));
}

/* With -a the output is not EPS, so that -D is kept. */
TEST(Tiff2PsHeader, DuplexWithAllPagesIsKept)
{
    Files files;
    const ToolResult result = tiff2ps({"-a", "-D"}, {files.write({wide()})});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_FALSE(contains(result.errors, "Duplex")) << result.errors;
    EXPECT_TRUE(contains(result.output, "%%BeginFeature: *Duplex True"));
}

/* The setup section: duplex before tumble before the dead zone, the last
 * only at level 2 and 3. */
TEST(Tiff2PsHeader, SetupOfRegularPostScript)
{
    Files files;
    const std::string input = files.write({wide()});
    const auto setup = [](const std::string &output)
    {
        const size_t begin = output.find("%%BeginSetup");
        const size_t end = output.find("%%EndSetup");
        return begin == std::string::npos || end == std::string::npos
                   ? std::string()
                   : output.substr(begin, end - begin);
    };
    const std::string level2 =
        setup(outputOf(tiff2ps({"-p", "-D", "-T", "-2"}, {input})));
    const size_t duplex = level2.find("*Duplex True");
    const size_t tumble = level2.find("*Tumble True");
    const size_t deadZone = level2.find("gsave newpath clippath pathbbox");
    ASSERT_NE(duplex, std::string::npos) << level2;
    ASSERT_NE(tumble, std::string::npos) << level2;
    ASSERT_NE(deadZone, std::string::npos) << level2;
    EXPECT_LT(duplex, tumble);
    EXPECT_LT(tumble, deadZone);
    EXPECT_TRUE(contains(level2, "/Duplex true put setpagedevice"));
    EXPECT_TRUE(contains(level2, "/Tumble true put setpagedevice"));

    const std::string level1 =
        setup(outputOf(tiff2ps({"-p", "-D", "-T", "-1"}, {input})));
    EXPECT_TRUE(contains(level1, "*Duplex True")) << level1;
    EXPECT_FALSE(contains(level1, "pathbbox")) << level1;

    const std::string bare = setup(outputOf(tiff2ps({"-p"}, {input})));
    EXPECT_FALSE(contains(bare, "Duplex")) << bare;
    EXPECT_FALSE(contains(bare, "Tumble")) << bare;
}

TEST(Tiff2PsHeader, ZAndERemoveTheDeadZone)
{
    Files files;
    const std::string input = files.write({wide()});
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-p", "-2", "-z"},
          std::vector<std::string>{"-e", "-p", "-2"}})
    {
        const std::string output = outputOf(tiff2ps(options, {input}));
        EXPECT_TRUE(contains(output, "%%BeginSetup"));
        EXPECT_FALSE(contains(output, "pathbbox")) << options[0];
    }
    EXPECT_TRUE(contains(outputOf(tiff2ps({"-p", "-2"}, {input})), "pathbbox"));
}

/* -------------------------- per page comments ------------------------- */

/* A page of level 2 or 3 which is not EPS has an orientation, a bounding box
 * and a page size; at level 1 and in EPS there are none. */
TEST(Tiff2PsHeader, PageSizeOfRegularPostScriptAtLevel2)
{
    Files files;
    const std::string input = files.write({wide()});
    const std::string output = outputOf(tiff2ps({"-p", "-2"}, {input}));
    EXPECT_EQ(value(output, "PageOrientation"), "Landscape");
    EXPECT_EQ(value(output, "PageBoundingBox"), "0 0 144 72");
    const std::vector<std::array<double, 2>> sizes = pageSizes(output);
    ASSERT_EQ(sizes.size(), 1U);
    EXPECT_NEAR(sizes[0][0], 144, kPointTolerance);
    EXPECT_NEAR(sizes[0][1], 72, kPointTolerance);
    EXPECT_TRUE(contains(output, "/PageSize 3"));

    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-p", "-1"}, std::vector<std::string>{"-2"}})
    {
        const std::string other = outputOf(tiff2ps(options, {input}));
        EXPECT_EQ(values(other, "PageOrientation"), std::vector<std::string>());
        EXPECT_EQ(values(other, "PageBoundingBox"), std::vector<std::string>());
        EXPECT_TRUE(pageSizes(other).empty());
    }
}

/* The orientation is that of the page, or what -P gives, whose first letter
 * alone is read. */
TEST(Tiff2PsHeader, PageOrientationComment)
{
    Files files;
    const std::string input = files.write({tall()});
    const auto orientation = [&input](const std::vector<std::string> &options)
    { return value(outputOf(tiff2ps(options, {input})), "PageOrientation"); };
    EXPECT_EQ(orientation({"-p", "-2"}), "Portrait");
    EXPECT_EQ(orientation({"-p", "-2", "-r", "90"}), "Landscape");
    for (const char *given : {"l", "L", "landfill"})
    {
        EXPECT_EQ(orientation({"-p", "-2", "-P", given}), "Landscape") << given;
    }
    for (const char *given : {"p", "P", "plain"})
    {
        EXPECT_EQ(orientation({"-p", "-3", "-r", "90", "-P", given}),
                  "Portrait")
            << given;
    }
}

/* -P is written nowhere else than the pages of level 2 and 3 which are not
 * EPS, so it is silently ignored in the other output.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsHeader, PageOrientationIsIgnoredInEncapsulatedAndLevel1)
{
    Files files;
    const std::string input = files.write({wide()});
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-P", "p"},
          std::vector<std::string>{"-2", "-P", "p"},
          std::vector<std::string>{"-p", "-P", "p"}})
    {
        const std::string output = outputOf(tiff2ps(options, {input}));
        EXPECT_TRUE(values(output, "PageOrientation").empty()) << options[0];
    }
}

/* ---------------------------- the encoding ---------------------------- */

/* Level 2 data is ASCII85 unless -8, and the last of -2, -3 and -8 counts:
 * -8 before -2 is undone.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsEncoding, EightDisablesAscii85OnlyWhenItFollowsTheLevel)
{
    Files files;
    const std::string input = files.write({wide()});
    const auto hex = [&input](const std::vector<std::string> &options)
    {
        const std::string output = outputOf(tiff2ps(options, {input}));
        const bool filtered =
            contains(output, "currentfile /ASCIIHexDecode filter");
        const bool encoded =
            contains(output, "currentfile /ASCII85Decode filter");
        EXPECT_NE(filtered, encoded);
        return filtered;
    };
    EXPECT_FALSE(hex({"-2"}));
    EXPECT_FALSE(hex({"-3"}));
    EXPECT_TRUE(hex({"-2", "-8"}));
    EXPECT_TRUE(hex({"-3", "-8"}));
    EXPECT_FALSE(hex({"-8", "-2"}));
    EXPECT_FALSE(hex({"-8", "-3"}));
}

TEST(Tiff2PsEncoding, InterpolateIsOnUnlessIIsZero)
{
    Files files;
    const std::string input = files.write({wide()});
    const auto interpolate = [&input](const std::vector<std::string> &options)
    {
        const std::string output = outputOf(tiff2ps(options, {input}));
        EXPECT_NE(contains(output, "/Interpolate true"),
                  contains(output, "/Interpolate false"));
        return contains(output, "/Interpolate true");
    };
    EXPECT_TRUE(interpolate({"-2"}));
    EXPECT_FALSE(interpolate({"-2", "-i", "0"}));
    EXPECT_TRUE(interpolate({"-2", "-i", "5"}));
    EXPECT_TRUE(interpolate({"-2", "-i", "-1"}));
    EXPECT_TRUE(interpolate({"-2", "-i", "0", "-i", "1"}));
}

/* -m changes the operator for 1-bit data only. */
TEST(Tiff2PsEncoding, ImagemaskForBilevelImages)
{
    toolinputs::Image bilevel = wide();
    bilevel.bits = 1;
    bilevel.photometric = PHOTOMETRIC_MINISWHITE;
    Files files;
    const std::string bits = files.write({bilevel}, "bits.tif");
    const std::string bytes = files.write({wide()}, "bytes.tif");
    for (const char *level : {"-2", "-3"})
    {
        EXPECT_TRUE(contains(outputOf(tiff2ps({level, "-m"}, {bits})),
                             "\n >> imagemask\n"));
        EXPECT_TRUE(contains(outputOf(tiff2ps({level, "-m"}, {bytes})),
                             "\n >> image\n"));
        EXPECT_TRUE(
            contains(outputOf(tiff2ps({level}, {bits})), "\n >> image\n"));
    }
}

/* -------------------------------- readers ----------------------------- */

TEST(Tiff2PsReader, PageSizeIsReadFromTheDictionaryOnly)
{
    const std::vector<std::array<double, 2>> sizes = pageSizes(
        "%%PageBoundingBox: 0 0 1 2\n"
        "1 dict begin /PageSize [ 10.5 20 ] def currentdict end "
        "setpagedevice\n"
        "<<\n  /Policies <<\n    /PageSize 3\n  >>\n>> setpagedevice\n"
        "<</PageSize[30 40]>>setpagedevice\n"
        "currentpagedevice /PageSize get aload pop\n"
        "/PageSize [ a b ]\n");
    ASSERT_EQ(sizes.size(), 2U);
    EXPECT_EQ(sizes[0], (std::array<double, 2>{10.5, 20}));
    EXPECT_EQ(sizes[1], (std::array<double, 2>{30, 40}));
}

TEST(Tiff2PsReader, StepsAreReadInOrderWithoutTheComments)
{
    const std::vector<Step> steps =
        stepsOf("gsave\n-1.5 2.000000 translate\n% 9 9 scale\n144 72 scale\n"
                "1 0 translate 90 rotate\n");
    EXPECT_TRUE(sameSteps(steps, {translate(-1.5, 2), scale(144, 72),
                                  translate(1, 0), rotate(90)}));
    EXPECT_FALSE(sameSteps(steps, {translate(-1.5, 2)}));
    EXPECT_FALSE(sameSteps({translate(1, 2)}, {translate(1, 2.01)}));
    EXPECT_FALSE(sameSteps({translate(1, 2)}, {scale(1, 2)}));
}

TEST(Tiff2PsReader, TheSetupStopsBeforeTheData)
{
    EXPECT_EQ(setupOf("1 1 scale\n% PostScript Level 2 only.\nx"),
              "1 1 scale\n");
    EXPECT_EQ(setupOf("1 1 scale\n%ImageData: 1\ndef"), "1 1 scale\n");
    EXPECT_EQ(setupOf("1 1 scale\n/bwproc {\n"), "1 1 scale\n");
    EXPECT_EQ(setupOf("1 1 scale\n"), "1 1 scale\n");
}

} // namespace
