/*
 * Copyright (c) 1994-1997 Sam Leffler
 * Copyright (c) 1994-1997 Silicon Graphics, Inc.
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

#include "thumbnail.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

#define streq(a, b) (strcmp(a, b) == 0)

#if !HAVE_DECL_OPTARG
extern char *optarg;
extern int optind;
#endif

int main(int argc, char *argv[])
{
    TIFF *in;
    TIFF *out;
    int outremovable;
    int c;
    long v;

    while ((c = getopt(argc, argv, "w:h:c:")) != -1)
    {
        switch (c)
        {
            case 'w':
                v = strtol(optarg, NULL, 0);
                if (v <= 0)
                {
                    thumbnail_usage(EXIT_FAILURE);
                }
                thumbnail_tnw = (uint32_t)v;
                break;
            case 'h':
                v = strtol(optarg, NULL, 0);
                if (v <= 0)
                {
                    thumbnail_usage(EXIT_FAILURE);
                }
                thumbnail_tnh = (uint32_t)v;
                break;
            case 'c':
                if (streq(optarg, "exp50"))
                {
                    thumbnail_contrast = EXP50;
                }
                else if (streq(optarg, "exp60"))
                {
                    thumbnail_contrast = EXP60;
                }
                else if (streq(optarg, "exp70"))
                {
                    thumbnail_contrast = EXP70;
                }
                else if (streq(optarg, "exp80"))
                {
                    thumbnail_contrast = EXP80;
                }
                else if (streq(optarg, "exp90"))
                {
                    thumbnail_contrast = EXP90;
                }
                else if (streq(optarg, "exp"))
                {
                    thumbnail_contrast = EXP;
                }
                else if (streq(optarg, "linear"))
                {
                    thumbnail_contrast = LINEAR;
                }
                else
                {
                    thumbnail_usage(EXIT_FAILURE);
                }
                break;
            default:
                thumbnail_usage(EXIT_FAILURE);
        }
    }
    if (argc - optind != 2)
    {
        thumbnail_usage(EXIT_FAILURE);
    }

    uint32_t thumbsize = _TIFFMultiply32(NULL, thumbnail_tnw, thumbnail_tnh,
                                         "allocating thumbnail buffer");
    if (thumbsize == 0)
    {
        /* _TIFFMultiply32() has reported the overflow. */
        return EXIT_FAILURE;
    }

    in = TIFFOpen(argv[optind], "r");
    if (in == NULL)
    {
        return EXIT_FAILURE;
    }
    out = TIFFToolsOpenOutput(argv[optind + 1], "w", NULL, &outremovable);
    if (out == NULL)
    {
        TIFFClose(in);
        return EXIT_FAILURE;
    }

    thumbnail_thumbnail = (uint8_t *)_TIFFmalloc(thumbsize);
    if (!thumbnail_thumbnail)
    {
        TIFFError(TIFFFileName(in),
                  "Can't allocate space for thumbnail buffer.");
        TIFFClose(in);
        TIFFClose(out);
        if (outremovable)
        {
            (void)remove(argv[optind + 1]);
        }
        return EXIT_FAILURE;
    }

    if (in != NULL)
    {
        thumbnail_initScale();
        do
        {
            if (!thumbnail_generateThumbnail(in, out))
            {
                goto bad;
            }
            if (!thumbnail_cpIFD(in, out) || !TIFFWriteDirectory(out))
            {
                goto bad;
            }
        } while (TIFFReadDirectory(in));
        TIFFClose(in);
    }
    TIFFClose(out);
    _TIFFfree(thumbnail_thumbnail);
    return EXIT_SUCCESS;
bad:
    TIFFClose(in);
    TIFFClose(out);
    if (outremovable)
    {
        (void)remove(argv[optind + 1]);
    }
    _TIFFfree(thumbnail_thumbnail);
    return EXIT_FAILURE;
}
