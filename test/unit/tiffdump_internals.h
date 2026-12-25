/*
 * Shared fixtures for the in-process tests of the tiffdump modules
 * (test_tool_tiffdump_internals*.cpp), which link the tool_tiffdump library.
 * Everything here is header-only; the program is one, and the test files
 * include it once each.
 *
 * The tool keeps its options and the state of the file being dumped in
 * file-scope variables.  Every test uses a fixture derived from
 * TiffdumpState, which gives each of them its start-up value before and
 * after the test.  The variables and their start-up values are listed once,
 * in TIFFDUMP_STATE; TiffdumpInternalsState (in
 * test_tool_tiffdump_internals.cpp) checks the list against the tool.
 *
 * The list leaves out one variable, the header buffer "hdr" of dump.c, which
 * is static and so cannot be reached from here.  It holds nothing between
 * calls: tiffdump_dump() reads into it every member which it then uses, and
 * exits if it cannot.
 */

#ifndef TIFFDUMP_INTERNALS_H
#define TIFFDUMP_INTERNALS_H

#ifdef _WIN32
/* tiffio.h can include windows.h, which is to define no min or max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#ifdef _WIN32
#include <io.h>
#endif

#include "tiff_test_support.h"
#include "tiffdump.h"
#include "tiffdump_format.h"

/* X(name, start-up value) for every variable which tiffdump.h declares. */
#define TIFFDUMP_STATE(X)                                                      \
    X(tiffdump_appname, static_cast<char *>(nullptr))                          \
    X(tiffdump_curfile, static_cast<char *>(nullptr))                          \
    X(tiffdump_swabflag, 0)                                                    \
    X(tiffdump_bigendian, 0)                                                   \
    X(tiffdump_bigtiff, 0)                                                     \
    X(tiffdump_maxitems, static_cast<uint32_t>(24))                            \
    X(tiffdump_hex_mode, 0U)

namespace tiffdumptool
{

using tifftest::capture;
using tifftest::Output;

inline void resetState()
{
#define TIFFDUMP_RESET(name, value) name = value;
    TIFFDUMP_STATE(TIFFDUMP_RESET)
#undef TIFFDUMP_RESET
}

/* What tiffdump_bigendian holds once main() has set it. */
inline int hostIsBigEndian()
{
    const uint16_t one = 1;
    return *reinterpret_cast<const uint8_t *>(&one) == 0;
}

struct FileCloser
{
    void operator()(FILE *file) const { std::fclose(file); }
};
using FilePtr = std::unique_ptr<FILE, FileCloser>;

/* Everything which @p call writes to the stream it is given. */
template <typename Call> std::string written(const Call &call)
{
    const FilePtr file(tifftest::openScratchFile());
    if (file == nullptr)
    {
        ADD_FAILURE() << "no scratch file";
        return {};
    }
    call(file.get());
    if (std::fseek(file.get(), 0, SEEK_SET) != 0)
    {
        ADD_FAILURE() << "cannot read the scratch file";
        return {};
    }
    std::string text;
    for (int c = std::fgetc(file.get()); c != EOF; c = std::fgetc(file.get()))
    {
        text += static_cast<char>(c);
    }
    return text;
}

/*
 * The tool's start-up state, with what main() sets before it dumps a file,
 * and an input in an anonymous scratch file, which the tool reads through
 * its descriptor and which is deleted when the test ends.
 */
class TiffdumpState : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        resetState();
        tiffdump_bigendian = hostIsBigEndian();
        tiffdump_curfile = name_;
    }
    void TearDown() override
    {
        file_.reset();
        resetState();
    }

    /* Make @p bytes the input and return its descriptor, or -1. */
    int openInput(const Bytes &bytes)
    {
        file_.reset(tifftest::openScratchFile());
        if (file_ == nullptr ||
            (!bytes.empty() && std::fwrite(bytes.data(), 1, bytes.size(),
                                           file_.get()) != bytes.size()) ||
            std::fflush(file_.get()) != 0)
        {
            ADD_FAILURE() << "cannot write the scratch file";
            return -1;
        }
#ifdef _WIN32
        return _fileno(file_.get());
#else
        return fileno(file_.get());
#endif
    }

    /* What tiffdump_dump() writes about @p bytes, given the state which
     * main() resets for each file. */
    Output dumped(const Bytes &bytes, uint64_t diroff = 0)
    {
        const int fd = openInput(bytes);
        if (fd < 0)
        {
            return {};
        }
        tiffdump_swabflag = 0;
        tiffdump_bigtiff = 0;
        return capture([fd, diroff] { tiffdump_dump(fd, diroff); });
    }

    /* The name the tool's diagnostics give the input. */
    char name_[16] = "scratch.tif";
    FilePtr file_;
};

} // namespace tiffdumptool

#endif /* TIFFDUMP_INTERNALS_H */
