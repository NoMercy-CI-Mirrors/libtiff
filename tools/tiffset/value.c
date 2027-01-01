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
#include <string.h>

#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffset.h"

/*
 * Parse @p str as a value of the data type of @p fip, within the range of
 * that type, or report it and return 0.  UNDEFINED values are bytes.  ASCII
 * values, which are set as text, are not parsed.
 */
int tiffset_ParseTagValue(const char *str, const TIFFField *fip, TagValue *v)
{
    int ok;

    memset(v, 0, sizeof(*v));
    switch (TIFFFieldDataType(fip))
    {
        case TIFF_BYTE:
        case TIFF_UNDEFINED:
            ok = TIFFToolsParseUInt64(str, NULL, 0, UINT8_MAX, &v->u);
            break;
        case TIFF_SHORT:
            ok = TIFFToolsParseUInt64(str, NULL, 0, UINT16_MAX, &v->u);
            break;
        case TIFF_LONG:
            ok = TIFFToolsParseUInt64(str, NULL, 0, UINT32_MAX, &v->u);
            break;
        case TIFF_IFD:
            /* The value width follows the set/get type, as in main(). */
            ok = TIFFToolsParseUInt64(
                str, NULL, 0,
                TIFFFieldSetGetSize(fip) == 8 ? UINT64_MAX : UINT32_MAX, &v->u);
            break;
        case TIFF_LONG8:
        case TIFF_IFD8:
            ok = TIFFToolsParseUInt64(str, NULL, 0, UINT64_MAX, &v->u);
            break;
        case TIFF_SBYTE:
            ok = TIFFToolsParseInt64(str, NULL, INT8_MIN, INT8_MAX, &v->i);
            break;
        case TIFF_SSHORT:
            ok = TIFFToolsParseInt64(str, NULL, INT16_MIN, INT16_MAX, &v->i);
            break;
        case TIFF_SLONG:
            ok = TIFFToolsParseInt64(str, NULL, INT32_MIN, INT32_MAX, &v->i);
            break;
        case TIFF_SLONG8:
            ok = TIFFToolsParseInt64(str, NULL, INT64_MIN, INT64_MAX, &v->i);
            break;
        case TIFF_FLOAT:
        case TIFF_RATIONAL:
        case TIFF_SRATIONAL:
            ok = TIFFToolsParseDouble(str, NULL, -(double)FLT_MAX,
                                      (double)FLT_MAX, &v->d);
            break;
        case TIFF_DOUBLE:
            ok = TIFFToolsParseDouble(str, NULL, -DBL_MAX, DBL_MAX, &v->d);
            break;
        case TIFF_NOTYPE:
            /* TIFF_ANY: SMinSampleValue and SMaxSampleValue are written with
             * the type of the samples, but set as a double.  No other field
             * of any type is set from numbers. */
            if (fip->set_get_field_type != TIFF_SETGET_DOUBLE)
            {
                fprintf(stderr, "tiffset cannot set %s: unsupported type\n",
                        TIFFFieldName(fip));
                return 0;
            }
            ok = TIFFToolsParseDouble(str, NULL, -DBL_MAX, DBL_MAX, &v->d);
            break;
        case TIFF_ASCII:
            return 1;
        default:
            fprintf(stderr, "tiffset cannot set %s: unsupported type\n",
                    TIFFFieldName(fip));
            return 0;
    }
    if (!ok)
    {
        fprintf(stderr, "Invalid value %s for %s tag\n", str,
                TIFFFieldName(fip));
    }
    return ok;
}

/*
 * Parse the @p count values given for a field that tiffset_IsSingleValueField()
 * accepts into @p v.  They must all be valid, and all the same, since libtiff
 * keeps one value for every sample; otherwise report it and return 0.
 */
int tiffset_ParseSingleValue(const TIFFField *fip, char *const *values,
                             int count, TagValue *v)
{
    int i;

    if (count >= 1 && !tiffset_ParseTagValue(values[0], fip, v))
    {
        return 0;
    }
    for (i = 1; i < count; i++)
    {
        TagValue other;
        if (!tiffset_ParseTagValue(values[i], fip, &other))
        {
            return 0;
        }
        /* Compared without ==, which -Wfloat-equal reports; the values are
         * finite. */
        if (fip->set_get_field_type == TIFF_SETGET_DOUBLE
                ? (other.d < v->d || other.d > v->d)
                : other.u != v->u)
        {
            break;
        }
    }
    if (count < 1 || i < count)
    {
        fprintf(stderr, "%s takes one value, the same for every sample\n",
                TIFFFieldName(fip));
        return 0;
    }
    return 1;
}
