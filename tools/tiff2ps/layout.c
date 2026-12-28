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

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

static int exportMaskedImage(FILE *, double, double, double, double, int, int,
                             double, double, double, int, int);

double tiff2ps_splitOverlap = 0;  /* amount for split pages to overlag */
char tiff2ps_pageOrientation[12]; /* set optional PageOrientation DSC to
                             Landscape or Portrait */

#define CHECK_DOUBLE_TO_INT32(functionName, paraString, val)                   \
    do                                                                         \
    {                                                                          \
        if ((val) < INT32_MIN || (val) > INT32_MAX)                            \
        {                                                                      \
            TIFFError("Error in " functionName,                                \
                      " %s = %f, which is out of int32_t range. Aborting",     \
                      paraString, val);                                        \
            return (-1);                                                       \
        }                                                                      \
    } while (0)

/*
 * Pagewidth and pageheight are the output size in points,
 * may refer to values specified with -h and -w, or to
 * values read from the image if neither -h nor -w are used.
 * Imagewidth and imageheight are image size in points.
 * Ximages and Yimages are number of pages across and down.
 * Only one of tiff2ps_maxPageHeight or tiff2ps_maxPageWidth can be used.
 * These are global variables unfortunately.
 */
int tiff2ps_get_subimage_count(double pagewidth, double pageheight,
                               double imagewidth, double imageheight,
                               int *ximages, int *yimages, int rotation,
                               double scale)
{
    int pages = 1;
    double splitheight = 0; /* Requested Max Height in points */
    double splitwidth = 0;  /* Requested Max Width in points */
    double overlap = 0;     /* Repeated edge width in points */

    splitheight = tiff2ps_maxPageHeight * (double)PS_UNIT_SIZE;
    splitwidth = tiff2ps_maxPageWidth * (double)PS_UNIT_SIZE;
    overlap = tiff2ps_splitOverlap * (double)PS_UNIT_SIZE;
    pagewidth *= (double)PS_UNIT_SIZE;
    pageheight *= (double)PS_UNIT_SIZE;

    if ((imagewidth < 1.0) || (imageheight < 1.0))
    {
        TIFFError("get_subimage_count", "Invalid image width or height");
        return (0);
    }

    switch (rotation)
    {
        case 0:
        case 180:
            if (splitheight > 0) /* -H tiff2ps_maxPageHeight */
            {
                if (imageheight >
                    splitheight) /* More than one vertical image segment */
                {
                    if (!TIFF_DOUBLE_EQ(pagewidth, 0.0))
                    {
                        *ximages = (int)ceil((scale * imagewidth) /
                                             (pagewidth - overlap));
                    }
                    else
                    {
                        *ximages = 1;
                    }
                    *yimages = (int)ceil(
                        (scale * imageheight) /
                        (splitheight - overlap)); /* Max vert pages needed */
                }
                else
                {
                    if (!TIFF_DOUBLE_EQ(pagewidth, 0.0))
                    {
                        *ximages = (int)ceil(
                            (scale * imagewidth) /
                            (pagewidth - overlap)); /* Max horz pages needed */
                    }
                    else
                    {
                        *ximages = 1;
                    }
                    *yimages = 1; /* Max vert pages needed */
                }
            }
            else
            {
                if (splitwidth > 0) /* -W tiff2ps_maxPageWidth */
                {
                    if (imagewidth > splitwidth)
                    {
                        *ximages = (int)ceil(
                            (scale * imagewidth) /
                            (splitwidth - overlap)); /* Max horz pages needed */
                        if (!TIFF_DOUBLE_EQ(pageheight, 0.0))
                        {
                            *yimages = (int)ceil(
                                (scale * imageheight) /
                                (pageheight -
                                 overlap)); /* Max vert pages needed */
                        }
                        else
                        {
                            *yimages = 1;
                        }
                    }
                    else
                    {
                        *ximages = 1; /* Max vert pages needed */
                        if (!TIFF_DOUBLE_EQ(pageheight, 0.0))
                        {
                            *yimages = (int)ceil(
                                (scale * imageheight) /
                                (pageheight -
                                 overlap)); /* Max vert pages needed */
                        }
                        else
                        {
                            *yimages = 1;
                        }
                    }
                }
                else
                {
                    *ximages = 1;
                    *yimages = 1;
                }
            }
            break;
        case 90:
        case 270:
            if (splitheight > 0) /* -H tiff2ps_maxPageHeight */
            {
                if (imagewidth >
                    splitheight) /* More than one vertical image segment */
                {
                    *yimages = (int)ceil(
                        (scale * imagewidth) /
                        (splitheight - overlap)); /* Max vert pages needed */
                    if (!TIFF_DOUBLE_EQ(pagewidth, 0.0))
                    {
                        *ximages = (int)ceil(
                            (scale * imageheight) /
                            (pagewidth - overlap)); /* Max horz pages needed */
                    }
                    else
                    {
                        *ximages = 1;
                    }
                }
                else
                {
                    *yimages = 1; /* Max vert pages needed */
                    if (!TIFF_DOUBLE_EQ(pagewidth, 0.0))
                    {
                        *ximages = (int)ceil(
                            (scale * imageheight) /
                            (pagewidth - overlap)); /* Max horz pages needed */
                    }
                    else
                    {
                        *ximages = 1;
                    }
                }
            }
            else
            {
                if (splitwidth > 0) /* -W tiff2ps_maxPageWidth */
                {
                    if (imageheight > splitwidth)
                    {
                        if (!TIFF_DOUBLE_EQ(pageheight, 0.0))
                        {
                            *yimages = (int)ceil(
                                (scale * imagewidth) /
                                (pageheight -
                                 overlap)); /* Max vert pages needed */
                        }
                        else
                        {
                            *yimages = 1;
                        }
                        *ximages = (int)ceil(
                            (scale * imageheight) /
                            (splitwidth - overlap)); /* Max horz pages needed */
                    }
                    else
                    {
                        if (!TIFF_DOUBLE_EQ(pageheight, 0.0))
                        {
                            *yimages = (int)ceil(
                                (scale * imagewidth) /
                                (pageheight -
                                 overlap)); /* Max horz pages needed */
                        }
                        else
                        {
                            *yimages = 1;
                        }
                        *ximages = 1; /* Max vert pages needed */
                    }
                }
                else
                {
                    *ximages = 1;
                    *yimages = 1;
                }
            }
            break;
        default:
            *ximages = 1;
            *yimages = 1;
    }
    if (*ximages <= 0 || *yimages <= 0 || *ximages > INT_MAX / *yimages)
    {
        return (0);
    }
    pages = (*ximages) * (*yimages);
    return (pages);
}

/* New version of PlaceImage that handles only the translation and rotation
 * for a single output page.
 */
static int exportMaskedImage(FILE *fp, double pagewidth, double pageheight,
                             double imagewidth, double imageheight, int row,
                             int column, double left_offset, double bott_offset,
                             double scale, int center, int rotation)
{
    double xtran = 0.0;
    double ytran = 0.0;

    double xscale = 1.0;
    double yscale = 1.0;

    double splitheight = 0; /* Requested Max Height in points */
    double splitwidth = 0;  /* Requested Max Width in points */
    double overlap = 0;     /* Repeated edge width in points */
    double subimage_height = 0.0;

    splitheight = tiff2ps_maxPageHeight * (double)PS_UNIT_SIZE;
    splitwidth = tiff2ps_maxPageWidth * (double)PS_UNIT_SIZE;
    overlap = tiff2ps_splitOverlap * (double)PS_UNIT_SIZE;
    xscale = scale * imagewidth;
    yscale = scale * imageheight;

    if ((xscale < 0.0) || (yscale < 0.0))
    {
        TIFFError("exportMaskedImage", "Invalid parameters.");
        return (-1);
    }

    /* If images are cropped to a vewport with -H or -W, the output pages are
     * shifted to the top of each output page rather than the Postscript default
     * lower edge.
     */
    switch (rotation)
    {
        case 0:
        case 180:
            if (splitheight > 0) /* -H tiff2ps_maxPageHeight */
            {
                if (splitheight <
                    imageheight) /* More than one vertical image segments */
                {
                    /* Intra2net: Keep correct apspect ratio */
                    xscale = (imagewidth + overlap) *
                             (pageheight / splitheight) * scale;

                    xtran = -1.0 * column * (pagewidth - overlap);
                    subimage_height =
                        imageheight - ((splitheight - overlap) * row);
                    ytran = pageheight -
                            subimage_height * (pageheight / splitheight);
                }
                else /* Only one page in vertical direction */
                {
                    xtran = -1.0 * column * (pagewidth - overlap);
                    ytran = splitheight - imageheight;
                }
            }
            else
            {
                if (splitwidth > 0) /* tiff2ps_maxPageWidth */
                {
                    if (splitwidth < imagewidth)
                    {
                        xtran = -1.0 * column * splitwidth;
                        ytran = -1.0 * row * (pageheight - overlap);
                    }
                    else /* Only one page in horizontal direction */
                    {
                        ytran = -1.0 * row * (pageheight - overlap);
                        xtran = 0;
                    }
                }
                else /* Simple case, no splitting */
                {
                    ytran = pageheight - imageheight;
                    xtran = 0;
                }
            }

            /* Intra2net: Crop page at the bottom instead of the top (->
               output starts at the top). Only do this in non-page-split
               mode */
            if (imagewidth <= pagewidth && imageheight <= splitheight)
            {
                ytran =
                    pageheight - imageheight; /* Note: Will be negative for
                                                 images longer than page size */
            }
            bott_offset += ytran / (center ? 2 : 1);
            left_offset += xtran / (center ? 2 : 1);
            break;
        case 90:
        case 270:
            if (splitheight > 0) /* -H tiff2ps_maxPageHeight */
            {
                if (splitheight <
                    imagewidth) /* More than one vertical image segments */
                {
                    xtran = -1.0 * column * (pageheight - overlap);
                    /* Commented code places image at bottom of page instead of
                       top. ytran = -1.0 * row * splitheight;
                      */
                    if (row == 0)
                    {
                        ytran = -1.0 * (imagewidth - splitheight);
                    }
                    else
                    {
                        ytran = -1.0 * (imagewidth -
                                        (splitheight - overlap) * (row + 1));
                    }
                }
                else /* Only one page in vertical direction */
                {
                    xtran = -1.0 * column * (pageheight - overlap);
                    ytran = splitheight - imagewidth;
                }
            }
            else
            {
                if (splitwidth > 0) /* tiff2ps_maxPageWidth */
                {
                    if (splitwidth < imageheight)
                    {
                        xtran = -1.0 * column * splitwidth;
                        ytran = -1.0 * row * (pagewidth - overlap);
                    }
                    else /* Only one page in horizontal direction */
                    {
                        ytran = -1.0 * row * (pagewidth - overlap);
                        xtran = 0;
                    }
                }
                else /* Simple case, no splitting */
                {
                    ytran = pageheight - imageheight;
                    xtran = 0; /* pagewidth  - imagewidth; */
                }
            }
            bott_offset += ytran / (center ? 2 : 1);
            left_offset += xtran / (center ? 2 : 1);
            break;
        default:
            break;
    }

    switch (rotation)
    {
        case 0:
            fprintf(fp, "%f %f translate\n", left_offset, bott_offset);
            fprintf(fp, "%f %f scale\n", xscale, yscale);
            break;
        case 180:
            fprintf(fp, "%f %f translate\n", left_offset, bott_offset);
            fprintf(fp, "%f %f scale\n1 1 translate 180 rotate\n", xscale,
                    yscale);
            break;
        case 90:
            fprintf(fp, "%f %f translate\n", left_offset, bott_offset);
            fprintf(fp, "%f %f scale\n1 0 translate 90 rotate\n", yscale,
                    xscale);
            break;
        case 270:
            fprintf(fp, "%f %f translate\n", left_offset, bott_offset);
            fprintf(fp, "%f %f scale\n0 1 translate 270 rotate\n", yscale,
                    xscale);
            break;
        default:
            TIFFError("exportMaskedImage",
                      "Unsupported rotation angle %d. No rotation", rotation);
            fprintf(fp, "%f %f scale\n", xscale, yscale);
            break;
    }

    return (0);
}

/* Rotate an image without scaling or clipping */
int tiff2ps_psRotateImage(FILE *fd, int rotation, double pswidth,
                          double psheight, double left_offset,
                          double bottom_offset)
{
    if ((!TIFF_DOUBLE_EQ(left_offset, 0.0)) ||
        (!TIFF_DOUBLE_EQ(bottom_offset, 0.0)))
    {
        fprintf(fd, "%f %f translate\n", left_offset, bottom_offset);
    }

    /* Exchange width and height for 90/270 rotations */
    switch (rotation)
    {
        case 0:
            fprintf(fd, "%f %f scale\n", pswidth, psheight);
            break;
        case 90:
            fprintf(fd, "%f %f scale\n1 0 translate 90 rotate\n", psheight,
                    pswidth);
            break;
        case 180:
            fprintf(fd, "%f %f scale\n1 1 translate 180 rotate\n", pswidth,
                    psheight);
            break;
        case 270:
            fprintf(fd, "%f %f scale\n0 1 translate 270 rotate\n", psheight,
                    pswidth);
            break;
        default:
            TIFFError("psRotateImage", "Unsupported rotation %d.", rotation);
            fprintf(fd, "%f %f scale\n", pswidth, psheight);
            return (1);
    }
    return (0);
}

/* Scale and rotate an image to a single output page. */
int tiff2ps_psScaleImage(FILE *fd, double scale, int rotation, int center,
                         double reqwidth, double reqheight, double pswidth,
                         double psheight, double left_offset,
                         double bottom_offset)
{
    double hcenter = 0.0, vcenter = 0.0;

    /* Adjust offsets for centering */
    if (center)
    {
        switch (rotation)
        {
            case 90:
                vcenter = (reqheight - pswidth * scale) / 2;
                hcenter = (reqwidth - psheight * scale) / 2;
                fprintf(fd, "%f %f translate\n", hcenter, vcenter);
                fprintf(fd, "%f %f scale\n1 0 translate 90 rotate\n",
                        psheight * scale, pswidth * scale);
                break;
            case 180:
                hcenter = (reqwidth - pswidth * scale) / 2;
                vcenter = (reqheight - psheight * scale) / 2;
                fprintf(fd, "%f %f translate\n", hcenter, vcenter);
                fprintf(fd, "%f %f scale\n1 1 translate 180 rotate\n",
                        pswidth * scale, psheight * scale);
                break;
            case 270:
                vcenter = (reqheight - pswidth * scale) / 2;
                hcenter = (reqwidth - psheight * scale) / 2;
                fprintf(fd, "%f %f translate\n", hcenter, vcenter);
                fprintf(fd, "%f %f scale\n0 1 translate 270 rotate\n",
                        psheight * scale, pswidth * scale);
                break;
            case 0:
            default:
                hcenter = (reqwidth - pswidth * scale) / 2;
                vcenter = (reqheight - psheight * scale) / 2;
                fprintf(fd, "%f %f translate\n", hcenter, vcenter);
                fprintf(fd, "%f %f scale\n", pswidth * scale, psheight * scale);
                break;
        }
    }
    else /* Not centered */
    {
        switch (rotation)
        {
            case 0:
                fprintf(fd, "%f %f translate\n",
                        (!TIFF_DOUBLE_EQ(left_offset, 0.0)) ? left_offset : 0.0,
                        (!TIFF_DOUBLE_EQ(bottom_offset, 0.0))
                            ? bottom_offset
                            : reqheight - (psheight * scale));
                fprintf(fd, "%f %f scale\n", pswidth * scale, psheight * scale);
                break;
            case 90:
                fprintf(fd, "%f %f translate\n",
                        (!TIFF_DOUBLE_EQ(left_offset, 0.0)) ? left_offset : 0.0,
                        (!TIFF_DOUBLE_EQ(bottom_offset, 0.0))
                            ? bottom_offset
                            : reqheight - (pswidth * scale));
                fprintf(fd, "%f %f scale\n1 0 translate 90 rotate\n",
                        psheight * scale, pswidth * scale);
                break;
            case 180:
                fprintf(fd, "%f %f translate\n",
                        (!TIFF_DOUBLE_EQ(left_offset, 0.0)) ? left_offset : 0.0,
                        (!TIFF_DOUBLE_EQ(bottom_offset, 0.0))
                            ? bottom_offset
                            : reqheight - (psheight * scale));
                fprintf(fd, "%f %f scale\n1 1 translate 180 rotate\n",
                        pswidth * scale, psheight * scale);
                break;
            case 270:
                fprintf(fd, "%f %f translate\n",
                        (!TIFF_DOUBLE_EQ(left_offset, 0.0)) ? left_offset : 0.0,
                        (!TIFF_DOUBLE_EQ(bottom_offset, 0.0))
                            ? bottom_offset
                            : reqheight - (pswidth * scale));
                fprintf(fd, "%f %f scale\n0 1 translate 270 rotate\n",
                        psheight * scale, pswidth * scale);
                break;
            default:
                TIFFError("psScaleImage", "Unsupported rotation  %d", rotation);
                fprintf(fd, "%f %f scale\n", pswidth * scale, psheight * scale);
                return (1);
        }
    }

    return (0);
}

/* This controls the visible portion of the page which is displayed.
 * N.B. Setting tiff2ps_maxPageHeight no longer sets pageheight if not set
 * explicitly
 */
int tiff2ps_psPageSize(FILE *fd, int rotation, double pgwidth, double pgheight,
                       double reqwidth, double reqheight, double pswidth,
                       double psheight)
{
    double xscale = 1.0, yscale = 1.0, scale = 1.0;
    double splitheight;
    double splitwidth;
    double new_width;
    double new_height;

    splitheight = tiff2ps_maxPageHeight * (double)PS_UNIT_SIZE;
    splitwidth = tiff2ps_maxPageWidth * (double)PS_UNIT_SIZE;

    switch (rotation)
    {
        case 0:
        case 180:
            if ((splitheight > 0) || (splitwidth > 0))
            {
                if (!TIFF_DOUBLE_EQ(pgwidth, 0.0) ||
                    !TIFF_DOUBLE_EQ(pgheight, 0.0))
                {
                    xscale = reqwidth / ((!TIFF_DOUBLE_EQ(splitwidth, 0.0))
                                             ? splitwidth
                                             : pswidth);
                    yscale = reqheight / ((!TIFF_DOUBLE_EQ(splitheight, 0.0))
                                              ? splitheight
                                              : psheight);
                    scale = (xscale < yscale) ? xscale : yscale;
                }
                new_width = (!TIFF_DOUBLE_EQ(splitwidth, 0.0))
                                ? splitwidth
                                : scale * pswidth;
                new_height = (!TIFF_DOUBLE_EQ(splitheight, 0.0))
                                 ? splitheight
                                 : scale * psheight;
                /* Check for resonable range of double parameters representing
                 * integer values, before casting to int32_t.
                 * On error return(-1). */
                CHECK_DOUBLE_TO_INT32("psPageSize", "new_width", new_width);
                CHECK_DOUBLE_TO_INT32("psPageSize", "new_height", new_height);

                if (strlen(tiff2ps_pageOrientation))
                {
                    fprintf(fd, "%%%%PageOrientation: %s\n",
                            tiff2ps_pageOrientation);
                }
                else
                {
                    fprintf(fd, "%%%%PageOrientation: %s\n",
                            (new_width > new_height) ? "Landscape"
                                                     : "Portrait");
                }
                fprintf(fd,
                        "%%%%PageBoundingBox: 0 0 %" PRId32 " %" PRId32 "\n",
                        (int32_t)new_width, (int32_t)new_height);
                fprintf(fd,
                        "1 dict begin /PageSize [ %f %f ] def currentdict end "
                        "setpagedevice\n",
                        new_width, new_height);
            }
            else /* No viewport defined with -H or -W */
            {
                if (TIFF_DOUBLE_EQ(pgwidth, 0.0) &&
                    TIFF_DOUBLE_EQ(pgheight, 0.0)) /* Image not scaled */
                {
                    /* Check for resonable range of double parameters
                     * representing integer values, before casting to int32_t.
                     * On error return(-1). */
                    CHECK_DOUBLE_TO_INT32("psPageSize", "pswidth", pswidth);
                    CHECK_DOUBLE_TO_INT32("psPageSize", "psheight", psheight);
                    if (strlen(tiff2ps_pageOrientation))
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                tiff2ps_pageOrientation);
                    }
                    else
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                (pswidth > psheight) ? "Landscape"
                                                     : "Portrait");
                    }
                    fprintf(fd,
                            "%%%%PageBoundingBox: 0 0 %" PRId32 " %" PRId32
                            "\n",
                            (int32_t)pswidth, (int32_t)psheight);
                    fprintf(fd,
                            "1 dict begin /PageSize [ %f %f ] def currentdict "
                            "end setpagedevice\n",
                            pswidth, psheight);
                }
                else /* Image scaled */
                {
                    /* Check for resonable range of double parameters
                     * representing integer values, before casting to int32_t.
                     * On error return(-1). */
                    CHECK_DOUBLE_TO_INT32("psPageSize", "reqwidth", reqwidth);
                    CHECK_DOUBLE_TO_INT32("psPageSize", "reqheight", reqheight);
                    if (strlen(tiff2ps_pageOrientation))
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                tiff2ps_pageOrientation);
                    }
                    else
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                (reqwidth > reqheight) ? "Landscape"
                                                       : "Portrait");
                    }
                    fprintf(fd,
                            "%%%%PageBoundingBox: 0 0 %" PRId32 " %" PRId32
                            "\n",
                            (int32_t)reqwidth, (int32_t)reqheight);
                    fprintf(fd,
                            "1 dict begin /PageSize [ %f %f ] def currentdict "
                            "end setpagedevice\n",
                            reqwidth, reqheight);
                }
            }
            break;
        case 90:
        case 270:
            if ((splitheight > 0) || (splitwidth > 0))
            {
                if (!TIFF_DOUBLE_EQ(pgwidth, 0.0) ||
                    !TIFF_DOUBLE_EQ(pgheight, 0.0))
                {
                    xscale = reqwidth / ((!TIFF_DOUBLE_EQ(splitwidth, 0.0))
                                             ? splitwidth
                                             : pswidth);
                    yscale = reqheight / ((!TIFF_DOUBLE_EQ(splitheight, 0.0))
                                              ? splitheight
                                              : psheight);
                    scale = (xscale < yscale) ? xscale : yscale;
                }
                new_width = (!TIFF_DOUBLE_EQ(splitwidth, 0.0))
                                ? splitwidth
                                : scale * psheight;
                new_height = (!TIFF_DOUBLE_EQ(splitheight, 0.0))
                                 ? splitheight
                                 : scale * pswidth;
                /* Check for resonable range of double parameters representing
                 * integer values, before casting to int32_t.
                 * On error return(-1). */
                CHECK_DOUBLE_TO_INT32("psPageSize", "new_width", new_width);
                CHECK_DOUBLE_TO_INT32("psPageSize", "new_height", new_height);

                if (strlen(tiff2ps_pageOrientation))
                {
                    fprintf(fd, "%%%%PageOrientation: %s\n",
                            tiff2ps_pageOrientation);
                }
                else
                {
                    fprintf(fd, "%%%%PageOrientation: %s\n",
                            (new_width > new_height) ? "Landscape"
                                                     : "Portrait");
                }
                fprintf(fd,
                        "%%%%PageBoundingBox: 0 0 %" PRId32 " %" PRId32 "\n",
                        (int32_t)new_width, (int32_t)new_height);
                fprintf(fd,
                        "1 dict begin /PageSize [ %f %f ] def currentdict end "
                        "setpagedevice\n",
                        new_width, new_height);
            }
            else
            {
                if (TIFF_DOUBLE_EQ(pgwidth, 0.0) &&
                    TIFF_DOUBLE_EQ(pgheight, 0.0)) /* Image not scaled */
                {
                    /* Check for resonable range of double parameters
                     * representing integer values, before casting to int32_t.
                     * On error return(-1). */
                    CHECK_DOUBLE_TO_INT32("psPageSize", "pswidth", pswidth);
                    CHECK_DOUBLE_TO_INT32("psPageSize", "psheight", psheight);
                    if (strlen(tiff2ps_pageOrientation))
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                tiff2ps_pageOrientation);
                    }
                    else
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                (psheight > pswidth) ? "Landscape"
                                                     : "Portrait");
                    }
                    fprintf(fd,
                            "%%%%PageBoundingBox: 0 0 %" PRId32 " %" PRId32
                            "\n",
                            (int32_t)psheight, (int32_t)pswidth);
                    fprintf(fd,
                            "1 dict begin /PageSize [ %f %f ] def currentdict "
                            "end setpagedevice\n",
                            psheight, pswidth);
                }
                else /* Image scaled */
                {
                    /* Check for resonable range of double parameters
                     * representing integer values, before casting to int32_t.
                     * On error return(-1). */
                    CHECK_DOUBLE_TO_INT32("psPageSize", "reqwidth", reqwidth);
                    CHECK_DOUBLE_TO_INT32("psPageSize", "reqheight", reqheight);
                    if (strlen(tiff2ps_pageOrientation))
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                tiff2ps_pageOrientation);
                    }
                    else
                    {
                        fprintf(fd, "%%%%PageOrientation: %s\n",
                                (reqwidth > reqheight) ? "Landscape"
                                                       : "Portrait");
                    }
                    fprintf(fd,
                            "%%%%PageBoundingBox: 0 0 %" PRId32 " %" PRId32
                            "\n",
                            (int32_t)reqwidth, (int32_t)reqheight);
                    fprintf(fd,
                            "1 dict begin /PageSize [ %f %f ] def currentdict "
                            "end setpagedevice\n",
                            reqwidth, reqheight);
                }
            }
            break;
        default:
            TIFFError("psPageSize", "Invalid rotation %d", rotation);
            return (1);
    }
    fputs("<<\n  /Policies <<\n    /PageSize 3\n  >>\n>> setpagedevice\n", fd);

    return (0);
} /* end tiff2ps_psPageSize */

/* Mask an image as a series of pages, each only showing a section defined
 * by the tiff2ps_maxPageHeight or tiff2ps_maxPageWidth options.
 */
int tiff2ps_psMaskImage(FILE *fd, TIFF *tif, int rotation, int center,
                        int *npages, double pixwidth, double pixheight,
                        double left_margin, double bottom_margin,
                        double pgwidth, double pgheight, double pswidth,
                        double psheight, double scale)
{
    int i, j;
    int ximages = 1, yimages = 1;
    int pages = *npages;
    double view_width = 0;
    double view_height = 0;

    if (tiff2ps_get_viewport(pgwidth, pgheight, pswidth, psheight, &view_width,
                             &view_height, rotation))
    {
        TIFFError("get_viewport", "Unable to set image viewport");
        return (-1);
    }

    if (tiff2ps_get_subimage_count(pgwidth, pgheight, pswidth, psheight,
                                   &ximages, &yimages, rotation, scale) < 1)
    {
        TIFFError("get_subimage_count",
                  "Invalid image count: %d columns, %d rows", ximages, yimages);
        return (-1);
    }

    for (i = 0; i < yimages; i++)
    {
        for (j = 0; j < ximages; j++)
        {
            pages++;
            *npages = pages;
            fprintf(fd, "%%%%Page: %d %d\n", pages, pages);

            /* Write out the PageSize info for non EPS files */
            if (!tiff2ps_generateEPSF && (tiff2ps_level2 || tiff2ps_level3) &&
                tiff2ps_psPageSize(fd, rotation, pgwidth, pgheight, view_width,
                                   view_height, pswidth, psheight))
            {
                return (-1);
            }
            fprintf(fd, "gsave\n");
            fprintf(fd, "100 dict begin\n");
            /* NOLINTBEGIN(readability-suspicious-call-argument): the viewport
             * is the page and pswidth/psheight are the image size */
            if (exportMaskedImage(fd, view_width, view_height, pswidth,
                                  psheight, i, j, left_margin, bottom_margin,
                                  scale, center, rotation))
            {
                TIFFError("exportMaskedImage", "Invalid image parameters.");
                return (-1);
            }
            /* NOLINTEND(readability-suspicious-call-argument) */
            tiff2ps_PSpage(fd, tif, (uint32_t)pixwidth, (uint32_t)pixheight);
            fprintf(fd, "end\n");
            fprintf(fd, "grestore\n");
            fprintf(fd, "showpage\n");
        }
    }

    return (pages);
}

/* Compute scale factor and write out file header */
int tiff2ps_psStart(FILE *fd, int npages, int auto_rotate, int *rotation,
                    double *scale, double ox, double oy, double pgwidth,
                    double pgheight, double reqwidth, double reqheight,
                    double pswidth, double psheight, double left_offset,
                    double bottom_offset)
{
    double maxsource = 0.0; /* Used for auto rotations */
    double maxtarget = 0.0;
    double xscale = 1.0, yscale = 1.0;
    double splitheight;
    double splitwidth;
    double view_width = 0.0, view_height = 0.0;
    double page_width = 0.0, page_height = 0.0;

    /* Splitheight and splitwidth are in inches */
    splitheight = tiff2ps_maxPageHeight * (double)PS_UNIT_SIZE;
    splitwidth = tiff2ps_maxPageWidth * (double)PS_UNIT_SIZE;

    page_width = pgwidth * (double)PS_UNIT_SIZE;
    page_height = pgheight * (double)PS_UNIT_SIZE;

    /* If user has specified a page width and height and requested the
     * image to be auto-rotated to fit on that media, we match the
     * longest dimension of the image to the longest dimension of the
     * target media but we have to ignore auto rotate if user specified
     * tiff2ps_maxPageHeight since this makes life way too complicated. */
    if (auto_rotate)
    {
        if ((!TIFF_DOUBLE_EQ(splitheight, 0.0)) ||
            (!TIFF_DOUBLE_EQ(splitwidth, 0.0)))
        {
            TIFFError("psStart",
                      "Auto-rotate is incompatible with page splitting ");
            return (1);
        }

        /* Find longest edges in image and output media */
        maxsource = (pswidth >= psheight) ? pswidth : psheight;
        maxtarget = (reqwidth >= reqheight) ? reqwidth : reqheight;

        if (((TIFF_DOUBLE_EQ(maxsource, pswidth)) &&
             (!TIFF_DOUBLE_EQ(maxtarget, reqwidth))) ||
            ((TIFF_DOUBLE_EQ(maxsource, psheight)) &&
             (!TIFF_DOUBLE_EQ(maxtarget, reqheight))))
        { /* optimal orientation does not match input orientation */
            *rotation = 90;
            xscale = (reqwidth - left_offset) / psheight;
            yscale = (reqheight - bottom_offset) / pswidth;
        }
        else /* optimal orientation matches input orientation */
        {
            xscale = (reqwidth - left_offset) / pswidth;
            yscale = (reqheight - bottom_offset) / psheight;
        }
        *scale = (xscale < yscale) ? xscale : yscale;

        /* Do not scale image beyond original size */
        if (*scale > 1.0)
        {
            *scale = 1.0;
        }

        /* Set the size of the displayed image to requested page size
         * and optimal orientation.
         */
        if (!npages)
        {
            /* Check for resonable range of double parameters representing
             * integer values, before casting to int32_t within
             * tiff2ps_PSHead(). On error return(-1). */
            CHECK_DOUBLE_TO_INT32("psStart", "reqwidth", reqwidth);
            CHECK_DOUBLE_TO_INT32("psStart", "reqheight", reqheight);
            CHECK_DOUBLE_TO_INT32("psStart", "ox", ox);
            CHECK_DOUBLE_TO_INT32("psStart", "oy", oy);
            tiff2ps_PSHead(fd, reqwidth, reqheight, ox, oy);
        }

        return (0);
    }

    /* N.B. If pgwidth or pgheight are set from tiff2ps_maxPageHeight/Width,
     * we have a problem with the tests below under splitheight.
     */

    switch (*rotation) /* Auto rotate has NOT been specified */
    {
        case 0:
        case 180:
            if ((!TIFF_DOUBLE_EQ(splitheight, 0.0)) ||
                (!TIFF_DOUBLE_EQ(splitwidth, 0.0)))
            { /* Viewport clipped to tiff2ps_maxPageHeight or
                 tiff2ps_maxPageWidth */
                if ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ||
                    (!TIFF_DOUBLE_EQ(page_height, 0.0))) /* Image scaled */
                {
                    xscale = (reqwidth - left_offset) /
                             ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ? page_width
                                                                 : pswidth);
                    yscale = (reqheight - bottom_offset) /
                             ((!TIFF_DOUBLE_EQ(page_height, 0.0)) ? page_height
                                                                  : psheight);
                    *scale = (xscale < yscale) ? xscale : yscale;
                    /*
                    if (*scale > 1.0)
                      *scale = 1.0;
                     */
                }
                else /* Image clipped but not scaled */
                {
                    *scale = 1.0;
                }

                view_width = (!TIFF_DOUBLE_EQ(splitwidth, 0.0))
                                 ? splitwidth
                                 : *scale * pswidth;
                view_height = (!TIFF_DOUBLE_EQ(splitheight, 0.0))
                                  ? splitheight
                                  : *scale * psheight;
            }
            else /* Viewport not clipped to tiff2ps_maxPageHeight or
                    tiff2ps_maxPageWidth */
            {
                if ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ||
                    (!TIFF_DOUBLE_EQ(page_height, 0.0)))
                { /* Image scaled  */
                    xscale = (reqwidth - left_offset) / pswidth;
                    yscale = (reqheight - bottom_offset) / psheight;

                    view_width = reqwidth;
                    view_height = reqheight;
                }
                else
                { /* Image not scaled  */
                    xscale = (pswidth - left_offset) / pswidth;
                    yscale = (psheight - bottom_offset) / psheight;

                    view_width = pswidth;
                    view_height = psheight;
                }
            }
            break;
        case 90:
        case 270:
            if ((!TIFF_DOUBLE_EQ(splitheight, 0.0)) ||
                (!TIFF_DOUBLE_EQ(splitwidth, 0.0)))
            { /* Viewport clipped to tiff2ps_maxPageHeight or
                 tiff2ps_maxPageWidth */
                if ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ||
                    (!TIFF_DOUBLE_EQ(page_height, 0.0))) /* Image scaled */
                {
                    xscale = (reqwidth - left_offset) / psheight;
                    yscale = (reqheight - bottom_offset) / pswidth;
                    *scale = (xscale < yscale) ? xscale : yscale;
                    /*
                    if (*scale > 1.0)
                      *scale = 1.0;
                   */
                }
                else /* Image clipped but not scaled */
                {
                    *scale = 1.0;
                }
                view_width = (!TIFF_DOUBLE_EQ(splitwidth, 0.0))
                                 ? splitwidth
                                 : *scale * psheight;
                view_height = (!TIFF_DOUBLE_EQ(splitheight, 0.0))
                                  ? splitheight
                                  : *scale * pswidth;
            }
            else /* Viewport not clipped to tiff2ps_maxPageHeight or
                    tiff2ps_maxPageWidth */
            {
                if ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ||
                    (!TIFF_DOUBLE_EQ(page_height, 0.0))) /* Image scaled */
                {
                    xscale = (reqwidth - left_offset) / psheight;
                    yscale = (reqheight - bottom_offset) / pswidth;

                    view_width = reqwidth;
                    view_height = reqheight;
                }
                else
                {
                    xscale = (pswidth - left_offset) / psheight;
                    yscale = (psheight - bottom_offset) / pswidth;

                    view_width = psheight;
                    view_height = pswidth;
                }
            }
            break;
        default:
            TIFFError("psPageSize", "Invalid rotation %d", *rotation);
            return (1);
    }

    if (!npages)
    {
        double pw =
            ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ? page_width : view_width);
        const char *pwStr =
            ((!TIFF_DOUBLE_EQ(page_width, 0.0)) ? "page_width" : "view_width");
        double ph =
            ((!TIFF_DOUBLE_EQ(page_height, 0.0)) ? page_height : view_height);
        const char *phStr =
            ((!TIFF_DOUBLE_EQ(page_height, 0.0)) ? "page_height"
                                                 : "view_height");
        /* Check for resonable range of double parameters representing
         * integer values, before casting to int32_t within tiff2ps_PSHead().
         * On error return(-1). */
        CHECK_DOUBLE_TO_INT32("psStart", pwStr, pw);
        CHECK_DOUBLE_TO_INT32("psStart", phStr, ph);
        CHECK_DOUBLE_TO_INT32("psStart", "ox", ox);
        CHECK_DOUBLE_TO_INT32("psStart", "oy", oy);
        tiff2ps_PSHead(fd, pw, ph, ox, oy);
    }

    *scale = (xscale < yscale) ? xscale : yscale;
    if (*scale > 1.0)
    {
        *scale = 1.0;
    }

    return (0);
}

int tiff2ps_get_viewport(double pgwidth, double pgheight, double pswidth,
                         double psheight, double *view_width,
                         double *view_height, int rotation)
{
    /* Only one of tiff2ps_maxPageHeight or tiff2ps_maxPageWidth can be
     * specified */
    if (!TIFF_DOUBLE_EQ(
            tiff2ps_maxPageHeight,
            0.0)) /* Clip the viewport to tiff2ps_maxPageHeight on each page */
    {
        if (!TIFF_DOUBLE_EQ(pgheight, 0.0) && pgheight < tiff2ps_maxPageHeight)
        {
            *view_height = pgheight * (double)PS_UNIT_SIZE;
        }
        else
        {
            *view_height = tiff2ps_maxPageHeight * (double)PS_UNIT_SIZE;
        }
        /*
         * if (tiff2ps_res_unit == RESUNIT_CENTIMETER)
         * *view_height /= 2.54f;
         */
    }
    else
    {
        if (!TIFF_DOUBLE_EQ(pgheight,
                            0.0)) /* User has set PageHeight with -h flag */
        {
            *view_height =
                pgheight * (double)PS_UNIT_SIZE; /* Postscript size for Page
                                                    Height in inches */
            /* if (tiff2ps_res_unit == RESUNIT_CENTIMETER)
             *  *view_height /= 2.54f;
             */
        }
        else /* If no width or height are specified, use the original size from
                image */
        {
            switch (rotation)
            {
                default:
                case 0:
                case 180:
                    *view_height = psheight;
                    break;
                case 90:
                case 270:
                    *view_height = pswidth;
                    break;
            }
        }
    }

    if (!TIFF_DOUBLE_EQ(
            tiff2ps_maxPageWidth,
            0.0)) /* Clip the viewport to tiff2ps_maxPageWidth on each page */
    {
        if (!TIFF_DOUBLE_EQ(pgwidth, 0.0) && pgwidth < tiff2ps_maxPageWidth)
        {
            *view_width = pgwidth * (double)PS_UNIT_SIZE;
        }
        else
        {
            *view_width = tiff2ps_maxPageWidth * (double)PS_UNIT_SIZE;
        }
        /* if (tiff2ps_res_unit == RESUNIT_CENTIMETER)
         *  *view_width /= 2.54f;
         */
    }
    else
    {
        if (!TIFF_DOUBLE_EQ(pgwidth,
                            0.0)) /* User has set PageWidth with -w flag */
        {
            *view_width =
                pgwidth *
                (double)
                    PS_UNIT_SIZE; /* Postscript size for Page Width in inches */
            /* if (tiff2ps_res_unit == RESUNIT_CENTIMETER)
             * *view_width /= 2.54f;
             */
        }
        else /* If no width or height are specified, use the original size from
                image */
        {
            switch (rotation)
            {
                default:
                case 0:
                case 180:
                    *view_width = pswidth;
                    break;
                case 90:
                case 270:
                    *view_width =
                        psheight; /* (*view_height / psheight) * psheight; */
                    break;
            }
        }
    }

    return (0);
}
