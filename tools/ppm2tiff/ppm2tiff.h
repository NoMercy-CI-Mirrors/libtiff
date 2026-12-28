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

#ifndef PPM2TIFF_H
#define PPM2TIFF_H

/**
 * @file ppm2tiff.h
 * @brief Declarations private to the modules of the ppm2tiff tool.
 */

#include <stdint.h>
#include <stdio.h>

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
    extern uint16_t ppm2tiff_compression;

    /** @brief Predictor of the output, from -c; 0 for none. */
    extern uint16_t ppm2tiff_predictor;

    /** @brief JPEG quality (-c jpeg:#). */
    extern int ppm2tiff_quality;

    /** @brief JPEG colour mode (-c jpeg:r). */
    extern int ppm2tiff_jpegcolormode;

    /** @brief Group 3 options (-c g3:...). */
    extern uint32_t ppm2tiff_g3opts;

    /** @brief Leave a row of samples as it is. */
    void ppm2tiff_pack_none(unsigned char *buf, unsigned int smpls,
                            uint16_t bps);

    /** @brief Exchange the two bytes of each sample of a row. */
    void ppm2tiff_pack_swab(unsigned char *buf, unsigned int smpls,
                            uint16_t bps);

    /**
     * @brief Pack a row of samples of fewer than 8 bits, one to a byte, in
     * place.
     */
    void ppm2tiff_pack_bytes(unsigned char *buf, unsigned int smpls,
                             uint16_t bps);

    /**
     * @brief Pack a row of big-endian samples of more than 8 bits, two bytes to
     * each, in place, high bits first.
     */
    void ppm2tiff_pack_words(unsigned char *buf, unsigned int smpls,
                             uint16_t bps);

    /**
     * @brief Read an unsigned decimal header value after any white space; 0 if
     * there is none or it does not fit.
     */
    int ppm2tiff_ReadHeaderValue(FILE *in, unsigned int *value);

    /**
     * @brief Report that the input is not a PPM file and exit with
     * EXIT_FAILURE.
     */
    void ppm2tiff_BadPPM(const char *file) TIFF_ATTRIBUTE((__noreturn__));

    /**
     * @brief The product of two sizes, or 0 if the first is 0 or the product
     * does not fit a tmsize_t.
     */
    tmsize_t ppm2tiff_multiply_ms(tmsize_t m1, tmsize_t m2);

    /**
     * @brief Set the Group 3 options from the argument of -c, from its first
     * ':'; exits with the usage text for a word which is not one.
     */
    void ppm2tiff_processG3Options(char *cp);

    /**
     * @brief Set the compression variables from the argument of -c; 0 if it is
     * not a scheme.
     */
    int ppm2tiff_processCompressOptions(char *opt);

    /** @brief Print the usage text and exit with the given status. */
    void ppm2tiff_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* PPM2TIFF_H */
