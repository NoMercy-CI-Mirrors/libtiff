/*
 * TIFF handles held in memory for the in-process tests of the tools which
 * convert one colour image into another (tiff2bw and pal2rgb).
 */
#ifndef TIFF_TEST_TOOL_CONVERTER_INTERNALS_H
#define TIFF_TEST_TOOL_CONVERTER_INTERNALS_H

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_converter_inputs.h"

namespace convertertool
{

/*
 * A file of images held in memory and open for reading under the name given,
 * which the tool prints.  What the library reports for it through the handle
 * is kept out of standard error.
 */
class MemoryInput
{
  public:
    MemoryInput(const char *name, const std::vector<Image> &images)
    {
        memory_.data() = fileBytes(images);
        tif_ = memory_.open("r", library_.options());
        if (tif_ != nullptr)
        {
            TIFFSetFileName(tif_, name);
        }
        else
        {
            ADD_FAILURE() << "cannot open " << name;
        }
    }
    ~MemoryInput()
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
        }
    }
    MemoryInput(const MemoryInput &) = delete;
    MemoryInput &operator=(const MemoryInput &) = delete;

    TIFF *get() const { return tif_; }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

/*
 * A new file in memory, open for writing, with the tags which a converter
 * sets before it copies the input's: an 8-bit contiguous image of @p width
 * by @p length with @p samples samples to a pixel.
 */
class MemoryOutput
{
  public:
    explicit MemoryOutput(uint16_t samples, uint32_t width = 4,
                          uint32_t length = 2)
    {
        tif_ = memory_.open("w", library_.options());
        if (tif_ == nullptr)
        {
            ADD_FAILURE() << "cannot open the output";
            return;
        }
        TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, length);
        TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif_, TIFFTAG_SAMPLESPERPIXEL, samples);
        TIFFSetField(tif_, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    }
    ~MemoryOutput()
    {
        if (tif_ != nullptr)
        {
            TIFFClose(tif_);
        }
    }
    MemoryOutput(const MemoryOutput &) = delete;
    MemoryOutput &operator=(const MemoryOutput &) = delete;

    TIFF *get() const { return tif_; }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_INTERNALS_H */
