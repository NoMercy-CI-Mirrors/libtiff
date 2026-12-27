/*
 * Apply median cut on an image.
 *
 * tiffmedian [-c n] [-f] input output
 *     -C n		- set colortable size.  Default is 256.
 *     -f		- use Floyd-Steinberg dithering.
 *     -c lzw		- compress output with LZW
 *     -c none		- use no compression on output
 *     -c packbits	- use packbits compression on output
 *     -r n		- create output with n rows/strip of data
 * (by default the compression scheme and rows/strip are taken
 *  from the input file)
 *
 * Notes:
 *
 * [1] Floyd-Steinberg dither:
 *  I should point out that the actual fractions we used were, assuming
 *  you are at X, moving left to right:
 *
 *		    X     7/16
 *	     3/16   5/16  1/16
 *
 *  Note that the error goes to four neighbors, not three.  I think this
 *  will probably do better (at least for black and white) than the
 *  3/8-3/8-1/4 distribution, at the cost of greater processing.  I have
 *  seen the 3/8-3/8-1/4 distribution described as "our" algorithm before,
 *  but I have no idea who the credit really belongs to.

 *  Also, I should add that if you do zig-zag scanning (see my immediately
 *  previous message), it is sufficient (but not quite as good) to send
 *  half the error one pixel ahead (e.g. to the right on lines you scan
 *  left to right), and half one pixel straight down.  Again, this is for
 *  black and white;  I've not tried it with color.
 *  --
 *					    Lou Steinberg
 *
 * [2] Color Image Quantization for Frame Buffer Display, Paul Heckbert,
 *	Siggraph '82 proceedings, pp. 297-307
 */

#include "libport.h"
#include "tif_config.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffmedian.h"

#define streq(a, b) (strcmp(a, b) == 0)
#define strneq(a, b, n) (strncmp(a, b, n) == 0)

int tiffmedian_num_colors;
TIFF *tiffmedian_in, *tiffmedian_out;
uint32_t tiffmedian_rowsperstrip = (uint32_t)-1;
uint16_t tiffmedian_compression = (uint16_t)-1;
uint16_t tiffmedian_bitspersample = 1;
uint16_t tiffmedian_samplesperpixel;
uint32_t tiffmedian_imagewidth;
uint32_t tiffmedian_imagelength;
uint16_t tiffmedian_predictor = 0;

int tiffmedian_processCompressOptions(char *opt)
{
    if (streq(opt, "none"))
    {
        tiffmedian_compression = COMPRESSION_NONE;
    }
    else if (streq(opt, "packbits"))
    {
        tiffmedian_compression = COMPRESSION_PACKBITS;
    }
    else if (strneq(opt, "lzw", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffmedian_predictor))
        {
            tiffmedian_usage(EXIT_FAILURE);
        }
        tiffmedian_compression = COMPRESSION_LZW;
    }
    else if (strneq(opt, "zip", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffmedian_predictor))
        {
            tiffmedian_usage(EXIT_FAILURE);
        }
        tiffmedian_compression = COMPRESSION_ADOBE_DEFLATE;
    }
    else
    {
        return (0);
    }
    return (1);
}

static const char usage_info[] =
    "Apply the median cut algorithm to an RGB TIFF file\n\n"
    "usage: tiffmedian [options] input.tif output.tif\n"
    "where options are:\n"
    " -r #  make each strip have no more than # rows\n"
    " -C #  create a colormap with # entries\n"
    " -f    use Floyd-Steinberg dithering\n"
    "\n"
#ifdef LZW_SUPPORT
    " -c lzw[:opts] compress output with Lempel-Ziv & Welch encoding\n"
    /* "    LZW options:" */
    "    #  set predictor value\n"
    "    For example, -c lzw:2 to get LZW-encoded data with horizontal "
    "differencing\n"
#endif
#ifdef ZIP_SUPPORT
    " -c zip[:opts] compress output with deflate encoding\n"
    /* "    Deflate (ZIP) options:" */
    "    #  set predictor value\n"
#endif
#ifdef PACKBITS_SUPPORT
    " -c packbits   compress output with packbits encoding\n"
#endif
#if defined(LZW_SUPPORT) || defined(ZIP_SUPPORT) || defined(PACKBITS_SUPPORT)
    " -c none       use no compression algorithm on output\n"
#endif
    "\n";

void tiffmedian_usage(int code)
{
    FILE *local_out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(local_out, "%s\n\n", TIFFGetVersion());
    fprintf(local_out, "%s", usage_info);
    exit(code);
}
