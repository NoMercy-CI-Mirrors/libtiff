/*
 * TIFF handles held in memory for the in-process tests of the tools which
 * convert one image into another (tiff2bw, pal2rgb, tiff2rgba and
 * tiffdither).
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
        : MemoryInput(name, fileBytes(images))
    {
    }
    /* The same for the bytes of a file, opened with @p mode. */
    MemoryInput(const char *name, const Bytes &file, const char *mode = "r")
    {
        memory_.data() = file;
        tif_ = memory_.open(mode, library_.options());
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

    /* The file, whose reads a test can make fail. */
    tifftest::MemoryTiff &memory() { return memory_; }

    /* What the library reported through the handle. */
    tifftest::ErrorCapture &library() { return library_; }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

/*
 * A new file in memory, open for writing.  After finish(), the directory is
 * read back with get().  What the library reports for it through the handle
 * is kept out of standard error.
 */
class MemoryOutput
{
  public:
    /* With no tags set. */
    MemoryOutput()
    {
        tif_ = memory_.open("w", library_.options());
        if (tif_ == nullptr)
        {
            ADD_FAILURE() << "cannot open the output";
        }
    }
    /* With the tags which a converter sets before it copies the input's: an
     * 8-bit contiguous image of @p width by @p length with @p samples samples
     * to a pixel, and the Photometric tag if @p photometric is not -1. */
    explicit MemoryOutput(uint16_t samples, uint32_t width = 4,
                          uint32_t length = 2, int photometric = -1)
        : MemoryOutput()
    {
        if (tif_ == nullptr)
        {
            return;
        }
        TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, length);
        TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif_, TIFFTAG_SAMPLESPERPIXEL, samples);
        TIFFSetField(tif_, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        if (photometric != -1)
        {
            TIFFSetField(tif_, TIFFTAG_PHOTOMETRIC, photometric);
        }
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
    tifftest::MemoryTiff &memory() { return memory_; }
    tifftest::ErrorCapture &library() { return library_; }

    /* Write the directory and open the file again for reading. */
    bool finish()
    {
        if (tif_ == nullptr || TIFFWriteDirectory(tif_) != 1)
        {
            return false;
        }
        TIFFClose(tif_);
        /* strip chopping off, so that the strips read are those written */
        tif_ = memory_.open("rc", library_.options());
        return tif_ != nullptr;
    }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

} // namespace convertertool

#endif /* TIFF_TEST_TOOL_CONVERTER_INTERNALS_H */
