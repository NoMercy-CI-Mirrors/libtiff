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

#ifndef PAL2RGB_H
#define PAL2RGB_H

/**
 * @file pal2rgb.h
 * @brief Declarations private to the modules of the pal2rgb tool.
 */

#include <stdint.h>
#include <string.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define streq(a, b) (strcmp(a, b) == 0)
#define strneq(a, b, n) (strncmp(a, b, n) == 0)

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Compression of the output (-c), or (uint16_t)-1, when main() takes
     * the input's.
     */
    extern uint16_t pal2rgb_compression;

    /**
     * @brief Predictor for LZW and Deflate output (-c), or 0 to leave it unset.
     */
    extern uint16_t pal2rgb_predictor;

    /** @brief JPEG quality (-c jpeg:#). */
    extern int pal2rgb_quality;

    /** @brief JPEGColorMode of JPEG output (-c jpeg:r). */
    extern int pal2rgb_jpegcolormode;

    /**
     * @brief The depth of a colour map of n entries: 16, or 8 with a warning if
     * no value exceeds 255.
     */
    int pal2rgb_checkcmap(int n, uint16_t *r, uint16_t *g, uint16_t *b);

    /**
     * @brief Set the compression variables from a -c argument; 0 if its name is
     * unknown.
     */
    int pal2rgb_processCompressOptions(char *opt);

    /**
     * @brief Copy one tag of count values of the given type, if the input has
     * it.
     */
    void pal2rgb_cpTag(TIFF *in, TIFF *out, uint16_t tag, uint16_t count,
                       TIFFDataType type);

    /** @brief Copy the tags of the table from in to out. */
    void pal2rgb_cpTags(TIFF *in, TIFF *out);

    /** @brief Print the usage text and exit with the given status. */
    void pal2rgb_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* PAL2RGB_H */
