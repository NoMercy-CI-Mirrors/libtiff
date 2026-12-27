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

uint16_t photometric;         /* current photometric of raster */
static uint32_t stepSrcWidth; /* src image stepping width */
static uint32_t stepDstWidth; /* dest stepping width */
static uint8_t *src0;         /* horizontal bit stepping (start) */
static uint16_t *src1;        /* horizontal bit stepping (middle) */
static uint8_t *src2;         /* horizontal bit stepping (end) */
static uint32_t *rowoff;      /* row offset for stepping */
static uint32_t *winwidth;    /* filter window width in pixels */
static uint8_t cmap[256];     /* colormap indexes */
static uint8_t bits[256];     /* count of bits set */

static void setupBitsTables(void)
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
        bits[i] = (uint8_t)n;
    }
}

static int clamp(float v, int low, int high)
{
    return (v<(float)low ? low : v>(float) high ? high : (int)v);
}

#ifndef M_E
#define M_E 2.7182818284590452354
#endif

static void expFill(float pct[], uint32_t p, uint32_t n)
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

void setupCmap(void)
{
    float pct[256]; /* known to be large enough */
    uint32_t i;
    pct[0] = 1; /* force white */
    switch (contrast)
    {
        case EXP50:
            expFill(pct, 50, 256);
            break;
        case EXP60:
            expFill(pct, 60, 256);
            break;
        case EXP70:
            expFill(pct, 70, 256);
            break;
        case EXP80:
            expFill(pct, 80, 256);
            break;
        case EXP90:
            expFill(pct, 90, 256);
            break;
        case EXP:
            expFill(pct, 100, 256);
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
    switch (photometric)
    {
        case PHOTOMETRIC_MINISWHITE:
            for (i = 0; i < 256; i++)
            {
                cmap[i] = (uint8_t)clamp(255 * pct[(256 - 1) - i], 0, 255);
            }
            break;
        case PHOTOMETRIC_MINISBLACK:
            for (i = 0; i < 256; i++)
            {
                cmap[i] = (uint8_t)clamp(255 * pct[i], 0, 255);
            }
            break;
        default:
            break;
    }
}

void initScale(void)
{
    src0 =
        (uint8_t *)_TIFFCheckMalloc(NULL, tnw, sizeof(uint8_t), "scale table");
    src1 = (uint16_t *)_TIFFCheckMalloc(NULL, tnw, sizeof(uint16_t),
                                        "scale table");
    src2 =
        (uint8_t *)_TIFFCheckMalloc(NULL, tnw, sizeof(uint8_t), "scale table");
    rowoff = (uint32_t *)_TIFFCheckMalloc(NULL, tnw, sizeof(uint32_t),
                                          "scale table");
    winwidth = (uint32_t *)_TIFFCheckMalloc(NULL, tnw, sizeof(uint32_t),
                                            "scale table");
    if (src0 == NULL || src1 == NULL || src2 == NULL || rowoff == NULL ||
        winwidth == NULL)
    {
        TIFFError("thumbnail", "Can't allocate space for scale tables");
        exit(EXIT_FAILURE);
    }
    stepDstWidth = stepSrcWidth = 0;
    setupBitsTables();
}

/*
 * Calculate the horizontal accumulation parameters
 * according to the widths of the src and dst images.
 */
static void setupStepTables(uint32_t sw)
{
    if (stepSrcWidth != sw || stepDstWidth != tnw)
    {
        /* err < limit <= UINT32_MAX, so err + step fits in 64 bits. */
        uint64_t step = sw;
        uint64_t limit = tnw;
        uint64_t err = 0;
        uint32_t sx = 0;
        uint32_t x;
        int fw;
        uint8_t b;
        for (x = 0; x < tnw; x++)
        {
            uint32_t sx0 = sx;
            err += step;
            while (err >= limit)
            {
                err -= limit;
                sx++;
            }
            rowoff[x] = sx0 >> 3;
            fw = (int)(sx - sx0); /* width */
            if (fw == 0)
            {
                /* Enlarging: sample the source pixel the window starts
                 * in (sx0 is always inside the row). */
                fw = 1;
            }
            winwidth[x] = (uint32_t)fw;
            b = (fw < 8) ? (uint8_t)(0xff << (8 - fw)) : (uint8_t)0xff;
            src0[x] = (uint8_t)(b >> (sx0 & 7));
            fw -= (int)(8 - (sx0 & 7));
            if (fw < 0)
            {
                fw = 0;
            }
            src1[x] = (uint16_t)(fw >> 3);
            fw -= (fw >> 3) << 3;
            src2[x] = (uint8_t)(0xff << (8 - fw));
        }
        stepSrcWidth = sw;
        stepDstWidth = tnw;
    }
}

static void setrow(uint8_t *row, uint32_t nrows, const uint8_t *rows[])
{
    uint32_t x;
    for (x = 0; x < tnw; x++)
    {
        /* Normalise by this window's own width: the windows are not all
         * the same width when the widths do not divide evenly. */
        uint32_t area = nrows * winwidth[x];
        uint32_t mask0 = src0[x];
        uint32_t fw = src1[x];
        uint32_t mask1 = src2[x];
        uint32_t off = rowoff[x];
        uint32_t acc = 0;
        uint32_t y, i;
        for (y = 0; y < nrows; y++)
        {
            const uint8_t *src = rows[y] + off;
            acc += bits[*src++ & mask0];
            /* NOLINTBEGIN(bugprone-branch-clone): unrolled fall-through */
            switch (fw)
            {
                default:
                    for (i = fw; i > 8; i--)
                    {
                        acc += bits[*src++];
                    }
                    TIFF_FALLTHROUGH;
                case 8:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 7:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 6:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 5:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 4:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 3:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 2:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 1:
                    acc += bits[*src++];
                    TIFF_FALLTHROUGH;
                case 0:
                    break;
            }
            /* NOLINTEND(bugprone-branch-clone) */
            acc += bits[*src & mask1];
        }
        /* acc cannot exceed area, but clamp to the darkest level. */
        uint32_t level = 255 * acc / area;
        *row++ = cmap[level > 255 ? 255 : level];
    }
}

/*
 * Install the specified image.  The
 * image is resized to fit the display page using
 * a box filter.  The resultant pixels are mapped
 * with a user-selectable contrast curve.
 */
static void setImage1(const uint8_t *br, uint32_t rw, uint32_t rh)
{
    /* err < limit <= UINT32_MAX, so err + step fits in 64 bits. */
    uint64_t step = rh;
    uint64_t limit = tnh;
    uint64_t err = 0;
    int bpr = TIFFhowmany8(rw);
    uint32_t sy = 0;
    uint8_t *row = thumbnail;
    uint32_t dy;
    for (dy = 0; dy < tnh; dy++)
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
        setrow(row, nrows, rows);
        row += tnw;
    }
}

int setImage(const uint8_t *br, uint32_t rw, uint32_t rh)
{
    uint64_t requiredWidth;

    if (tnw == 0)
    {
        TIFFError("thumbnail", "Invalid thumbnail width");
        return 0;
    }
    /* The widest filter window, whose byte count src1[] holds. */
    requiredWidth = ((uint64_t)rw + tnw - 1) / tnw;
    if (requiredWidth == 0 || requiredWidth > UINT16_MAX)
    {
        TIFFError("thumbnail", "Image width exceeds the scaling limit");
        return 0;
    }
    setupStepTables(rw);
    setImage1(br, rw, rh);
    return 1;
}
