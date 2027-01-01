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

/*
 * Convert a CCITT Group 3 or 4 FAX file to TIFF Group 3 or 4 format.
 */
#include "libport.h"
#include "tif_config.h"

#include <stdio.h>
#include <stdlib.h> /* should have atof & getopt */

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_FCNTL_H
#include <fcntl.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "fax2tiff.h"
#include "tiff_tools.h"
#include "tiffiop.h"

/*
  Struct to carry client data.  Note that it does not appear that the client
  data is actually used in this program.
*/
typedef union _FAX_Client_Data
{
    thandle_t fh; /* Operating system file handle */
    int fd;       /* Integer file descriptor */
} FAX_Client_Data;

int main(int argc, char *argv[])
{
    FILE *in;
    TIFF *out = NULL;
    const char *outname = "fax.tif";
    int outremovable;
    FAX_Client_Data client_data;
    TIFFErrorHandler whandler = NULL;
    fax2tiff_compression_in = COMPRESSION_CCITTFAX3;
    int compression_out = COMPRESSION_CCITTFAX3;
    int fillorder_in = FILLORDER_LSB2MSB;
    int fillorder_out = FILLORDER_LSB2MSB;
    uint32_t group3options_in = 0u;  /* 1d-encoded */
    uint32_t group3options_out = 0u; /* 1d-encoded */
    uint32_t group4options_in = 0u;  /* compressed */
    uint32_t group4options_out = 0u; /* compressed */
    uint32_t defrowsperstrip = 0u;
    uint32_t rowsperstrip;
    int photometric_in = PHOTOMETRIC_MINISWHITE;
    int photometric_out = PHOTOMETRIC_MINISWHITE;
    int mode = FAXMODE_CLASSF;
    int rows;
    int c;
    int pn, npages;
    float resY = 196.0f;

#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    while ((c = getopt(argc, argv, "R:X:o:r:1234ABLMPUW5678abcflmprsuvwzh")) !=
           -1)
    {
        switch (c)
        {
                /* input-related options */
            case '3': /* input is g3-encoded */
                fax2tiff_compression_in = COMPRESSION_CCITTFAX3;
                break;
            case '4': /* input is g4-encoded */
                fax2tiff_compression_in = COMPRESSION_CCITTFAX4;
                break;
            case 'U': /* input is uncompressed (g3 and g4) */
                group3options_in |= GROUP3OPT_UNCOMPRESSED;
                group4options_in |= GROUP4OPT_UNCOMPRESSED;
                break;
            case '1': /* input is 1d-encoded (g3 only) */
                group3options_in &= ~(uint32_t)GROUP3OPT_2DENCODING;
                break;
            case '2': /* input is 2d-encoded (g3 only) */
                group3options_in |= GROUP3OPT_2DENCODING;
                break;
            case 'P': /* input has not-aligned EOL (g3 only) */
                group3options_in &= ~(uint32_t)GROUP3OPT_FILLBITS;
                break;
            case 'A': /* input has aligned EOL (g3 only) */
                group3options_in |= GROUP3OPT_FILLBITS;
                break;
            case 'W': /* input has 0 mean white */
                photometric_in = PHOTOMETRIC_MINISWHITE;
                break;
            case 'B': /* input has 0 mean black */
                photometric_in = PHOTOMETRIC_MINISBLACK;
                break;
            case 'L': /* input has lsb-to-msb fillorder */
                fillorder_in = FILLORDER_LSB2MSB;
                break;
            case 'M': /* input has msb-to-lsb fillorder */
                fillorder_in = FILLORDER_MSB2LSB;
                break;
            case 'R': /* input resolution */
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &resY))
                {
                    fax2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'X': /* input width */
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX,
                                          &fax2tiff_xsize) ||
                    fax2tiff_xsize < 1 || fax2tiff_xsize > 10000)
                {
                    fprintf(stderr,
                            "%s: The input width %s is not reasonable\n",
                            argv[0], optarg);
                    return EXIT_FAILURE;
                }
                break;

                /* output-related options */
            case '7': /* generate g3-encoded output */
                compression_out = COMPRESSION_CCITTFAX3;
                break;
            case '8': /* generate g4-encoded output */
                compression_out = COMPRESSION_CCITTFAX4;
                break;
            case 'u': /* generate uncompressed output (g3 and g4) */
                group3options_out |= GROUP3OPT_UNCOMPRESSED;
                group4options_out |= GROUP4OPT_UNCOMPRESSED;
                break;
            case '5': /* generate 1d-encoded output (g3 only) */
                group3options_out &= ~(uint32_t)GROUP3OPT_2DENCODING;
                break;
            case '6': /* generate 2d-encoded output (g3 only) */
                group3options_out |= GROUP3OPT_2DENCODING;
                break;
            case 'c': /* generate "classic" g3 format */
                mode = FAXMODE_CLASSIC;
                break;
            case 'f': /* generate Class F format */
                mode = FAXMODE_CLASSF;
                break;
            case 'm': /* output's fillorder is msb-to-lsb */
                fillorder_out = FILLORDER_MSB2LSB;
                break;
            case 'l': /* output's fillorder is lsb-to-msb */
                fillorder_out = FILLORDER_LSB2MSB;
                break;
            case 'o':
                outname = optarg;
                break;
            case 'a': /* generate EOL-aligned output (g3 only) */
                group3options_out |= GROUP3OPT_FILLBITS;
                break;
            case 'p': /* generate not EOL-aligned output (g3 only) */
                group3options_out &= ~(uint32_t)GROUP3OPT_FILLBITS;
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &defrowsperstrip))
                {
                    fax2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 's': /* stretch image by dup'ng scanlines */
                fax2tiff_stretch = 1;
                break;
            case 'w': /* undocumented -- for testing */
                photometric_out = PHOTOMETRIC_MINISWHITE;
                break;
            case 'b': /* undocumented -- for testing */
                photometric_out = PHOTOMETRIC_MINISBLACK;
                break;
            case 'z': /* undocumented -- for testing */
                compression_out = COMPRESSION_LZW;
                break;
            case 'v': /* -v for info */
                fax2tiff_verbose++;
                break;
            case 'h':
                fax2tiff_usage(EXIT_SUCCESS);
            case '?':
                fax2tiff_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    npages = argc - optind;
    if (npages < 1)
    {
        fax2tiff_usage(EXIT_FAILURE);
    }

    fax2tiff_rowbuf = (char *)_TIFFmalloc(TIFFhowmany8(fax2tiff_xsize));
    fax2tiff_refbuf = (char *)_TIFFmalloc(TIFFhowmany8(fax2tiff_xsize));
    if (fax2tiff_rowbuf == NULL || fax2tiff_refbuf == NULL)
    {
        if (fax2tiff_rowbuf)
        {
            _TIFFfree(fax2tiff_rowbuf);
        }
        if (fax2tiff_refbuf)
        {
            _TIFFfree(fax2tiff_refbuf);
        }
        fprintf(stderr, "%s: Not enough memory\n", argv[0]);
        return (EXIT_FAILURE);
    }

    out = TIFFToolsOpenOutput(outname, "w", NULL, &outremovable);
    if (out == NULL)
    {
        fprintf(stderr, "%s: Can not create or open %s\n", argv[0], outname);
        _TIFFfree(fax2tiff_rowbuf);
        _TIFFfree(fax2tiff_refbuf);
        return (EXIT_FAILURE);
    }

    fax2tiff_faxTIFF = TIFFClientOpen(
        "(FakeInput)", "w",
        /* TIFFClientOpen() fails if we don't set existing value here */
        TIFFClientdata(out), TIFFGetReadProc(out), TIFFGetWriteProc(out),
        TIFFGetSeekProc(out), TIFFGetCloseProc(out), TIFFGetSizeProc(out),
        TIFFGetMapFileProc(out), TIFFGetUnmapFileProc(out));
    if (fax2tiff_faxTIFF == NULL)
    {
        fprintf(stderr, "%s: Can not create fake input file\n", argv[0]);
        TIFFClose(out);
        if (outremovable)
        {
            (void)remove(outname);
        }
        _TIFFfree(fax2tiff_rowbuf);
        _TIFFfree(fax2tiff_refbuf);
        return (EXIT_FAILURE);
    }
    TIFFSetMode(fax2tiff_faxTIFF, O_RDONLY);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_IMAGEWIDTH, fax2tiff_xsize);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_SAMPLESPERPIXEL, 1);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_BITSPERSAMPLE, 1);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_FILLORDER, fillorder_in);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_PHOTOMETRIC, photometric_in);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_YRESOLUTION, (double)resY);
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);

    /* NB: this must be done after directory info is setup */
    TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_COMPRESSION,
                 fax2tiff_compression_in);
    if (fax2tiff_compression_in == COMPRESSION_CCITTFAX3)
    {
        TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_GROUP3OPTIONS, group3options_in);
    }
    else if (fax2tiff_compression_in == COMPRESSION_CCITTFAX4)
    {
        TIFFSetField(fax2tiff_faxTIFF, TIFFTAG_GROUP4OPTIONS, group4options_in);
    }
    for (pn = 0; optind < argc; pn++, optind++)
    {
        in = fopen(argv[optind], "rb");
        if (in == NULL)
        {
            fprintf(stderr, "%s: %s: Can not open\n", argv[0], argv[optind]);
            goto fail;
        }
#if defined(_WIN32) && defined(USE_WIN32_FILEIO)
        client_data.fh = (thandle_t)_get_osfhandle(fileno(in));
#else
        /* Clear the bytes of the handle that the descriptor does not use. */
        client_data.fh = NULL;
        client_data.fd = fileno(in);
#endif
        TIFFSetClientdata(fax2tiff_faxTIFF, client_data.fh);
        TIFFSetFileName(fax2tiff_faxTIFF, argv[optind]);
        TIFFSetField(out, TIFFTAG_IMAGEWIDTH, fax2tiff_xsize);
        TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, 1);
        TIFFSetField(out, TIFFTAG_COMPRESSION, compression_out);
        TIFFSetField(out, TIFFTAG_PHOTOMETRIC, photometric_out);
        TIFFSetField(out, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
        TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, 1);
        switch (compression_out)
        {
            /* g3 */
            case COMPRESSION_CCITTFAX3:
                TIFFSetField(out, TIFFTAG_GROUP3OPTIONS, group3options_out);
                TIFFSetField(out, TIFFTAG_FAXMODE, mode);
                rowsperstrip =
                    (defrowsperstrip) ? defrowsperstrip : (uint32_t)-1L;
                break;

            /* g4 */
            case COMPRESSION_CCITTFAX4:
                TIFFSetField(out, TIFFTAG_GROUP4OPTIONS, group4options_out);
                TIFFSetField(out, TIFFTAG_FAXMODE, mode);
                rowsperstrip =
                    (defrowsperstrip) ? defrowsperstrip : (uint32_t)-1L;
                break;

            default:
                rowsperstrip = (defrowsperstrip) ? defrowsperstrip
                                                 : TIFFDefaultStripSize(out, 0);
        }
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, rowsperstrip);
        TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(out, TIFFTAG_FILLORDER, fillorder_out);
        TIFFSetField(out, TIFFTAG_SOFTWARE, "fax2tiff");
        TIFFSetField(out, TIFFTAG_XRESOLUTION, 204.0);
        if (!fax2tiff_stretch)
        {
            TIFFGetField(fax2tiff_faxTIFF, TIFFTAG_YRESOLUTION, &resY);
            TIFFSetField(out, TIFFTAG_YRESOLUTION, (double)resY);
        }
        else
        {
            TIFFSetField(out, TIFFTAG_YRESOLUTION, 196.);
        }
        TIFFSetField(out, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
        TIFFSetField(out, TIFFTAG_PAGENUMBER, pn, npages);

        if (!fax2tiff_verbose)
        {
            whandler = TIFFSetWarningHandler(NULL);
        }
        rows = fax2tiff_copyFaxFile(fax2tiff_faxTIFF, out);
        fclose(in);
        if (!fax2tiff_verbose)
        {
            (void)TIFFSetWarningHandler(whandler);
        }

        if (rows < 0)
        {
            goto fail;
        }

        TIFFSetField(out, TIFFTAG_IMAGELENGTH, rows);

        if (fax2tiff_verbose)
        {
            fprintf(stderr, "%s:\n", argv[optind]);
            fprintf(stderr, "%d rows in input\n", rows);
            fprintf(stderr, "%" PRIu32 " total bad rows\n",
                    fax2tiff_badfaxlines);
            fprintf(stderr, "%" PRIu16 " max consecutive bad rows\n",
                    fax2tiff_badfaxrun);
        }
        if (compression_out == COMPRESSION_CCITTFAX3 && mode == FAXMODE_CLASSF)
        {
            TIFFSetField(out, TIFFTAG_BADFAXLINES, fax2tiff_badfaxlines);
            TIFFSetField(out, TIFFTAG_CLEANFAXDATA,
                         fax2tiff_badfaxlines ? CLEANFAXDATA_REGENERATED
                                              : CLEANFAXDATA_CLEAN);
            TIFFSetField(out, TIFFTAG_CONSECUTIVEBADFAXLINES,
                         fax2tiff_badfaxrun);
        }
        if (!TIFFWriteDirectory(out))
        {
            goto fail;
        }
    }
    /*
     * fax2tiff_faxTIFF shares out's I/O procedures and its client data refers
     * to the per-page input descriptors, which have already been closed, so
     * only release its memory: TIFFClose() would invoke the close procedure.
     * TIFFCleanup() flushes handles that are open for writing, but
     * fax2tiff_faxTIFF was switched to O_RDONLY right after it was opened,
     * before any field was set on it, so the flush is skipped and nothing can
     * reach the shared write procedure either.
     */
    TIFFCleanup(fax2tiff_faxTIFF);
    TIFFClose(out);
    _TIFFfree(fax2tiff_rowbuf);
    _TIFFfree(fax2tiff_refbuf);
    return (EXIT_SUCCESS);

fail:
    /* As above; then remove the incomplete output. */
    TIFFCleanup(fax2tiff_faxTIFF);
    TIFFClose(out);
    if (outremovable)
    {
        (void)remove(outname);
    }
    _TIFFfree(fax2tiff_rowbuf);
    _TIFFfree(fax2tiff_refbuf);
    return (EXIT_FAILURE);
}
