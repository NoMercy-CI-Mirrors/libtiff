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

#include "rgb2ycbcr.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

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

    while ((c = getopt(argc, argv, "c:h:r:v:z")) != -1)
    {
        switch (c)
        {
            case 'c':
                if (streq(optarg, "none"))
                {
                    compression = COMPRESSION_NONE;
                }
                else if (streq(optarg, "packbits"))
                {
                    compression = COMPRESSION_PACKBITS;
                }
                else if (streq(optarg, "lzw"))
                {
                    compression = COMPRESSION_LZW;
                }
                else if (streq(optarg, "jpeg"))
                {
                    compression = COMPRESSION_JPEG;
                }
                else if (streq(optarg, "zip"))
                {
                    compression = COMPRESSION_ADOBE_DEFLATE;
                }
                else
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'h':
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &horizSubSampling) ||
                    (horizSubSampling != 1 && horizSubSampling != 2 &&
                     horizSubSampling != 4))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'v':
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &vertSubSampling) ||
                    (vertSubSampling != 1 && vertSubSampling != 2 &&
                     vertSubSampling != 4))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'r':
                if (!TIFFToolsParseRowsPerStrip(optarg, &rowsperstrip))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'z': /* CCIR Rec 601-1 w/ headroom/footroom */
                refBlackWhite[0] = 16.0f;
                refBlackWhite[1] = 235.0f;
                refBlackWhite[2] = 128.0f;
                refBlackWhite[3] = 240.0f;
                refBlackWhite[4] = 128.0f;
                refBlackWhite[5] = 240.0f;
                break;
            case '?':
                usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (argc - optind < 2)
    {
        usage(EXIT_FAILURE);
    }
    out = TIFFToolsOpenOutput(argv[argc - 1], "w", NULL, &outremovable);
    if (out == NULL)
    {
        return (EXIT_FAILURE);
    }
    setupLumaTables();
    for (; optind < argc - 1; optind++)
    {
        in = TIFFOpen(argv[optind], "r");
        if (in == NULL)
        {
            /* TIFFOpen() has reported the error. */
            TIFFClose(out);
            if (outremovable)
            {
                (void)remove(argv[argc - 1]);
            }
            return (EXIT_FAILURE);
        }
        do
        {
            if (!tiffcvt(in, out) || !TIFFWriteDirectory(out))
            {
                TIFFClose(out);
                TIFFClose(in);
                if (outremovable)
                {
                    (void)remove(argv[argc - 1]);
                }
                return (EXIT_FAILURE);
            }
        } while (TIFFReadDirectory(in));
        TIFFClose(in);
    }
    TIFFClose(out);
    return (EXIT_SUCCESS);
}
