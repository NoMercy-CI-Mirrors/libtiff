/*
 * Apply median cut on an image.
 *
 * tiffmedian [-c n] [-f] input output
 *     -C n		- set colortable size.  Default is 256.
 *     -f		- use Floyd-Steinberg dithering.
 *     -c lzw		- compress output with LZW
 *     -c none		- use no compression on output
 *     -c packbits	- use packbits compression on output
 *     -r n		- create output with n rows/strip of data
 * (by default the compression scheme and rows/strip are taken
 *  from the input file)
 *
 * Notes:
 *
 * [1] Floyd-Steinberg dither:
 *  I should point out that the actual fractions we used were, assuming
 *  you are at X, moving left to right:
 *
 *		    X     7/16
 *	     3/16   5/16  1/16
 *
 *  Note that the error goes to four neighbors, not three.  I think this
 *  will probably do better (at least for black and white) than the
 *  3/8-3/8-1/4 distribution, at the cost of greater processing.  I have
 *  seen the 3/8-3/8-1/4 distribution described as "our" algorithm before,
 *  but I have no idea who the credit really belongs to.

 *  Also, I should add that if you do zig-zag scanning (see my immediately
 *  previous message), it is sufficient (but not quite as good) to send
 *  half the error one pixel ahead (e.g. to the right on lines you scan
 *  left to right), and half one pixel straight down.  Again, this is for
 *  black and white;  I've not tried it with color.
 *  --
 *					    Lou Steinberg
 *
 * [2] Color Image Quantization for Frame Buffer Display, Paul Heckbert,
 *	Siggraph '82 proceedings, pp. 297-307
 */

#include "libport.h"
#include "tif_config.h"

#include <stdint.h>
#include <stdlib.h>

#include "tiffio.h"
#include "tiffiop.h"
#include "tiffmedian.h"

/*
 * straight quantization.  Each pixel is mapped to the colors
 * closest to it.  Color values are rounded to the nearest color
 * table entry.  Returns 0 if the output cannot be written, and 1
 * otherwise.
 */
int tiffmedian_quant(TIFF *local_in, TIFF *local_out)
{
    unsigned char *outline, *inputline;
    unsigned char *outptr, *inptr;
    uint32_t i, j;
    int red, green, blue;
    int ok = 1;

    inputline = (unsigned char *)_TIFFCheckMalloc(
        local_in, TIFFScanlineSize(local_in), sizeof(unsigned char),
        "input scanline buffer");
    outline = (unsigned char *)_TIFFCheckMalloc(
        local_out, tiffmedian_imagewidth, sizeof(unsigned char),
        "output scanline buffer");
    if (inputline == NULL || outline == NULL)
    {
        _TIFFfree(inputline);
        _TIFFfree(outline);
        return 0;
    }
    for (i = 0; i < tiffmedian_imagelength; i++)
    {
        if (TIFFReadScanline(local_in, inputline, i, 0) <= 0)
        {
            break;
        }
        inptr = inputline;
        outptr = outline;
        for (j = 0; j < tiffmedian_imagewidth; j++)
        {
            red = *inptr++ >> COLOR_SHIFT;
            green = *inptr++ >> COLOR_SHIFT;
            blue = *inptr++ >> COLOR_SHIFT;
            inptr += tiffmedian_samplesperpixel - 3; /* skip extra samples */
            *outptr++ = (unsigned char)tiffmedian_histogram[red][green][blue];
        }
        if (TIFFWriteScanline(local_out, outline, i, 0) < 0)
        {
            ok = 0;
            break;
        }
    }
    _TIFFfree(inputline);
    _TIFFfree(outline);
    return ok;
}

#define SWAP(type, a, b)                                                       \
    do                                                                         \
    {                                                                          \
        type p;                                                                \
        p = a;                                                                 \
        (a) = b;                                                               \
        (b) = p;                                                               \
    } while (0)

#define GetInputLine(tif, row, bad)                                            \
    do                                                                         \
    {                                                                          \
        if (TIFFReadScanline(tif, inputline, row, 0) <= 0)                     \
            bad; /* NOLINT(bugprone-macro-parentheses): a statement */         \
        inptr = inputline;                                                     \
        nextptr = nextline;                                                    \
        for (j = 0; j < tiffmedian_imagewidth; ++j)                            \
        {                                                                      \
            *nextptr++ = *inptr++;                                             \
            *nextptr++ = *inptr++;                                             \
            *nextptr++ = *inptr++;                                             \
            inptr += tiffmedian_samplesperpixel - 3;                           \
        }                                                                      \
    } while (0)
#define GetComponent(raw, cshift, c)                                           \
    do                                                                         \
    {                                                                          \
        (cshift) = raw;                                                        \
        if ((cshift) < 0)                                                      \
            (cshift) = 0;                                                      \
        else if ((cshift) >= MAX_COLOR)                                        \
            (cshift) = MAX_COLOR - 1;                                          \
        (c) = cshift;                                                          \
        (cshift) >>= COLOR_SHIFT;                                              \
    } while (0)

/* As tiffmedian_quant(), with Floyd-Steinberg dithering. */
int tiffmedian_quant_fsdither(TIFF *local_in, TIFF *local_out)
{
    unsigned char *outline, *inputline, *inptr;
    short *thisline, *nextline;
    unsigned char *outptr;
    short *thisptr, *nextptr;
    uint32_t i, j;
    uint32_t imax, jmax;
    int lastline, lastpixel;
    int ok = 1;

    imax = tiffmedian_imagelength - 1;
    jmax = tiffmedian_imagewidth - 1;
    inputline = (unsigned char *)_TIFFCheckMalloc(
        local_in, TIFFScanlineSize(local_in), sizeof(unsigned char),
        "input scanline buffer");
    thisline =
        (short *)_TIFFCheckMalloc(local_in, (tmsize_t)tiffmedian_imagewidth * 3,
                                  sizeof(short), "dither buffer");
    nextline =
        (short *)_TIFFCheckMalloc(local_in, (tmsize_t)tiffmedian_imagewidth * 3,
                                  sizeof(short), "dither buffer");
    outline = (unsigned char *)_TIFFCheckMalloc(
        local_out, TIFFScanlineSize(local_out), sizeof(unsigned char),
        "output scanline buffer");
    if (inputline == NULL || thisline == NULL || nextline == NULL ||
        outline == NULL)
    {
        ok = 0;
        goto bad;
    }

    GetInputLine(local_in, 0, goto bad); /* get first line */
    for (i = 0; i < tiffmedian_imagelength; ++i)
    {
        SWAP(short *, thisline, nextline);
        lastline = (i == imax);
        if (i <= imax)
        {
            GetInputLine(local_in, i, break);
        }
        thisptr = thisline;
        nextptr = nextline;
        outptr = outline;
        for (j = 0; j < tiffmedian_imagewidth; ++j)
        {
            int red, green, blue;
            int oval, r2, g2, b2;

            lastpixel = (j == jmax);
            GetComponent(*thisptr++, r2, red);
            GetComponent(*thisptr++, g2, green);
            GetComponent(*thisptr++, b2, blue);
            oval = (int)tiffmedian_histogram[r2][g2][b2];
            if (oval == -1)
            {
                int ci;
                int cj, tmp, d2, dist;
                C_cell *cell;

                cell = *(tiffmedian_ColorCells +
                         (((r2 >> (B_DEPTH - C_DEPTH)) << C_DEPTH * 2) +
                          ((g2 >> (B_DEPTH - C_DEPTH)) << C_DEPTH) +
                          (b2 >> (B_DEPTH - C_DEPTH))));
                if (cell == NULL)
                {
                    cell = tiffmedian_create_colorcell(red, green, blue);
                }
                dist = 9999999;
                for (ci = 0; ci < cell->num_ents && dist > cell->entries[ci][1];
                     ++ci)
                {
                    cj = cell->entries[ci][0];
                    d2 = (tiffmedian_rm[cj] >> COLOR_SHIFT) - r2;
                    d2 *= d2;
                    tmp = (tiffmedian_gm[cj] >> COLOR_SHIFT) - g2;
                    d2 += tmp * tmp;
                    tmp = (tiffmedian_bm[cj] >> COLOR_SHIFT) - b2;
                    d2 += tmp * tmp;
                    if (d2 < dist)
                    {
                        dist = d2;
                        oval = cj;
                    }
                }
                tiffmedian_histogram[r2][g2][b2] = (uint32_t)oval;
            }
            *outptr++ = (unsigned char)oval;
            /* Every colour cell holds at least one colour, so oval is set. */
            /* NOLINTNEXTLINE(clang-analyzer-security.ArrayBound) */
            red -= tiffmedian_rm[oval];
            green -= tiffmedian_gm[oval];
            blue -= tiffmedian_bm[oval];
            if (!lastpixel)
            {
                thisptr[0] = (short)(thisptr[0] + blue * 7 / 16);
                thisptr[1] = (short)(thisptr[1] + green * 7 / 16);
                thisptr[2] = (short)(thisptr[2] + red * 7 / 16);
            }
            if (!lastline)
            {
                if (j != 0)
                {
                    nextptr[-3] = (short)(nextptr[-3] + blue * 3 / 16);
                    nextptr[-2] = (short)(nextptr[-2] + green * 3 / 16);
                    nextptr[-1] = (short)(nextptr[-1] + red * 3 / 16);
                }
                nextptr[0] = (short)(nextptr[0] + blue * 5 / 16);
                nextptr[1] = (short)(nextptr[1] + green * 5 / 16);
                nextptr[2] = (short)(nextptr[2] + red * 5 / 16);
                if (!lastpixel)
                {
                    nextptr[3] = (short)(nextptr[3] + blue / 16);
                    nextptr[4] = (short)(nextptr[4] + green / 16);
                    nextptr[5] = (short)(nextptr[5] + red / 16);
                }
                nextptr += 3;
            }
        }
        if (TIFFWriteScanline(local_out, outline, i, 0) < 0)
        {
            ok = 0;
            break;
        }
    }
bad:
    _TIFFfree(inputline);
    _TIFFfree(thisline);
    _TIFFfree(nextline);
    _TIFFfree(outline);
    return ok;
}
