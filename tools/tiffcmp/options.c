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

#include <stdio.h>
#include <stdlib.h>

#include "tiffcmp.h"
#include "tiffio.h"

int tiffcmp_stopondiff = 1;
int tiffcmp_stoponfirsttag = 1;
uint16_t tiffcmp_bitspersample = 1;
uint16_t tiffcmp_samplesperpixel = 1;
uint16_t tiffcmp_sampleformat = SAMPLEFORMAT_UINT;
uint32_t tiffcmp_imagewidth;
uint32_t tiffcmp_imagelength;

static const char usage_info[] =
    "Compare the tags and data in two TIFF files\n\n"
    "usage: tiffcmp [options] file1 file2\n"
    "where options are:\n"
    " -l		list each byte of image data that differs between the "
    "files\n"
    " -z #		list specified number of bytes that differs between "
    "the files\n"
    " -t		list every difference in the directory tags, and "
    "compare the "
    "image data even when tags differ\n";

void tiffcmp_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", usage_info);
    exit(code);
}
