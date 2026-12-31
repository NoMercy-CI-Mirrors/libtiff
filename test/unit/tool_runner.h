/*
 * Run a libtiff command-line tool as a child process, capturing its
 * standard output, standard error and exit status.  Header-only; used by
 * the unit_tool_* test programs.
 *
 * The output streams are redirected to temporary files rather than pipes,
 * so a tool may write any amount of output on either stream without
 * deadlocking the test.  On POSIX systems standard error is a pipe, which
 * is read until the tool closes it, so that a limit on the size of files
 * does not cut short the error messages; a single pipe cannot deadlock
 * either.  Under such a limit the tool's coverage counters are written to
 * a directory of the run's own, which is removed.  Standard input is the
 * null device, or for runToolWithStdin() and
 * runToolWithStdinRaw() a file which the test names.  The capture files are
 * created in the current working directory (the test program's build
 * directory under CTest), which is writable wherever the tests can run at
 * all, and are removed as soon as they are read.
 *
 * TIFFTEST_TOOLS_DIR must be defined by the build as the directory
 * holding the tool executables; toolPath() composes the full path (with
 * the .exe suffix on Windows).  A tool which has been split into modules
 * is built in a directory of its own, which the build names in
 * TIFFTEST_SPLIT_TOOL_DIRS: a string of <tool>=<directory> entries
 * separated by '|', with optional spaces around each separator.  Under
 * Autotools the entries may be libtool wrapper scripts, which execute
 * like any other program.
 */
#ifndef TIFF_TEST_TOOL_RUNNER_H
#define TIFF_TEST_TOOL_RUNNER_H

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
/* Keep windows.h from defining the min/max macros, which break
 * std::min/std::max in the suites that include this header. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#if TARGET_OS_OSX
/* Tools are started with posix_spawn() (see runTool()). */
#define TIFFTEST_SPAWNS_TOOLS 1
#include <spawn.h>
#endif
#endif
#endif

#if !defined(_WIN32) && !defined(__CYGWIN__)
/* The environment which a tool is started with; <unistd.h> does not declare
 * it everywhere (Cygwin's does). */
extern "C" char **environ;
#endif

namespace tifftest
{

struct ToolResult
{
    /* The tool's exit status; -1 when it did not run or did not exit
     * normally (see signalled). */
    int exitCode = -1;
    /* True when the child was terminated by a signal (POSIX only). */
    bool signalled = false;
    std::string output; /* captured standard output */
    std::string errors; /* captured standard error */
};

namespace internal
{

/* The directory given for `name` in `table`, a string in the form of
 * TIFFTEST_SPLIT_TOOL_DIRS, or an empty string when it has no entry for
 * that tool. */
inline std::string splitToolDir(const std::string &table,
                                const std::string &name)
{
    const char *const blank = " \t";
    std::string::size_type start = 0;
    while (start <= table.size())
    {
        std::string::size_type end = table.find('|', start);
        if (end == std::string::npos)
        {
            end = table.size();
        }
        const std::string::size_type first =
            table.find_first_not_of(blank, start);
        if (first < end && table.compare(first, name.size(), name) == 0 &&
            first + name.size() < end && table[first + name.size()] == '=')
        {
            const std::string::size_type dir = first + name.size() + 1;
            const std::string::size_type last =
                table.find_last_not_of(blank, end - 1);
            return last >= dir ? table.substr(dir, last - dir + 1)
                               : std::string();
        }
        start = end + 1;
    }
    return std::string();
}

} // namespace internal

/* The directory holding the tool executable `name` (or, with
 * TIFFTEST_TOOLS_BUNDLE, its application bundle): TIFFTEST_TOOLS_DIR,
 * except for the tools which are built in a directory of their own,
 * which TIFFTEST_SPLIT_TOOL_DIRS lists. */
inline std::string toolDir(const char *name)
{
#ifdef TIFFTEST_SPLIT_TOOL_DIRS
    std::string dir = internal::splitToolDir(TIFFTEST_SPLIT_TOOL_DIRS, name);
    if (!dir.empty())
    {
        return dir;
    }
#else
    (void)name;
#endif
    return TIFFTEST_TOOLS_DIR;
}

/* The full path of the tool executable `name`.  With
 * TIFFTEST_TOOLS_BUNDLE, each tool is an application bundle,
 * <name>.app/<name>, in its directory. */
inline std::string toolPath(const char *name)
{
    std::string path = toolDir(name);
    path += '/';
#ifdef TIFFTEST_TOOLS_BUNDLE
    path += name;
    path += ".app/";
#endif
    path += name;
#ifdef _WIN32
    path += ".exe";
#endif
    return path;
}

namespace internal
{

/* @p captured with each CRLF folded to LF: the tools write text to stdout
 * and stderr, which the Windows C runtime expands to CRLF line endings,
 * and the tests assert on the POSIX text. */
inline std::string foldLineEndings(std::string captured)
{
    std::string::size_type at = 0;
    while ((at = captured.find("\r\n", at)) != std::string::npos)
    {
        captured.erase(at, 1);
    }
    return captured;
}

/* With raw false, the capture is treated as text (foldLineEndings).  Raw
 * capture (runToolRaw) returns the bytes exactly as written, for tools
 * that emit binary output on stdout. */
inline std::string slurpAndRemove(const std::string &path, bool raw = false)
{
    std::ostringstream text;
    {
        std::ifstream in(path, std::ios::binary);
        text << in.rdbuf();
    }
    (void)std::remove(path.c_str());
    return raw ? text.str() : foldLineEndings(text.str());
}

/* A fresh name for a capture file in the current working directory. */
inline std::string captureName(const char *channel)
{
    static int counter = 0;
    std::ostringstream name;
#ifdef _WIN32
    const int pid = _getpid();
#else
    const long pid = static_cast<long>(getpid());
#endif
    name << "tool-" << channel << "-" << pid << "-" << ++counter << ".txt";
    return name.str();
}

#ifndef _WIN32
/* Everything that can be read from @p fd until its end. */
inline std::string readAll(int fd)
{
    std::string text;
    char buffer[4096];
    for (;;)
    {
        const ssize_t got = read(fd, buffer, sizeof(buffer));
        if (got > 0)
        {
            text.append(buffer, static_cast<size_t>(got));
        }
        else if (got == 0 || errno != EINTR)
        {
            return text;
        }
    }
}
#endif

} // namespace internal

#ifdef _WIN32

/* Quote one argument for a Windows command line (MSVCRT argv rules). */
inline std::string quoteArgument(const std::string &arg)
{
    if (!arg.empty() && arg.find_first_of(" \t\"") == std::string::npos)
    {
        return arg;
    }
    std::string quoted = "\"";
    size_t backslashes = 0;
    for (char c : arg)
    {
        if (c == '\\')
        {
            backslashes++;
            continue;
        }
        if (c == '"')
        {
            quoted.append(2 * backslashes + 1, '\\');
            backslashes = 0;
            quoted += '"';
            continue;
        }
        quoted.append(backslashes, '\\');
        backslashes = 0;
        quoted += c;
    }
    quoted.append(2 * backslashes, '\\');
    quoted += '"';
    return quoted;
}

/* Standard input is the file @p inputPath, or the null device when that is
 * empty.  A file which cannot be opened is a tool which could not be
 * started. */
inline ToolResult runTool(const std::string &exe,
                          const std::vector<std::string> &args,
                          bool rawStdout = false,
                          const std::string &inputPath = std::string())
{
    ToolResult result;
    const std::string outPath = internal::captureName("out");
    const std::string errPath = internal::captureName("err");

    std::string commandLine = quoteArgument(exe);
    for (const std::string &arg : args)
    {
        commandLine += ' ';
        commandLine += quoteArgument(arg);
    }

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;
    HANDLE hOut =
        CreateFileA(outPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE hErr =
        CreateFileA(errPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    /* A file is shared for reading, as the test may read it too. */
    HANDLE hIn =
        inputPath.empty()
            ? CreateFileA("NUL", GENERIC_READ, 0, &sa, OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL, nullptr)
            : CreateFileA(inputPath.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hOut == INVALID_HANDLE_VALUE || hErr == INVALID_HANDLE_VALUE ||
        hIn == INVALID_HANDLE_VALUE)
    {
        for (HANDLE handle : {hIn, hOut, hErr})
        {
            if (handle != INVALID_HANDLE_VALUE)
            {
                CloseHandle(handle);
            }
        }
        (void)std::remove(outPath.c_str());
        (void)std::remove(errPath.c_str());
        return result;
    }

    /* The child inherits only its three standard handles, not every
     * inheritable handle of the test process (such as the pipes ctest
     * reads the test's output from).  It is also detached from the
     * console: its standard handles are files, so it never needs one.
     * In the Windows containers used by CI the console is carried over
     * named pipes, and tools occasionally failed at startup with
     * STATUS_ILLEGAL_FUNCTION (0xC00000AF), a named pipe error. */
    HANDLE inherited[] = {hIn, hOut, hErr};
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    std::vector<char> attributeStorage(attributeSize);
    LPPROC_THREAD_ATTRIBUTE_LIST attributes =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
    const bool listInitialised =
        attributeSize > 0 &&
        InitializeProcThreadAttributeList(attributes, 1, 0, &attributeSize);
    const bool haveAttributes =
        listInitialised && UpdateProcThreadAttribute(
                               attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                               inherited, sizeof(inherited), nullptr, nullptr);

    STARTUPINFOEXA si;
    ZeroMemory(&si, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = hIn;
    si.StartupInfo.hStdOutput = hOut;
    si.StartupInfo.hStdError = hErr;
    si.lpAttributeList = haveAttributes ? attributes : nullptr;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    std::vector<char> mutableCommandLine(commandLine.begin(),
                                         commandLine.end());
    mutableCommandLine.push_back('\0');
    const BOOL created = CreateProcessA(
        exe.c_str(), mutableCommandLine.data(), nullptr, nullptr, TRUE,
        DETACHED_PROCESS |
            (haveAttributes ? EXTENDED_STARTUPINFO_PRESENT : DWORD{0}),
        nullptr, nullptr, &si.StartupInfo, &pi);
    if (listInitialised)
    {
        DeleteProcThreadAttributeList(attributes);
    }
    CloseHandle(hIn);
    CloseHandle(hOut);
    CloseHandle(hErr);
    if (created)
    {
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 0;
        if (GetExitCodeProcess(pi.hProcess, &code))
        {
            result.exitCode = static_cast<int>(code);
        }
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    result.output = internal::slurpAndRemove(outPath, rawStdout);
    result.errors = internal::slurpAndRemove(errPath);
    return result;
}

#else /* POSIX */

namespace internal
{

/* A new, empty directory for one run of a tool, made here under the system's
 * directory for temporary files with a name which mkdtemp() reserves; empty
 * when that directory cannot be found or the new one cannot be made. */
inline std::string reserveCoverageDir()
{
    std::error_code error;
    const std::filesystem::path temporary =
        std::filesystem::temp_directory_path(error);
    if (error)
    {
        return std::string();
    }
    std::string name = (temporary / "tifftest-coverage-XXXXXX").string();
    return mkdtemp(name.data()) != nullptr ? name : std::string();
}

/* The environment of this process, except that a coverage runtime is told to
 * write below @p dir: GCOV_PREFIX for gcov instrumentation, LLVM_PROFILE_FILE
 * for Clang's source-based coverage.  GCOV_ERROR_FILE keeps what GCC's runtime
 * says of a counter file which the limit stops off the standard error. */
inline std::vector<std::string>
environmentWritingCoverageTo(const std::string &dir)
{
    const std::string gcov = "GCOV_PREFIX=";
    const std::string llvm = "LLVM_PROFILE_FILE=";
    const std::string errors = "GCOV_ERROR_FILE=";
    std::vector<std::string> variables;
    for (char **entry = environ; *entry != nullptr; entry++)
    {
        const std::string variable = *entry;
        if (variable.compare(0, gcov.size(), gcov) != 0 &&
            variable.compare(0, llvm.size(), llvm) != 0 &&
            variable.compare(0, errors.size(), errors) != 0)
        {
            variables.push_back(variable);
        }
    }
    variables.push_back(gcov + dir);
    variables.push_back(llvm + dir + "/default.profraw");
    variables.push_back(errors + "/dev/null");
    return variables;
}

#ifdef TIFFTEST_SPAWNS_TOOLS
/* Start @p exe with the environment @p envp, the standard descriptors
 * @p inFd, @p outFd and @p errFd, the null device for an @p inFd below 0.
 * @p errReadFd, the read end of the pipe which @p errFd writes, is closed in
 * the tool.  On failure return -1 and set @p exitCode to 126 when
 * @p fileSizeLimit cannot be set, and to 127 when the program cannot be
 * started. */
inline pid_t spawnTool(const std::string &exe, char *const *argv,
                       char *const *envp, int inFd, int outFd, int errFd,
                       int errReadFd, size_t fileSizeLimit, int &exitCode)
{
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0)
    {
        exitCode = 127;
        return -1;
    }
    int failed = inFd < 0 ? posix_spawn_file_actions_addopen(
                                &actions, 0, "/dev/null", O_RDONLY, 0)
                          : posix_spawn_file_actions_adddup2(&actions, inFd, 0);
    failed |= posix_spawn_file_actions_adddup2(&actions, outFd, 1);
    failed |= posix_spawn_file_actions_adddup2(&actions, errFd, 2);
    /* The tool keeps only its three standard descriptors. */
    for (const int fd : {inFd, outFd, errFd, errReadFd})
    {
        if (fd > 2)
        {
            failed |= posix_spawn_file_actions_addclose(&actions, fd);
        }
    }

    /* The child inherits the limit and the ignored signal, under which a
     * write past the limit fails with EFBIG.  Set them here for the time of
     * the call, in which this process writes no file. */
    struct rlimit before = {};
    void (*handler)(int) = SIG_DFL;
    if (fileSizeLimit != 0)
    {
        struct rlimit limit = {};
        handler = signal(SIGXFSZ, SIG_IGN);
        if (handler == SIG_ERR || getrlimit(RLIMIT_FSIZE, &before) != 0)
        {
            failed = 1;
            exitCode = 126;
        }
        else
        {
            limit = before;
            limit.rlim_cur = static_cast<rlim_t>(fileSizeLimit);
            if (setrlimit(RLIMIT_FSIZE, &limit) != 0)
            {
                failed = 1;
                exitCode = 126;
            }
        }
    }

    pid_t pid = -1;
    if (failed == 0 &&
        posix_spawn(&pid, exe.c_str(), &actions, nullptr, argv, envp) != 0)
    {
        pid = -1;
    }
    if (pid < 0 && exitCode != 126)
    {
        exitCode = 127;
    }

    if (fileSizeLimit != 0 && handler != SIG_ERR)
    {
        if (exitCode != 126)
        {
            (void)setrlimit(RLIMIT_FSIZE, &before);
        }
        (void)signal(SIGXFSZ, handler);
    }
    posix_spawn_file_actions_destroy(&actions);
    return pid;
}
#endif

} // namespace internal

/* A @p fileSizeLimit other than 0 is the largest size, in bytes, of any
 * file the tool can write, including the file that captures its standard
 * output, but not its standard error, which is a pipe.  The pipe is read to
 * its end, so the run waits until every process which holds the tool's
 * standard error has exited, not for the tool alone.  The limit would also
 * cut short the counter files which an instrumented tool writes as it exits,
 * so a coverage runtime is told to write them to a directory which is created
 * new for the run, and which is removed after it: a limited run adds nothing
 * to the coverage.  Standard input is the file @p inputPath, or the null
 * device when that is empty.  A file or pipe which cannot be opened, or under
 * a limit a coverage directory which cannot be made, is a setup failure: the
 * result is that of a tool which could not be started. */
inline ToolResult runTool(const std::string &exe,
                          const std::vector<std::string> &args,
                          bool rawStdout = false, size_t fileSizeLimit = 0,
                          const std::string &inputPath = std::string())
{
    ToolResult result;
    const std::string outPath = internal::captureName("out");
    const int outFd = open(outPath.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
    const int inFd = inputPath.empty() ? -1 : open(inputPath.c_str(), O_RDONLY);
    int errPipe[2] = {-1, -1};
    const std::string coverageDir =
        fileSizeLimit == 0 ? std::string() : internal::reserveCoverageDir();
    if (outFd < 0 || (!inputPath.empty() && inFd < 0) ||
        (fileSizeLimit != 0 && coverageDir.empty()) || pipe(errPipe) != 0)
    {
        if (outFd >= 0)
        {
            close(outFd);
        }
        if (inFd >= 0)
        {
            close(inFd);
        }
        (void)std::remove(outPath.c_str());
        if (!coverageDir.empty())
        {
            std::error_code ignored;
            std::filesystem::remove_all(coverageDir, ignored);
        }
        return result;
    }

    /* Built here, as the child of a fork must not allocate. */
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(exe.c_str()));
    for (const std::string &arg : args)
    {
        argv.push_back(const_cast<char *>(arg.c_str()));
    }
    argv.push_back(nullptr);
    std::vector<std::string> variables;
    std::vector<char *> limitedEnvp;
    if (fileSizeLimit != 0)
    {
        variables = internal::environmentWritingCoverageTo(coverageDir);
        for (const std::string &variable : variables)
        {
            limitedEnvp.push_back(const_cast<char *>(variable.c_str()));
        }
        limitedEnvp.push_back(nullptr);
    }
    char *const *const envp = fileSizeLimit != 0 ? limitedEnvp.data() : environ;

#ifdef TIFFTEST_SPAWNS_TOOLS
    /* fork() runs the handlers of the system libraries in the child, which
     * allocate.  Under AddressSanitizer on macOS the child is then sometimes
     * killed inside fork(), on a lock of the sanitizer.  posix_spawn() runs
     * no such handlers. */
    const pid_t pid =
        internal::spawnTool(exe, argv.data(), envp, inFd, outFd, errPipe[1],
                            errPipe[0], fileSizeLimit, result.exitCode);
#else
    /* Called through a pointer which the compiler cannot see through: in a
     * coverage build GCC replaces a direct call of execve() with one of its
     * own, which first writes the counters of this process.  In the child
     * that write would be under the file size limit, would report its failure
     * on what is by then the tool's standard error, and could leave a counter
     * file of the test program cut short. */
    int (*volatile const startTool)(const char *, char *const *,
                                    char *const *) = execve;
    const pid_t pid = fork();
    if (pid == 0)
    {
        const int stdinFd =
            inputPath.empty() ? open("/dev/null", O_RDONLY) : inFd;
        if (stdinFd >= 0)
        {
            dup2(stdinFd, 0);
        }
        dup2(outFd, 1);
        dup2(errPipe[1], 2);
        /* The tool keeps only its three standard descriptors. */
        for (const int fd : {stdinFd, outFd, errPipe[0], errPipe[1]})
        {
            if (fd > 2)
            {
                close(fd);
            }
        }
        if (fileSizeLimit != 0)
        {
            /* A write past the limit raises SIGXFSZ, or fails with EFBIG
             * when the signal is ignored, which exec preserves. */
            struct rlimit limit;
            limit.rlim_cur = static_cast<rlim_t>(fileSizeLimit);
            limit.rlim_max = static_cast<rlim_t>(fileSizeLimit);
            if (signal(SIGXFSZ, SIG_IGN) == SIG_ERR ||
                setrlimit(RLIMIT_FSIZE, &limit) != 0)
            {
                _exit(126);
            }
        }
        startTool(exe.c_str(), argv.data(), envp);
        _exit(127); /* exec failed */
    }
#endif
    close(outFd);
    close(errPipe[1]);
    if (inFd >= 0)
    {
        close(inFd);
    }
    if (pid > 0)
    {
        result.errors =
            internal::foldLineEndings(internal::readAll(errPipe[0]));
        int status = 0;
        if (waitpid(pid, &status, 0) == pid)
        {
            if (WIFEXITED(status))
            {
                result.exitCode = WEXITSTATUS(status);
            }
            else if (WIFSIGNALED(status))
            {
                result.signalled = true;
            }
        }
    }
    close(errPipe[0]);
    result.output = internal::slurpAndRemove(outPath, rawStdout);
    if (!coverageDir.empty())
    {
        std::error_code ignored;
        std::filesystem::remove_all(coverageDir, ignored);
    }
    return result;
}

#endif

/* Run the tool called `name` from the build's tool directory. */
inline ToolResult runTool(const char *name,
                          const std::vector<std::string> &args)
{
    return runTool(toolPath(name), args);
}

/* As runTool, but the captured stdout keeps its bytes exactly as the
 * tool wrote them (no CRLF folding), for binary output such as PDF. */
inline ToolResult runToolRaw(const char *name,
                             const std::vector<std::string> &args)
{
    return runTool(toolPath(name), args, true);
}

namespace internal
{

/* runToolWithStdin() and runToolWithStdinRaw() for the executable @p exe. */
inline ToolResult runWithStdin(const std::string &exe,
                               const std::vector<std::string> &args,
                               const std::string &inputPath, bool rawStdout)
{
    /* An empty path means the null device to runTool(). */
    if (inputPath.empty())
    {
        return ToolResult();
    }
#ifdef _WIN32
    return runTool(exe, args, rawStdout, inputPath);
#else
    return runTool(exe, args, rawStdout, 0, inputPath);
#endif
}

} // namespace internal

/* As runTool, but the tool reads the file @p inputPath as its standard
 * input.  When that cannot be opened the tool is not run, and the result is
 * that of a tool that could not be started. */
inline ToolResult runToolWithStdin(const char *name,
                                   const std::vector<std::string> &args,
                                   const std::string &inputPath)
{
    return internal::runWithStdin(toolPath(name), args, inputPath, false);
}

/* As runToolWithStdin, but the captured stdout keeps its bytes exactly as
 * the tool wrote them, as with runToolRaw. */
inline ToolResult runToolWithStdinRaw(const char *name,
                                      const std::vector<std::string> &args,
                                      const std::string &inputPath)
{
    return internal::runWithStdin(toolPath(name), args, inputPath, true);
}

/* Whether runToolWithFileSizeLimit() can limit file sizes here. */
inline constexpr bool canLimitFileSize()
{
#if defined(_WIN32) || defined(__CYGWIN__)
    // Cygwin rejects attempts to lower RLIMIT_FSIZE with EINVAL.
    return false;
#else
    return true;
#endif
}

/* As runTool, but writing more than @p limit bytes (at least 1) to any
 * file fails, as it does when the disk is full.  Standard error is not
 * limited.  Where there is no such limit (canLimitFileSize() is false) the
 * tool is not run, and the result is that of a tool that could not be
 * started. */
inline ToolResult runToolWithFileSizeLimit(const char *name,
                                           const std::vector<std::string> &args,
                                           size_t limit)
{
#if defined(_WIN32) || defined(__CYGWIN__)
    (void)name;
    (void)args;
    (void)limit;
    return ToolResult();
#else
    return runTool(toolPath(name), args, false, limit);
#endif
}

} // namespace tifftest

#endif /* TIFF_TEST_TOOL_RUNNER_H */
