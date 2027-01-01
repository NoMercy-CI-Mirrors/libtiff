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

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#include "ppm2tiff.h"
#include "tiff_tools.h"
#include "tiffio.h"

/*
 * Read an unsigned decimal header value after any white space, as
 * fscanf(" %u") does, but without its sign, and rejecting a value that
 * does not fit, which is undefined for fscanf().
 */
int ppm2tiff_ReadHeaderValue(FILE *in, unsigned int *value)
{
    unsigned long long v = 0;
    int digits = 0;
    int c;

    do
    {
        c = fgetc(in);
    } while (c != EOF && isspace(c));
    while (c != EOF && isdigit(c))
    {
        v = v * 10 + (unsigned long long)(c - '0');
        if (v > UINT_MAX)
        {
            return 0;
        }
        digits++;
        c = fgetc(in);
    }
    if (c != EOF)
    {
        ungetc(c, in);
    }
    if (digits == 0)
    {
        return 0;
    }
    *value = (unsigned int)v;
    return 1;
}

void ppm2tiff_BadPPM(const char *file)
{
    fprintf(stderr, "%s: Not a PPM file.\n", file);
    exit(EXIT_FAILURE);
}

tmsize_t ppm2tiff_multiply_ms(tmsize_t m1, tmsize_t m2)
{
    if (m1 == 0 || m2 > TIFF_TMSIZE_T_MAX / m1)
    {
        return 0;
    }
    return m1 * m2;
}
