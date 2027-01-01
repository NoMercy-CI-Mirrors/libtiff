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

#include "tif_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pal2rgb.h"
#include "tiff_tools.h"
#include "tiffio.h"

uint16_t pal2rgb_compression = (uint16_t)-1;
uint16_t pal2rgb_predictor = 0;
int pal2rgb_quality = 75; /* JPEG quality */
int pal2rgb_jpegcolormode = JPEGCOLORMODE_RGB;

int pal2rgb_processCompressOptions(char *opt)
{
    if (streq(opt, "none"))
    {
        pal2rgb_compression = COMPRESSION_NONE;
    }
    else if (streq(opt, "packbits"))
    {
        pal2rgb_compression = COMPRESSION_PACKBITS;
    }
    else if (strneq(opt, "jpeg", 4))
    {
        char *cp = strchr(opt, ':');

        pal2rgb_compression = COMPRESSION_JPEG;
        while (cp)
        {
            if (isdigit((int)cp[1]))
            {
                if (!TIFFToolsParseSuboptInt(cp + 1, 0, INT_MAX,
                                             &pal2rgb_quality))
                {
                    pal2rgb_usage(EXIT_FAILURE);
                }
            }
            else if (cp[1] == 'r')
            {
                pal2rgb_jpegcolormode = JPEGCOLORMODE_RAW;
            }
            else
            {
                pal2rgb_usage(EXIT_FAILURE);
            }

            cp = strchr(cp + 1, ':');
        }
    }
    else if (strneq(opt, "lzw", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &pal2rgb_predictor))
        {
            pal2rgb_usage(EXIT_FAILURE);
        }
        pal2rgb_compression = COMPRESSION_LZW;
    }
    else if (strneq(opt, "zip", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &pal2rgb_predictor))
        {
            pal2rgb_usage(EXIT_FAILURE);
        }
        pal2rgb_compression = COMPRESSION_ADOBE_DEFLATE;
    }
    else
    {
        return (0);
    }
    return (1);
}

static const char usage_info[] =
    "Convert a palette color TIFF image to a full color image\n\n"
    "usage: pal2rgb [options] input.tif output.tif\n"
    "where options are:\n"
    " -p contig	pack samples contiguously (e.g. RGBRGB...)\n"
    " -p separate	store samples separately (e.g. RRR...GGG...BBB...)\n"
    " -r #		make each strip have no more than # rows\n"
    " -C 8		assume 8-bit colormap values (instead of 16-bit)\n"
    " -C 16		assume 16-bit colormap values\n"
    "\n"
#ifdef LZW_SUPPORT
    " -c lzw[:opts]	compress output with Lempel-Ziv & Welch encoding\n"
    /* "    LZW options:\n" */
    "    #  set predictor value\n"
    "    For example, -c lzw:2 to get LZW-encoded data with horizontal "
    "differencing\n"
#endif
#ifdef ZIP_SUPPORT
    " -c zip[:opts]	compress output with deflate encoding\n"
    /* "    Deflate (ZIP) options:\n" */
    "    #  set predictor value\n"
#endif
#ifdef PACKBITS_SUPPORT
    " -c packbits	compress output with packbits encoding\n"
#endif
#if defined(LZW_SUPPORT) || defined(ZIP_SUPPORT) || defined(PACKBITS_SUPPORT)
    " -c none	use no compression algorithm on output\n"
#endif
    ;

void pal2rgb_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", usage_info);
    exit(code);
}
