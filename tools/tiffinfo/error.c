/*
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 *
 * Permission to use, copy, modify, distribute, and sell this software and
 * its documentation for any purpose is hereby granted without fee, provided
 * that (i) the above copyright notices and this permission notice appear in
 * all copies of the software and related documentation, and (ii) the names of
 * Sam Leffler and Silicon Graphics may not be used in any advertising or
 * publicity relating to the software without the specific, prior written
 * permission of Sam Leffler and Silicon Graphics.
 *
 * THE SOFTWARE IS PROVIDED "AS-IS" AND WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS, IMPLIED OR OTHERWISE, INCLUDING WITHOUT LIMITATION, ANY
 * WARRANTY OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 *
 * IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS BE LIABLE FOR
 * ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL DAMAGES OF ANY KIND,
 * OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
 * WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND ON ANY THEORY OF
 * LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
 * OF THIS SOFTWARE.
 */

#include "libport.h"
#include "tif_config.h"

#include <stdio.h>

#include "tiffinfo.h"
#include "tiffio.h"

TIFFErrorHandler tiffinfo_old_error_handler = 0;
/* malloc size limit (in bytes)
 * disabled when set to 0 */
tmsize_t tiffinfo_maxMalloc = DEFAULT_MAX_MALLOC;
tmsize_t tiffinfo_maxCumulatedMalloc = 0;

void tiffinfo_PrivateErrorHandler(const char *module, const char *fmt,
                                  va_list ap)
{
    if (tiffinfo_old_error_handler)
    {
        (*tiffinfo_old_error_handler)(module, fmt, ap);
    }
    tiffinfo_status = EXIT_FAILURE;
}

/* Report a buffer allocation refused because of the -M limit. */
void tiffinfo_MemoryLimitExceeded(tmsize_t size)
{
    fprintf(stderr,
            "Memory allocation attempt %" TIFF_SSIZE_FORMAT
            " over memory limit (%" TIFF_SSIZE_FORMAT ")\n",
            size, tiffinfo_maxMalloc);
    tiffinfo_status = EXIT_FAILURE;
}
