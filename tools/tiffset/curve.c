/******************************************************************************
 * Project:  libtiff tools
 * Purpose:  Mainline for setting metadata in existing TIFF files.
 * Author:   Frank Warmerdam, warmerdam@pobox.com
 *
 ******************************************************************************
 * Copyright (c) 2000, Frank Warmerdam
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
 ******************************************************************************
 */

#include "tif_config.h"

#include <stdio.h>

#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffset.h"

/*
 * Set TransferFunction or ColorMap, which TIFFSetField() takes as one or three
 * curves of 2**BitsPerSample values each.  @p args holds the count and then
 * the values, and @p nargs is the number of arguments it holds before the
 * file name.  ColorMap takes three curves, red, green and blue.
 * TransferFunction takes three curves when there is more than one colour
 * sample, as libtiff reads them, or else one; one curve given for three
 * applies to all of them.  On success, store the number of arguments used in
 * @p used and return 1; otherwise report it and return 0.
 */
int tiffset_SetCurveField(TIFF *tiff, const TIFFField *fip, char *const *args,
                          int nargs, int *used)
{
    const char *name = TIFFFieldName(fip);
    const int transfer = TIFFFieldTag(fip) == TIFFTAG_TRANSFERFUNCTION;
    uint16_t bps = 0;
    uint32_t n;
    uint32_t curves = 3;
    uint32_t count;
    uint32_t i;
    tmsize_t size;
    uint16_t *values;
    size_t step;
    int ret;

    if (!TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bps) || bps > 16)
    {
        fprintf(stderr, "%s needs BitsPerSample of 16 or less\n", name);
        return 0;
    }
    n = 1U << bps;
    if (transfer)
    {
        uint16_t spp = 1;
        uint16_t extra = 0;
        const uint16_t *extra_types = NULL;
        if (!TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &spp) ||
            !TIFFGetFieldDefaulted(tiff, TIFFTAG_EXTRASAMPLES, &extra,
                                   &extra_types))
        {
            fprintf(stderr, "Failed to set %s\n", name);
            return 0;
        }
        /* The rule of setTransferFunction() in libtiff. */
        curves = spp - extra > 1 ? 3 : 1;
    }

    if (!TIFFToolsParseUInt32(args[0], NULL, 0, 3U << 16, &count))
    {
        fprintf(stderr, "Invalid count %s for %s tag\n", args[0], name);
        return 0;
    }
    if (count != curves * n && !(transfer && count == n))
    {
        if (transfer && curves > 1)
        {
            fprintf(stderr,
                    "Expected %" PRIu32 " or %" PRIu32
                    " values for %s tag, got %" PRIu32 "\n",
                    curves * n, n, name, count);
        }
        else
        {
            fprintf(stderr,
                    "Expected %" PRIu32 " values for %s tag, got %" PRIu32 "\n",
                    curves * n, name, count);
        }
        return 0;
    }
    /* The values come before the file name. */
    if (count > (uint32_t)(nargs - 1))
    {
        fprintf(stderr,
                "Number of tag values is not enough. "
                "Expected %" PRIu32 " values for %s tag, got %d\n",
                count, name, nargs - 1);
        return 0;
    }

    size = _TIFFMultiplySSize(NULL, (tmsize_t)count, (tmsize_t)sizeof(*values),
                              "curve size");
    values = size ? (uint16_t *)tiffset_limitMalloc(size) : NULL;
    if (values == NULL)
    {
        fprintf(stderr, "No space for %s tag\n", name);
        return 0;
    }
    for (i = 0; i < count; i++)
    {
        TagValue v;
        if (!tiffset_ParseTagValue(args[1 + i], fip, &v))
        {
            _TIFFfree(values);
            return 0;
        }
        values[i] = (uint16_t)v.u;
    }

    /* Each curve, or the one curve for all. */
    step = count == n ? 0 : n;
    ret = TIFFSetField(tiff, TIFFFieldTag(fip), values, values + step,
                       values + 2 * step);
    _TIFFfree(values);
    if (ret != 1)
    {
        fprintf(stderr, "Failed to set %s\n", name);
        return 0;
    }
    *used = 1 + (int)count;
    return 1;
}
