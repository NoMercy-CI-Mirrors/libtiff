/*
 * A TIFF file held in memory and open for reading, for the in-process tests
 * of the tools.
 */
#ifndef TIFF_TEST_TOOL_MEMORY_INPUT_H
#define TIFF_TEST_TOOL_MEMORY_INPUT_H

#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffio.h"
#include "tool_inputs.h"

namespace toolinputs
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

    bool libraryReported(const char *text) const
    {
        return library_.errorsContain(text);
    }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
};

} // namespace toolinputs

#endif /* TIFF_TEST_TOOL_MEMORY_INPUT_H */
