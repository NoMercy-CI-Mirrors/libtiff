/*
 * Copyright (c) 1991-1997 Sam Leffler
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

#ifndef FAX2PS_H
#define FAX2PS_H

/**
 * @file fax2ps.h
 * @brief Declarations private to the modules of the fax2ps tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Horizontal resolution assumed for a file without one (-x). */
    extern float fax2ps_defxres;

    /** @brief Vertical resolution assumed for a file without one (-y). */
    extern float fax2ps_defyres;

    /**
     * @brief Width of the output page in inches (-W); 0 for that of the first
     * image.
     */
    extern float fax2ps_pageWidth;

    /**
     * @brief Height of the output page in inches (-H); 0 for that of the first
     * image.
     */
    extern float fax2ps_pageHeight;

    /** @brief Non-zero to scale the image to the page (-S). */
    extern int fax2ps_scaleToPage;

    /** @brief Pages written so far. */
    extern int fax2ps_totalPages;

    /** @brief Non-zero when the document header has been written. */
    extern int fax2ps_headerDone;

    /** @brief The exit status of the run. */
    extern int fax2ps_status;

    /** @brief Number of the next row of the page. */
    extern int fax2ps_row;

    /** @brief Characters of run data on an output line (-l). */
    extern int fax2ps_maxline;

    /**
     * @brief Write one decoded row, given as run lengths, as PostScript text; a
     * fill function for TIFFTAG_FAXFILLFUNC.
     */
    void fax2ps_printruns(unsigned char *buf, uint32_t *runs, uint32_t *erun,
                          uint32_t lastx);

    /** @brief Write the current directory of tif as one page. */
    void fax2ps_printTIF(TIFF *tif, const char *filename);

    /**
     * @brief Make the page pageNumber, counted from 1, the current directory
     * of tif, by its PageNumber tag if it has one; 0 if there is none.
     */
    int fax2ps_findPage(TIFF *tif, uint16_t pageNumber);

    /** @brief Write the pages of tif which are selected, or all of them. */
    void fax2ps_fax2ps(TIFF *tif, uint16_t npages, uint16_t *pages,
                       const char *filename);

    /** @brief Order two page numbers, for qsort(). */
    int fax2ps_pcompar(const void *va, const void *vb);

    /** @brief Print the usage text and exit with the given status. */
    void fax2ps_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* FAX2PS_H */
