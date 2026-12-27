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

#ifndef RGB2YCBCR_H
#define RGB2YCBCR_H

/**
 * @file rgb2ycbcr.h
 * @brief Declarations private to the modules of the rgb2ycbcr tool.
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
    extern uint16_t compression;

    /**
     * @brief Rows per strip (-r), or (uint32_t)-1 for the default; set to the
     * value written by tiffcvt.
     */
    extern uint32_t rowsperstrip;

    /** @brief YCbCr horizontal subsampling (-h). */
    extern uint16_t horizSubSampling;

    /** @brief YCbCr vertical subsampling (-v). */
    extern uint16_t vertSubSampling;

    /** @brief Luma coefficients of red, green and blue. */
    extern float ycbcrCoeffs[3];

    /** @brief ReferenceBlackWhite of the output (-z). */
    extern float refBlackWhite[6];

    /**
     * @brief Build the luma tables and the other values which cvtClump uses,
     * from the coefficients and ReferenceBlackWhite; exits if a table cannot be
     * allocated.
     */
    void setupLumaTables(void);

    /**
     * @brief Convert a ch by cw clump of RGBA raster, whose rows go backwards w
     * pixels apart, to the luminance samples and the two chrominance samples at
     * op.
     */
    void cvtClump(unsigned char *op, uint32_t *raster, uint32_t ch, uint32_t cw,
                  uint32_t w);

    /**
     * @brief Convert the RGBA raster to YCbCr and write it in strips; 0 on
     * failure.
     */
    int cvtRaster(TIFF *tif, uint32_t *raster, uint32_t width, uint32_t height);

    /**
     * @brief Convert the current directory of in into out, without writing the
     * directory; 0 on failure.
     */
    int tiffcvt(TIFF *in, TIFF *out);

    /** @brief Print the usage text and exit with the given status. */
    void usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* RGB2YCBCR_H */
