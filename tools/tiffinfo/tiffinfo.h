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

#ifndef TIFFINFO_H
#define TIFFINFO_H

/**
 * @file tiffinfo.h
 * @brief Declarations private to the modules of the tiffinfo tool.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define DEFAULT_MAX_MALLOC (256 * 1024 * 1024)

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Error handler which was installed before the tool's. */
    extern TIFFErrorHandler tiffinfo_old_error_handler;

    /** @brief Exit status of the run; EXIT_FAILURE after any error. */
    extern int tiffinfo_status;

    /** @brief Print the image data read (-d, counted). */
    extern int tiffinfo_showdata;

    /** @brief Read the data as stored rather than decoded (-r). */
    extern int tiffinfo_rawdata;

    /** @brief Print raw data as 16-bit words (-w). */
    extern int tiffinfo_showwords;

    /** @brief Read the image data (-D and -d, counted). */
    extern int tiffinfo_readdata;

    /** @brief Stop reading at the first error; cleared by -i. */
    extern int tiffinfo_stoponerr;

    /** @brief Largest single allocation in bytes, 0 for no limit (-M). */
    extern tmsize_t tiffinfo_maxMalloc;

    /** @brief Limit of an open file's allocations in bytes, 0 for none (-A). */
    extern tmsize_t tiffinfo_maxCumulatedMalloc;

    /** @brief Error handler which records that the run failed. */
    void tiffinfo_PrivateErrorHandler(const char *module, const char *fmt,
                                      va_list ap);

    /** @brief Report an allocation refused because of the -M limit. */
    void tiffinfo_MemoryLimitExceeded(tmsize_t size);

    /** @brief Print the usage text and exit with code. */
    void tiffinfo_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

    /** @brief Read, and print if asked, the decoded data of an image. */
    void tiffinfo_TIFFReadData(TIFF *tif);

    /** @brief Read, and print if asked, the stored data of an image. */
    void tiffinfo_TIFFReadRawData(TIFF *tif, int bitrev);

    /** @brief Print the current directory, and read its data if asked. */
    void tiffinfo_tiffinfo(TIFF *tif, uint16_t order, long flags, int is_image);

#ifdef __cplusplus
}
#endif

#endif /* TIFFINFO_H */
