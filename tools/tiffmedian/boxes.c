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
#include <stdio.h>
#include <stdlib.h>

#include "tiffio.h"
#include "tiffiop.h"
#include "tiffmedian.h"

uint32_t tiffmedian_histogram[B_LEN][B_LEN][B_LEN];
Colorbox *tiffmedian_freeboxes;
Colorbox *tiffmedian_usedboxes;

void tiffmedian_get_histogram(TIFF *local_in, Colorbox *box)
{
    unsigned char *inptr;
    int red, green, blue;
    uint32_t j, i;
    unsigned char *inputline;

    inputline = (unsigned char *)_TIFFmalloc(TIFFScanlineSize(local_in));
    if (inputline == NULL)
    {
        fprintf(stderr, "No space for scanline buffer\n");
        exit(EXIT_FAILURE);
    }
    box->rmin = box->gmin = box->bmin = 999;
    box->rmax = box->gmax = box->bmax = -1;
    {
        uint64_t total64 =
            _TIFFMultiply64(local_in, tiffmedian_imagewidth,
                            tiffmedian_imagelength, "image pixel count");
        uint32_t total32 =
            _TIFFCastUInt64ToUInt32(local_in, total64, "image pixel count");
        if ((total64 == 0 && tiffmedian_imagewidth != 0 &&
             tiffmedian_imagelength != 0) ||
            (total32 == 0 && total64 != 0))
        {
            fprintf(stderr, "Image is too large to quantize\n");
            _TIFFfree(inputline);
            exit(EXIT_FAILURE);
        }
        box->total = total32;
    }

    {
        uint32_t *ptr = &tiffmedian_histogram[0][0][0];
        for (i = B_LEN * B_LEN * B_LEN; i > 0; i--)
        {
            *ptr++ = 0;
        }
    }
    for (i = 0; i < tiffmedian_imagelength; i++)
    {
        if (TIFFReadScanline(local_in, inputline, i, 0) <= 0)
        {
            fprintf(stderr, "Error reading scanline\n");
            exit(EXIT_FAILURE);
        }
        inptr = inputline;
        for (j = tiffmedian_imagewidth; j > 0; j--)
        {
            red = *inptr++ >> COLOR_SHIFT;
            green = *inptr++ >> COLOR_SHIFT;
            blue = *inptr++ >> COLOR_SHIFT;
            inptr += tiffmedian_samplesperpixel - 3; /* skip extra samples */
            if ((red | green | blue) >= B_LEN)
            {
                fprintf(stderr, "Logic error. "
                                "Histogram array overflow!\n");
                exit(EXIT_FAILURE);
            }
            if (red < box->rmin)
            {
                box->rmin = red;
            }
            if (red > box->rmax)
            {
                box->rmax = red;
            }
            if (green < box->gmin)
            {
                box->gmin = green;
            }
            if (green > box->gmax)
            {
                box->gmax = green;
            }
            if (blue < box->bmin)
            {
                box->bmin = blue;
            }
            if (blue > box->bmax)
            {
                box->bmax = blue;
            }
            tiffmedian_histogram[red][green][blue]++;
        }
    }
    _TIFFfree(inputline);
}

Colorbox *tiffmedian_largest_box(void)
{
    Colorbox *p, *b;
    uint32_t size;

    b = NULL;
    size = 0;
    for (p = tiffmedian_usedboxes; p != NULL; p = p->next)
    {
        if ((p->rmax > p->rmin || p->gmax > p->gmin || p->bmax > p->bmin) &&
            p->total > size)
        {
            size = (b = p)->total;
        }
    }
    return (b);
}

void tiffmedian_splitbox(Colorbox *ptr)
{
    uint32_t hist2[B_LEN];
    int first = 0, last = 0;
    Colorbox *new_box;
    uint32_t *iptr, *histp;
    int i, j;
    int ir, ig, ib;
    uint32_t sum, sum1, sum2;
    enum
    {
        RED,
        GREEN,
        BLUE
    } axis;

    /*
     * See which axis is the largest, do a histogram along that
     * axis.  Split at median point.  Contract both new boxes to
     * fit points and return
     */
    i = ptr->rmax - ptr->rmin;
    if (i >= ptr->gmax - ptr->gmin && i >= ptr->bmax - ptr->bmin)
    {
        axis = RED;
    }
    else if (ptr->gmax - ptr->gmin >= ptr->bmax - ptr->bmin)
    {
        axis = GREEN;
    }
    else
    {
        axis = BLUE;
    }
    /* get histogram along longest axis */
    switch (axis)
    {
        case RED:
            histp = &hist2[ptr->rmin];
            for (ir = ptr->rmin; ir <= ptr->rmax; ++ir)
            {
                *histp = 0;
                for (ig = ptr->gmin; ig <= ptr->gmax; ++ig)
                {
                    iptr = &tiffmedian_histogram[ir][ig][ptr->bmin];
                    for (ib = ptr->bmin; ib <= ptr->bmax; ++ib)
                    {
                        *histp += *iptr++;
                    }
                }
                histp++;
            }
            first = ptr->rmin;
            last = ptr->rmax;
            break;
        case GREEN:
            histp = &hist2[ptr->gmin];
            for (ig = ptr->gmin; ig <= ptr->gmax; ++ig)
            {
                *histp = 0;
                for (ir = ptr->rmin; ir <= ptr->rmax; ++ir)
                {
                    iptr = &tiffmedian_histogram[ir][ig][ptr->bmin];
                    for (ib = ptr->bmin; ib <= ptr->bmax; ++ib)
                    {
                        *histp += *iptr++;
                    }
                }
                histp++;
            }
            first = ptr->gmin;
            last = ptr->gmax;
            break;
        case BLUE:
            histp = &hist2[ptr->bmin];
            for (ib = ptr->bmin; ib <= ptr->bmax; ++ib)
            {
                *histp = 0;
                for (ir = ptr->rmin; ir <= ptr->rmax; ++ir)
                {
                    iptr = &tiffmedian_histogram[ir][ptr->gmin][ib];
                    for (ig = ptr->gmin; ig <= ptr->gmax; ++ig)
                    {
                        *histp += *iptr;
                        iptr += B_LEN;
                    }
                }
                histp++;
            }
            first = ptr->bmin;
            last = ptr->bmax;
            break;
        default:
            break;
    }
    /* find median point */
    sum2 = ptr->total / 2;
    histp = &hist2[first];
    sum = 0;
    for (i = first; i <= last && (sum += *histp++) < sum2; ++i)
        ;
    if (i == first)
    {
        i++;
    }

    /* Create new box, re-allocate points */
    new_box = tiffmedian_freeboxes;
    tiffmedian_freeboxes = new_box->next;
    if (tiffmedian_freeboxes)
    {
        tiffmedian_freeboxes->prev = NULL;
    }
    if (tiffmedian_usedboxes)
    {
        tiffmedian_usedboxes->prev = new_box;
    }
    new_box->next = tiffmedian_usedboxes;
    tiffmedian_usedboxes = new_box;

    histp = &hist2[first];
    for (sum1 = 0, j = first; j < i; j++)
    {
        sum1 += *histp++;
    }
    for (sum2 = 0, j = i; j <= last; j++)
    {
        sum2 += *histp++;
    }
    new_box->total = sum1;
    ptr->total = sum2;

    new_box->rmin = ptr->rmin;
    new_box->rmax = ptr->rmax;
    new_box->gmin = ptr->gmin;
    new_box->gmax = ptr->gmax;
    new_box->bmin = ptr->bmin;
    new_box->bmax = ptr->bmax;
    switch (axis)
    {
        case RED:
            new_box->rmax = i - 1;
            ptr->rmin = i;
            break;
        case GREEN:
            new_box->gmax = i - 1;
            ptr->gmin = i;
            break;
        case BLUE:
            new_box->bmax = i - 1;
            ptr->bmin = i;
            break;
        default:
            break;
    }
    tiffmedian_shrinkbox(new_box);
    tiffmedian_shrinkbox(ptr);
}

void tiffmedian_shrinkbox(Colorbox *box)
{
    uint32_t *histp;
    int ir, ig, ib;

    if (box->rmax > box->rmin)
    {
        for (ir = box->rmin; ir <= box->rmax; ++ir)
        {
            for (ig = box->gmin; ig <= box->gmax; ++ig)
            {
                histp = &tiffmedian_histogram[ir][ig][box->bmin];
                for (ib = box->bmin; ib <= box->bmax; ++ib)
                {
                    if (*histp++ != 0)
                    {
                        box->rmin = ir;
                        goto have_rmin;
                    }
                }
            }
        }
    have_rmin:
        if (box->rmax > box->rmin)
        {
            for (ir = box->rmax; ir >= box->rmin; --ir)
            {
                for (ig = box->gmin; ig <= box->gmax; ++ig)
                {
                    histp = &tiffmedian_histogram[ir][ig][box->bmin];
                    ib = box->bmin;
                    for (; ib <= box->bmax; ++ib)
                    {
                        if (*histp++ != 0)
                        {
                            box->rmax = ir;
                            goto have_rmax;
                        }
                    }
                }
            }
        }
    }
have_rmax:
    if (box->gmax > box->gmin)
    {
        for (ig = box->gmin; ig <= box->gmax; ++ig)
        {
            for (ir = box->rmin; ir <= box->rmax; ++ir)
            {
                histp = &tiffmedian_histogram[ir][ig][box->bmin];
                for (ib = box->bmin; ib <= box->bmax; ++ib)
                {
                    if (*histp++ != 0)
                    {
                        box->gmin = ig;
                        goto have_gmin;
                    }
                }
            }
        }
    have_gmin:
        if (box->gmax > box->gmin)
        {
            for (ig = box->gmax; ig >= box->gmin; --ig)
            {
                for (ir = box->rmin; ir <= box->rmax; ++ir)
                {
                    histp = &tiffmedian_histogram[ir][ig][box->bmin];
                    ib = box->bmin;
                    for (; ib <= box->bmax; ++ib)
                    {
                        if (*histp++ != 0)
                        {
                            box->gmax = ig;
                            goto have_gmax;
                        }
                    }
                }
            }
        }
    }
have_gmax:
    if (box->bmax > box->bmin)
    {
        for (ib = box->bmin; ib <= box->bmax; ++ib)
        {
            for (ir = box->rmin; ir <= box->rmax; ++ir)
            {
                histp = &tiffmedian_histogram[ir][box->gmin][ib];
                for (ig = box->gmin; ig <= box->gmax; ++ig)
                {
                    if (*histp != 0)
                    {
                        box->bmin = ib;
                        goto have_bmin;
                    }
                    histp += B_LEN;
                }
            }
        }
    have_bmin:
        if (box->bmax > box->bmin)
        {
            for (ib = box->bmax; ib >= box->bmin; --ib)
            {
                for (ir = box->rmin; ir <= box->rmax; ++ir)
                {
                    histp = &tiffmedian_histogram[ir][box->gmin][ib];
                    ig = box->gmin;
                    for (; ig <= box->gmax; ++ig)
                    {
                        if (*histp != 0)
                        {
                            box->bmax = ib;
                            goto have_bmax;
                        }
                        histp += B_LEN;
                    }
                }
            }
        }
    }
have_bmax:;
}
