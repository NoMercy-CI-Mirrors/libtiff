// Unit tests for the functions shared by the command-line tools
// (tools/tiff_tools.c): number parsing, which replaces atoi(), atol() and
// atof(), opening the output, and whether a failed run may remove it.

#include "tiff_tools.h"
#include <gtest/gtest.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <system_error>

/* ---- TIFFToolsParseInt64 ---------------------------------------------- */

TEST(ToolsParseInt64, AcceptsDecimal)
{
    int64_t v = 0;
    EXPECT_EQ(TIFFToolsParseInt64("42", nullptr, 0, 100, &v), 1);
    EXPECT_EQ(v, 42);
    EXPECT_EQ(TIFFToolsParseInt64("-7", nullptr, -10, 10, &v), 1);
    EXPECT_EQ(v, -7);
    EXPECT_EQ(TIFFToolsParseInt64("+7", nullptr, -10, 10, &v), 1);
    EXPECT_EQ(v, 7);
}

TEST(ToolsParseInt64, AcceptsSurroundingWhiteSpace)
{
    int64_t v = 0;
    EXPECT_EQ(TIFFToolsParseInt64("  12\t", nullptr, 0, 100, &v), 1);
    EXPECT_EQ(v, 12);
}

TEST(ToolsParseInt64, IsDecimalNotOctalOrHex)
{
    // atoi() is decimal, so a leading zero is not octal.
    int64_t v = 0;
    EXPECT_EQ(TIFFToolsParseInt64("010", nullptr, 0, 100, &v), 1);
    EXPECT_EQ(v, 10);
    EXPECT_EQ(TIFFToolsParseInt64("0x10", nullptr, 0, 100, &v), 0);
}

TEST(ToolsParseInt64, RejectsMissingNumber)
{
    int64_t v = 5;
    EXPECT_EQ(TIFFToolsParseInt64("", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("   ", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("-", nullptr, -10, 100, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("abc", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64(".5", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(v, 5);
}

TEST(ToolsParseInt64, RejectsTrailingCharacters)
{
    int64_t v = 5;
    EXPECT_EQ(TIFFToolsParseInt64("16x", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("1.5", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("1 2", nullptr, 0, 100, &v), 0);
    EXPECT_EQ(v, 5);
}

TEST(ToolsParseInt64, RangeIsInclusive)
{
    int64_t v = 0;
    EXPECT_EQ(TIFFToolsParseInt64("1", nullptr, 1, 3, &v), 1);
    EXPECT_EQ(TIFFToolsParseInt64("3", nullptr, 1, 3, &v), 1);
    EXPECT_EQ(TIFFToolsParseInt64("0", nullptr, 1, 3, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("4", nullptr, 1, 3, &v), 0);
}

TEST(ToolsParseInt64, RejectsOverflow)
{
    int64_t v = 5;
    const int64_t lo = std::numeric_limits<int64_t>::min();
    const int64_t hi = std::numeric_limits<int64_t>::max();
    EXPECT_EQ(TIFFToolsParseInt64("9223372036854775807", nullptr, lo, hi, &v),
              1);
    EXPECT_EQ(v, hi);
    EXPECT_EQ(TIFFToolsParseInt64("9223372036854775808", nullptr, lo, hi, &v),
              0);
    EXPECT_EQ(TIFFToolsParseInt64("-9223372036854775809", nullptr, lo, hi, &v),
              0);
    EXPECT_EQ(v, hi);
}

TEST(ToolsParseInt64, EndPointerStopsAfterNumber)
{
    const char *str = "90:r";
    const char *end = nullptr;
    int64_t v = 0;
    EXPECT_EQ(TIFFToolsParseInt64(str, &end, 0, 100, &v), 1);
    EXPECT_EQ(v, 90);
    EXPECT_EQ(end, str + 2);
}

TEST(ToolsParseInt64, EndPointerUnchangedOnFailure)
{
    const char *str = "x";
    const char *end = str;
    int64_t v = 5;
    EXPECT_EQ(TIFFToolsParseInt64(str, &end, 0, 100, &v), 0);
    EXPECT_EQ(end, str);
    EXPECT_EQ(TIFFToolsParseInt64("200:x", &end, 0, 100, &v), 0);
    EXPECT_EQ(end, str);
    EXPECT_EQ(v, 5);
}

TEST(ToolsParseInt64, RejectsNullArguments)
{
    int64_t v = 0;
    EXPECT_EQ(TIFFToolsParseInt64(nullptr, nullptr, 0, 1, &v), 0);
    EXPECT_EQ(TIFFToolsParseInt64("1", nullptr, 0, 1, nullptr), 0);
}

/* ---- TIFFToolsParseUInt64 --------------------------------------------- */

TEST(ToolsParseUInt64, AcceptsFullRange)
{
    uint64_t v = 0;
    const uint64_t hi = std::numeric_limits<uint64_t>::max();
    EXPECT_EQ(TIFFToolsParseUInt64("18446744073709551615", nullptr, 0, hi, &v),
              1);
    EXPECT_EQ(v, hi);
    EXPECT_EQ(TIFFToolsParseUInt64("+3", nullptr, 0, hi, &v), 1);
    EXPECT_EQ(v, 3u);
}

TEST(ToolsParseUInt64, RejectsNegativeAndOverflow)
{
    // strtoull() would negate "-1" to the largest value.
    uint64_t v = 5;
    const uint64_t hi = std::numeric_limits<uint64_t>::max();
    EXPECT_EQ(TIFFToolsParseUInt64("-1", nullptr, 0, hi, &v), 0);
    EXPECT_EQ(TIFFToolsParseUInt64(" -1", nullptr, 0, hi, &v), 0);
    EXPECT_EQ(TIFFToolsParseUInt64("18446744073709551616", nullptr, 0, hi, &v),
              0);
    EXPECT_EQ(TIFFToolsParseUInt64("7", nullptr, 8, hi, &v), 0);
    EXPECT_EQ(v, 5u);
}

/* ---- Narrower integer types ------------------------------------------- */

TEST(ToolsParseNarrow, Int)
{
    int v = 0;
    EXPECT_EQ(TIFFToolsParseInt("-3", nullptr, -5, 5, &v), 1);
    EXPECT_EQ(v, -3);
    // atoi() would overflow, which is undefined.
    EXPECT_EQ(TIFFToolsParseInt("2147483648", nullptr,
                                std::numeric_limits<int>::min(),
                                std::numeric_limits<int>::max(), &v),
              0);
    EXPECT_EQ(TIFFToolsParseInt("1", nullptr, 0, 1, nullptr), 0);
}

TEST(ToolsParseNarrow, UInt16)
{
    uint16_t v = 0;
    EXPECT_EQ(TIFFToolsParseUInt16("65535", nullptr, 0, 65535, &v), 1);
    EXPECT_EQ(v, 65535);
    // (uint16_t)atoi() would wrap these.
    EXPECT_EQ(TIFFToolsParseUInt16("65536", nullptr, 0, 65535, &v), 0);
    EXPECT_EQ(TIFFToolsParseUInt16("-1", nullptr, 0, 65535, &v), 0);
    EXPECT_EQ(v, 65535);
    EXPECT_EQ(TIFFToolsParseUInt16("1", nullptr, 0, 1, nullptr), 0);
}

TEST(ToolsParseNarrow, UInt32)
{
    uint32_t v = 0;
    const uint32_t hi = std::numeric_limits<uint32_t>::max();
    EXPECT_EQ(TIFFToolsParseUInt32("4294967295", nullptr, 0, hi, &v), 1);
    EXPECT_EQ(v, hi);
    EXPECT_EQ(TIFFToolsParseUInt32("4294967296", nullptr, 0, hi, &v), 0);
    EXPECT_EQ(TIFFToolsParseUInt32("-1", nullptr, 0, hi, &v), 0);
    EXPECT_EQ(v, hi);
    EXPECT_EQ(TIFFToolsParseUInt32("1", nullptr, 0, 1, nullptr), 0);
}

/* ---- TIFFToolsParseDouble and TIFFToolsParseFloat --------------------- */

TEST(ToolsParseDouble, AcceptsDecimalAndExponent)
{
    double v = 0;
    EXPECT_EQ(TIFFToolsParseDouble("2.5", nullptr, 0, 10, &v), 1);
    EXPECT_DOUBLE_EQ(v, 2.5);
    EXPECT_EQ(TIFFToolsParseDouble("-.5", nullptr, -1, 1, &v), 1);
    EXPECT_DOUBLE_EQ(v, -0.5);
    EXPECT_EQ(TIFFToolsParseDouble(" 1e2 ", nullptr, 0, 1000, &v), 1);
    EXPECT_DOUBLE_EQ(v, 100.0);
}

TEST(ToolsParseDouble, RejectsNonFiniteAndOverflow)
{
    double v = 5;
    const double hi = std::numeric_limits<double>::max();
    EXPECT_EQ(TIFFToolsParseDouble("inf", nullptr, -hi, hi, &v), 0);
    EXPECT_EQ(TIFFToolsParseDouble("nan", nullptr, -hi, hi, &v), 0);
    EXPECT_EQ(TIFFToolsParseDouble("1e999", nullptr, -hi, hi, &v), 0);
    EXPECT_EQ(TIFFToolsParseDouble("-1e999", nullptr, -hi, hi, &v), 0);
    EXPECT_DOUBLE_EQ(v, 5.0);
}

TEST(ToolsParseDouble, RejectsMissingNumberAndTrailingCharacters)
{
    double v = 5;
    EXPECT_EQ(TIFFToolsParseDouble("", nullptr, 0, 10, &v), 0);
    EXPECT_EQ(TIFFToolsParseDouble(".", nullptr, 0, 10, &v), 0);
    EXPECT_EQ(TIFFToolsParseDouble("2.5in", nullptr, 0, 10, &v), 0);
    EXPECT_EQ(TIFFToolsParseDouble("11", nullptr, 0, 10, &v), 0);
    EXPECT_DOUBLE_EQ(v, 5.0);
}

TEST(ToolsParseDouble, EndPointerStopsAfterNumber)
{
    const char *str = "8.5x11";
    const char *end = nullptr;
    double v = 0;
    EXPECT_EQ(TIFFToolsParseDouble(str, &end, 0, 100, &v), 1);
    EXPECT_DOUBLE_EQ(v, 8.5);
    EXPECT_EQ(end, str + 3);
}

TEST(ToolsParseDouble, Float)
{
    float v = 0;
    EXPECT_EQ(TIFFToolsParseFloat("0.25", nullptr, 0, 1, &v), 1);
    EXPECT_FLOAT_EQ(v, 0.25f);
    EXPECT_EQ(TIFFToolsParseFloat("2", nullptr, 0, 1, &v), 0);
    EXPECT_FLOAT_EQ(v, 0.25f);
    EXPECT_EQ(TIFFToolsParseFloat("1", nullptr, 0, 1, nullptr), 0);
}

/* ---- Suboptions ------------------------------------------------------ */

TEST(ToolsParseSubopt, EndsAtColonOrEnd)
{
    int q = 0;
    EXPECT_EQ(TIFFToolsParseSuboptInt("90:r", 0, 100, &q), 1);
    EXPECT_EQ(q, 90);
    EXPECT_EQ(TIFFToolsParseSuboptInt("75", 0, 100, &q), 1);
    EXPECT_EQ(q, 75);
    uint16_t p = 0;
    EXPECT_EQ(TIFFToolsParseSuboptUInt16("2", 0, 3, &p), 1);
    EXPECT_EQ(p, 2);
    double d = 0;
    EXPECT_EQ(TIFFToolsParseSuboptDouble("0.5:x", 0, 1, &d), 1);
    EXPECT_DOUBLE_EQ(d, 0.5);
}

TEST(ToolsParseSubopt, RejectsOtherFollowingCharacters)
{
    int q = 7;
    EXPECT_EQ(TIFFToolsParseSuboptInt("9o", 0, 100, &q), 0);
    EXPECT_EQ(TIFFToolsParseSuboptInt("90 :r", 0, 100, &q), 0);
    EXPECT_EQ(TIFFToolsParseSuboptInt("", 0, 100, &q), 0);
    EXPECT_EQ(TIFFToolsParseSuboptInt("101", 0, 100, &q), 0);
    EXPECT_EQ(q, 7);
    uint16_t p = 7;
    EXPECT_EQ(TIFFToolsParseSuboptUInt16("x2", 0, 3, &p), 0);
    EXPECT_EQ(TIFFToolsParseSuboptUInt16("4", 0, 3, &p), 0);
    EXPECT_EQ(p, 7);
    double d = 7;
    EXPECT_EQ(TIFFToolsParseSuboptDouble("0.5x", 0, 1, &d), 0);
    EXPECT_DOUBLE_EQ(d, 7.0);
    EXPECT_EQ(TIFFToolsParseSuboptInt("1", 0, 1, nullptr), 0);
    EXPECT_EQ(TIFFToolsParseSuboptUInt16("1", 0, 1, nullptr), 0);
    EXPECT_EQ(TIFFToolsParseSuboptDouble("1", 0, 1, nullptr), 0);
}

/* ---- TIFFToolsParseRowsPerStrip --------------------------------------- */

TEST(ToolsParseRowsPerStrip, AcceptsCountsAndMinusOne)
{
    uint32_t v = 0;
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("0", &v), 1);
    EXPECT_EQ(v, 0u);
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("16", &v), 1);
    EXPECT_EQ(v, 16u);
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("4294967295", &v), 1);
    EXPECT_EQ(v, 4294967295u);
    // -1 is documented as "the whole image in one strip".
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("-1", &v), 1);
    EXPECT_EQ(v, static_cast<uint32_t>(-1));
}

TEST(ToolsParseRowsPerStrip, RejectsOtherValues)
{
    uint32_t v = 7;
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("-2", &v), 0);
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("4294967296", &v), 0);
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("abc", &v), 0);
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("8:", &v), 0);
    EXPECT_EQ(v, 7u);
    EXPECT_EQ(TIFFToolsParseRowsPerStrip("8", nullptr), 0);
}

/* ---- TIFFToolsOutputRemovable ----------------------------------------- */

TEST(ToolsOutputRemovable, MissingFileIsRemovable)
{
    const char *const path = "tools_common_missing.tif";
    (void)std::remove(path);
    EXPECT_NE(TIFFToolsOutputRemovable(path, 0), 0);
    // The run creates the file, even when it was asked to append.
    EXPECT_NE(TIFFToolsOutputRemovable(path, 1), 0);
}

TEST(ToolsOutputRemovable, ExistingFileIsRemovableUnlessAppending)
{
    const char *const path = "tools_common_existing.tif";
    ASSERT_TRUE(std::ofstream(path).is_open());
    EXPECT_NE(TIFFToolsOutputRemovable(path, 0), 0);
    EXPECT_EQ(TIFFToolsOutputRemovable(path, 1), 0);
    EXPECT_EQ(std::remove(path), 0);
}

TEST(ToolsOutputRemovable, OtherPathsAreNotRemovable)
{
    // A directory stands for anything that is not a regular file.
    EXPECT_EQ(TIFFToolsOutputRemovable(".", 0), 0);
    // An operand missing from the command line.
    EXPECT_EQ(TIFFToolsOutputRemovable(nullptr, 0), 0);
}

/* ---- TIFFToolsOpenOutput ---------------------------------------------- */

namespace
{

namespace fs = std::filesystem;

/* An empty directory for the files of one test, removed when it ends. */
class ToolsOpenOutput : public testing::Test
{
  protected:
    ToolsOpenOutput()
        : dir_(std::string("tools_common_open_") +
               testing::UnitTest::GetInstance()->current_test_info()->name())
    {
        std::error_code ec;
        fs::remove_all(dir_, ec);
        fs::create_directory(dir_, ec);
    }

    ~ToolsOpenOutput() override
    {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    std::string path(const char *name) const { return (dir_ / name).string(); }

    static void writeText(const std::string &name, const std::string &text)
    {
        std::ofstream(name, std::ios::binary) << text;
    }

    static std::string readAll(const std::string &name)
    {
        std::ifstream in(name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    /* Add a directory with one row of one pixel to @p tif. */
    static bool writeImage(TIFF *tif)
    {
        unsigned char pixel = 0;
        return TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 1U) == 1 &&
               TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1U) == 1 &&
               TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
               TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK) ==
                   1 &&
               TIFFWriteScanline(tif, &pixel, 0, 0) == 1 &&
               TIFFWriteDirectory(tif) == 1;
    }

    static int directories(const std::string &name)
    {
        TIFF *tif = TIFFOpen(name.c_str(), "r");
        if (tif == nullptr)
        {
            return -1;
        }
        const int count = static_cast<int>(TIFFNumberOfDirectories(tif));
        TIFFClose(tif);
        return count;
    }

  private:
    fs::path dir_;
};

int countError(TIFF * /*tif*/, void *user_data, const char * /*module*/,
               const char * /*fmt*/, va_list /*ap*/)
{
    ++*static_cast<int *>(user_data);
    return 1;
}

} // namespace

TEST_F(ToolsOpenOutput, NewFileIsCreatedAndRemovable)
{
    for (const char *mode : {"w", "a"})
    {
        SCOPED_TRACE(mode);
        const std::string out = path(mode);
        int removable = 0;
        TIFF *tif = TIFFToolsOpenOutput(out.c_str(), mode, nullptr, &removable);
        ASSERT_NE(tif, nullptr);
        EXPECT_NE(removable, 0);
        EXPECT_TRUE(writeImage(tif));
        TIFFClose(tif);
        EXPECT_EQ(directories(out), 1);
    }
}

TEST_F(ToolsOpenOutput, ExistingFileIsTruncatedAndRemovable)
{
    const std::string out = path("out.tif");
    writeText(out, std::string(1000, 'x'));
    int removable = 0;
    TIFF *tif = TIFFToolsOpenOutput(out.c_str(), "w", nullptr, &removable);
    ASSERT_NE(tif, nullptr);
    EXPECT_NE(removable, 0);
    EXPECT_TRUE(writeImage(tif));
    TIFFClose(tif);
    EXPECT_EQ(directories(out), 1);
    EXPECT_LT(fs::file_size(out), 1000U);
}

TEST_F(ToolsOpenOutput, AppendingKeepsAnExistingFile)
{
    const std::string out = path("out.tif");
    for (int pages = 1; pages <= 2; ++pages)
    {
        int removable = -1;
        TIFF *tif = TIFFToolsOpenOutput(out.c_str(), "a", nullptr, &removable);
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(removable != 0, pages == 1);
        EXPECT_TRUE(writeImage(tif));
        TIFFClose(tif);
        EXPECT_EQ(directories(out), pages);
    }
}

TEST_F(ToolsOpenOutput, ModeFlagsAreUsed)
{
    const std::string out = path("out.tif");
    // The first run creates the file, and the second truncates it.
    for (const char *state : {"new", "existing"})
    {
        SCOPED_TRACE(state);
        int removable = 0;
        TIFF *tif = TIFFToolsOpenOutput(out.c_str(), "w8", nullptr, &removable);
        ASSERT_NE(tif, nullptr);
        EXPECT_NE(TIFFIsBigTIFF(tif), 0);
        TIFFClose(tif);
    }
}

/* A mode that libtiff refuses stands for any failure after the file has
 * been created.  Both ways of opening the file use the caller's options. */
TEST_F(ToolsOpenOutput, FailureRemovesOnlyAFileItCreated)
{
    int errors = 0;
    TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
    ASSERT_NE(opts, nullptr);
    TIFFOpenOptionsSetErrorHandlerExtR(opts, countError, &errors);

    int removable = 0;
    const std::string created = path("new.tif");
    EXPECT_EQ(TIFFToolsOpenOutput(created.c_str(), "z", opts, &removable),
              nullptr);
    EXPECT_FALSE(fs::exists(created));
    EXPECT_EQ(errors, 1);

    const std::string existing = path("existing.tif");
    writeText(existing, "contents");
    EXPECT_EQ(TIFFToolsOpenOutput(existing.c_str(), "z", opts, &removable),
              nullptr);
    EXPECT_EQ(readAll(existing), "contents");
    EXPECT_EQ(errors, 2);
    TIFFOpenOptionsFree(opts);
}

TEST_F(ToolsOpenOutput, UnusablePathsAreReported)
{
    int errors = 0;
    TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
    ASSERT_NE(opts, nullptr);
    TIFFOpenOptionsSetErrorHandlerExtR(opts, countError, &errors);
    int removable = 1;
    EXPECT_EQ(TIFFToolsOpenOutput(path("missing/out.tif").c_str(), "w", opts,
                                  &removable),
              nullptr);
    EXPECT_EQ(errors, 1);
    // A directory.
    EXPECT_EQ(TIFFToolsOpenOutput(".", "w", opts, &removable), nullptr);
    EXPECT_EQ(removable, 0);
    EXPECT_EQ(errors, 2);
    TIFFOpenOptionsFree(opts);

    removable = 1;
    EXPECT_EQ(TIFFToolsOpenOutput(nullptr, "w", nullptr, &removable), nullptr);
    EXPECT_EQ(removable, 0);
}

TEST_F(ToolsOpenOutput, SymbolicLinkIsFollowedButNotRemovable)
{
    const std::string link = path("link.tif");
    const std::string target = path("target.tif");
    std::error_code ec;
    fs::create_symlink("target.tif", link, ec);
    if (ec)
    {
        GTEST_SKIP() << "cannot create a symbolic link: " << ec.message();
    }
    // The first run creates the target, and the second truncates it.
    for (const char *state : {"dangling", "existing target"})
    {
        SCOPED_TRACE(state);
        EXPECT_EQ(TIFFToolsOutputRemovable(link.c_str(), 0), 0);
        int removable = 1;
        TIFF *tif = TIFFToolsOpenOutput(link.c_str(), "w", nullptr, &removable);
        ASSERT_NE(tif, nullptr);
        EXPECT_EQ(removable, 0);
        EXPECT_TRUE(writeImage(tif));
        TIFFClose(tif);
        EXPECT_TRUE(fs::is_symlink(link));
        EXPECT_EQ(directories(target), 1);
    }
}
