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

#ifndef TIFF2RGBA_H
#define TIFF2RGBA_H

/**
 * @file tiff2rgba.h
 * @brief Declarations private to the modules of the tiff2rgba tool.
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

    /** @brief Compression of the output (-c). */
    extern uint16_t tiff2rgba_compression;

    /**
     * @brief Rows per strip of the output (-r, -t), or (uint32_t)-1; the
     * conversions replace it with the value they use.
     */
    extern uint32_t tiff2rgba_rowsperstrip;

    /** @brief Convert by strip or tile rather than as a whole image (-b). */
    extern int tiff2rgba_process_by_block;

    /** @brief Write no alpha sample (-n). */
    extern int tiff2rgba_no_alpha;

    /** @brief Background for alpha compositing with -n (-B), 0 to 255. */
    extern int tiff2rgba_background;

    /** @brief Write BigTIFF (-8). */
    extern int tiff2rgba_bigtiff_output;

    /** @brief Memory allocation limit in bytes (-M), or 0 for none. */
    extern tmsize_t tiff2rgba_maxMalloc;

    /**
     * @brief Convert the current image of in tile by tile; 1 on success. Exits
     * if a buffer size cannot be computed.
     */
    int tiff2rgba_cvt_by_tile(TIFF *in, TIFF *out);

    /**
     * @brief Convert the current image of in strip by strip; 1 on success.
     * Exits if a buffer size cannot be computed.
     */
    int tiff2rgba_cvt_by_strip(TIFF *in, TIFF *out);

    /**
     * @brief Convert the current image of in through one raster of the whole
     * image; 1 on success.
     */
    int tiff2rgba_cvt_whole_image(TIFF *in, TIFF *out);

    /**
     * @brief Set the output's tags and convert the current image of in; 1 on
     * success.
     */
    int tiff2rgba_tiffcvt(TIFF *in, TIFF *out);

    /** @brief Print the usage text and exit with the given status. */
    void tiff2rgba_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* TIFF2RGBA_H */
