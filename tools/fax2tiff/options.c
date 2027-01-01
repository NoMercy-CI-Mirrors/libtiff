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

#include "libport.h"
#include "tif_config.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "fax2tiff.h"
#include "tiff_tools.h"
#include "tiffiop.h"

uint32_t fax2tiff_xsize = 1728;
int fax2tiff_verbose;
int fax2tiff_stretch;
int fax2tiff_compression_in;

static const char usage_info[] =
    "Create a TIFF Class F fax file from raw fax data\n\n"
    "usage: fax2tiff [options] input.raw...\n"
    "where options are:\n"
    " -3		input data is G3-encoded		[default]\n"
    " -4		input data is G4-encoded\n"
    " -U		input data is uncompressed (G3 or G4)\n"
    " -1		input data is 1D-encoded (G3 only)	[default]\n"
    " -2		input data is 2D-encoded (G3 only)\n"
    " -P		input is not EOL-aligned (G3 only)	[default]\n"
    " -A		input is EOL-aligned (G3 only)\n"
    " -M		input data has MSB2LSB bit order\n"
    " -L		input data has LSB2MSB bit order	[default]\n"
    " -B		input data has min 0 means black\n"
    " -b		input data has min 0 means black (same as -B)\n"
    " -W		input data has min 0 means white	[default]\n"
    " -w		input data has min 0 means white (same as -W)\n"
    " -R #		input data has # resolution (lines/inch) [default is "
    "196]\n"
    " -X #		input data has # width			[default is "
    "1728]\n"
    "\n"
    " -o out.tif	write output to out.tif\n"
#ifdef CCITT_SUPPORT
    " -7		generate G3-encoded output		[default]\n"
    " -8		generate G4-encoded output\n"
    " -u		generate uncompressed output (G3 or G4)\n"
    " -5		generate 1D-encoded output (G3 only)\n"
    " -6		generate 2D-encoded output (G3 only)	[default]\n"
    " -p		generate not EOL-aligned output (G3 only)\n"
    " -a		generate EOL-aligned output (G3 only)	[default]\n"
#endif
    " -c		generate \"classic\" TIFF format\n"
    " -f		generate TIFF Class F (TIFF/F) format	[default]\n"
    " -m		output fill order is MSB2LSB\n"
    " -l		output fill order is LSB2MSB		[default]\n"
    " -r #		make each strip have no more than # rows\n"
    " -s		stretch image by duplicating scanlines\n"
    " -v		print information about conversion work\n"
#ifdef LZW_SUPPORT
    " -z		generate LZW compressed output\n"
#endif
    ;

void fax2tiff_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", usage_info);
    exit(code);
}
