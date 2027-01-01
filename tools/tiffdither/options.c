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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiff_tools.h"
#include "tiffdither.h"
#include "tiffio.h"

#define strneq(a, b, n) (strncmp(a, b, n) == 0)

uint16_t tiffdither_compression = COMPRESSION_PACKBITS;
uint16_t tiffdither_predictor = 0;
uint32_t tiffdither_group3options = 0;

void tiffdither_processG3Options(char *cp)
{
    cp = strchr(cp, ':');
    if (cp)
    {
        do
        {
            cp++;
            if (strneq(cp, "1d", 2))
            {
                tiffdither_group3options &= ~(uint32_t)GROUP3OPT_2DENCODING;
            }
            else if (strneq(cp, "2d", 2))
            {
                tiffdither_group3options |= GROUP3OPT_2DENCODING;
            }
            else if (strneq(cp, "fill", 4))
            {
                tiffdither_group3options |= GROUP3OPT_FILLBITS;
            }
            else
            {
                tiffdither_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
}

int tiffdither_processCompressOptions(char *opt)
{
    if (streq(opt, "none"))
    {
        tiffdither_compression = COMPRESSION_NONE;
    }
    else if (streq(opt, "packbits"))
    {
        tiffdither_compression = COMPRESSION_PACKBITS;
    }
    else if (strneq(opt, "g3", 2))
    {
        tiffdither_processG3Options(opt);
        tiffdither_compression = COMPRESSION_CCITTFAX3;
    }
    else if (streq(opt, "g4"))
    {
        tiffdither_compression = COMPRESSION_CCITTFAX4;
    }
    else if (strneq(opt, "lzw", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffdither_predictor))
        {
            tiffdither_usage(EXIT_FAILURE);
        }
        tiffdither_compression = COMPRESSION_LZW;
    }
    else if (strneq(opt, "zip", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffdither_predictor))
        {
            tiffdither_usage(EXIT_FAILURE);
        }
        tiffdither_compression = COMPRESSION_ADOBE_DEFLATE;
    }
    else
    {
        return (0);
    }
    return (1);
}

static const char usage_info[] =
    "Convert a greyscale image to bilevel using dithering\n\n"
    "usage: tiffdither [options] input.tif output.tif\n"
    "where options are:\n"
    " -r #      make each strip have no more than # rows\n"
    " -t #      set the threshold value for dithering (default 128)\n"
    " -f lsb2msb    force lsb-to-msb FillOrder for output\n"
    " -f msb2lsb    force msb-to-lsb FillOrder for output\n"
    "\n"
#ifdef LZW_SUPPORT
    " -c lzw[:opts] compress output with Lempel-Ziv & Welch encoding\n"
    "    #          set predictor value\n"
    "    For example, -c lzw:2 for LZW-encoded data with horizontal "
    "differencing\n"
#endif
#ifdef ZIP_SUPPORT
    " -c zip[:opts] compress output with deflate encoding\n"
    "    #          set predictor value\n"
#endif
#ifdef PACKBITS_SUPPORT
    " -c packbits   compress output with packbits encoding\n"
#endif
#ifdef CCITT_SUPPORT
    " -c g3[:opts]  compress output with CCITT Group 3 encoding\n"
    "    Group 3 options:\n"
    "    1d         use default CCITT Group 3 1D-encoding\n"
    "    2d         use optional CCITT Group 3 2D-encoding\n"
    "    fill       byte-align EOL codes\n"
    "    For example, -c g3:2d:fill for G3-2D-encoded data with byte-aligned "
    "EOLs\n"
    " -c g4         compress output with CCITT Group 4 encoding\n"
#endif
#if defined(LZW_SUPPORT) || defined(ZIP_SUPPORT) ||                            \
    defined(PACKBITS_SUPPORT) || defined(CCITT_SUPPORT)
    " -c none       use no compression algorithm on output\n"
#endif
    "\n";

void tiffdither_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", usage_info);
    exit(code);
}
