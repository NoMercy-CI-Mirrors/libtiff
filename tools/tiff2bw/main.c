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

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff2bw.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

int main(int argc, char *argv[])
{
    uint32_t rowsperstrip = (uint32_t)-1;
    TIFF *in, *out;
    int outremovable = 0;
    uint32_t w, h;
    uint16_t samplesperpixel;
    uint16_t bitspersample;
    uint16_t config;
    uint16_t photometric;
    uint16_t *red;
    uint16_t *green;
    uint16_t *blue;
    tsize_t rowsize;
    uint32_t row;
    tsample_t s;
    unsigned char *inbuf, *outbuf;
    char thing[1024];
    int c;
    int red_percent = 30;
    int green_percent = 59;
    int blue_percent = 11;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    in = (TIFF *)NULL;
    out = (TIFF *)NULL;
    inbuf = (unsigned char *)NULL;
    outbuf = (unsigned char *)NULL;

    while ((c = getopt(argc, argv, "c:r:R:G:B:h")) != -1)
    {
        switch (c)
        {
            case 'c': /* compression scheme */
                if (!tiff2bw_processCompressOptions(optarg))
                {
                    tiff2bw_usage(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &rowsperstrip))
                {
                    tiff2bw_usage(EXIT_FAILURE);
                }
                break;
            case 'R':
                if (!TIFFToolsParseInt(optarg, NULL, 0, 100, &c))
                {
                    tiff2bw_usage(EXIT_FAILURE);
                }
                red_percent = c;
                break;
            case 'G':
                if (!TIFFToolsParseInt(optarg, NULL, 0, 100, &c))
                {
                    tiff2bw_usage(EXIT_FAILURE);
                }
                green_percent = c;
                break;
            case 'B':
                if (!TIFFToolsParseInt(optarg, NULL, 0, 100, &c))
                {
                    tiff2bw_usage(EXIT_FAILURE);
                }
                blue_percent = c;
                break;
            case 'h':
                tiff2bw_usage(EXIT_SUCCESS);
            case '?':
                tiff2bw_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (red_percent + green_percent + blue_percent != 100)
    {
        tiff2bw_usage(EXIT_FAILURE);
    }
    tiff2bw_RED = PCT(red_percent);
    tiff2bw_GREEN = PCT(green_percent);
    tiff2bw_BLUE = PCT(blue_percent);
    if (argc - optind != 2)
    {
        tiff2bw_usage(EXIT_FAILURE);
    }
    in = TIFFOpen(argv[optind], "r");
    if (in == NULL)
    {
        return (EXIT_FAILURE);
    }
    photometric = 0;
    TIFFGetField(in, TIFFTAG_PHOTOMETRIC, &photometric);
    if (photometric != PHOTOMETRIC_RGB && photometric != PHOTOMETRIC_PALETTE)
    {
        fprintf(
            stderr,
            "%s: Bad photometric; can only handle RGB and Palette images.\n",
            argv[optind]);
        goto tiff2bw_error;
    }
    TIFFGetField(in, TIFFTAG_SAMPLESPERPIXEL, &samplesperpixel);
    if (samplesperpixel != 1 && samplesperpixel != 3)
    {
        fprintf(stderr, "%s: Bad samples/pixel %u.\n", argv[optind],
                samplesperpixel);
        goto tiff2bw_error;
    }
    if (photometric == PHOTOMETRIC_RGB && samplesperpixel != 3)
    {
        fprintf(stderr, "%s: Bad samples/pixel %u for PHOTOMETRIC_RGB.\n",
                argv[optind], samplesperpixel);
        goto tiff2bw_error;
    }
    TIFFGetField(in, TIFFTAG_BITSPERSAMPLE, &bitspersample);
    if (bitspersample != 8)
    {
        fprintf(stderr, " %s: Sorry, only handle 8-bit samples.\n",
                argv[optind]);
        goto tiff2bw_error;
    }
    TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(in, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetField(in, TIFFTAG_PLANARCONFIG, &config);

    out = TIFFToolsOpenOutput(argv[optind + 1], "w", NULL, &outremovable);
    if (out == NULL)
    {
        goto tiff2bw_error;
    }
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, w);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, h);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    tiff2bw_cpTags(in, out);
    if (tiff2bw_compression != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_COMPRESSION, tiff2bw_compression);
        switch (tiff2bw_compression)
        {
            case COMPRESSION_JPEG:
                TIFFSetField(out, TIFFTAG_JPEGQUALITY, tiff2bw_quality);
                TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, tiff2bw_jpegcolormode);
                break;
            case COMPRESSION_LZW:
            case COMPRESSION_ADOBE_DEFLATE:
            case COMPRESSION_DEFLATE:
                if (tiff2bw_predictor != 0)
                {
                    TIFFSetField(out, TIFFTAG_PREDICTOR, tiff2bw_predictor);
                }
                break;
            default:
                break;
        }
    }
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
    snprintf(thing, sizeof(thing), "B&W version of %s", argv[optind]);
    TIFFSetField(out, TIFFTAG_IMAGEDESCRIPTION, thing);
    TIFFSetField(out, TIFFTAG_SOFTWARE, "tiff2bw");
    outbuf = (unsigned char *)_TIFFmalloc(TIFFScanlineSize(out));
    if (!outbuf)
    {
        fprintf(stderr, "Out of memory\n");
        goto tiff2bw_error;
    }
    TIFFSetField(out, TIFFTAG_ROWSPERSTRIP,
                 TIFFDefaultStripSize(out, rowsperstrip));

#define pack(a, b) ((a) << 8 | (b))
    switch (pack(photometric, config))
    {
        case pack(PHOTOMETRIC_PALETTE, PLANARCONFIG_CONTIG):
        case pack(PHOTOMETRIC_PALETTE, PLANARCONFIG_SEPARATE):
            TIFFGetField(in, TIFFTAG_COLORMAP, &red, &green, &blue);
            /*
             * Convert 16-bit colormap to 8-bit (unless it looks
             * like an old-style 8-bit colormap).
             */
            if (tiff2bw_checkcmap(in, 1 << bitspersample, red, green, blue) ==
                16)
            {
                int i;
#define CVT(x) ((uint16_t)(((x) * 255) / ((1 << 16) - 1)))
                for (i = (1 << bitspersample) - 1; i >= 0; i--)
                {
                    red[i] = CVT(red[i]);
                    green[i] = CVT(green[i]);
                    blue[i] = CVT(blue[i]);
                }
#undef CVT
            }
            inbuf = (unsigned char *)_TIFFmalloc(TIFFScanlineSize(in));
            if (!inbuf)
            {
                fprintf(stderr, "Out of memory\n");
                goto tiff2bw_error;
            }
            for (row = 0; row < h; row++)
            {
                if (TIFFReadScanline(in, inbuf, row, 0) < 0)
                {
                    break;
                }
                tiff2bw_compresspalette(outbuf, inbuf, w, red, green, blue);
                if (TIFFWriteScanline(out, outbuf, row, 0) < 0)
                {
                    goto tiff2bw_error;
                }
            }
            break;
        case pack(PHOTOMETRIC_RGB, PLANARCONFIG_CONTIG):
            inbuf = (unsigned char *)_TIFFmalloc(TIFFScanlineSize(in));
            if (!inbuf)
            {
                fprintf(stderr, "Out of memory\n");
                goto tiff2bw_error;
            }
            for (row = 0; row < h; row++)
            {
                if (TIFFReadScanline(in, inbuf, row, 0) < 0)
                {
                    break;
                }
                tiff2bw_compresscontig(outbuf, inbuf, w);
                if (TIFFWriteScanline(out, outbuf, row, 0) < 0)
                {
                    goto tiff2bw_error;
                }
            }
            break;
        case pack(PHOTOMETRIC_RGB, PLANARCONFIG_SEPARATE):
        {
            tmsize_t inbufsize;
            rowsize = TIFFScanlineSize(in);
            inbufsize = TIFFSafeMultiply(tmsize_t, 3, rowsize);
            inbuf = (unsigned char *)_TIFFmalloc(inbufsize);
            if (!inbuf)
            {
                fprintf(stderr, "Out of memory\n");
                goto tiff2bw_error;
            }
            for (row = 0; row < h; row++)
            {
                for (s = 0; s < 3; s++)
                {
                    tmsize_t plane_offset = _TIFFComputeRowOffset(
                        in, rowsize, s, "sample plane offset");
                    if ((plane_offset == 0 && s != 0 && rowsize != 0) ||
                        TIFFReadScanline(in, inbuf + plane_offset, row, s) < 0)
                    {
                        goto tiff2bw_error;
                    }
                }
                {
                    tmsize_t plane1_offset = _TIFFComputeRowOffset(
                        in, rowsize, 1, "sample plane offset");
                    tmsize_t plane2_offset = _TIFFComputeRowOffset(
                        in, rowsize, 2, "sample plane offset");
                    if ((plane1_offset == 0 && rowsize != 0) ||
                        (plane2_offset == 0 && rowsize != 0))
                    {
                        goto tiff2bw_error;
                    }
                    tiff2bw_compresssep(outbuf, inbuf, inbuf + plane1_offset,
                                        inbuf + plane2_offset, w);
                }
                if (TIFFWriteScanline(out, outbuf, row, 0) < 0)
                {
                    goto tiff2bw_error;
                }
            }
            break;
        }
        default:
            break;
    }
#undef pack
    /* TIFFClose() would not report that the last writes failed. */
    if (!TIFFFlush(out))
    {
        goto tiff2bw_error;
    }
    if (inbuf)
    {
        _TIFFfree(inbuf);
    }
    if (outbuf)
    {
        _TIFFfree(outbuf);
    }
    TIFFClose(in);
    TIFFClose(out);
    return (EXIT_SUCCESS);

tiff2bw_error:
    if (inbuf)
    {
        _TIFFfree(inbuf);
    }
    if (outbuf)
    {
        _TIFFfree(outbuf);
    }
    if (out)
    {
        TIFFClose(out);
        if (outremovable)
        {
            (void)remove(argv[optind + 1]);
        }
    }
    if (in)
    {
        TIFFClose(in);
    }
    return (EXIT_FAILURE);
}
