/*
 * Black-box tests of the tiff2ps command-line tool (tools/tiff2ps.c),
 * run as a child process through tool_runner.h.
 *
 * These tests replace the tiff2ps shell scripts and their CMake twins:
 *  - tiff2ps-PS1.sh / add_stdout_test(tiff2ps ps-1)  -> Tiff2PsGolden/ps1
 *  - tiff2ps-PS2.sh / ps-2                           -> Tiff2PsGolden/ps2
 *  - tiff2ps-PS3.sh / ps-3                           -> Tiff2PsGolden/ps3
 *  - tiff2ps-EPS1.sh / eps-1                         -> Tiff2PsGolden/eps1
 *
 * Each case captures the tool's stdout and compares it to the reference
 * PostScript in test/refs, with the same allowances the scripts' diff
 * made: the %%CreationDate: and %%Title: lines are ignored, and runs of
 * blanks compare equal to a single blank (diff -b).
 */

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_image_compare.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

using tifftest::imagePath;
using tifftest::refPath;
using tifftest::runTool;
using tifftest::ToolResult;

namespace
{

/* Split into lines, dropping the generated header lines the reference
 * cannot pin and collapsing every run of blanks to one space with
 * trailing blanks removed (the scripts' "diff -b"). */
std::vector<std::string> canonicalPsLines(const std::string &text)
{
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line))
    {
        if (line.rfind("%%CreationDate:", 0) == 0 ||
            line.rfind("%%Title:", 0) == 0)
        {
            continue;
        }
        std::string folded;
        bool blank = false;
        for (char c : line)
        {
            /* '\r' counts as a blank so a reference checked out with
             * CRLF line endings (git text=auto on Windows) compares
             * equal to the LF-normalised tool output. */
            if (c == ' ' || c == '\t' || c == '\r')
            {
                blank = true;
                continue;
            }
            if (blank && !folded.empty())
            {
                folded.push_back(' ');
            }
            blank = false;
            folded.push_back(c);
        }
        lines.push_back(std::move(folded));
    }
    return lines;
}

std::string slurpFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

struct PsCase
{
    const char *name;  /* test case name */
    const char *flags; /* space-separated tiff2ps options */
    const char *ref;   /* reference file under test/refs */
};

class Tiff2PsGolden : public testing::TestWithParam<PsCase>
{
};

TEST_P(Tiff2PsGolden, StdoutMatchesTheReference)
{
    const PsCase &param = GetParam();

    std::vector<std::string> args;
    std::istringstream flags(param.flags);
    std::string flag;
    while (flags >> flag)
    {
        args.push_back(flag);
    }
    args.push_back(imagePath("miniswhite-1c-1b.tiff"));

    ToolResult result = runTool("tiff2ps", args);
    ASSERT_EQ(result.exitCode, 0) << "tiff2ps failed; stderr:\n"
                                  << result.errors;

    const std::vector<std::string> expected =
        canonicalPsLines(slurpFile(refPath(param.ref)));
    const std::vector<std::string> actual = canonicalPsLines(result.output);
    ASSERT_FALSE(expected.empty()) << "reference missing: " << param.ref;

    const size_t common = std::min(expected.size(), actual.size());
    for (size_t i = 0; i < common; i++)
    {
        ASSERT_EQ(actual[i], expected[i])
            << "first difference at canonical line " << i + 1 << " of "
            << param.ref;
    }
    EXPECT_EQ(actual.size(), expected.size());
}

std::string psCaseName(const testing::TestParamInfo<PsCase> &info)
{
    return info.param.name;
}

INSTANTIATE_TEST_SUITE_P(
    Levels, Tiff2PsGolden,
    testing::Values(PsCase{"ps1", "-a -p -1", "o-tiff2ps-PS1.ps"},
                    PsCase{"ps2", "-a -p -2", "o-tiff2ps-PS2.ps"},
                    PsCase{"ps3", "-a -p -3", "o-tiff2ps-PS3.ps"},
                    PsCase{"eps1", "-e -1", "o-tiff2ps-EPS1.ps"}),
    psCaseName);

/* ----------------------- ASCII85 encoding (#1148) --------------------- */

/* The text after the first @p open and up to the following @p close. */
std::string between(const std::string &s, const std::string &open,
                    const std::string &close)
{
    const size_t start = s.find(open);
    if (start == std::string::npos)
    {
        return std::string();
    }
    const size_t begin = start + open.size();
    const size_t end = s.find(close, begin);
    if (end == std::string::npos)
    {
        return std::string();
    }
    return s.substr(begin, end - begin);
}

/* Decode an ASCII85 stream: whitespace is ignored, 'z' is four zero
 * bytes, and a final partial group is padded with 'u' and truncated. */
std::vector<uint8_t> decodeAscii85(const std::string &text)
{
    std::vector<uint8_t> bytes;
    std::string group;
    auto emit = [&](const std::string &g, size_t keep)
    {
        uint32_t word = 0;
        for (char c : g)
        {
            word = word * 85 + static_cast<uint32_t>(c - '!');
        }
        for (size_t b = 0; b < keep; b++)
        {
            bytes.push_back(static_cast<uint8_t>(word >> (24 - 8 * b)));
        }
    };
    for (char c : text)
    {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
        {
            continue;
        }
        if (c == 'z' && group.empty())
        {
            bytes.insert(bytes.end(), 4, 0);
            continue;
        }
        group.push_back(c);
        if (group.size() == 5)
        {
            emit(group, 4);
            group.clear();
        }
    }
    if (!group.empty())
    {
        const size_t keep = group.size() - 1;
        group.resize(5, 'u');
        emit(group, keep);
    }
    return bytes;
}

/* The colour map bytes tiff2ps emits: 16-bit entries are scaled as its
 * CVT() does when any entry is 256 or more, else taken as they are. */
std::vector<uint8_t> expectedColormapBytes(const std::string &path)
{
    std::vector<uint8_t> bytes;
    TIFF *tif = TIFFOpen(path.c_str(), "r");
    if (tif == nullptr)
    {
        return bytes;
    }
    uint16_t bps = 0;
    uint16_t *r = nullptr;
    uint16_t *g = nullptr;
    uint16_t *b = nullptr;
    if (TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bps) == 1 &&
        TIFFGetField(tif, TIFFTAG_COLORMAP, &r, &g, &b) == 1)
    {
        const int colours = 1 << bps;
        bool wide = false;
        for (int i = 0; i < colours && !wide; i++)
        {
            wide = r[i] >= 256 || g[i] >= 256 || b[i] >= 256;
        }
        auto cvt = [wide](uint16_t v) -> uint8_t
        { return static_cast<uint8_t>(wide ? (v * 255) / 65535 : v); };
        for (int i = 0; i < colours; i++)
        {
            bytes.push_back(cvt(r[i]));
            bytes.push_back(cvt(g[i]));
            bytes.push_back(cvt(b[i]));
        }
    }
    TIFFClose(tif);
    return bytes;
}

TEST(Tiff2PsAscii85, PaletteColormapRoundTrips)
{
    const std::string src = imagePath("palette-1c-8b.tiff");
    ToolResult r = runTool("tiff2ps", {"-2", src});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    const std::vector<uint8_t> got =
        decodeAscii85(between(r.output, "[ /Indexed /DeviceRGB 255\n<~", "~>"));
    ASSERT_EQ(got.size(), 768u);
    EXPECT_EQ(got, expectedColormapBytes(src));
}

/* --------------------- colour sample counts (#743) -------------------- */

/* Write one row of 8-bit contiguous RGB data with one associated-alpha
 * extra sample declared; @p spp counts all samples per pixel. */
bool writeRgbExtra(const std::string &path, uint16_t spp,
                   const std::vector<uint8_t> &pixels, uint32_t width)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return false;
    }
    const uint16_t extra[] = {EXTRASAMPLE_ASSOCALPHA};
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spp);
    TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, extra);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, 1);
    const bool ok =
        TIFFWriteScanline(tif, const_cast<uint8_t *>(pixels.data()), 0, 0) == 1;
    TIFFClose(tif);
    return ok;
}

/* The #743 file shape: RGB with one alpha sample declared but only two
 * colour samples left.  tiff2ps used to read "alpha" from the next
 * pixel's red sample; it must reject the page like its other "Can not
 * handle" cases (one rejected page leaves np == 0, so usage() exits 1). */
TEST(Tiff2PsExtraSamples, RgbWithTooFewColourSamplesIsRejected)
{
    tifftest::ScratchFiles scratch;
    const std::string src = scratch.add("tool_tiff2ps_extra_short.tif");
    std::vector<uint8_t> pixels(static_cast<size_t>(16) * 3);
    for (size_t i = 0; i < pixels.size(); i++)
    {
        pixels[i] = static_cast<uint8_t>(i);
    }
    ASSERT_TRUE(writeRgbExtra(src, 3, pixels, 16));

    for (const std::vector<std::string> &args :
         {std::vector<std::string>{src}, std::vector<std::string>{"-2", src}})
    {
        ToolResult r = runTool("tiff2ps", args);
        EXPECT_EQ(r.exitCode, 1) << r.errors;
        EXPECT_NE(r.errors.find("colour samples"), std::string::npos)
            << r.errors;
        EXPECT_EQ(r.output.find("colorimage"), std::string::npos);
    }
}

/* A true RGBA image must still be matted against white. */
TEST(Tiff2PsExtraSamples, RgbaIsMattedAgainstWhite)
{
    tifftest::ScratchFiles scratch;
    const std::string src = scratch.add("tool_tiff2ps_extra_rgba.tif");
    ASSERT_TRUE(writeRgbExtra(src, 4, {0, 0, 0, 0, 10, 20, 30, 255}, 2));

    ToolResult r = runTool("tiff2ps", {src});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    std::string squashed;
    for (char c : r.output)
    {
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
        {
            squashed.push_back(c);
        }
    }
    EXPECT_NE(squashed.find("ffffff0a141e"), std::string::npos);
}

/* ---------------------- DSC header text (#853) ------------------------ */

/* True when every line up to and including %%EndComments starts with
 * '%', and %%EndComments is present. */
bool dscHeaderIsAllComments(const std::string &ps)
{
    std::istringstream stream(ps);
    std::string line;
    while (std::getline(stream, line))
    {
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        if (line.rfind("%%EndComments", 0) == 0)
        {
            return true;
        }
        if (line.empty() || line[0] != '%')
        {
            return false;
        }
    }
    return false;
}

/* The first line starting with @p key. */
std::string dscLine(const std::string &ps, const std::string &key)
{
    std::istringstream stream(ps);
    std::string line;
    while (std::getline(stream, line))
    {
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        if (line.rfind(key, 0) == 0)
        {
            return line;
        }
    }
    return std::string();
}

const char *const kDscImage = "minisblack-1c-8b.tiff";

TEST(Tiff2PsDsc, TitleControlCharactersAreStripped)
{
    ToolResult r =
        runTool("tiff2ps", {"-t", "a\nb\rc\td", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(dscHeaderIsAllComments(r.output));
    EXPECT_EQ(dscLine(r.output, "%%Title:"), "%%Title: abc\td");
}

TEST(Tiff2PsDsc, CreatorControlCharactersAreStripped)
{
    ToolResult r = runTool("tiff2ps", {"-C", "x\ny", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(dscHeaderIsAllComments(r.output));
    EXPECT_EQ(dscLine(r.output, "%%Creator:"), "%%Creator: xy");
}

/* Plain text is written as is, delimiters and backslashes included. */
TEST(Tiff2PsDsc, PrintableTitleIsPreserved)
{
    ToolResult r = runTool(
        "tiff2ps", {"-t", "My title (1) %% a\\b", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"), "%%Title: My title (1) %% a\\b");
}

TEST(Tiff2PsDsc, DefaultCreatorIsPlain)
{
    ToolResult r = runTool("tiff2ps", {imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Creator:"), "%%Creator: tiff2ps");
}

/* Text that would read as a string, or lose its leading or trailing
 * blanks, is written as a parenthesised string with the delimiters and
 * backslash escaped. */
TEST(Tiff2PsDsc, LeadingParenthesisIsQuoted)
{
    ToolResult r =
        runTool("tiff2ps", {"-t", "(draft) a\\b", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(dscHeaderIsAllComments(r.output));
    EXPECT_EQ(dscLine(r.output, "%%Title:"), "%%Title: (\\(draft\\) a\\\\b)");
}

TEST(Tiff2PsDsc, LeadingParenthesisAfterControlCharacterIsQuoted)
{
    ToolResult r = runTool("tiff2ps", {"-C", "\n(x", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Creator:"), "%%Creator: (\\(x)");
}

TEST(Tiff2PsDsc, SurroundingBlanksAreQuoted)
{
    ToolResult r =
        runTool("tiff2ps", {"-t", " a", "-C", "b\t", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"), "%%Title: ( a)");
    EXPECT_EQ(dscLine(r.output, "%%Creator:"), "%%Creator: (b\t)");
}

TEST(Tiff2PsDsc, EmptyTitleIsQuoted)
{
    ToolResult r = runTool("tiff2ps", {"-t", "\r", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"), "%%Title: ()");
}

TEST(Tiff2PsDsc, Utf8TitleIsPreserved)
{
    ToolResult r =
        runTool("tiff2ps", {"-t", "caf\xc3\xa9", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(dscHeaderIsAllComments(r.output));
    EXPECT_EQ(dscLine(r.output, "%%Title:"), "%%Title: caf\xc3\xa9");
    EXPECT_EQ(dscLine(r.output, "%%DocumentData:"),
              "%%DocumentData: Clean8Bit");
}

TEST(Tiff2PsDsc, AsciiHeaderStaysClean7Bit)
{
    ToolResult r = runTool("tiff2ps", {"-t", "plain", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%DocumentData:"),
              "%%DocumentData: Clean7Bit");
}

/* Truncation must not split a UTF-8 sequence: with 245 leading bytes
 * only the first byte of a two-byte character would fit, so the whole
 * character is dropped and the emitted line is pure ASCII. */
TEST(Tiff2PsDsc, TruncationDropsSplitUtf8Sequence)
{
    ToolResult r = runTool("tiff2ps", {"-t", std::string(245, 'a') + "\xc3\xa9",
                                       imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"),
              std::string("%%Title: ") + std::string(245, 'a'));
    EXPECT_EQ(dscLine(r.output, "%%DocumentData:"),
              "%%DocumentData: Clean7Bit");
}

/* A two-byte character that just fits is kept whole. */
TEST(Tiff2PsDsc, TruncationKeepsWholeUtf8Sequence)
{
    ToolResult r = runTool("tiff2ps", {"-t", std::string(244, 'a') + "\xc3\xa9",
                                       imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"),
              std::string("%%Title: ") + std::string(244, 'a') + "\xc3\xa9");
    EXPECT_EQ(dscLine(r.output, "%%DocumentData:"),
              "%%DocumentData: Clean8Bit");
}

/* When every 8-bit byte is truncated away, the emitted document is
 * 7-bit clean and must say so. */
TEST(Tiff2PsDsc, DroppedUtf8DoesNotForceClean8Bit)
{
    ToolResult r = runTool("tiff2ps", {"-t", std::string(246, 'a') + "\xc3\xa9",
                                       imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"),
              std::string("%%Title: ") + std::string(246, 'a'));
    EXPECT_EQ(dscLine(r.output, "%%DocumentData:"),
              "%%DocumentData: Clean7Bit");
}

TEST(Tiff2PsDsc, LongTitleIsTruncatedTo255)
{
    ToolResult r =
        runTool("tiff2ps", {"-t", std::string(300, 'x'), imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    const std::string line = dscLine(r.output, "%%Title:");
    EXPECT_EQ(line.size(), 255u);
    EXPECT_EQ(line, std::string("%%Title: ") + std::string(246, 'x'));
}

/* A quoted line is capped at 255 characters too, and never splits an
 * escape: 122 escaped parentheses fill it. */
TEST(Tiff2PsDsc, LongQuotedTitleIsTruncatedTo255)
{
    ToolResult r =
        runTool("tiff2ps", {"-t", std::string(300, '('), imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    std::string escaped;
    for (int i = 0; i < 122; i++)
    {
        escaped += "\\(";
    }
    const std::string line = dscLine(r.output, "%%Title:");
    EXPECT_EQ(line.size(), 255u);
    EXPECT_EQ(line, "%%Title: (" + escaped + ")");
}

/* Truncation that would leave a trailing blank quotes the line, so the
 * blank cannot be lost. */
TEST(Tiff2PsDsc, TruncationToTrailingBlankIsQuoted)
{
    ToolResult r = runTool(
        "tiff2ps", {"-t", std::string(245, 'a') + " b", imagePath(kDscImage)});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(dscLine(r.output, "%%Title:"),
              std::string("%%Title: (") + std::string(244, 'a') + ")");
}

#ifndef _WIN32
/* A newline in an argument survives quoteArgument() only on POSIX. */
TEST(Tiff2PsDsc, FileNameControlCharactersAreStripped)
{
    tifftest::ScratchFiles scratch;
    const std::string src = scratch.add("tool_tiff2ps_dsc_a\nb.tif");
    std::error_code ec;
    std::filesystem::copy_file(imagePath(kDscImage), src,
                               std::filesystem::copy_options::none, ec);
    ASSERT_FALSE(ec) << ec.message();

    ToolResult r = runTool("tiff2ps", {src});
    ASSERT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_TRUE(dscHeaderIsAllComments(r.output));
    EXPECT_EQ(dscLine(r.output, "%%Title:"),
              "%%Title: tool_tiff2ps_dsc_ab.tif");
}
#endif

} /* namespace */

/* ---------------------- command-line argument tests ---------------------- */
/* The rows of the argument matrix in tool_cli.h that apply to tiff2ps. */

namespace
{
const char *const kCliUsage = "usage: tiff2ps [options] input.tif ...";
} // namespace

TEST(Tiff2PsCli, NoOperandsShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2ps", {}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2PsCli, HIsPageHeightNotHelp)
{
    const ToolResult bare = runTool("tiff2ps", {"-h"});
    EXPECT_TRUE(
        tifftest::showsUsage(bare, 1, tifftest::Stream::Err, kCliUsage));
    EXPECT_TRUE(tifftest::getoptMentions(bare.errors, 'h')) << bare.errors;
    const ToolResult height =
        runTool("tiff2ps", {"-h", "5", imagePath("minisblack-1c-8b.tiff")});
    EXPECT_EQ(height.exitCode, 0) << height.errors;
    EXPECT_TRUE(tifftest::contains(height.output, "%!PS-Adobe-3.0"))
        << height.output.substr(0, 80);
}

TEST(Tiff2PsCli, UnknownOptionShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(
        runTool("tiff2ps", {"-Q", imagePath("minisblack-1c-8b.tiff")}), 1,
        tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2PsCli, MissingOptionValueShowsUsageAndFails)
{
    EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2ps", {"-d"}), 1,
                                     tifftest::Stream::Err, kCliUsage));
}

TEST(Tiff2PsCli, MissingInputShowsUsageAndFails)
{
    /* No page was converted, so tiff2ps falls through to usage(). */
    const ToolResult result =
        runTool("tiff2ps", {"tool_tiff2ps_cli_no_such.tif"});
    EXPECT_TRUE(
        tifftest::showsUsage(result, 1, tifftest::Stream::Err, kCliUsage));
    EXPECT_TRUE(
        tifftest::contains(result.errors, "tool_tiff2ps_cli_no_such.tif"))
        << result.errors;
}

TEST(Tiff2PsCli, NonTiffInputShowsUsageAndFails)
{
    tifftest::ScratchFiles scratch;
    const std::string junk = scratch.add("tool_tiff2ps_cli_junk.tif");
    ASSERT_TRUE(tifftest::writeTextFile(junk, "not a TIFF file"));
    const ToolResult result = runTool("tiff2ps", {junk});
    EXPECT_TRUE(
        tifftest::showsUsage(result, 1, tifftest::Stream::Err, kCliUsage));
    EXPECT_TRUE(tifftest::contains(result.errors, "Not a TIFF"))
        << result.errors;
}

TEST(Tiff2PsCli, FailedWriteFails)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2ps_full_out.ps");
    EXPECT_TRUE(tifftest::reportsFailedWrites(
        "tiff2ps", {"-O", out, imagePath("minisblack-1c-8b.tiff")}, out, true));
}

/* The limit on the size of files does not cut short the error message. */
TEST(Tiff2PsCli, FailedWriteIsReportedInFull)
{
    if (!tifftest::canLimitFileSize())
    {
        GTEST_SKIP() << "file sizes cannot be limited";
    }
    tifftest::ScratchFiles scratch;
    const std::string out = scratch.add("tool_tiff2ps_message_out.ps");
    EXPECT_TRUE(tifftest::failsWith(
        tifftest::runToolWithFileSizeLimit(
            "tiff2ps", {"-O", out, imagePath("minisblack-1c-8b.tiff")}, 1),
        1, "Write error.\n"));
}

/* A numeric option argument that is not a number, has trailing
 * characters, or does not fit its type, is rejected rather than taken as
 * a different value. */
TEST(Tiff2PsCli, InvalidNumbersShowUsageAndFail)
{
    const std::vector<std::vector<std::string>> cases = {
        {"-b", "abc"}, {"-d", "1x"}, {"-i", "yes"}, {"-h", "11in"}, {"-H", "x"},
        {"-W", "x"},   {"-L", "x"},  {"-l", "x"},   {"-w", "x"}};
    for (const auto &args : cases)
    {
        std::vector<std::string> argv = args;
        argv.emplace_back("in.tif");
        argv.emplace_back("out.tif");
        EXPECT_TRUE(tifftest::showsUsage(runTool("tiff2ps", argv), 1,
                                         tifftest::Stream::Err, kCliUsage))
            << args[0] << " " << args[1];
    }
}

TEST(Tiff2PsCli, NonNumericRotationFails)
{
    EXPECT_TRUE(tifftest::failsWith(runTool("tiff2ps", {"-r", "90x", "in.tif"}),
                                    1, "Rotation angle must be"));
}
