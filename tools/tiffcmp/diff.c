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

#include "tif_config.h"

#include <stdio.h>
#include <stdlib.h>

#include "tiffcmp.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiffcmp_differences; /* a difference has been reported */

/* Record a difference in the image data, and stop once the number of
 * differences to list (-z) has been reported. */
void tiffcmp_NoteDataDifference(void)
{
    tiffcmp_differences = 1;
    if (tiffcmp_stopondiff > 0)
    {
        tiffcmp_stopondiff--;
        if (tiffcmp_stopondiff == 0)
        {
            exit(1);
        }
    }
}

void tiffcmp_PrintIntDiff(uint32_t row, int sample, uint32_t pix, uint32_t w1,
                          uint32_t w2)
{
    if (sample < 0)
    {
        sample = 0;
    }
    switch (tiffcmp_bitspersample)
    {
        case 1:
        case 2:
        case 4:
        {
            int32_t mask1, mask2, s;

            /* mask1 should have the n lowest bits set, where n == bitspersample
             */
            mask1 = ((int32_t)1 << tiffcmp_bitspersample) - 1;
            s = (8 - tiffcmp_bitspersample);
            mask2 = mask1 << s;
            for (; mask2 && pix < tiffcmp_imagewidth;
                 mask2 >>= tiffcmp_bitspersample, s -= tiffcmp_bitspersample,
                 pix++)
            {
                if ((w1 & (uint32_t)mask2) ^ (w2 & (uint32_t)mask2))
                {
                    printf("Scanline %" PRIu32 ", pixel %" PRIu32
                           ", sample %d: %01" PRIx32 " %01" PRIx32 "\n",
                           row, pix, sample, (w1 >> s) & (uint32_t)mask1,
                           (w2 >> s) & (uint32_t)mask1);
                    tiffcmp_NoteDataDifference();
                }
            }
            break;
        }
        case 8:
            printf("Scanline %" PRIu32 ", pixel %" PRIu32
                   ", sample %d: %02" PRIx32 " %02" PRIx32 "\n",
                   row, pix, sample, w1, w2);
            tiffcmp_NoteDataDifference();
            break;
        case 16:
            printf("Scanline %" PRIu32 ", pixel %" PRIu32
                   ", sample %d: %04" PRIx32 " %04" PRIx32 "\n",
                   row, pix, sample, w1, w2);
            tiffcmp_NoteDataDifference();
            break;
        case 32:
            printf("Scanline %" PRIu32 ", pixel %" PRIu32
                   ", sample %d: %08" PRIx32 " %08" PRIx32 "\n",
                   row, pix, sample, w1, w2);
            tiffcmp_NoteDataDifference();
            break;
        default:
            break;
    }
}

void tiffcmp_PrintFloatDiff(uint32_t row, int sample, uint32_t pix, double w1,
                            double w2)
{
    if (sample < 0)
    {
        sample = 0;
    }
    switch (tiffcmp_bitspersample)
    {
        case 32:
            printf("Scanline %" PRIu32 ", pixel %" PRIu32
                   ", sample %d: %g %g\n",
                   row, pix, sample, w1, w2);
            tiffcmp_NoteDataDifference();
            break;
        default:
            break;
    }
}
