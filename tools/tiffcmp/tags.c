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

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "tiff_tools.h"
#include "tiffcmp.h"
#include "tiffio.h"
#include "tiffiop.h"

/* Record a difference in the directory tags. */
static void NoteTagDifference(void) { tiffcmp_differences = 1; }

#define CmpShortField(tag, name)                                               \
    if (!tiffcmp_CheckShortTag(tif1, tif2, tag, name) &&                       \
        tiffcmp_stoponfirsttag)                                                \
    return (0)
#define CmpShortField2(tag, name)                                              \
    if (!tiffcmp_CheckShort2Tag(tif1, tif2, tag, name) &&                      \
        tiffcmp_stoponfirsttag)                                                \
    return (0)
#define CmpLongField(tag, name)                                                \
    if (!tiffcmp_CheckLongTag(tif1, tif2, tag, name) &&                        \
        tiffcmp_stoponfirsttag)                                                \
    return (0)
#define CmpFloatField(tag, name)                                               \
    if (!tiffcmp_CheckFloatTag(tif1, tif2, tag, name) &&                       \
        tiffcmp_stoponfirsttag)                                                \
    return (0)
#define CmpStringField(tag, name)                                              \
    if (!tiffcmp_CheckStringTag(tif1, tif2, tag, name) &&                      \
        tiffcmp_stoponfirsttag)                                                \
    return (0)
#define CmpShortArrayField(tag, name)                                          \
    if (!tiffcmp_CheckShortArrayTag(tif1, tif2, tag, name) &&                  \
        tiffcmp_stoponfirsttag)                                                \
    return (0)

int tiffcmp_cmptags(TIFF *tif1, TIFF *tif2)
{
    uint16_t compression1, compression2;
    CmpLongField(TIFFTAG_SUBFILETYPE, "SubFileType");
    CmpLongField(TIFFTAG_IMAGEWIDTH, "ImageWidth");
    CmpLongField(TIFFTAG_IMAGELENGTH, "ImageLength");
    CmpShortField(TIFFTAG_BITSPERSAMPLE, "BitsPerSample");
    CmpShortField(TIFFTAG_COMPRESSION, "Compression");
    CmpShortField(TIFFTAG_PREDICTOR, "Predictor");
    CmpShortField(TIFFTAG_PHOTOMETRIC, "PhotometricInterpretation");
    CmpShortField(TIFFTAG_THRESHHOLDING, "Thresholding");
    CmpShortField(TIFFTAG_FILLORDER, "FillOrder");
    CmpShortField(TIFFTAG_ORIENTATION, "Orientation");
    CmpShortField(TIFFTAG_SAMPLESPERPIXEL, "SamplesPerPixel");
    CmpShortField(TIFFTAG_MINSAMPLEVALUE, "MinSampleValue");
    CmpShortField(TIFFTAG_MAXSAMPLEVALUE, "MaxSampleValue");
    CmpShortField(TIFFTAG_SAMPLEFORMAT, "SampleFormat");
    CmpFloatField(TIFFTAG_XRESOLUTION, "XResolution");
    CmpFloatField(TIFFTAG_YRESOLUTION, "YResolution");
    if (TIFFGetField(tif1, TIFFTAG_COMPRESSION, &compression1) &&
        compression1 == COMPRESSION_CCITTFAX3 &&
        TIFFGetField(tif2, TIFFTAG_COMPRESSION, &compression2) &&
        compression2 == COMPRESSION_CCITTFAX3)
    {
        CmpLongField(TIFFTAG_GROUP3OPTIONS, "Group3Options");
    }
    if (TIFFGetField(tif1, TIFFTAG_COMPRESSION, &compression1) &&
        compression1 == COMPRESSION_CCITTFAX4 &&
        TIFFGetField(tif2, TIFFTAG_COMPRESSION, &compression2) &&
        compression2 == COMPRESSION_CCITTFAX4)
    {
        CmpLongField(TIFFTAG_GROUP4OPTIONS, "Group4Options");
    }
    CmpShortField(TIFFTAG_RESOLUTIONUNIT, "ResolutionUnit");
    CmpShortField(TIFFTAG_PLANARCONFIG, "PlanarConfiguration");
    CmpLongField(TIFFTAG_ROWSPERSTRIP, "RowsPerStrip");
    CmpFloatField(TIFFTAG_XPOSITION, "XPosition");
    CmpFloatField(TIFFTAG_YPOSITION, "YPosition");
    CmpShortField(TIFFTAG_GRAYRESPONSEUNIT, "GrayResponseUnit");
    CmpShortField(TIFFTAG_COLORRESPONSEUNIT, "ColorResponseUnit");
#ifdef notdef
    {
        uint16_t *graycurve;
        CmpField(TIFFTAG_GRAYRESPONSECURVE, graycurve);
    }
    {
        uint16_t *red, *green, *blue;
        CmpField3(TIFFTAG_COLORRESPONSECURVE, red, green, blue);
    }
    {
        uint16_t *red, *green, *blue;
        CmpField3(TIFFTAG_COLORMAP, red, green, blue);
    }
#endif
    CmpShortField2(TIFFTAG_PAGENUMBER, "PageNumber");
    CmpStringField(TIFFTAG_ARTIST, "Artist");
    CmpStringField(TIFFTAG_IMAGEDESCRIPTION, "ImageDescription");
    CmpStringField(TIFFTAG_MAKE, "Make");
    CmpStringField(TIFFTAG_MODEL, "Model");
    CmpStringField(TIFFTAG_SOFTWARE, "Software");
    CmpStringField(TIFFTAG_DATETIME, "DateTime");
    CmpStringField(TIFFTAG_HOSTCOMPUTER, "HostComputer");
    CmpStringField(TIFFTAG_PAGENAME, "PageName");
    CmpStringField(TIFFTAG_DOCUMENTNAME, "DocumentName");
    CmpShortField(TIFFTAG_MATTEING, "Matteing");
    CmpShortArrayField(TIFFTAG_EXTRASAMPLES, "ExtraSamples");
    return (1);
}

static int checkTag(TIFF *tif1, TIFF *tif2, int tag, const char *name, void *p1,
                    void *p2)
{
    int r1, r2;

    r1 = TIFFGetField(tif1, (uint32_t)tag, p1);
    if (r1)
    {
        r2 = TIFFGetField(tif2, (uint32_t)tag, p2);
        if (!r2)
        {
            printf("%s tag appears only in %s\n", name, TIFFFileName(tif1));
            NoteTagDifference();
            return (0);
        }
        return (1);
    }
    else
    {
        r2 = TIFFGetField(tif2, (uint32_t)tag, p2);
        if (r2)
        {
            printf("%s tag appears only in %s\n", name, TIFFFileName(tif2));
            NoteTagDifference();
            return (0);
        }
    }
    return (-1);
}

#define CHECK(cmp, fmt)                                                        \
    do                                                                         \
    {                                                                          \
        switch (checkTag(tif1, tif2, tag, name, (void *)&v1, (void *)&v2))     \
        {                                                                      \
            case -1:                                                           \
                return (1);                                                    \
            case 1:                                                            \
                if (cmp)                                                       \
                {                                                              \
                    return (1);                                                \
                }                                                              \
                printf(fmt, name, v1, v2);                                     \
                NoteTagDifference();                                           \
                break;                                                         \
            default:                                                           \
                break;                                                         \
        }                                                                      \
        return (0);                                                            \
    } while (0)

#define CHECK_FLOAT(cmp, fmt)                                                  \
    do                                                                         \
    {                                                                          \
        switch (checkTag(tif1, tif2, tag, name, (void *)&v1, (void *)&v2))     \
        {                                                                      \
            case -1:                                                           \
                return (1);                                                    \
            case 1:                                                            \
                if (cmp)                                                       \
                {                                                              \
                    return (1);                                                \
                }                                                              \
                printf(fmt, name, (double)v1, (double)v2);                     \
                NoteTagDifference();                                           \
                break;                                                         \
            default:                                                           \
                break;                                                         \
        }                                                                      \
        return (0);                                                            \
    } while (0)

int tiffcmp_CheckShortTag(TIFF *tif1, TIFF *tif2, int tag, const char *name)
{
    uint16_t v1, v2;
    CHECK(v1 == v2, "%s: %" PRIu16 " %" PRIu16 "\n");
}

int tiffcmp_CheckShort2Tag(TIFF *tif1, TIFF *tif2, int tag, const char *name)
{
    uint16_t v11, v12, v21, v22;
    int r1, r2;

    r1 = TIFFGetField(tif1, (uint32_t)tag, &v11, &v12);
    if (r1)
    {
        r2 = TIFFGetField(tif2, (uint32_t)tag, &v21, &v22);
        if (!r2)
        {
            printf("%s tag appears only in %s\n", name, TIFFFileName(tif1));
            NoteTagDifference();
            return (0);
        }
        if (v11 == v21 && v12 == v22)
        {
            return (1);
        }
        printf("%s: <%" PRIu16 ",%" PRIu16 "> <%" PRIu16 ",%" PRIu16 ">\n",
               name, v11, v12, v21, v22);
        NoteTagDifference();
    }
    else
    {
        r2 = TIFFGetField(tif2, (uint32_t)tag, &v21, &v22);
        if (r2)
        {
            printf("%s tag appears only in %s\n", name, TIFFFileName(tif2));
            NoteTagDifference();
        }
        else
        {
            return (1);
        }
    }
    return (0);
}

int tiffcmp_CheckShortArrayTag(TIFF *tif1, TIFF *tif2, int tag,
                               const char *name)
{
    uint16_t n1, *a1;
    uint16_t n2, *a2;
    int r1, r2;

    r1 = TIFFGetField(tif1, (uint32_t)tag, &n1, &a1);
    if (r1)
    {
        r2 = TIFFGetField(tif2, (uint32_t)tag, &n2, &a2);
        if (!r2)
        {
            printf("%s tag appears only in %s\n", name, TIFFFileName(tif1));
            NoteTagDifference();
            return (0);
        }
        if (n1 == n2)
        {
            const char *sep;
            uint16_t i;
            tmsize_t array_bytes = _TIFFMultiplySSize(
                tif1, n1, sizeof(uint16_t), "short array tag size");

            if (array_bytes == 0 && n1 != 0)
            {
                return (0);
            }
            if (memcmp(a1, a2, (size_t)array_bytes) == 0)
            {
                return (1);
            }
            printf("%s: value mismatch, <%" PRIu16 ":", name, n1);
            sep = "";
            for (i = 0; i < n1; i++)
            {
                printf("%s%" PRIu16, sep, a1[i]);
                sep = ",";
            }
            printf("> and <%" PRIu16 ": ", n2);
            sep = "";
            for (i = 0; i < n2; i++)
            {
                printf("%s%" PRIu16, sep, a2[i]);
                sep = ",";
            }
            printf(">\n");
            NoteTagDifference();
        }
        else
        {
            printf("%s: %" PRIu16 " items in %s, %" PRIu16 " items in %s\n",
                   name, n1, TIFFFileName(tif1), n2, TIFFFileName(tif2));
            NoteTagDifference();
        }
    }
    else
    {
        r2 = TIFFGetField(tif2, (uint32_t)tag, &n2, &a2);
        if (r2)
        {
            printf("%s tag appears only in %s\n", name, TIFFFileName(tif2));
            NoteTagDifference();
        }
        else
        {
            return (1);
        }
    }
    return (0);
}

int tiffcmp_CheckLongTag(TIFF *tif1, TIFF *tif2, int tag, const char *name)
{
    uint32_t v1, v2;
    CHECK(v1 == v2, "%s: %" PRIu32 " %" PRIu32 "\n");
}

int tiffcmp_CheckFloatTag(TIFF *tif1, TIFF *tif2, int tag, const char *name)
{
    float v1, v2;
    CHECK_FLOAT(TIFF_FLOAT_EQ(v1, v2), "%s: %g %g\n");
}

int tiffcmp_CheckStringTag(TIFF *tif1, TIFF *tif2, int tag, const char *name)
{
    char *v1, *v2;
    CHECK(strcmp(v1, v2) == 0, "%s: \"%s\" \"%s\"\n");
}
