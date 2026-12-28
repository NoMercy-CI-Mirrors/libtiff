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

#include <stdio.h>
#include <stdlib.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_FCNTL_H
#include <fcntl.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "fax2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

int main(int argc, char **argv)
{
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif
    uint16_t *pages = NULL, npages = 0, pageNumber;
    int c, dowarnings = 0; /* if 1, enable library warnings */
    TIFF *tif;

    while ((c = getopt(argc, argv, "l:p:x:y:W:H:wSh")) != -1)
    {
        switch (c)
        {
            case 'H': /* page height */
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &fax2ps_pageHeight))
                {
                    free(pages);
                    fax2ps_usage(EXIT_FAILURE);
                }
                break;
            case 'S': /* scale to page */
                fax2ps_scaleToPage = 1;
                break;
            case 'W': /* page width */
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &fax2ps_pageWidth))
                {
                    free(pages);
                    fax2ps_usage(EXIT_FAILURE);
                }
                break;
            case 'p': /* print specific page */
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &pageNumber))
                {
                    free(pages);
                    fax2ps_usage(EXIT_FAILURE);
                }
                {
                    uint16_t *newpages = (uint16_t *)realloc(
                        pages, (size_t)(npages + 1) * sizeof(uint16_t));
                    if (newpages == NULL)
                    {
                        free(pages);
                        fprintf(stderr, "Out of memory\n");
                        exit(EXIT_FAILURE);
                    }
                    pages = newpages;
                }
                pages[npages++] = pageNumber;
                break;
            case 'w':
                dowarnings = 1;
                break;
            case 'x':
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &fax2ps_defxres))
                {
                    free(pages);
                    fax2ps_usage(EXIT_FAILURE);
                }
                break;
            case 'y':
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &fax2ps_defyres))
                {
                    free(pages);
                    fax2ps_usage(EXIT_FAILURE);
                }
                break;
            case 'l':
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                       &fax2ps_maxline))
                {
                    free(pages);
                    fax2ps_usage(EXIT_FAILURE);
                }
                break;
            case 'h':
                free(pages);
                fax2ps_usage(EXIT_SUCCESS);
            case '?':
                free(pages);
                fax2ps_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (npages > 0)
    {
        qsort(pages, npages, sizeof(uint16_t), fax2ps_pcompar);
    }
    if (!dowarnings)
    {
        TIFFSetWarningHandler(0);
    }
    if (optind < argc)
    {
        do
        {
            tif = TIFFOpen(argv[optind], "r");
            if (tif)
            {
                fax2ps_fax2ps(tif, npages, pages, argv[optind]);
                TIFFClose(tif);
            }
            else
            {
                fprintf(stderr, "%s: Can not open, or not a TIFF file.\n",
                        argv[optind]);
                fax2ps_status = EXIT_FAILURE;
            }
        } while (++optind < argc);
    }
    else
    {
        int n;
        FILE *fd;
        char buf[16 * 1024];

        /* Silence Coverity Scan warning about insecure temporary file name. */
        /* coverity[secure_temp:SUPPRESS] */
        fd = tmpfile();
        if (fd == NULL)
        {
            fprintf(stderr, "Could not obtain temporary file.\n");
            free(pages);
            exit(EXIT_FAILURE);
        }
#if defined(HAVE_SETMODE) && defined(O_BINARY)
        setmode(fileno(stdin), O_BINARY);
#endif
        while ((n = (int)read(fileno(stdin), buf, sizeof(buf))) > 0)
        {
            if (write(fileno(fd), buf, (TIFFIOSize_t)n) != n)
            {
                fclose(fd);
                fprintf(stderr, "Could not copy stdin to temporary file.\n");
                free(pages);
                exit(EXIT_FAILURE);
            }
        }
        _TIFF_lseek_f(fileno(fd), 0, SEEK_SET);
#if defined(_WIN32) && defined(USE_WIN32_FILEIO)
        /* Avoid compiler warnings by using successive casts. */
        tif = TIFFFdOpen((int)(intptr_t)(HANDLE)_get_osfhandle(fileno(fd)),
                         "temp", "r");
#else
        tif = TIFFFdOpen(fileno(fd), "temp", "r");
#endif
        if (tif)
        {
            fax2ps_fax2ps(tif, npages, pages, "<stdin>");
            TIFFClose(tif);
        }
        else
        {
            fprintf(stderr, "Can not open, or not a TIFF file.\n");
            fax2ps_status = EXIT_FAILURE;
        }
        fclose(fd);
    }
    if (fax2ps_headerDone)
    {
        printf("%%%%Trailer\n");
        printf("%%%%Pages: %d\n", fax2ps_totalPages);
        printf("%%%%EOF\n");
    }
    /* The write errors of the whole run are checked here. */
    if (fflush(stdout) != 0 || ferror(stdout))
    {
        fprintf(stderr, "%s: Write error.\n", argv[0]);
        fax2ps_status = EXIT_FAILURE;
    }

    free(pages);
    return (fax2ps_status);
}
