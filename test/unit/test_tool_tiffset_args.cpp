/*
 * Black-box tests of tiffset: the command line, the file operand, and the
 * order in which the options are applied.  See tool_tiffset.h.
 */

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "tool_tiffset.h"

namespace
{

using tifftest::runTool;
using namespace tiffsettool;

} // namespace

/* ------------------------------ command line ----------------------------- */

TEST(TiffsetArguments, NoArgumentsPrintsUsageOnStderr)
{
    EXPECT_TRUE(ran(runTool("tiffset", {}), 1, usageText()));
}

TEST(TiffsetArguments, HelpFirstOrLastPrintsUsageOnStdout)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    const std::vector<std::vector<std::string>> cases = {
        {"-h"},
        {"--help"},
        {"-h", path},
        {"--help", path},
        /* Last, where the file name would be: nothing is opened. */
        {"-s", "270", "x", "-h"},
        {"-s", "270", path, "--help"}};
    for (const auto &args : cases)
    {
        EXPECT_TRUE(ran(runTool("tiffset", args), 0, "", usageText()))
            << args.front();
    }
    EXPECT_EQ(readFile(path), before);
}

/* The help option among the others stops the run; the changes made before
 * it are not written. */
TEST(TiffsetArguments, HelpAmongTheOptionsWritesNothing)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    for (const char *help : {"-h", "--help"})
    {
        EXPECT_TRUE(
            ran(runOn({"-s", "270", "x", help}, path), 0, "", usageText()))
            << help;
    }
    EXPECT_EQ(readFile(path), before);
}

/* A value is not an option: -h as the value of -s is stored. */
TEST(TiffsetArguments, HelpAsATagValueIsStored)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-s", "270", "--help"}, path), 0));
    EXPECT_EQ(description(path), "--help");
}

TEST(TiffsetArguments, LoneOptionIsAMissingFileName)
{
    for (const char *option : {"-Q", "-s", "-m", "--"})
    {
        EXPECT_TRUE(ran(runTool("tiffset", {option}), 1,
                        std::string("Missing file name after ") + option +
                            ".\n" + usageText()))
            << option;
    }
}

/* "-" alone is a file name. */
TEST(TiffsetArguments, DashAloneIsAFileName)
{
#ifdef _WIN32
    GTEST_SKIP() << "the text of the diagnostic differs on Windows";
#else
    EXPECT_TRUE(
        ran(runTool("tiffset", {"-"}), 1,
            std::string("TIFFOpen: -: ") + std::strerror(ENOENT) + ".\n"));
#endif
}

TEST(TiffsetArguments, UnusableOptionPrintsItAndTheUsage)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    /* An unknown option, and options without enough arguments before the
     * file name. */
    const std::vector<std::pair<std::vector<std::string>, std::string>> cases =
        {{{"-Q"}, "-Q"},
         {{"-d"}, "-d"},
         {{"-sd"}, "-sd"},
         {{"-u"}, "-u"},
         {{"-s", "270"}, "-s"},
         {{"-sf", "270"}, "-sf"},
         {{"junk", "-s", "270", "x"}, "junk"}};
    for (const auto &entry : cases)
    {
        EXPECT_TRUE(ran(runOn(entry.first, path), 1,
                        unrecognised(entry.second) + usageText()))
            << entry.second;
    }
    EXPECT_EQ(readFile(path), before);
}

/* -m takes the next argument, which may be the file name. */
TEST(TiffsetArguments, BadMemoryLimitPrintsUsage)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    for (const char *limit : {"junk", "-1", "1x", "", "1.5"})
    {
        EXPECT_TRUE(ran(runOn({"-m", limit}, path), 1, usageText())) << limit;
    }
    EXPECT_TRUE(ran(runOn({"-s", "270", "x", "-m"}, path), 1, usageText()));
    EXPECT_EQ(readFile(path), before);
}

/* With no option the directory is written again, at the end of the file,
 * and reads back the same. */
TEST(TiffsetArguments, FileAloneIsRewritten)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const size_t size = readFile(path).size();
    const uint64_t offset = firstOffset(path);
    EXPECT_TRUE(ran(runTool("tiffset", {path}), 0));
    EXPECT_GT(readFile(path).size(), size);
    EXPECT_GE(firstOffset(path), size);
    EXPECT_LT(offset, size);
    EXPECT_EQ(value<uint32_t>(path, TIFFTAG_IMAGEWIDTH), 1U);
    EXPECT_EQ(value<uint32_t>(path, TIFFTAG_IMAGELENGTH), 1U);
    EXPECT_EQ(description(path), "<none>");
}

/* -------------------------------- the file ------------------------------- */

TEST(TiffsetFile, MissingFile)
{
#ifdef _WIN32
    GTEST_SKIP() << "the text of the diagnostic differs on Windows";
#else
    Files files;
    const std::string path = files.name("none.tif");
    EXPECT_TRUE(
        ran(runOn({"-s", "270", "x"}, path), 1,
            "TIFFOpen: " + path + ": " + std::strerror(ENOENT) + ".\n"));
    EXPECT_FALSE(tifftest::fileExists(path));
#endif
}

TEST(TiffsetFile, NotATiffFile)
{
    Files files;
    /* The two bytes of the magic number are the same, so that it prints
     * the same whatever the byte order of the host. */
    const std::string path = files.text("a.tif", "zz, not a TIFF file");
    EXPECT_TRUE(ran(runOn({"-s", "270", "x"}, path), 1,
                    "TIFFClientOpenExt: " + path +
                        ": Not a TIFF or MDI file, bad magic number 31354 "
                        "(0x7a7a).\n"));
    EXPECT_EQ(readFile(path), "zz, not a TIFF file");
}

/* A file shorter than a TIFF header is taken for a new one, and what it
 * held is lost: libtiff does this for "r+".
 * See issue #1329. */
TEST(TiffsetFile, FileShorterThanAHeaderIsOverwritten)
{
    Files files;
    for (const std::string &content : {std::string(), std::string("abc")})
    {
        const std::string path =
            files.text(std::to_string(content.size()) + ".tif", content);
        EXPECT_TRUE(ran(runOn({"-s", "270", "x"}, path), 0)) << content;
        /* A header of the host's byte order, and a directory which holds
         * only what was set, so that it cannot be read. */
        const std::string now = readFile(path);
        ASSERT_GE(now.size(), 8U);
        EXPECT_TRUE(now.compare(0, 2, "II") == 0 ||
                    now.compare(0, 2, "MM") == 0)
            << content;
        EXPECT_EQ(description(path), "<cannot open>") << content;
    }
}

TEST(TiffsetFile, ReadOnlyFile)
{
#ifdef _WIN32
    GTEST_SKIP() << "the text of the diagnostic differs on Windows";
#else
    if (geteuid() == 0)
    {
        GTEST_SKIP() << "root may write a read-only file";
    }
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    std::error_code ec;
    std::filesystem::permissions(path, std::filesystem::perms::owner_read, ec);
    ASSERT_FALSE(ec) << ec.message();
    /* A user with a privilege over the permissions, as a Cygwin job may
     * have, can write the file all the same. */
    if (std::ofstream(path, std::ios::binary | std::ios::app).is_open())
    {
        std::filesystem::permissions(path, std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::add, ec);
        GTEST_SKIP() << "this user may write a read-only file";
    }
    const tifftest::ToolResult result = runOn({"-s", "270", "x"}, path);
    std::filesystem::permissions(path, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add, ec);
    EXPECT_TRUE(ran(
        result, 1, "TIFFOpen: " + path + ": " + std::strerror(EACCES) + ".\n"));
    EXPECT_EQ(readFile(path), before);
#endif
}

/* A failed write of the new directory leaves a file which no longer opens:
 * TIFFRewriteDirectory() unlinks the old directory first.
 * See issue #1329. */
TEST(TiffsetFile, FailedWriteLosesTheDirectory)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited here";
    }
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const size_t size = readFile(path).size();
    const tifftest::ToolResult result = tifftest::runToolWithFileSizeLimit(
        "tiffset", {"-s", "270", "a longer directory", path}, size);
    /* Which of the library's writes reaches the limit depends on the
     * layout of the file. */
    EXPECT_EQ(result.exitCode, 1) << result.errors;
    EXPECT_EQ(result.errors.rfind("TIFFWriteDirectory", 0), 0U)
        << result.errors;
    EXPECT_EQ(readFile(path).size(), size);
    EXPECT_EQ(description(path), "<cannot open>");
}

/* ------------------------------ several options -------------------------- */

TEST(TiffsetOrder, LaterSettingWins)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(
        ran(runOn({"-s", "270", "first", "-s", "270", "second"}, path), 0));
    EXPECT_EQ(description(path), "second");
}

TEST(TiffsetOrder, SetThenUnsetAndUnsetThenSet)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-s", "270", "x", "-u", "270"}, path), 0));
    EXPECT_EQ(description(path), "<none>");
    /* The argument after "-u tag" is skipped, so one is given to skip. */
    EXPECT_TRUE(
        ran(runOn({"-s", "270", "x", "-u", "270", "skipped", "-s", "270", "y"},
                  path),
            0));
    EXPECT_EQ(description(path), "y");
}

/* -u steps past its tag twice, so that the argument after it is ignored,
 * whatever it is.
 * See issue #1329. */
TEST(TiffsetOrder, ArgumentAfterUnsetIsSkipped)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-u", "270", "junk"}, path), 0));

    const std::string before = readFile(path);
    EXPECT_TRUE(ran(runOn({"-u", "270", "-s", "315", "me"}, path), 1,
                    unrecognised("315") + usageText()));
    EXPECT_TRUE(ran(runOn({"-u", "270", "-u", "315"}, path), 1,
                    unrecognised("315") + usageText()));
    EXPECT_EQ(readFile(path), before);
}

/* -sf steps past its file name twice, likewise.
 * See issue #1329. */
TEST(TiffsetOrder, ArgumentAfterSetFromFileIsSkipped)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string text = files.text("text.txt", "from a file");
    const std::string before = readFile(path);
    EXPECT_TRUE(ran(runOn({"-sf", "270", text, "-s", "315", "me"}, path), 1,
                    unrecognised("315") + usageText()));
    EXPECT_EQ(readFile(path), before);
    EXPECT_TRUE(ran(runOn({"-sf", "270", text, "junk"}, path), 0));
    EXPECT_EQ(description(path), "from a file");
}

TEST(TiffsetOrder, FailureAfterAChangeWritesNothing)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    EXPECT_TRUE(ran(runOn({"-s", "270", "x", "-s", "NoSuchTag", "y"}, path), 1,
                    "Field name \"NoSuchTag\" is not recognised.\n"));
    EXPECT_EQ(readFile(path), before);
}

/* --------------------------- -d and -sd --------------------------------- */

TEST(TiffsetDirectories, SelectByNumber)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 2));
    EXPECT_TRUE(ran(runOn({"-d", "1", "-s", "270", "second"}, path), 0));
    EXPECT_TRUE(ran(runOn({"-d", "0", "-s", "270", "first"}, path), 0));
    EXPECT_EQ(description(path, 0), "first");
    EXPECT_EQ(description(path, 1), "second");
}

TEST(TiffsetDirectories, BadNumberFails)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 2));
    const std::string before = readFile(path);
    for (const char *number : {"-1", "1x", "0x1", "", "4294967296"})
    {
        EXPECT_TRUE(
            ran(runOn({"-d", number, "-s", "270", "x"}, path), 1,
                std::string("Failed to set directory=") + number + "\n"))
            << number;
    }
    /* Past the last directory, the library reports first. */
    EXPECT_TRUE(endsWith(runOn({"-d", "2", "-s", "270", "x"}, path), 1,
                         "Failed to set directory=2\n"));
    EXPECT_EQ(readFile(path), before);
}

/* The changes to a directory are dropped when -d or -sd selects one, even
 * the directory which holds them.
 * See issue #1329. */
TEST(TiffsetDirectories, ChangesBeforeSelectingAreLost)
{
    Files files;
    const std::string path = files.name("a.tif");
    for (const std::string option : {"-d", "-sd"})
    {
        for (const tdir_t directory : {1, 0})
        {
            SCOPED_TRACE(option + " " + std::to_string(directory));
            ASSERT_NO_FATAL_FAILURE(writeImage(path, 2));
            std::string where = std::to_string(directory);
            if (option == "-sd")
            {
                const TiffPtr tif = openRead(path);
                ASSERT_NE(tif, nullptr);
                ASSERT_EQ(TIFFSetDirectory(tif.get(), directory), 1);
                where = std::to_string(TIFFCurrentDirOffset(tif.get()));
            }
            EXPECT_TRUE(ran(
                runOn({"-s", "270", "lost", option, where, "-s", "315", "kept"},
                      path),
                0));
            EXPECT_EQ(description(path, 0), "<none>");
            EXPECT_EQ(description(path, 1), "<none>");
            EXPECT_EQ(ascii(path, TIFFTAG_ARTIST, directory), "kept");
        }
    }
}

/* -d is followed by the other options in the same pass of the loop; where
 * no option which the pass knows follows it, the next argument, the file
 * name included, is reported as unrecognised.
 * See issue #1329. */
TEST(TiffsetDirectories, SelectingWithoutASettingIsAnError)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 2));
    const std::string before = readFile(path);
    const std::string offset = std::to_string(firstOffset(path));
    EXPECT_TRUE(
        ran(runOn({"-d", "1"}, path), 1, unrecognised(path) + usageText()));
    EXPECT_TRUE(
        ran(runOn({"-sd", offset}, path), 1, unrecognised(path) + usageText()));
    EXPECT_TRUE(ran(runOn({"-d", "0", "-d", "1", "-s", "270", "x"}, path), 1,
                    unrecognised("-d") + usageText()));
    EXPECT_TRUE(ran(runOn({"-sd", offset, "-d", "1", "-s", "270", "x"}, path),
                    1, unrecognised("-d") + usageText()));
    EXPECT_EQ(readFile(path), before);
}

TEST(TiffsetDirectories, SelectByOffset)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 2));
    uint64_t second = 0;
    {
        const TiffPtr tif = openRead(path);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFSetDirectory(tif.get(), 1), 1);
        second = TIFFCurrentDirOffset(tif.get());
    }
    EXPECT_TRUE(ran(
        runOn({"-sd", std::to_string(second), "-s", "270", "there"}, path), 0));
    EXPECT_EQ(description(path, 0), "<none>");
    EXPECT_EQ(description(path, 1), "there");
}

/* -sd after -d is read in the same pass, and replaces the selection. */
TEST(TiffsetDirectories, OffsetAfterNumber)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path, 2));
    const std::string first = std::to_string(firstOffset(path));
    EXPECT_TRUE(
        ran(runOn({"-d", "1", "-sd", first, "-s", "270", "x"}, path), 0));
    EXPECT_EQ(description(path, 0), "x");
    EXPECT_EQ(description(path, 1), "<none>");
}

TEST(TiffsetDirectories, BadOffsetFails)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    for (const char *offset : {"x", "", "0x8", "18446744073709551616"})
    {
        EXPECT_TRUE(
            ran(runOn({"-sd", offset, "-s", "270", "y"}, path), 1,
                std::string("Failed to set sub directory=") + offset + "\n"))
            << offset;
    }
    /* Past the end of the file, the library reports first. */
    EXPECT_TRUE(endsWith(runOn({"-sd", "1000000", "-s", "270", "y"}, path), 1,
                         "Failed to set sub directory=1000000\n"));
    EXPECT_EQ(readFile(path), before);
}

/* A SubIFD can be selected, but the changes to it cannot be written.
 * See issue #1329. */
TEST(TiffsetDirectories, SubIfdCannotBeRewritten)
{
    Files files;
    const std::string path = files.name("a.tif");
    {
        TiffPtr tif(TIFFOpen(path.c_str(), "w"));
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(writeDirectory(tif.get()));
        uint64_t offsets[1] = {0};
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SUBIFD, 1, offsets), 1);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
        ASSERT_NO_FATAL_FAILURE(writeDirectory(tif.get()));
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
    uint64_t sub = 0;
    {
        const TiffPtr tif = openRead(path);
        ASSERT_NE(tif, nullptr);
        uint16_t count = 0;
        const uint64_t *offsets = nullptr;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_SUBIFD, &count, &offsets), 1);
        ASSERT_EQ(count, 1);
        sub = offsets[0];
    }
    const std::string before = readFile(path);
    EXPECT_TRUE(ran(runOn({"-sd", std::to_string(sub), "-s", "270", "x"}, path),
                    1, "TIFFRewriteDirectory: Error IFD loop detected.\n"));
    EXPECT_EQ(readFile(path), before);
}
