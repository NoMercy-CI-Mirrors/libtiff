/*
 * A directory, as an input which opens, has a size and cannot be read.  Both
 * the child-process tests and the in-process tests can include this header.
 * There is none on Windows, where a directory does not open as a file.
 */
#ifndef TIFF_TEST_TOOL_UNREADABLE_INPUT_H
#define TIFF_TEST_TOOL_UNREADABLE_INPUT_H

#ifndef _WIN32

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <sys/stat.h>
#include <sys/types.h>

#include <gtest/gtest.h>

namespace tifftest
{

/* The size which stat() reports for the directory @p path.  A test which
 * reads a directory as an input needs one which is not 0, and some file
 * systems, and Cygwin, report 0.  A failure of stat() is a test failure. */
inline off_t directorySize(const std::string &path)
{
    struct stat status = {};
    if (::stat(path.c_str(), &status) != 0)
    {
        ADD_FAILURE() << "cannot stat " << path;
        return 0;
    }
    return status.st_size;
}

/* The directory @p path, made with the object and removed with it.  It holds
 * files, so that its size is at least the 40 samples of the smallest image
 * which the size guess of raw2tiff accepts, also on file systems whose
 * directory size grows with the entries.  A test skips when skipReason() is
 * not empty: the size is then below @p minimum. */
class UnreadableDirectory
{
  public:
    explicit UnreadableDirectory(const std::string &path, off_t minimum = 1)
        : path_(path)
    {
        std::error_code ec;
        std::filesystem::create_directory(path_, ec);
        for (size_t i = 0; i < files_.size(); i++)
        {
            files_[i] = path_ / ("file" + std::to_string(i));
            std::ofstream file(files_[i]);
            if (!(file << 'x'))
            {
                ADD_FAILURE() << "cannot fill " << path;
                break;
            }
        }
        const off_t size = directorySize(path);
        if (size < minimum)
        {
            reason_ = "the size of the directory is " + std::to_string(size);
            if (minimum > 1)
            {
                reason_ += ", less than the " + std::to_string(minimum) +
                           " bytes asked for";
            }
        }
    }
    UnreadableDirectory(const UnreadableDirectory &) = delete;
    UnreadableDirectory &operator=(const UnreadableDirectory &) = delete;
    ~UnreadableDirectory()
    {
        /* The names are held as paths, so that removal cannot throw. */
        std::error_code ec;
        for (const std::filesystem::path &file : files_)
        {
            std::filesystem::remove(file, ec);
        }
        std::filesystem::remove(path_, ec);
    }

    const std::string &skipReason() const { return reason_; }

  private:
    const std::filesystem::path path_;
    std::array<std::filesystem::path, 40> files_;
    std::string reason_;
};

} // namespace tifftest

#endif /* !_WIN32 */

#endif /* TIFF_TEST_TOOL_UNREADABLE_INPUT_H */
