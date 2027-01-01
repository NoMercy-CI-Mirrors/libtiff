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
                    rgb2ycbcr_compression = COMPRESSION_NONE;
                }
                else if (streq(optarg, "packbits"))
                {
                    rgb2ycbcr_compression = COMPRESSION_PACKBITS;
                }
                else if (streq(optarg, "lzw"))
                {
                    rgb2ycbcr_compression = COMPRESSION_LZW;
                }
                else if (streq(optarg, "jpeg"))
                {
                    rgb2ycbcr_compression = COMPRESSION_JPEG;
                }
                else if (streq(optarg, "zip"))
                {
                    rgb2ycbcr_compression = COMPRESSION_ADOBE_DEFLATE;
                }
                else
                {
                    rgb2ycbcr_usage(EXIT_FAILURE);
                }
                break;
            case 'h':
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &rgb2ycbcr_horizSubSampling) ||
                    (rgb2ycbcr_horizSubSampling != 1 &&
                     rgb2ycbcr_horizSubSampling != 2 &&
                     rgb2ycbcr_horizSubSampling != 4))
                {
                    rgb2ycbcr_usage(EXIT_FAILURE);
                }
                break;
            case 'v':
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &rgb2ycbcr_vertSubSampling) ||
                    (rgb2ycbcr_vertSubSampling != 1 &&
                     rgb2ycbcr_vertSubSampling != 2 &&
                     rgb2ycbcr_vertSubSampling != 4))
                {
                    rgb2ycbcr_usage(EXIT_FAILURE);
                }
                break;
            case 'r':
                if (!TIFFToolsParseRowsPerStrip(optarg,
                                                &rgb2ycbcr_rowsperstrip))
                {
                    rgb2ycbcr_usage(EXIT_FAILURE);
                }
                break;
            case 'z': /* CCIR Rec 601-1 w/ headroom/footroom */
                rgb2ycbcr_refBlackWhite[0] = 16.0f;
                rgb2ycbcr_refBlackWhite[1] = 235.0f;
                rgb2ycbcr_refBlackWhite[2] = 128.0f;
                rgb2ycbcr_refBlackWhite[3] = 240.0f;
                rgb2ycbcr_refBlackWhite[4] = 128.0f;
                rgb2ycbcr_refBlackWhite[5] = 240.0f;
                break;
            case '?':
                rgb2ycbcr_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (argc - optind < 2)
    {
        rgb2ycbcr_usage(EXIT_FAILURE);
    }
    out = TIFFToolsOpenOutput(argv[argc - 1], "w", NULL, &outremovable);
    if (out == NULL)
    {
        return (EXIT_FAILURE);
    }
    rgb2ycbcr_setupLumaTables();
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
            if (!rgb2ycbcr_tiffcvt(in, out) || !TIFFWriteDirectory(out))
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
