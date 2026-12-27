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

#include "libport.h"
#include "tif_config.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "rgb2ycbcr.h"
#include "tiffio.h"
#include "tiffiop.h"

#define LumaRed rgb2ycbcr_ycbcrCoeffs[0]
#define LumaGreen rgb2ycbcr_ycbcrCoeffs[1]
#define LumaBlue rgb2ycbcr_ycbcrCoeffs[2]

float *rgb2ycbcr_lumaRed;
float *rgb2ycbcr_lumaGreen;
float *rgb2ycbcr_lumaBlue;
float rgb2ycbcr_D1;
float rgb2ycbcr_D2;
int rgb2ycbcr_Yzero;

static float *setupLuma(float c)
{
    float *v = (float *)_TIFFmalloc(256 * sizeof(float));
    int i;
    if (v == NULL)
    {
        fprintf(stderr, "No space for luma table\n");
        exit(EXIT_FAILURE);
    }
    for (i = 0; i < 256; i++)
    {
        v[i] = c * (float)i;
    }
    return (v);
}

unsigned rgb2ycbcr_V2Code(float f, float RB, float RW, int CR)
{
    unsigned int c = (unsigned int)((((f) * (RW - RB) / (float)CR) + RB) + .5f);
    return (c > 255 ? 255 : c);
}

void rgb2ycbcr_setupLumaTables(void)
{
    rgb2ycbcr_lumaRed = setupLuma(LumaRed);
    rgb2ycbcr_lumaGreen = setupLuma(LumaGreen);
    rgb2ycbcr_lumaBlue = setupLuma(LumaBlue);
    rgb2ycbcr_D1 = 1.f / (2.f - 2.f * LumaBlue);
    rgb2ycbcr_D2 = 1.f / (2.f - 2.f * LumaRed);
    rgb2ycbcr_Yzero = (int)rgb2ycbcr_V2Code(0, rgb2ycbcr_refBlackWhite[0],
                                            rgb2ycbcr_refBlackWhite[1], 255);
}

void rgb2ycbcr_cvtClump(unsigned char *op, uint32_t *raster, uint32_t ch,
                        uint32_t cw, uint32_t w)
{
    float Y, Cb = 0, Cr = 0;
    uint32_t j, k;
    /*
     * Convert ch-by-cw block of RGB
     * to YCbCr and sample accordingly.
     */
    for (k = 0; k < ch; k++)
    {
        for (j = 0; j < cw; j++)
        {
            uint32_t RGB = (raster - (size_t)k * w)[j];
            Y = rgb2ycbcr_lumaRed[TIFFGetR(RGB)] +
                rgb2ycbcr_lumaGreen[TIFFGetG(RGB)] +
                rgb2ycbcr_lumaBlue[TIFFGetB(RGB)];
            /* accumulate chrominance */
            Cb += ((float)TIFFGetB(RGB) - Y) * rgb2ycbcr_D1;
            Cr += ((float)TIFFGetR(RGB) - Y) * rgb2ycbcr_D2;
            /* emit luminence */
            *op++ = (unsigned char)rgb2ycbcr_V2Code(
                Y, rgb2ycbcr_refBlackWhite[0], rgb2ycbcr_refBlackWhite[1], 255);
        }
        for (; j < rgb2ycbcr_horizSubSampling; j++)
        {
            *op++ = (unsigned char)rgb2ycbcr_Yzero;
        }
    }
    for (; k < rgb2ycbcr_vertSubSampling; k++)
    {
        for (j = 0; j < rgb2ycbcr_horizSubSampling; j++)
        {
            *op++ = (unsigned char)rgb2ycbcr_Yzero;
        }
    }
    /* emit sampled chrominance values */
    *op++ = (unsigned char)rgb2ycbcr_V2Code(Cb / ((float)ch * (float)cw),
                                            rgb2ycbcr_refBlackWhite[2],
                                            rgb2ycbcr_refBlackWhite[3], 127);
    *op++ = (unsigned char)rgb2ycbcr_V2Code(Cr / ((float)ch * (float)cw),
                                            rgb2ycbcr_refBlackWhite[4],
                                            rgb2ycbcr_refBlackWhite[5], 127);
}
#undef LumaRed
#undef LumaGreen
#undef LumaBlue
#undef V2Code
