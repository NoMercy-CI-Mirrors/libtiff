/******************************************************************************
 * Project:  libtiff tools
 * Purpose:  Mainline for setting metadata in existing TIFF files.
 * Author:   Frank Warmerdam, warmerdam@pobox.com
 *
 ******************************************************************************
 * Copyright (c) 2000, Frank Warmerdam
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
 ******************************************************************************
 */

#ifndef TIFFSET_H
#define TIFFSET_H

/**
 * @file tiffset.h
 * @brief Declarations private to the modules of the tiffset tool.
 */

#include <stdint.h>
#include <stdlib.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

/* A tag value parsed from the command line. */
typedef union
{
    int64_t i;  /* signed integer types */
    uint64_t u; /* unsigned integer types and offsets */
    double d;   /* floating-point and rational types */
} TagValue;

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Largest single allocation in bytes, or 0 for no limit (-m). */
    extern tmsize_t tiffset_maxMalloc;

    /** @brief Whether arg is -h or --help. */
    int tiffset_IsHelpOption(const char *arg);

    /** @brief Print the usage text and exit with the given status. */
    void tiffset_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

    /**
     * @brief Whether TIFFSetField() takes one value for fip although its count
     * in the file varies.
     */
    int tiffset_IsSingleValueField(const TIFFField *fip);

    /**
     * @brief The field named by a tag name or number, or NULL after reporting
     * it.
     */
    const TIFFField *tiffset_GetField(TIFF *tiff, const char *tagname);

    /**
     * @brief Parse str as a value of the data type of fip into v, or report it
     * and return 0.
     */
    int tiffset_ParseTagValue(const char *str, const TIFFField *fip,
                              TagValue *v);

    /**
     * @brief Parse count values, which must all be the same, into v, or report
     * it and return 0.
     */
    int tiffset_ParseSingleValue(const TIFFField *fip, char *const *values,
                                 int count, TagValue *v);

    /**
     * @brief Allocate s bytes, or report a request over tiffset_maxMalloc and
     * return NULL.
     */
    void *tiffset_limitMalloc(tmsize_t s);

    /**
     * @brief Set TransferFunction or ColorMap from the count and values in
     * args, or report why not and return 0.
     */
    int tiffset_SetCurveField(TIFF *tiff, const TIFFField *fip,
                              char *const *args, int nargs, int *used);

#ifdef __cplusplus
}
#endif

#endif /* TIFFSET_H */
