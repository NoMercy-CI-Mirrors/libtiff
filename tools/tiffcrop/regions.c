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

static int extractSeparateRegion(struct image_data *, struct crop_mask *,
                                 unsigned char *, unsigned char *, int);
static int extractCompositeRegions(struct image_data *, struct crop_mask *,
                                   unsigned char *, unsigned char *);

/* Extract multiple zones from an image and combine into a single composite
 * image.
 *
 * The caller must ensure that crop->combined_width and crop->combined_length
 * have been computed from crop->regionlist[] before crop_buff is allocated.
 * The copy loops below use crop->regionlist[] as the source of truth for the
 * actual regions to extract. If the precomputed composite dimensions are out of
 * sync with crop->regionlist[], crop_buff may be undersized.
 */
static int extractCompositeRegions(struct image_data *image,
                                   struct crop_mask *crop,
                                   unsigned char *read_buff,
                                   unsigned char *crop_buff)
{
    int shift_width, bytes_per_sample, bytes_per_pixel;
    uint32_t i, trailing_bits, prev_trailing_bits;
    uint32_t row, first_row, last_row, first_col, last_col;
    uint32_t src_rowsize, dst_rowsize, src_offset, dst_offset;
    uint32_t crop_width, crop_length, img_width /*, img_length */;
    uint32_t prev_length, prev_width, composite_width;
    uint64_t crop_bits64 = 0;
    uint16_t bps, spp;
    uint8_t *src, *dst;
    tsample_t count, sample = 0; /* Update to extract one or more samples */

    img_width = image->width;
    /* img_length = image->length; */
    bps = image->bps;
    spp = image->spp;
    count = spp;

    bytes_per_sample = ((bps + 7) / 8);
    {
        uint32_t bytes_per_pixel32;
        if (tiffcrop_computeRowSize32(&bytes_per_pixel32, 1, spp, bps,
                                      __func__))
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

    /* These are setup for adding additional sections */
    prev_width = prev_length = 0;
    prev_trailing_bits = 0;
    composite_width = crop->combined_width;
    crop->combined_width = 0;
    crop->combined_length = 0;

    /* If there is more than one region, check beforehand whether all the width
     * and length values of the regions are the same, respectively. */
    switch (crop->edge_ref)
    {
        default:
        case EDGE_TOP:
        case EDGE_BOTTOM:
            for (i = 1; i < crop->selections; i++)
            {
                uint32_t crop_width0 =
                    crop->regionlist[i - 1].x2 - crop->regionlist[i - 1].x1 + 1;
                uint32_t crop_width1 =
                    crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;
                if (crop_width0 != crop_width1)
                {
                    TIFFError("extractCompositeRegions",
                              "Only equal width regions can be combined for -E "
                              "top or bottom");
                    return (1);
                }
            }
            break;
        case EDGE_LEFT:
        case EDGE_RIGHT:
            for (i = 1; i < crop->selections; i++)
            {
                uint32_t crop_length0 =
                    crop->regionlist[i - 1].y2 - crop->regionlist[i - 1].y1 + 1;
                uint32_t crop_length1 =
                    crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;
                if (crop_length0 != crop_length1)
                {
                    TIFFError("extractCompositeRegions",
                              "Only equal length regions can be combined for "
                              "-E left or right");
                    return (1);
                }
            }
    }

    for (i = 0; i < crop->selections; i++)
    {
        /* rows, columns, width, length are expressed in pixels */
        first_row = crop->regionlist[i].y1;
        last_row = crop->regionlist[i].y2;
        first_col = crop->regionlist[i].x1;
        last_col = crop->regionlist[i].x2;

        crop_width = last_col - first_col + 1;
        crop_length = last_row - first_row + 1;

        /* These should not be needed for composite images */
        crop->regionlist[i].width = crop_width;
        crop->regionlist[i].length = crop_length;

        if (tiffcrop_computeRowSize32(&src_rowsize, img_width, spp, bps,
                                      __func__) ||
            tiffcrop_computeRowSize32(&dst_rowsize, crop_width, count, bps,
                                      __func__))
        {
            return (1);
        }

        switch (crop->edge_ref)
        {
            default:
            case EDGE_TOP:
            case EDGE_BOTTOM:
                crop->combined_width = crop_width;
                crop->combined_length += crop_length;

                for (row = first_row; row <= last_row; row++)
                {
                    tmsize_t src_offset_s =
                        _TIFFComputeRowOffset(NULL, src_rowsize, row, __func__);
                    tmsize_t dst_offset_s = _TIFFComputeRowOffset(
                        NULL, dst_rowsize, row - first_row, __func__);
                    src_offset = _TIFFCastUInt64ToUInt32(
                        NULL, (uint64_t)src_offset_s, __func__);
                    dst_offset = _TIFFCastUInt64ToUInt32(
                        NULL, (uint64_t)dst_offset_s, __func__);
                    if ((src_offset_s == 0 && row != 0) ||
                        (dst_offset_s == 0 && row != first_row) ||
                        (src_offset == 0 && src_offset_s != 0) ||
                        (dst_offset == 0 && dst_offset_s != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        return (1);
                    }
                    src = read_buff + src_offset;
                    {
                        tmsize_t prev_offset_s = _TIFFComputeRowOffset(
                            NULL, dst_rowsize, prev_length, __func__);
                        tmsize_t total_dst_offset = _TIFFAddSSize(
                            NULL, dst_offset_s, prev_offset_s, __func__);
                        if ((prev_offset_s == 0 && prev_length != 0) ||
                            (total_dst_offset == 0 &&
                             (dst_offset_s != 0 || prev_offset_s != 0)))
                        {
                            TIFFError(__func__,
                                      "Integer overflow detected while "
                                      "calculating buffer offset");
                            return (1);
                        }
                        dst = crop_buff + total_dst_offset;
                    }
                    switch (shift_width)
                    {
                        case 0:
                            if (tiffcrop_extractContigSamplesBytes(
                                    src, dst, img_width, sample, spp, bps,
                                    count, first_col, last_col + 1))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        case 1:
                            if (bps == 1)
                            {
                                if (tiffcrop_extractContigSamplesShifted8bits(
                                        src, dst, img_width, sample, spp, bps,
                                        count, first_col, last_col + 1,
                                        (int)prev_trailing_bits))
                                {
                                    TIFFError("extractCompositeRegions",
                                              "Unable to extract row %" PRIu32,
                                              row);
                                    return (1);
                                }
                                break;
                            }
                            else if (tiffcrop_extractContigSamplesShifted16bits(
                                         src, dst, img_width, sample, spp, bps,
                                         count, first_col, last_col + 1,
                                         (int)prev_trailing_bits))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        case 2:
                            if (tiffcrop_extractContigSamplesShifted24bits(
                                    src, dst, img_width, sample, spp, bps,
                                    count, first_col, last_col + 1,
                                    (int)prev_trailing_bits))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (tiffcrop_extractContigSamplesShifted32bits(
                                    src, dst, img_width, sample, spp, bps,
                                    count, first_col, last_col + 1,
                                    (int)prev_trailing_bits))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        default:
                            TIFFError("extractCompositeRegions",
                                      "Unsupported bit depth %" PRIu16, bps);
                            return (1);
                    }
                }
                prev_length += crop_length;
                break;
            case EDGE_LEFT: /* splice the pieces of each row together, side by
                               side */
            case EDGE_RIGHT:
                crop->combined_width += crop_width;
                crop->combined_length = crop_length;
                if (tiffcrop_computeRowSize32(&dst_rowsize, composite_width,
                                              count, bps, __func__))
                {
                    return (1);
                }
                {
                    crop_bits64 = _TIFFComputeBitOffset(NULL, crop_width, count,
                                                        bps, __func__);
                    if (crop_bits64 == 0 && crop_width != 0)
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "trailing bits");
                        return (1);
                    }
                    trailing_bits = (uint32_t)(crop_bits64 % 8);
                }
                for (row = first_row; row <= last_row; row++)
                {
                    tmsize_t src_offset_s =
                        _TIFFComputeRowOffset(NULL, src_rowsize, row, __func__);
                    tmsize_t dst_offset_s = _TIFFComputeRowOffset(
                        NULL, dst_rowsize, row - first_row, __func__);
                    src_offset = _TIFFCastUInt64ToUInt32(
                        NULL, (uint64_t)src_offset_s, __func__);
                    dst_offset = _TIFFCastUInt64ToUInt32(
                        NULL, (uint64_t)dst_offset_s, __func__);
                    if ((src_offset_s == 0 && row != 0) ||
                        (dst_offset_s == 0 && row != first_row) ||
                        (src_offset == 0 && src_offset_s != 0) ||
                        (dst_offset == 0 && dst_offset_s != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        return (1);
                    }
                    src = read_buff + src_offset;
                    {
                        tmsize_t total_dst_offset = _TIFFAddSSize(
                            NULL, dst_offset_s, prev_width, __func__);
                        if (total_dst_offset == 0 &&
                            (dst_offset_s != 0 || prev_width != 0))
                        {
                            TIFFError(__func__,
                                      "Integer overflow detected while "
                                      "calculating buffer offset");
                            return (1);
                        }
                        dst = crop_buff + total_dst_offset;
                    }

                    switch (shift_width)
                    {
                        case 0:
                            if (tiffcrop_extractContigSamplesBytes(
                                    src, dst, img_width, sample, spp, bps,
                                    count, first_col, last_col + 1))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        case 1:
                            if (bps == 1)
                            {
                                if (tiffcrop_extractContigSamplesShifted8bits(
                                        src, dst, img_width, sample, spp, bps,
                                        count, first_col, last_col + 1,
                                        (int)prev_trailing_bits))
                                {
                                    TIFFError("extractCompositeRegions",
                                              "Unable to extract row %" PRIu32,
                                              row);
                                    return (1);
                                }
                                break;
                            }
                            else if (tiffcrop_extractContigSamplesShifted16bits(
                                         src, dst, img_width, sample, spp, bps,
                                         count, first_col, last_col + 1,
                                         (int)prev_trailing_bits))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        case 2:
                            if (tiffcrop_extractContigSamplesShifted24bits(
                                    src, dst, img_width, sample, spp, bps,
                                    count, first_col, last_col + 1,
                                    (int)prev_trailing_bits))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (tiffcrop_extractContigSamplesShifted32bits(
                                    src, dst, img_width, sample, spp, bps,
                                    count, first_col, last_col + 1,
                                    (int)prev_trailing_bits))
                            {
                                TIFFError("extractCompositeRegions",
                                          "Unable to extract row %" PRIu32,
                                          row);
                                return (1);
                            }
                            break;
                        default:
                            TIFFError("extractCompositeRegions",
                                      "Unsupported bit depth %" PRIu16, bps);
                            return (1);
                    }
                }
                {
                    uint64_t prev_width64 =
                        _TIFFAdd64(NULL, prev_width, crop_bits64 / 8, __func__);
                    uint32_t prev_width32 =
                        _TIFFCastUInt64ToUInt32(NULL, prev_width64, __func__);
                    if ((prev_width64 == 0 &&
                         (prev_width != 0 || crop_bits64 >= 8)) ||
                        (prev_width32 == 0 && prev_width64 != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "composite width");
                        return (1);
                    }
                    prev_width = prev_width32;
                }
                prev_trailing_bits += trailing_bits;
                {
                    uint64_t prev_width64 = _TIFFAdd64(
                        NULL, prev_width, prev_trailing_bits / 8, __func__);
                    uint32_t prev_width32 =
                        _TIFFCastUInt64ToUInt32(NULL, prev_width64, __func__);
                    if ((prev_width64 == 0 &&
                         (prev_width != 0 || prev_trailing_bits >= 8)) ||
                        (prev_width32 == 0 && prev_width64 != 0))
                    {
                        TIFFError(__func__,
                                  "Integer overflow detected while calculating "
                                  "composite width");
                        return (1);
                    }
                    prev_width = prev_width32;
                }
                prev_trailing_bits %= 8;
                break;
        }
    }
    return (0);
} /* end extractCompositeRegions */

/* Copy a single region of input buffer to an output buffer.
 * The read functions used copy separate plane data into a buffer
 * as interleaved samples rather than separate planes so the same
 * logic works to extract regions regardless of the way the data
 * are organized in the input file. This function can be used to
 * extract one or more samples from the input image by updating the
 * parameters for starting sample and number of samples to copy in the
 * fifth and eighth arguments of the call to extractContigSamples.
 * They would be passed as new elements of the crop_mask struct.
 */

static int extractSeparateRegion(struct image_data *image,
                                 struct crop_mask *crop,
                                 unsigned char *read_buff,
                                 unsigned char *crop_buff, int region)
{
    int shift_width, prev_trailing_bits = 0;
    uint32_t bytes_per_sample, bytes_per_pixel;
    uint32_t src_rowsize, dst_rowsize;
    uint32_t row, first_row, last_row, first_col, last_col;
    uint32_t src_offset, dst_offset;
    uint32_t crop_width, crop_length, img_width /*, img_length */;
    uint16_t bps, spp;
    uint8_t *src, *dst;
    tsample_t count, sample = 0; /* Update to extract more or more samples */

    img_width = image->width;
    /* img_length = image->length; */
    bps = image->bps;
    spp = image->spp;
    count = spp;

    bytes_per_sample = (uint32_t)((bps + 7) / 8);
    if (tiffcrop_computeRowSize32(&bytes_per_pixel, 1, spp, bps, __func__))
    {
        return (1);
    }
    if ((bps % 8) == 0)
    {
        shift_width = 0; /* Byte aligned data only */
    }
    else
    {
        if (bytes_per_pixel < (bytes_per_sample + 1))
        {
            shift_width = (int)bytes_per_pixel;
        }
        else
        {
            shift_width = (int)(bytes_per_sample + 1);
        }
    }

    /* rows, columns, width, length are expressed in pixels */
    first_row = crop->regionlist[region].y1;
    last_row = crop->regionlist[region].y2;
    first_col = crop->regionlist[region].x1;
    last_col = crop->regionlist[region].x2;

    crop_width = last_col - first_col + 1;
    crop_length = last_row - first_row + 1;

    crop->regionlist[region].width = crop_width;
    crop->regionlist[region].length = crop_length;

    if (tiffcrop_computeRowSize32(&src_rowsize, img_width, spp, bps,
                                  __func__) ||
        tiffcrop_computeRowSize32(&dst_rowsize, crop_width, spp, bps, __func__))
    {
        return (1);
    }

    for (row = first_row; row <= last_row; row++)
    {
        tmsize_t src_offset_s =
            _TIFFComputeRowOffset(NULL, src_rowsize, row, __func__);
        tmsize_t dst_offset_s =
            _TIFFComputeRowOffset(NULL, dst_rowsize, row - first_row, __func__);
        src_offset =
            _TIFFCastUInt64ToUInt32(NULL, (uint64_t)src_offset_s, __func__);
        dst_offset =
            _TIFFCastUInt64ToUInt32(NULL, (uint64_t)dst_offset_s, __func__);
        if ((src_offset_s == 0 && row != 0) ||
            (dst_offset_s == 0 && row != first_row) ||
            (src_offset == 0 && src_offset_s != 0) ||
            (dst_offset == 0 && dst_offset_s != 0))
        {
            TIFFError(__func__,
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        src = read_buff + src_offset;
        dst = crop_buff + dst_offset;

        switch (shift_width)
        {
            case 0:
                if (tiffcrop_extractContigSamplesBytes(src, dst, img_width,
                                                       sample, spp, bps, count,
                                                       first_col, last_col + 1))
                {
                    TIFFError("extractSeparateRegion",
                              "Unable to extract row %" PRIu32, row);
                    return (1);
                }
                break;
            case 1:
                if (bps == 1)
                {
                    if (tiffcrop_extractContigSamplesShifted8bits(
                            src, dst, img_width, sample, spp, bps, count,
                            first_col, last_col + 1, prev_trailing_bits))
                    {
                        TIFFError("extractSeparateRegion",
                                  "Unable to extract row %" PRIu32, row);
                        return (1);
                    }
                    break;
                }
                else if (tiffcrop_extractContigSamplesShifted16bits(
                             src, dst, img_width, sample, spp, bps, count,
                             first_col, last_col + 1, prev_trailing_bits))
                {
                    TIFFError("extractSeparateRegion",
                              "Unable to extract row %" PRIu32, row);
                    return (1);
                }
                break;
            case 2:
                if (tiffcrop_extractContigSamplesShifted24bits(
                        src, dst, img_width, sample, spp, bps, count, first_col,
                        last_col + 1, prev_trailing_bits))
                {
                    TIFFError("extractSeparateRegion",
                              "Unable to extract row %" PRIu32, row);
                    return (1);
                }
                break;
            case 3:
            case 4:
            case 5:
                if (tiffcrop_extractContigSamplesShifted32bits(
                        src, dst, img_width, sample, spp, bps, count, first_col,
                        last_col + 1, prev_trailing_bits))
                {
                    TIFFError("extractSeparateRegion",
                              "Unable to extract row %" PRIu32, row);
                    return (1);
                }
                break;
            default:
                TIFFError("extractSeparateRegion",
                          "Unsupported bit depth %" PRIu16, bps);
                return (1);
        }
    }

    return (0);
} /* end extractSeparateRegion */

int tiffcrop_extractImageSection(struct image_data *image,
                                 struct pageseg *section,
                                 unsigned char *src_buff,
                                 unsigned char *sect_buff)
{
    unsigned char bytebuff1, bytebuff2;
#ifdef DEVELMODE
    /* unsigned  char *src, *dst; */
#endif

    uint32_t img_width, img_rowsize;
#ifdef DEVELMODE
    uint32_t img_length;
#endif
    uint32_t j, shift1, trailing_bits;
    uint32_t row, first_row, last_row, first_col, last_col;
    uint32_t src_offset, dst_offset, row_offset, col_offset;
    uint32_t offset1, full_bytes;
    uint32_t sect_width;
#ifdef DEVELMODE
    uint32_t sect_length;
#endif
    uint16_t bps, spp;

#ifdef DEVELMODE
    int k;
    unsigned char bitset;
#endif

    img_width = image->width;
#ifdef DEVELMODE
    img_length = image->length;
#endif
    bps = image->bps;
    spp = image->spp;

#ifdef DEVELMODE
    /* src = src_buff; */
    /* dst = sect_buff; */
#endif
    dst_offset = 0;

#ifdef DEVELMODE
    char bitarray[39];
#endif

    /* rows, columns, width, length are expressed in pixels
     * first_row, last_row, .. are index into image array starting at 0 to
     * width-1, last_col shall be also extracted.  */
    first_row = section->y1;
    last_row = section->y2;
    first_col = section->x1;
    last_col = section->x2;

    sect_width = last_col - first_col + 1;
#ifdef DEVELMODE
    sect_length = last_row - first_row + 1;
#endif
    /* The read function tiffcrop_loadImage() used copy separate plane data into
     * a buffer as interleaved samples rather than separate planes so the same
     * logic works to extract regions regardless of the way the data are
     * organized in the input file. Furthermore, bytes and bits are arranged in
     * buffer according to COMPRESSION=1 and FILLORDER=1
     */
    /* row size in full bytes of source image */
    {
        uint64_t img_rowsize64 =
            _TIFFComputeRowSize64(NULL, img_width, spp, bps, "image row size");
        img_rowsize =
            _TIFFCastUInt64ToUInt32(NULL, img_rowsize64, "image row size");
        if (img_rowsize64 == 0 || img_rowsize == 0)
        {
            TIFFError("extractImageSection",
                      "Integer overflow computing image row size");
            return (1);
        }
    }
    /* number of COMPLETE bytes per row in section */
    {
        uint64_t sect_bits =
            _TIFFComputeBitOffset(NULL, sect_width, spp, bps, "section size");
        if (sect_bits > UINT32_MAX)
        {
            TIFFError("extractImageSection",
                      "Integer overflow computing section size");
            return (1);
        }
        full_bytes = (uint32_t)(sect_bits / 8);
        /* trailing bits within the last byte of destination buffer */
        trailing_bits = (uint32_t)(sect_bits % 8);
    }

#ifdef DEVELMODE
    TIFFError("",
              "First row: %" PRIu32 ", last row: %" PRIu32
              ", First col: %" PRIu32 ", last col: %" PRIu32 "\n",
              first_row, last_row, first_col, last_col);
    TIFFError("",
              "Image width: %" PRIu32 ", Image length: %" PRIu32
              ", bps: %" PRIu16 ", spp: %" PRIu16 "\n",
              img_width, img_length, bps, spp);
    TIFFError("",
              "Sect  width: %" PRIu32 ",  Sect length: %" PRIu32
              ", full bytes: %" PRIu32 " trailing bits %" PRIu32 "\n",
              sect_width, sect_length, full_bytes, trailing_bits);
#endif

    if ((bps % 8) == 0)
    {
        uint64_t first_col_bits = _TIFFComputeBitOffset(
            NULL, first_col, spp, bps, "section column offset");
        col_offset = _TIFFCastUInt64ToUInt32(NULL, first_col_bits / 8,
                                             "section column offset");
        if ((first_col_bits == 0 && first_col != 0) ||
            (col_offset == 0 && first_col_bits != 0))
        {
            TIFFError("extractImageSection",
                      "Integer overflow computing section column offset");
            return (1);
        }
        for (row = first_row; row <= last_row; row++)
        {
            tmsize_t row_offset_s =
                _TIFFComputeRowOffset(NULL, img_rowsize, row, "row offset");
            uint64_t src_offset64;
            row_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)row_offset_s,
                                                 "row offset");
            if ((row_offset_s == 0 && row != 0) ||
                (row_offset == 0 && row_offset_s != 0))
            {
                TIFFError("extractImageSection",
                          "Integer overflow computing row offset");
                return (1);
            }
            src_offset64 = _TIFFAdd64(NULL, row_offset, col_offset,
                                      "section source offset");
            src_offset = _TIFFCastUInt64ToUInt32(NULL, src_offset64,
                                                 "section source offset");
            if ((src_offset64 == 0 && (row_offset != 0 || col_offset != 0)) ||
                (src_offset == 0 && src_offset64 != 0))
            {
                TIFFError("extractImageSection",
                          "Integer overflow computing source offset");
                return (1);
            }

#ifdef DEVELMODE
            TIFFError("", "Src offset: %8" PRIu32 ", Dst offset: %8" PRIu32,
                      src_offset, dst_offset);
#endif
            if (((int64_t)src_offset + full_bytes) >= tiffcrop_check_buffsize)
            {
                printf(
                    "Bad input. Preventing reading outside of input buffer.\n");
                return (-1);
            }
            _TIFFmemcpy(sect_buff + dst_offset, src_buff + src_offset,
                        full_bytes);
            dst_offset += full_bytes;
        }
    }
    else
    { /* bps != 8 */
        uint64_t first_col_bits = _TIFFComputeBitOffset(
            NULL, first_col, spp, bps, "section column offset");
        if (first_col_bits == 0 && first_col != 0)
        {
            TIFFError("extractImageSection",
                      "Integer overflow computing section column offset");
            return (1);
        }
        shift1 = (uint32_t)(first_col_bits % 8);
        /* shift1 = bits to skip in the first byte of source buffer */
        for (row = first_row; row <= last_row; row++)
        {
            /* pull out the first byte */
            tmsize_t row_offset_s =
                _TIFFComputeRowOffset(NULL, img_rowsize, row, "row offset");
            uint64_t offset1_64;
            row_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)row_offset_s,
                                                 "row offset");
            if ((row_offset_s == 0 && row != 0) ||
                (row_offset == 0 && row_offset_s != 0))
            {
                TIFFError("extractImageSection",
                          "Integer overflow computing row offset");
                return (1);
            }
            offset1_64 = _TIFFAdd64(NULL, row_offset, first_col_bits / 8,
                                    "section source offset");
            offset1 = _TIFFCastUInt64ToUInt32(NULL, offset1_64,
                                              "section source offset");
            if ((offset1_64 == 0 &&
                 (row_offset != 0 || (first_col_bits / 8) != 0)) ||
                (offset1 == 0 && offset1_64 != 0))
            {
                TIFFError("extractImageSection",
                          "Integer overflow computing source offset");
                return (1);
            }
            /* offset1 = offset into source of byte with first bits to be
             * extracted */

#ifdef DEVELMODE
            for (j = 0, k = 7; j < 8; j++, k--)
            {
                bitset =
                    *(src_buff + offset1) & (((unsigned char)1 << k)) ? 1 : 0;
                bitarray[j] = (bitset) ? '1' : '0';
            }
            bitarray[8] = ' ';
            bitarray[9] = ' ';
            for (j = 10, k = 7; j < 18; j++, k--)
            {
                bitset = *(src_buff + offset1 + full_bytes) &
                                 (((unsigned char)1 << k))
                             ? 1
                             : 0;
                bitarray[j] = (bitset) ? '1' : '0';
            }
            bitarray[18] = '\0';
            TIFFError(
                "",
                "Row: %3d Offset1: %" PRIu32 ",  Shift1: %" PRIu32
                ",    Offset2: %" PRIu32 ",  Trailing_bits:  %" PRIu32 "\n",
                row, offset1, shift1, offset1 + full_bytes, trailing_bits);
#endif

            if (shift1 == 0) /* the region is byte and sample aligned */
            {
                if (((int64_t)offset1 + full_bytes) >= tiffcrop_check_buffsize)
                {
                    printf("Bad input. Preventing reading outside of input "
                           "buffer.\n");
                    return (-1);
                }
                _TIFFmemcpy(sect_buff + dst_offset, src_buff + offset1,
                            full_bytes);

#ifdef DEVELMODE
                TIFFError("",
                          "        Aligned data src offset1: %8" PRIu32
                          ", Dst offset: %8" PRIu32 "\n",
                          offset1, dst_offset);
                bitarray[18] = '\n';
                bitarray[19] = '\t';
                for (j = 20, k = 7; j < 28; j++, k--)
                {
                    bitset =
                        *(sect_buff + dst_offset) & (((unsigned char)1 << k))
                            ? 1
                            : 0;
                    bitarray[j] = (bitset) ? '1' : '0';
                }
                bitarray[28] = ' ';
                bitarray[29] = ' ';
#endif
                dst_offset += full_bytes;

                if (trailing_bits != 0)
                {
                    /* Only copy higher bits of samples and mask lower bits of
                     * not wanted column samples to zero */
                    if (((int64_t)offset1 + full_bytes) >=
                        tiffcrop_check_buffsize)
                    {
                        printf("Bad input. Preventing reading outside of input "
                               "buffer.\n");
                        return (-1);
                    }
                    bytebuff2 = (unsigned char)(src_buff[offset1 + full_bytes] &
                                                ((unsigned char)255
                                                 << (8 - trailing_bits)));
                    sect_buff[dst_offset] = bytebuff2;
#ifdef DEVELMODE
                    TIFFError("",
                              "        Trailing bits src offset:  %8" PRIu32
                              ", Dst offset: %8" PRIu32 "\n",
                              offset1 + full_bytes, dst_offset);
                    for (j = 30, k = 7; j < 38; j++, k--)
                    {
                        bitset = *(sect_buff + dst_offset) &
                                         (((unsigned char)1 << k))
                                     ? 1
                                     : 0;
                        bitarray[j] = (bitset) ? '1' : '0';
                    }
                    bitarray[38] = '\0';
                    TIFFError("",
                              "\tFirst and last bytes before and after "
                              "masking:\n\t%s\n\n",
                              bitarray);
#endif
                    dst_offset++;
                }
            }
            else /* each destination byte will have to be built from two source
                    bytes*/
            {
#ifdef DEVELMODE
                TIFFError("",
                          "        Unalligned data src offset: %8" PRIu32
                          ", Dst offset: %8" PRIu32 "\n",
                          offset1, dst_offset);
#endif
                for (j = 0; j <= full_bytes; j++)
                {
                    /* Skip the first shift1 bits and shift the source up by
                     * shift1 bits before save to destination.*/
                    /* Attention: src_buff size needs to be some bytes larger
                     * than image size, because could read behind image here. */
                    if (((int64_t)offset1 + j + 1) >= tiffcrop_check_buffsize)
                    {
                        printf("Bad input. Preventing reading outside of input "
                               "buffer.\n");
                        return (-1);
                    }
                    bytebuff1 = (unsigned char)(src_buff[offset1 + j] &
                                                ((unsigned char)255 >> shift1));
                    bytebuff2 =
                        (unsigned char)(src_buff[offset1 + j + 1] &
                                        ((unsigned char)255 << (8 - shift1)));
                    sect_buff[dst_offset + j] =
                        (unsigned char)((bytebuff1 << shift1) |
                                        (bytebuff2 >> (8 - shift1)));
                }
#ifdef DEVELMODE
                bitarray[18] = '\n';
                bitarray[19] = '\t';
                for (j = 20, k = 7; j < 28; j++, k--)
                {
                    bitset =
                        *(sect_buff + dst_offset) & (((unsigned char)1 << k))
                            ? 1
                            : 0;
                    bitarray[j] = (bitset) ? '1' : '0';
                }
                bitarray[28] = ' ';
                bitarray[29] = ' ';
#endif
                dst_offset += full_bytes;

                /* Copy the trailing_bits for the last byte in the destination
                   buffer. Could come from one or two bytes of the source
                   buffer. */
                if (trailing_bits != 0)
                {
#ifdef DEVELMODE
                    TIFFError("",
                              "        Trailing bits %4" PRIu32
                              "   src offset: %8" PRIu32
                              ", Dst offset: %8" PRIu32 "\n",
                              trailing_bits, offset1 + full_bytes, dst_offset);
#endif
                    /* More than necessary bits are already copied into last
                     * destination buffer, only masking of last byte in
                     * destination buffer is necessary.*/
                    sect_buff[dst_offset] &=
                        (unsigned char)((uint8_t)0xFF << (8 - trailing_bits));
                }
#ifdef DEVELMODE
                bitarray[28] = ' ';
                bitarray[29] = ' ';
                for (j = 30, k = 7; j < 38; j++, k--)
                {
                    bitset =
                        *(sect_buff + dst_offset) & (((unsigned char)1 << k))
                            ? 1
                            : 0;
                    bitarray[j] = (bitset) ? '1' : '0';
                }
                bitarray[38] = '\0';
                TIFFError("",
                          "\tFirst and last bytes before and after "
                          "masking:\n\t%s\n\n",
                          bitarray);
#endif
                dst_offset++;
            }
        }
    }

    return (0);
} /* end tiffcrop_extractImageSection */

/* Create a buffer to write one section at a time */
int tiffcrop_createImageSection(uint32_t sectsize,
                                unsigned char **sect_buff_ptr)
{
    unsigned char *sect_buff = NULL;
    unsigned char *new_buff = NULL;
    tmsize_t padded_sectsize;
    static uint32_t prev_sectsize = 0;

    sect_buff = *sect_buff_ptr;
    if (tiffcrop_computePaddedSize(&padded_sectsize, sectsize,
                                   "createImageSection"))
    {
        return (-1);
    }

    if (!sect_buff)
    {
        sect_buff = (unsigned char *)tiffcrop_limitMalloc(padded_sectsize);
        if (!sect_buff)
        {
            TIFFError("createImageSection",
                      "Unable to allocate/reallocate section buffer");
            return (-1);
        }
        _TIFFmemset(sect_buff, 0, padded_sectsize);
    }
    else
    {
        if (prev_sectsize < sectsize)
        {
            new_buff =
                (unsigned char *)_TIFFrealloc(sect_buff, padded_sectsize);
            if (!new_buff)
            {
                _TIFFfree(sect_buff);
                sect_buff =
                    (unsigned char *)tiffcrop_limitMalloc(padded_sectsize);
            }
            else
            {
                sect_buff = new_buff;
            }

            if (!sect_buff)
            {
                TIFFError("createImageSection",
                          "Unable to allocate/reallocate section buffer");
                return (-1);
            }
            _TIFFmemset(sect_buff, 0, padded_sectsize);
        }
    }

    prev_sectsize = sectsize;
    *sect_buff_ptr = sect_buff;

    return (0);
} /* end tiffcrop_createImageSection */

/* Process selections defined by regions, zones, margins, or fixed sized areas
 */
int tiffcrop_processCropSelections(struct image_data *image,
                                   struct crop_mask *crop,
                                   unsigned char **read_buff_ptr,
                                   struct buffinfo seg_buffs[])
{
    int i;
    uint32_t width, length, total_width, total_length;
    tsize_t cropsize;
    tmsize_t padded_cropsize;
    unsigned char *crop_buff = NULL;
    unsigned char *read_buff = NULL;
    unsigned char *next_buff = NULL;
    tsize_t prev_cropsize = 0;

    read_buff = *read_buff_ptr;

    if (crop->img_mode == COMPOSITE_IMAGES)
    {
        uint32_t computed_width = 0;
        uint32_t computed_length = 0;
        uint64_t accum_width = 0;
        uint64_t accum_length = 0;
        /*
         * Recompute composite dimensions from the actual crop regions before
         * allocating crop_buff. crop->combined_width/combined_length may have
         * been computed earlier from user supplied crop settings, but the copy
         * loops in extractCompositeRegions() use crop->regionlist[] as the
         * source of truth. If these values are out of sync, crop_buff may be
         * allocated too small and the extraction routines may overflow it.
         */
        switch (crop->edge_ref)
        {
            default:
            case EDGE_TOP:
            case EDGE_BOTTOM:
            {
                uint32_t expected_width =
                    crop->regionlist[0].x2 - crop->regionlist[0].x1 + 1;
                for (i = 0; i < crop->selections; i++)
                {
                    uint32_t region_width =
                        crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;
                    uint32_t region_length =
                        crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;
                    if (region_width != expected_width)
                    {
                        TIFFError("processCropSelections",
                                  "Only equal width regions can be combined "
                                  "for -E top or bottom");
                        return (-1);
                    }
                    accum_length += region_length;
                    if (accum_length > UINT32_MAX)
                    {
                        TIFFError("processCropSelections",
                                  "Composite length overflow");
                        return (-1);
                    }
                }
                computed_width = expected_width;
                computed_length = (uint32_t)accum_length;
                break;
            }
            case EDGE_LEFT:
            case EDGE_RIGHT:
            {
                uint32_t expected_length =
                    crop->regionlist[0].y2 - crop->regionlist[0].y1 + 1;
                for (i = 0; i < crop->selections; i++)
                {
                    uint32_t region_width =
                        crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;
                    uint32_t region_length =
                        crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;
                    if (region_length != expected_length)
                    {
                        TIFFError("processCropSelections",
                                  "Only equal length regions can be combined "
                                  "for -E left or right");
                        return (-1);
                    }
                    accum_width += region_width;
                    if (accum_width > UINT32_MAX)
                    {
                        TIFFError("processCropSelections",
                                  "Composite width overflow");
                        return (-1);
                    }
                }
                computed_width = (uint32_t)accum_width;
                computed_length = expected_length;
                break;
            }
        }
        crop->combined_width = computed_width;
        crop->combined_length = computed_length;

        uint64_t rowsize = _TIFFComputeRowSize64(
            NULL, crop->combined_width, image->spp, image->bps, "row size");
        uint64_t total_size = _TIFFMultiply64(
            NULL, rowsize, crop->combined_length, "buffer size");

        if (rowsize == 0 || total_size == 0 || total_size > TIFF_TMSIZE_T_MAX)
        {
            TIFFError("processCropSelections",
                      "Composite buffer size overflow");
            return (-1);
        }

        cropsize = (tmsize_t)total_size;
        if (tiffcrop_computePaddedSize(&padded_cropsize, cropsize,
                                       "processCropSelections"))
        {
            return (-1);
        }

        crop_buff = seg_buffs[0].buffer;
        if (!crop_buff)
        {
            crop_buff = (unsigned char *)tiffcrop_limitMalloc(padded_cropsize);
        }
        else
        {
            prev_cropsize = (tsize_t)seg_buffs[0].size;
            if (prev_cropsize < cropsize)
            {
                next_buff =
                    (unsigned char *)_TIFFrealloc(crop_buff, padded_cropsize);
                if (!next_buff)
                {
                    _TIFFfree(crop_buff);
                    crop_buff =
                        (unsigned char *)tiffcrop_limitMalloc(padded_cropsize);
                }
                else
                {
                    crop_buff = next_buff;
                }
            }
        }

        if (!crop_buff)
        {
            TIFFError("processCropSelections",
                      "Unable to allocate/reallocate crop buffer");
            return (-1);
        }

        _TIFFmemset(crop_buff, 0, padded_cropsize);
        seg_buffs[0].buffer = crop_buff;
        seg_buffs[0].size = (size_t)cropsize;

        /* Checks for matching width or length as required */
        if (extractCompositeRegions(image, crop, read_buff, crop_buff) != 0)
        {
            return (1);
        }

        if (crop->crop_mode & CROP_INVERT)
        {
            switch (crop->photometric)
            {
                /* Just change the interpretation */
                case PHOTOMETRIC_MINISWHITE:
                case PHOTOMETRIC_MINISBLACK:
                    image->photometric = crop->photometric;
                    break;
                case INVERT_DATA_ONLY:
                case INVERT_DATA_AND_TAG:
                    if (tiffcrop_invertImage(image->photometric, image->spp,
                                             image->bps, crop->combined_width,
                                             crop->combined_length, crop_buff))
                    {
                        TIFFError("processCropSelections",
                                  "Failed to invert colorspace for composite "
                                  "regions");
                        return (-1);
                    }
                    if (crop->photometric == INVERT_DATA_AND_TAG)
                    {
                        switch (image->photometric)
                        {
                            case PHOTOMETRIC_MINISWHITE:
                                image->photometric = PHOTOMETRIC_MINISBLACK;
                                break;
                            case PHOTOMETRIC_MINISBLACK:
                                image->photometric = PHOTOMETRIC_MINISWHITE;
                                break;
                            default:
                                break;
                        }
                    }
                    break;
                default:
                    break;
            }
        }

        /* Mirror and Rotate will not work with multiple regions unless they are
         * the same width */
        if (crop->crop_mode & CROP_MIRROR)
        {
            if (tiffcrop_mirrorImage(image->spp, image->bps, crop->mirror,
                                     crop->combined_width,
                                     crop->combined_length, crop_buff))
            {
                TIFFError("processCropSelections",
                          "Failed to mirror composite regions %s",
                          (crop->rotation == MIRROR_HORIZ) ? "horizontally"
                                                           : "vertically");
                return (-1);
            }
        }

        if (crop->crop_mode & CROP_ROTATE) /* rotate should be last as it can
                                              reallocate the buffer */
        {
            /* tiffcrop_rotateImage() set up a new buffer and calculates its
             * size individually. Therefore, seg_buffs size  needs to be updated
             * accordingly. */
            size_t rot_buf_size = 0;
            if (tiffcrop_rotateImage(
                    crop->rotation, image, &crop->combined_width,
                    &crop->combined_length, &crop_buff, &rot_buf_size, FALSE))
            {
                TIFFError("processCropSelections",
                          "Failed to rotate composite regions by %" PRIu32
                          " degrees",
                          crop->rotation);
                return (-1);
            }
            seg_buffs[0].buffer = crop_buff;
            seg_buffs[0].size = rot_buf_size;
        }
    }
    else /* Separated Images */
    {
        total_width = total_length = 0;
        for (i = 0; i < crop->selections; i++)
        {

            uint64_t rowsize, total_size;

            /*
             * crop->bufftotal is only an accumulated estimate of all regions
             * and is not guaranteed to match the size required for this
             * individual region. Compute the required buffer size from the
             * actual dimensions of the current region instead.
             */
            width = crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;
            length = crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;

            rowsize = _TIFFComputeRowSize64(NULL, width, image->spp, image->bps,
                                            "row size");

            total_size = _TIFFMultiply64(NULL, rowsize, length, "buffer size");
            if (rowsize == 0 || total_size == 0 ||
                total_size > TIFF_TMSIZE_T_MAX)
            {
                TIFFError("processCropSelections",
                          "Region buffer size overflow");
                return (-1);
            }

            cropsize = (tmsize_t)total_size;
            if (tiffcrop_computePaddedSize(&padded_cropsize, cropsize,
                                           "processCropSelections"))
            {
                return (-1);
            }

            /* Keep the region dimensions in sync with the allocated buffer. */
            crop->regionlist[i].width = width;
            crop->regionlist[i].length = length;

            crop_buff = seg_buffs[i].buffer;
            if (!crop_buff)
            {
                crop_buff =
                    (unsigned char *)tiffcrop_limitMalloc(padded_cropsize);
            }
            else
            {
                prev_cropsize = (tsize_t)seg_buffs[i].size;
                if (prev_cropsize < cropsize)
                {
                    next_buff = (unsigned char *)_TIFFrealloc(crop_buff,
                                                              padded_cropsize);
                    if (!next_buff)
                    {
                        _TIFFfree(crop_buff);
                        crop_buff = (unsigned char *)tiffcrop_limitMalloc(
                            padded_cropsize);
                    }
                    else
                    {
                        crop_buff = next_buff;
                    }
                }
            }

            if (!crop_buff)
            {
                TIFFError("processCropSelections",
                          "Unable to allocate/reallocate crop buffer");
                return (-1);
            }

            _TIFFmemset(crop_buff, 0, padded_cropsize);
            seg_buffs[i].buffer = crop_buff;
            seg_buffs[i].size = (size_t)cropsize;

            if (extractSeparateRegion(image, crop, read_buff, crop_buff, i))
            {
                TIFFError("processCropSelections",
                          "Unable to extract cropped region %d from image", i);
                return (-1);
            }

            width = crop->regionlist[i].width;
            length = crop->regionlist[i].length;

            if (crop->crop_mode & CROP_INVERT)
            {
                switch (crop->photometric)
                {
                    /* Just change the interpretation */
                    case PHOTOMETRIC_MINISWHITE:
                    case PHOTOMETRIC_MINISBLACK:
                        image->photometric = crop->photometric;
                        break;
                    case INVERT_DATA_ONLY:
                    case INVERT_DATA_AND_TAG:
                        if (tiffcrop_invertImage(image->photometric, image->spp,
                                                 image->bps, width, length,
                                                 crop_buff))
                        {
                            TIFFError("processCropSelections",
                                      "Failed to invert colorspace for region");
                            return (-1);
                        }
                        if (crop->photometric == INVERT_DATA_AND_TAG)
                        {
                            switch (image->photometric)
                            {
                                case PHOTOMETRIC_MINISWHITE:
                                    image->photometric = PHOTOMETRIC_MINISBLACK;
                                    break;
                                case PHOTOMETRIC_MINISBLACK:
                                    image->photometric = PHOTOMETRIC_MINISWHITE;
                                    break;
                                default:
                                    break;
                            }
                        }
                        break;
                    default:
                        break;
                }
            }

            if (crop->crop_mode & CROP_MIRROR)
            {
                if (tiffcrop_mirrorImage(image->spp, image->bps, crop->mirror,
                                         width, length, crop_buff))
                {
                    TIFFError("processCropSelections",
                              "Failed to mirror crop region %s",
                              (crop->rotation == MIRROR_HORIZ) ? "horizontally"
                                                               : "vertically");
                    return (-1);
                }
            }

            if (crop->crop_mode & CROP_ROTATE) /* rotate should be last as it
                                                  can reallocate the buffer */
            {
                /* tiffcrop_rotateImage() changes image->width, ->length, ->xres
                 * and
                 * ->yres, what it schouldn't do here, when more than one
                 * section is processed. ToDo: Therefore tiffcrop_rotateImage()
                 * and its usage has to be reworked (e.g. like
                 * tiffcrop_mirrorImage()) !! Furthermore,
                 * tiffcrop_rotateImage() set up a new buffer and calculates its
                 * size individually. Therefore, seg_buffs size  needs to be
                 * updated accordingly. */
                size_t rot_buf_size = 0;
                if (tiffcrop_rotateImage(crop->rotation, image,
                                         &crop->regionlist[i].width,
                                         &crop->regionlist[i].length,
                                         &crop_buff, &rot_buf_size, FALSE))
                {
                    TIFFError("processCropSelections",
                              "Failed to rotate crop region by %" PRIu16
                              " degrees",
                              crop->rotation);
                    return (-1);
                }
                total_width += crop->regionlist[i].width;
                total_length += crop->regionlist[i].length;
                crop->combined_width = total_width;
                crop->combined_length = total_length;
                seg_buffs[i].buffer = crop_buff;
                seg_buffs[i].size = rot_buf_size;
            }
        } /* for crop->selections loop */
    } /* Separated Images (else case) */
    return (0);
} /* end tiffcrop_processCropSelections */

/* Copy the crop section of the data from the current image into a buffer
 * and adjust the IFD values to reflect the new size. If no cropping is
 * required, use the original read buffer as the crop buffer.
 *
 * There is quite a bit of redundancy between this routine and the more
 * specialized tiffcrop_processCropSelections, but this provides
 * the most optimized path when no Zones or Regions are required.
 */
int tiffcrop_createCroppedImage(struct image_data *image,
                                struct crop_mask *crop,
                                unsigned char **read_buff_ptr,
                                unsigned char **crop_buff_ptr)
{
    tsize_t cropsize;
    unsigned char *read_buff = NULL;
    unsigned char *crop_buff = NULL;
    unsigned char *new_buff = NULL;
    tmsize_t padded_cropsize;
    static tsize_t prev_cropsize = 0;

    read_buff = *read_buff_ptr;

    /* Memory is freed before crop_buff_ptr is overwritten */
    if (*crop_buff_ptr != NULL)
    {
        _TIFFfree(*crop_buff_ptr);
    }

    /* process full image, no crop buffer needed */
    *crop_buff_ptr = read_buff;
    crop->combined_width = image->width;
    crop->combined_length = image->length;

    cropsize = crop->bufftotal;
    if (tiffcrop_computePaddedSize(&padded_cropsize, cropsize,
                                   "createCroppedImage"))
    {
        return (-1);
    }
    crop_buff = *crop_buff_ptr;
    if (!crop_buff)
    {
        crop_buff = (unsigned char *)tiffcrop_limitMalloc(padded_cropsize);
        if (!crop_buff)
        {
            TIFFError("createCroppedImage",
                      "Unable to allocate/reallocate crop buffer");
            return (-1);
        }
        _TIFFmemset(crop_buff, 0, padded_cropsize);
        prev_cropsize = cropsize;
    }
    else
    {
        if (prev_cropsize < cropsize)
        {
            new_buff =
                (unsigned char *)_TIFFrealloc(crop_buff, padded_cropsize);
            if (!new_buff)
            {
                free(crop_buff);
                crop_buff =
                    (unsigned char *)tiffcrop_limitMalloc(padded_cropsize);
            }
            else
            {
                crop_buff = new_buff;
            }
            if (!crop_buff)
            {
                TIFFError("createCroppedImage",
                          "Unable to allocate/reallocate crop buffer");
                return (-1);
            }
            _TIFFmemset(crop_buff, 0, padded_cropsize);
        }
    }

    *crop_buff_ptr = crop_buff;

    if (crop->crop_mode & CROP_INVERT)
    {
        switch (crop->photometric)
        {
            /* Just change the interpretation */
            case PHOTOMETRIC_MINISWHITE:
            case PHOTOMETRIC_MINISBLACK:
                image->photometric = crop->photometric;
                break;
            case INVERT_DATA_ONLY:
            case INVERT_DATA_AND_TAG:
                if (tiffcrop_invertImage(image->photometric, image->spp,
                                         image->bps, crop->combined_width,
                                         crop->combined_length, crop_buff))
                {
                    TIFFError("createCroppedImage",
                              "Failed to invert colorspace for image or "
                              "cropped selection");
                    return (-1);
                }
                if (crop->photometric == INVERT_DATA_AND_TAG)
                {
                    switch (image->photometric)
                    {
                        case PHOTOMETRIC_MINISWHITE:
                            image->photometric = PHOTOMETRIC_MINISBLACK;
                            break;
                        case PHOTOMETRIC_MINISBLACK:
                            image->photometric = PHOTOMETRIC_MINISWHITE;
                            break;
                        default:
                            break;
                    }
                }
                break;
            default:
                break;
        }
    }

    if (crop->crop_mode & CROP_MIRROR)
    {
        if (tiffcrop_mirrorImage(image->spp, image->bps, crop->mirror,
                                 crop->combined_width, crop->combined_length,
                                 crop_buff))
        {
            TIFFError("createCroppedImage",
                      "Failed to mirror image or cropped selection %s",
                      (crop->rotation == MIRROR_HORIZ) ? "horizontally"
                                                       : "vertically");
            return (-1);
        }
    }

    if (crop->crop_mode &
        CROP_ROTATE) /* rotate should be last as it can reallocate the buffer */
    {
        if (tiffcrop_rotateImage(crop->rotation, image, &crop->combined_width,
                                 &crop->combined_length, crop_buff_ptr, NULL,
                                 TRUE))
        {
            TIFFError("createCroppedImage",
                      "Failed to rotate image or cropped selection by %" PRIu16
                      " degrees",
                      crop->rotation);
            return (-1);
        }
    }

    if (crop_buff ==
        read_buff) /* we used the read buffer for the crop buffer */
    {
        *read_buff_ptr = NULL; /* so we don't try to free it later */
    }

    return (0);
} /* end tiffcrop_createCroppedImage */
