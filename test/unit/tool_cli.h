/*
 * Shared assertions for the command-line argument tests of the
 * unit_tool_* suites.  Header-only; include after tool_runner.h.
 *
 * Each tool suite checks the rows of the standard argument matrix that
 * apply to its tool: no arguments, a help option, an unknown option, an
 * option missing its value, an invalid option value, too few or too many
 * operands, a missing or non-TIFF input, and an output that cannot be
 * created.  The usual contract is usage text on stderr and a non-zero
 * exit status for a bad command line, and usage text on stdout with exit
 * status 0 for an explicit help request.  The tests characterise what
 * each tool does; where a tool departs from that contract the test pins
 * the current behaviour and says so in a comment.
 *
 * Every helper also requires that the tool exited normally rather than
 * being killed by a signal, so a crash on a bad command line always fails
 * the test.
 */

#ifndef TIFF_TEST_TOOL_CLI_H
#define TIFF_TEST_TOOL_CLI_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <sys/types.h>
#endif

#include "tiffio.h"
#include "tool_codecs.h"
#include "tool_runner.h"
#include "tool_unreadable_input.h"

namespace tifftest
{

/* A captured output stream of a tool run. */
enum class Stream
{
    Out, /* standard output */
    Err  /* standard error */
};

inline bool contains(const std::string &text, const std::string &phrase)
{
    return text.find(phrase) != std::string::npos;
}

/* The number of times @p piece, which is not empty, occurs in @p text,
 * without overlap. */
inline size_t countOf(const std::string &text, const std::string &piece)
{
    size_t count = 0;
    for (size_t pos = text.find(piece); pos != std::string::npos;
         pos = text.find(piece, pos + piece.size()))
    {
        count++;
    }
    return count;
}

inline bool fileExists(const std::string &path)
{
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

/* @p errors carries a getopt diagnostic naming option @p letter.  The
 * wording is the C library's: BSD libc and libtiff's port/getopt.c write
 * "... -- X", glibc "... -- 'X'", and musl "...: X". */
inline bool getoptMentions(const std::string &errors, char letter)
{
    return contains(errors, std::string("-- ") + letter + "\n") ||
           contains(errors, std::string("-- '") + letter + "'") ||
           contains(errors, std::string(": ") + letter + "\n");
}

/* The tool could not be started at all: on Windows the loader reports
 * STATUS_DLL_NOT_FOUND (0xC0000135) as the exit status when a DLL the
 * executable needs is missing.  Never true elsewhere. */
inline bool failedToLoad(const ToolResult &r)
{
#ifdef _WIN32
    return !r.signalled && static_cast<unsigned>(r.exitCode) == 0xC0000135u;
#else
    (void)r;
    return false;
#endif
}

/* Create a FIFO (named pipe) at @p path, standing in for an output that is
 * not a regular file, such as /dev/null.  False where FIFOs are not
 * available (Windows) or on failure. */
inline bool makeFifo(const std::string &path)
{
#ifdef _WIN32
    (void)path;
    return false;
#else
    return ::mkfifo(path.c_str(), 0600) == 0;
#endif
}

/* @p path exists and is a FIFO. */
inline bool isFifo(const std::string &path)
{
    std::error_code ec;
    return std::filesystem::is_fifo(path, ec);
}

/* Wait, for up to five seconds, until the file @p path can be written anew,
 * which leaves it empty.  Windows refuses to truncate a file which another
 * process still has open or mapped, and under Cygwin a tool which has just
 * exited can hold its input for a moment after waitpid() has returned: a
 * test which writes a file again straight after running a tool on it would
 * fail now and then with "Permission denied".  Opening the file for update
 * is not refused then, so the truncation itself is tried.  Elsewhere this
 * does nothing. */
inline void waitUntilReplaceable(const std::string &path)
{
#if defined(_WIN32) || defined(__CYGWIN__)
    for (int attempt = 0; attempt < 100; attempt++)
    {
        std::FILE *probe = std::fopen(path.c_str(), "wb");
        if (probe != nullptr)
        {
            std::fclose(probe);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
#else
    (void)path;
#endif
}

/* Write @p text to @p path (binary mode); false on failure. */
inline bool writeTextFile(const std::string &path, const std::string &text)
{
    waitUntilReplaceable(path);
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (f == nullptr)
    {
        return false;
    }
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok;
}

/* @p path can be opened for reading.  A test which has taken the read
 * permission from a file asks this, as the superuser, and a process with a
 * privilege which overrides the permissions, can open it all the same. */
inline bool canBeRead(const std::string &path)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (f == nullptr)
    {
        return false;
    }
    (void)std::fclose(f);
    return true;
}

/* The contents of @p path; empty when it cannot be read. */
inline std::string readFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/* Write @p bytes to @p path; a failure is a fatal test failure. */
inline void writeBytes(const std::string &path,
                       const std::vector<uint8_t> &bytes)
{
    ASSERT_TRUE(writeTextFile(path, std::string(bytes.begin(), bytes.end())))
        << path;
}

/* The command line @p args for a tool that compresses its output with
 * PackBits by default.  When the build has PackBits they are returned
 * unchanged, so that the default is tested.  Otherwise "-c none" is put in
 * front, so that the tool can still write its output; a later -c option in
 * @p args overrides it. */
inline std::vector<std::string>
withoutMissingPackBits(const std::vector<std::string> &args)
{
    if (TIFFIsCODECConfigured(COMPRESSION_PACKBITS))
    {
        return args;
    }
    std::vector<std::string> all = {"-c", "none"};
    for (const std::string &arg : args)
    {
        all.push_back(arg);
    }
    return all;
}

namespace internal
{

inline std::string describeRun(const ToolResult &r)
{
    std::string text = "exit status " + std::to_string(r.exitCode);
    if (r.signalled)
    {
        text += " (killed by a signal)";
    }
    text += "\n--- stdout ---\n" + r.output;
    text += "\n--- stderr ---\n" + r.errors;
    return text;
}

} // namespace internal

/*
 * The whole of a run: the tool exited normally with @p exitCode, having
 * written exactly @p output on stdout and @p errors on stderr.
 */
inline testing::AssertionResult ranExactly(const ToolResult &r, int exitCode,
                                           const std::string &output,
                                           const std::string &errors)
{
    if (r.signalled || r.exitCode != exitCode || r.output != output ||
        r.errors != errors)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n--- stdout ---\n"
               << output << "\n--- stderr ---\n"
               << errors << "\n=== got " << internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/*
 * The tool printed its usage text (identified by @p marker) on @p where,
 * nothing on the other stream, and exited normally with @p exitCode.
 */
inline testing::AssertionResult showsUsage(const ToolResult &r, int exitCode,
                                           Stream where,
                                           const std::string &marker)
{
    const std::string &chosen = where == Stream::Out ? r.output : r.errors;
    const std::string &other = where == Stream::Out ? r.errors : r.output;
    const char *chosenName = where == Stream::Out ? "stdout" : "stderr";
    const char *otherName = where == Stream::Out ? "stderr" : "stdout";
    if (r.signalled)
    {
        return testing::AssertionFailure()
               << "the tool was killed by a signal\n"
               << internal::describeRun(r);
    }
    if (r.exitCode != exitCode)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n"
               << internal::describeRun(r);
    }
    if (!contains(chosen, marker))
    {
        return testing::AssertionFailure()
               << "\"" << marker << "\" not found on " << chosenName << "\n"
               << internal::describeRun(r);
    }
    if (!other.empty())
    {
        return testing::AssertionFailure()
               << "expected nothing on " << otherName << "\n"
               << internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/*
 * The tool exited normally with @p exitCode and wrote @p stderrMarker on
 * stderr.  Standard output is not checked.
 */
inline testing::AssertionResult failsWith(const ToolResult &r, int exitCode,
                                          const std::string &stderrMarker)
{
    if (r.signalled)
    {
        return testing::AssertionFailure()
               << "the tool was killed by a signal\n"
               << internal::describeRun(r);
    }
    if (r.exitCode != exitCode)
    {
        return testing::AssertionFailure()
               << "expected exit status " << exitCode << "\n"
               << internal::describeRun(r);
    }
    if (!contains(r.errors, stderrMarker))
    {
        return testing::AssertionFailure()
               << "\"" << stderrMarker << "\" not found on stderr\n"
               << internal::describeRun(r);
    }
    return testing::AssertionSuccess();
}

/*
 * @p tool, run with @p args to write @p out, reports a write that fails
 * part way through @p out, as it does when the disk is full.  The tool is
 * run without a limit to find the size of @p out, then with the size of
 * files limited to seven bytes, to half of that size, and to one byte less
 * than it.  Not even the header of a TIFF file fits in seven bytes, so
 * the output of a tool that writes one cannot be opened.  Only the last
 * write reaches the third limit; for many tools TIFFClose() would make
 * that write, and could not report that it failed.  Each limited run
 * must exit normally with status 1, write something on stderr, and remove
 * @p out unless @p keepsOutput.  Requires canLimitFileSize().
 */
inline testing::AssertionResult
reportsFailedWrites(const char *tool, const std::vector<std::string> &args,
                    const std::string &out, bool keepsOutput = false)
{
    const ToolResult full = runTool(tool, args);
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(out, ec);
    constexpr std::uintmax_t partOfHeader = 7;
    if (full.exitCode != 0 || ec || size / 2 <= partOfHeader)
    {
        return testing::AssertionFailure()
               << "the run without a limit did not write an image to " << out
               << "\n"
               << internal::describeRun(full);
    }
    for (const std::uintmax_t limit : {partOfHeader, size / 2, size - 1})
    {
        std::filesystem::remove(out, ec);
        const ToolResult r =
            runToolWithFileSizeLimit(tool, args, static_cast<size_t>(limit));
        if (r.signalled || r.exitCode != 1 || r.errors.empty())
        {
            return testing::AssertionFailure()
                   << "expected exit status 1 and an error message when only "
                   << limit << " of " << size << " bytes can be written\n"
                   << internal::describeRun(r);
        }
        if (fileExists(out) != keepsOutput)
        {
            return testing::AssertionFailure()
                   << out << (keepsOutput ? " was removed" : " was left behind")
                   << " when only " << limit << " of " << size
                   << " bytes could be written\n"
                   << internal::describeRun(r);
        }
    }
    return testing::AssertionSuccess();
}

/*
 * Copy the TIFF @p source to @p dest byte for byte, then give the first
 * directory of @p dest a WhitePoint of (@p x, @p y), as
 * `tiffset -s WhitePoint x y` would.  False on any failure.
 */
inline bool copyWithWhitePoint(const std::string &source,
                               const std::string &dest, float x, float y)
{
    std::error_code ec;
    if (!std::filesystem::copy_file(
            source, dest, std::filesystem::copy_options::overwrite_existing,
            ec))
    {
        return false;
    }
    TIFF *tif = TIFFOpen(dest.c_str(), "r+");
    if (tif == nullptr)
    {
        return false;
    }
    float white[2] = {x, y};
    const bool ok = TIFFSetField(tif, TIFFTAG_WHITEPOINT, white) == 1 &&
                    TIFFRewriteDirectory(tif) == 1;
    TIFFClose(tif);
    return ok;
}

/* Read the WhitePoint of the current directory of @p tif into @p x and
 * @p y; false when the tag is absent. */
inline bool readWhitePoint(TIFF *tif, float &x, float &y)
{
    float *white = nullptr;
    if (TIFFGetField(tif, TIFFTAG_WHITEPOINT, &white) != 1 || white == nullptr)
    {
        return false;
    }
    x = white[0];
    y = white[1];
    return true;
}

/*
 * Scratch file names for one test.  add() removes any file left under the
 * name by an earlier run, so an "output not created" check cannot pass on
 * a stale file, and the destructor removes every registered file however
 * the test ends.
 */
class ScratchFiles
{
  public:
    ScratchFiles() = default;
    ScratchFiles(const ScratchFiles &) = delete;
    ScratchFiles &operator=(const ScratchFiles &) = delete;

    ~ScratchFiles()
    {
        /* The names are held as paths, so that removal cannot throw. */
        for (const std::filesystem::path &name : names_)
        {
            std::error_code ec;
            std::filesystem::remove(name, ec);
        }
    }

    /* Remove @p name if it exists, register it, and return it. */
    std::string add(const std::string &name)
    {
        std::error_code ec;
        std::filesystem::remove(name, ec);
        names_.push_back(name);
        return name;
    }

  private:
    std::vector<std::filesystem::path> names_;
};

/*
 * The scratch files of one test, removed when it ends.  Their names are
 * @p prefix followed by the suite name, the test name and the name asked
 * for, so that no two tests share one.
 */
class ScratchNames
{
  public:
    explicit ScratchNames(std::string prefix) : prefix_(std::move(prefix)) {}

    /* The name ending in @p suffix, of a file which does not exist yet. */
    std::string name(const std::string &suffix)
    {
        const testing::TestInfo *info =
            testing::UnitTest::GetInstance()->current_test_info();
        std::string test =
            std::string(info->test_suite_name()) + "_" + info->name();
        /* A parameterized test's names hold slashes. */
        for (char &c : test)
        {
            if (c == '/')
            {
                c = '_';
            }
        }
        return files_.add(prefix_ + test + "_" + suffix);
    }

  private:
    std::string prefix_;
    ScratchFiles files_;
};

} // namespace tifftest

#endif /* TIFF_TEST_TOOL_CLI_H */
