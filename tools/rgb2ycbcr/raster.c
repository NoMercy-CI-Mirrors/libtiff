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
int rgb2ycbcr_checkedRoundup32(TIFF *tif, uint32_t *result, uint32_t value,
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

tmsize_t rgb2ycbcr_computeYCbCrStripSize(TIFF *tif, uint32_t rows,
                                         uint32_t width, const char *where)
{
    uint64_t luma64 = _TIFFMultiply64(tif, rows, width, where);
    uint64_t subsampling64 = _TIFFMultiply64(tif, rgb2ycbcr_horizSubSampling,
                                             rgb2ycbcr_vertSubSampling, where);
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

int rgb2ycbcr_cvtStrip(TIFF *tif, unsigned char *op, uint32_t *raster,
                       uint32_t nrows, uint32_t width)
{
    uint32_t x;
    int clumpSize = rgb2ycbcr_vertSubSampling * rgb2ycbcr_horizSubSampling + 2;
    uint32_t *tp;
    tmsize_t row_advance = _TIFFComputeRowOffset(
        tif, width, rgb2ycbcr_vertSubSampling, "raster row offset");

    if (row_advance == 0 && width != 0 && rgb2ycbcr_vertSubSampling != 0)
    {
        return 0;
    }

    for (; nrows >= rgb2ycbcr_vertSubSampling;
         nrows -= rgb2ycbcr_vertSubSampling)
    {
        tp = raster;
        for (x = width; x >= rgb2ycbcr_horizSubSampling;
             x -= rgb2ycbcr_horizSubSampling)
        {
            rgb2ycbcr_cvtClump(op, tp, rgb2ycbcr_vertSubSampling,
                               rgb2ycbcr_horizSubSampling, width);
            op += clumpSize;
            tp += rgb2ycbcr_horizSubSampling;
        }
        if (x > 0)
        {
            rgb2ycbcr_cvtClump(op, tp, rgb2ycbcr_vertSubSampling, x, width);
            op += clumpSize;
        }
        raster -= row_advance;
    }
    if (nrows > 0)
    {
        tp = raster;
        for (x = width; x >= rgb2ycbcr_horizSubSampling;
             x -= rgb2ycbcr_horizSubSampling)
        {
            rgb2ycbcr_cvtClump(op, tp, nrows, rgb2ycbcr_horizSubSampling,
                               width);
            op += clumpSize;
            tp += rgb2ycbcr_horizSubSampling;
        }
        if (x > 0)
        {
            rgb2ycbcr_cvtClump(op, tp, nrows, x, width);
        }
    }
    return 1;
}

int rgb2ycbcr_cvtRaster(TIFF *tif, uint32_t *raster, uint32_t width,
                        uint32_t height)
{
    uint32_t y;
    tstrip_t strip = 0;
    tsize_t cc, acc;
    unsigned char *buf;
    uint32_t rwidth;
    uint32_t rheight;
    uint32_t nrows;
    uint32_t rnrows;

    if (!rgb2ycbcr_checkedRoundup32(tif, &rwidth, width,
                                    rgb2ycbcr_horizSubSampling,
                                    "rounded raster width") ||
        !rgb2ycbcr_checkedRoundup32(tif, &rheight, height,
                                    rgb2ycbcr_vertSubSampling,
                                    "rounded raster height"))
    {
        return 0;
    }
    nrows =
        (rgb2ycbcr_rowsperstrip > rheight ? rheight : rgb2ycbcr_rowsperstrip);
    if (nrows == 0)
    {
        return 0;
    }
    if (!rgb2ycbcr_checkedRoundup32(tif, &rnrows, nrows,
                                    rgb2ycbcr_vertSubSampling,
                                    "rounded strip height"))
    {
        return 0;
    }

    cc = rgb2ycbcr_computeYCbCrStripSize(tif, rnrows, rwidth,
                                         "YCbCr strip size");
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
            !rgb2ycbcr_cvtStrip(tif, buf, raster + raster_offset, nr, width))
        {
            _TIFFfree(buf);
            return 0;
        }
        if (!rgb2ycbcr_checkedRoundup32(tif, &nr, nr, rgb2ycbcr_vertSubSampling,
                                        "rounded strip height"))
        {
            _TIFFfree(buf);
            return 0;
        }
        acc = rgb2ycbcr_computeYCbCrStripSize(tif, nr, rwidth,
                                              "YCbCr strip size");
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
