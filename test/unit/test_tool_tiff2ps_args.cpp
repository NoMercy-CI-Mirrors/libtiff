/*
 * Tests of the command line of tiff2ps (tools/tiff2ps.c): the values which
 * its options refuse, the runs which end in main() before an image is read,
 * the memory limit and the output file.  The accepted values are tested by
 * what they change, in the other files of the suite.
 */

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiff2ps.h"

namespace
{

using namespace tiff2pstool;
using tiff2psinputs::greyAt;
using tiff2psinputs::wide;

/* The text of usage(). */
std::string usageText()
{
    return std::string(TIFFGetVersion()) +
           "\n\n"
           "Convert a TIFF image to PostScript\n\n"
           "usage: tiff2ps [options] input.tif ...\n"
           "where options are:\n"
           " -1            generate PostScript Level 1 (default)\n"
           " -2            generate PostScript Level 2\n"
           " -3            generate PostScript Level 3\n"
           " -8            disable use of ASCII85 encoding with PostScript "
           "Level 2/3\n"
           " -a            convert all directories in file (default is first), "
           "Not EPS\n"
           " -b #          set the bottom margin to # inches\n"
           " -c            center image (-b and -l still add to this)\n"
           " -C name       set postscript document creator name\n"
           " -d #          set initial directory to # counting from zero\n"
           " -D            enable duplex printing (two pages per sheet of "
           "paper)\n"
           " -e            generate Encapsulated PostScript (EPS) (implies "
           "-z)\n"
           " -h #          set printed page height to # inches (no default)\n"
           " -w #          set printed page width to # inches (no default)\n"
           " -H #          split image if height is more than # inches\n"
           " -W #          split image if width is more than # inches\n"
           " -L #          overLap split images by # inches\n"
           " -i #          enable/disable (Nz/0) pixel interpolation (default: "
           "enable)\n"
           " -l #          set the left margin to # inches\n"
           " -m            use \"imagemask\" operator instead of \"image\"\n"
           " -M size       set the memory allocation limit in MiB. 0 to "
           "disable limit\n"
           " -o #          convert directory at file offset # bytes\n"
           " -O file       write PostScript to file instead of standard "
           "output\n"
           " -p            generate regular (non-encapsulated) PostScript\n"
           " -P L or P     set optional PageOrientation DSC comment to "
           "Landscape or Portrait\n"
           " -r # or auto  rotate by 90, 180, 270 degrees or auto\n"
           " -s            generate PostScript for a single image\n"
           " -t name       set postscript document title. Otherwise the "
           "filename is used\n"
           " -T            print pages for top edge binding\n"
           " -x            override resolution units as centimeters\n"
           " -y            override resolution units as inches\n"
           " -z            enable printing in the deadzone (only for "
           "PostScript Level 2/3)\n";
}

/* A refused command line: status 1, nothing on standard output and the usage
 * text on standard error. */
testing::AssertionResult refusedWithUsage(const std::vector<std::string> &args)
{
    const ToolResult result = tiff2ps(args, {"in.tif"});
    const testing::AssertionResult usage =
        tifftest::showsUsage(result, 1, tifftest::Stream::Err, kUsageLine);
    if (!usage)
    {
        return usage;
    }
    if (!result.output.empty())
    {
        return testing::AssertionFailure() << "standard output is not empty";
    }
    return testing::AssertionSuccess();
}

TEST(Tiff2PsArgs, UsageIsTheWholeTextOnStandardError)
{
    const ToolResult result = tiff2ps({"-Q"});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.output, "");
    EXPECT_TRUE(contains(result.errors, usageText())) << result.errors;
}

/* -b, -h, -H, -W, -L, -l and -w take a number; "inf", "nan" and a number
 * which overflows are not ones. */
TEST(Tiff2PsArgs, NumbersWhichAreRefused)
{
    for (const char *option : {"-b", "-h", "-H", "-W", "-L", "-l", "-w"})
    {
        for (const char *value : {"", "1x", "1 1", "inf", "nan", "1e400"})
        {
            EXPECT_TRUE(refusedWithUsage({option, value}))
                << option << " '" << value << "'";
        }
    }
}

TEST(Tiff2PsArgs, IntegersWhichAreRefused)
{
    for (const char *option : {"-d", "-i"})
    {
        for (const char *value :
             {"", "x", "1.5", "0x1", "2147483648", "-2147483649"})
        {
            EXPECT_TRUE(refusedWithUsage({option, value}))
                << option << " '" << value << "'";
        }
    }
}

TEST(Tiff2PsArgs, MemoryLimitsWhichAreRefused)
{
    for (const char *value :
         {"", "x", "-1", "1.5", "99999999999999999999", "18446744073709551615"})
    {
        EXPECT_TRUE(refusedWithUsage({"-M", value})) << "'" << value << "'";
    }
}

TEST(Tiff2PsArgs, OptionsWithoutTheirValuesAreRefused)
{
    for (const char *option : {"-b", "-C", "-d", "-h", "-H", "-i", "-l", "-L",
                               "-M", "-o", "-O", "-P", "-r", "-t", "-w", "-W"})
    {
        const ToolResult result = tiff2ps({option});
        EXPECT_TRUE(
            tifftest::showsUsage(result, 1, tifftest::Stream::Err, kUsageLine))
            << option;
        EXPECT_TRUE(tifftest::getoptMentions(result.errors, option[1]))
            << option << ": " << result.errors;
    }
}

/* -o takes a number which starts with a digit. */
TEST(Tiff2PsArgs, OffsetWhichIsNotANumberEndsTheRun)
{
    for (const char *value : {"", "abc", "-5", " 8", "+8"})
    {
        const ToolResult result = tiff2ps({"-o", value}, {"in.tif"});
        EXPECT_EQ(result.exitCode, 1) << "'" << value << "'";
        EXPECT_EQ(result.output, "") << "'" << value << "'";
        EXPECT_TRUE(contains(result.errors, "-o: Offset must be a numeric "
                                            "value"))
            << result.errors;
        EXPECT_FALSE(contains(result.errors, kUsageLine)) << result.errors;
    }
}

TEST(Tiff2PsArgs, PageOrientationWhichIsNeitherEndsTheRun)
{
    for (const char *value : {"x", "", "0"})
    {
        const ToolResult result = tiff2ps({"-P", value}, {"in.tif"});
        EXPECT_EQ(result.exitCode, 1) << "'" << value << "'";
        EXPECT_EQ(result.output, "") << "'" << value << "'";
        EXPECT_TRUE(contains(result.errors, "-P: Page orientation must be "
                                            "Landscape or Portrait"))
            << result.errors;
    }
}

/* One exit() is for a value which is not a number and another for an angle
 * other than 0, 90, 180 and 270; both give the same message. */
TEST(Tiff2PsArgs, RotationWhichIsNotANumberEndsTheRun)
{
    for (const char *value : {"x", "", "90x", "1.5", "Auto"})
    {
        EXPECT_TRUE(tifftest::failsWith(
            tiff2ps({"-r", value}, {"in.tif"}), 1,
            "Rotation angle must be 90, 180, 270 (degrees ccw) or auto"))
            << "'" << value << "'";
    }
}

TEST(Tiff2PsArgs, RotationByAnotherAngleEndsTheRun)
{
    for (const char *value : {"45", "-90", "360", "1"})
    {
        EXPECT_TRUE(tifftest::failsWith(
            tiff2ps({"-r", value}, {"in.tif"}), 1,
            "Rotation angle must be 90, 180, 270 (degrees ccw) or auto"))
            << "'" << value << "'";
    }
}

TEST(Tiff2PsArgs, ImagemaskNeedsLevel2Or3)
{
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-m"},
          std::vector<std::string>{"-2", "-1", "-m"},
          std::vector<std::string>{"-m", "-8"}})
    {
        const ToolResult result = tiff2ps(options, {"in.tif"});
        EXPECT_EQ(result.exitCode, 1);
        EXPECT_EQ(result.output, "");
        EXPECT_TRUE(contains(result.errors,
                             "imagemask operator requires Postscript Level2 "
                             "or Level3"))
            << result.errors;
    }
}

TEST(Tiff2PsArgs, ViewportWiderThanThePageIsRefused)
{
    for (const std::vector<std::string> &options :
         {std::vector<std::string>{"-W", "3", "-w", "2"},
          std::vector<std::string>{"-w", "0.5", "-W", "0.75"}})
    {
        EXPECT_TRUE(tifftest::failsWith(
            tiff2ps(options, {"in.tif"}), 1,
            "-W: Max viewport width cannot exceed page width"));
    }
}

/* A negative page width is refused in the name of -W, which was not given.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsArgs, NegativePageWidthIsRefusedAsAViewport)
{
    EXPECT_TRUE(
        tifftest::failsWith(tiff2ps({"-w", "-1"}, {"in.tif"}), 1,
                            "-W: Max viewport width cannot exceed page width"));
}

TEST(Tiff2PsArgs, AutoRotationWithAViewportIsRefused)
{
    for (const char *option : {"-H", "-W"})
    {
        EXPECT_TRUE(tifftest::failsWith(
            tiff2ps({"-r", "auto", option, "1"}, {"in.tif"}), 1,
            "is incompatible with maximum page width/height"));
    }
}

TEST(Tiff2PsArgs, HeightAndWidthViewportsTogetherAreRefused)
{
    EXPECT_TRUE(
        tifftest::failsWith(tiff2ps({"-H", "1", "-W", "1"}, {"in.tif"}), 1,
                            "Use only one of -H or -W to define a viewport"));
}

/* ------------------------------ -O file ------------------------------- */

/* The comments of @p output without the date, and the placement of its
 * pages. */
std::string outline(const std::string &output)
{
    std::string text;
    for (const pstool::Comment &comment :
         pstool::comments(pstool::withoutAscii85Data(output)))
    {
        if (comment.name != "CreationDate")
        {
            text += comment.name + ": " + comment.value + "\n";
        }
    }
    for (const pstool::Page &page : pagesOf(output))
    {
        text += std::string(setupOf(page.body));
    }
    /* The file is written in text mode. */
    std::string::size_type at;
    while ((at = text.find('\r')) != std::string::npos)
    {
        text.erase(at, 1);
    }
    return text;
}

TEST(Tiff2PsArgs, OutputFileHoldsTheStandardOutput)
{
    Files files;
    const std::string input = files.write({wide()});
    const std::string out = files.other("out.ps");
    const std::string expected =
        outputOf(tiff2ps({"-p", "-2", "-w", "3", "-h", "2"}, {input}));
    const ToolResult result =
        tiff2ps({"-p", "-2", "-w", "3", "-h", "2", "-O", out}, {input});
    EXPECT_EQ(outputOf(result), "");
    const std::string written = tifftest::readFile(out);
    EXPECT_EQ(outline(written), outline(expected));
    EXPECT_TRUE(contains(outline(written), "Pages: 1\n")) << written;
}

/* The output is opened when the option is read: a second -O leaves the first
 * file empty. */
TEST(Tiff2PsArgs, ASecondOutputLeavesTheFirstEmpty)
{
    Files files;
    const std::string input = files.write({wide()});
    const std::string first = files.other("first.ps");
    const std::string second = files.other("second.ps");
    EXPECT_EQ(outputOf(tiff2ps({"-O", first, "-O", second}, {input})), "");
    std::error_code ec;
    EXPECT_EQ(std::filesystem::file_size(first, ec), 0U);
    EXPECT_TRUE(contains(tifftest::readFile(second), "%%EOF"));
}

TEST(Tiff2PsArgs, ARefusedOptionAfterTheOutputLeavesItEmpty)
{
    Files files;
    const std::string out = files.other("out.ps");
    const ToolResult result = tiff2ps({"-O", out, "-r", "45"}, {"in.tif"});
    EXPECT_EQ(result.exitCode, 1);
    std::error_code ec;
    EXPECT_EQ(std::filesystem::file_size(out, ec), 0U);
    ASSERT_FALSE(ec) << ec.message();
}

TEST(Tiff2PsArgs, OutputWhichCannotBeOpenedEndsTheRun)
{
    Files files;
    const std::string input = files.write({wide()});
    const std::string out = files.other("no_such_directory") + "/out.ps";
    const ToolResult result = tiff2ps({"-O", out}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.output, "");
    EXPECT_TRUE(contains(result.errors, out + ": Cannot open output file."))
        << result.errors;
}

/* The output is opened, and so emptied, before the input: an input named as
 * the output is destroyed, and the run fails.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsArgs, InputNamedAsOutput)
{
    Files files;
    const std::string input = files.write({wide()});
    const ToolResult result = tiff2ps({"-O", input}, {input});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(contains(result.errors, "Cannot read TIFF header"))
        << result.errors;
    std::error_code ec;
    EXPECT_EQ(std::filesystem::file_size(input, ec), 0U);
    ASSERT_FALSE(ec) << ec.message();
}

/* -------------------------------- -M --------------------------------- */

/* Two strips of 1,200,000 bytes each, so that no build divides them. */
toolinputs::Image large()
{
    toolinputs::Image image = greyAt(2000, 1200);
    image.rowsPerStrip = 600;
    return image;
}

/* The buffer of a strip is over a limit of 1 MiB.  The page is written
 * without its data, and the run succeeds.
 * TODO(maintainer): cite the issue number once filed. */
TEST(Tiff2PsArgs, AllocationOverTheMemoryLimitLosesTheData)
{
    Files files;
    const std::string input = files.write({large()});
    const ToolResult result = tiff2ps({"-M", "1"}, {input});
    EXPECT_EQ(result.exitCode, 0) << result.errors;
    EXPECT_TRUE(contains(result.errors,
                         "MemoryLimitError: allocation of 1200000 bytes is "
                         "forbidden. Limit is 1048576."))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, "use -M option to change limit."))
        << result.errors;
    EXPECT_TRUE(contains(result.errors, "No space for scanline buffer"))
        << result.errors;
    EXPECT_TRUE(placed(result.output, {{scale(2000, 1200)}}));
    EXPECT_LT(result.output.size(), 1000U);
    EXPECT_TRUE(contains(result.output, "%%EOF")) << result.output;
}

TEST(Tiff2PsArgs, TheLastMemoryLimitCountsAndZeroIsNone)
{
    Files files;
    const std::string input = files.write({large()});
    const std::string output =
        outputOf(tiff2ps({"-M", "1", "-M", "0"}, {input}));
    /* two hexadecimal digits for each of the 2,400,000 bytes */
    EXPECT_GT(output.size(), 4800000U);
}

/* ------------------------------ operands ------------------------------ */

TEST(Tiff2PsArgs, ZeroRowsAndColumnsAreRefused)
{
    Files files;
    for (const bool rows : {true, false})
    {
        toolinputs::Image image = greyAt(4, 4);
        (rows ? image.length : image.width) = 0;
        image.rowsPerStrip = 1;
        const ToolResult result = tiff2ps({}, {files.write({image})});
        EXPECT_TRUE(
            tifftest::showsUsage(result, 1, tifftest::Stream::Err, kUsageLine))
            << (rows ? "no rows" : "no columns");
        EXPECT_EQ(result.output, "");
        EXPECT_TRUE(contains(result.errors, rows ? "zero number of strips"
                                                 : "zero scanline size"))
            << result.errors;
    }
}

} // namespace
