/*
 * Copyright (c) 1988-1997 Sam Leffler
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

#include <stdio.h>

#include "tiffinfo.h"
#include "tiffiop.h"

static void ShowRawBytes(unsigned char *pp, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i++)
    {
        printf(" %02x", *pp++);
        if (((i + 1) % 24) == 0)
        {
            printf("\n ");
        }
    }
    putchar('\n');
}

static void ShowRawWords(uint16_t *pp, uint32_t n)
{
    uint32_t i;

    for (i = 0; i < n; i++)
    {
        printf(" %04" PRIx16, *pp++);
        if (((i + 1) % 15) == 0)
        {
            printf("\n ");
        }
    }
    putchar('\n');
}

static void tiffinfo_TIFFReadRawDataStriped(TIFF *tif, int bitrev)
{
    tstrip_t nstrips = TIFFNumberOfStrips(tif);
    const char *what = "Strip";
    uint64_t *stripbc = NULL;

    TIFFGetField(tif, TIFFTAG_STRIPBYTECOUNTS, &stripbc);
    if (stripbc != NULL && nstrips > 0)
    {
        tmsize_t bufsize = 0;
        tdata_t buf = NULL;
        tstrip_t s;

        for (s = 0; s < nstrips; s++)
        {
            tmsize_t bytecount =
                _TIFFCastUInt64ToSSize(tif, stripbc[s], "raw strip byte count");
            if (bytecount == 0 && stripbc[s] != 0)
            {
                break;
            }
            if (bytecount > bufsize || buf == NULL)
            {
                tdata_t newbuf;
                if (tiffinfo_maxMalloc != 0 && bytecount > tiffinfo_maxMalloc)
                {
                    tiffinfo_MemoryLimitExceeded(bytecount);
                    break;
                }
                newbuf = _TIFFrealloc(buf, bytecount);
                if (newbuf == NULL)
                {
                    fprintf(stderr,
                            "Cannot allocate buffer to read strip %" PRIu32
                            "\n",
                            s);
                    tiffinfo_status = EXIT_FAILURE;
                    break;
                }
                bufsize = bytecount;
                buf = newbuf;
            }
            if (TIFFReadRawStrip(tif, s, buf, bytecount) < 0)
            {
                fprintf(stderr, "Error reading strip %" PRIu32 "\n", s);
                tiffinfo_status = EXIT_FAILURE;
                if (tiffinfo_stoponerr)
                {
                    break;
                }
            }
            else if (tiffinfo_showdata)
            {
                if (bitrev)
                {
                    TIFFReverseBits((uint8_t *)buf, bytecount);
                    printf("%s %" PRIu32 ": (bit reversed)\n ", what, s);
                }
                else
                {
                    printf("%s %" PRIu32 ":\n ", what, s);
                }
                if (tiffinfo_showwords)
                {
                    uint32_t wordcount = _TIFFCastUInt64ToUInt32(
                        tif, (uint64_t)bytecount >> 1, "raw word count");
                    if (wordcount == 0 && bytecount > 1)
                    {
                        break;
                    }
                    ShowRawWords((uint16_t *)buf, wordcount);
                }
                else
                {
                    uint32_t display_count = _TIFFCastUInt64ToUInt32(
                        tif, (uint64_t)bytecount, "raw byte count");
                    if (display_count == 0 && bytecount != 0)
                    {
                        break;
                    }
                    ShowRawBytes((unsigned char *)buf, display_count);
                }
            }
        }
        if (buf != NULL)
        {
            _TIFFfree(buf);
        }
    }
}

static void tiffinfo_TIFFReadRawDataTiled(TIFF *tif, int bitrev)
{
    const char *what = "Tile";
    uint32_t ntiles = TIFFNumberOfTiles(tif);
    uint64_t *tilebc = NULL;

    TIFFGetField(tif, TIFFTAG_TILEBYTECOUNTS, &tilebc);
    if (tilebc != NULL && ntiles > 0)
    {
        tmsize_t bufsize = 0;
        tdata_t buf = NULL;
        uint32_t t;

        for (t = 0; t < ntiles; t++)
        {
            tmsize_t bytecount =
                _TIFFCastUInt64ToSSize(tif, tilebc[t], "raw tile byte count");
            if (bytecount == 0 && tilebc[t] != 0)
            {
                break;
            }
            if (bytecount > bufsize || buf == NULL)
            {
                tdata_t newbuf;
                if (tiffinfo_maxMalloc != 0 && bytecount > tiffinfo_maxMalloc)
                {
                    tiffinfo_MemoryLimitExceeded(bytecount);
                    break;
                }
                newbuf = _TIFFrealloc(buf, bytecount);
                if (newbuf == NULL)
                {
                    fprintf(stderr,
                            "Cannot allocate buffer to read tile %" PRIu32 "\n",
                            t);
                    tiffinfo_status = EXIT_FAILURE;
                    break;
                }
                bufsize = bytecount;
                buf = newbuf;
            }
            if (TIFFReadRawTile(tif, t, buf, bytecount) < 0)
            {
                fprintf(stderr, "Error reading tile %" PRIu32 "\n", t);
                tiffinfo_status = EXIT_FAILURE;
                if (tiffinfo_stoponerr)
                {
                    break;
                }
            }
            else if (tiffinfo_showdata)
            {
                if (bitrev)
                {
                    TIFFReverseBits((uint8_t *)buf, bytecount);
                    printf("%s %" PRIu32 ": (bit reversed)\n ", what, t);
                }
                else
                {
                    printf("%s %" PRIu32 ":\n ", what, t);
                }
                if (tiffinfo_showwords)
                {
                    uint32_t wordcount = _TIFFCastUInt64ToUInt32(
                        tif, (uint64_t)bytecount >> 1, "raw word count");
                    if (wordcount == 0 && bytecount > 1)
                    {
                        break;
                    }
                    ShowRawWords((uint16_t *)buf, wordcount);
                }
                else
                {
                    uint32_t display_count = _TIFFCastUInt64ToUInt32(
                        tif, (uint64_t)bytecount, "raw byte count");
                    if (display_count == 0 && bytecount != 0)
                    {
                        break;
                    }
                    ShowRawBytes((unsigned char *)buf, display_count);
                }
            }
        }
        if (buf != NULL)
        {
            _TIFFfree(buf);
        }
    }
}

void tiffinfo_TIFFReadRawData(TIFF *tif, int bitrev)
{
    if (TIFFIsTiled(tif))
    {
        tiffinfo_TIFFReadRawDataTiled(tif, bitrev);
    }
    else
    {
        tiffinfo_TIFFReadRawDataStriped(tif, bitrev);
    }
}
