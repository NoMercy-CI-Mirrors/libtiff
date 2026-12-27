/*
 * Copyright (c) 1994-1997 Sam Leffler
 * Copyright (c) 1994-1997 Silicon Graphics, Inc.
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

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include "thumbnail.h"
#include "tiffio.h"
#include "tiffiop.h"

#ifndef TIFFhowmany8
#define TIFFhowmany8(x)                                                        \
    ((int)((((x) & 0x07) ? ((uint32_t)(x) >> 3) + 1 : (uint32_t)(x) >> 3)))
#endif

uint16_t thumbnail_photometric;  /* current photometric of raster */
uint32_t thumbnail_stepSrcWidth; /* src image stepping width */
uint32_t thumbnail_stepDstWidth; /* dest stepping width */
uint8_t *thumbnail_src0;         /* horizontal bit stepping (start) */
uint16_t *thumbnail_src1;        /* horizontal bit stepping (middle) */
uint8_t *thumbnail_src2;         /* horizontal bit stepping (end) */
uint32_t *thumbnail_rowoff;      /* row offset for stepping */
uint32_t *thumbnail_winwidth;    /* filter window width in pixels */
uint8_t thumbnail_cmap[256];     /* colormap indexes */
uint8_t thumbnail_bits[256];     /* count of bits set */

void thumbnail_setupBitsTables(void)
{
    int i;
    for (i = 0; i < 256; i++)
    {
        int n = 0;
        if (i & 0x01)
        {
            n++;
        }
        if (i & 0x02)
        {
            n++;
        }
        if (i & 0x04)
        {
            n++;
        }
        if (i & 0x08)
        {
            n++;
        }
        if (i & 0x10)
        {
            n++;
        }
        if (i & 0x20)
        {
            n++;
        }
        if (i & 0x40)
        {
            n++;
        }
        if (i & 0x80)
        {
            n++;
        }
        thumbnail_bits[i] = (uint8_t)n;
    }
}

static int clamp(float v, int low, int high)
{
    return (v<(float)low ? low : v>(float) high ? high : (int)v);
}

#ifndef M_E
#define M_E 2.7182818284590452354
#endif

void thumbnail_expFill(float pct[], uint32_t p, uint32_t n)
{
    uint32_t i;
    uint32_t c = (p * n) / 100;
    for (i = 1; i < c; i++)
    {
        pct[i] = (float)(1 - exp(i / ((double)(n - 1))) / M_E);
    }
    for (; i < n; i++)
    {
        pct[i] = 0.0f;
    }
}

void thumbnail_setupCmap(void)
{
    float pct[256]; /* known to be large enough */
    uint32_t i;
    pct[0] = 1; /* force white */
    switch (thumbnail_contrast)
    {
        case EXP50:
            thumbnail_expFill(pct, 50, 256);
            break;
        case EXP60:
            thumbnail_expFill(pct, 60, 256);
            break;
        case EXP70:
            thumbnail_expFill(pct, 70, 256);
            break;
        case EXP80:
            thumbnail_expFill(pct, 80, 256);
            break;
        case EXP90:
            thumbnail_expFill(pct, 90, 256);
            break;
        case EXP:
            thumbnail_expFill(pct, 100, 256);
            break;
        case LINEAR:
            for (i = 1; i < 256; i++)
            {
                pct[i] = 1 - ((float)i) / (256 - 1);
            }
            break;
        default:
            break;
    }
    switch (thumbnail_photometric)
    {
        case PHOTOMETRIC_MINISWHITE:
            for (i = 0; i < 256; i++)
            {
                thumbnail_cmap[i] =
                    (uint8_t)clamp(255 * pct[(256 - 1) - i], 0, 255);
            }
            break;
        case PHOTOMETRIC_MINISBLACK:
            for (i = 0; i < 256; i++)
            {
                thumbnail_cmap[i] = (uint8_t)clamp(255 * pct[i], 0, 255);
            }
            break;
        default:
            break;
    }
}

void thumbnail_initScale(void)
{
    thumbnail_src0 = (uint8_t *)_TIFFCheckMalloc(
        NULL, thumbnail_tnw, sizeof(uint8_t), "scale table");
    thumbnail_src1 = (uint16_t *)_TIFFCheckMalloc(
        NULL, thumbnail_tnw, sizeof(uint16_t), "scale table");
    thumbnail_src2 = (uint8_t *)_TIFFCheckMalloc(
        NULL, thumbnail_tnw, sizeof(uint8_t), "scale table");
    thumbnail_rowoff = (uint32_t *)_TIFFCheckMalloc(
        NULL, thumbnail_tnw, sizeof(uint32_t), "scale table");
    thumbnail_winwidth = (uint32_t *)_TIFFCheckMalloc(
        NULL, thumbnail_tnw, sizeof(uint32_t), "scale table");
    if (thumbnail_src0 == NULL || thumbnail_src1 == NULL ||
        thumbnail_src2 == NULL || thumbnail_rowoff == NULL ||
        thumbnail_winwidth == NULL)
    {
        TIFFError("thumbnail", "Can't allocate space for scale tables");
        exit(EXIT_FAILURE);
    }
    thumbnail_stepDstWidth = thumbnail_stepSrcWidth = 0;
    thumbnail_setupBitsTables();
}

/*
 * Calculate the horizontal accumulation parameters
 * according to the widths of the src and dst images.
 */
void thumbnail_setupStepTables(uint32_t sw)
{
    if (thumbnail_stepSrcWidth != sw || thumbnail_stepDstWidth != thumbnail_tnw)
    {
        /* err < limit <= UINT32_MAX, so err + step fits in 64 bits. */
        uint64_t step = sw;
        uint64_t limit = thumbnail_tnw;
        uint64_t err = 0;
        uint32_t sx = 0;
        uint32_t x;
        int fw;
        uint8_t b;
        for (x = 0; x < thumbnail_tnw; x++)
        {
            uint32_t sx0 = sx;
            err += step;
            while (err >= limit)
            {
                err -= limit;
                sx++;
            }
            thumbnail_rowoff[x] = sx0 >> 3;
            fw = (int)(sx - sx0); /* width */
            if (fw == 0)
            {
                /* Enlarging: sample the source pixel the window starts
                 * in (sx0 is always inside the row). */
                fw = 1;
            }
            thumbnail_winwidth[x] = (uint32_t)fw;
            b = (fw < 8) ? (uint8_t)(0xff << (8 - fw)) : (uint8_t)0xff;
            thumbnail_src0[x] = (uint8_t)(b >> (sx0 & 7));
            fw -= (int)(8 - (sx0 & 7));
            if (fw < 0)
            {
                fw = 0;
            }
            thumbnail_src1[x] = (uint16_t)(fw >> 3);
            fw -= (fw >> 3) << 3;
            thumbnail_src2[x] = (uint8_t)(0xff << (8 - fw));
        }
        thumbnail_stepSrcWidth = sw;
        thumbnail_stepDstWidth = thumbnail_tnw;
    }
}

void thumbnail_setrow(uint8_t *row, uint32_t nrows, const uint8_t *rows[])
{
    uint32_t x;
    for (x = 0; x < thumbnail_tnw; x++)
    {
        /* Normalise by this window's own width: the windows are not all
         * the same width when the widths do not divide evenly. */
        uint32_t area = nrows * thumbnail_winwidth[x];
        uint32_t mask0 = thumbnail_src0[x];
        uint32_t fw = thumbnail_src1[x];
        uint32_t mask1 = thumbnail_src2[x];
        uint32_t off = thumbnail_rowoff[x];
        uint32_t acc = 0;
        uint32_t y, i;
        for (y = 0; y < nrows; y++)
        {
            const uint8_t *src = rows[y] + off;
            acc += thumbnail_bits[*src++ & mask0];
            /* NOLINTBEGIN(bugprone-branch-clone): unrolled fall-through */
            switch (fw)
            {
                default:
                    for (i = fw; i > 8; i--)
                    {
                        acc += thumbnail_bits[*src++];
                    }
                    TIFF_FALLTHROUGH;
                case 8:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 7:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 6:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 5:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 4:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 3:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 2:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 1:
                    acc += thumbnail_bits[*src++];
                    TIFF_FALLTHROUGH;
                case 0:
                    break;
            }
            /* NOLINTEND(bugprone-branch-clone) */
            acc += thumbnail_bits[*src & mask1];
        }
        /* acc cannot exceed area, but clamp to the darkest level. */
        uint32_t level = 255 * acc / area;
        *row++ = thumbnail_cmap[level > 255 ? 255 : level];
    }
}

/*
 * Install the specified image.  The
 * image is resized to fit the display page using
 * a box filter.  The resultant pixels are mapped
 * with a user-selectable contrast curve.
 */
void thumbnail_setImage1(const uint8_t *br, uint32_t rw, uint32_t rh)
{
    /* err < limit <= UINT32_MAX, so err + step fits in 64 bits. */
    uint64_t step = rh;
    uint64_t limit = thumbnail_tnh;
    uint64_t err = 0;
    int bpr = TIFFhowmany8(rw);
    uint32_t sy = 0;
    uint8_t *row = thumbnail_thumbnail;
    uint32_t dy;
    for (dy = 0; dy < thumbnail_tnh; dy++)
    {
        const uint8_t *rows[256];
        uint32_t nrows = 1;
        tmsize_t row_offset =
            _TIFFComputeRowOffset(NULL, bpr, sy, "thumbnail row offset");
        if (row_offset == 0 && sy != 0 && bpr != 0)
        {
            TIFFError("thumbnail",
                      "Integer overflow detected while calculating row offset");
            exit(EXIT_FAILURE);
        }
        rows[0] = br + row_offset;
        err += step;
        while (err >= limit)
        {
            err -= limit;
            sy++;
            /* Cap at 256 rows but keep draining err so the Bresenham
             * accumulator stays in [0, limit).  A premature break here
             * would leave err >= limit and cause it to grow by
             * (step - 255*limit) each outer iteration, overflowing. */
            if (err >= limit && nrows < 256)
            {
                row_offset = _TIFFComputeRowOffset(NULL, bpr, sy,
                                                   "thumbnail row offset");
                if (row_offset == 0 && sy != 0 && bpr != 0)
                {
                    TIFFError("thumbnail",
                              "Integer overflow detected while calculating "
                              "row offset");
                    exit(EXIT_FAILURE);
                }
                rows[nrows++] = br + row_offset;
            }
        }
        thumbnail_setrow(row, nrows, rows);
        row += thumbnail_tnw;
    }
}

int thumbnail_setImage(const uint8_t *br, uint32_t rw, uint32_t rh)
{
    uint64_t requiredWidth;

    if (thumbnail_tnw == 0)
    {
        TIFFError("thumbnail", "Invalid thumbnail width");
        return 0;
    }
    /* The widest filter window, whose byte count thumbnail_src1[] holds. */
    requiredWidth = ((uint64_t)rw + thumbnail_tnw - 1) / thumbnail_tnw;
    if (requiredWidth == 0 || requiredWidth > UINT16_MAX)
    {
        TIFFError("thumbnail", "Image width exceeds the scaling limit");
        return 0;
    }
    thumbnail_setupStepTables(rw);
    thumbnail_setImage1(br, rw, rh);
    return 1;
}
