/*
 * Helpers shared by the files of the tests of the thumbnail command-line tool
 * (test_tool_thumbnail_*.cpp): the files of a test and the reading of the
 * thumbnails and of the copies of the images which the tool wrote.  The
 * inputs and the expected thumbnails are in thumbnail_inputs.h.
 */
#ifndef TIFF_TEST_TOOL_THUMBNAIL_H
#define TIFF_TEST_TOOL_THUMBNAIL_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "thumbnail_inputs.h"
#include "tiffio.h"
#include "tool_cli.h"
#include "tool_converter_outputs.h"
#include "tool_runner.h"

namespace thumbnailtool
{

using tifftest::ToolResult;

/* The files of one test of thumbnail. */
class Files : public ToolFiles
{
  public:
    Files() : ToolFiles("thumbnail") {}
};

/* thumbnail always writes its thumbnails with PackBits. */
class NeedsPackBits : public testing::Test
{
  protected:
    void SetUp() override
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_PACKBITS, "PackBits");
    }
};

/* The usage text. */
inline std::string usageText()
{
    return std::string(TIFFGetVersion()) +
           "\n\n"
           "Create a TIFF file with thumbnail images\n\n"
           "usage: thumbnail [options] input.tif output.tif\n"
           "where options are:\n"
           " -h #\t\tspecify thumbnail image height (default is 274)\n"
           " -w #\t\tspecify thumbnail image width (default is 216)\n"
           "\n"
           " -c linear\tuse linear contrast curve\n"
           " -c exp50\tuse 50% exponential contrast curve\n"
           " -c exp60\tuse 60% exponential contrast curve\n"
           " -c exp70\tuse 70% exponential contrast curve\n"
           " -c exp80\tuse 80% exponential contrast curve\n"
           " -c exp90\tuse 90% exponential contrast curve\n"
           " -c exp\t\tuse pure exponential contrast curve\n";
}

/* The options which make a thumbnail of @p width by @p height. */
inline std::vector<std::string> sized(uint32_t width, uint32_t height)
{
    return {"-w", std::to_string(width), "-h", std::to_string(height)};
}

/* Make the copy of the image of the directory @p directory of @p tif, its
 * SubIFD, the current directory. */
inline bool toCopy(TIFF *tif, int directory = 0)
{
    uint16_t count = 0;
    toff_t *offsets = nullptr;
    return tif != nullptr &&
           TIFFSetDirectory(tif, static_cast<tdir_t>(directory)) == 1 &&
           TIFFGetField(tif, TIFFTAG_SUBIFD, &count, &offsets) == 1 &&
           count == 1 && TIFFSetSubDirectory(tif, offsets[0]) == 1;
}

/* The greys of the thumbnail in the directory @p directory of @p path. */
inline Bytes greys(const std::string &path, int directory = 0)
{
    const Output output(path);
    if (output.tif == nullptr ||
        TIFFSetDirectory(output.tif, static_cast<tdir_t>(directory)) != 1)
    {
        return {};
    }
    return samples(output.tif);
}

/* The decoded rows of the copy of the image in the directory @p directory of
 * @p path. */
inline Bytes copiedRows(const std::string &path, int directory = 0)
{
    const Output output(path);
    return toCopy(output.tif, directory) ? scanlines(output.tif) : Bytes{};
}

} // namespace thumbnailtool

#endif /* TIFF_TEST_TOOL_THUMBNAIL_H */
