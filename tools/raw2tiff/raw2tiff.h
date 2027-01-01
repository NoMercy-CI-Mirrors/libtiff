/*
 * Project:  libtiff tools
 * Purpose:  Convert raw byte sequences in TIFF images
 * Author:   Andrey Kiselev, dron@ak4719.spb.edu
 *
 ******************************************************************************
 * Copyright (c) 2002, Andrey Kiselev <dron@ak4719.spb.edu>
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

#ifndef RAW2TIFF_H
#define RAW2TIFF_H

/**
 * @file raw2tiff.h
 * @brief Declarations private to the modules of the raw2tiff tool.
 */

#include <stdint.h>

#include "tiffio.h"
#include "tiffiop.h"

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

    /**
     * @brief Compression of the output (-c); (uint16_t)-1 before one is chosen.
     */
    extern uint16_t raw2tiff_compression;

    /** @brief JPEG colour mode (-c jpeg:r). */
    extern int raw2tiff_jpegcolormode;

    /** @brief JPEG quality (-c jpeg:#). */
    extern int raw2tiff_quality;

    /** @brief Predictor of the output, from -c; 0 for none. */
    extern uint16_t raw2tiff_predictor;

    /**
     * @brief Reverse the bytes of the first width samples of a buffer of the
     * given type; floats are left alone.
     */
    void raw2tiff_swapBytesInScanline(void *buf, uint32_t width,
                                      TIFFDataType dtype);

    /**
     * @brief Fill in the width and length of the input which were not given, or
     * check those given; -1 on failure.
     */
    int raw2tiff_guessSize(int fd, TIFFDataType dtype, _TIFF_off_t hdr_size,
                           uint32_t nbands, int swab, uint32_t *width,
                           uint32_t *length);

    /**
     * @brief The correlation coefficient of two rows of n_elem samples of the
     * given type; 0 if either row is constant.
     */
    double raw2tiff_correlation(void *buf1, void *buf2, uint32_t n_elem,
                                TIFFDataType dtype);

    /**
     * @brief Set the compression variables from the argument of -c; 0 if it is
     * not a scheme.
     */
    int raw2tiff_processCompressOptions(char *opt);

    /** @brief Print the usage text and exit with the given status. */
    void raw2tiff_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* RAW2TIFF_H */
