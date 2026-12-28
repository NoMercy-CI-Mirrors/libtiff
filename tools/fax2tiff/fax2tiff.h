/*
 * Copyright (c) 1990-1997 Sam Leffler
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

#ifndef FAX2TIFF_H
#define FAX2TIFF_H

/**
 * @file fax2tiff.h
 * @brief Declarations private to the modules of the fax2tiff tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define TIFFhowmany8(x)                                                        \
    (((x) & 0x07) ? ((uint32_t)(x) >> 3) + 1 : (uint32_t)(x) >> 3)

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief The handle through which main() presents each raw input to the
     * decoder.
     */
    extern TIFF *fax2tiff_faxTIFF;

    /** @brief The row being decoded, of one bit to a pixel. */
    extern char *fax2tiff_rowbuf;

    /** @brief The last row decoded without error. */
    extern char *fax2tiff_refbuf;

    /** @brief Width of the input rows in pixels (-X). */
    extern uint32_t fax2tiff_xsize;

    /** @brief Greater than 0 to report on each input (-v). */
    extern int fax2tiff_verbose;

    /** @brief Non-zero to write each row twice (-s). */
    extern int fax2tiff_stretch;

    /** @brief The longest run of bad rows of the last input decoded. */
    extern uint16_t fax2tiff_badfaxrun;

    /** @brief The bad rows of the last input decoded. */
    extern uint32_t fax2tiff_badfaxlines;

    /** @brief The scheme of the input (-3, -4). */
    extern int fax2tiff_compression_in;

    /**
     * @brief Decode the input on tifin and write its rows to tifout; the number
     * of rows written, or -1.
     */
    int fax2tiff_copyFaxFile(TIFF *tifin, TIFF *tifout);

    /** @brief Print the usage text and exit with the given status. */
    void fax2tiff_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* FAX2TIFF_H */
