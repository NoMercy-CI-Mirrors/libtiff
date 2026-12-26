/*
 * Helpers shared by the files of the black-box tests of the tiffset
 * command-line tool (test_tool_tiffset_*.cpp).
 *
 * tiffset rewrites its input file in place, so every test works on a file
 * which it has just written, and reads the result back with the library.
 */
#ifndef TIFF_TEST_TOOL_TIFFSET_H
#define TIFF_TEST_TOOL_TIFFSET_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_runner.h"

namespace tiffsettool
{

using tifftest::RawTiff;
using tifftest::ToolResult;

/* The usage text which follows the library's version. */
inline std::string usageText()
{
    return std::string(TIFFGetVersion()) +
           "\n\n"
           "Set the value of a TIFF header to a specified value\n\n"
           "usage: tiffset [options] filename\n"
           "where options are:\n"
           " -s  <tagname> [count] <value>...   set the tag value\n"
           " -u  <tagname> to unset the tag\n"
           " -d  <dirno> set the directory\n"
           " -sd <diroff> set the subdirectory\n"
           " -sf <tagname> <filename>  read the tag value from file (for ASCII "
           "tags only)\n"
           " -m  <size>  set maximum memory allocation size (MiB). 0 to "
           "disable limit. Must be first parameter.\n"
           " -h  this help screen\n"
           " The options can be repeated and are processed sequentially.\n";
}

/* What tiffset prints for an argument it cannot use, before the usage. */
inline std::string unrecognised(const std::string &argument)
{
    return "Unrecognised option: " + argument +
           "  or too few parameters left for this option.\n";
}

/* Run tiffset with @p args followed by the file @p path. */
inline ToolResult runOn(const std::vector<std::string> &args,
                        const std::string &path)
{
    std::vector<std::string> all(args.size() + 1);
    std::copy(args.begin(), args.end(), all.begin());
    all.back() = path;
    return tifftest::runTool("tiffset", all);
}

/* The whole of a run: the exit status and both streams. */
inline testing::AssertionResult ran(const ToolResult &result, int exitCode,
                                    const std::string &errors = "",
                                    const std::string &output = "")
{
    if (result.signalled || result.exitCode != exitCode ||
        result.output != output || result.errors != errors)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n--- stdout ---\n"
               << output << "\n--- stderr ---\n"
               << errors << "\n=== got "
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

/* The exit status, and the end of standard error: for a run in which the
 * library reports before the tool does, in text which is not the tool's. */
inline testing::AssertionResult endsWith(const ToolResult &result, int exitCode,
                                         const std::string &tail)
{
    if (result.signalled || result.exitCode != exitCode ||
        !result.output.empty() || result.errors.size() < tail.size() ||
        result.errors.compare(result.errors.size() - tail.size(), tail.size(),
                              tail) != 0)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode
               << " and standard error ending\n"
               << tail << "\n=== got "
               << tifftest::internal::describeRun(result);
    }
    return testing::AssertionSuccess();
}

inline std::string readFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/* The values i * @p step (modulo 65536) for i in [@p first, @p last). */
inline std::vector<uint16_t> ramp(unsigned first, unsigned last,
                                  unsigned step = 1)
{
    std::vector<uint16_t> values(last - first);
    for (unsigned i = first; i < last; i++)
    {
        values[i - first] = static_cast<uint16_t>(i * step % 65536U);
    }
    return values;
}

/* The arguments that set @p tag to @p count values ramp(0, count, step),
 * without the file name. */
inline std::vector<std::string> curveArgs(const char *tag, unsigned count,
                                          unsigned step = 1)
{
    const std::vector<uint16_t> values = ramp(0, count, step);
    std::vector<std::string> args(3 + values.size());
    args[0] = "-s";
    args[1] = tag;
    args[2] = std::to_string(count);
    for (size_t i = 0; i < values.size(); i++)
    {
        args[3 + i] = std::to_string(values[i]);
    }
    return args;
}

/* The files of one test, removed when it ends.  Their names carry the
 * suite and test name, so that no two tests share one. */
class Files
{
  public:
    /* The name of a file which does not exist yet. */
    std::string name(const std::string &suffix)
    {
        const testing::TestInfo *info =
            testing::UnitTest::GetInstance()->current_test_info();
        return scratch_.add(std::string("tool_tiffset_") +
                            info->test_suite_name() + "_" + info->name() + "_" +
                            suffix);
    }

    /* Write @p text to a file and return its name. */
    std::string text(const std::string &suffix, const std::string &content)
    {
        const std::string path = name(suffix);
        EXPECT_TRUE(tifftest::writeTextFile(path, content)) << path;
        return path;
    }

  private:
    tifftest::ScratchFiles scratch_;
};

struct TiffCloser
{
    void operator()(TIFF *tif) const { TIFFClose(tif); }
};
using TiffPtr = std::unique_ptr<TIFF, TiffCloser>;

/* Open @p path for reading, without printing what the library has to say
 * about it. */
inline TiffPtr openRead(const std::string &path)
{
    tifftest::ErrorCapture capture;
    return TiffPtr(TIFFOpenExt(path.c_str(), "r", capture.options()));
}

/* The offset of the first directory of @p path.  A file which cannot be
 * opened fails the test, and gives 0. */
inline uint64_t firstOffset(const std::string &path)
{
    const TiffPtr tif = openRead(path);
    EXPECT_NE(tif, nullptr) << path;
    return tif == nullptr ? 0 : TIFFCurrentDirOffset(tif.get());
}

/* The fields of a one-pixel image of @p spp samples of @p bps bits, 16 or
 * fewer, followed by its pixel. */
inline void writeDirectory(TIFF *tif, uint16_t bps = 8, uint16_t spp = 1,
                           uint16_t photometric = PHOTOMETRIC_MINISBLACK)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bps), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, spp), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, photometric), 1);
    std::vector<uint8_t> pixel((size_t{bps} * spp + 7) / 8);
    const auto size = static_cast<tmsize_t>(pixel.size());
    ASSERT_EQ(TIFFWriteEncodedStrip(tif, 0, pixel.data(), size), size);
}

/* Write a file of @p directories one-pixel images. */
inline void writeImage(const std::string &path, int directories = 1,
                       uint16_t bps = 8, uint16_t spp = 1,
                       uint16_t photometric = PHOTOMETRIC_MINISBLACK)
{
    TiffPtr tif(TIFFOpen(path.c_str(), "w"));
    ASSERT_NE(tif, nullptr);
    for (int i = 0; i < directories; i++)
    {
        ASSERT_NO_FATAL_FAILURE(
            writeDirectory(tif.get(), bps, spp, photometric));
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
}

/*
 * The private tags of writeAnonymous(), one for each data type: the tag is
 * kFirstAnonymous plus the type.  libtiff knows none of them, and gives
 * each a field with a 32-bit count of the type found in the file.
 */
constexpr uint32_t kFirstAnonymous = 65000;

inline uint32_t anonymousTag(TIFFDataType type)
{
    return kFirstAnonymous + static_cast<uint32_t>(type);
}

/*
 * Write a one-pixel little-endian BigTIFF image holding one entry of each
 * data type, with two values of zero (ASCII: "ab").
 */
inline void writeAnonymous(const std::string &path)
{
    RawTiff raw(RawTiff::ByteOrder::little, RawTiff::Variant::bigtiff);
    const uint8_t pixel = 0;
    const uint64_t strip = raw.addData(&pixel, 1);
    const TIFFDataType types[] = {
        TIFF_BYTE,  TIFF_SHORT,     TIFF_LONG,   TIFF_RATIONAL,  TIFF_SBYTE,
        TIFF_SLONG, TIFF_UNDEFINED, TIFF_SSHORT, TIFF_SRATIONAL, TIFF_FLOAT,
        TIFF_IFD,   TIFF_DOUBLE,    TIFF_LONG8,  TIFF_SLONG8,    TIFF_IFD8};
    const std::vector<RawTiff::Entry> image = {
        raw.entryShort(TIFFTAG_IMAGEWIDTH, {1}),
        raw.entryShort(TIFFTAG_IMAGELENGTH, {1}),
        raw.entryShort(TIFFTAG_BITSPERSAMPLE, {8}),
        raw.entryShort(TIFFTAG_PHOTOMETRIC, {PHOTOMETRIC_MINISBLACK}),
        raw.entryLong8(TIFFTAG_STRIPOFFSETS, {strip}),
        raw.entryLong(TIFFTAG_STRIPBYTECOUNTS, {1})};
    /* The image's entries, one for each type, and the ASCII one. */
    std::vector<RawTiff::Entry> entries(image.size() + std::size(types) + 1);
    std::copy(image.begin(), image.end(), entries.begin());
    size_t next = image.size();
    for (const TIFFDataType type : types)
    {
        const size_t width = static_cast<size_t>(TIFFDataWidth(type));
        std::vector<uint8_t> value(2 * width);
        /* A RATIONAL of 0/0 is not a number; make the denominators 1. */
        if (type == TIFF_RATIONAL || type == TIFF_SRATIONAL)
        {
            value[4] = 1;
            value[12] = 1;
        }
        entries[next++] =
            RawTiff::entryRaw(static_cast<uint16_t>(anonymousTag(type)),
                              static_cast<uint16_t>(type), 2, std::move(value));
    }
    entries[next] =
        raw.entryAscii(static_cast<uint16_t>(anonymousTag(TIFF_ASCII)), "ab");
    raw.addIfd(std::move(entries));
    ASSERT_TRUE(tifftest::writeTextFile(
        path, std::string(raw.bytes().begin(), raw.bytes().end())));
}

/*
 * The values written in the file for @p tag in the first directory of a
 * little-endian BigTIFF file, as @p count values of @p width bytes each;
 * empty when the tag is not there.  Reading through the library would add
 * the NUL which an ASCII value lacks.
 */
inline std::string storedBytes(const std::string &path, uint32_t tag,
                               uint64_t &count, size_t width = 1)
{
    const std::string bytes = readFile(path);
    const auto number = [&bytes](size_t at, size_t width)
    {
        uint64_t v = 0;
        for (size_t i = width; i > 0; i--)
        {
            v = v << 8 | static_cast<unsigned char>(bytes.at(at + i - 1));
        }
        return v;
    };
    count = 0;
    const size_t directory = static_cast<size_t>(number(8, 8));
    const uint64_t entries = number(directory, 8);
    for (uint64_t i = 0; i < entries; i++)
    {
        const size_t at = directory + 8 + static_cast<size_t>(i) * 20;
        if (number(at, 2) == tag)
        {
            count = number(at + 4, 8);
            const size_t size = static_cast<size_t>(count) * width;
            const size_t values =
                size <= 8 ? at + 12 : static_cast<size_t>(number(at + 12, 8));
            return bytes.substr(values, size);
        }
    }
    return std::string();
}

/* The values of a field with a 32-bit count in the first directory, stored
 * by libtiff as @p T; empty when it is not there. */
template <typename T>
std::vector<T> values32(const std::string &path, uint32_t tag)
{
    const TiffPtr tif = openRead(path);
    uint32_t count = 0;
    const T *data = nullptr;
    if (tif == nullptr || TIFFGetField(tif.get(), tag, &count, &data) != 1 ||
        data == nullptr)
    {
        return std::vector<T>();
    }
    return std::vector<T>(data, data + count);
}

/* The values of a field with a 16-bit count, likewise. */
template <typename T>
std::vector<T> values16(const std::string &path, uint32_t tag)
{
    const TiffPtr tif = openRead(path);
    uint16_t count = 0;
    const T *data = nullptr;
    if (tif == nullptr || TIFFGetField(tif.get(), tag, &count, &data) != 1 ||
        data == nullptr)
    {
        return std::vector<T>();
    }
    return std::vector<T>(data, data + count);
}

/* The @p count values of a field with a fixed count above one, stored by
 * libtiff as @p T; empty when it is not there. */
template <typename T>
std::vector<T> fixedValues(const std::string &path, uint32_t tag, size_t count)
{
    const TiffPtr tif = openRead(path);
    const T *data = nullptr;
    if (tif == nullptr || TIFFGetField(tif.get(), tag, &data) != 1 ||
        data == nullptr)
    {
        return std::vector<T>();
    }
    return std::vector<T>(data, data + count);
}

/* The single value of @p tag in directory @p dir, stored as @p T;
 * @p missing when it is not there. */
template <typename T>
T value(const std::string &path, uint32_t tag, T missing = T(), tdir_t dir = 0)
{
    const TiffPtr tif = openRead(path);
    T v = missing;
    if (tif == nullptr || !TIFFSetDirectory(tif.get(), dir) ||
        TIFFGetField(tif.get(), tag, &v) != 1)
    {
        return missing;
    }
    return v;
}

/* The ASCII @p tag of directory @p dir, or "<none>". */
inline std::string ascii(const std::string &path, uint32_t tag, tdir_t dir = 0)
{
    const TiffPtr tif = openRead(path);
    const char *text = nullptr;
    if (tif == nullptr)
    {
        return "<cannot open>";
    }
    if (!TIFFSetDirectory(tif.get(), dir) ||
        TIFFGetField(tif.get(), tag, &text) != 1 || text == nullptr)
    {
        return "<none>";
    }
    return text;
}

inline std::string description(const std::string &path, tdir_t dir = 0)
{
    return ascii(path, TIFFTAG_IMAGEDESCRIPTION, dir);
}

/* Curve @p index (0 to 2) of the TransferFunction or ColorMap @p tag in the
 * first directory, with 2**BitsPerSample values, or empty if it is not set. */
inline std::vector<uint16_t> curve(const std::string &path, uint32_t tag,
                                   int index)
{
    const TiffPtr tif = openRead(path);
    uint16_t bps = 0;
    const uint16_t *curves[3] = {nullptr, nullptr, nullptr};
    if (tif == nullptr ||
        TIFFGetFieldDefaulted(tif.get(), TIFFTAG_BITSPERSAMPLE, &bps) != 1 ||
        bps > 16 ||
        TIFFGetField(tif.get(), tag, &curves[0], &curves[1], &curves[2]) != 1 ||
        curves[index] == nullptr)
    {
        return std::vector<uint16_t>();
    }
    return std::vector<uint16_t>(curves[index],
                                 curves[index] + (size_t{1} << bps));
}

} // namespace tiffsettool

#endif /* TIFF_TEST_TOOL_TIFFSET_H */
