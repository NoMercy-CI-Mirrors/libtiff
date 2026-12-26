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

#include <stdint.h>

#include "tiff2bw.h"
#include "tiffio.h"

int tiff2bw_RED = PCT(30);   /* 30% */
int tiff2bw_GREEN = PCT(59); /* 59% */
int tiff2bw_BLUE = PCT(11);  /* 11% */

void tiff2bw_compresscontig(unsigned char *out, unsigned char *rgb, uint32_t n)
{
    while (n > 0)
    {
        n--;
        int v = tiff2bw_RED * (*rgb++);
        v += tiff2bw_GREEN * (*rgb++);
        v += tiff2bw_BLUE * (*rgb++);
        *out++ = (unsigned char)(v >> 8);
    }
}

void tiff2bw_compresssep(unsigned char *out, unsigned char *r, unsigned char *g,
                         unsigned char *b, uint32_t n)
{

    while (n > 0)
    {
        n--;
        *out++ =
            (unsigned char)((tiff2bw_RED * (*r++) + tiff2bw_GREEN * (*g++) +
                             tiff2bw_BLUE * (*b++)) >>
                            8);
    }
}

int tiff2bw_checkcmap(TIFF *tif, int n, uint16_t *r, uint16_t *g, uint16_t *b)
{
    while (n-- > 0)
    {
        if (*r++ >= 256 || *g++ >= 256 || *b++ >= 256)
        {
            return (16);
        }
    }
    TIFFWarning(TIFFFileName(tif), "Assuming 8-bit colormap");
    return (8);
}

void tiff2bw_compresspalette(unsigned char *out, unsigned char *data,
                             uint32_t n, uint16_t *rmap, uint16_t *gmap,
                             uint16_t *bmap)
{
    while (n > 0)
    {
        n--;
        unsigned int ix = *data++;
        int v = tiff2bw_RED * rmap[ix];
        v += tiff2bw_GREEN * gmap[ix];
        v += tiff2bw_BLUE * bmap[ix];
        *out++ = (unsigned char)(v >> 8);
    }
}
