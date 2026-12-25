/*
 * Black-box tests of tiffdump's command line: the usage text, the options
 * and runs over several files.
 */

#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdump.h"

using namespace tiffdumptool;

namespace
{

/* Exit status 1, nothing on stdout, and on stderr the usage text, after
 * whatever the C library's getopt() printed.  The line with the program's
 * name depends on how the tool was run, so its ends are compared. */
testing::AssertionResult showsWholeUsage(const ToolResult &result)
{
    const std::string head =
        "\nDisplay directory information from TIFF files\n\nusage: ";
    const std::string tail = " [-h] [-o offset] [-m maxitems] file.tif ...\n";
    const size_t at = result.errors.find(head);
    if (result.signalled || result.exitCode != 1 || !result.output.empty() ||
        at == std::string::npos ||
        result.errors.size() < at + head.size() + tail.size() ||
        result.errors.compare(result.errors.size() - tail.size(), tail.size(),
                              tail) != 0 ||
        result.errors.find('\n', at + head.size()) !=
            result.errors.size() - 1 ||
        result.errors.find("tiffdump", at + head.size()) == std::string::npos)
    {
        return testing::AssertionFailure()
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

TEST(TiffdumpArguments, UsageText)
{
    EXPECT_TRUE(showsWholeUsage(runTiffdump({})));
    EXPECT_TRUE(showsWholeUsage(runTiffdump({"-h"})));
    EXPECT_TRUE(showsWholeUsage(runTiffdump({"-o", "8"})));
    EXPECT_TRUE(showsWholeUsage(runTiffdump({"-m", "8"})));
    EXPECT_TRUE(showsWholeUsage(runTiffdump({"--"})));
}

TEST(TiffdumpArguments, BadOptionsShowUsage)
{
    for (const std::vector<std::string> &args :
         std::vector<std::vector<std::string>>{{"-Q", "x.tif"},
                                               {"--help"},
                                               {"-m"},
                                               {"-o"},
                                               {"-m", "-1", "x.tif"},
                                               {"-o", "-8", "x.tif"}})
    {
        SCOPED_TRACE(args[0]);
        EXPECT_TRUE(showsWholeUsage(runTiffdump(args)));
    }
    const ToolResult unknown = runTiffdump({"-Q", "x.tif"});
    EXPECT_TRUE(tifftest::getoptMentions(unknown.errors, 'Q'))
        << unknown.errors;
}

Bytes widthFile(Order order, Variant variant, uint64_t width)
{
    return oneDirectory(order, variant, {shorts(order, 256, {width})});
}

std::string widthText(const std::string &path, const Format &format,
                      const std::string &width)
{
    return oneDirectoryText(path, format.order, format.variant,
                            "ImageWidth (256) SHORT (3) 1<" + width + ">\n");
}

/* A file of one entry holding 300 and 301. */
Bytes twoWidthFile(const Format &format)
{
    return oneDirectory(format.order, format.variant,
                        {shorts(format.order, 256, {300, 301})});
}

std::string twoWidthText(const std::string &path, const Format &format,
                         const std::string &values)
{
    return oneDirectoryText(path, format.order, format.variant,
                            "ImageWidth (256) SHORT (3) 2<" + values + ">\n");
}

/* Each file is named, even a single one, and each is read with its own
 * byte order and variant.  -h and -m apply to all of them.
 * See issue #1326.  The name of a single
 * file is printed too: the test for several files is argc > 1. */
TEST(TiffdumpArguments, SeveralFiles)
{
    Files files;
    std::vector<std::string> paths;
    std::string expected;
    std::string hex;
    /* BigTIFF before classic, and big-endian before little-endian. */
    const std::vector<Format> formats = {allFormats()[3], allFormats()[0],
                                         allFormats()[2], allFormats()[1]};
    for (const Format &format : formats)
    {
        const std::string path =
            files.write(std::to_string(paths.size()), twoWidthFile(format));
        ASSERT_FALSE(path.empty());
        paths.push_back(path);
        expected += twoWidthText(path, format, "300 301");
        hex += twoWidthText(path, format, "0x12c ...");
    }
    EXPECT_TRUE(dumps(runTiffdump(paths), 0, expected));
    std::vector<std::string> args = {"-h", "-h", "-m", "1"};
    args.insert(args.end(), paths.begin(), paths.end());
    EXPECT_TRUE(dumps(runTiffdump(args), 0, hex));

    EXPECT_TRUE(dumps(runTiffdump({paths[1]}), 0,
                      twoWidthText(paths[1], formats[1], "300 301")));
}

/* -o applies to every file. */
TEST(TiffdumpArguments, OffsetAppliesToEveryFile)
{
    Files files;
    const Format format = allFormats()[0];
    const std::string one =
        files.write("one", widthFile(format.order, format.variant, 1));
    const std::string two =
        files.write("two", widthFile(format.order, format.variant, 2));
    ASSERT_FALSE(one.empty());
    ASSERT_FALSE(two.empty());
    EXPECT_TRUE(
        dumps(runTiffdump({"-o", "8", one, two}), 0,
              widthText(one, format, "1") + widthText(two, format, "2")));
}

/* A file which cannot be opened ends the run: those before it are dumped,
 * those after it are not. */
TEST(TiffdumpArguments, MissingFileEndsTheRun)
{
    Files files;
    const Format format = allFormats()[0];
    const std::string good =
        files.write("good", widthFile(format.order, format.variant, 1));
    ASSERT_FALSE(good.empty());
    const std::string missing = "tool_tiffdump_arguments_no_such.tif";
    const ToolResult result = runTiffdump({good, missing, good});
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_EQ(result.output, widthText(good, format, "1"));
    /* "<program>: <file>: <reason>" */
    const std::string tail =
        ": " + missing + ": " + std::strerror(ENOENT) + "\n";
    ASSERT_GE(result.errors.size(), tail.size()) << result.errors;
    EXPECT_EQ(result.errors.substr(result.errors.size() - tail.size()), tail);
    EXPECT_TRUE(tifftest::contains(result.errors, "tiffdump")) << result.errors;
}

/* So does a file which is not a TIFF; the diagnostic names that file. */
TEST(TiffdumpArguments, BadFileEndsTheRun)
{
    Files files;
    const Format format = allFormats()[0];
    const std::string good =
        files.write("good", widthFile(format.order, format.variant, 1));
    const std::string bad = files.write("bad", {'X', 'X', 'X', 'X'});
    ASSERT_FALSE(good.empty());
    ASSERT_FALSE(bad.empty());
    EXPECT_TRUE(
        dumps(runTiffdump({good, bad, good}), 1,
              widthText(good, format, "1") + bad + ":\n",
              errorText(bad, "Not a TIFF or MDI file, bad magic number 22616 "
                             "(0x5858)")));
}

} // namespace
