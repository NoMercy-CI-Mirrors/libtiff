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

#ifndef TIFF2BW_H
#define TIFF2BW_H

/**
 * @file tiff2bw.h
 * @brief Declarations private to the modules of the tiff2bw tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

/* x% weighting -> fraction of full color */
#define PCT(x) (((x) * 256 + 50) / 100)

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Weight of the red samples, in 256ths (-R). */
    extern int tiff2bw_RED;

    /** @brief Weight of the green samples, in 256ths (-G). */
    extern int tiff2bw_GREEN;

    /** @brief Weight of the blue samples, in 256ths (-B). */
    extern int tiff2bw_BLUE;

    /**
     * @brief Compression of the output (-c), or (uint16_t)-1 to leave it unset.
     */
    extern uint16_t tiff2bw_compression;

    /**
     * @brief Predictor for LZW and Deflate output (-c), or 0 to leave it unset.
     */
    extern uint16_t tiff2bw_predictor;

    /** @brief JPEGColorMode of JPEG output (-c jpeg:r). */
    extern int tiff2bw_jpegcolormode;

    /** @brief JPEG quality (-c jpeg:#). */
    extern int tiff2bw_quality;

    /** @brief Weigh n pixels of interleaved RGB samples into grey samples. */
    void tiff2bw_compresscontig(unsigned char *out, unsigned char *rgb,
                                uint32_t n);

    /**
     * @brief Weigh n pixels of separate red, green and blue samples into grey
     * samples.
     */
    void tiff2bw_compresssep(unsigned char *out, unsigned char *r,
                             unsigned char *g, unsigned char *b, uint32_t n);

    /**
     * @brief The depth of a colour map of n entries: 16, or 8 with a warning if
     * no value exceeds 255.
     */
    int tiff2bw_checkcmap(TIFF *tif, int n, uint16_t *r, uint16_t *g,
                          uint16_t *b);

    /**
     * @brief Weigh the colour map entries of n palette indices into grey
     * samples.
     */
    void tiff2bw_compresspalette(unsigned char *out, unsigned char *data,
                                 uint32_t n, uint16_t *rmap, uint16_t *gmap,
                                 uint16_t *bmap);

    /**
     * @brief Set the compression variables from a -c argument; 0 if its name is
     * unknown.
     */
    int tiff2bw_processCompressOptions(char *opt);

    /**
     * @brief Copy one tag of count values of the given type, if the input has
     * it.
     */
    void tiff2bw_cpTag(TIFF *in, TIFF *out, uint16_t tag, uint16_t count,
                       TIFFDataType type);

    /** @brief Copy the tags of the table from in to out. */
    void tiff2bw_cpTags(TIFF *in, TIFF *out);

    /** @brief Print the usage text and exit with the given status. */
    void tiff2bw_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* TIFF2BW_H */
