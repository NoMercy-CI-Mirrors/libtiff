/*
 * Whether the tests are built with a sanitizer, and whether those which need
 * much memory were asked for, shared by the child-process and the in-process
 * tests of the tools.  A file which uses
 * SKIP_UNLESS_ALLOCATION_CAN_FAIL() includes <gtest/gtest.h> and "tiffio.h",
 * and one which uses SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED() includes
 * <gtest/gtest.h>.
 */
#ifndef TIFF_TEST_TOOL_SANITIZERS_H
#define TIFF_TEST_TOOL_SANITIZERS_H

#include <cstdlib>
#include <string>

/* Sanitizers abort on an allocation which is too large for them instead of
 * returning NULL.  GCC names them with macros, Clang with __has_feature(). */
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_HWADDRESS__) ||        \
    defined(__SANITIZE_THREAD__)
#define TIFFTEST_SANITIZER_ALLOCATOR 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(hwaddress_sanitizer) ||  \
    __has_feature(memory_sanitizer) || __has_feature(thread_sanitizer)
#define TIFFTEST_SANITIZER_ALLOCATOR 1
#endif
#endif

#ifdef TIFFTEST_SANITIZER_ALLOCATOR
namespace tifftest
{
constexpr bool kSanitizerAllocator = true;
}
#else
namespace tifftest
{
constexpr bool kSanitizerAllocator = false;
}
#endif

/* Whether an unsigned wrap in the tool may be reported.  The only CI job
 * which checks for it is linux-sanitizers (build/gitlab-ci, the "sanitize"
 * variant), which builds the C code with
 * -fsanitize=unsigned-integer-overflow,unsigned-shift-base on top of
 * -fsanitize=address,undefined, and the tests with the latter alone.  A test
 * cannot see the unsigned checks, so AddressSanitizer, which that job always
 * has, stands for them.  A local build with the unsigned checks and without
 * AddressSanitizer is not recognised. */
#ifdef __SANITIZE_ADDRESS__
#define TIFFTEST_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define TIFFTEST_ADDRESS_SANITIZER 1
#endif
#endif

#ifdef TIFFTEST_ADDRESS_SANITIZER
namespace tifftest
{
constexpr bool kUnsignedWrapMayBeReported = true;
}
#else
namespace tifftest
{
constexpr bool kUnsignedWrapMayBeReported = false;
}
#endif

namespace tifftest
{

/* Whether the environment asks for the tests which need much memory:
 * TIFFTEST_LARGE_MEMORY is set to something other than nothing or "0". */
inline bool largeMemoryTestsRequested()
{
    std::string value;
#ifdef _MSC_VER
    char *copy = nullptr;
    size_t size = 0;
    if (_dupenv_s(&copy, &size, "TIFFTEST_LARGE_MEMORY") == 0 &&
        copy != nullptr)
    {
        value = copy;
    }
    std::free(copy);
#else
    const char *set = std::getenv("TIFFTEST_LARGE_MEMORY");
    if (set != nullptr)
    {
        value = set;
    }
#endif
    return !value.empty() && value != "0";
}

} // namespace tifftest

/* At the start of a test which allocates hundreds of MiB or more, and so is
 * not run by default (see unit-tests.rst, "Command-line tool tests").  A
 * macro, as GTEST_SKIP() returns only from the function it appears in. */
#define SKIP_UNLESS_LARGE_MEMORY_TESTS()                                       \
    do                                                                         \
    {                                                                          \
        if (!tifftest::largeMemoryTestsRequested())                            \
            GTEST_SKIP() << "TIFFTEST_LARGE_MEMORY is not set";                \
    } while (0)

/* At the start of a test of a command line which makes the tool wrap an
 * unsigned number in a way which is defined and harmless (see unit-tests.rst,
 * "Command-line tool tests"): skip it where the wrap may be reported.  A
 * macro, as GTEST_SKIP() returns only from the function it appears in. */
#define SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED()                          \
    do                                                                         \
    {                                                                          \
        if (tifftest::kUnsignedWrapMayBeReported)                              \
            GTEST_SKIP() << "the command line wraps an unsigned number, "      \
                            "which a sanitizer build may report";              \
    } while (0)

/* At the start of a test of an allocation which must fail: skip it under a
 * sanitizer, which aborts instead, and where tmsize_t has 32 bits, in which
 * the size would overflow or not be asked for.  A macro, as GTEST_SKIP()
 * returns only from the function it appears in. */
#define SKIP_UNLESS_ALLOCATION_CAN_FAIL()                                      \
    do                                                                         \
    {                                                                          \
        if (tifftest::kSanitizerAllocator)                                     \
            GTEST_SKIP()                                                       \
                << "the sanitizer aborts on an allocation this large";         \
        if (sizeof(tmsize_t) < 8)                                              \
            GTEST_SKIP() << "the size does not fit in 32 bits";                \
    } while (0)

/* MemorySanitizer stops a tool which reads a variable it has not set.  A
 * test of behaviour which rests on such a read is left out under it. */
#ifdef __has_feature
#if __has_feature(memory_sanitizer)
#define TIFFTEST_MEMORY_SANITIZER 1
#endif
#endif

#ifdef TIFFTEST_MEMORY_SANITIZER
#define SKIP_WHERE_AN_UNINITIALISED_READ_IS_REPORTED(what)                     \
    GTEST_SKIP() << "MemorySanitizer stops the tool: " << (what)
#else
#define SKIP_WHERE_AN_UNINITIALISED_READ_IS_REPORTED(what) (void)0
#endif

#endif /* TIFF_TEST_TOOL_SANITIZERS_H */
