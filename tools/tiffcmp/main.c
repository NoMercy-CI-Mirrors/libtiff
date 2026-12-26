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
#include "tiffiop.h"

#include <stdio.h>
#include <stdlib.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff_tools.h"
#include "tiffcmp.h"
#include "tiffio.h"

/*
 * exit with status :
 * 0    No differences were found.
 * 1    Differences were found.
 * >1   An error occurred.
 */
int main(int argc, char *argv[])
{
    TIFF *tif1, *tif2;
    int c, dirnum;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    while ((c = getopt(argc, argv, "ltz:h")) != -1)
    {
        switch (c)
        {
            case 'l':
                tiffcmp_stopondiff = 0;
                break;
            case 'z':
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                       &tiffcmp_stopondiff))
                {
                    tiffcmp_usage(2);
                }
                break;
            case 't':
                tiffcmp_stoponfirsttag = 0;
                break;
            case 'h':
                tiffcmp_usage(EXIT_SUCCESS);
            case '?':
                tiffcmp_usage(2);
            default:
                break;
        }
    }
    if (argc - optind < 2)
    {
        tiffcmp_usage(2);
    }
    tif1 = TIFFOpen(argv[optind], "r");
    if (tif1 == NULL)
    {
        return (2);
    }
    tif2 = TIFFOpen(argv[optind + 1], "r");
    if (tif2 == NULL)
    {
        TIFFClose(tif1);
        return (2);
    }
    dirnum = 0;
    while (tiffcmp_tiffcmp(tif1, tif2))
    {
        if (!TIFFReadDirectory(tif1))
        {
            if (!TIFFReadDirectory(tif2))
            {
                break;
            }
            printf("No more directories for %s\n", TIFFFileName(tif1));
            TIFFClose(tif1);
            TIFFClose(tif2);
            return (1);
        }
        else if (!TIFFReadDirectory(tif2))
        {
            printf("No more directories for %s\n", TIFFFileName(tif2));
            TIFFClose(tif1);
            TIFFClose(tif2);
            return (1);
        }
        printf("Directory %d:\n", ++dirnum);
    }

    TIFFClose(tif1);
    TIFFClose(tif2);
    if (tiffcmp_comparefailed)
    {
        return (2);
    }
    return (tiffcmp_differences ? 1 : 0);
}
