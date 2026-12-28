/*
 * A scratch file for the in-process tests of the functions of a tool which
 * read a file.  The test writes it, opens it as the tool does and closes it
 * before the object goes.
 *
 * The command-line suites use ScratchNames of tool_cli.h.  That header includes
 * tool_runner.h, which needs the location of the tools, and the in-process
 * tests run none.
 */
#ifndef TIFF_TEST_TOOL_SCRATCH_FILE_H
#define TIFF_TEST_TOOL_SCRATCH_FILE_H

#include <cstdio>
#include <string>

#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace toolscratch
{

/* A file in the current directory, removed with the object.  Its name starts
 * with the prefix given, ends with the suffix, and is unique to the process
 * and the object. */
class ScratchFile
{
  public:
    explicit ScratchFile(const std::string &prefix,
                         const std::string &suffix = std::string())
    {
        static int counter = 0;
#ifdef _WIN32
        const long pid = static_cast<long>(_getpid());
#else
        const long pid = static_cast<long>(getpid());
#endif
        path_ = prefix + std::to_string(pid) + "-" + std::to_string(++counter) +
                suffix;
    }
    ~ScratchFile() { (void)std::remove(path_.c_str()); }
    ScratchFile(const ScratchFile &) = delete;
    ScratchFile &operator=(const ScratchFile &) = delete;

    const std::string &path() const { return path_; }

    /* Replace the file with one which holds @p content; false on failure. */
    bool write(const std::string &content) const
    {
        std::FILE *f = std::fopen(path_.c_str(), "wb");
        if (f == nullptr)
        {
            return false;
        }
        const bool ok =
            std::fwrite(content.data(), 1, content.size(), f) == content.size();
        return std::fclose(f) == 0 && ok;
    }

  private:
    std::string path_;
};

/* A descriptor of a file opened as a tool which reads with read() opens it,
 * closed with the object: for reading and in binary mode, unless @p flags says
 * otherwise.  get() is negative when the file did not open. */
class Descriptor
{
  public:
#ifdef _WIN32
    static constexpr int kRead = _O_RDONLY | _O_BINARY;

    explicit Descriptor(const std::string &path, int flags = kRead)
        : fd_(_open(path.c_str(), flags))
    {
    }
#else
    static constexpr int kRead = O_RDONLY;

    explicit Descriptor(const std::string &path, int flags = kRead)
        : fd_(open(path.c_str(), flags))
    {
    }
#endif
    ~Descriptor()
    {
        if (fd_ >= 0)
        {
#ifdef _WIN32
            (void)_close(fd_);
#else
            (void)::close(fd_);
#endif
        }
    }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;

    int get() const { return fd_; }

  private:
    const int fd_;
};

} // namespace toolscratch

#endif /* TIFF_TEST_TOOL_SCRATCH_FILE_H */
