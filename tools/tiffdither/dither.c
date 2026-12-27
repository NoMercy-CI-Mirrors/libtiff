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
#include <stdio.h>

#include "tiffdither.h"
#include "tiffio.h"
#include "tiffiop.h"

uint32_t tiffdither_imagewidth;
uint32_t tiffdither_imagelength;
int tiffdither_threshold = 128;

/*
 * Floyd-Steinberg error propragation with threshold.
 * This code is stolen from tiffmedian.
 */
int tiffdither_fsdither(TIFF *in, TIFF *out)
{
    unsigned char *outline, *inputline, *inptr;
    short *thisline, *nextline, *tmpptr;
    unsigned char *outptr;
    short *thisptr, *nextptr;
    uint32_t i, j;
    uint32_t imax, jmax;
    int lastline, lastpixel;
    int bit;
    tsize_t outlinesize;
    int errcode = 0;

    imax = tiffdither_imagelength - 1;
    jmax = tiffdither_imagewidth - 1;
    inputline = (unsigned char *)_TIFFmalloc(TIFFScanlineSize(in));
    thisline = (short *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, tiffdither_imagewidth, sizeof(short)));
    nextline = (short *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, tiffdither_imagewidth, sizeof(short)));
    outlinesize = TIFFScanlineSize(out);
    outline = (unsigned char *)_TIFFmalloc(outlinesize);
    if (!(inputline && thisline && nextline && outline))
    {
        fprintf(stderr, "Out of memory.\n");
        goto skip_on_error;
    }
    if (tiffdither_imagewidth > TIFFScanlineSize(in))
    {
        fprintf(stderr, "Image width exceeds scanline size.\n");
        goto skip_on_error;
    }

    /*
     * Get first line
     */
    if (TIFFReadScanline(in, inputline, 0, 0) <= 0)
    {
        goto skip_on_error;
    }

    inptr = inputline;
    nextptr = nextline;
    for (j = 0; j < tiffdither_imagewidth; ++j)
    {
        *nextptr++ = *inptr++;
    }
    for (i = 0; i < tiffdither_imagelength; ++i)
    {
        tmpptr = thisline;
        thisline = nextline;
        nextline = tmpptr;
        lastline = (i == imax);
        if (TIFFReadScanline(in, inputline, i, 0) <= 0)
        {
            goto skip_on_error;
        }
        inptr = inputline;
        nextptr = nextline;
        for (j = 0; j < tiffdither_imagewidth; ++j)
        {
            *nextptr++ = *inptr++;
        }
        thisptr = thisline;
        nextptr = nextline;
        _TIFFmemset(outptr = outline, 0, outlinesize);
        bit = 0x80;
        for (j = 0; j < tiffdither_imagewidth; ++j)
        {
            int v;

            lastpixel = (j == jmax);
            v = *thisptr++;
            if (v < 0)
            {
                v = 0;
            }
            else if (v > 255)
            {
                v = 255;
            }
            if (v > tiffdither_threshold)
            {
                *outptr |= (unsigned char)bit;
                v -= 255;
            }
            bit >>= 1;
            if (bit == 0)
            {
                outptr++;
                bit = 0x80;
            }
            if (!lastpixel)
            {
                thisptr[0] = (short)(thisptr[0] + v * 7 / 16);
            }
            if (!lastline)
            {
                if (j != 0)
                {
                    nextptr[-1] = (short)(nextptr[-1] + v * 3 / 16);
                }
                *nextptr = (short)(*nextptr + v * 5 / 16);
                nextptr++;
                if (!lastpixel)
                {
                    nextptr[0] = (short)(nextptr[0] + v / 16);
                }
            }
        }
        if (TIFFWriteScanline(out, outline, i, 0) < 0)
        {
            goto skip_on_error;
        }
    }
    goto exit_label;

skip_on_error:
    errcode = 1;
exit_label:
    _TIFFfree(inputline);
    _TIFFfree(thisline);
    _TIFFfree(nextline);
    _TIFFfree(outline);
    return errcode;
}
