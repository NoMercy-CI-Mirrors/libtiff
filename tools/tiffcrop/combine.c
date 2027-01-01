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
#include <string.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiffcrop_combineSeparateSamplesBytes(unsigned char *srcbuffs[],
                                         unsigned char *out, uint32_t cols,
                                         uint32_t rows, uint16_t spp,
                                         uint16_t bps, FILE *dumpfile,
                                         int format, int level)
{
    int i, bytes_per_sample;
    uint32_t row, col, src_rowsize, dst_rowsize;
    unsigned char *src;
    unsigned char *dst;
    tsample_t s;

    src = srcbuffs[0];
    dst = out;
    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateSamplesBytes", "Invalid buffer address");
        return (1);
    }

    bytes_per_sample = (bps + 7) / 8;

    {
        uint64_t src_rowsize64 =
            _TIFFComputeRowSize64(NULL, cols, 1, bps, "source row size");
        uint64_t dst_rowsize64 =
            _TIFFComputeRowSize64(NULL, cols, spp, bps, "destination row size");
        src_rowsize =
            _TIFFCastUInt64ToUInt32(NULL, src_rowsize64, "source row size");
        dst_rowsize = _TIFFCastUInt64ToUInt32(NULL, dst_rowsize64,
                                              "destination row size");
        if (src_rowsize64 == 0 || dst_rowsize64 == 0 || src_rowsize == 0 ||
            dst_rowsize == 0)
        {
            TIFFError("combineSeparateSamplesBytes",
                      "Integer overflow detected while calculating row size");
            return (1);
        }
    }
    for (row = 0; row < rows; row++)
    {
        tmsize_t row_offset =
            _TIFFComputeRowOffset(NULL, src_rowsize, row, "source row offset");
        tmsize_t dst_offset = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                                    "destination row offset");
        if ((row_offset == 0 && row != 0) || (dst_offset == 0 && row != 0))
        {
            TIFFError("combineSeparateSamplesBytes",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        if ((dumpfile != NULL) && (level == 2))
        {
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                tiffcrop_dump_info(dumpfile, format,
                                   "combineSeparateSamplesBytes",
                                   "Input data, Sample %" PRIu16, s);
                tiffcrop_dump_buffer(dumpfile, format, 1, cols, row,
                                     srcbuffs[s] + row_offset);
            }
        }
        dst = out + dst_offset;
        for (col = 0; col < cols; col++)
        {
            tmsize_t col_bytes =
                _TIFFMultiplySSize(NULL, col, bps / 8, "column offset");
            tmsize_t col_offset;
            if (col_bytes == 0 && col != 0)
            {
                TIFFError("combineSeparateSamplesBytes",
                          "Integer overflow detected while calculating column "
                          "offset");
                return (1);
            }
            col_offset =
                _TIFFAddSSize(NULL, row_offset, col_bytes, "column offset");
            if (col_offset == 0 && (row_offset != 0 || col_bytes != 0))
            {
                TIFFError("combineSeparateSamplesBytes",
                          "Integer overflow detected while calculating column "
                          "offset");
                return (1);
            }
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                src = srcbuffs[s] + col_offset;
                for (i = 0; i < bytes_per_sample; i++)
                {
                    *(dst + i) = *(src + i);
                }
                dst += bytes_per_sample;
            }
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format, "combineSeparateSamplesBytes",
                               "Output data, combined samples");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateSamplesBytes */

int tiffcrop_combineSeparateSamples8bits(uint8_t *in[], uint8_t *out,
                                         uint32_t cols, uint32_t rows,
                                         uint16_t spp, uint16_t bps,
                                         FILE *dumpfile, int format, int level)
{
    int ready_bits = 0;
    /* int    bytes_per_sample = 0; */
    uint32_t src_rowsize, dst_rowsize, src_offset;
    uint32_t bit_offset;
    uint32_t row, col, src_byte = 0, src_bit = 0;
    uint8_t maskbits = 0, matchbits = 0;
    uint8_t buff1 = 0, buff2 = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[32];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateSamples8bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* bytes_per_sample = (bps + 7) / 8; */
    if (tiffcrop_computeRowSize32(&src_rowsize, cols, 1, bps,
                                  "combineSeparateSamples8bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, cols, spp, bps,
                                  "combineSeparateSamples8bits"))
    {
        return (1);
    }
    maskbits = (uint8_t)((uint8_t)-1 >> (8 - bps));

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                             "combineSeparateSamples8bits");
        src_offset_s = _TIFFComputeRowOffset(NULL, src_rowsize, row,
                                             "combineSeparateSamples8bits");
        src_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)src_offset_s,
                                             "combineSeparateSamples8bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateSamples8bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateSamples8bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = (uint8_t)(maskbits << (8 - src_bit - bps));
            /* load up next sample from each plane */
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateSamples8bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateSamples8bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
                buff1 = (uint8_t)(((*src) & matchbits) << (src_bit));

                /* If we have a full buffer's worth, write it out */
                if (ready_bits >= 8)
                {
                    *dst++ = buff2;
                    buff2 = buff1;
                    ready_bits -= 8;
                    strcpy(action, "Flush");
                }
                else
                {
                    buff2 = (uint8_t)(buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Samples %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));
                    tiffcrop_dump_byte(dumpfile, format, "Match bits",
                                       matchbits);
                    tiffcrop_dump_byte(dumpfile, format, "Src   bits", *src);
                    tiffcrop_dump_byte(dumpfile, format, "Buff1 bits", buff1);
                    tiffcrop_dump_byte(dumpfile, format, "Buff2 bits", buff2);
                    tiffcrop_dump_info(dumpfile, format, "", "%s", action);
                }
            }
        }

        if (ready_bits > 0)
        {
            buff1 = (uint8_t)(buff2 & ((unsigned int)255 << (8 - ready_bits)));
            *dst++ = buff1;
            if ((dumpfile != NULL) && (level == 3))
            {
                tiffcrop_dump_info(dumpfile, format, "",
                                   "Row %3" PRIu32 ", Col %3" PRIu32
                                   ", Src byte offset %3" PRIu32
                                   "  bit offset %2" PRIu32
                                   "  Dst offset %3" PRId64,
                                   row + 1u, col + 1u, src_byte, src_bit,
                                   (int64_t)(dst - out));
                tiffcrop_dump_byte(dumpfile, format, "Final bits", buff1);
            }
        }

        if ((dumpfile != NULL) && (level >= 2))
        {
            tiffcrop_dump_info(dumpfile, format, "combineSeparateSamples8bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset_s);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateSamples8bits */

int tiffcrop_combineSeparateSamples16bits(uint8_t *in[], uint8_t *out,
                                          uint32_t cols, uint32_t rows,
                                          uint16_t spp, uint16_t bps,
                                          FILE *dumpfile, int format, int level)
{
    int ready_bits = 0 /*, bytes_per_sample = 0 */;
    uint32_t src_rowsize, dst_rowsize;
    uint32_t bit_offset, src_offset;
    uint32_t row, col, src_byte = 0, src_bit = 0;
    uint16_t maskbits = 0, matchbits = 0;
    uint16_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[8];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateSamples16bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* bytes_per_sample = (bps + 7) / 8; */
    if (tiffcrop_computeRowSize32(&src_rowsize, cols, 1, bps,
                                  "combineSeparateSamples16bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, cols, spp, bps,
                                  "combineSeparateSamples16bits"))
    {
        return (1);
    }
    maskbits = (uint16_t)((uint16_t)-1 >> (16 - bps));

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                             "combineSeparateSamples16bits");
        src_offset_s = _TIFFComputeRowOffset(NULL, src_rowsize, row,
                                             "combineSeparateSamples16bits");
        src_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)src_offset_s,
                                             "combineSeparateSamples16bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateSamples16bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateSamples16bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = (uint16_t)(maskbits << (16 - src_bit - bps));
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateSamples16bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateSamples16bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
                buff1 = (uint16_t)((src[0] << 8) | src[1]);

                buff1 = (uint16_t)((buff1 & matchbits) << (src_bit));

                /* If we have a full buffer's worth, write it out */
                if (ready_bits >= 8)
                {
                    bytebuff = (uint8_t)(buff2 >> 8);
                    *dst++ = bytebuff;
                    ready_bits -= 8;
                    /* shift in new bits */
                    buff2 = (uint16_t)((buff2 << 8) | (buff1 >> ready_bits));
                    strcpy(action, "Flush");
                }
                else
                { /* add another bps bits to the buffer */
                    bytebuff = 0;
                    buff2 = (uint16_t)(buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Samples %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));

                    tiffcrop_dump_short(dumpfile, format, "Match bits",
                                        matchbits);
                    tiffcrop_dump_data(dumpfile, format, "Src   bits", src, 2);
                    tiffcrop_dump_short(dumpfile, format, "Buff1 bits", buff1);
                    tiffcrop_dump_short(dumpfile, format, "Buff2 bits", buff2);
                    tiffcrop_dump_byte(dumpfile, format, "Write byte",
                                       bytebuff);
                    tiffcrop_dump_info(dumpfile, format, "",
                                       "Ready bits:  %d, %s", ready_bits,
                                       action);
                }
            }
        }

        /* catch any trailing bits at the end of the line */
        if (ready_bits > 0)
        {
            bytebuff = (uint8_t)(buff2 >> 8);
            *dst++ = bytebuff;
            if ((dumpfile != NULL) && (level == 3))
            {
                tiffcrop_dump_info(
                    dumpfile, format, "",
                    "Row %3u, Col %3u, Src byte offset %3u  bit offset "
                    "%2u  Dst offset %3" PRId64,
                    row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));
                tiffcrop_dump_byte(dumpfile, format, "Final bits", bytebuff);
            }
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format, "combineSeparateSamples16bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset_s);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateSamples16bits */

int tiffcrop_combineSeparateSamples24bits(uint8_t *in[], uint8_t *out,
                                          uint32_t cols, uint32_t rows,
                                          uint16_t spp, uint16_t bps,
                                          FILE *dumpfile, int format, int level)
{
    int ready_bits = 0 /*, bytes_per_sample = 0 */;
    uint32_t src_rowsize, dst_rowsize;
    uint32_t bit_offset, src_offset;
    uint32_t row, col, src_byte = 0, src_bit = 0;
    uint32_t maskbits = 0, matchbits = 0;
    uint32_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[8];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateSamples24bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* bytes_per_sample = (bps + 7) / 8; */
    if (tiffcrop_computeRowSize32(&src_rowsize, cols, 1, bps,
                                  "combineSeparateSamples24bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, cols, spp, bps,
                                  "combineSeparateSamples24bits"))
    {
        return (1);
    }
    maskbits = (uint32_t)-1 >> (32 - bps);

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff1 = buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                             "combineSeparateSamples24bits");
        src_offset_s = _TIFFComputeRowOffset(NULL, src_rowsize, row,
                                             "combineSeparateSamples24bits");
        src_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)src_offset_s,
                                             "combineSeparateSamples24bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateSamples24bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateSamples24bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = maskbits << (32 - src_bit - bps);
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateSamples24bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateSamples24bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
                buff1 = ((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) |
                        ((uint32_t)src[2] << 8) | (uint32_t)src[3];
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
                    strcpy(action, "Flush");
                }
                else
                { /* add another bps bits to the buffer */
                    bytebuff1 = bytebuff2 = 0;
                    buff2 = (buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Samples %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));
                    tiffcrop_dump_long(dumpfile, format, "Match bits ",
                                       matchbits);
                    tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 4);
                    tiffcrop_dump_long(dumpfile, format, "Buff1 bits ", buff1);
                    tiffcrop_dump_long(dumpfile, format, "Buff2 bits ", buff2);
                    tiffcrop_dump_byte(dumpfile, format, "Write bits1",
                                       bytebuff1);
                    tiffcrop_dump_byte(dumpfile, format, "Write bits2",
                                       bytebuff2);
                    tiffcrop_dump_info(dumpfile, format, "",
                                       "Ready bits:   %d, %s", ready_bits,
                                       action);
                }
            }
        }

        /* catch any trailing bits at the end of the line */
        while (ready_bits > 0)
        {
            bytebuff1 = (uint8_t)(buff2 >> 24);
            *dst++ = bytebuff1;

            buff2 = (buff2 & 0xffffffU) << 8;
            bytebuff2 = bytebuff1;
            ready_bits -= 8;
        }

        if ((dumpfile != NULL) && (level == 3))
        {
            tiffcrop_dump_info(
                dumpfile, format, "",
                "Row %3u, Col %3u, Src byte offset %3u  bit offset %2u  "
                "Dst offset %3" PRId64,
                row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));

            tiffcrop_dump_long(dumpfile, format, "Match bits ", matchbits);
            tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 4);
            tiffcrop_dump_long(dumpfile, format, "Buff1 bits ", buff1);
            tiffcrop_dump_long(dumpfile, format, "Buff2 bits ", buff2);
            tiffcrop_dump_byte(dumpfile, format, "Write bits1", bytebuff1);
            tiffcrop_dump_byte(dumpfile, format, "Write bits2", bytebuff2);
            tiffcrop_dump_info(dumpfile, format, "", "Ready bits:  %2d",
                               ready_bits);
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format, "combineSeparateSamples24bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset_s);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateSamples24bits */

int tiffcrop_combineSeparateSamples32bits(uint8_t *in[], uint8_t *out,
                                          uint32_t cols, uint32_t rows,
                                          uint16_t spp, uint16_t bps,
                                          FILE *dumpfile, int format, int level)
{
    int ready_bits = 0 /*, bytes_per_sample = 0, shift_width = 0 */;
    uint32_t src_rowsize, dst_rowsize, bit_offset, src_offset;
    uint32_t src_byte = 0, src_bit = 0;
    uint32_t row, col;
    uint64_t maskbits = 0, matchbits = 0;
    uint64_t buff1 = 0, buff2 = 0, buff3 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0, bytebuff3 = 0, bytebuff4 = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[8];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateSamples32bits",
                  "Invalid input or output buffer");
        return (1);
    }

    /* bytes_per_sample = (bps + 7) / 8; */
    if (tiffcrop_computeRowSize32(&src_rowsize, cols, 1, bps,
                                  "combineSeparateSamples32bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, cols, spp, bps,
                                  "combineSeparateSamples32bits"))
    {
        return (1);
    }
    maskbits = (uint64_t)-1 >> (64 - bps);
    /* shift_width = ((bps + 7) / 8) + 1; */

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff1 = buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                             "combineSeparateSamples32bits");
        src_offset_s = _TIFFComputeRowOffset(NULL, src_rowsize, row,
                                             "combineSeparateSamples32bits");
        src_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)src_offset_s,
                                             "combineSeparateSamples32bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateSamples32bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateSamples32bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = maskbits << (64 - src_bit - bps);
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateSamples32bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateSamples32bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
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
                    buff2 =
                        (((buff2 & 0xffffffffU) << 32) | (buff1 >> ready_bits));
                    strcpy(action, "Flush");
                }
                else
                { /* add another bps bits to the buffer */
                    buff2 = (buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Sample %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));
                    tiffcrop_dump_wide(dumpfile, format, "Match bits ",
                                       matchbits);
                    tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 8);
                    tiffcrop_dump_wide(dumpfile, format, "Buff1 bits ", buff1);
                    tiffcrop_dump_wide(dumpfile, format, "Buff2 bits ", buff2);
                    tiffcrop_dump_info(dumpfile, format, "",
                                       "Ready bits:   %d, %s", ready_bits,
                                       action);
                }
            }
        }
        while (ready_bits > 0)
        {
            bytebuff1 = (uint8_t)(buff2 >> 56);
            *dst++ = bytebuff1;
            buff2 = (buff2 & 0xffffffffffffffU) << 8;
            ready_bits -= 8;
        }

        if ((dumpfile != NULL) && (level == 3))
        {
            tiffcrop_dump_info(
                dumpfile, format, "",
                "Row %3u, Col %3u, Src byte offset %3u  bit offset %2u  "
                "Dst offset %3" PRId64,
                row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));

            tiffcrop_dump_wide(dumpfile, format, "Match bits ", matchbits);
            tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 4);
            tiffcrop_dump_wide(dumpfile, format, "Buff1 bits ", buff1);
            tiffcrop_dump_wide(dumpfile, format, "Buff2 bits ", buff2);
            tiffcrop_dump_byte(dumpfile, format, "Write bits1", bytebuff1);
            tiffcrop_dump_byte(dumpfile, format, "Write bits2", bytebuff2);
            tiffcrop_dump_info(dumpfile, format, "", "Ready bits:  %2d",
                               ready_bits);
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format, "combineSeparateSamples32bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row, out);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateSamples32bits */

int tiffcrop_combineSeparateTileSamplesBytes(unsigned char *srcbuffs[],
                                             unsigned char *out, uint32_t cols,
                                             uint32_t rows, uint32_t imagewidth,
                                             uint32_t tw, uint16_t spp,
                                             uint16_t bps)
{
    int i, bytes_per_sample;
    uint32_t row, col, src_rowsize, dst_rowsize;
    unsigned char *src;
    unsigned char *dst;
    tsample_t s;

    src = srcbuffs[0];
    dst = out;
    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateTileSamplesBytes", "Invalid buffer address");
        return (1);
    }

    bytes_per_sample = (bps + 7) / 8;
    {
        uint64_t src_rowsize64 =
            _TIFFComputeRowSize64(NULL, tw, 1, bps, "source row size");
        uint64_t dst_rowsize64 = _TIFFComputeRowSize64(
            NULL, imagewidth, spp, bps, "destination row size");
        src_rowsize =
            _TIFFCastUInt64ToUInt32(NULL, src_rowsize64, "source row size");
        dst_rowsize = _TIFFCastUInt64ToUInt32(NULL, dst_rowsize64,
                                              "destination row size");
        if (src_rowsize64 == 0 || dst_rowsize64 == 0 || src_rowsize == 0 ||
            dst_rowsize == 0)
        {
            TIFFError("combineSeparateTileSamplesBytes",
                      "Integer overflow detected while calculating row size");
            return (1);
        }
    }
    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                                    "destination row offset");
        tmsize_t src_offset =
            _TIFFComputeRowOffset(NULL, src_rowsize, row, "source row offset");
        if ((dst_offset == 0 && row != 0) || (src_offset == 0 && row != 0))
        {
            TIFFError("combineSeparateTileSamplesBytes",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset;
#ifdef DEVELMODE
        TIFFError("",
                  "Tile row %4d, Src offset %" TIFF_SSIZE_FORMAT
                  "   Dst offset %6zd",
                  row, src_offset, dst - out);
#endif
        for (col = 0; col < cols; col++)
        {
            tmsize_t col_bytes =
                _TIFFMultiplySSize(NULL, col, bps / 8, "column offset");
            tmsize_t col_offset;
            if (col_bytes == 0 && col != 0)
            {
                TIFFError("combineSeparateTileSamplesBytes",
                          "Integer overflow detected while calculating column "
                          "offset");
                return (1);
            }
            col_offset =
                _TIFFAddSSize(NULL, src_offset, col_bytes, "column offset");
            if (col_offset == 0 && (src_offset != 0 || col_bytes != 0))
            {
                TIFFError("combineSeparateTileSamplesBytes",
                          "Integer overflow detected while calculating column "
                          "offset");
                return (1);
            }
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                src = srcbuffs[s] + col_offset;
                for (i = 0; i < bytes_per_sample; i++)
                {
                    *(dst + i) = *(src + i);
                }
                dst += bytes_per_sample;
            }
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateTileSamplesBytes */

int tiffcrop_combineSeparateTileSamples8bits(uint8_t *in[], uint8_t *out,
                                             uint32_t cols, uint32_t rows,
                                             uint32_t imagewidth, uint32_t tw,
                                             uint16_t spp, uint16_t bps,
                                             FILE *dumpfile, int format,
                                             int level)
{
    int ready_bits = 0;
    uint32_t src_rowsize, dst_rowsize, src_offset;
    uint32_t bit_offset;
    uint32_t row, col, src_byte = 0, src_bit = 0;
    uint8_t maskbits = 0, matchbits = 0;
    uint8_t buff1 = 0, buff2 = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[32];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateTileSamples8bits",
                  "Invalid input or output buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&src_rowsize, tw, 1, bps,
                                  "combineSeparateTileSamples8bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, imagewidth, spp, bps,
                                  "combineSeparateTileSamples8bits"))
    {
        return (1);
    }
    maskbits = (uint8_t)((uint8_t)-1 >> (8 - bps));

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(NULL, dst_rowsize, row,
                                             "combineSeparateTileSamples8bits");
        src_offset_s = _TIFFComputeRowOffset(NULL, src_rowsize, row,
                                             "combineSeparateTileSamples8bits");
        src_offset = _TIFFCastUInt64ToUInt32(NULL, (uint64_t)src_offset_s,
                                             "combineSeparateTileSamples8bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateTileSamples8bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateTileSamples8bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = (uint8_t)(maskbits << (8 - src_bit - bps));
            /* load up next sample from each plane */
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateTileSamples8bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateTileSamples8bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
                buff1 = (uint8_t)(((*src) & matchbits) << (src_bit));

                /* If we have a full buffer's worth, write it out */
                if (ready_bits >= 8)
                {
                    *dst++ = buff2;
                    buff2 = buff1;
                    ready_bits -= 8;
                    strcpy(action, "Flush");
                }
                else
                {
                    buff2 = (uint8_t)(buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Samples %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));
                    tiffcrop_dump_byte(dumpfile, format, "Match bits",
                                       matchbits);
                    tiffcrop_dump_byte(dumpfile, format, "Src   bits", *src);
                    tiffcrop_dump_byte(dumpfile, format, "Buff1 bits", buff1);
                    tiffcrop_dump_byte(dumpfile, format, "Buff2 bits", buff2);
                    tiffcrop_dump_info(dumpfile, format, "", "%s", action);
                }
            }
        }

        if (ready_bits > 0)
        {
            buff1 = (uint8_t)(buff2 & ((unsigned int)255 << (8 - ready_bits)));
            *dst++ = buff1;
            if ((dumpfile != NULL) && (level == 3))
            {
                tiffcrop_dump_info(
                    dumpfile, format, "",
                    "Row %3u, Col %3u, Src byte offset %3u  bit offset "
                    "%2u  Dst offset %3" PRId64,
                    row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));
                tiffcrop_dump_byte(dumpfile, format, "Final bits", buff1);
            }
        }

        if ((dumpfile != NULL) && (level >= 2))
        {
            tiffcrop_dump_info(dumpfile, format,
                               "combineSeparateTileSamples8bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset_s);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateTileSamples8bits */

int tiffcrop_combineSeparateTileSamples16bits(uint8_t *in[], uint8_t *out,
                                              uint32_t cols, uint32_t rows,
                                              uint32_t imagewidth, uint32_t tw,
                                              uint16_t spp, uint16_t bps,
                                              FILE *dumpfile, int format,
                                              int level)
{
    int ready_bits = 0;
    uint32_t src_rowsize, dst_rowsize;
    uint32_t bit_offset, src_offset;
    uint32_t row, col, src_byte = 0, src_bit = 0;
    uint16_t maskbits = 0, matchbits = 0;
    uint16_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[8];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateTileSamples16bits",
                  "Invalid input or output buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&src_rowsize, tw, 1, bps,
                                  "combineSeparateTileSamples16bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, imagewidth, spp, bps,
                                  "combineSeparateTileSamples16bits"))
    {
        return (1);
    }
    maskbits = (uint16_t)((uint16_t)-1 >> (16 - bps));

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(
            NULL, dst_rowsize, row, "combineSeparateTileSamples16bits");
        src_offset_s = _TIFFComputeRowOffset(
            NULL, src_rowsize, row, "combineSeparateTileSamples16bits");
        src_offset = _TIFFCastUInt64ToUInt32(
            NULL, (uint64_t)src_offset_s, "combineSeparateTileSamples16bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateTileSamples16bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateTileSamples16bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = (uint16_t)(maskbits << (16 - src_bit - bps));
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateTileSamples16bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateTileSamples16bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
                buff1 = (uint16_t)((src[0] << 8) | src[1]);
                buff1 = (uint16_t)((buff1 & matchbits) << (src_bit));

                /* If we have a full buffer's worth, write it out */
                if (ready_bits >= 8)
                {
                    bytebuff = (uint8_t)(buff2 >> 8);
                    *dst++ = bytebuff;
                    ready_bits -= 8;
                    /* shift in new bits */
                    buff2 = (uint16_t)((buff2 << 8) | (buff1 >> ready_bits));
                    strcpy(action, "Flush");
                }
                else
                { /* add another bps bits to the buffer */
                    bytebuff = 0;
                    buff2 = (uint16_t)(buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Samples %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));

                    tiffcrop_dump_short(dumpfile, format, "Match bits",
                                        matchbits);
                    tiffcrop_dump_data(dumpfile, format, "Src   bits", src, 2);
                    tiffcrop_dump_short(dumpfile, format, "Buff1 bits", buff1);
                    tiffcrop_dump_short(dumpfile, format, "Buff2 bits", buff2);
                    tiffcrop_dump_byte(dumpfile, format, "Write byte",
                                       bytebuff);
                    tiffcrop_dump_info(dumpfile, format, "",
                                       "Ready bits:  %d, %s", ready_bits,
                                       action);
                }
            }
        }

        /* catch any trailing bits at the end of the line */
        if (ready_bits > 0)
        {
            bytebuff = (uint8_t)(buff2 >> 8);
            *dst++ = bytebuff;
            if ((dumpfile != NULL) && (level == 3))
            {
                tiffcrop_dump_info(
                    dumpfile, format, "",
                    "Row %3u, Col %3u, Src byte offset %3u  bit offset "
                    "%2u  Dst offset %3" PRId64,
                    row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));
                tiffcrop_dump_byte(dumpfile, format, "Final bits", bytebuff);
            }
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format,
                               "combineSeparateTileSamples16bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset_s);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateTileSamples16bits */

int tiffcrop_combineSeparateTileSamples24bits(uint8_t *in[], uint8_t *out,
                                              uint32_t cols, uint32_t rows,
                                              uint32_t imagewidth, uint32_t tw,
                                              uint16_t spp, uint16_t bps,
                                              FILE *dumpfile, int format,
                                              int level)
{
    int ready_bits = 0;
    uint32_t src_rowsize, dst_rowsize;
    uint32_t bit_offset, src_offset;
    uint32_t row, col, src_byte = 0, src_bit = 0;
    uint32_t maskbits = 0, matchbits = 0;
    uint32_t buff1 = 0, buff2 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[8];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateTileSamples24bits",
                  "Invalid input or output buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&src_rowsize, tw, 1, bps,
                                  "combineSeparateTileSamples24bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, imagewidth, spp, bps,
                                  "combineSeparateTileSamples24bits"))
    {
        return (1);
    }
    maskbits = (uint32_t)-1 >> (32 - bps);

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff1 = buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(
            NULL, dst_rowsize, row, "combineSeparateTileSamples24bits");
        src_offset_s = _TIFFComputeRowOffset(
            NULL, src_rowsize, row, "combineSeparateTileSamples24bits");
        src_offset = _TIFFCastUInt64ToUInt32(
            NULL, (uint64_t)src_offset_s, "combineSeparateTileSamples24bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateTileSamples24bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateTileSamples24bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = maskbits << (32 - src_bit - bps);
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateTileSamples24bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateTileSamples24bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
                buff1 = (((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) |
                         ((uint32_t)src[2] << 8) | src[3]);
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
                    strcpy(action, "Flush");
                }
                else
                { /* add another bps bits to the buffer */
                    bytebuff1 = bytebuff2 = 0;
                    buff2 = (buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Samples %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));
                    tiffcrop_dump_long(dumpfile, format, "Match bits ",
                                       matchbits);
                    tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 4);
                    tiffcrop_dump_long(dumpfile, format, "Buff1 bits ", buff1);
                    tiffcrop_dump_long(dumpfile, format, "Buff2 bits ", buff2);
                    tiffcrop_dump_byte(dumpfile, format, "Write bits1",
                                       bytebuff1);
                    tiffcrop_dump_byte(dumpfile, format, "Write bits2",
                                       bytebuff2);
                    tiffcrop_dump_info(dumpfile, format, "",
                                       "Ready bits:   %d, %s", ready_bits,
                                       action);
                }
            }
        }

        /* catch any trailing bits at the end of the line */
        while (ready_bits > 0)
        {
            bytebuff1 = (uint8_t)(buff2 >> 24);
            *dst++ = bytebuff1;

            buff2 = (buff2 & 0xffffffU) << 8;
            bytebuff2 = bytebuff1;
            ready_bits -= 8;
        }

        if ((dumpfile != NULL) && (level == 3))
        {
            tiffcrop_dump_info(
                dumpfile, format, "",
                "Row %3u, Col %3u, Src byte offset %3u  bit offset %2u  "
                "Dst offset %3" PRId64,
                row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));

            tiffcrop_dump_long(dumpfile, format, "Match bits ", matchbits);
            tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 4);
            tiffcrop_dump_long(dumpfile, format, "Buff1 bits ", buff1);
            tiffcrop_dump_long(dumpfile, format, "Buff2 bits ", buff2);
            tiffcrop_dump_byte(dumpfile, format, "Write bits1", bytebuff1);
            tiffcrop_dump_byte(dumpfile, format, "Write bits2", bytebuff2);
            tiffcrop_dump_info(dumpfile, format, "", "Ready bits:  %2d",
                               ready_bits);
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format,
                               "combineSeparateTileSamples24bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row,
                                 out + dst_offset_s);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateTileSamples24bits */

int tiffcrop_combineSeparateTileSamples32bits(uint8_t *in[], uint8_t *out,
                                              uint32_t cols, uint32_t rows,
                                              uint32_t imagewidth, uint32_t tw,
                                              uint16_t spp, uint16_t bps,
                                              FILE *dumpfile, int format,
                                              int level)
{
    int ready_bits = 0 /*, shift_width = 0 */;
    uint32_t src_rowsize, dst_rowsize, bit_offset, src_offset;
    uint32_t src_byte = 0, src_bit = 0;
    uint32_t row, col;
    uint64_t maskbits = 0, matchbits = 0;
    uint64_t buff1 = 0, buff2 = 0, buff3 = 0;
    uint8_t bytebuff1 = 0, bytebuff2 = 0, bytebuff3 = 0, bytebuff4 = 0;
    tsample_t s;
    unsigned char *src = in[0];
    unsigned char *dst = out;
    char action[8];

    if ((src == NULL) || (dst == NULL))
    {
        TIFFError("combineSeparateTileSamples32bits",
                  "Invalid input or output buffer");
        return (1);
    }

    if (tiffcrop_computeRowSize32(&src_rowsize, tw, 1, bps,
                                  "combineSeparateTileSamples32bits") ||
        tiffcrop_computeRowSize32(&dst_rowsize, imagewidth, spp, bps,
                                  "combineSeparateTileSamples32bits"))
    {
        return (1);
    }
    maskbits = (uint64_t)-1 >> (64 - bps);
    /* shift_width = ((bps + 7) / 8) + 1; */

    for (row = 0; row < rows; row++)
    {
        tmsize_t dst_offset_s;
        tmsize_t src_offset_s;
        ready_bits = 0;
        buff1 = buff2 = 0;
        dst_offset_s = _TIFFComputeRowOffset(
            NULL, dst_rowsize, row, "combineSeparateTileSamples32bits");
        src_offset_s = _TIFFComputeRowOffset(
            NULL, src_rowsize, row, "combineSeparateTileSamples32bits");
        src_offset = _TIFFCastUInt64ToUInt32(
            NULL, (uint64_t)src_offset_s, "combineSeparateTileSamples32bits");
        if ((dst_offset_s == 0 && row != 0) ||
            (src_offset_s == 0 && row != 0) ||
            (src_offset == 0 && src_offset_s != 0))
        {
            TIFFError("combineSeparateTileSamples32bits",
                      "Integer overflow detected while calculating row offset");
            return (1);
        }
        dst = out + dst_offset_s;
        for (col = 0; col < cols; col++)
        {
            /* Compute src byte(s) and bits within byte(s) */
            if (tiffcrop_computeBitOffset32(&bit_offset, col, 1, bps,
                                            "combineSeparateTileSamples32bits"))
            {
                return (1);
            }
            src_byte = bit_offset / 8;
            src_bit = bit_offset % 8;

            matchbits = maskbits << (64 - src_bit - bps);
            for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
            {
                {
                    tmsize_t total_src_offset =
                        _TIFFAddSSize(NULL, src_offset, src_byte,
                                      "combineSeparateTileSamples32bits");
                    if (total_src_offset == 0 &&
                        (src_offset != 0 || src_byte != 0))
                    {
                        TIFFError("combineSeparateTileSamples32bits",
                                  "Integer overflow detected while calculating "
                                  "source offset");
                        return (1);
                    }
                    src = in[s] + total_src_offset;
                }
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
                    buff2 =
                        (((buff2 & 0xffffffffU) << 32) | (buff1 >> ready_bits));
                    strcpy(action, "Flush");
                }
                else
                { /* add another bps bits to the buffer */
                    buff2 = (buff2 | (buff1 >> ready_bits));
                    strcpy(action, "Update");
                }
                ready_bits += bps;

                if ((dumpfile != NULL) && (level == 3))
                {
                    tiffcrop_dump_info(
                        dumpfile, format, "",
                        "Row %3" PRIu32 ", Col %3" PRIu32 ", Sample %" PRIu16
                        ", Src byte offset %3" PRIu32 "  bit offset %2" PRIu32
                        "  Dst offset %3" PRId64,
                        row + 1u, col + 1u, s, src_byte, src_bit,
                        (int64_t)(dst - out));
                    tiffcrop_dump_wide(dumpfile, format, "Match bits ",
                                       matchbits);
                    tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 8);
                    tiffcrop_dump_wide(dumpfile, format, "Buff1 bits ", buff1);
                    tiffcrop_dump_wide(dumpfile, format, "Buff2 bits ", buff2);
                    tiffcrop_dump_info(dumpfile, format, "",
                                       "Ready bits:   %d, %s", ready_bits,
                                       action);
                }
            }
        }
        while (ready_bits > 0)
        {
            bytebuff1 = (uint8_t)(buff2 >> 56);
            *dst++ = bytebuff1;
            buff2 = (buff2 & 0xffffffffffffffU) << 8;
            ready_bits -= 8;
        }

        if ((dumpfile != NULL) && (level == 3))
        {
            tiffcrop_dump_info(
                dumpfile, format, "",
                "Row %3u, Col %3u, Src byte offset %3u  bit offset %2u  "
                "Dst offset %3" PRId64,
                row + 1, col + 1, src_byte, src_bit, (int64_t)(dst - out));

            tiffcrop_dump_wide(dumpfile, format, "Match bits ", matchbits);
            tiffcrop_dump_data(dumpfile, format, "Src   bits ", src, 4);
            tiffcrop_dump_wide(dumpfile, format, "Buff1 bits ", buff1);
            tiffcrop_dump_wide(dumpfile, format, "Buff2 bits ", buff2);
            tiffcrop_dump_byte(dumpfile, format, "Write bits1", bytebuff1);
            tiffcrop_dump_byte(dumpfile, format, "Write bits2", bytebuff2);
            tiffcrop_dump_info(dumpfile, format, "", "Ready bits:  %2d",
                               ready_bits);
        }

        if ((dumpfile != NULL) && (level == 2))
        {
            tiffcrop_dump_info(dumpfile, format,
                               "combineSeparateTileSamples32bits",
                               "Output data");
            tiffcrop_dump_buffer(dumpfile, format, 1, dst_rowsize, row, out);
        }
    }

    return (0);
} /* end tiffcrop_combineSeparateTileSamples32bits */
