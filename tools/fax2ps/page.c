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

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "fax2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

static const float half = 0.5f;
static const float points = 72.0f;
int fax2ps_totalPages = 0;        /* total # pages printed */
int fax2ps_headerDone = 0;        /* the document header is written */
int fax2ps_status = EXIT_SUCCESS; /* the exit status */

/*
 * Create a special PostScript font for printing FAX documents.  By taking
 * advantage of the font-cacheing mechanism, a substantial speed-up in
 * rendering time is realized.
 */
static void emitFont(FILE *fd)
{
    static const char *fontPrologue[] = {
        "/newfont 10 dict def newfont begin /FontType 3 def /FontMatrix [1",
        "0 0 1 0 0] def /FontBBox [0 0 512 1] def /Encoding 256 array def",
        "0 1 31{Encoding exch /255 put}for 120 1 255{Encoding exch /255",
        "put}for Encoding 37 /255 put Encoding 40 /255 put Encoding 41 /255",
        "put Encoding 92 /255 put /count 0 def /ls{Encoding exch count 3",
        "string cvs cvn put /count count 1 add def}def 32 1 36{ls}for",
        "38 1 39{ls}for 42 1 91{ls}for 93 1 99{ls}for /count 100",
        "def 100 1 119{ls}for /CharDict 5 dict def CharDict begin /white",
        "{dup 255 eq{pop}{1 dict begin 100 sub neg 512 exch bitshift",
        "/cw exch def cw 0 0 0 cw 1 setcachedevice end}ifelse}def /black",
        "{dup 255 eq{pop}{1 dict begin 110 sub neg 512 exch bitshift",
        "/cw exch def cw 0 0 0 cw 1 setcachedevice 0 0 moveto cw 0 rlineto",
        "0 1 rlineto cw neg 0 rlineto closepath fill end}ifelse}def /numbuild",
        "{dup 255 eq{pop}{6 0 0 0 6 1 setcachedevice 0 1 5{0 moveto",
        "dup 32 and 32 eq{1 0 rlineto 0 1 rlineto -1 0 rlineto closepath",
        "fill newpath}if 1 bitshift}for pop}ifelse}def /.notdef {}",
        "def /255 {}def end /BuildChar{exch begin dup 110 ge{Encoding",
        "exch get 3 string cvs cvi CharDict /black get}{dup 100 ge {Encoding",
        "exch get 3 string cvs cvi CharDict /white get}{Encoding exch get",
        "3 string cvs cvi CharDict /numbuild get}ifelse}ifelse exec end",
        "}def end /Bitfont newfont definefont 1 scalefont setfont",
        NULL};
    int i;
    for (i = 0; fontPrologue[i] != NULL; i++)
    {
        fprintf(fd, "%s\n", fontPrologue[i]);
    }
}

/*
 * Write the document header and prolog, once, before the first page.  The
 * bounding box is that of the first page.
 */
static void printHeader(void)
{
    time_t creation_time;

    printf("%%!PS-Adobe-3.0\n");
    printf("%%%%Creator: fax2ps\n");
#ifdef notdef
    printf("%%%%Title: %s\n", file);
#endif
    creation_time = time(0);
    printf("%%%%CreationDate: %s", ctime(&creation_time));
    printf("%%%%Origin: 0 0\n");
    printf("%%%%BoundingBox: 0 0 %d %d\n", (int)(fax2ps_pageWidth * points),
           (int)(fax2ps_pageHeight * points)); /* XXX */
    printf("%%%%Pages: (atend)\n");
    printf("%%%%EndComments\n");
    printf("%%%%BeginProlog\n");
    emitFont(stdout);
    printf("/d{bind def}def\n"); /* bind and def proc */
    printf("/m{0 exch moveto}d\n");
    printf("/s{show}d\n");
    printf("/p{showpage}d \n"); /* end page */
    printf("%%%%EndProlog\n");
    fax2ps_headerDone = 1;
}

void fax2ps_printTIF(TIFF *tif, const char *filename)
{
    uint32_t w, h;
    uint16_t unit, compression;
    float xres, yres, scale = 1.0f;
    tstrip_t s, ns;

    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h);
    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w);
    if (!TIFFGetField(tif, TIFFTAG_COMPRESSION, &compression) ||
        compression < COMPRESSION_CCITTRLE ||
        compression > COMPRESSION_CCITT_T6)
    {
        fprintf(stderr, "%s: directory %u is not a CCITT fax image, skipped\n",
                filename, (unsigned)TIFFCurrentDirectory(tif));
        fax2ps_status = EXIT_FAILURE;
        return;
    }
    if (!TIFFGetField(tif, TIFFTAG_XRESOLUTION, &xres) ||
        TIFF_FLOAT_EQ(xres, 0.0f))
    {
        TIFFWarning(TIFFFileName(tif), "No x-resolution, assuming %g dpi",
                    (double)fax2ps_defxres);
        xres = fax2ps_defxres;
    }
    if (!TIFFGetField(tif, TIFFTAG_YRESOLUTION, &yres) ||
        TIFF_FLOAT_EQ(yres, 0.0f))
    {
        TIFFWarning(TIFFFileName(tif), "No y-resolution, assuming %g lpi",
                    (double)fax2ps_defyres);
        yres = fax2ps_defyres; /* XXX */
    }
    if (TIFFGetField(tif, TIFFTAG_RESOLUTIONUNIT, &unit) &&
        unit == RESUNIT_CENTIMETER)
    {
        xres *= 2.54f;
        yres *= 2.54f;
    }
    if (TIFF_FLOAT_EQ(fax2ps_pageWidth, 0.0f))
    {
        fax2ps_pageWidth = (float)w / xres;
    }
    if (TIFF_FLOAT_EQ(fax2ps_pageHeight, 0.0f))
    {
        fax2ps_pageHeight = (float)h / yres;
    }

    if (!fax2ps_headerDone)
    {
        printHeader();
    }
    printf("%%%%Page: %d %d\n", fax2ps_totalPages + 1, fax2ps_totalPages + 1);
    printf("/$pageTop save def gsave\n");
    if (fax2ps_scaleToPage)
    {
        scale = fax2ps_pageHeight / ((float)h / yres) <
                        fax2ps_pageWidth / ((float)w / xres)
                    ? fax2ps_pageHeight / ((float)h / yres)
                    : fax2ps_pageWidth / ((float)w / xres);
    }
    printf(
        "%g %g translate\n",
        (double)(points * (fax2ps_pageWidth - scale * (float)w / xres) * half),
        (double)(points *
                 (scale * (float)h / yres +
                  (fax2ps_pageHeight - scale * (float)h / yres) * half)));
    printf("%g %g scale\n", (double)(points / xres * scale),
           (double)(-points / yres * scale));
    printf("0 setgray\n");
    TIFFSetField(tif, TIFFTAG_FAXFILLFUNC, fax2ps_printruns);
    ns = TIFFNumberOfStrips(tif);
    fax2ps_row = 0;
    for (s = 0; s < ns; s++)
    {
        if (TIFFReadEncodedStrip(tif, s, NULL, -1) < 0)
        {
            fax2ps_status = EXIT_FAILURE;
        }
    }
    printf("p\n");
    printf("grestore $pageTop restore\n");
    fax2ps_totalPages++;
}
