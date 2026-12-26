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
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff2rgba.h"
#include "tiff_tools.h"
#include "tiffio.h"

#define streq(a, b) (strcmp(a, b) == 0)

int main(int argc, char *argv[])
{
    TIFF *in, *out;
    int outremovable;
    int c;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    while ((c = getopt(argc, argv, "c:r:t:B:bn8hM:")) != -1)
    {
        switch (c)
        {
            case 'M':
                if (!TIFFToolsParseMemoryLimitMiB(optarg, &tiff2rgba_maxMalloc))
                {
                    tiff2rgba_usage(EXIT_FAILURE);
                }
                break;
            case 'b':
                tiff2rgba_process_by_block = 1;
                break;

            case 'c':
                if (streq(optarg, "none"))
                {
                    tiff2rgba_compression = COMPRESSION_NONE;
                }
                else if (streq(optarg, "packbits"))
                {
                    tiff2rgba_compression = COMPRESSION_PACKBITS;
                }
                else if (streq(optarg, "lzw"))
                {
                    tiff2rgba_compression = COMPRESSION_LZW;
                }
                else if (streq(optarg, "jpeg"))
                {
                    tiff2rgba_compression = COMPRESSION_JPEG;
                }
                else if (streq(optarg, "zip"))
                {
                    tiff2rgba_compression = COMPRESSION_ADOBE_DEFLATE;
                }
                else
                {
                    tiff2rgba_usage(EXIT_FAILURE);
                }
                break;

            case 'r':
            case 't':
                if (!TIFFToolsParseRowsPerStrip(optarg,
                                                &tiff2rgba_rowsperstrip))
                {
                    tiff2rgba_usage(EXIT_FAILURE);
                }
                break;

            case 'B':
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                       &tiff2rgba_background))
                {
                    tiff2rgba_usage(EXIT_FAILURE);
                }
                tiff2rgba_background &= 0xFF;
                break;

            case 'n':
                tiff2rgba_no_alpha = 1;
                break;

            case '8':
                tiff2rgba_bigtiff_output = 1;
                break;

            case 'h':
                tiff2rgba_usage(EXIT_SUCCESS);
            case '?':
                tiff2rgba_usage(EXIT_FAILURE);
            default:
                break;
        }
    }

    if (argc - optind < 2)
    {
        tiff2rgba_usage(EXIT_FAILURE);
    }

    TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
    if (opts == NULL)
    {
        return EXIT_FAILURE;
    }
    TIFFOpenOptionsSetMaxSingleMemAlloc(opts, tiff2rgba_maxMalloc);
    out = TIFFToolsOpenOutput(argv[argc - 1],
                              tiff2rgba_bigtiff_output ? "w8" : "w", opts,
                              &outremovable);
    if (out == NULL)
    {
        TIFFOpenOptionsFree(opts);
        return (EXIT_FAILURE);
    }

    for (; optind < argc - 1; optind++)
    {
        in = TIFFOpenExt(argv[optind], "r", opts);
        if (in == NULL)
        {
            /* TIFFOpenExt() has reported the error. */
            TIFFClose(out);
            if (outremovable)
            {
                (void)remove(argv[argc - 1]);
            }
            TIFFOpenOptionsFree(opts);
            return (EXIT_FAILURE);
        }
        do
        {
            if (!tiff2rgba_tiffcvt(in, out) || !TIFFWriteDirectory(out))
            {
                TIFFClose(out);
                TIFFClose(in);
                if (outremovable)
                {
                    (void)remove(argv[argc - 1]);
                }
                TIFFOpenOptionsFree(opts);
                return (EXIT_FAILURE);
            }
        } while (TIFFReadDirectory(in));
        TIFFClose(in);
    }
    TIFFOpenOptionsFree(opts);
    TIFFClose(out);
    return (EXIT_SUCCESS);
}
