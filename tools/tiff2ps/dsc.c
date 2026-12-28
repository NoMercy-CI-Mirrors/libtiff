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

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiff2ps_PSduplex = FALSE;       /* enable duplex printing */
int tiff2ps_PStumble = FALSE;       /* enable top edge binding */
int tiff2ps_PSavoiddeadzone = TRUE; /* enable avoiding printer deadzone */
char *tiff2ps_title = NULL;         /* optional document title string */
char *tiff2ps_creator = NULL;       /* optional document creator string */

static const char DuplexPreamble[] = "\
%%BeginFeature: *Duplex True\n\
systemdict begin\n\
  /languagelevel where { pop languagelevel } { 1 } ifelse\n\
  2 ge { 1 dict dup /Duplex true put setpagedevice }\n\
  { statusdict /setduplex known { statusdict begin setduplex true end } if\n\
  } ifelse\n\
end\n\
%%EndFeature\n\
";

static const char TumblePreamble[] = "\
%%BeginFeature: *Tumble True\n\
systemdict begin\n\
  /languagelevel where { pop languagelevel } { 1 } ifelse\n\
  2 ge { 1 dict dup /Tumble true put setpagedevice }\n\
  { statusdict /settumble known { statusdict begin true settumble end } if\n\
  } ifelse\n\
end\n\
%%EndFeature\n\
";

static const char AvoidDeadZonePreamble[] = "\
gsave newpath clippath pathbbox grestore\n\
  4 2 roll 2 copy translate\n\
  exch 3 1 roll sub 3 1 roll sub exch\n\
  currentpagedevice /PageSize get aload pop\n\
  exch 3 1 roll div 3 1 roll div abs exch abs\n\
  2 copy gt { exch } if pop\n\
  dup 1 lt { dup scale } { pop } ifelse\n\
";

/* Keep a DSC header text byte?  Control characters other than TAB would
 * end or corrupt the comment line (DSC 3.0 limits raw text to printable
 * characters); anything else, 8-bit bytes included, is passed through. */
int tiff2ps_PSDSCTextByteKept(unsigned char c)
{
    return c == '\t' || !(c < 0x20 || c == 0x7f);
}

/* Copy the kept bytes of @p value to @p out, at most @p avail of them,
 * never splitting a UTF-8 character or an escape.  When @p quoted, the
 * string delimiters and backslash are escaped.  Returns the length, and
 * sets *has8bit when a byte of 0x80 or above was copied. */
size_t tiff2ps_PSFormatDSCText(char *out, size_t avail, const char *value,
                               int quoted, int *has8bit)
{
    size_t len = 0;
    *has8bit = 0;
    while (*value != '\0')
    {
        unsigned char c = (unsigned char)*value;
        size_t seq = 1; /* bytes copied as one unit */
        size_t need;
        if (!tiff2ps_PSDSCTextByteKept(c))
        {
            value++;
            continue;
        }
        if (c >= 0xc0)
        {
            /* A UTF-8 lead byte keeps its continuation bytes with it,
             * so that truncation cannot split a character; a lead
             * without them is copied on its own. */
            size_t cont = c >= 0xf0 ? 3 : (c >= 0xe0 ? 2 : 1);
            size_t i;
            for (i = 1; i <= cont; i++)
            {
                unsigned char cc = (unsigned char)value[i];
                if (cc < 0x80 || cc > 0xbf)
                {
                    break;
                }
            }
            if (i == cont + 1)
            {
                seq = cont + 1;
            }
        }
        need = (quoted && (c == '(' || c == ')' || c == '\\')) ? 2 : seq;
        if (len + need > avail)
        {
            break;
        }
        if (need > seq)
        {
            out[len++] = '\\';
        }
        for (size_t i = 0; i < seq; i++)
        {
            if ((unsigned char)value[i] >= 0x80)
            {
                *has8bit = 1;
            }
            out[len++] = value[i];
        }
        value += seq;
    }
    return len;
}

/* Write "%%<keyword>: <value>\n" with control characters other than TAB
 * dropped from the value, capped at the DSC limit of 255 characters.
 * Text that is empty, starts with "(" or starts or ends with a blank
 * would not read back as written, so it is written as a parenthesised
 * DSC string instead, with the delimiters and backslash escaped.
 * Returns 1 when a byte of 0x80 or above was written. */
static int PSPutDSCTextLine(FILE *fd, const char *keyword, const char *value)
{
    char text[256];
    /* Room left after "%%<keyword>: "; keywords are short literals. */
    const size_t avail = 255 - (strlen(keyword) + 4);
    int has8bit;
    int quoted;
    size_t len = tiff2ps_PSFormatDSCText(text, avail, value, 0, &has8bit);

    quoted = len == 0 || text[0] == '(' || text[0] == ' ' || text[0] == '\t' ||
             text[len - 1] == ' ' || text[len - 1] == '\t';
    if (quoted)
    {
        len = tiff2ps_PSFormatDSCText(text, avail - 2, value, 1, &has8bit);
    }
    fprintf(fd, "%%%%%s: %s", keyword, quoted ? "(" : "");
    fwrite(text, 1, len, fd);
    fputs(quoted ? ")\n" : "\n", fd);
    return has8bit;
}

void tiff2ps_PSHead(FILE *fd, double pagewidth, double pageheight, double xoff,
                    double yoff)
{
    time_t t;
    int text_has_8bit;
    const char *creator_text = tiff2ps_creator ? tiff2ps_creator : "tiff2ps";
    const char *title_text = tiff2ps_title ? tiff2ps_title : tiff2ps_filename;

    t = time(0);
    fprintf(fd, "%%!PS-Adobe-3.0%s\n", tiff2ps_generateEPSF ? " EPSF-3.0" : "");
    text_has_8bit = PSPutDSCTextLine(fd, "Creator", creator_text);
    text_has_8bit |= PSPutDSCTextLine(fd, "Title", title_text);
    fprintf(fd, "%%%%CreationDate: %s", ctime(&t));
    fprintf(fd, "%%%%DocumentData: %s\n",
            text_has_8bit ? "Clean8Bit" : "Clean7Bit");
    /* NB: should use PageBoundingBox for each page instead of BoundingBox *
     * PageBoundingBox DSC added in PSPageSize function, R Nolde 09-01-2010
     */
    fprintf(fd, "%%%%Origin: %" PRId32 " %" PRId32 "\n", (int32_t)xoff,
            (int32_t)yoff);
    fprintf(fd, "%%%%BoundingBox: 0 0 %" PRId32 " %" PRId32 "\n",
            (int32_t)ceil(pagewidth), (int32_t)ceil(pageheight));

    fprintf(fd, "%%%%LanguageLevel: %d\n",
            (tiff2ps_level3 ? 3 : (tiff2ps_level2 ? 2 : 1)));
    if (tiff2ps_generateEPSF == TRUE)
    {
        fprintf(fd, "%%%%Pages: 1 1\n");
    }
    else
    {
        fprintf(fd, "%%%%Pages: (atend)\n");
    }
    fprintf(fd, "%%%%EndComments\n");
    if (tiff2ps_generateEPSF == FALSE)
    {
        fprintf(fd, "%%%%BeginSetup\n");
        if (tiff2ps_PSduplex)
        {
            fprintf(fd, "%s", DuplexPreamble);
        }
        if (tiff2ps_PStumble)
        {
            fprintf(fd, "%s", TumblePreamble);
        }
        if (tiff2ps_PSavoiddeadzone && (tiff2ps_level2 || tiff2ps_level3))
        {
            fprintf(fd, "%s", AvoidDeadZonePreamble);
        }
        fprintf(fd, "%%%%EndSetup\n");
    }
}

void tiff2ps_PSTail(FILE *fd, int npages)
{
    fprintf(fd, "%%%%Trailer\n");
    if (tiff2ps_generateEPSF == FALSE)
    {
        fprintf(fd, "%%%%Pages: %d\n", npages);
    }
    fprintf(fd, "%%%%EOF\n");
}
