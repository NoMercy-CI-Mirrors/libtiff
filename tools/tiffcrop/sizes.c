/* tiffcrop.c -- a port of tiffcp.c extended to include manipulations of
 * the image data through additional options listed below
 *
 * Original code:
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 * Additions (c) Richard Nolde 2006-2010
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
 * IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS OR ANY OTHER COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL
 * DAMAGES OF ANY KIND, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND
 * ON ANY THEORY OF LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE
 * OR PERFORMANCE OF THIS SOFTWARE.
 */

#include "libport.h"
#include "tif_config.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiffcrop_computeBitOffset32(uint32_t *offset, uint32_t col, uint16_t spp,
                                uint16_t bps, const char *where)
{
    uint64_t offset64 = _TIFFComputeBitOffset(NULL, col, spp, bps, where);
    uint32_t offset32 = _TIFFCastUInt64ToUInt32(NULL, offset64, "bit offset");

    if ((offset64 == 0 && col != 0 && spp != 0 && bps != 0) ||
        (offset32 == 0 && offset64 != 0))
    {
        TIFFError(where,
                  "Integer overflow detected while calculating bit offset");
        return (1);
    }
    *offset = offset32;
    return (0);
}

int tiffcrop_computeSampleBitOffset32(uint32_t *offset, uint32_t col,
                                      tsample_t sample, uint16_t spp,
                                      uint16_t bps, const char *where)
{
    uint64_t base_offset64 = _TIFFComputeBitOffset(NULL, col, spp, bps, where);
    uint64_t sample_offset64 = _TIFFMultiply64(NULL, sample, bps, where);
    uint64_t offset64 = _TIFFAdd64(NULL, base_offset64, sample_offset64, where);
    uint32_t offset32 = _TIFFCastUInt64ToUInt32(NULL, offset64, where);

    if ((base_offset64 == 0 && col != 0 && spp != 0 && bps != 0) ||
        (sample_offset64 == 0 && sample != 0 && bps != 0) ||
        (offset64 == 0 && (base_offset64 != 0 || sample_offset64 != 0)) ||
        (offset32 == 0 && offset64 != 0))
    {
        TIFFError(where,
                  "Integer overflow detected while calculating sample bit "
                  "offset");
        return (1);
    }
    *offset = offset32;
    return (0);
}

/*
 * Several legacy tiffcrop paths store row sizes and offsets in uint32_t.
 * Keep those data types to avoid broader behavioral changes, but compute
 * intermediate values with checked helpers and range-check before narrowing.
 */
int tiffcrop_computeRowSize32(uint32_t *row_size, uint32_t width, uint16_t spp,
                              uint16_t bps, const char *where)
{
    uint64_t row_size64 = _TIFFComputeRowSize64(NULL, width, spp, bps, where);
    uint32_t row_size32 = _TIFFCastUInt64ToUInt32(NULL, row_size64, "row size");

    if (row_size64 == 0 || row_size32 == 0)
    {
        TIFFError(where,
                  "Integer overflow detected while calculating row size");
        return (1);
    }
    *row_size = row_size32;
    return (0);
}

int tiffcrop_computePaddedSize(tmsize_t *padded_size, tmsize_t size,
                               const char *where)
{
    tmsize_t checked_size =
        _TIFFAddSSize(NULL, size, NUM_BUFF_OVERSIZE_BYTES, where);
    if (checked_size == 0)
    {
        TIFFError(where,
                  "Integer overflow detected while calculating padded buffer "
                  "size");
        return (1);
    }
    *padded_size = checked_size;
    return (0);
}

int tiffcrop_computeCropBufferSize32(uint32_t *buffer_size, uint32_t width,
                                     uint32_t length, uint16_t spp,
                                     uint16_t bps, const char *where)
{
    uint64_t row_size64 = _TIFFComputeRowSize64(NULL, width, spp, bps, where);
    uint64_t rows64 = (uint64_t)length + 1U;
    uint64_t size64 = _TIFFMultiply64(NULL, row_size64, rows64, where);
    uint32_t size32 = _TIFFCastUInt64ToUInt32(NULL, size64, where);

    if (row_size64 == 0 || size64 == 0 || (size32 == 0 && size64 != 0))
    {
        TIFFError(where,
                  "Integer overflow detected while calculating crop buffer "
                  "size");
        return (1);
    }
    *buffer_size = size32;
    return (0);
}

/* Bounded uint32 accumulation helper used to guard zone/region dimensions
 * that are summed across multiple selections (combined_width, combined_length,
 * etc.). Returns 0 on success and -1 if the sum would exceed UINT32_MAX, in
 * which case it emits a TIFFError citing 'func' and 'what' (e.g. "zone width").
 */
int tiffcrop_safeAccumUInt32(uint32_t *acc, uint32_t delta, const char *func,
                             const char *what)
{
    if (*acc > UINT32_MAX - delta)
    {
        TIFFError(func, "Combined %s exceeds UINT32_MAX", what);
        return -1;
    }
    *acc += delta;
    return 0;
}
