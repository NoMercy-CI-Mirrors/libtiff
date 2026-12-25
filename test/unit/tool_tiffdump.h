/*
 * Helpers shared by the files of the black-box tests of the tiffdump
 * command-line tool (test_tool_tiffdump*.cpp).
 *
 * tiffdump parses the file itself, so each test chooses every byte of its
 * input (raw_tiff.h) and compares the whole of what the tool prints.
 */
#ifndef TIFF_TEST_TOOL_TIFFDUMP_H
#define TIFF_TEST_TOOL_TIFFDUMP_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "raw_tiff.h"
#include "tool_cli.h"
#include "tool_runner.h"

namespace tiffdumptool
{

using tifftest::RawTiff;
using tifftest::ToolResult;
using Order = RawTiff::ByteOrder;
using Variant = RawTiff::Variant;
using Bytes = std::vector<uint8_t>;

struct Format
{
    Order order;
    Variant variant;
    const char *name;
};

inline const std::vector<Format> &allFormats()
{
    static const std::vector<Format> formats = {
        {Order::little, Variant::classic, "little-endian classic"},
        {Order::big, Variant::classic, "big-endian classic"},
        {Order::little, Variant::bigtiff, "little-endian BigTIFF"},
        {Order::big, Variant::bigtiff, "big-endian BigTIFF"}};
    return formats;
}

/* Where RawTiff puts the first directory when nothing precedes it. */
inline uint64_t firstDirectory(Variant variant)
{
    return variant == Variant::bigtiff ? 16 : 8;
}

inline ToolResult runTiffdump(const std::vector<std::string> &args)
{
    return tifftest::runTool("tiffdump", args);
}

/* What printf("%#x") prints: zero has no prefix. */
inline std::string altHex(uint64_t value)
{
    if (value == 0)
    {
        return "0";
    }
    char text[24];
    std::snprintf(text, sizeof(text), "%llx",
                  static_cast<unsigned long long>(value));
    return std::string("0x") + text;
}

/* The line, or for BigTIFF the two lines, which describe the header. */
inline std::string headerText(Order order, Variant variant)
{
    std::string text = order == Order::big ? "Magic: 0x4d4d <big-endian>"
                                           : "Magic: 0x4949 <little-endian>";
    if (variant == Variant::bigtiff)
    {
        return text + " Version: 0x2b <BigTIFF>\nOffsetSize: 0x8 Unused: 0\n";
    }
    return text + " Version: 0x2a <ClassicTIFF>\n";
}

inline std::string directoryText(unsigned index, uint64_t offset,
                                 uint64_t next = 0)
{
    return "Directory " + std::to_string(index) + ": offset " +
           std::to_string(offset) + " (" + altHex(offset) + ") next " +
           std::to_string(next) + " (" + altHex(next) + ")\n";
}

/* The diagnostic which the tool writes about the file @p path. */
inline std::string errorText(const std::string &path,
                             const std::string &message)
{
    return path + ": " + message + ".\n";
}

/* The whole of a run: the exit status and both streams. */
inline testing::AssertionResult dumps(const ToolResult &result, int exitCode,
                                      const std::string &output,
                                      const std::string &errors = "")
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

/* The input files of one test, removed when it ends.  Their names carry
 * the suite and test name, so that no two tests share one. */
class Files
{
  public:
    /* Write @p bytes to a file and return its name; empty on failure. */
    std::string write(const std::string &name, const Bytes &bytes)
    {
        const testing::TestInfo *info =
            testing::UnitTest::GetInstance()->current_test_info();
        std::string path = scratch_.add(std::string("tool_tiffdump_") +
                                        info->test_suite_name() + "_" +
                                        info->name() + "_" + name + ".tif");
        if (!tifftest::writeTextFile(path,
                                     std::string(bytes.begin(), bytes.end())))
        {
            return std::string();
        }
        return path;
    }

  private:
    tifftest::ScratchFiles scratch_;
};

/* @p values, each as @p width bytes in the order @p order. */
inline Bytes encode(Order order, size_t width,
                    const std::vector<uint64_t> &values)
{
    Bytes out(width * values.size());
    for (size_t n = 0; n < values.size(); n++)
    {
        for (size_t i = 0; i < width; i++)
        {
            const size_t shift =
                order == Order::little ? 8 * i : 8 * (width - 1 - i);
            out[n * width + i] = static_cast<uint8_t>(values[n] >> shift);
        }
    }
    return out;
}

/* A SHORT entry holding @p values. */
inline RawTiff::Entry shorts(Order order, uint16_t tag,
                             const std::vector<uint64_t> &values)
{
    return RawTiff::entryRaw(tag, 3, values.size(), encode(order, 2, values));
}

/* A file whose one directory holds @p entries in the order given. */
inline Bytes oneDirectory(Order order, Variant variant,
                          const std::vector<RawTiff::Entry> &entries)
{
    RawTiff tiff(order, variant);
    RawTiff::IfdOptions options;
    options.sortEntries = false;
    tiff.addIfd(entries, options);
    return tiff.bytes();
}

/* The standard output for one file holding one directory, with @p lines,
 * the text of its entries. */
inline std::string oneDirectoryText(const std::string &path, Order order,
                                    Variant variant, const std::string &lines)
{
    return path + ":\n" + headerText(order, variant) +
           directoryText(0, firstDirectory(variant)) + lines;
}

} // namespace tiffdumptool

#endif /* TIFF_TEST_TOOL_TIFFDUMP_H */
