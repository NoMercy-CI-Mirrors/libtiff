/*
 * Helpers shared by the files of the black-box tests of the tiffcrop
 * command-line tool (test_tool_tiffcrop_*.cpp): the files of a test, the run
 * of the tool, the messages it prints and the reading of its output.  The
 * inputs are those of tiffcrop_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_TIFFCROP_H
#define TIFF_TEST_TOOL_TIFFCROP_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iterator>
#include <ostream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiffcrop_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_readback.h"
#include "tool_runner.h"
#include "tool_samples.h"

namespace tiffcroptool
{

using tifftest::contains;
using tifftest::ToolResult;

/* The files of one test, removed when it ends. */
class Files
{
  public:
    Files() : names_("tool_tiffcrop_pin_") {}

    /* A file holding @p bytes, called @p name in the test. */
    std::string write(const toolsamples::Bytes &bytes,
                      const std::string &name = "in.tif")
    {
        const std::string path = names_.name(name);
        tifftest::writeBytes(path, bytes);
        return path;
    }

    /* A file holding the one image @p image. */
    std::string image(const toolsamples::Raster &image,
                      const toolsamples::Layout &layout = {},
                      const std::string &name = "in.tif")
    {
        return write(toolsamples::tiffBytes(image, layout), name);
    }

    /* A further name of the test, of a file which does not exist. */
    std::string other(const std::string &suffix) { return names_.name(suffix); }

  private:
    tifftest::ScratchNames names_;
};

/* A directory of one test, empty when made and removed with all its files
 * when the test ends, for the export modes, which name their files
 * themselves.  Its name holds no ".tif", which tiffcrop would take for the
 * extension of an output named in it. */
class ExportDir
{
  public:
    ExportDir() : names_("tool_tiffcrop_dir_"), dir_(names_.name("d"))
    {
        std::error_code error;
        std::filesystem::remove_all(dir_, error);
        std::filesystem::create_directory(dir_, error);
        EXPECT_FALSE(error) << error.message();
    }
    ExportDir(const ExportDir &) = delete;
    ExportDir &operator=(const ExportDir &) = delete;
    ~ExportDir()
    {
        try
        {
            std::filesystem::remove_all(dir_);
        }
        catch (const std::exception &e)
        {
            std::fputs(e.what(), stderr);
        }
    }

    /* The path of the file called @p name in the directory. */
    std::string path(const std::string &name) const
    {
        return (std::filesystem::path(dir_) / name).string();
    }

    /* The names of the files in the directory, sorted, with a space between
     * two. */
    std::string names() const
    {
        std::error_code error;
        std::vector<std::string> found;
        for (const auto &entry :
             std::filesystem::directory_iterator(dir_, error))
        {
            found.push_back(entry.path().filename().string());
        }
        EXPECT_FALSE(error) << error.message();
        std::sort(found.begin(), found.end());
        std::string text;
        for (const std::string &name : found)
        {
            text += text.empty() ? "" : " ";
            text += name;
        }
        return text;
    }

  private:
    tifftest::ScratchNames names_;
    std::string dir_;
};

/* Run tiffcrop with @p options and then @p operands. */
inline ToolResult tiffcrop(const std::vector<std::string> &options,
                           const std::vector<std::string> &operands = {})
{
    std::vector<std::string> args(options.size() + operands.size());
    std::copy(operands.begin(), operands.end(),
              std::copy(options.begin(), options.end(), args.begin()));
    return tifftest::runTool("tiffcrop", args);
}

/* Run tiffcrop with @p options from @p in to @p out and require status 0;
 * what it wrote on standard error is returned. */
inline std::string converted(const std::vector<std::string> &options,
                             const std::string &in, const std::string &out)
{
    const ToolResult r = tiffcrop(options, {in, out});
    EXPECT_FALSE(r.signalled) << r.errors;
    EXPECT_EQ(r.exitCode, 0) << r.errors;
    EXPECT_EQ(r.output, "");
    return r.errors;
}

/* A line which tiffcrop writes through TIFFError(). */
inline std::string said(const std::string &module, const std::string &text)
{
    return module + ": " + text + ".\n";
}

/* The line which follows the message about a bad option. */
inline std::string hint()
{
    return said("For valid options type", "tiffcrop -h");
}

/* The number of directories of @p path; 0 when it does not open. */
inline unsigned images(const std::string &path)
{
    const convertertool::Output file(path);
    return file.tif == nullptr
               ? 0U
               : static_cast<unsigned>(TIFFNumberOfDirectories(file.tif));
}

/* Width by length of each directory of @p path, as "8x6", with a space
 * between two; empty when the file does not exist or does not open. */
inline std::string sizes(const std::string &path)
{
    if (!tifftest::fileExists(path))
    {
        return {};
    }
    const convertertool::Output file(path);
    if (file.tif == nullptr)
    {
        return {};
    }
    std::string text;
    do
    {
        text += text.empty() ? "" : " ";
        text +=
            std::to_string(convertertool::tag32(file.tif, TIFFTAG_IMAGEWIDTH)) +
            "x" +
            std::to_string(convertertool::tag32(file.tif, TIFFTAG_IMAGELENGTH));
    } while (TIFFReadDirectory(file.tif) == 1);
    return text;
}

/* A float tag of the first directory of @p path, or -1. */
inline float realTag(const std::string &path, uint32_t tag)
{
    const convertertool::Output file(path);
    float value = 0.0F;
    if (file.tif == nullptr || TIFFGetField(file.tif, tag, &value) != 1)
    {
        return -1.0F;
    }
    return value;
}

/* A 32-bit tag of the first directory of @p path, or 0. */
inline uint32_t longTag(const std::string &path, uint32_t tag)
{
    const convertertool::Output file(path);
    return convertertool::tag32(file.tif, tag);
}

/* The image of the first directory of @p path. */
inline toolsamples::Raster rasterOf(const std::string &path,
                                    uint16_t directory = 0)
{
    return toolsamples::readImage(path, directory);
}

/* The images of every directory of @p path, in order; none when the file
 * does not exist or does not open. */
inline std::vector<toolsamples::Raster> imagesOf(const std::string &path)
{
    const unsigned count = tifftest::fileExists(path) ? images(path) : 0U;
    std::vector<toolsamples::Raster> all(count);
    for (unsigned i = 0; i < count; i++)
    {
        all[i] = toolsamples::readImage(path, static_cast<uint16_t>(i));
    }
    return all;
}

/* The two values of the PageNumber tag of directory @p directory of @p path,
 * as "1/4"; empty when it has none. */
inline std::string pageNumber(const std::string &path, uint16_t directory = 0)
{
    const convertertool::Output file(path);
    uint16_t page = 0;
    uint16_t total = 0;
    if (file.tif == nullptr ||
        (directory != 0 && TIFFSetDirectory(file.tif, directory) != 1) ||
        TIFFGetField(file.tif, TIFFTAG_PAGENUMBER, &page, &total) != 1)
    {
        return {};
    }
    return std::to_string(page) + "/" + std::to_string(total);
}

/* The export modes of -e. */
inline const std::vector<std::string> &exportModes()
{
    static const std::vector<std::string> all = {"combined", "divided", "image",
                                                 "multiple", "separate"};
    return all;
}

/* A depth and a number of samples a pixel, for the pins of the sample
 * data. */
struct Depth
{
    uint16_t bits;
    uint16_t samples;
};

/* GoogleTest prints a Depth with this. */
inline void PrintTo(const Depth &depth, std::ostream *out)
{
    *out << depth.bits << " bits, " << depth.samples << " samples";
}

/* Every depth which takes a path of its own through the tool, with 1, 3 and
 * 4 samples a pixel. */
inline std::vector<Depth> allDepths()
{
    static const uint16_t bits[] = {1,  2,  4,  7,  8,  9,  12,
                                    16, 17, 24, 25, 26, 31, 32};
    static const uint16_t samples[] = {1, 3, 4};
    std::vector<Depth> all(std::size(bits) * std::size(samples));
    for (size_t i = 0; i < all.size(); i++)
    {
        all[i] = {bits[i / std::size(samples)],
                  samples[i % std::size(samples)]};
    }
    return all;
}

/* The name of a test of @p info. */
inline std::string depthName(const testing::TestParamInfo<Depth> &info)
{
    return "b" + std::to_string(info.param.bits) + "s" +
           std::to_string(info.param.samples);
}

/* The byte orders which the files of a pin of @p bits bits take: samples of
 * fewer than 16 bits are the same bytes in both. */
inline std::vector<toolsamples::ByteOrder> ordersFor(uint16_t bits)
{
    if (bits < 16)
    {
        return {toolsamples::ByteOrder::little};
    }
    return {toolsamples::ByteOrder::little, toolsamples::ByteOrder::big};
}

/* Whether tiffcrop garbles the separate planes of one sample of @p depth, in
 * strips or in tiles of 16 pixels, when it joins them into one buffer: its
 * routines keep too few bits at hand for 7, 9 and 12 bits, and for 17 bits
 * from the 17th pixel of a row on, which no tile of 16 pixels has.  Pinned by
 * TiffcropPlanes. */
inline bool garblesPlanes(const Depth &depth, bool tiled)
{
    return depth.samples == 1 &&
           (depth.bits == 7 || depth.bits == 9 || depth.bits == 12 ||
            (depth.bits == 17 && !tiled));
}

/* Whether tiffcrop reads the separate planes of @p depth wrongly, garbled or
 * short of the last byte of a row. */
inline bool readsPlanesWrong(const Depth &depth, bool tiled)
{
    return garblesPlanes(depth, tiled) ||
           (depth.bits == 7 && depth.samples == 4);
}

/* @p image with the last byte of each packed row cleared: what is left where a
 * routine of tiffcrop which has 16 bits at hand ends a row with more than 8 of
 * them and writes only one byte. */
inline toolsamples::Raster lastByteLost(const toolsamples::Raster &image)
{
    toolsamples::Bytes packed =
        toolsamples::pack(image, toolsamples::ByteOrder::little);
    const size_t stride =
        toolsamples::rowBytes(image.width, image.samples, image.bits);
    for (size_t row = 0; row < image.length; row++)
    {
        packed[(row + 1) * stride - 1] = 0;
    }
    return toolsamples::unpack(packed, image.width, image.length, image.samples,
                               image.bits, toolsamples::ByteOrder::little);
}

/* The strips or tiles and the planes of a file. */
struct Form
{
    bool tiled;
    uint16_t planar;
};

/* The layout of an input of form @p form: strips of 5 rows or tiles of 16 by
 * 16 pixels. */
inline toolsamples::Layout layoutOf(const Form &form,
                                    toolsamples::ByteOrder order)
{
    toolsamples::Layout layout;
    layout.order = order;
    layout.planar = form.planar;
    layout.rowsPerStrip = form.tiled ? 0 : 5;
    layout.tileWidth = form.tiled ? 16 : 0;
    layout.tileLength = form.tiled ? 16 : 0;
    return layout;
}

/* The options which ask for an output of form @p form. */
inline std::vector<std::string> optionsFor(const Form &form)
{
    const std::string planes =
        form.planar == PLANARCONFIG_SEPARATE ? "separate" : "contig";
    if (form.tiled)
    {
        return {"-t", "-w", "16", "-l", "16", "-p", planes};
    }
    return {"-s", "-p", planes};
}

/* The form of the file @p path, as "tiles separate". */
inline std::string formOf(const std::string &path)
{
    const convertertool::Output file(path);
    if (file.tif == nullptr)
    {
        return {};
    }
    uint16_t planar = 0;
    TIFFGetFieldDefaulted(file.tif, TIFFTAG_PLANARCONFIG, &planar);
    return std::string(TIFFIsTiled(file.tif) != 0 ? "tiles " : "strips ") +
           (planar == PLANARCONFIG_SEPARATE ? "separate" : "contig");
}

inline std::string formName(const Form &form)
{
    return std::string(form.tiled ? "tiles " : "strips ") +
           (form.planar == PLANARCONFIG_SEPARATE ? "separate" : "contig");
}

/* @p first and then @p second. */
inline std::vector<std::string> joined(const std::vector<std::string> &first,
                                       const std::vector<std::string> &second)
{
    std::vector<std::string> all(first.size() + second.size());
    std::copy(second.begin(), second.end(),
              std::copy(first.begin(), first.end(), all.begin()));
    return all;
}

/* The messages about a selection with no columns, or with no rows. */
inline constexpr const char *kTooWide =
    "Invalid left/right margins and /or image crop width requested";
inline constexpr const char *kTooLong =
    "Invalid top/bottom margins and /or image crop length requested";

/* What tiffcrop writes when computeInputPixelOffsets() refuses a selection
 * with the message @p text. */
inline std::string refusedSelection(const std::string &text)
{
    return said("computeInputPixelOffsets", text) +
           said("getCropOffsets", "Unable to compute crop margins") +
           said("main", "Unable to define crop regions");
}

/* The files of a command which is refused: nothing is written. */
inline testing::AssertionResult
refusedWith(const std::vector<std::string> &options, const std::string &errors)
{
    Files files;
    const std::string in = files.image(tiffcropinputs::grid(8, 6));
    const std::string out = files.other("out.tif");
    testing::AssertionResult result =
        tifftest::ranExactly(tiffcrop(options, {in, out}), 1, "", errors);
    if (result && tifftest::fileExists(out))
    {
        return testing::AssertionFailure() << "an output was written: " << out;
    }
    return result;
}

} // namespace tiffcroptool

#endif /* TIFF_TEST_TOOL_TIFFCROP_H */
