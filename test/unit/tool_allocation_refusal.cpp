/*
 * The weak definitions of tool_allocation_refusal.h.
 */

#include "tool_allocation_refusal.h"

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

#include <cstddef>
#include <cstdlib>

/* The library's own, which _TIFFCheckMalloc() is defined by (tiffiop.h). */
extern "C" void *_TIFFCheckRealloc(TIFF *tif, void *buffer, tmsize_t nmemb,
                                   tmsize_t elem_size, const char *what);

extern "C" __attribute__((weak)) void *_TIFFmalloc(tmsize_t s)
{
    if (s == 0 || toolalloc::refuses(s))
    {
        return nullptr;
    }
    return std::malloc(static_cast<size_t>(s));
}

extern "C" __attribute__((weak)) void *_TIFFrealloc(void *p, tmsize_t s)
{
    if (toolalloc::refuses(s))
    {
        toolalloc::keptBlock = p;
        return nullptr;
    }
    return std::realloc(p, static_cast<size_t>(s));
}

extern "C" __attribute__((weak)) void *_TIFFCheckMalloc(TIFF *tif,
                                                        tmsize_t nmemb,
                                                        tmsize_t elem_size,
                                                        const char *what)
{
    if (toolalloc::refuses(nmemb))
    {
        return nullptr;
    }
    return _TIFFCheckRealloc(tif, nullptr, nmemb, elem_size, what);
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */
