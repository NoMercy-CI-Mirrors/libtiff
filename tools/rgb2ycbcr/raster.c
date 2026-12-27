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

#include "rgb2ycbcr.h"
#include "tiffio.h"
#include "tiffiop.h"

/*
 * Convert a strip of RGB data to YCbCr and
 * sample to generate the output data.
 */
static int checkedRoundup32(TIFF *tif, uint32_t *result, uint32_t value,
                            uint16_t multiple, const char *where)
{
    uint64_t rounded64;
    uint32_t rounded32;

    if (multiple == 0)
    {
        return 0;
    }
    rounded64 = _TIFFAdd64(tif, value, (uint64_t)multiple - 1U, where);
    if (rounded64 == 0 && value != 0)
    {
        return 0;
    }
    rounded64 = _TIFFMultiply64(tif, rounded64 / multiple, multiple, where);
    rounded32 = _TIFFCastUInt64ToUInt32(tif, rounded64, where);
    if ((rounded64 == 0 && value != 0) || (rounded32 == 0 && rounded64 != 0))
    {
        return 0;
    }
    *result = rounded32;
    return 1;
}

static tmsize_t computeYCbCrStripSize(TIFF *tif, uint32_t rows, uint32_t width,
                                      const char *where)
{
    uint64_t luma64 = _TIFFMultiply64(tif, rows, width, where);
    uint64_t subsampling64 =
        _TIFFMultiply64(tif, horizSubSampling, vertSubSampling, where);
    uint64_t chroma_samples64;
    uint64_t chroma64;
    uint64_t total64;
    tmsize_t total;

    if ((luma64 == 0 && rows != 0 && width != 0) || subsampling64 == 0)
    {
        return 0;
    }
    chroma_samples64 = luma64 / subsampling64;
    chroma64 = _TIFFMultiply64(tif, chroma_samples64, 2, where);
    total64 = _TIFFAdd64(tif, luma64, chroma64, where);
    total = _TIFFCastUInt64ToSSize(tif, total64, where);
    if ((chroma64 == 0 && chroma_samples64 != 0) ||
        (total64 == 0 && (luma64 != 0 || chroma64 != 0)) ||
        (total == 0 && total64 != 0))
    {
        return 0;
    }
    return total;
}

static int cvtStrip(TIFF *tif, unsigned char *op, uint32_t *raster,
                    uint32_t nrows, uint32_t width)
{
    uint32_t x;
    int clumpSize = vertSubSampling * horizSubSampling + 2;
    uint32_t *tp;
    tmsize_t row_advance =
        _TIFFComputeRowOffset(tif, width, vertSubSampling, "raster row offset");

    if (row_advance == 0 && width != 0 && vertSubSampling != 0)
    {
        return 0;
    }

    for (; nrows >= vertSubSampling; nrows -= vertSubSampling)
    {
        tp = raster;
        for (x = width; x >= horizSubSampling; x -= horizSubSampling)
        {
            cvtClump(op, tp, vertSubSampling, horizSubSampling, width);
            op += clumpSize;
            tp += horizSubSampling;
        }
        if (x > 0)
        {
            cvtClump(op, tp, vertSubSampling, x, width);
            op += clumpSize;
        }
        raster -= row_advance;
    }
    if (nrows > 0)
    {
        tp = raster;
        for (x = width; x >= horizSubSampling; x -= horizSubSampling)
        {
            cvtClump(op, tp, nrows, horizSubSampling, width);
            op += clumpSize;
            tp += horizSubSampling;
        }
        if (x > 0)
        {
            cvtClump(op, tp, nrows, x, width);
        }
    }
    return 1;
}

int cvtRaster(TIFF *tif, uint32_t *raster, uint32_t width, uint32_t height)
{
    uint32_t y;
    tstrip_t strip = 0;
    tsize_t cc, acc;
    unsigned char *buf;
    uint32_t rwidth;
    uint32_t rheight;
    uint32_t nrows;
    uint32_t rnrows;

    if (!checkedRoundup32(tif, &rwidth, width, horizSubSampling,
                          "rounded raster width") ||
        !checkedRoundup32(tif, &rheight, height, vertSubSampling,
                          "rounded raster height"))
    {
        return 0;
    }
    nrows = (rowsperstrip > rheight ? rheight : rowsperstrip);
    if (nrows == 0)
    {
        return 0;
    }
    if (!checkedRoundup32(tif, &rnrows, nrows, vertSubSampling,
                          "rounded strip height"))
    {
        return 0;
    }

    cc = computeYCbCrStripSize(tif, rnrows, rwidth, "YCbCr strip size");
    if (cc == 0)
    {
        return 0;
    }
    buf = (unsigned char *)_TIFFCheckMalloc(tif, cc, sizeof(unsigned char),
                                            "YCbCr strip buffer");
    if (buf == NULL)
    {
        return 0;
    }
    for (y = height; y > 0; y -= (y > nrows ? nrows : y))
    {
        uint32_t nr = (y > nrows ? nrows : y);
        tmsize_t raster_offset =
            _TIFFComputeRowOffset(tif, width, y - 1, "raster row offset");
        if ((raster_offset == 0 && y != 1 && width != 0) ||
            !cvtStrip(tif, buf, raster + raster_offset, nr, width))
        {
            _TIFFfree(buf);
            return 0;
        }
        if (!checkedRoundup32(tif, &nr, nr, vertSubSampling,
                              "rounded strip height"))
        {
            _TIFFfree(buf);
            return 0;
        }
        acc = computeYCbCrStripSize(tif, nr, rwidth, "YCbCr strip size");
        if (acc == 0)
        {
            _TIFFfree(buf);
            return 0;
        }
        if (TIFFWriteEncodedStrip(tif, strip++, buf, acc) < 0)
        {
            _TIFFfree(buf);
            return (0);
        }
    }
    _TIFFfree(buf);
    return (1);
}
