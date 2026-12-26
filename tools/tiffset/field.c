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
 * Whether TIFFSetField() takes a single value for @p fip, although its count
 * in the file varies.  libtiff stores one value for all of the samples of
 * SampleFormat, MinSampleValue, MaxSampleValue and DataType, which are
 * integers, and of SMinSampleValue and SMaxSampleValue, which are doubles
 * whatever the type they are written with.
 */
int tiffset_IsSingleValueField(const TIFFField *fip)
{
    const TIFFSetGetFieldType type = fip->set_get_field_type;
    if (TIFFFieldWriteCount(fip) != TIFF_VARIABLE || TIFFFieldPassCount(fip))
    {
        return 0;
    }
    return type == TIFF_SETGET_UINT8 || type == TIFF_SETGET_SINT8 ||
           type == TIFF_SETGET_UINT16 || type == TIFF_SETGET_SINT16 ||
           type == TIFF_SETGET_UINT32 || type == TIFF_SETGET_SINT32 ||
           type == TIFF_SETGET_UINT64 || type == TIFF_SETGET_SINT64 ||
           type == TIFF_SETGET_DOUBLE;
}

const TIFFField *tiffset_GetField(TIFF *tiff, const char *tagname)
{
    const TIFFField *fip;
    uint32_t tag;

    if (TIFFToolsParseUInt32(tagname, NULL, 1, UINT32_MAX, &tag))
    {
        fip = TIFFFieldWithTag(tiff, tag);
    }
    else
    {
        fip = TIFFFieldWithName(tiff, tagname);
    }

    if (!fip)
    {
        fprintf(stderr, "Field name \"%s\" is not recognised.\n", tagname);
        return (TIFFField *)NULL;
    }

    return fip;
}
