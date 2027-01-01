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
#include <string.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

static int reverseSamplesBytes(uint16_t, uint16_t, uint32_t, uint8_t *,
                               uint8_t *);

int tiffcrop_reverseSamples8bits(uint16_t spp, uint16_t bps, uint32_t width,
                                 uint8_t *ibuff, uint8_t *obuff)
{
    int ready_bits = 0;
    uint32_t col;
    uint32_t src_byte, src_bit;
    uint32_t bit_offset = 0;
    uint8_t match_bits = 0, mask_bits = 0;
    uint8_t buff1 = 0, buff2 = 0;
    unsigned char *src;
    unsigned char *dst;
    tsample_t sample;

    if ((ibuff == NULL) || (obuff == NULL))
    {
        TIFFError("reverseSamples8bits", "Invalid image or work buffer");
        return (1);
    }

    ready_bits = 0;
    mask_bits = (uint8_t)((uint8_t)-1 >> (8 - bps));
    dst = obuff;
    for (col = width; col > 0; col--)
    {
        /* Compute src byte(s) and bits within byte(s) */
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col - 1, sample,
                                                  spp, bps,
                                                  "reverseSamples8bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            src = ibuff + src_byte;
            match_bits = (uint8_t)(mask_bits << (8 - src_bit - bps));
            buff1 = (uint8_t)(((*src) & match_bits) << (src_bit));

            if (ready_bits < 8)
            {
                buff2 = (uint8_t)(buff2 | (buff1 >> ready_bits));
            }
            else /* If we have a full buffer's worth, write it out */
            {
                *dst++ = buff2;
                buff2 = buff1;
                ready_bits -= 8;
            }
            ready_bits += bps;
        }
    }
    if (ready_bits > 0)
    {
        buff1 = (uint8_t)(buff2 & ((unsigned int)255 << (8 - ready_bits)));
        *dst++ = buff1;
    }

    return (0);
} /* end tiffcrop_reverseSamples8bits */

int tiffcrop_reverseSamples16bits(uint16_t spp, uint16_t bps, uint32_t width,
                                  uint8_t *ibuff, uint8_t *obuff)
{
    int ready_bits = 0;
    uint32_t col;
    uint32_t src_byte = 0, high_bit = 0;
    uint32_t bit_offset = 0;
    uint16_t match_bits = 0, mask_bits = 0;
    uint16_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff = 0;
    unsigned char *src;
    unsigned char *dst;
    tsample_t sample;

    if ((ibuff == NULL) || (obuff == NULL))
    {
        TIFFError("reverseSample16bits", "Invalid image or work buffer");
        return (1);
    }

    ready_bits = 0;
    mask_bits = (uint16_t)((uint16_t)-1 >> (16 - bps));
    dst = obuff;
    for (col = width; col > 0; col--)
    {
        /* Compute src byte(s) and bits within byte(s) */
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col - 1, sample,
                                                  spp, bps,
                                                  "reverseSamples16bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            high_bit = bit_offset % 8;

            src = ibuff + src_byte;
            match_bits = (uint16_t)(mask_bits << (16 - high_bit - bps));
            buff1 = (uint16_t)((src[0] << 8) | src[1]);
            buff1 = (uint16_t)((buff1 & match_bits) << (high_bit));

            if (ready_bits < 8)
            { /* add another bps bits to the buffer */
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

    if (ready_bits > 0)
    {
        bytebuff = (uint8_t)(buff2 >> 8);
        *dst++ = bytebuff;
    }

    return (0);
} /* end tiffcrop_reverseSamples16bits */

int tiffcrop_reverseSamples24bits(uint16_t spp, uint16_t bps, uint32_t width,
                                  uint8_t *ibuff, uint8_t *obuff)
{
    int ready_bits = 0;
    uint32_t col;
    uint32_t src_byte = 0, high_bit = 0;
    uint32_t bit_offset = 0;
    uint32_t match_bits = 0, mask_bits = 0;
    uint32_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0;
    unsigned char *src;
    unsigned char *dst;
    tsample_t sample;

    if ((ibuff == NULL) || (obuff == NULL))
    {
        TIFFError("reverseSamples24bits", "Invalid image or work buffer");
        return (1);
    }

    ready_bits = 0;
    mask_bits = (uint32_t)-1 >> (32 - bps);
    dst = obuff;
    for (col = width; col > 0; col--)
    {
        /* Compute src byte(s) and bits within byte(s) */
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col - 1, sample,
                                                  spp, bps,
                                                  "reverseSamples24bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            high_bit = bit_offset % 8;

            src = ibuff + src_byte;
            match_bits = mask_bits << (32 - high_bit - bps);
            buff1 = (((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) |
                     ((uint32_t)src[2] << 8) | src[3]);
            buff1 = (buff1 & match_bits) << (high_bit);

            if (ready_bits < 16)
            { /* add another bps bits to the buffer */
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
} /* end tiffcrop_reverseSamples24bits */

int tiffcrop_reverseSamples32bits(uint16_t spp, uint16_t bps, uint32_t width,
                                  uint8_t *ibuff, uint8_t *obuff)
{
    int ready_bits = 0 /*, shift_width = 0 */;
    /* int    bytes_per_sample, bytes_per_pixel; */
    uint32_t bit_offset;
    uint32_t src_byte = 0, high_bit = 0;
    uint32_t col;
    uint64_t mask_bits = 0, match_bits = 0;
    uint64_t buff1 = 0, buff2 = 0, buff3 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0, bytebuff3 = 0, bytebuff4 = 0;
    unsigned char *src;
    unsigned char *dst;
    tsample_t sample;

    if ((ibuff == NULL) || (obuff == NULL))
    {
        TIFFError("reverseSamples32bits", "Invalid image or work buffer");
        return (1);
    }

    ready_bits = 0;
    mask_bits = (uint64_t)-1 >> (64 - bps);
    dst = obuff;

    for (col = width; col > 0; col--)
    {
        /* Compute src byte(s) and bits within byte(s) */
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col - 1, sample,
                                                  spp, bps,
                                                  "reverseSamples32bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            high_bit = bit_offset % 8;

            src = ibuff + src_byte;
            match_bits = mask_bits << (64 - high_bit - bps);
            /* Samples are packed MSB first in stream order on every host.
             * One can start 7 bits into src[0] and be 31 bits long, so it
             * can end in src[4]: read that byte only when it does. */
            buff3 = ((uint64_t)src[0] << 56) | ((uint64_t)src[1] << 48) |
                    ((uint64_t)src[2] << 40) | ((uint64_t)src[3] << 32);
            if (high_bit + bps > 32)
            {
                buff3 |= (uint64_t)src[4] << 24;
            }
            buff1 = (buff3 & match_bits) << (high_bit);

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
} /* end tiffcrop_reverseSamples32bits */

static int reverseSamplesBytes(uint16_t spp, uint16_t bps, uint32_t width,
                               uint8_t *src, uint8_t *dst)
{
    int i;
    uint32_t col, bytes_per_pixel;
    tmsize_t col_offset;
    uint8_t bytebuff1;
    unsigned char swapbuff[32];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("reverseSamplesBytes", "Invalid input or output buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&bytes_per_pixel, 1, spp, bps, __func__))
    {
        return (1);
    }
    if (bytes_per_pixel > sizeof(swapbuff))
    {
        TIFFError("reverseSamplesBytes", "bytes_per_pixel too large");
        return (1);
    }
    switch (bps / 8)
    {
        case 8: /* Use memcpy for multiple bytes per sample data */
        case 4:
        case 3:
        case 2:
            for (col = 0; col < (width / 2); col++)
            {
                col_offset = _TIFFMultiplySSize(NULL, col, bytes_per_pixel,
                                                "column offset");
                if (col_offset == 0 && col != 0)
                {
                    TIFFError("reverseSamplesBytes",
                              "Integer overflow detected while calculating "
                              "column offset");
                    return (1);
                }
                _TIFFmemcpy(swapbuff, src + col_offset, bytes_per_pixel);
                _TIFFmemcpy(src + col_offset,
                            dst - col_offset - bytes_per_pixel,
                            bytes_per_pixel);
                _TIFFmemcpy(dst - col_offset - bytes_per_pixel, swapbuff,
                            bytes_per_pixel);
            }
            break;
        case 1: /* Use byte copy only for single byte per sample data */
            for (col = 0; col < (width / 2); col++)
            {
                for (i = 0; i < spp; i++)
                {
                    bytebuff1 = *src;
                    *src++ = *(dst - spp + i);
                    *(dst - spp + i) = bytebuff1;
                }
                dst -= spp;
            }
            break;
        default:
            TIFFError("reverseSamplesBytes", "Unsupported bit depth %" PRIu16,
                      bps);
            return (1);
    }
    return (0);
} /* end reverseSamplesBytes */

/* Mirror an image horizontally or vertically */
int tiffcrop_mirrorImage(uint16_t spp, uint16_t bps, uint16_t mirror,
                         uint32_t width, uint32_t length, unsigned char *ibuff)
{
    int shift_width;
    uint32_t bytes_per_pixel, bytes_per_sample;
    uint32_t row, rowsize;
    tmsize_t row_offset;
    tmsize_t padded_rowsize;
    unsigned char *line_buff = NULL;
    unsigned char *src;
    unsigned char *dst;

    src = ibuff;
    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, "mirrorImage"))
    {
        return (-1);
    }
    if (tiffcrop_computePaddedSize(&padded_rowsize, rowsize, "mirrorImage"))
    {
        return (-1);
    }
    switch (mirror)
    {
        case MIRROR_BOTH:
        case MIRROR_VERT:
            line_buff = (unsigned char *)tiffcrop_limitMalloc(padded_rowsize);
            if (line_buff == NULL)
            {
                TIFFError("mirrorImage",
                          "Unable to allocate mirror line buffer of "
                          "%" TIFF_SSIZE_FORMAT " bytes",
                          padded_rowsize);
                return (-1);
            }
            _TIFFmemset(line_buff, '\0', padded_rowsize);

            row_offset =
                _TIFFComputeRowOffset(NULL, rowsize, length - 1, "mirrorImage");
            if (row_offset == 0 && length != 1)
            {
                TIFFError("mirrorImage",
                          "Integer overflow detected while calculating row "
                          "offset");
                _TIFFfree(line_buff);
                return (-1);
            }
            dst = ibuff + row_offset;
            for (row = 0; row < length / 2; row++)
            {
                _TIFFmemcpy(line_buff, src, rowsize);
                _TIFFmemcpy(src, dst, rowsize);
                _TIFFmemcpy(dst, line_buff, rowsize);
                src += (rowsize);
                dst -= (rowsize);
            }
            if (line_buff)
            {
                _TIFFfree(line_buff);
            }
            if (mirror == MIRROR_VERT)
            {
                break;
            }
            TIFF_FALLTHROUGH;
        case MIRROR_HORIZ:
            if ((bps % 8) == 0) /* byte aligned data */
            {
                for (row = 0; row < length; row++)
                {
                    tmsize_t row_offset_s = _TIFFComputeRowOffset(
                        NULL, rowsize, row, "mirrorImage");
                    if (row_offset_s == 0 && row != 0)
                    {
                        TIFFError("mirrorImage",
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        return (-1);
                    }
                    row_offset = row_offset_s;
                    src = ibuff + row_offset;
                    {
                        tmsize_t end_offset = _TIFFAddSSize(
                            NULL, row_offset, rowsize, "mirrorImage");
                        if (end_offset == 0 &&
                            (row_offset != 0 || rowsize != 0))
                        {
                            TIFFError("mirrorImage",
                                      "Integer overflow detected while "
                                      "calculating row offset");
                            return (-1);
                        }
                        dst = ibuff + end_offset;
                    }
                    if (reverseSamplesBytes(spp, bps, width, src, dst))
                    {
                        return (-1);
                    }
                }
            }
            else
            { /* non 8 bit per sample  data */
                line_buff =
                    (unsigned char *)tiffcrop_limitMalloc(padded_rowsize);
                if (!line_buff)
                {
                    TIFFError("mirrorImage",
                              "Unable to allocate mirror line buffer");
                    return (-1);
                }
                _TIFFmemset(line_buff, '\0', padded_rowsize);
                bytes_per_sample = (uint32_t)((bps + 7) / 8);
                if (tiffcrop_computeRowSize32(&bytes_per_pixel, 1, spp, bps,
                                              "mirrorImage"))
                {
                    _TIFFfree(line_buff);
                    return (-1);
                }
                if (bytes_per_pixel < (bytes_per_sample + 1))
                {
                    shift_width = (int)bytes_per_pixel;
                }
                else
                {
                    shift_width = (int)(bytes_per_sample + 1);
                }

                for (row = 0; row < length; row++)
                {
                    tmsize_t row_offset_s = _TIFFComputeRowOffset(
                        NULL, rowsize, row, "mirrorImage");
                    if (row_offset_s == 0 && row != 0)
                    {
                        TIFFError("mirrorImage",
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        _TIFFfree(line_buff);
                        return (-1);
                    }
                    row_offset = row_offset_s;
                    src = ibuff + row_offset;
                    _TIFFmemset(line_buff, '\0', padded_rowsize);
                    switch (shift_width)
                    {
                        case 1:
                            if (tiffcrop_reverseSamples16bits(spp, bps, width,
                                                              src, line_buff))
                            {
                                _TIFFfree(line_buff);
                                return (-1);
                            }
                            _TIFFmemcpy(src, line_buff, rowsize);
                            break;
                        case 2:
                            if (tiffcrop_reverseSamples24bits(spp, bps, width,
                                                              src, line_buff))
                            {
                                _TIFFfree(line_buff);
                                return (-1);
                            }
                            _TIFFmemcpy(src, line_buff, rowsize);
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (tiffcrop_reverseSamples32bits(spp, bps, width,
                                                              src, line_buff))
                            {
                                _TIFFfree(line_buff);
                                return (-1);
                            }
                            _TIFFmemcpy(src, line_buff, rowsize);
                            break;
                        default:
                            TIFFError("mirrorImage",
                                      "Unsupported bit depth %" PRIu16, bps);
                            _TIFFfree(line_buff);
                            return (-1);
                    }
                }
                if (line_buff)
                {
                    _TIFFfree(line_buff);
                }
            }
            break;

        default:
            TIFFError("mirrorImage", "Invalid mirror axis %" PRIu16, mirror);
            return (-1);
    }

    return (0);
}

/* Invert the light and dark values for a bilevel or grayscale image */
int tiffcrop_invertImage(uint16_t photometric, uint16_t spp, uint16_t bps,
                         uint32_t width, uint32_t length,
                         unsigned char *work_buff)
{
    uint32_t row, col;
    unsigned char *src;
    uint16_t *src_uint16;
    uint32_t *src_uint32;

    if (spp != 1)
    {
        TIFFError(
            "invertImage",
            "Image inversion not supported for more than one sample per pixel");
        return (-1);
    }

    if (photometric != PHOTOMETRIC_MINISWHITE &&
        photometric != PHOTOMETRIC_MINISBLACK)
    {
        TIFFError("invertImage",
                  "Only black and white and grayscale images can be inverted");
        return (-1);
    }

    src = work_buff;
    if (src == NULL)
    {
        TIFFError("invertImage", "Invalid crop buffer passed to invertImage");
        return (-1);
    }

    switch (bps)
    {
        case 32:
            /* src is the allocated crop buffer. */
            src_uint32 = TIFF_ALIGNED_CAST(uint32_t *, src);
            for (row = 0; row < length; row++)
            {
                for (col = 0; col < width; col++)
                {
                    *src_uint32 = ~(*src_uint32);
                    src_uint32++;
                }
            }
            break;
        case 16:
            /* src is the allocated crop buffer. */
            src_uint16 = TIFF_ALIGNED_CAST(uint16_t *, src);
            for (row = 0; row < length; row++)
            {
                for (col = 0; col < width; col++)
                {
                    *src_uint16 = (uint16_t)~(*src_uint16);
                    src_uint16++;
                }
            }
            break;
        case 8:
        case 4:
        case 2:
        case 1:
            for (row = 0; row < length; row++)
            {
                for (col = 0; col < width; col += (uint32_t)(8 / bps))
                {
                    *src = (unsigned char)~(*src);
                    src++;
                }
            }
            break;
        default:
            TIFFError("invertImage", "Unsupported bit depth %" PRIu16, bps);
            return (-1);
    }

    return (0);
}
