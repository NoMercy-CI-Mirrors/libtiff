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

static int rotateContigSamples8bits(uint16_t, uint16_t, uint16_t, uint32_t,
                                    uint32_t, uint32_t, uint8_t *, uint8_t *);
static int rotateContigSamples16bits(uint16_t, uint16_t, uint16_t, uint32_t,
                                     uint32_t, uint32_t, uint8_t *, uint8_t *);
static int rotateContigSamples24bits(uint16_t, uint16_t, uint16_t, uint32_t,
                                     uint32_t, uint32_t, uint8_t *, uint8_t *);
static int rotateContigSamples32bits(uint16_t, uint16_t, uint16_t, uint32_t,
                                     uint32_t, uint32_t, uint8_t *, uint8_t *);

int tiffcrop_correct_orientation(struct image_data *image,
                                 unsigned char **work_buff_ptr)
{
    uint16_t mirror, rotation;
    unsigned char *work_buff;

    work_buff = *work_buff_ptr;
    if ((image == NULL) || (work_buff == NULL))
    {
        TIFFError("correct_orientatin", "Invalid image or buffer pointer");
        return (-1);
    }

    if ((image->adjustments & MIRROR_HORIZ) ||
        (image->adjustments & MIRROR_VERT))
    {
        mirror = (uint16_t)(image->adjustments & MIRROR_BOTH);
        if (tiffcrop_mirrorImage(image->spp, image->bps, mirror, image->width,
                                 image->length, work_buff))
        {
            TIFFError("correct_orientation", "Unable to mirror image");
            return (-1);
        }
    }

    if (image->adjustments & ROTATE_ANY)
    {
        if (image->adjustments & ROTATECW_90)
        {
            rotation = (uint16_t)90;
        }
        else if (image->adjustments & ROTATECW_180)
        {
            rotation = (uint16_t)180;
        }
        else if (image->adjustments & ROTATECW_270)
        {
            rotation = (uint16_t)270;
        }
        else
        {
            TIFFError("correct_orientation", "Invalid rotation value: %u",
                      (unsigned int)(image->adjustments & ROTATE_ANY));
            return (-1);
        }
        /* Dummy variable in order not to switch two times the
         * image->width,->length within tiffcrop_rotateImage(),
         * but switch xres, yres there. */
        uint32_t width = image->width;
        uint32_t length = image->length;
        if (tiffcrop_rotateImage(rotation, image, &width, &length,
                                 work_buff_ptr, NULL, TRUE))
        {
            TIFFError("correct_orientation", "Unable to rotate image");
            return (-1);
        }
        image->orientation = ORIENTATION_TOPLEFT;
    }

    return (0);
} /* end tiffcrop_correct_orientation */

static int rotateContigSamples8bits(uint16_t rotation, uint16_t spp,
                                    uint16_t bps, uint32_t width,
                                    uint32_t length, uint32_t col, uint8_t *src,
                                    uint8_t *dst)
{
    int ready_bits = 0;
    uint32_t src_byte = 0, src_bit = 0;
    uint32_t row, rowsize = 0, bit_offset = 0;
    uint8_t matchbits = 0, maskbits = 0;
    uint8_t buff1 = 0, buff2 = 0;
    uint8_t *next;
    tsample_t sample;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("rotateContigSamples8bits",
                  "Invalid src or destination buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, __func__))
    {
        return (1);
    }
    ready_bits = 0;
    maskbits = (uint8_t)((uint8_t)-1 >> (8 - bps));
    buff2 = 0;

    for (row = 0; row < length; row++)
    {
        tmsize_t row_offset =
            _TIFFComputeRowOffset(NULL, rowsize, row, __func__);
        if (row_offset == 0 && row != 0)
        {
            TIFFError(__func__,
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col, sample, spp,
                                                  bps, __func__))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            switch (rotation)
            {
                case 90:
                    next = src + src_byte - row_offset;
                    break;
                case 270:
                {
                    tmsize_t next_offset =
                        _TIFFAddSSize(NULL, row_offset, src_byte, __func__);
                    if (next_offset == 0 && (row_offset != 0 || src_byte != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "sample offset");
                        return (1);
                    }
                    next = src + next_offset;
                    break;
                }
                default:
                    TIFFError("rotateContigSamples8bits",
                              "Invalid rotation %" PRIu16, rotation);
                    return (1);
            }
            matchbits = (uint8_t)(maskbits << (8 - src_bit - bps));
            buff1 = (uint8_t)(((*next) & matchbits) << (src_bit));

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

    if (ready_bits > 0)
    {
        buff1 = (uint8_t)(buff2 & ((unsigned int)255 << (8 - ready_bits)));
        *dst++ = buff1;
    }

    return (0);
} /* end rotateContigSamples8bits */

static int rotateContigSamples16bits(uint16_t rotation, uint16_t spp,
                                     uint16_t bps, uint32_t width,
                                     uint32_t length, uint32_t col,
                                     uint8_t *src, uint8_t *dst)
{
    int ready_bits = 0;
    uint32_t row, rowsize, bit_offset;
    uint32_t src_byte = 0, src_bit = 0;
    uint16_t matchbits = 0, maskbits = 0;
    uint16_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff = 0;
    uint8_t *next;
    tsample_t sample;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("rotateContigSamples16bits",
                  "Invalid src or destination buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, __func__))
    {
        return (1);
    }
    ready_bits = 0;
    maskbits = (uint16_t)((uint16_t)-1 >> (16 - bps));
    buff2 = 0;
    for (row = 0; row < length; row++)
    {
        tmsize_t row_offset =
            _TIFFComputeRowOffset(NULL, rowsize, row, __func__);
        if (row_offset == 0 && row != 0)
        {
            TIFFError(__func__,
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col, sample, spp,
                                                  bps, __func__))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            switch (rotation)
            {
                case 90:
                    next = src + src_byte - row_offset;
                    break;
                case 270:
                {
                    tmsize_t next_offset =
                        _TIFFAddSSize(NULL, row_offset, src_byte, __func__);
                    if (next_offset == 0 && (row_offset != 0 || src_byte != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "sample offset");
                        return (1);
                    }
                    next = src + next_offset;
                    break;
                }
                default:
                    TIFFError("rotateContigSamples8bits",
                              "Invalid rotation %" PRIu16, rotation);
                    return (1);
            }
            matchbits = (uint16_t)(maskbits << (16 - src_bit - bps));
            buff1 = (uint16_t)((next[0] << 8) | next[1]);

            buff1 = (uint16_t)((buff1 & matchbits) << (src_bit));

            /* If we have a full buffer's worth, write it out */
            if (ready_bits >= 8)
            {
                bytebuff = (uint8_t)(buff2 >> 8);
                *dst++ = bytebuff;
                ready_bits -= 8;
                /* shift in new bits */
                buff2 = (uint16_t)((buff2 << 8) | (buff1 >> ready_bits));
            }
            else
            { /* add another bps bits to the buffer */
                buff2 = (uint16_t)(buff2 | (buff1 >> ready_bits));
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
} /* end rotateContigSamples16bits */

static int rotateContigSamples24bits(uint16_t rotation, uint16_t spp,
                                     uint16_t bps, uint32_t width,
                                     uint32_t length, uint32_t col,
                                     uint8_t *src, uint8_t *dst)
{
    int ready_bits = 0;
    uint32_t row, rowsize, bit_offset;
    uint32_t src_byte = 0, src_bit = 0;
    uint32_t matchbits = 0, maskbits = 0;
    uint32_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0;
    uint8_t *next;
    tsample_t sample;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("rotateContigSamples24bits",
                  "Invalid src or destination buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, __func__))
    {
        return (1);
    }
    ready_bits = 0;
    maskbits = (uint32_t)-1 >> (32 - bps);
    buff2 = 0;
    for (row = 0; row < length; row++)
    {
        tmsize_t row_offset =
            _TIFFComputeRowOffset(NULL, rowsize, row, __func__);
        if (row_offset == 0 && row != 0)
        {
            TIFFError(__func__,
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col, sample, spp,
                                                  bps, __func__))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            switch (rotation)
            {
                case 90:
                    next = src + src_byte - row_offset;
                    break;
                case 270:
                {
                    tmsize_t next_offset =
                        _TIFFAddSSize(NULL, row_offset, src_byte, __func__);
                    if (next_offset == 0 && (row_offset != 0 || src_byte != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "sample offset");
                        return (1);
                    }
                    next = src + next_offset;
                    break;
                }
                default:
                    TIFFError("rotateContigSamples8bits",
                              "Invalid rotation %" PRIu16, rotation);
                    return (1);
            }
            matchbits = maskbits << (32 - src_bit - bps);
            buff1 = ((uint32_t)next[0] << 24) | ((uint32_t)next[1] << 16) |
                    ((uint32_t)next[2] << 8) | (uint32_t)next[3];
            buff1 = (buff1 & matchbits) << (src_bit);

            /* If we have a full buffer's worth, write it out */
            if (ready_bits >= 16)
            {
                bytebuff1 = (uint8_t)(buff2 >> 24);
                *dst++ = bytebuff1;
                bytebuff2 = (uint8_t)(buff2 >> 16);
                *dst++ = bytebuff2;
                ready_bits -= 16;

                /* shift in new bits */
                buff2 = (((buff2 & 0xffffU) << 16) | (buff1 >> ready_bits));
            }
            else
            { /* add another bps bits to the buffer */
                buff2 = (buff2 | (buff1 >> ready_bits));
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
} /* end rotateContigSamples24bits */

static int rotateContigSamples32bits(uint16_t rotation, uint16_t spp,
                                     uint16_t bps, uint32_t width,
                                     uint32_t length, uint32_t col,
                                     uint8_t *src, uint8_t *dst)
{
    int ready_bits = 0 /*, shift_width = 0 */;
    /* int    bytes_per_sample, bytes_per_pixel; */
    uint32_t row, rowsize, bit_offset;
    uint32_t src_byte, src_bit;
    uint64_t maskbits = 0, matchbits = 0;
    uint64_t buff1 = 0, buff2 = 0, buff3 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0, bytebuff3 = 0, bytebuff4 = 0;
    uint8_t *next;
    tsample_t sample;

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("rotateContigSamples24bits",
                  "Invalid src or destination buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, __func__))
    {
        return (1);
    }
    ready_bits = 0;
    maskbits = (uint64_t)-1 >> (64 - bps);
    buff2 = 0;
    for (row = 0; row < length; row++)
    {
        tmsize_t row_offset =
            _TIFFComputeRowOffset(NULL, rowsize, row, __func__);
        if (row_offset == 0 && row != 0)
        {
            TIFFError(__func__,
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        for (sample = 0; sample < spp; sample++)
        {
            if (tiffcrop_computeSampleBitOffset32(&bit_offset, col, sample, spp,
                                                  bps, __func__))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            switch (rotation)
            {
                case 90:
                    next = src + src_byte - row_offset;
                    break;
                case 270:
                {
                    tmsize_t next_offset =
                        _TIFFAddSSize(NULL, row_offset, src_byte, __func__);
                    if (next_offset == 0 && (row_offset != 0 || src_byte != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "sample offset");
                        return (1);
                    }
                    next = src + next_offset;
                    break;
                }
                default:
                    TIFFError("rotateContigSamples8bits",
                              "Invalid rotation %" PRIu16, rotation);
                    return (1);
            }
            matchbits = maskbits << (64 - src_bit - bps);
            /* Samples are packed MSB first in stream order on every host.
             * One can start 7 bits into next[0] and be 31 bits long, so it
             * can end in next[4]: read that byte only when it does. */
            buff3 = ((uint64_t)next[0] << 56) | ((uint64_t)next[1] << 48) |
                    ((uint64_t)next[2] << 40) | ((uint64_t)next[3] << 32);
            if (src_bit + bps > 32)
            {
                buff3 |= (uint64_t)next[4] << 24;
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
} /* end rotateContigSamples32bits */

/* Rotate an image by a multiple of 90 degrees clockwise */
int tiffcrop_rotateImage(uint16_t rotation, struct image_data *image,
                         uint32_t *img_width, uint32_t *img_length,
                         unsigned char **ibuff_ptr, size_t *rot_buf_size,
                         int rot_image_params)
{
    int shift_width;
    uint32_t bytes_per_pixel, bytes_per_sample;
    uint32_t row, rowsize;
    uint32_t i, col, width, length;
    uint32_t colsize, pix_offset;
    tmsize_t src_offset, dst_offset, col_offset;
    tmsize_t buffsize, allocsize;
    unsigned char *ibuff;
    unsigned char *src;
    unsigned char *dst;
    uint16_t spp, bps;
    float res_temp;
    unsigned char *rbuff = NULL;

    width = *img_width;
    length = *img_length;
    spp = image->spp;
    bps = image->bps;

    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, "rotateImage") ||
        tiffcrop_computeRowSize32(&colsize, length, spp, bps, "rotateImage"))
    {
        return (-1);
    }
    {
        uint64_t col_total =
            _TIFFMultiply64(NULL, colsize, width, "rotation buffer size");
        uint64_t row_total =
            _TIFFMultiply64(NULL, rowsize, length, "rotation buffer size");
        if (col_total == 0 || row_total == 0)
        {
            TIFFError("rotateImage",
                      "Integer overflow when calculating buffer size.");
            return (-1);
        }
        if (col_total > row_total)
        {
            tmsize_t col_pitch =
                _TIFFAddSSize(NULL, colsize, 1, "rotation buffer size");
            buffsize = _TIFFMultiplySSize(NULL, col_pitch, width,
                                          "rotation buffer size");
            if (col_pitch == 0 || buffsize == 0)
            {
                TIFFError("rotateImage",
                          "Integer overflow when calculating buffer size.");
                return (-1);
            }
        }
        else
        {
            tmsize_t row_pitch =
                _TIFFAddSSize(NULL, rowsize, 1, "rotation buffer size");
            buffsize = _TIFFMultiplySSize(NULL, row_pitch, length,
                                          "rotation buffer size");
            if (row_pitch == 0 || buffsize == 0)
            {
                TIFFError("rotateImage",
                          "Integer overflow when calculating buffer size.");
                return (-1);
            }
        }
    }

    allocsize = _TIFFAddSSize(NULL, buffsize, NUM_BUFF_OVERSIZE_BYTES,
                              "rotation buffer");
    if (allocsize == 0)
    {
        TIFFError("rotateImage",
                  "Integer overflow when calculating buffer size.");
        return (-1);
    }

    bytes_per_sample = (uint32_t)((bps + 7) / 8);
    if (tiffcrop_computeRowSize32(&bytes_per_pixel, 1, spp, bps, "rotateImage"))
    {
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

    switch (rotation)
    {
        case 0:
        case 360:
            return (0);
        case 90:
        case 180:
        case 270:
            break;
        default:
            TIFFError("rotateImage", "Invalid rotation angle %" PRIu16,
                      rotation);
            return (-1);
    }

    /* Add 3 padding bytes for tiffcrop_extractContigSamplesShifted32bits */
    rbuff = (unsigned char *)tiffcrop_limitMalloc(allocsize);
    if (!rbuff)
    {
        TIFFError("rotateImage",
                  "Unable to allocate rotation buffer of %" TIFF_SSIZE_FORMAT
                  " bytes ",
                  allocsize);
        return (-1);
    }
    _TIFFmemset(rbuff, '\0', allocsize);
    if (rot_buf_size != NULL)
    {
        *rot_buf_size = (size_t)buffsize;
    }

    ibuff = *ibuff_ptr;
    switch (rotation)
    {
        case 180:
            if ((bps % 8) == 0) /* byte aligned data */
            {
                src = ibuff;
                pix_offset = bytes_per_pixel;
                for (row = 0; row < length; row++)
                {
                    uint32_t dst_row = length - row - 1;
                    /* NOLINTBEGIN(readability-suspicious-call-argument):
                     * rowsize is the stride and dst_row the row */
                    dst_offset = _TIFFComputeRowOffset(NULL, rowsize, dst_row,
                                                       "rotateImage");
                    /* NOLINTEND(readability-suspicious-call-argument) */
                    if (dst_offset == 0 && dst_row != 0)
                    {
                        TIFFError("rotateImage",
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        _TIFFfree(rbuff);
                        return (-1);
                    }
                    for (col = 0; col < width; col++)
                    {
                        uint32_t dst_col = width - col - 1;
                        col_offset = _TIFFMultiplySSize(
                            NULL, dst_col, pix_offset, "column offset");
                        if (col_offset == 0 && dst_col != 0)
                        {
                            TIFFError("rotateImage",
                                      "Integer overflow detected while "
                                      "calculating column offset");
                            _TIFFfree(rbuff);
                            return (-1);
                        }
                        {
                            tmsize_t total_dst_offset = _TIFFAddSSize(
                                NULL, dst_offset, col_offset, "rotateImage");
                            if (total_dst_offset == 0 &&
                                (dst_offset != 0 || col_offset != 0))
                            {
                                TIFFError("rotateImage",
                                          "Integer overflow detected while "
                                          "calculating rotation offset");
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            dst = rbuff + total_dst_offset;
                        }

                        for (i = 0; i < bytes_per_pixel; i++)
                        {
                            *dst++ = *src++;
                        }
                    }
                }
            }
            else
            { /* non 8 bit per sample data */
                for (row = 0; row < length; row++)
                {
                    uint32_t dst_row = length - row - 1;
                    src_offset = _TIFFComputeRowOffset(NULL, rowsize, row,
                                                       "rotateImage");
                    /* NOLINTBEGIN(readability-suspicious-call-argument):
                     * rowsize is the stride and dst_row the row */
                    dst_offset = _TIFFComputeRowOffset(NULL, rowsize, dst_row,
                                                       "rotateImage");
                    /* NOLINTEND(readability-suspicious-call-argument) */
                    if ((src_offset == 0 && row != 0) ||
                        (dst_offset == 0 && dst_row != 0))
                    {
                        TIFFError("rotateImage",
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        _TIFFfree(rbuff);
                        return (-1);
                    }
                    src = ibuff + src_offset;
                    dst = rbuff + dst_offset;
                    switch (shift_width)
                    {
                        case 1:
                            if (bps == 1)
                            {
                                if (tiffcrop_reverseSamples8bits(
                                        spp, bps, width, src, dst))
                                {
                                    _TIFFfree(rbuff);
                                    return (-1);
                                }
                                break;
                            }
                            if (tiffcrop_reverseSamples16bits(spp, bps, width,
                                                              src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        case 2:
                            if (tiffcrop_reverseSamples24bits(spp, bps, width,
                                                              src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (tiffcrop_reverseSamples32bits(spp, bps, width,
                                                              src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        default:
                            TIFFError("rotateImage",
                                      "Unsupported bit depth %" PRIu16, bps);
                            _TIFFfree(rbuff);
                            return (-1);
                    }
                }
            }
            _TIFFfree(ibuff);
            *(ibuff_ptr) = rbuff;
            break;

        case 90:
            if ((bps % 8) == 0) /* byte aligned data */
            {
                for (col = 0; col < width; col++)
                {
                    tmsize_t src_row_offset = _TIFFComputeRowOffset(
                        NULL, rowsize, length - 1, "rotateImage");
                    tmsize_t src_col_offset = _TIFFMultiplySSize(
                        NULL, col, bytes_per_pixel, "column offset");
                    src_offset = _TIFFAddSSize(NULL, src_row_offset,
                                               src_col_offset, "rotateImage");
                    dst_offset = _TIFFComputeRowOffset(NULL, colsize, col,
                                                       "rotateImage");
                    if ((src_row_offset == 0 && length != 1) ||
                        (src_col_offset == 0 && col != 0) ||
                        (src_offset == 0 &&
                         (src_row_offset != 0 || src_col_offset != 0)) ||
                        (dst_offset == 0 && col != 0))
                    {
                        TIFFError("rotateImage",
                                  "Integer overflow detected while calculating "
                                  "rotation offset");
                        _TIFFfree(rbuff);
                        return (-1);
                    }
                    src = ibuff + src_offset;
                    dst = rbuff + dst_offset;
                    for (row = length; row > 0; row--)
                    {
                        for (i = 0; i < bytes_per_pixel; i++)
                        {
                            *dst++ = *(src + i);
                        }
                        src -= rowsize;
                    }
                }
            }
            else
            { /* non 8 bit per sample data */
                for (col = 0; col < width; col++)
                {
                    src_offset = _TIFFComputeRowOffset(
                        NULL, rowsize, length - 1, "rotateImage");
                    dst_offset = _TIFFComputeRowOffset(NULL, colsize, col,
                                                       "rotateImage");
                    if ((src_offset == 0 && length != 1) ||
                        (dst_offset == 0 && col != 0))
                    {
                        TIFFError("rotateImage",
                                  "Integer overflow detected while calculating "
                                  "rotation offset");
                        _TIFFfree(rbuff);
                        return (-1);
                    }
                    src = ibuff + src_offset;
                    dst = rbuff + dst_offset;
                    switch (shift_width)
                    {
                        case 1:
                            if (bps == 1)
                            {
                                if (rotateContigSamples8bits(rotation, spp, bps,
                                                             width, length, col,
                                                             src, dst))
                                {
                                    _TIFFfree(rbuff);
                                    return (-1);
                                }
                                break;
                            }
                            if (rotateContigSamples16bits(rotation, spp, bps,
                                                          width, length, col,
                                                          src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        case 2:
                            if (rotateContigSamples24bits(rotation, spp, bps,
                                                          width, length, col,
                                                          src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (rotateContigSamples32bits(rotation, spp, bps,
                                                          width, length, col,
                                                          src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        default:
                            TIFFError("rotateImage",
                                      "Unsupported bit depth %" PRIu16, bps);
                            _TIFFfree(rbuff);
                            return (-1);
                    }
                }
            }
            _TIFFfree(ibuff);
            *(ibuff_ptr) = rbuff;

            *img_width = length;
            *img_length = width;
            /* Only toggle image parameters if whole input image is rotated. */
            if (rot_image_params)
            {
                image->width = length;
                image->length = width;
                res_temp = image->xres;
                image->xres = image->yres;
                image->yres = res_temp;
            }
            break;

        case 270:
            if ((bps % 8) == 0) /* byte aligned data */
            {
                for (col = 0; col < width; col++)
                {
                    uint32_t dst_row = width - col - 1;
                    src_offset = _TIFFMultiplySSize(NULL, col, bytes_per_pixel,
                                                    "column offset");
                    dst_offset = _TIFFComputeRowOffset(NULL, colsize, dst_row,
                                                       "rotateImage");
                    if ((src_offset == 0 && col != 0) ||
                        (dst_offset == 0 && dst_row != 0))
                    {
                        TIFFError("rotateImage",
                                  "Integer overflow detected while calculating "
                                  "rotation offset");
                        _TIFFfree(rbuff);
                        return (-1);
                    }
                    src = ibuff + src_offset;
                    dst = rbuff + dst_offset;
                    for (row = length; row > 0; row--)
                    {
                        for (i = 0; i < bytes_per_pixel; i++)
                        {
                            *dst++ = *(src + i);
                        }
                        src += rowsize;
                    }
                }
            }
            else
            { /* non 8 bit per sample data */
                for (col = 0; col < width; col++)
                {
                    uint32_t dst_row = width - col - 1;
                    src_offset = 0;
                    dst_offset = _TIFFComputeRowOffset(NULL, colsize, dst_row,
                                                       "rotateImage");
                    if (dst_offset == 0 && dst_row != 0)
                    {
                        TIFFError("rotateImage",
                                  "Integer overflow detected while calculating "
                                  "rotation offset");
                        _TIFFfree(rbuff);
                        return (-1);
                    }
                    src = ibuff + src_offset;
                    dst = rbuff + dst_offset;
                    switch (shift_width)
                    {
                        case 1:
                            if (bps == 1)
                            {
                                if (rotateContigSamples8bits(rotation, spp, bps,
                                                             width, length, col,
                                                             src, dst))
                                {
                                    _TIFFfree(rbuff);
                                    return (-1);
                                }
                                break;
                            }
                            if (rotateContigSamples16bits(rotation, spp, bps,
                                                          width, length, col,
                                                          src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        case 2:
                            if (rotateContigSamples24bits(rotation, spp, bps,
                                                          width, length, col,
                                                          src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (rotateContigSamples32bits(rotation, spp, bps,
                                                          width, length, col,
                                                          src, dst))
                            {
                                _TIFFfree(rbuff);
                                return (-1);
                            }
                            break;
                        default:
                            TIFFError("rotateImage",
                                      "Unsupported bit depth %" PRIu16, bps);
                            _TIFFfree(rbuff);
                            return (-1);
                    }
                }
            }
            _TIFFfree(ibuff);
            *(ibuff_ptr) = rbuff;

            *img_width = length;
            *img_length = width;
            /* Only toggle image parameters if whole input image is rotated. */
            if (rot_image_params)
            {
                image->width = length;
                image->length = width;
                res_temp = image->xres;
                image->xres = image->yres;
                image->yres = res_temp;
            }
            break;
        default:
            break;
    }

    return (0);
} /* end tiffcrop_rotateImage */
