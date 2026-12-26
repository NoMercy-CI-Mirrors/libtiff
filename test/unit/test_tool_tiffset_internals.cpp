/*
 * In-process tests of the tiffset modules (tools/tiffset/), linked against
 * the tool_tiffset library.  This file checks the reset of the tool's
 * variables, and tests options.c, alloc.c and field.c; value.c and curve.c
 * are tested in test_tool_tiffset_internals_<module>.cpp.  The command-line
 * behaviour is tested by test_tool_tiffset*.cpp, which run the program.
 *
 * main() is not in the library: its option loop, the storing of the values
 * of every tag but the curves and the rewriting of the directory are tested
 * only by running the program.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffset_internals.h"
#include "tool_state_scan.h"

using tiffsetinternals::capture;
using tiffsetinternals::FakeField;
using tiffsetinternals::Output;
using tiffsetinternals::TiffsetImage;
using tiffsetinternals::TiffsetState;
using toolstate::definedVariable;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

/* Each variable as it was when the program started: constant-initialised
 * variables have their values before any dynamic initialisation. */
struct Snapshot
{
#define TIFFSET_MEMBER(name, value) decltype(name) member_##name = name;
    TIFFSET_STATE(TIFFSET_MEMBER)
#undef TIFFSET_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFFSET_NAME(name, value) #name,
        TIFFSET_STATE(TIFFSET_NAME)
#undef TIFFSET_NAME
    };
}

TEST(TiffsetInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFFSET_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFFSET_STATE(TIFFSET_CHECK)
#undef TIFFSET_CHECK
}

/* A variable added to the tool must be added to TIFFSET_STATE, or it would
 * carry over from one test to the next. */
TEST(TiffsetInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFFSET_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffset.h"))
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    std::set<std::string> found;
    /* Every module of the library: all the C files but main.c. */
    std::vector<std::filesystem::path> modules;
    for (const auto &entry : std::filesystem::directory_iterator(dir))
    {
        const std::filesystem::path &path = entry.path();
        if (path.extension() == ".c" && path.filename() != "main.c")
        {
            modules.push_back(path);
        }
    }
    ASSERT_FALSE(modules.empty()) << dir;
    for (const std::filesystem::path &module : modules)
    {
        std::ifstream source(module);
        ASSERT_TRUE(source) << module;
        std::string line;
        while (std::getline(source, line))
        {
            const std::string name = definedVariable(line);
            if (!name.empty())
            {
                found.insert(name);
            }
        }
    }
    EXPECT_EQ(found, listedVariables());
}

/* Every variable which the header declares is in the list too. */
TEST(TiffsetInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFFSET_SOURCE_DIR;
    std::ifstream header(dir + "/tiffset.h");
    if (!header)
    {
        GTEST_SKIP() << "the sources are not at " << dir;
    }
    std::set<std::string> declared;
    std::string line;
    while (std::getline(header, line))
    {
        const size_t at = line.find("extern ");
        if (at == std::string::npos || line.find(';') == std::string::npos)
        {
            continue;
        }
        const std::string name =
            definedVariable(line.substr(at + std::string("extern ").size()));
        ASSERT_FALSE(name.empty()) << line;
        declared.insert(name);
    }
    EXPECT_EQ(declared, listedVariables());
}

/* -------------------------------------------------------------------- */
/* options.c                                                             */

using TiffsetInternalsOptions = TiffsetState;

TEST_F(TiffsetInternalsOptions, OnlyTheTwoHelpOptionsAskForHelp)
{
    EXPECT_NE(tiffset_IsHelpOption("-h"), 0);
    EXPECT_NE(tiffset_IsHelpOption("--help"), 0);
    for (const char *other : {"", "-", "h", "-H", "-help", "--h", "-hx",
                              "--help=", "--Help", " -h", "-h "})
    {
        EXPECT_EQ(tiffset_IsHelpOption(other), 0) << '"' << other << '"';
    }
}

/* The usage text itself is compared by the command-line tests. */
#ifdef GTEST_HAS_DEATH_TEST

using TiffsetInternalsDeathTest = TiffsetState;

TEST_F(TiffsetInternalsDeathTest, UsageExitsWithTheStatusGiven)
{
    for (const int status : {EXIT_FAILURE, 3})
    {
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                tiffset_usage(status);
            },
            ::testing::ExitedWithCode(status), "calling\nLIBTIFF, Version ");
    }
}

#endif /* GTEST_HAS_DEATH_TEST */

/* -------------------------------------------------------------------- */
/* alloc.c                                                               */

using TiffsetInternalsAlloc = TiffsetState;

std::string refused(long long size, long long limit)
{
    return "MemoryLimitError: allocation of " + std::to_string(size) +
           " bytes is forbidden. Limit is " + std::to_string(limit) +
           ".\n                  use -m option to change limit.\n";
}

/* What tiffset_limitMalloc(@p size) wrote, and whether it gave a block of
 * that size, which is written to and freed. */
Output allocate(tmsize_t size, bool &given)
{
    return capture(
        [size, &given]
        {
            void *block = tiffset_limitMalloc(size);
            given = block != nullptr;
            if (block != nullptr)
            {
                std::memset(block, 0xA5, static_cast<size_t>(size));
                _TIFFfree(block);
            }
        });
}

TEST_F(TiffsetInternalsAlloc, TheLimitItselfIsAllowed)
{
    tiffset_maxMalloc = 100;
    bool given = false;
    const Output output = allocate(100, given);
    EXPECT_TRUE(given);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "");
}

TEST_F(TiffsetInternalsAlloc, MoreThanTheLimitIsRefused)
{
    tiffset_maxMalloc = 100;
    bool given = true;
    const Output output = allocate(101, given);
    EXPECT_FALSE(given);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, refused(101, 100));
}

TEST_F(TiffsetInternalsAlloc, TheStartUpLimitIs256MiB)
{
    constexpr tmsize_t limit = 256 * 1024 * 1024;
    bool given = true;
    const Output output = allocate(limit + 1, given);
    EXPECT_FALSE(given);
    EXPECT_EQ(output.err, refused(limit + 1, limit));
}

TEST_F(TiffsetInternalsAlloc, ZeroDisablesTheLimit)
{
    tiffset_maxMalloc = 0;
    bool given = false;
    const Output output = allocate(4096, given);
    EXPECT_TRUE(given);
    EXPECT_EQ(output.err, "");
}

TEST_F(TiffsetInternalsAlloc, ANegativeSizeIsRefusedWithAndWithoutALimit)
{
    for (const tmsize_t limit : {tmsize_t{100}, tmsize_t{0}})
    {
        tiffset_maxMalloc = limit;
        bool given = true;
        const Output output = allocate(-1, given);
        EXPECT_FALSE(given);
        EXPECT_EQ(output.err, refused(-1, limit));
    }
}

/* _TIFFmalloc() gives no block of no bytes, and the tool says nothing. */
TEST_F(TiffsetInternalsAlloc, NoBytesGivesNoBlock)
{
    bool given = true;
    const Output output = allocate(0, given);
    EXPECT_FALSE(given);
    EXPECT_EQ(output.err, "");
}

/* -------------------------------------------------------------------- */
/* field.c                                                               */

using TiffsetInternalsField = TiffsetImage;

std::string notRecognised(const std::string &name)
{
    return "Field name \"" + name + "\" is not recognised.\n";
}

TEST_F(TiffsetInternalsField, ATagIsFoundByNameAndByNumber)
{
    const TIFFField *description = field(TIFFTAG_IMAGEDESCRIPTION);
    ASSERT_NE(description, nullptr);
    for (const char *name : {"ImageDescription", "270"})
    {
        const TIFFField *found = nullptr;
        const Output output =
            capture([this, name, &found]
                    { found = tiffset_GetField(tif_.get(), name); });
        EXPECT_EQ(found, description) << name;
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, "");
    }
}

/* A number which is not a tag from 1 to 2**32-1 in decimal is looked up as
 * a name, which no field has. */
TEST_F(TiffsetInternalsField, AnUnknownNameOrNumberIsReported)
{
    for (const char *name : {"NoSuchTag", "imagedescription", "65000", "0",
                             "-270", "0x10E", "270x", "4294967296", ""})
    {
        const TIFFField *found = field(TIFFTAG_IMAGEWIDTH);
        const Output output =
            capture([this, name, &found]
                    { found = tiffset_GetField(tif_.get(), name); });
        EXPECT_EQ(found, nullptr) << name;
        EXPECT_EQ(output.out, "");
        EXPECT_EQ(output.err, notRecognised(name));
    }
}

/* Each set/get type, for each kind of count: only a variable count which is
 * not passed, of an integer type or a double, takes a single value. */
TEST_F(TiffsetInternalsField, TheSingleValueRuleForEveryKindOfField)
{
    const std::set<TIFFSetGetFieldType> single = {
        TIFF_SETGET_UINT8,  TIFF_SETGET_SINT8,  TIFF_SETGET_UINT16,
        TIFF_SETGET_SINT16, TIFF_SETGET_UINT32, TIFF_SETGET_SINT32,
        TIFF_SETGET_UINT64, TIFF_SETGET_SINT64, TIFF_SETGET_DOUBLE};
    for (int i = TIFF_SETGET_UNDEFINED; i <= TIFF_SETGET_OTHER; i++)
    {
        const auto type = static_cast<TIFFSetGetFieldType>(i);
        for (const int count : {1, 2, TIFF_VARIABLE, TIFF_VARIABLE2, TIFF_SPP})
        {
            for (const unsigned char passed : {0, 1})
            {
                const FakeField fake(TIFF_LONG, type, static_cast<short>(count),
                                     passed);
                const bool expected = count == TIFF_VARIABLE && !passed &&
                                      single.count(type) != 0;
                EXPECT_EQ(tiffset_IsSingleValueField(fake.get()) != 0, expected)
                    << "set/get type " << i << ", count " << count
                    << ", passed " << int{passed};
            }
        }
    }
}

TEST_F(TiffsetInternalsField, TheSingleValueRuleForTagsOfLibtiff)
{
    for (const uint32_t tag :
         {TIFFTAG_SAMPLEFORMAT, TIFFTAG_MINSAMPLEVALUE, TIFFTAG_MAXSAMPLEVALUE,
          TIFFTAG_DATATYPE, TIFFTAG_SMINSAMPLEVALUE, TIFFTAG_SMAXSAMPLEVALUE})
    {
        ASSERT_NE(field(tag), nullptr) << tag;
        EXPECT_NE(tiffset_IsSingleValueField(field(tag)), 0) << tag;
    }
    for (const uint32_t tag :
         {TIFFTAG_IMAGEWIDTH, TIFFTAG_PAGENUMBER, TIFFTAG_EXTRASAMPLES,
          TIFFTAG_IMAGEDESCRIPTION, TIFFTAG_XMLPACKET, TIFFTAG_COLORMAP,
          TIFFTAG_XRESOLUTION})
    {
        ASSERT_NE(field(tag), nullptr) << tag;
        EXPECT_EQ(tiffset_IsSingleValueField(field(tag)), 0) << tag;
    }
}

} // namespace
