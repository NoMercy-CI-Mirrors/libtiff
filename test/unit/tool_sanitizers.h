/*
 * Whether the tests are built with a sanitizer, shared by the child-process
 * and the in-process tests of the tools.
 */
#ifndef TIFF_TEST_TOOL_SANITIZERS_H
#define TIFF_TEST_TOOL_SANITIZERS_H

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

#endif /* TIFF_TEST_TOOL_SANITIZERS_H */
