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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

#define DEFAULT_MAX_MALLOC (256 * 1024 * 1024)

/* malloc size limit (in bytes)
 * disabled when set to 0 */
tmsize_t tiff2ps_maxMalloc = DEFAULT_MAX_MALLOC;

int tiff2ps_ascii85_g = FALSE;   /* use ASCII85 encoding */
int tiff2ps_level2 = FALSE;      /* generate PostScript level 2 */
int tiff2ps_level3 = FALSE;      /* generate PostScript level 3 */
int tiff2ps_generateEPSF = TRUE; /* generate Encapsulated PostScript */
double tiff2ps_maxPageHeight =
    0; /* maximum height to select from image and print per page */
double tiff2ps_maxPageWidth =
    0; /* maximum width  to select from image and print per page */
char *tiff2ps_filename = NULL;    /* input filename */
int tiff2ps_useImagemask = FALSE; /* Use imagemask instead of image operator */

/**
 * This custom malloc function enforce a maximum allocation size
 */
void *tiff2ps_limitMalloc(tmsize_t s)
{
    /* tmsize_t is signed and _TIFFmalloc() converts s to size_t. Therefore
     * check for negative s. */
    if (tiff2ps_maxMalloc && ((s > tiff2ps_maxMalloc) || (s < 0)))
    {
        fprintf(stderr,
                "MemoryLimitError: allocation of %" TIFF_SSIZE_FORMAT
                " bytes is forbidden. Limit is %" TIFF_SSIZE_FORMAT ".\n",
                s, tiff2ps_maxMalloc);
        fprintf(stderr, "                  use -M option to change limit.\n");
        return NULL;
    }
    return _TIFFmalloc(s);
}

static const char usage_info[] =
    "Convert a TIFF image to PostScript\n\n"
    "usage: tiff2ps [options] input.tif ...\n"
    "where options are:\n"
    " -1            generate PostScript Level 1 (default)\n"
    " -2            generate PostScript Level 2\n"
    " -3            generate PostScript Level 3\n"
    " -8            disable use of ASCII85 encoding with PostScript Level 2/3\n"
    " -a            convert all directories in file (default is first), Not "
    "EPS\n"
    " -b #          set the bottom margin to # inches\n"
    " -c            center image (-b and -l still add to this)\n"
    " -C name       set postscript document creator name\n"
    " -d #          set initial directory to # counting from zero\n"
    " -D            enable duplex printing (two pages per sheet of paper)\n"
    " -e            generate Encapsulated PostScript (EPS) (implies -z)\n"
    " -h #          set printed page height to # inches (no default)\n"
    " -w #          set printed page width to # inches (no default)\n"
    " -H #          split image if height is more than # inches\n"
    " -W #          split image if width is more than # inches\n"
    " -L #          overLap split images by # inches\n"
    " -i #          enable/disable (Nz/0) pixel interpolation (default: "
    "enable)\n"
    " -l #          set the left margin to # inches\n"
    " -m            use \"imagemask\" operator instead of \"image\"\n"
    " -M size       set the memory allocation limit in MiB. 0 to disable "
    "limit\n"
    " -o #          convert directory at file offset # bytes\n"
    " -O file       write PostScript to file instead of standard output\n"
    " -p            generate regular (non-encapsulated) PostScript\n"
    " -P L or P     set optional PageOrientation DSC comment to Landscape or "
    "Portrait\n"
    " -r # or auto  rotate by 90, 180, 270 degrees or auto\n"
    " -s            generate PostScript for a single image\n"
    " -t name       set postscript document title. Otherwise the filename is "
    "used\n"
    " -T            print pages for top edge binding\n"
    " -x            override resolution units as centimeters\n"
    " -y            override resolution units as inches\n"
    " -z            enable printing in the deadzone (only for PostScript Level "
    "2/3)\n";

void tiff2ps_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", usage_info);
    exit(code);
}
