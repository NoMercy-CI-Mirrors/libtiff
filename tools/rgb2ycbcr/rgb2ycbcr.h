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
    extern uint16_t rgb2ycbcr_compression;

    /**
     * @brief Rows per strip (-r), or (uint32_t)-1 for the default; set to the
     * value written by rgb2ycbcr_tiffcvt.
     */
    extern uint32_t rgb2ycbcr_rowsperstrip;

    /** @brief YCbCr horizontal subsampling (-h). */
    extern uint16_t rgb2ycbcr_horizSubSampling;

    /** @brief YCbCr vertical subsampling (-v). */
    extern uint16_t rgb2ycbcr_vertSubSampling;

    /** @brief Luma coefficients of red, green and blue. */
    extern float rgb2ycbcr_ycbcrCoeffs[3];

    /** @brief ReferenceBlackWhite of the output (-z). */
    extern float rgb2ycbcr_refBlackWhite[6];

    /** @brief Luma table of red: the coefficient times 0 to 255. */
    extern float *rgb2ycbcr_lumaRed;

    /** @brief Luma table of green. */
    extern float *rgb2ycbcr_lumaGreen;

    /** @brief Luma table of blue. */
    extern float *rgb2ycbcr_lumaBlue;

    /** @brief Factor of B - Y in Cb. */
    extern float rgb2ycbcr_D1;

    /** @brief Factor of R - Y in Cr. */
    extern float rgb2ycbcr_D2;

    /** @brief Luminance code of black, which pads a clump. */
    extern int rgb2ycbcr_Yzero;

    /**
     * @brief The code of f, scaled from a range of CR to the black level RB and
     * the white level RW, rounded and limited to 255.
     */
    unsigned rgb2ycbcr_V2Code(float f, float RB, float RW, int CR);

    /**
     * @brief Round value up to a multiple of multiple into result; 0 if
     * multiple is 0 or the result does not fit in 32 bits.
     */
    int rgb2ycbcr_checkedRoundup32(TIFF *tif, uint32_t *result, uint32_t value,
                                   uint16_t multiple, const char *where);

    /**
     * @brief The bytes of a strip of packed YCbCr data of rows by width luma
     * samples; 0 if the size cannot be represented.
     */
    tmsize_t rgb2ycbcr_computeYCbCrStripSize(TIFF *tif, uint32_t rows,
                                             uint32_t width, const char *where);

    /**
     * @brief Convert nrows rows of RGBA raster, whose first row is at raster
     * and the others before it, to packed clumps at op; 0 on failure.
     */
    int rgb2ycbcr_cvtStrip(TIFF *tif, unsigned char *op, uint32_t *raster,
                           uint32_t nrows, uint32_t width);

    /**
     * @brief Build the luma tables and the other values which
     * rgb2ycbcr_cvtClump uses, from the coefficients and ReferenceBlackWhite;
     * exits if a table cannot be allocated.
     */
    void rgb2ycbcr_setupLumaTables(void);

    /**
     * @brief Convert a ch by cw clump of RGBA raster, whose rows go backwards w
     * pixels apart, to the luminance samples and the two chrominance samples at
     * op.
     */
    void rgb2ycbcr_cvtClump(unsigned char *op, uint32_t *raster, uint32_t ch,
                            uint32_t cw, uint32_t w);

    /**
     * @brief Convert the RGBA raster to YCbCr and write it in strips; 0 on
     * failure.
     */
    int rgb2ycbcr_cvtRaster(TIFF *tif, uint32_t *raster, uint32_t width,
                            uint32_t height);

    /**
     * @brief Convert the current directory of in into out, without writing the
     * directory; 0 on failure.
     */
    int rgb2ycbcr_tiffcvt(TIFF *in, TIFF *out);

    /** @brief Print the usage text and exit with the given status. */
    void rgb2ycbcr_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* RGB2YCBCR_H */
