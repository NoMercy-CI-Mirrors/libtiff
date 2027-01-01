/*
 * Allocations which the in-process tests of the tools can refuse: weak
 * definitions of _TIFFmalloc(), _TIFFrealloc() and _TIFFCheckMalloc() which
 * behave as the library's own, except for the one request which a test
 * names by its size.  A tool's library calls these, so the failure of an
 * allocation which cannot be made to fail by its size can be tested.
 *
 * With a static libtiff its strong definitions win and nothing is counted:
 * a test must count the requests of a call which works, with requestsIn(),
 * and skip with SKIP_UNLESS_REFUSABLE() when those it expects did not come
 * through.  A file which uses that macro includes <gtest/gtest.h>.  MSVC and
 * MinGW have no such definitions, so TIFFTEST_CAN_REFUSE_ALLOCATION is not
 * defined there and a test which needs a refusal is left out.
 *
 * The definitions are in tool_allocation_refusal.cpp, which a test program
 * that uses this header builds too.
 */
#ifndef TIFF_TEST_TOOL_ALLOCATION_REFUSAL_H
#define TIFF_TEST_TOOL_ALLOCATION_REFUSAL_H

#include "tiffio.h"

#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
#define TIFFTEST_CAN_REFUSE_ALLOCATION 1

namespace toolalloc
{

/* The size in bytes (for _TIFFCheckMalloc(), the number of elements) of the
 * requests which are counted. */
inline tmsize_t countedSize = -1;
/* The requests of that size since refuse() or count() was last called. */
inline int countedRequests = 0;
/* The one of them which fails, from 1; 0 for none. */
inline int refusedRequest = 0;
/* The block of a refused _TIFFrealloc(), which the caller still owns. */
inline void *keptBlock = nullptr;

/* Count the requests of @p size, refusing none. */
inline void count(tmsize_t size)
{
    countedSize = size;
    countedRequests = 0;
    refusedRequest = 0;
    keptBlock = nullptr;
}

/* Refuse request @p which, from 1, of those of @p size. */
inline void refuse(tmsize_t size, int which = 1)
{
    count(size);
    refusedRequest = which;
}

/* Stop counting and refusing. */
inline void allowAll() { count(-1); }

inline int counted() { return countedRequests; }

inline bool refuses(tmsize_t size)
{
    return size == countedSize && ++countedRequests == refusedRequest;
}

/* The number of requests of @p size which @p call makes, refusing none. */
template <typename Call> int requestsIn(tmsize_t size, Call &&call)
{
    count(size);
    call();
    const int requests = counted();
    allowAll();
    return requests;
}

} // namespace toolalloc

/* Skip unless the definitions above are those which the tool calls: a call
 * which works made @p requests requests of the size which the test refuses,
 * where @p expected are due.  (On ELF, where the definitions also see the
 * library's own requests, one of the same size would skip too: expected, not
 * observed.)  A macro, as GTEST_SKIP() returns only from the function it
 * appears in. */
#define SKIP_UNLESS_REFUSABLE(requests, expected)                              \
    do                                                                         \
    {                                                                          \
        if ((requests) != (expected))                                          \
            GTEST_SKIP() << "the allocation cannot be interposed here";        \
    } while (0)

#endif

#endif /* TIFF_TEST_TOOL_ALLOCATION_REFUSAL_H */
