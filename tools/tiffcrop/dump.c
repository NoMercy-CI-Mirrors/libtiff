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

#include <stdint.h>
#include <stdio.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

/* Debugging functions */
int tiffcrop_dump_data(FILE *dumpfile, int format, const char *dump_tag,
                       unsigned char *data, uint32_t count)
{
    int j, k;
    uint32_t i;
    char dump_array[10];
    unsigned char bitset;

    if (dumpfile == NULL)
    {
        TIFFError("", "Invalid FILE pointer for dump file");
        return (1);
    }

    if (format == DUMP_TEXT)
    {
        fprintf(dumpfile, " %s  ", dump_tag);
        for (i = 0; i < count; i++)
        {
            for (j = 0, k = 7; j < 8; j++, k--)
            {
                bitset = (*(data + i)) & (((unsigned char)1 << k)) ? 1 : 0;
                dump_array[j] = (bitset) ? '1' : '0';
            }
            dump_array[8] = '\0';
            fprintf(dumpfile, " %s", dump_array);
        }
        fprintf(dumpfile, "\n");
    }
    else
    {
        if ((fwrite(data, 1, count, dumpfile)) != count)
        {
            TIFFError("", "Unable to write binary data to dump file");
            return (1);
        }
    }

    return (0);
}

int tiffcrop_dump_byte(FILE *dumpfile, int format, const char *dump_tag,
                       unsigned char data)
{
    int j, k;
    char dump_array[10];
    unsigned char bitset;

    if (dumpfile == NULL)
    {
        TIFFError("", "Invalid FILE pointer for dump file");
        return (1);
    }

    if (format == DUMP_TEXT)
    {
        fprintf(dumpfile, " %s  ", dump_tag);
        for (j = 0, k = 7; j < 8; j++, k--)
        {
            bitset = data & (((unsigned char)1 << k)) ? 1 : 0;
            dump_array[j] = (bitset) ? '1' : '0';
        }
        dump_array[8] = '\0';
        fprintf(dumpfile, " %s\n", dump_array);
    }
    else
    {
        if ((fwrite(&data, 1, 1, dumpfile)) != 1)
        {
            TIFFError("", "Unable to write binary data to dump file");
            return (1);
        }
    }

    return (0);
}

int tiffcrop_dump_short(FILE *dumpfile, int format, const char *dump_tag,
                        uint16_t data)
{
    int j, k;
    char dump_array[20];
    unsigned char bitset;

    if (dumpfile == NULL)
    {
        TIFFError("", "Invalid FILE pointer for dump file");
        return (1);
    }

    if (format == DUMP_TEXT)
    {
        fprintf(dumpfile, " %s  ", dump_tag);
        for (j = 0, k = 15; k >= 0; j++, k--)
        {
            bitset = data & (((unsigned char)1 << k)) ? 1 : 0;
            dump_array[j] = (bitset) ? '1' : '0';
            if ((k % 8) == 0)
            {
                dump_array[++j] = ' ';
            }
        }
        dump_array[17] = '\0';
        fprintf(dumpfile, " %s\n", dump_array);
    }
    else
    {
        if ((fwrite(&data, 2, 1, dumpfile)) != 2)
        {
            TIFFError("", "Unable to write binary data to dump file");
            return (1);
        }
    }

    return (0);
}

int tiffcrop_dump_long(FILE *dumpfile, int format, const char *dump_tag,
                       uint32_t data)
{
    int j, k;
    char dump_array[40];
    unsigned char bitset;

    if (dumpfile == NULL)
    {
        TIFFError("", "Invalid FILE pointer for dump file");
        return (1);
    }

    if (format == DUMP_TEXT)
    {
        fprintf(dumpfile, " %s  ", dump_tag);
        for (j = 0, k = 31; k >= 0; j++, k--)
        {
            bitset = data & (((uint32_t)1 << k)) ? 1 : 0;
            dump_array[j] = (bitset) ? '1' : '0';
            if ((k % 8) == 0)
            {
                dump_array[++j] = ' ';
            }
        }
        dump_array[35] = '\0';
        fprintf(dumpfile, " %s\n", dump_array);
    }
    else
    {
        if ((fwrite(&data, 4, 1, dumpfile)) != 4)
        {
            TIFFError("", "Unable to write binary data to dump file");
            return (1);
        }
    }
    return (0);
}

int tiffcrop_dump_wide(FILE *dumpfile, int format, const char *dump_tag,
                       uint64_t data)
{
    int j, k;
    char dump_array[80];
    unsigned char bitset;

    if (dumpfile == NULL)
    {
        TIFFError("", "Invalid FILE pointer for dump file");
        return (1);
    }

    if (format == DUMP_TEXT)
    {
        fprintf(dumpfile, " %s  ", dump_tag);
        for (j = 0, k = 63; k >= 0; j++, k--)
        {
            bitset = data & (((uint64_t)1 << k)) ? 1 : 0;
            dump_array[j] = (bitset) ? '1' : '0';
            if ((k % 8) == 0)
            {
                dump_array[++j] = ' ';
            }
        }
        dump_array[71] = '\0';
        fprintf(dumpfile, " %s\n", dump_array);
    }
    else
    {
        if ((fwrite(&data, 8, 1, dumpfile)) != 8)
        {
            TIFFError("", "Unable to write binary data to dump file");
            return (1);
        }
    }

    return (0);
}

void tiffcrop_dump_info(FILE *dumpfile, int format, const char *prefix,
                        const char *msg, ...)
{
    if (format == DUMP_TEXT)
    {
        va_list ap;
        va_start(ap, msg);
        fprintf(dumpfile, "%s ", prefix);
        vfprintf(dumpfile, msg, ap);
        fprintf(dumpfile, "\n");
        va_end(ap);
    }
}

int tiffcrop_dump_buffer(FILE *dumpfile, int format, uint32_t rows,
                         uint32_t width, uint32_t row, unsigned char *buff)
{
    int k;
    uint32_t i;
    unsigned char *dump_ptr;

    if (dumpfile == NULL)
    {
        TIFFError("", "Invalid FILE pointer for dump file");
        return (1);
    }

    for (i = 0; i < rows; i++)
    {
        tmsize_t dump_offset =
            _TIFFComputeRowOffset(NULL, width, i, "dump buffer offset");
        if (dump_offset == 0 && i != 0 && width != 0)
        {
            TIFFError("dump_buffer",
                      "Integer overflow detected while calculating buffer "
                      "offset");
            return (1);
        }
        dump_ptr = buff + dump_offset;
        if (format == DUMP_TEXT)
        {
            uint64_t dump_file_offset =
                _TIFFMultiply64(NULL, row, width, "dump file offset");
            if (dump_file_offset == 0 && row != 0 && width != 0)
            {
                TIFFError("dump_buffer",
                          "Integer overflow detected while calculating file "
                          "offset");
                return (1);
            }
            tiffcrop_dump_info(dumpfile, format, "",
                               "Row %4" PRIu32 ", %" PRIu32
                               " bytes at offset %" PRIu64,
                               row + i + 1u, width, dump_file_offset);
        }

        for (k = (int)width; k >= 10; k -= 10, dump_ptr += 10)
        {
            tiffcrop_dump_data(dumpfile, format, "", dump_ptr, 10);
        }
        if (k > 0)
        {
            tiffcrop_dump_data(dumpfile, format, "", dump_ptr, (uint32_t)k);
        }
    }
    return (0);
}
