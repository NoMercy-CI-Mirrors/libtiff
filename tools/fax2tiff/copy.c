/*
 * Copyright (c) 1990-1997 Sam Leffler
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
#include <stdio.h>

#include "fax2tiff.h"
#include "tiff_tools.h"
#include "tiffiop.h"

TIFF *faxTIFF;
char *rowbuf;
char *refbuf;
uint16_t badfaxrun;
uint32_t badfaxlines;

/* Returns the number of rows written, or -1 if a row cannot be written. */
int copyFaxFile(TIFF *tifin, TIFF *tifout)
{
    uint32_t row;
    uint32_t linesize = TIFFhowmany8(xsize);
    uint16_t badrun;
    int ok;
    int failed = 0;
    tmsize_t rawdatasize;
    uint8_t *rawdata;

    rawdatasize = (tmsize_t)TIFFGetFileSize(tifin);
    if (rawdatasize == 0)
    {
        TIFFError(tifin->tif_name, "Empty input file");
        return (0);
    }
    rawdata = (uint8_t *)_TIFFmalloc(rawdatasize);
    if (rawdata == NULL)
    {
        TIFFError(tifin->tif_name, "Not enough memory");
        return (0);
    }
    tifin->tif_rawdatasize = rawdatasize;
    tifin->tif_rawdata = rawdata;
    if (!ReadOK(tifin, tifin->tif_rawdata, tifin->tif_rawdatasize))
    {
        TIFFError(tifin->tif_name, "Read error at scanline 0");
        _TIFFfree(tifin->tif_rawdata);
        tifin->tif_rawdatasize = 0;
        tifin->tif_rawdata = NULL;
        return (0);
    }
    tifin->tif_rawcp = tifin->tif_rawdata;
    tifin->tif_rawcc = tifin->tif_rawdatasize;

    (*tifin->tif_setupdecode)(tifin);
    (*tifin->tif_predecode)(tifin, (tsample_t)0);
    tifin->tif_dir.td_row = 0;
    badfaxlines = 0;
    badfaxrun = 0;

    _TIFFmemset(refbuf, 0, linesize);
    row = 0;
    badrun = 0; /* current run of bad lines */
    tmsize_t lastcc = tifin->tif_rawcc;
    while (tifin->tif_rawcc > 0)
    {
        ok = (*tifin->tif_decoderow)(tifin, (uint8_t *)rowbuf, linesize, 0);
        if (ok < 1)
        {
            if (compression_in == COMPRESSION_CCITTFAX4 ||
                tifin->tif_rawcc == lastcc)
            {
                /* This is probably EOFB, but if it's corrupt data, then we
                 * can't continue, anyway. */
                break;
            }
            badfaxlines++;
            badrun++;
            /* regenerate line from previous good line */
            _TIFFmemcpy(rowbuf, refbuf, linesize);
        }
        else
        {
            if (badrun > badfaxrun)
            {
                badfaxrun = badrun;
            }
            badrun = 0;
            _TIFFmemcpy(refbuf, rowbuf, linesize);
        }
        tifin->tif_dir.td_row++;
        lastcc = tifin->tif_rawcc;

        if (TIFFWriteScanline(tifout, rowbuf, row, 0) < 0)
        {
            fprintf(stderr, "%s: Write error at row %" PRIu32 ".\n",
                    tifout->tif_name, row);
            failed = 1;
            break;
        }
        row++;
        if (stretch)
        {
            if (TIFFWriteScanline(tifout, rowbuf, row, 0) < 0)
            {
                fprintf(stderr, "%s: Write error at row %" PRIu32 ".\n",
                        tifout->tif_name, row);
                failed = 1;
                break;
            }
            row++;
        }
    }
    if (badrun > badfaxrun)
    {
        badfaxrun = badrun;
    }
    _TIFFfree(tifin->tif_rawdata);
    tifin->tif_rawdatasize = 0;
    tifin->tif_rawdata = NULL;
    return (failed ? -1 : (int)row);
}
