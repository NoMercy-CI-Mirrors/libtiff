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

#ifndef TIFFDITHER_H
#define TIFFDITHER_H

/**
 * @file tiffdither.h
 * @brief Declarations private to the modules of the tiffdither tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define streq(a, b) (strcmp(a, b) == 0)

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Width of the image being dithered. */
    extern uint32_t tiffdither_imagewidth;

    /** @brief Length of the image being dithered. */
    extern uint32_t tiffdither_imagelength;

    /** @brief A sample above this value is set (-t), 0 to 255. */
    extern int tiffdither_threshold;

    /** @brief Compression of the output (-c). */
    extern uint16_t tiffdither_compression;

    /** @brief Predictor of LZW and Deflate (-c), or 0 for none. */
    extern uint16_t tiffdither_predictor;

    /** @brief Group3Options of CCITT Group 3 (-c g3). */
    extern uint32_t tiffdither_group3options;

    /**
     * @brief Dither the current image of in into out with Floyd-Steinberg error
     * diffusion; 0 on success, 1 on failure.
     */
    int tiffdither_fsdither(TIFF *in, TIFF *out);

    /**
     * @brief Set the Group3Options from the options which follow "g3" in a -c
     * argument, each introduced by ':'.  Exits with the usage text on one which
     * is not known.
     */
    void tiffdither_processG3Options(char *cp);

    /**
     * @brief Set the output's compression from a -c argument; 0 if it is not
     * one.
     */
    int tiffdither_processCompressOptions(char *opt);

    /** @brief Print the usage text and exit with the given status. */
    void tiffdither_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* TIFFDITHER_H */
