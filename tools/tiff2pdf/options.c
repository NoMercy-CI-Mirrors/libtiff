/*
 *
 * tiff2pdf - converts a TIFF image to a PDF document
 *
 * Copyright (c) 2003 Ross Finlayson
 *
 * Permission to use, copy, modify, distribute, and sell this software and
 * its documentation for any purpose is hereby granted without fee, provided
 * that (i) the above copyright notices and this permission notice appear in
 * all copies of the software and related documentation, and (ii) the name of
 * Ross Finlayson may not be used in any advertising or
 * publicity relating to the software without the specific, prior written
 * permission of Ross Finlayson.
 *
 * THE SOFTWARE IS PROVIDED "AS-IS" AND WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS, IMPLIED OR OTHERWISE, INCLUDING WITHOUT LIMITATION, ANY
 * WARRANTY OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 *
 * IN NO EVENT SHALL ROSS FINLAYSON BE LIABLE FOR
 * ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL DAMAGES OF ANY KIND,
 * OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
 * WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND ON ANY THEORY OF
 * LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
 * OF THIS SOFTWARE.
 */

/* Before any system header, as they can select 64-bit file offsets. */
#include "libport.h"
#include "tif_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiff2pdf.h"
#include "tiffio.h"

void t2p_usage_info(int code)
{
    static const char lines[] =
        "Convert a TIFF image to a PDF document\n\n"
        "usage:  tiff2pdf [options] input.tiff\n"
        "where options are:\n"
        " -o: output to file name\n"
#ifdef JPEG_SUPPORT
        " -j: compress with JPEG\n"
#endif
#ifdef ZIP_SUPPORT
        " -z: compress with Zip/Deflate\n"
#endif
#if defined(JPEG_SUPPORT) || defined(ZIP_SUPPORT)
        " -q: compression quality\n"
        " -n: no compressed data passthrough\n"
        " -d: do not compress (decompress) - except monochrome to CCITT Group "
        "4\n"
#endif
        " -i: invert colors\n"
        " -u: set distance unit, 'i' for inch, 'm' for centimeter\n"
        " -x: set x resolution default in dots per unit\n"
        " -y: set y resolution default in dots per unit\n"
        " -w: width in units\n"
        " -l: length in units\n"
        " -r: 'd' for resolution default, 'o' for resolution override\n"
        " -p: paper size, eg \"letter\", \"legal\", \"A4\"\n"
        " -F: make the tiff fill the PDF page\n"
        " -f: set PDF \"Fit Window\" user preference\n"
        " -e: date, overrides image or current date/time default, "
        "YYYYMMDDHHMMSS\n"
        " -c: sets document creator, overrides image software default\n"
        " -a: sets document author, overrides image artist default\n"
        " -t: sets document title, overrides image document name default\n"
        " -s: sets document subject, overrides image image description "
        "default\n"
        " -k: sets document keywords\n"
        " -b: set PDF \"Interpolate\" user preference\n"
        " -m: set memory allocation limit (in MiB). set to 0 to disable limit\n"
        " -h: usage\n";
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", lines);
}

int tiff2pdf_match_paper_size(float *width, float *length, char *papersize)
{

    size_t i, len;
    const char *sizes[] = {
        "LETTER", "A4",      "LEGAL",   "EXECUTIVE", "LETTER",    "LEGAL",
        "LEDGER", "TABLOID", "A",       "B",         "C",         "D",
        "E",      "F",       "G",       "H",         "J",         "K",
        "A10",    "A9",      "A8",      "A7",        "A6",        "A5",
        "A4",     "A3",      "A2",      "A1",        "A0",        "2A0",
        "4A0",    "2A",      "4A",      "B10",       "B9",        "B8",
        "B7",     "B6",      "B5",      "B4",        "B3",        "B2",
        "B1",     "B0",      "JISB10",  "JISB9",     "JISB8",     "JISB7",
        "JISB6",  "JISB5",   "JISB4",   "JISB3",     "JISB2",     "JISB1",
        "JISB0",  "C10",     "C9",      "C8",        "C7",        "C6",
        "C5",     "C4",      "C3",      "C2",        "C1",        "C0",
        "RA2",    "RA1",     "RA0",     "SRA4",      "SRA3",      "SRA2",
        "SRA1",   "SRA0",    "A3EXTRA", "A4EXTRA",   "STATEMENT", "FOLIO",
        "QUARTO", NULL};
    const int widths[] = {
        612,  595,  612,  522,  612,  612,  792,  792,  612,  792, 1224, 1584,
        2448, 2016, 792,  2016, 2448, 2880, 74,   105,  147,  210, 298,  420,
        595,  842,  1191, 1684, 2384, 3370, 4768, 3370, 4768, 88,  125,  176,
        249,  354,  499,  709,  1001, 1417, 2004, 2835, 91,   128, 181,  258,
        363,  516,  729,  1032, 1460, 2064, 2920, 79,   113,  162, 230,  323,
        459,  649,  918,  1298, 1298, 2599, 1219, 1729, 2438, 638, 907,  1276,
        1814, 2551, 914,  667,  396,  612,  609,  0};
    const int lengths[] = {
        792,  842,  1008, 756,  792,  1008,  1224,  1224,  792,  1224,
        1584, 2448, 3168, 2880, 6480, 10296, 12672, 10296, 105,  147,
        210,  298,  420,  595,  842,  1191,  1684,  2384,  3370, 4768,
        6741, 4768, 6741, 125,  176,  249,   354,   499,   709,  1001,
        1417, 2004, 2835, 4008, 128,  181,   258,   363,   516,  729,
        1032, 1460, 2064, 2920, 4127, 113,   162,   230,   323,  459,
        649,  918,  1298, 1837, 1837, 3677,  1729,  2438,  3458, 907,
        1276, 1814, 2551, 3628, 1262, 914,   612,   936,   780,  0};

    len = strlen(papersize);
    for (i = 0; i < len; i++)
    {
        papersize[i] = (char)toupper((int)papersize[i]);
    }
    for (i = 0; sizes[i] != NULL; i++)
    {
        if (strcmp((const char *)papersize, sizes[i]) == 0)
        {
            *width = (float)widths[i];
            *length = (float)lengths[i];
            return (1);
        }
    }

    return (0);
}
