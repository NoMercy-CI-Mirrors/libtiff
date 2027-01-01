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

uint16_t tiffmedian_rm[MAX_CMAP_SIZE];
uint16_t tiffmedian_gm[MAX_CMAP_SIZE];
uint16_t tiffmedian_bm[MAX_CMAP_SIZE];
C_cell **tiffmedian_ColorCells;

C_cell *tiffmedian_create_colorcell(int red, int green, int blue)
{
    int ir, ig, ib, i;
    C_cell *ptr;
    int mindist, next_n;
    int tmp, dist, n;

    ir = red >> (COLOR_DEPTH - C_DEPTH);
    ig = green >> (COLOR_DEPTH - C_DEPTH);
    ib = blue >> (COLOR_DEPTH - C_DEPTH);
    ptr = (C_cell *)_TIFFmalloc(sizeof(C_cell));
    if (ptr == NULL)
    {
        fprintf(stderr, "No space for color cell\n");
        exit(EXIT_FAILURE);
    }
    *(tiffmedian_ColorCells + (ptrdiff_t)ir * C_LEN * C_LEN +
      (ptrdiff_t)ig * C_LEN + ib) = ptr;
    ptr->num_ents = 0;

    /*
     * Step 1: find all colors inside this cell, while we're at
     *	   it, find distance of centermost point to furthest corner
     */
    mindist = 99999999;
    for (i = 0; i < tiffmedian_num_colors; ++i)
    {
        if (tiffmedian_rm[i] >> (COLOR_DEPTH - C_DEPTH) != ir ||
            tiffmedian_gm[i] >> (COLOR_DEPTH - C_DEPTH) != ig ||
            tiffmedian_bm[i] >> (COLOR_DEPTH - C_DEPTH) != ib)
        {
            continue;
        }
        ptr->entries[ptr->num_ents][0] = i;
        ptr->entries[ptr->num_ents][1] = 0;
        ++ptr->num_ents;
        tmp = tiffmedian_rm[i] - red;
        if (tmp < (MAX_COLOR / C_LEN / 2))
        {
            tmp = MAX_COLOR / C_LEN - 1 - tmp;
        }
        dist = tmp * tmp;
        tmp = tiffmedian_gm[i] - green;
        if (tmp < (MAX_COLOR / C_LEN / 2))
        {
            tmp = MAX_COLOR / C_LEN - 1 - tmp;
        }
        dist += tmp * tmp;
        tmp = tiffmedian_bm[i] - blue;
        if (tmp < (MAX_COLOR / C_LEN / 2))
        {
            tmp = MAX_COLOR / C_LEN - 1 - tmp;
        }
        dist += tmp * tmp;
        if (dist < mindist)
        {
            mindist = dist;
        }
    }

    /*
     * Step 3: find all points within that distance to cell.
     */
    for (i = 0; i < tiffmedian_num_colors; ++i)
    {
        if (tiffmedian_rm[i] >> (COLOR_DEPTH - C_DEPTH) == ir &&
            tiffmedian_gm[i] >> (COLOR_DEPTH - C_DEPTH) == ig &&
            tiffmedian_bm[i] >> (COLOR_DEPTH - C_DEPTH) == ib)
        {
            continue;
        }
        dist = 0;
        tmp = red - tiffmedian_rm[i];
        if (tmp <= 0)
        {
            tmp = tiffmedian_rm[i] - (red + MAX_COLOR / C_LEN - 1);
        }
        if (tmp > 0)
        {
            dist += tmp * tmp;
        }
        tmp = green - tiffmedian_gm[i];
        if (tmp <= 0)
        {
            tmp = tiffmedian_gm[i] - (green + MAX_COLOR / C_LEN - 1);
        }
        if (tmp > 0)
        {
            dist += tmp * tmp;
        }
        tmp = blue - tiffmedian_bm[i];
        if (tmp <= 0)
        {
            tmp = tiffmedian_bm[i] - (blue + MAX_COLOR / C_LEN - 1);
        }
        if (tmp > 0)
        {
            dist += tmp * tmp;
        }
        if (dist < mindist)
        {
            ptr->entries[ptr->num_ents][0] = i;
            ptr->entries[ptr->num_ents][1] = dist;
            ++ptr->num_ents;
        }
    }

    /*
     * Sort color cells by distance, use cheap exchange sort
     */
    for (n = ptr->num_ents - 1; n > 0; n = next_n)
    {
        next_n = 0;
        for (i = 0; i < n; ++i)
        {
            if (ptr->entries[i][1] > ptr->entries[i + 1][1])
            {
                tmp = ptr->entries[i][0];
                ptr->entries[i][0] = ptr->entries[i + 1][0];
                ptr->entries[i + 1][0] = tmp;
                tmp = ptr->entries[i][1];
                ptr->entries[i][1] = ptr->entries[i + 1][1];
                ptr->entries[i + 1][1] = tmp;
                next_n = i;
            }
        }
    }
    return (ptr);
}

void tiffmedian_map_colortable(void)
{
    uint32_t *histp = &tiffmedian_histogram[0][0][0];
    C_cell *cell = NULL;
    int j, tmp, d2, dist;
    int ir, ig, ib, i;

    for (ir = 0; ir < B_LEN; ++ir)
    {
        for (ig = 0; ig < B_LEN; ++ig)
        {
            for (ib = 0; ib < B_LEN; ++ib, histp++)
            {
                if (*histp == 0)
                {
                    *histp = (uint32_t)-1;
                    continue;
                }
                cell = *(tiffmedian_ColorCells +
                         (((ir >> (B_DEPTH - C_DEPTH)) << C_DEPTH * 2) +
                          ((ig >> (B_DEPTH - C_DEPTH)) << C_DEPTH) +
                          (ib >> (B_DEPTH - C_DEPTH))));
                if (cell == NULL)
                {
                    cell = tiffmedian_create_colorcell(ir << COLOR_SHIFT,
                                                       ig << COLOR_SHIFT,
                                                       ib << COLOR_SHIFT);
                }
                dist = 9999999;
                for (i = 0; i < cell->num_ents && dist > cell->entries[i][1];
                     ++i)
                {
                    j = cell->entries[i][0];
                    d2 = tiffmedian_rm[j] - (ir << COLOR_SHIFT);
                    d2 *= d2;
                    tmp = tiffmedian_gm[j] - (ig << COLOR_SHIFT);
                    d2 += tmp * tmp;
                    tmp = tiffmedian_bm[j] - (ib << COLOR_SHIFT);
                    d2 += tmp * tmp;
                    if (d2 < dist)
                    {
                        dist = d2;
                        *histp = (uint32_t)j;
                    }
                }
            }
        }
    }
}
