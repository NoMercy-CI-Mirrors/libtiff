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
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff_tools.h"
#include "tiffdither.h"
#include "tiffio.h"

#define CopyField(tag, v)                                                      \
    if (TIFFGetField(in, tag, &(v)))                                           \
    TIFFSetField(out, tag, v)
#define CopyFieldFloat(tag, v)                                                 \
    if (TIFFGetField(in, tag, &(v)))                                           \
    TIFFSetField(out, tag, (double)(v))

int main(int argc, char *argv[])
{
    TIFF *in, *out;
    int outremovable;
    uint16_t samplesperpixel, bitspersample = 1, shortv;
    float floatv;
    char thing[1024];
    uint32_t rowsperstrip = (uint32_t)-1;
    uint16_t fillorder = 0;
    int c;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    while ((c = getopt(argc, argv, "c:f:r:t:h")) != -1)
    {
        switch (c)
        {
            case 'c': /* compression scheme */
                if (!tiffdither_processCompressOptions(optarg))
                {
                    tiffdither_usage(EXIT_FAILURE);
                }
                break;
            case 'f': /* fill order */
                if (streq(optarg, "lsb2msb"))
                {
                    fillorder = FILLORDER_LSB2MSB;
                }
                else if (streq(optarg, "msb2lsb"))
                {
                    fillorder = FILLORDER_MSB2LSB;
                }
                else
                {
                    tiffdither_usage(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &rowsperstrip))
                {
                    tiffdither_usage(EXIT_FAILURE);
                }
                break;
            case 't':
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                       &tiffdither_threshold))
                {
                    tiffdither_usage(EXIT_FAILURE);
                }
                if (tiffdither_threshold < 0)
                {
                    tiffdither_threshold = 0;
                }
                else if (tiffdither_threshold > 255)
                {
                    tiffdither_threshold = 255;
                }
                break;
            case 'h':
                tiffdither_usage(EXIT_SUCCESS);
            case '?':
                tiffdither_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (argc - optind != 2)
    {
        tiffdither_usage(EXIT_FAILURE);
    }
    in = TIFFOpen(argv[optind], "r");
    if (in == NULL)
    {
        return (EXIT_FAILURE);
    }
    TIFFGetField(in, TIFFTAG_SAMPLESPERPIXEL, &samplesperpixel);
    if (samplesperpixel != 1)
    {
        fprintf(stderr, "%s: Not a b&w image.\n", argv[0]);
        TIFFClose(in);
        return (EXIT_FAILURE);
    }
    TIFFGetField(in, TIFFTAG_BITSPERSAMPLE, &bitspersample);
    if (bitspersample != 8)
    {
        fprintf(stderr, " %s: Sorry, only handle 8-bit samples.\n", argv[0]);
        TIFFClose(in);
        return (EXIT_FAILURE);
    }
    out = TIFFToolsOpenOutput(argv[optind + 1], "w", NULL, &outremovable);
    if (out == NULL)
    {
        TIFFClose(in);
        return (EXIT_FAILURE);
    }

    do
    {
        CopyField(TIFFTAG_IMAGEWIDTH, tiffdither_imagewidth);
        TIFFGetField(in, TIFFTAG_IMAGELENGTH, &tiffdither_imagelength);
        TIFFSetField(out, TIFFTAG_IMAGELENGTH, tiffdither_imagelength - 1);
        TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 1);
        TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 1);
        TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(out, TIFFTAG_COMPRESSION, tiffdither_compression);
        if (fillorder)
        {
            TIFFSetField(out, TIFFTAG_FILLORDER, fillorder);
        }
        else
        {
            CopyField(TIFFTAG_FILLORDER, shortv);
        }
        snprintf(thing, sizeof(thing), "Dithered B&W version of %s",
                 argv[optind]);
        TIFFSetField(out, TIFFTAG_IMAGEDESCRIPTION, thing);
        CopyField(TIFFTAG_PHOTOMETRIC, shortv);
        CopyField(TIFFTAG_ORIENTATION, shortv);
        CopyFieldFloat(TIFFTAG_XRESOLUTION, floatv);
        CopyFieldFloat(TIFFTAG_YRESOLUTION, floatv);
        CopyField(TIFFTAG_RESOLUTIONUNIT, shortv);
        rowsperstrip = TIFFDefaultStripSize(out, rowsperstrip);
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, rowsperstrip);
        switch (tiffdither_compression)
        {
            case COMPRESSION_CCITTFAX3:
                TIFFSetField(out, TIFFTAG_GROUP3OPTIONS,
                             tiffdither_group3options);
                break;
            case COMPRESSION_LZW:
            case COMPRESSION_ADOBE_DEFLATE:
            case COMPRESSION_DEFLATE:
                if (tiffdither_predictor)
                {
                    TIFFSetField(out, TIFFTAG_PREDICTOR, tiffdither_predictor);
                }
                break;
            default:
                break;
        }
        if (tiffdither_fsdither(in, out) != 0 || !TIFFWriteDirectory(out))
        {
            TIFFClose(in);
            TIFFClose(out);
            if (outremovable)
            {
                (void)remove(argv[optind + 1]);
            }
            return (EXIT_FAILURE);
        }
    } while (TIFFReadDirectory(in));

    TIFFClose(in);
    TIFFClose(out);
    return (EXIT_SUCCESS);
}
