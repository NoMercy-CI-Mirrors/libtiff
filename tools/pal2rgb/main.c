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

#include "pal2rgb.h"
#include "tiff_tools.h"
#include "tiffio.h"

int main(int argc, char *argv[])
{
    uint16_t bitspersample, shortv;
    int outremovable;
    uint32_t imagewidth, imagelength;
    uint16_t config = PLANARCONFIG_CONTIG;
    uint32_t rowsperstrip = (uint32_t)-1;
    uint16_t photometric = PHOTOMETRIC_RGB;
    uint16_t *rmap, *gmap, *bmap;
    uint32_t row;
    int cmap = -1;
    TIFF *in, *out;
    int c;

#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    while ((c = getopt(argc, argv, "C:c:p:r:h")) != -1)
    {
        switch (c)
        {
            case 'C': /* force colormap interpretation */
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX, &cmap))
                {
                    pal2rgb_usage(EXIT_FAILURE);
                }
                break;
            case 'c': /* compression scheme */
                if (!pal2rgb_processCompressOptions(optarg))
                {
                    pal2rgb_usage(EXIT_FAILURE);
                }
                break;
            case 'p': /* planar configuration */
                if (streq(optarg, "separate"))
                {
                    config = PLANARCONFIG_SEPARATE;
                }
                else if (streq(optarg, "contig"))
                {
                    config = PLANARCONFIG_CONTIG;
                }
                else
                {
                    pal2rgb_usage(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &rowsperstrip))
                {
                    pal2rgb_usage(EXIT_FAILURE);
                }
                break;
            case 'h':
                pal2rgb_usage(EXIT_SUCCESS);
            case '?':
                pal2rgb_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (argc - optind != 2)
    {
        pal2rgb_usage(EXIT_FAILURE);
    }
    in = TIFFOpen(argv[optind], "r");
    if (in == NULL)
    {
        return (EXIT_FAILURE);
    }
    if (!TIFFGetField(in, TIFFTAG_PHOTOMETRIC, &shortv) ||
        shortv != PHOTOMETRIC_PALETTE)
    {
        fprintf(stderr, "%s: Expecting a palette image.\n", argv[optind]);
        TIFFClose(in);
        return (EXIT_FAILURE);
    }
    if (!TIFFGetField(in, TIFFTAG_COLORMAP, &rmap, &gmap, &bmap))
    {
        fprintf(stderr, "%s: No colormap (not a valid palette image).\n",
                argv[optind]);
        TIFFClose(in);
        return (EXIT_FAILURE);
    }
    bitspersample = 0;
    TIFFGetField(in, TIFFTAG_BITSPERSAMPLE, &bitspersample);
    if (bitspersample != 8)
    {
        fprintf(stderr, "%s: Sorry, can only handle 8-bit images.\n",
                argv[optind]);
        TIFFClose(in);
        return (EXIT_FAILURE);
    }
    out = TIFFToolsOpenOutput(argv[optind + 1], "w", NULL, &outremovable);
    if (out == NULL)
    {
        TIFFClose(in);
        return EXIT_FAILURE;
    }
    pal2rgb_cpTags(in, out);
    TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &imagewidth);
    TIFFGetField(in, TIFFTAG_IMAGELENGTH, &imagelength);
    if (pal2rgb_compression != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_COMPRESSION, pal2rgb_compression);
    }
    else
    {
        TIFFGetField(in, TIFFTAG_COMPRESSION, &pal2rgb_compression);
    }
    switch (pal2rgb_compression)
    {
        case COMPRESSION_JPEG:
            if (pal2rgb_jpegcolormode == JPEGCOLORMODE_RGB)
            {
                photometric = PHOTOMETRIC_YCBCR;
            }
            else
            {
                photometric = PHOTOMETRIC_RGB;
            }
            TIFFSetField(out, TIFFTAG_JPEGQUALITY, pal2rgb_quality);
            TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, pal2rgb_jpegcolormode);
            break;
        case COMPRESSION_LZW:
        case COMPRESSION_ADOBE_DEFLATE:
        case COMPRESSION_DEFLATE:
            if (pal2rgb_predictor != 0)
            {
                TIFFSetField(out, TIFFTAG_PREDICTOR, pal2rgb_predictor);
            }
            break;
        default:
            break;
    }
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, photometric);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, config);
    TIFFSetField(out, TIFFTAG_ROWSPERSTRIP,
                 TIFFDefaultStripSize(out, rowsperstrip));
    (void)TIFFGetField(in, TIFFTAG_PLANARCONFIG, &shortv);
    if (cmap == -1)
    {
        cmap = pal2rgb_checkcmap(1 << bitspersample, rmap, gmap, bmap);
    }
    if (cmap == 16)
    {
        /*
         * Convert 16-bit colormap to 8-bit.
         */
        int i;

        for (i = (1 << bitspersample) - 1; i >= 0; i--)
        {
#define CVT(x) ((uint16_t)((((x) * 255) / ((1 << 16) - 1))))
            rmap[i] = CVT(rmap[i]);
            gmap[i] = CVT(gmap[i]);
            bmap[i] = CVT(bmap[i]);
        }
    }
    {
        unsigned char *ibuf, *obuf;
        unsigned char *pp;
        uint32_t x;
        int ok = 1;
        tmsize_t tss_in = TIFFScanlineSize(in);
        tmsize_t tss_out = TIFFScanlineSize(out);
        /* The number of output samples written from each input sample:
         * three (RGB) in each contiguous scanline, one per plane when
         * the planes are separate. */
        const tmsize_t out_per_in = (config == PLANARCONFIG_CONTIG) ? 3 : 1;
        if (tss_in < (tmsize_t)imagewidth ||
            tss_out / out_per_in < (tmsize_t)imagewidth)
        {
            /*
             * BUG 2750: The following code does not know about chroma
             * subsampling of JPEG data. It assumes that the output buffer is
             * large enough to hold the palette exploded into RGB samples. If
             * this assumption is incorrect, it could lead to a buffer
             * overflow. Go ahead and fail now to prevent that.
             */
            fprintf(stderr, "Could not determine correct image size for "
                            "output. Exiting.\n");
            TIFFClose(in);
            TIFFClose(out);
            if (outremovable)
            {
                (void)remove(argv[optind + 1]);
            }
            return EXIT_FAILURE;
        }
        ibuf = (unsigned char *)_TIFFmalloc(tss_in);
        obuf = (unsigned char *)_TIFFmalloc(tss_out);
        if (ibuf == NULL || obuf == NULL)
        {
            fprintf(stderr, "No space for scanline buffers\n");
            _TIFFfree(ibuf);
            _TIFFfree(obuf);
            TIFFClose(in);
            TIFFClose(out);
            if (outremovable)
            {
                (void)remove(argv[optind + 1]);
            }
            return EXIT_FAILURE;
        }
        switch (config)
        {
            case PLANARCONFIG_CONTIG:
                for (row = 0; ok && row < imagelength; row++)
                {
                    if (TIFFReadScanline(in, ibuf, row, 0) < 0)
                    {
                        ok = 0;
                        break;
                    }
                    pp = obuf;
                    for (x = 0; x < imagewidth; x++)
                    {
                        *pp++ = (unsigned char)rmap[ibuf[x]];
                        *pp++ = (unsigned char)gmap[ibuf[x]];
                        *pp++ = (unsigned char)bmap[ibuf[x]];
                    }
                    if (TIFFWriteScanline(out, obuf, row, 0) < 0)
                    {
                        ok = 0;
                    }
                }
                break;
            case PLANARCONFIG_SEPARATE:
            {
                /* Write each plane in turn: the scanlines of a plane go
                 * to its own strips, which must be written in order. */
                const uint16_t *maps[3];
                uint16_t s;
                maps[0] = rmap;
                maps[1] = gmap;
                maps[2] = bmap;
                for (s = 0; ok && s < 3; s++)
                {
                    for (row = 0; ok && row < imagelength; row++)
                    {
                        if (TIFFReadScanline(in, ibuf, row, 0) < 0)
                        {
                            ok = 0;
                            break;
                        }
                        for (pp = obuf, x = 0; x < imagewidth; x++)
                        {
                            *pp++ = (unsigned char)maps[s][ibuf[x]];
                        }
                        if (TIFFWriteScanline(out, obuf, row, s) < 0)
                        {
                            ok = 0;
                        }
                    }
                }
                break;
            }
            default:
                break;
        }
        _TIFFfree(ibuf);
        _TIFFfree(obuf);
        TIFFClose(in);
        /* TIFFClose() would not report that the last writes failed. */
        if (!ok || !TIFFFlush(out))
        {
            TIFFClose(out);
            if (outremovable)
            {
                (void)remove(argv[optind + 1]);
            }
            return EXIT_FAILURE;
        }
    }
    TIFFClose(out);
    return EXIT_SUCCESS;
}
