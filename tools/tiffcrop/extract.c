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
#include <stdlib.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

static int extractContigSamples8bits(uint8_t *, uint8_t *, uint32_t, tsample_t,
                                     uint16_t, uint16_t, tsample_t, uint32_t,
                                     uint32_t);
static int extractContigSamples16bits(uint8_t *, uint8_t *, uint32_t, tsample_t,
                                      uint16_t, uint16_t, tsample_t, uint32_t,
                                      uint32_t);
static int extractContigSamples24bits(uint8_t *, uint8_t *, uint32_t, tsample_t,
                                      uint16_t, uint16_t, tsample_t, uint32_t,
                                      uint32_t);
static int extractContigSamples32bits(uint8_t *, uint8_t *, uint32_t, tsample_t,
                                      uint16_t, uint16_t, tsample_t, uint32_t,
                                      uint32_t);

/* Extract one or more samples from an interleaved buffer. If count == 1,
 * only the sample plane indicated by sample will be extracted.  If count > 1,
 * count samples beginning at sample will be extracted. Portions of a
 * scanline can be extracted by specifying a start and end value.
 */

int tiffcrop_extractContigSamplesBytes(uint8_t *in, uint8_t *out, uint32_t cols,
                                       tsample_t sample, uint16_t spp,
                                       uint16_t bps, tsample_t count,
                                       uint32_t start, uint32_t end)
{
    int i, bytes_per_sample, sindex;
    uint32_t col, dst_rowsize, bit_offset, numcols;
    uint32_t src_byte /*, src_bit */;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("extractContigSamplesBytes",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamplesBytes",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamplesBytes",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    if (tiffcrop_computeRowSize32(&dst_rowsize, end - start, count, bps,
                                  "extractContigSamplesBytes"))
    {
        return (1);
    }

    bytes_per_sample = ((bps + 7) / 8);
    /* Optimize case for copying all samples */
    if (count == spp)
    {
        uint32_t src_bit_offset;
        if (tiffcrop_computeBitOffset32(&src_bit_offset, start, spp, bps,
                                        "extractContigSamplesBytes"))
        {
            return (1);
        }
        src = in + src_bit_offset / 8;
        _TIFFmemcpy(dst, src, dst_rowsize);
    }
    else
    {
        for (col = start; col < end; col++)
        {
            for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
                 sindex++)
            {
                if (tiffcrop_computeSampleBitOffset32(
                        &bit_offset, col, (tsample_t)sindex, spp, bps,
                        "extractContigSamplesBytes"))
                {
                    return (1);
                }
                src_byte = bit_offset / 8;
                /* src_bit  = bit_offset % 8; */
                src = in + src_byte;
                for (i = 0; i < bytes_per_sample; i++)
                {
                    *dst++ = *src++;
                }
            }
        }
    }

    return (0);
} /* end tiffcrop_extractContigSamplesBytes */

static int extractContigSamples8bits(uint8_t *in, uint8_t *out, uint32_t cols,
                                     tsample_t sample, uint16_t spp,
                                     uint16_t bps, tsample_t count,
                                     uint32_t start, uint32_t end)
{
    int ready_bits = 0, sindex = 0;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint8_t maskbits = 0, matchbits = 0;
    uint8_t buff1 = 0, buff2 = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("extractContigSamples8bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamples8bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamples8bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    ready_bits = 0;
    maskbits = (uint8_t)((uint8_t)-1 >> (8 - bps));
    buff2 = 0;
    for (col = start; col < end; col++)
    { /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps, __func__))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(&sample_bit_offset, col,
                                                      (tsample_t)sindex, spp,
                                                      bps, __func__))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = (uint8_t)(maskbits << (8 - src_bit - bps));
            buff1 = (uint8_t)(((*src) & matchbits) << (src_bit));

            /* If we have a full buffer's worth, write it out */
            if (ready_bits >= 8)
            {
                *dst++ = buff2;
                buff2 = buff1;
                ready_bits -= 8;
            }
            else
            {
                buff2 = (uint8_t)(buff2 | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }

    while (ready_bits > 0)
    {
        buff1 = (uint8_t)(buff2 & ((unsigned int)255 << (8 - ready_bits)));
        *dst++ = buff1;
        ready_bits -= 8;
    }

    return (0);
} /* end extractContigSamples8bits */

static int extractContigSamples16bits(uint8_t *in, uint8_t *out, uint32_t cols,
                                      tsample_t sample, uint16_t spp,
                                      uint16_t bps, tsample_t count,
                                      uint32_t start, uint32_t end)
{
    int ready_bits = 0, sindex = 0;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint16_t maskbits = 0, matchbits = 0;
    uint16_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("extractContigSamples16bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamples16bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamples16bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    ready_bits = 0;
    maskbits = (uint16_t)((uint16_t)-1 >> (16 - bps));

    for (col = start; col < end; col++)
    { /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps, __func__))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(&sample_bit_offset, col,
                                                      (tsample_t)sindex, spp,
                                                      bps, __func__))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = (uint16_t)(maskbits << (16 - src_bit - bps));

            buff1 = (uint16_t)((src[0] << 8) | src[1]);

            buff1 = (uint16_t)((buff1 & matchbits) << (src_bit));
            if (ready_bits < 8) /* add another bps bits to the buffer */
            {
                buff2 = (uint16_t)(buff2 | (buff1 >> ready_bits));
            }
            else /* If we have a full buffer's worth, write it out */
            {
                bytebuff = (uint8_t)(buff2 >> 8);
                *dst++ = bytebuff;
                ready_bits -= 8;
                /* shift in new bits */
                buff2 = (uint16_t)((buff2 << 8) | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }

    /* catch any trailing bits at the end of the line */
    while (ready_bits > 0)
    {
        bytebuff = (uint8_t)(buff2 >> 8);
        *dst++ = bytebuff;
        buff2 = (uint16_t)((buff2 & 0xffU) << 8);
        ready_bits -= 8;
    }

    return (0);
} /* end extractContigSamples16bits */

static int extractContigSamples24bits(uint8_t *in, uint8_t *out, uint32_t cols,
                                      tsample_t sample, uint16_t spp,
                                      uint16_t bps, tsample_t count,
                                      uint32_t start, uint32_t end)
{
    int ready_bits = 0, sindex = 0;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint32_t maskbits = 0, matchbits = 0;
    uint32_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((in == NULL) || (out == NULL))
    {
        TIFFError("extractContigSamples24bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamples24bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamples24bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    ready_bits = 0;
    maskbits = (uint32_t)-1 >> (32 - bps);
    for (col = start; col < end; col++)
    {
        /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps, __func__))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(&sample_bit_offset, col,
                                                      (tsample_t)sindex, spp,
                                                      bps, __func__))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = maskbits << (32 - src_bit - bps);
            buff1 = (uint32_t)src[0] << 24;
            if (matchbits & 0x00ff0000)
            {
                buff1 |= (uint32_t)src[1] << 16;
            }
            if (matchbits & 0x0000ff00)
            {
                buff1 |= (uint32_t)src[2] << 8;
            }
            if (matchbits & 0x000000ff)
            {
                buff1 |= (uint32_t)src[3];
            }
            buff1 = (buff1 & matchbits) << (src_bit);

            if (ready_bits < 16) /* add another bps bits to the buffer */
            {
                buff2 = (buff2 | (buff1 >> ready_bits));
            }
            else /* If we have a full buffer's worth, write it out */
            {
                bytebuff1 = (uint8_t)(buff2 >> 24);
                *dst++ = bytebuff1;
                bytebuff2 = (uint8_t)(buff2 >> 16);
                *dst++ = bytebuff2;
                ready_bits -= 16;

                /* shift in new bits */
                buff2 = (((buff2 & 0xffffU) << 16) | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }

    /* catch any trailing bits at the end of the line */
    while (ready_bits > 0)
    {
        bytebuff1 = (uint8_t)(buff2 >> 24);
        *dst++ = bytebuff1;

        buff2 = (buff2 & 0xffffffU) << 8;
        ready_bits -= 8;
    }

    return (0);
} /* end extractContigSamples24bits */

static int extractContigSamples32bits(uint8_t *in, uint8_t *out, uint32_t cols,
                                      tsample_t sample, uint16_t spp,
                                      uint16_t bps, tsample_t count,
                                      uint32_t start, uint32_t end)
{
    int ready_bits = 0, sindex = 0 /*, shift_width = 0 */;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint64_t maskbits = 0, matchbits = 0;
    uint64_t buff1 = 0, buff2 = 0, buff3 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0, bytebuff3 = 0, bytebuff4 = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((in == NULL) || (out == NULL))
    {
        TIFFError("extractContigSamples32bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamples32bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamples32bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    /* shift_width = ((bps + 7) / 8) + 1; */
    ready_bits = 0;
    maskbits = (uint64_t)-1 >> (64 - bps);
    for (col = start; col < end; col++)
    {
        /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps, __func__))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(&sample_bit_offset, col,
                                                      (tsample_t)sindex, spp,
                                                      bps, __func__))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = maskbits << (64 - src_bit - bps);
            /* Samples are packed MSB first in stream order on every host.
             * One can start 7 bits into src[0] and be 31 bits long, so it
             * can end in src[4]: read that byte only when it does. */
            buff3 = ((uint64_t)src[0] << 56) | ((uint64_t)src[1] << 48) |
                    ((uint64_t)src[2] << 40) | ((uint64_t)src[3] << 32);
            if (src_bit + bps > 32)
            {
                buff3 |= (uint64_t)src[4] << 24;
            }
            buff1 = (buff3 & matchbits) << (src_bit);

            /* If we have a full buffer's worth, write it out */
            if (ready_bits >= 32)
            {
                bytebuff1 = (uint8_t)(buff2 >> 56);
                *dst++ = bytebuff1;
                bytebuff2 = (uint8_t)(buff2 >> 48);
                *dst++ = bytebuff2;
                bytebuff3 = (uint8_t)(buff2 >> 40);
                *dst++ = bytebuff3;
                bytebuff4 = (uint8_t)(buff2 >> 32);
                *dst++ = bytebuff4;
                ready_bits -= 32;

                /* shift in new bits */
                buff2 = (((buff2 & 0xffffffffU) << 32) | (buff1 >> ready_bits));
            }
            else
            { /* add another bps bits to the buffer */
                buff2 = (buff2 | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }
    while (ready_bits > 0)
    {
        bytebuff1 = (uint8_t)(buff2 >> 56);
        *dst++ = bytebuff1;
        buff2 = (buff2 & 0xffffffffffffffU) << 8;
        ready_bits -= 8;
    }

    return (0);
} /* end extractContigSamples32bits */

int tiffcrop_extractContigSamplesShifted8bits(uint8_t *in, uint8_t *out,
                                              uint32_t cols, tsample_t sample,
                                              uint16_t spp, uint16_t bps,
                                              tsample_t count, uint32_t start,
                                              uint32_t end, int shift)
{
    int ready_bits = 0, sindex = 0;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint8_t maskbits = 0, matchbits = 0;
    uint8_t buff1 = 0, buff2 = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("extractContigSamplesShifted8bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamplesShifted8bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamplesShifted8bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    ready_bits = shift;
    maskbits = (uint8_t)((uint8_t)-1 >> (8 - bps));
    buff2 = 0;
    for (col = start; col < end; col++)
    { /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps,
                                        "extractContigSamplesShifted8bits"))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(
                        &sample_bit_offset, col, (tsample_t)sindex, spp, bps,
                        "extractContigSamplesShifted8bits"))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = (uint8_t)(maskbits << (8 - src_bit - bps));
            buff1 = (uint8_t)(((*src) & matchbits) << (src_bit));
            if ((col == start) && (sindex == sample))
            {
                buff2 = (shift == 0)
                            ? 0U
                            : (uint8_t)((*dst >> (8 - shift)) << (8 - shift));
            }

            /* If we have a full buffer's worth, write it out */
            if (ready_bits >= 8)
            {
                *dst++ |= buff2;
                buff2 = buff1;
                ready_bits -= 8;
            }
            else
            {
                buff2 = (uint8_t)(buff2 | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }

    while (ready_bits > 0)
    {
        buff1 = (uint8_t)(buff2 & ((unsigned int)255 << (8 - ready_bits)));
        *dst++ = buff1;
        ready_bits -= 8;
    }

    return (0);
} /* end tiffcrop_extractContigSamplesShifted8bits */

int tiffcrop_extractContigSamplesShifted16bits(uint8_t *in, uint8_t *out,
                                               uint32_t cols, tsample_t sample,
                                               uint16_t spp, uint16_t bps,
                                               tsample_t count, uint32_t start,
                                               uint32_t end, int shift)
{
    int ready_bits = 0, sindex = 0;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint16_t maskbits = 0, matchbits = 0;
    uint16_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("extractContigSamplesShifted16bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamplesShifted16bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamplesShifted16bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    ready_bits = shift;
    maskbits = (uint16_t)((uint16_t)-1 >> (16 - bps));
    for (col = start; col < end; col++)
    { /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps,
                                        "extractContigSamplesShifted16bits"))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(
                        &sample_bit_offset, col, (tsample_t)sindex, spp, bps,
                        "extractContigSamplesShifted16bits"))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = (uint16_t)(maskbits << (16 - src_bit - bps));
            buff1 = (uint16_t)((src[0] << 8) | src[1]);

            if ((col == start) && (sindex == sample))
            {
                buff2 = (shift == 0)
                            ? 0U
                            : (uint16_t)((uint16_t)(*dst >> (8 - shift))
                                         << (16 - shift));
            }

            buff1 = (uint16_t)((buff1 & matchbits) << (src_bit));

            if (ready_bits < 8) /* add another bps bits to the buffer */
            {
                buff2 = (uint16_t)(buff2 | (buff1 >> ready_bits));
            }
            else /* If we have a full buffer's worth, write it out */
            {
                bytebuff = (uint8_t)(buff2 >> 8);
                *dst++ = bytebuff;
                ready_bits -= 8;
                /* shift in new bits */
                buff2 = (uint16_t)((buff2 << 8) | (buff1 >> ready_bits));
            }

            ready_bits += bps;
        }
    }

    /* catch any trailing bits at the end of the line */
    while (ready_bits > 0)
    {
        bytebuff = (uint8_t)(buff2 >> 8);
        *dst++ = bytebuff;
        buff2 = (uint16_t)((buff2 & 0xffU) << 8);
        ready_bits -= 8;
    }

    return (0);
} /* end tiffcrop_extractContigSamplesShifted16bits */

int tiffcrop_extractContigSamplesShifted24bits(uint8_t *in, uint8_t *out,
                                               uint32_t cols, tsample_t sample,
                                               uint16_t spp, uint16_t bps,
                                               tsample_t count, uint32_t start,
                                               uint32_t end, int shift)
{
    int ready_bits = 0, sindex = 0;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint32_t maskbits = 0, matchbits = 0;
    uint32_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((in == NULL) || (out == NULL))
    {
        TIFFError("extractContigSamplesShifted24bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    /*--- Remark, which is true for all those functions
     * extractCongigSamplesXXX() -- The mitigation of the start/end test does
     * not always make sense, because the function is often called with e.g.:
     *  start = 31; end = 32; cols = 32  to extract the last column in a 32x32
     * sample image. If then, a wrong parameter (e.g. cols = 10) is provided,
     * the mitigated settings would be start=0; end=1. Therefore, an error
     * message and no copy action might be the better reaction to wrong
     * parameter configurations.
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamplesShifted24bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamplesShifted24bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    ready_bits = shift;
    maskbits = (uint32_t)-1 >> (32 - bps);
    for (col = start; col < end; col++)
    {
        /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps,
                                        "extractContigSamplesShifted24bits"))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(
                        &sample_bit_offset, col, (tsample_t)sindex, spp, bps,
                        "extractContigSamplesShifted24bits"))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = maskbits << (32 - src_bit - bps);
            buff1 = (((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) |
                     ((uint32_t)src[2] << 8) | src[3]);

            if ((col == start) && (sindex == sample))
            {
                buff2 = (shift == 0)
                            ? 0U
                            : ((uint32_t)(*dst >> (8 - shift)) << (32 - shift));
            }

            buff1 = (buff1 & matchbits) << (src_bit);

            if (ready_bits < 16) /* add another bps bits to the buffer */
            {
                buff2 = (buff2 | (buff1 >> ready_bits));
            }
            else /* If we have a full buffer's worth, write it out */
            {
                bytebuff1 = (uint8_t)(buff2 >> 24);
                *dst++ = bytebuff1;
                bytebuff2 = (uint8_t)(buff2 >> 16);
                *dst++ = bytebuff2;
                ready_bits -= 16;

                /* shift in new bits */
                buff2 = (((buff2 & 0xffffU) << 16) | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }

    /* catch any trailing bits at the end of the line */
    while (ready_bits > 0)
    {
        bytebuff1 = (uint8_t)(buff2 >> 24);
        *dst++ = bytebuff1;

        buff2 = (buff2 & 0xffffffU) << 8;
        ready_bits -= 8;
    }

    return (0);
} /* end tiffcrop_extractContigSamplesShifted24bits */

int tiffcrop_extractContigSamplesShifted32bits(uint8_t *in, uint8_t *out,
                                               uint32_t cols, tsample_t sample,
                                               uint16_t spp, uint16_t bps,
                                               tsample_t count, uint32_t start,
                                               uint32_t end, int shift)
{
    int ready_bits = 0, sindex = 0 /*, shift_width = 0 */;
    uint32_t col, src_byte, src_bit, bit_offset, numcols;
    uint64_t maskbits = 0, matchbits = 0;
    uint64_t buff1 = 0, buff2 = 0, buff3 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0, bytebuff3 = 0, bytebuff4 = 0;
    uint8_t *src = in;
    uint8_t *dst = out;

    if ((in == NULL) || (out == NULL))
    {
        TIFFError("extractContigSamplesShifted32bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* Number of extracted columns shall be kept as (end-start + 1). Otherwise
     * buffer-overflow might occur. 'start' and 'col' count from 0 to (cols-1)
     * but 'end' is to be set one after the index of the last column to be
     * copied!
     */
    if (end >= start)
    {
        numcols = end - start;
    }
    else
    {
        numcols = start - end;
    }
    if ((start > end) || (start > cols))
    {
        TIFFError("extractContigSamplesShifted32bits",
                  "Invalid start column value %" PRIu32 " ignored", start);
        start = 0;
    }
    if ((end == 0) || (end > cols))
    {
        TIFFError("extractContigSamplesShifted32bits",
                  "Invalid end column value %" PRIu32 " ignored", end);
        end = cols;
    }
    if ((end - start) > numcols)
    {
        end = start + numcols;
    }

    /* shift_width = ((bps + 7) / 8) + 1; */
    ready_bits = shift;
    maskbits = (uint64_t)-1 >> (64 - bps);
    for (col = start; col < end; col++)
    {
        /* Compute src byte(s) and bits within byte(s) */
        if (tiffcrop_computeBitOffset32(&bit_offset, col, spp, bps,
                                        "extractContigSamplesShifted32bits"))
        {
            return (1);
        }
        for (sindex = sample; (sindex < spp) && (sindex < (sample + count));
             sindex++)
        {
            if (sindex == 0)
            {
                src_byte = bit_offset / 8;
                src_bit = bit_offset % 8;
            }
            else
            {
                uint32_t sample_bit_offset;
                if (tiffcrop_computeSampleBitOffset32(
                        &sample_bit_offset, col, (tsample_t)sindex, spp, bps,
                        "extractContigSamplesShifted32bits"))
                {
                    return (1);
                }
                src_byte = sample_bit_offset / 8;
                src_bit = sample_bit_offset % 8;
            }

            src = in + src_byte;
            matchbits = maskbits << (64 - src_bit - bps);
            /* Samples are packed MSB first in stream order on every host.
             * One can start 7 bits into src[0] and be 31 bits long, so it
             * can end in src[4]: read that byte only when it does. */
            buff3 = ((uint64_t)src[0] << 56) | ((uint64_t)src[1] << 48) |
                    ((uint64_t)src[2] << 40) | ((uint64_t)src[3] << 32);
            if (src_bit + bps > 32)
            {
                buff3 |= (uint64_t)src[4] << 24;
            }
            if ((col == start) && (sindex == sample))
            {
                buff2 = (shift == 0)
                            ? 0U
                            : ((uint64_t)(*dst >> (8 - shift)) << (64 - shift));
            }

            buff1 = (buff3 & matchbits) << (src_bit);

            if (ready_bits < 32)
            { /* add another bps bits to the buffer */
                buff2 = (buff2 | (buff1 >> ready_bits));
            }
            else /* If we have a full buffer's worth, write it out */
            {
                bytebuff1 = (uint8_t)(buff2 >> 56);
                *dst++ = bytebuff1;
                bytebuff2 = (uint8_t)(buff2 >> 48);
                *dst++ = bytebuff2;
                bytebuff3 = (uint8_t)(buff2 >> 40);
                *dst++ = bytebuff3;
                bytebuff4 = (uint8_t)(buff2 >> 32);
                *dst++ = bytebuff4;
                ready_bits -= 32;

                /* shift in new bits */
                buff2 = (((buff2 & 0xffffffffU) << 32) | (buff1 >> ready_bits));
            }
            ready_bits += bps;
        }
    }
    while (ready_bits > 0)
    {
        bytebuff1 = (uint8_t)(buff2 >> 56);
        *dst++ = bytebuff1;
        buff2 = (buff2 & 0xffffffffffffffU) << 8;
        ready_bits -= 8;
    }

    return (0);
} /* end tiffcrop_extractContigSamplesShifted32bits */

int tiffcrop_extractContigSamplesToBuffer(uint8_t *out, uint8_t *in,
                                          uint32_t rows, uint32_t cols,
                                          tsample_t sample, uint16_t spp,
                                          uint16_t bps, struct dump_opts *dump)
{
    int shift_width, bytes_per_sample, bytes_per_pixel;
    uint32_t src_rowsize, row, first_col = 0;
    uint32_t dst_rowsize;
    tsample_t count = 1;
    uint8_t *src, *dst;

    bytes_per_sample = ((bps + 7) / 8);
    {
        uint32_t bytes_per_pixel32;
        if (tiffcrop_computeRowSize32(&bytes_per_pixel32, 1, spp, bps,
                                      "extractContigSamplesToBuffer"))
        {
            return (1);
        }
        bytes_per_pixel = (int)bytes_per_pixel32;
    }
    if ((bps % 8) == 0)
    {
        shift_width = 0;
    }
    else
    {
        if (bytes_per_pixel < (bytes_per_sample + 1))
        {
            shift_width = bytes_per_pixel;
        }
        else
        {
            shift_width = bytes_per_sample + 1;
        }
    }
    {
        uint64_t src_rowsize64 =
            _TIFFComputeRowSize64(NULL, cols, spp, bps, "source row size");
        uint64_t dst_rowsize64 = _TIFFComputeRowSize64(NULL, cols, count, bps,
                                                       "destination row size");
        src_rowsize =
            _TIFFCastUInt64ToUInt32(NULL, src_rowsize64, "source row size");
        dst_rowsize = _TIFFCastUInt64ToUInt32(NULL, dst_rowsize64,
                                              "destination row size");
        if (src_rowsize64 == 0 || dst_rowsize64 == 0 || src_rowsize == 0 ||
            dst_rowsize == 0)
        {
            TIFFError("extractContigSamplesToBuffer",
                      "Integer overflow detected while calculating row size");
            return (1);
        }
    }

    if ((dump->outfile != NULL) && (dump->level == 4))
    {
        tiffcrop_dump_info(
            dump->outfile, dump->format, "extractContigSamplesToBuffer",
            "Sample %" PRIu32 ", %" PRIu32 " rows", sample + 1u, rows + 1u);
    }
    for (row = 0; row < rows; row++)
    {
        tmsize_t src_offset =
            _TIFFComputeRowOffset(NULL, src_rowsize, row, "source row offset");
        tmsize_t dst_offset = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                                    "destination row offset");
        if ((src_offset == 0 && row != 0) || (dst_offset == 0 && row != 0))
        {
            TIFFError("extractContigSamplesToBuffer",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        src = in + src_offset;
        dst = out + dst_offset;

        /* pack the data into the scanline */
        switch (shift_width)
        {
            case 0:
                if (tiffcrop_extractContigSamplesBytes(src, dst, cols, sample,
                                                       spp, bps, count,
                                                       first_col, cols))
                {
                    return (1);
                }
                break;
            case 1:
                if (bps == 1)
                {
                    if (extractContigSamples8bits(src, dst, cols, sample, spp,
                                                  bps, count, first_col, cols))
                    {
                        return (1);
                    }
                    break;
                }
                else if (extractContigSamples16bits(src, dst, cols, sample, spp,
                                                    bps, count, first_col,
                                                    cols))
                {
                    return (1);
                }
                break;
            case 2:
                if (extractContigSamples24bits(src, dst, cols, sample, spp, bps,
                                               count, first_col, cols))
                {
                    return (1);
                }
                break;
            case 3:
            case 4:
            case 5:
                if (extractContigSamples32bits(src, dst, cols, sample, spp, bps,
                                               count, first_col, cols))
                {
                    return (1);
                }
                break;
            default:
                TIFFError("extractContigSamplesToBuffer",
                          "Unsupported bit depth: %" PRIu16, bps);
                return (1);
        }
        if ((dump->outfile != NULL) && (dump->level == 4))
        {
            tiffcrop_dump_buffer(dump->outfile, dump->format, 1, dst_rowsize,
                                 row, dst);
        }
    }

    return (0);
} /* end tiffcrop_extractContigSamplesToBuffer */

int tiffcrop_extractContigSamplesToTileBuffer(
    uint8_t *out, uint8_t *in, uint32_t rows, uint32_t cols,
    uint32_t imagewidth, uint32_t local_tilewidth, tsample_t sample,
    uint16_t count, uint16_t spp, uint16_t bps, struct dump_opts *dump)
{
    int shift_width, bytes_per_sample, bytes_per_pixel;
    uint32_t src_rowsize, row;
    uint32_t dst_rowsize;
    uint8_t *src, *dst;

    bytes_per_sample = ((bps + 7) / 8);
    {
        uint32_t bytes_per_pixel32;
        if (tiffcrop_computeRowSize32(&bytes_per_pixel32, 1, spp, bps,
                                      "extractContigSamplesToTileBuffer"))
        {
            return (1);
        }
        bytes_per_pixel = (int)bytes_per_pixel32;
    }
    if ((bps % 8) == 0)
    {
        shift_width = 0;
    }
    else
    {
        if (bytes_per_pixel < (bytes_per_sample + 1))
        {
            shift_width = bytes_per_pixel;
        }
        else
        {
            shift_width = bytes_per_sample + 1;
        }
    }

    if ((dump->outfile != NULL) && (dump->level == 4))
    {
        tiffcrop_dump_info(
            dump->outfile, dump->format, "extractContigSamplesToTileBuffer",
            "Sample %" PRIu32 ", %" PRIu32 " rows", sample + 1u, rows + 1u);
    }

    {
        uint64_t src_rowsize64 = _TIFFComputeRowSize64(NULL, imagewidth, spp,
                                                       bps, "source row size");
        uint64_t dst_rowsize64 = _TIFFComputeRowSize64(
            NULL, local_tilewidth, count, bps, "destination row size");
        src_rowsize =
            _TIFFCastUInt64ToUInt32(NULL, src_rowsize64, "source row size");
        dst_rowsize = _TIFFCastUInt64ToUInt32(NULL, dst_rowsize64,
                                              "destination row size");
        if (src_rowsize64 == 0 || dst_rowsize64 == 0 || src_rowsize == 0 ||
            dst_rowsize == 0)
        {
            TIFFError("extractContigSamplesToTileBuffer",
                      "Integer overflow detected while calculating row size");
            return (1);
        }
    }

    for (row = 0; row < rows; row++)
    {
        tmsize_t src_offset =
            _TIFFComputeRowOffset(NULL, src_rowsize, row, "source row offset");
        tmsize_t dst_offset = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                                    "destination row offset");
        if ((src_offset == 0 && row != 0) || (dst_offset == 0 && row != 0))
        {
            TIFFError("extractContigSamplesToTileBuffer",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        src = in + src_offset;
        dst = out + dst_offset;

        /* pack the data into the scanline */
        switch (shift_width)
        {
            case 0:
                if (tiffcrop_extractContigSamplesBytes(
                        src, dst, cols, sample, spp, bps, count, 0, cols))
                {
                    return (1);
                }
                break;
            case 1:
                if (bps == 1)
                {
                    if (extractContigSamples8bits(src, dst, cols, sample, spp,
                                                  bps, count, 0, cols))
                    {
                        return (1);
                    }
                    break;
                }
                else if (extractContigSamples16bits(src, dst, cols, sample, spp,
                                                    bps, count, 0, cols))
                {
                    return (1);
                }
                break;
            case 2:
                if (extractContigSamples24bits(src, dst, cols, sample, spp, bps,
                                               count, 0, cols))
                {
                    return (1);
                }
                break;
            case 3:
            case 4:
            case 5:
                if (extractContigSamples32bits(src, dst, cols, sample, spp, bps,
                                               count, 0, cols))
                {
                    return (1);
                }
                break;
            default:
                TIFFError("extractContigSamplesToTileBuffer",
                          "Unsupported bit depth: %" PRIu16, bps);
                return (1);
        }
        if ((dump->outfile != NULL) && (dump->level == 4))
        {
            tiffcrop_dump_buffer(dump->outfile, dump->format, 1, dst_rowsize,
                                 row, dst);
        }
    }

    return (0);
} /* end tiffcrop_extractContigSamplesToTileBuffer */
