/*
 * Copyright (c) 1991-1997 Sam Leffler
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

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_FCNTL_H
#include <fcntl.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "ppm2tiff.h"
#include "tiff_tools.h"
#include "tiffio.h"

int main(int argc, char *argv[])
{
    uint16_t photometric = 0;
    uint32_t rowsperstrip = (uint32_t)-1;
    double resolution = -1;
    unsigned char *buf = NULL;
    tmsize_t linebytes = 0;
    /* Initialize to suppress false positive MSVC warning.
     * Variable is always initialized in switch below, or ppm2tiff_BadPPM()
     * exits. */
    int pbm = 0;
    uint16_t spp = 1;
    uint16_t bpp = 8;
    void (*pack_func)(unsigned char *buf, unsigned int smpls, uint16_t bps);
    tmsize_t sample_count = 0;
    unsigned int pack_samples = 0;
    TIFF *out;
    int outremovable;
    FILE *in;
    int close_in = 0; /* in was opened here, rather than stdin */
    /* Set by ppm2tiff_ReadHeaderValue(); initialised because MSVC's Debug build
     * does not see that ppm2tiff_BadPPM(), called when a read fails, does not
     * return, and reports C4701. */
    unsigned int w = 0, h = 0, prec = 0;
    unsigned int row;
    const char *infile;
    int c;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif
    tmsize_t scanline_size;

    if (argc < 2)
    {
        fprintf(stderr, "%s: Too few arguments\n", argv[0]);
        ppm2tiff_usage(EXIT_FAILURE);
    }
    while ((c = getopt(argc, argv, "c:r:R:h")) != -1)
    {
        switch (c)
        {
            case 'c': /* compression scheme */
                if (!ppm2tiff_processCompressOptions(optarg))
                {
                    ppm2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &rowsperstrip))
                {
                    ppm2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'R': /* resolution */
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &resolution))
                {
                    ppm2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'h':
                ppm2tiff_usage(EXIT_SUCCESS);
            case '?':
                ppm2tiff_usage(EXIT_FAILURE);
            default:
                break;
        }
    }

    if (optind + 2 < argc)
    {
        fprintf(stderr, "%s: Too many arguments\n", argv[0]);
        ppm2tiff_usage(EXIT_FAILURE);
    }

    /*
     * If only one file is specified, read input from
     * stdin; otherwise usage is: ppm2tiff input output.
     */
    if (argc - optind > 1)
    {
        infile = argv[optind++];
        in = fopen(infile, "rb");
        if (in == NULL)
        {
            fprintf(stderr, "%s: Can not open.\n", infile);
            return (EXIT_FAILURE);
        }
        close_in = 1;
    }
    else
    {
        infile = "<stdin>";
        in = stdin;
#if defined(HAVE_SETMODE) && defined(O_BINARY)
        setmode(fileno(stdin), O_BINARY);
#endif
    }

    if (fgetc(in) != 'P')
    {
        ppm2tiff_BadPPM(infile);
    }
    switch (fgetc(in))
    {
        case '4': /* it's a PBM file */
            pbm = !0;
            spp = 1;
            photometric = PHOTOMETRIC_MINISWHITE;
            break;
        case '5': /* it's a PGM file */
            pbm = 0;
            spp = 1;
            photometric = PHOTOMETRIC_MINISBLACK;
            break;
        case '6': /* it's a PPM file */
            pbm = 0;
            spp = 3;
            photometric = PHOTOMETRIC_RGB;
            if (ppm2tiff_compression == COMPRESSION_JPEG &&
                ppm2tiff_jpegcolormode == JPEGCOLORMODE_RGB)
            {
                photometric = PHOTOMETRIC_YCBCR;
            }
            break;
        default:
            ppm2tiff_BadPPM(infile);
    }

    /* Parse header */
    while (1)
    {
        c = fgetc(in);
        if (c == EOF)
        {
            ppm2tiff_BadPPM(infile);
        }
        /* Skip whitespaces (blanks, TABs, CRs, LFs) */
        if (strchr(" \t\r\n", c))
        {
            continue;
        }

        /* Check for comment line */
        if (c == '#')
        {
            do
            {
                c = fgetc(in);
                if (c == EOF)
                {
                    ppm2tiff_BadPPM(infile);
                }
            } while (!strchr("\r\n", c));
            continue;
        }

        ungetc(c, in);
        break;
    }
    if (pbm)
    {
        if (!ppm2tiff_ReadHeaderValue(in, &w) ||
            !ppm2tiff_ReadHeaderValue(in, &h))
        {
            ppm2tiff_BadPPM(infile);
        }
        if (fgetc(in) != '\n')
        {
            ppm2tiff_BadPPM(infile);
        }
        bpp = 1;
        pack_func = ppm2tiff_pack_none;
    }
    else
    {
        if (!ppm2tiff_ReadHeaderValue(in, &w) ||
            !ppm2tiff_ReadHeaderValue(in, &h) ||
            !ppm2tiff_ReadHeaderValue(in, &prec))
        {
            ppm2tiff_BadPPM(infile);
        }
        if (fgetc(in) != '\n' || 0 == prec || 65535 < prec)
        {
            ppm2tiff_BadPPM(infile);
        }

        if (0 != (prec & (prec + 1)))
        {
            fprintf(stderr, "%s: unsupported maxval %u.\n", infile, prec);
            exit(EXIT_FAILURE);
        }
        bpp = 0;
        if ((prec + 1) & 0xAAAAAAAA)
        {
            bpp |= 1;
        }
        if ((prec + 1) & 0xCCCCCCCC)
        {
            bpp |= 2;
        }
        if ((prec + 1) & 0xF0F0F0F0)
        {
            bpp |= 4;
        }
        if ((prec + 1) & 0xFF00FF00)
        {
            bpp |= 8;
        }
        if ((prec + 1) & 0xFFFF0000)
        {
            bpp |= 16;
        }

        switch (bpp)
        {
            case 8:
                pack_func = ppm2tiff_pack_none;
                break;
            case 16:
            {
                const unsigned short i = 0x0100;

                if (0 == *(const unsigned char *)&i)
                {
                    pack_func = ppm2tiff_pack_swab;
                }
                else
                {
                    pack_func = ppm2tiff_pack_none;
                }
            }
            break;
            default:
                if (8 >= bpp)
                {
                    pack_func = ppm2tiff_pack_bytes;
                }
                else
                {
                    pack_func = ppm2tiff_pack_words;
                }
                break;
        }
    }
    out = TIFFToolsOpenOutput(argv[optind], "w", NULL, &outremovable);
    if (out == NULL)
    {
        if (close_in)
        {
            fclose(in);
        }
        return (EXIT_FAILURE);
    }
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, (uint32_t)w);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, (uint32_t)h);
    TIFFSetField(out, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, spp);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, bpp);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, photometric);
    TIFFSetField(out, TIFFTAG_COMPRESSION, ppm2tiff_compression);
    switch (ppm2tiff_compression)
    {
        case COMPRESSION_JPEG:
            TIFFSetField(out, TIFFTAG_JPEGQUALITY, ppm2tiff_quality);
            TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, ppm2tiff_jpegcolormode);
            break;
        case COMPRESSION_LZW:
        case COMPRESSION_ADOBE_DEFLATE:
        case COMPRESSION_DEFLATE:
            if (ppm2tiff_predictor != 0)
            {
                TIFFSetField(out, TIFFTAG_PREDICTOR, ppm2tiff_predictor);
            }
            break;
        case COMPRESSION_CCITTFAX3:
            TIFFSetField(out, TIFFTAG_GROUP3OPTIONS, ppm2tiff_g3opts);
            break;
        default:
            break;
    }
    sample_count = ppm2tiff_multiply_ms(spp, w);
    if (sample_count == 0 || sample_count > UINT_MAX)
    {
        fprintf(stderr, "%s: sample count overflow\n", infile);
        goto fail;
    }
    pack_samples = (unsigned int)sample_count;

    if (pbm)
    {
        if (sample_count > TIFF_TMSIZE_T_MAX - (8 - 1))
        {
            linebytes = 0;
        }
        else
        {
            linebytes = (sample_count + (8 - 1)) / 8;
        }
    }
    else if (bpp <= 8)
    {
        linebytes = sample_count;
    }
    else
    {
        linebytes = ppm2tiff_multiply_ms(2, sample_count);
    }
    if (rowsperstrip == (uint32_t)-1)
    {
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, h);
    }
    else
    {
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP,
                     TIFFDefaultStripSize(out, rowsperstrip));
    }
    if (linebytes == 0)
    {
        fprintf(stderr, "%s: scanline size overflow\n", infile);
        goto fail;
    }
    scanline_size = TIFFScanlineSize(out);
    if (scanline_size == 0)
    {
        /* overflow - TIFFScanlineSize already printed a message */
        goto fail;
    }
    if (scanline_size < linebytes)
    {
        buf = (unsigned char *)_TIFFmalloc(linebytes);
    }
    else
    {
        buf = (unsigned char *)_TIFFmalloc(scanline_size);
    }
    if (buf == NULL)
    {
        fprintf(stderr, "%s: Not enough memory\n", infile);
        goto fail;
    }
    if (resolution > 0)
    {
        TIFFSetField(out, TIFFTAG_XRESOLUTION, resolution);
        TIFFSetField(out, TIFFTAG_YRESOLUTION, resolution);
        TIFFSetField(out, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
    }
    for (row = 0; row < h; row++)
    {
        if (fread(buf, (size_t)linebytes, 1u, in) != 1u)
        {
            fprintf(stderr, "%s: scanline %u: Read error.\n", infile, row);
            break;
        }
        pack_func(buf, pack_samples, bpp);
        if (TIFFWriteScanline(out, buf, row, 0) < 0)
        {
            goto fail;
        }
    }
    /* TIFFClose() would not report that the last writes failed. */
    if (!TIFFFlush(out))
    {
        goto fail;
    }
    if (close_in)
    {
        fclose(in);
    }
    TIFFClose(out);
    _TIFFfree(buf);
    return (EXIT_SUCCESS);

fail:
    if (close_in)
    {
        fclose(in);
    }
    TIFFClose(out);
    if (outremovable)
    {
        (void)remove(argv[optind]);
    }
    _TIFFfree(buf);
    return (EXIT_FAILURE);
}
