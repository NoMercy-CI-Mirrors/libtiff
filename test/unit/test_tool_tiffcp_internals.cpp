/*
 * In-process tests of the tiffcp modules (tools/tiffcp/), linked against the
 * tool_tiffcp library.  This file checks the reset of the tool's variables,
 * and tests options.c and alloc.c; the other modules are tested in
 * test_tool_tiffcp_internals_<module>.cpp.  The command-line behaviour is
 * tested by test_tool_tiffcp*.cpp, which run the program.
 *
 * main() is not in the library: its getopt loop, its per-input reset of the
 * options and its checks of -b are tested only by running the program.
 */

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcp_internals.h"

using tcptest::contains;
using tcptest::TiffcpState;

namespace
{

/* -------------------------------------------------------------------- */
/* The variables of the tool and their reset                             */

/* Each variable as it was when the program started: constant-initialised
 * variables have their values before any dynamic initialisation. */
struct Snapshot
{
#define TIFFCP_MEMBER(name, value) decltype(name) member_##name = name;
    TIFFCP_STATE(TIFFCP_MEMBER)
#undef TIFFCP_MEMBER
};

const Snapshot kAtStart;

std::set<std::string> listedVariables()
{
    return {
#define TIFFCP_NAME(name, value) #name,
        TIFFCP_STATE(TIFFCP_NAME)
#undef TIFFCP_NAME
    };
}

TEST(TiffcpInternalsState, ListedValuesAreTheStartUpValues)
{
#define TIFFCP_CHECK(name, value) EXPECT_EQ(kAtStart.member_##name, value);
    TIFFCP_STATE(TIFFCP_CHECK)
#undef TIFFCP_CHECK
}

/* The name of the variable which a line of a module defines, or "".  This
 * reads the layout clang-format gives the tool: a definition at the start of
 * a line, or an indented "static" one, on a single line.  It does not see a
 * definition which spans lines, one made by a macro, or a const table. */
std::string definedVariable(const std::string &line)
{
    const size_t first = line.find_first_not_of(' ');
    if (first == std::string::npos)
    {
        return {};
    }
    const std::string text = line.substr(first);
    if (first != 0 && text.compare(0, 7, "static ") != 0)
    {
        return {};
    }
    const size_t semicolon = text.find(';');
    if (semicolon == std::string::npos ||
        !std::isalpha(static_cast<unsigned char>(text[0])))
    {
        return {};
    }
    std::string left = text.substr(0, std::min(semicolon, text.find('=')));
    for (const char *skip : {"typedef ", "extern ", "return ", "goto ",
                             "static const ", "const struct"})
    {
        if (left.compare(0, std::string(skip).size(), skip) == 0)
        {
            return {};
        }
    }
    if (left.find('(') != std::string::npos ||
        left.find(' ') == std::string::npos)
    {
        return {};
    }
    while (!left.empty() &&
           (left.back() == ' ' || left.back() == ']' || left.back() == '['))
    {
        left.pop_back();
    }
    size_t begin = left.size();
    while (begin > 0 &&
           (std::isalnum(static_cast<unsigned char>(left[begin - 1])) ||
            left[begin - 1] == '_'))
    {
        begin--;
    }
    return left.substr(begin);
}

TEST(TiffcpInternalsState, TheScanSeesDefinitions)
{
    EXPECT_EQ(definedVariable("int tiffcp_x = -1;"), "tiffcp_x");
    EXPECT_EQ(definedVariable("static uint16_t orientation;"), "orientation");
    EXPECT_EQ(definedVariable("TIFF *tiffcp_bias = NULL; /* bias */"),
              "tiffcp_bias");
    EXPECT_EQ(definedVariable("uint32_t v = (uint32_t)-1;"), "v");
    EXPECT_EQ(definedVariable("    static int calls = 0;"), "calls");
    EXPECT_EQ(definedVariable("    int local = 0;"), "");
    EXPECT_EQ(definedVariable("static int cpExifTag(TIFF *, TIFF *);"), "");
    EXPECT_EQ(definedVariable("typedef void biasFn(void *image);"), "");
}

/* A variable added to the tool must be added to TIFFCP_STATE, or it would
 * carry over from one test to the next. */
TEST(TiffcpInternalsState, EveryVariableOfTheModulesIsReset)
{
    const std::string dir = TIFFTEST_TIFFCP_SOURCE_DIR;
    if (!std::ifstream(dir + "/tiffcp.h"))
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
    std::set<std::string> expected = listedVariables();
    /* Assigned before every use; see tiffcp_internals.h. */
    expected.insert("orientation");
    EXPECT_EQ(found, expected);
}

/* Every variable which the header declares is in the list too. */
TEST(TiffcpInternalsState, EveryDeclaredVariableIsReset)
{
    const std::string dir = TIFFTEST_TIFFCP_SOURCE_DIR;
    std::ifstream header(dir + "/tiffcp.h");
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
/* tiffcp_limitMalloc()                                                  */

using TiffcpInternalsAlloc = TiffcpState;

TEST_F(TiffcpInternalsAlloc, WithinTheLimit)
{
    tiffcp_maxMalloc = 1024;
    testing::internal::CaptureStderr();
    void *p = tiffcp_limitMalloc(1024);
    EXPECT_EQ(testing::internal::GetCapturedStderr(), "");
    ASSERT_NE(p, nullptr);
    std::memset(p, 0x5a, 1024);
    _TIFFfree(p);
}

TEST_F(TiffcpInternalsAlloc, OverTheLimit)
{
    tiffcp_maxMalloc = 1024;
    testing::internal::CaptureStderr();
    void *p = tiffcp_limitMalloc(1025);
    const std::string text = testing::internal::GetCapturedStderr();
    EXPECT_EQ(p, nullptr);
    EXPECT_EQ(text, "MemoryLimitError: allocation of 1025 bytes is forbidden. "
                    "Limit is 1024.\n                  use -m option to "
                    "change limit.\n");
}

TEST_F(TiffcpInternalsAlloc, ANegativeSizeIsRefusedWithOrWithoutALimit)
{
    for (const tmsize_t limit : {tmsize_t{1024}, tmsize_t{0}})
    {
        tiffcp_maxMalloc = limit;
        testing::internal::CaptureStderr();
        void *p = tiffcp_limitMalloc(-1);
        const std::string text = testing::internal::GetCapturedStderr();
        EXPECT_EQ(p, nullptr);
        EXPECT_TRUE(contains(text, "allocation of -1 bytes is forbidden"))
            << text;
    }
}

TEST_F(TiffcpInternalsAlloc, AZeroLimitAllowsAnySize)
{
    tiffcp_maxMalloc = 0;
    void *p = tiffcp_limitMalloc(tmsize_t{1} << 20);
    ASSERT_NE(p, nullptr);
    _TIFFfree(p);
}

/* -------------------------------------------------------------------- */
/* tiffcp_processCompressOptions()                                       */

using TiffcpInternalsOptions = TiffcpState;

int process(const std::string &text)
{
    std::string buffer = text;
    return tiffcp_processCompressOptions(buffer.data());
}

struct Scheme
{
    const char *text;
    uint16_t compression;
};

TEST_F(TiffcpInternalsOptions, EachSchemeSetsOnlyTheDefaultCompression)
{
    const Scheme schemes[] = {
        {"none", COMPRESSION_NONE},         {"packbits", COMPRESSION_PACKBITS},
        {"jpeg", COMPRESSION_JPEG},         {"jpeg2000", COMPRESSION_JP2000},
        {"jxl", COMPRESSION_JXL_DNG_1_7},   {"g3", COMPRESSION_CCITTFAX3},
        {"g4", COMPRESSION_CCITTFAX4},      {"lzw", COMPRESSION_LZW},
        {"zip", COMPRESSION_ADOBE_DEFLATE}, {"lerc", COMPRESSION_LERC},
        {"lzma", COMPRESSION_LZMA},         {"zstd", COMPRESSION_ZSTD},
        {"webp", COMPRESSION_WEBP},         {"jbig", COMPRESSION_JBIG},
        {"sgilog", COMPRESSION_SGILOG},
    };
    for (const Scheme &scheme : schemes)
    {
        SCOPED_TRACE(scheme.text);
        tcptest::resetState();
        EXPECT_EQ(process(scheme.text), 1);
        EXPECT_EQ(tiffcp_defcompression, scheme.compression);
        EXPECT_EQ(tiffcp_defpredictor, UINT16_MAX);
        EXPECT_EQ(tiffcp_defpreset, -1);
        EXPECT_EQ(tiffcp_subcodec, -1);
        EXPECT_EQ(tiffcp_defg3opts, UINT32_MAX);
        EXPECT_EQ(tiffcp_quality, 75);
        EXPECT_EQ(tiffcp_jpeg_photometric, PHOTOMETRIC_YCBCR);
        EXPECT_EQ(tiffcp_compression, 0);
    }
}

TEST_F(TiffcpInternalsOptions, UnknownSchemesAreRefused)
{
    for (const char *text :
         {"", "non", "none:1", "packbits:1", "g4:1", "gif", "lz", "Zip", "jpe"})
    {
        SCOPED_TRACE(text);
        EXPECT_EQ(process(text), 0);
        EXPECT_EQ(tiffcp_defcompression, UINT16_MAX);
    }
}

/* TODO(maintainer): cite the issue number once filed.  Most names are
 * matched as prefixes, so that misspelt ones are accepted. */
TEST_F(TiffcpInternalsOptions, MostNamesAreMatchedAsPrefixes)
{
    const Scheme schemes[] = {
        {"jpegXYZ", COMPRESSION_JPEG},
        /* Not "jpeg2000": it is JPEG, and the digits are ignored. */
        {"jpeg2000x", COMPRESSION_JPEG},
        {"jxlXYZ", COMPRESSION_JXL_DNG_1_7},
        {"g32", COMPRESSION_CCITTFAX3},
        {"lzwXYZ", COMPRESSION_LZW},
        {"zipper", COMPRESSION_ADOBE_DEFLATE},
        {"lerc2", COMPRESSION_LERC},
        {"lzmaXYZ", COMPRESSION_LZMA},
        {"zstdXYZ", COMPRESSION_ZSTD},
        {"webpXYZ", COMPRESSION_WEBP},
        {"jbig2", COMPRESSION_JBIG},
        {"sgilog24", COMPRESSION_SGILOG},
    };
    for (const Scheme &scheme : schemes)
    {
        SCOPED_TRACE(scheme.text);
        tcptest::resetState();
        EXPECT_EQ(process(scheme.text), 1);
        EXPECT_EQ(tiffcp_defcompression, scheme.compression);
    }
}

TEST_F(TiffcpInternalsOptions, JpegQualityAndRgb)
{
    ASSERT_EQ(process("jpeg:50"), 1);
    EXPECT_EQ(tiffcp_quality, 50);
    EXPECT_EQ(tiffcp_jpeg_photometric, PHOTOMETRIC_YCBCR);

    tcptest::resetState();
    ASSERT_EQ(process("jpeg:r:0"), 1);
    EXPECT_EQ(tiffcp_quality, 0);
    EXPECT_EQ(tiffcp_jpeg_photometric, PHOTOMETRIC_RGB);

    /* The last quality wins, anything after "r" is ignored, and the range
     * is not checked here. */
    tcptest::resetState();
    ASSERT_EQ(process("jpeg:10:rubbish:101"), 1);
    EXPECT_EQ(tiffcp_quality, 101);
    EXPECT_EQ(tiffcp_jpeg_photometric, PHOTOMETRIC_RGB);
}

/* A later -c does not undo what an earlier one set. */
TEST_F(TiffcpInternalsOptions, SubOptionsOutliveTheirScheme)
{
    ASSERT_EQ(process("jpeg:r:40"), 1);
    ASSERT_EQ(process("zip:2:p9:s0"), 1);
    ASSERT_EQ(process("lzma"), 1);
    ASSERT_EQ(process("jpeg"), 1);
    EXPECT_EQ(tiffcp_defcompression, COMPRESSION_JPEG);
    EXPECT_EQ(tiffcp_quality, 40);
    EXPECT_EQ(tiffcp_jpeg_photometric, PHOTOMETRIC_RGB);
    EXPECT_EQ(tiffcp_defpredictor, 2);
    EXPECT_EQ(tiffcp_defpreset, 9);
    EXPECT_EQ(tiffcp_subcodec, 0);
}

TEST_F(TiffcpInternalsOptions, ZipFamilySubOptions)
{
    for (const char *name : {"zip", "lzma", "zstd", "webp"})
    {
        SCOPED_TRACE(name);
        tcptest::resetState();
        ASSERT_EQ(process(std::string(name) + ":3:p-5:s7"), 1);
        EXPECT_EQ(tiffcp_defpredictor, 3);
        EXPECT_EQ(tiffcp_defpreset, -5);
        EXPECT_EQ(tiffcp_subcodec, 7);
    }
    tcptest::resetState();
    ASSERT_EQ(process("zip:65535:1:p0:p100"), 1);
    EXPECT_EQ(tiffcp_defpredictor, 1);
    EXPECT_EQ(tiffcp_defpreset, 100);
}

TEST_F(TiffcpInternalsOptions, LzwPredictor)
{
    ASSERT_EQ(process("lzw:2"), 1);
    EXPECT_EQ(tiffcp_defpredictor, 2);
    ASSERT_EQ(process("lzw:65535"), 1);
    EXPECT_EQ(tiffcp_defpredictor, 65535);
}

/* TODO(maintainer): cite the issue number once filed.  Only the first LZW
 * sub-option is read; the rest, valid or not, is silently ignored. */
TEST_F(TiffcpInternalsOptions, FurtherLzwSubOptionsAreIgnored)
{
    ASSERT_EQ(process("lzw:2:p9:rubbish"), 1);
    EXPECT_EQ(tiffcp_defpredictor, 2);
    EXPECT_EQ(tiffcp_defpreset, -1);
}

TEST_F(TiffcpInternalsOptions, LercSubOptions)
{
    ASSERT_EQ(process("lerc:0.5:s2:p12:v4"), 1);
    EXPECT_EQ(tiffcp_max_z_error, 0.5);
    EXPECT_EQ(tiffcp_subcodec, 2);
    EXPECT_EQ(tiffcp_defpreset, 12);
    EXPECT_EQ(tiffcp_lerc_version, 4);
    ASSERT_EQ(process("lerc:0:s-1:p-1:v0"), 1);
    EXPECT_EQ(tiffcp_max_z_error, 0.0);
    EXPECT_EQ(tiffcp_subcodec, -1);
    EXPECT_EQ(tiffcp_defpreset, -1);
    EXPECT_EQ(tiffcp_lerc_version, 0);
}

TEST_F(TiffcpInternalsOptions, Jpeg2000Targets)
{
    ASSERT_EQ(process("jpeg2000:p40.5"), 1);
    EXPECT_EQ(tiffcp_jpeg2000_psnr, 40.5);
    EXPECT_EQ(tiffcp_jpeg2000_ratio, 0.0);
    /* Each jpeg2000 option replaces both targets. */
    ASSERT_EQ(process("jpeg2000:r20"), 1);
    EXPECT_EQ(tiffcp_jpeg2000_psnr, 0.0);
    EXPECT_EQ(tiffcp_jpeg2000_ratio, 20.0);
    ASSERT_EQ(process("jpeg2000"), 1);
    EXPECT_EQ(tiffcp_jpeg2000_ratio, 0.0);
    /* The limits, and zero for none with the other target. */
    ASSERT_EQ(process("jpeg2000:p0.01:r0"), 1);
    EXPECT_EQ(tiffcp_jpeg2000_psnr, 0.01);
    ASSERT_EQ(process("jpeg2000:p1000"), 1);
    EXPECT_EQ(tiffcp_jpeg2000_psnr, 1000.0);
    ASSERT_EQ(process("jpeg2000:p0:r1e9"), 1);
    EXPECT_EQ(tiffcp_jpeg2000_ratio, 1e9);
}

TEST_F(TiffcpInternalsOptions, JxlSubOptions)
{
    ASSERT_EQ(process("jxl:e1:d0:a15"), 1);
    EXPECT_EQ(tiffcp_jxl_effort, 1);
    EXPECT_EQ(tiffcp_jxl_distance, 0.0);
    EXPECT_EQ(tiffcp_jxl_alpha_distance, 15.0);
    ASSERT_EQ(process("jxl:e9:d15:a0.5"), 1);
    EXPECT_EQ(tiffcp_jxl_effort, 9);
    EXPECT_EQ(tiffcp_jxl_distance, 15.0);
    EXPECT_EQ(tiffcp_jxl_alpha_distance, 0.5);
}

TEST_F(TiffcpInternalsOptions, Group3Options)
{
    ASSERT_EQ(process("g3:1d"), 1);
    EXPECT_EQ(tiffcp_defg3opts, 0u);
    ASSERT_EQ(process("g3:2d:fill"), 1);
    EXPECT_EQ(tiffcp_defg3opts,
              static_cast<uint32_t>(GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS));
    /* "1d" clears the two-dimensional bit alone, also from a later -c. */
    ASSERT_EQ(process("g3:1d"), 1);
    EXPECT_EQ(tiffcp_defg3opts, static_cast<uint32_t>(GROUP3OPT_FILLBITS));
    /* Without sub-options the earlier ones stay. */
    ASSERT_EQ(process("g3"), 1);
    EXPECT_EQ(tiffcp_defg3opts, static_cast<uint32_t>(GROUP3OPT_FILLBITS));
}

/* TODO(maintainer): cite the issue number once filed.  The Group 3
 * sub-options are matched as prefixes. */
TEST_F(TiffcpInternalsOptions, Group3SubOptionsAreMatchedAsPrefixes)
{
    ASSERT_EQ(process("g3:2dimensional:fillers"), 1);
    EXPECT_EQ(tiffcp_defg3opts,
              static_cast<uint32_t>(GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS));
}

#ifdef GTEST_HAS_DEATH_TEST

/* Run a -c argument which is to be refused: the marker shows that the exit
 * came from this call. */
void expectUsageExit(const std::string &text, const std::string &before)
{
    SCOPED_TRACE(text);
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            (void)process(text);
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\n" + before + "LIBTIFF, Version");
}

using TiffcpInternalsUsageDeathTest = TiffcpState;

TEST_F(TiffcpInternalsUsageDeathTest, MalformedSubOptions)
{
    for (const char *text :
         {"jpeg:",   "jpeg:x",    "jpeg:5x", "jpeg:-1", "jpeg:50:", "lzw:",
          "lzw:x",   "lzw:65536", "lzw:2x",  "zip:",    "zip:x",    "zip:65536",
          "zip:p",   "zip:px",    "zip:s",   "zip:s1x", "lzma:q",   "zstd:q",
          "webp:q",  "lerc:",     "lerc:-1", "lerc:1x", "lerc:s",   "lerc:p",
          "lerc:v",  "lerc:v-1",  "lerc:q",  "jxl:",    "jxl:e0",   "jxl:e10",
          "jxl:d-1", "jxl:d15.5", "jxl:a-1", "jxl:a16", "jxl:q",    "g3:",
          "g3:3d",   "g3:fil"})
    {
        expectUsageExit(text, "");
    }
}

TEST_F(TiffcpInternalsUsageDeathTest, Jpeg2000Limits)
{
    for (const char *text :
         {"jpeg2000:", "jpeg2000:q", "jpeg2000:p", "jpeg2000:p-1",
          "jpeg2000:p0.009", "jpeg2000:p1000.5", "jpeg2000:r", "jpeg2000:r-1",
          "jpeg2000:r0.5", "jpeg2000:r1", "jpeg2000:r2e9"})
    {
        expectUsageExit(text, "");
    }
    expectUsageExit("jpeg2000:p40:r20",
                    "tiffcp: JPEG 2000 PSNR and ratio targets cannot both be "
                    "set\n");
}

TEST_F(TiffcpInternalsUsageDeathTest, TheUsageTextExitsWithTheCodeGiven)
{
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffcp_usage(EXIT_FAILURE);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE), "calling\nLIBTIFF, Version");
    /* On success the text goes to standard output, so that nothing follows
     * the marker. */
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            tiffcp_usage(EXIT_SUCCESS);
        },
        ::testing::ExitedWithCode(EXIT_SUCCESS), "^calling\n$");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
