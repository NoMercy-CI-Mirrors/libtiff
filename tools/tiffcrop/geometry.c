/* tiffcrop.c -- a port of tiffcp.c extended to include manipulations of
 * the image data through additional options listed below
 *
 * Original code:
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 * Additions (c) Richard Nolde 2006-2010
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
 * IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS OR ANY OTHER COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL
 * DAMAGES OF ANY KIND, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND
 * ON ANY THEORY OF LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE
 * OR PERFORMANCE OF THIS SOFTWARE.
 */

#include "libport.h"
#include "tif_config.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

static int computeInputPixelOffsets(struct crop_mask *, struct image_data *,
                                    struct offset *);

#ifndef TIFFhowmany
#define TIFFhowmany(x, y)                                                      \
    ((((uint32_t)(x)) + (((uint32_t)(y)) - 1)) / ((uint32_t)(y)))
#endif

/* Compute pixel offsets into the image for margins and fixed regions */
static int computeInputPixelOffsets(struct crop_mask *crop,
                                    struct image_data *image,
                                    struct offset *off)
{
    double scale;
    float xres, yres;
    /* Values for these offsets are in pixels from start of image, not bytes,
     * and are indexed from zero to width - 1 or length - 1 */
    uint32_t tmargin, bmargin, lmargin, rmargin;
    uint32_t startx, endx; /* offsets of first and last columns to extract */
    uint32_t starty, endy; /* offsets of first and last row to extract */
    uint32_t width, length, crop_width, crop_length;
    uint32_t i, max_width, max_length, zwidth, zlength, buffsize;
    uint32_t x1, x2, y1, y2;

    if (image->res_unit != RESUNIT_INCH &&
        image->res_unit != RESUNIT_CENTIMETER)
    {
        xres = 1.0f;
        yres = 1.0f;
    }
    else
    {
        if ((TIFF_FLOAT_EQ(image->xres, 0.0f) ||
             TIFF_FLOAT_EQ(image->yres, 0.0f)) &&
            (crop->res_unit != RESUNIT_NONE) &&
            ((crop->crop_mode & CROP_REGIONS) ||
             (crop->crop_mode & CROP_MARGINS) ||
             (crop->crop_mode & CROP_LENGTH) || (crop->crop_mode & CROP_WIDTH)))
        {
            TIFFError("computeInputPixelOffsets",
                      "Cannot compute margins or fixed size sections without "
                      "image resolution");
            TIFFError("computeInputPixelOffsets",
                      "Specify units in pixels and try again");
            return (-1);
        }
        xres = image->xres;
        yres = image->yres;
    }

    /* Translate user units to image units */
    scale = 1.0;
    switch (crop->res_unit)
    {
        case RESUNIT_CENTIMETER:
            if (image->res_unit == RESUNIT_INCH)
            {
                scale = 1.0 / 2.54;
            }
            break;
        case RESUNIT_INCH:
            if (image->res_unit == RESUNIT_CENTIMETER)
            {
                scale = 2.54;
            }
            break;
        case RESUNIT_NONE: /* Dimensions in pixels */
        default:
            break;
    }

    if (crop->crop_mode & CROP_REGIONS)
    {
        max_width = max_length = 0;
        for (i = 0; i < crop->regions; i++)
        {
            if ((crop->res_unit == RESUNIT_INCH) ||
                (crop->res_unit == RESUNIT_CENTIMETER))
            {
                x1 = _TIFFClampDoubleToUInt32(crop->corners[i].X1 * scale *
                                              (double)xres);
                x2 = _TIFFClampDoubleToUInt32(crop->corners[i].X2 * scale *
                                              (double)xres);
                y1 = _TIFFClampDoubleToUInt32(crop->corners[i].Y1 * scale *
                                              (double)yres);
                y2 = _TIFFClampDoubleToUInt32(crop->corners[i].Y2 * scale *
                                              (double)yres);
            }
            else
            {
                x1 = _TIFFClampDoubleToUInt32(crop->corners[i].X1);
                x2 = _TIFFClampDoubleToUInt32(crop->corners[i].X2);
                y1 = _TIFFClampDoubleToUInt32(crop->corners[i].Y1);
                y2 = _TIFFClampDoubleToUInt32(crop->corners[i].Y2);
            }
            /* Every corner is assigned below, also when it is 0: the
             * region list is reused for each page, and a value left from a
             * larger earlier page lies outside this one (#1238).
             * a) Region needs to be within image sizes 0.. width-1; 0..length-1
             * b) Corners are expected to be submitted as top-left to
             * bottom-right. Therefore, check that and reorder input. (be aware
             * x,y are already casted to (uint32_t) and avoid (0 - 1) )
             */
            uint32_t aux;
            if (x1 > x2)
            {
                aux = x1;
                x1 = x2;
                x2 = aux;
            }
            if (y1 > y2)
            {
                aux = y1;
                y1 = y2;
                y2 = aux;
            }
            if (x1 > image->width - 1)
            {
                crop->regionlist[i].x1 = image->width - 1;
            }
            else if (x1 > 0)
            {
                crop->regionlist[i].x1 = (x1 - 1);
            }
            else
            {
                crop->regionlist[i].x1 = 0;
            }

            if (x2 > image->width - 1)
            {
                crop->regionlist[i].x2 = image->width - 1;
            }
            else if (x2 > 0)
            {
                crop->regionlist[i].x2 = (x2 - 1);
            }
            else
            {
                crop->regionlist[i].x2 = 0;
            }

            zwidth = crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;

            if (y1 > image->length - 1)
            {
                crop->regionlist[i].y1 = image->length - 1;
            }
            else if (y1 > 0)
            {
                crop->regionlist[i].y1 = (y1 - 1);
            }
            else
            {
                crop->regionlist[i].y1 = 0;
            }

            if (y2 > image->length - 1)
            {
                crop->regionlist[i].y2 = image->length - 1;
            }
            else if (y2 > 0)
            {
                crop->regionlist[i].y2 = (y2 - 1);
            }
            else
            {
                crop->regionlist[i].y2 = 0;
            }

            zlength = crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;
            if (zwidth > max_width)
            {
                max_width = zwidth;
            }
            if (zlength > max_length)
            {
                max_length = zlength;
            }

            if (tiffcrop_computeCropBufferSize32(&buffsize, zwidth, zlength,
                                                 image->spp, image->bps,
                                                 "computeInputPixelOffsets"))
            {
                return (-1);
            }

            crop->regionlist[i].buffsize = buffsize;
            {
                uint64_t bufftotal64 =
                    _TIFFAdd64(NULL, crop->bufftotal, buffsize,
                               "computeInputPixelOffsets");
                uint32_t bufftotal32 = _TIFFCastUInt64ToUInt32(
                    NULL, bufftotal64, "computeInputPixelOffsets");
                if (bufftotal64 == 0 || (bufftotal32 == 0 && bufftotal64 != 0))
                {
                    TIFFError("computeInputPixelOffsets",
                              "Integer overflow detected while accumulating "
                              "crop buffer size");
                    return (-1);
                }
                crop->bufftotal = bufftotal32;
            }

            /* For composite images with more than one region, the
             * combined_length or combined_width always needs to be equal,
             * respectively.
             * Otherwise, even the first section/region copy
             * action might cause buffer overrun. */
            if (crop->img_mode == COMPOSITE_IMAGES)
            {
                switch (crop->edge_ref)
                {
                    case EDGE_LEFT:
                    case EDGE_RIGHT:
                        if (i > 0 && zlength != crop->combined_length)
                        {
                            TIFFError(
                                "computeInputPixelOffsets",
                                "Only equal length regions can be combined for "
                                "-E left or right");
                            return (-1);
                        }
                        crop->combined_length = zlength;
                        crop->combined_width += zwidth;
                        break;
                    case EDGE_BOTTOM:
                    case EDGE_TOP: /* width from left, length from top */
                    default:
                        if (i > 0 && zwidth != crop->combined_width)
                        {
                            TIFFError("computeInputPixelOffsets",
                                      "Only equal width regions can be "
                                      "combined for -E "
                                      "top or bottom");
                            return (-1);
                        }
                        crop->combined_width = zwidth;
                        crop->combined_length += zlength;
                        break;
                }
            }
        }
        return (0);
    } /* crop_mode == CROP_REGIONS */

    /* Convert crop margins into offsets into image
     * Margins are expressed as pixel rows and columns, not bytes
     */
    if (crop->crop_mode & CROP_MARGINS)
    {
        if (crop->res_unit != RESUNIT_INCH &&
            crop->res_unit != RESUNIT_CENTIMETER)
        { /* User has specified pixels as reference unit */
            tmargin = _TIFFClampDoubleToUInt32(crop->margins[0]);
            lmargin = _TIFFClampDoubleToUInt32(crop->margins[1]);
            bmargin = _TIFFClampDoubleToUInt32(crop->margins[2]);
            rmargin = _TIFFClampDoubleToUInt32(crop->margins[3]);
        }
        else
        { /* inches or centimeters specified */
            tmargin = _TIFFClampDoubleToUInt32(crop->margins[0] * scale *
                                               (double)yres);
            lmargin = _TIFFClampDoubleToUInt32(crop->margins[1] * scale *
                                               (double)xres);
            bmargin = _TIFFClampDoubleToUInt32(crop->margins[2] * scale *
                                               (double)yres);
            rmargin = _TIFFClampDoubleToUInt32(crop->margins[3] * scale *
                                               (double)xres);
        }

        if (lmargin == 0xFFFFFFFFU || rmargin == 0xFFFFFFFFU ||
            (lmargin + rmargin) > image->width)
        {
            TIFFError("computeInputPixelOffsets",
                      "Combined left and right margins exceed image width");
            return (-1);
        }
        if (tmargin == 0xFFFFFFFFU || bmargin == 0xFFFFFFFFU ||
            (tmargin + bmargin) > image->length)
        {
            TIFFError("computeInputPixelOffsets",
                      "Combined top and bottom margins exceed image length");
            return (-1);
        }
    } /* crop_mode == CROP_MARGINS */
    else
    { /* no margins requested */
        tmargin = (uint32_t)0;
        lmargin = (uint32_t)0;
        bmargin = (uint32_t)0;
        rmargin = (uint32_t)0;
    }

    /* Width, height, and margins are expressed as pixel offsets into image */
    if (crop->res_unit != RESUNIT_INCH && crop->res_unit != RESUNIT_CENTIMETER)
    {
        if (crop->crop_mode & CROP_WIDTH)
        {
            width = _TIFFClampDoubleToUInt32(crop->width);
        }
        else
        {
            width = image->width - lmargin - rmargin;
        }

        if (crop->crop_mode & CROP_LENGTH)
        {
            length = _TIFFClampDoubleToUInt32(crop->length);
        }
        else
        {
            length = image->length - tmargin - bmargin;
        }
    }
    else
    {
        if (crop->crop_mode & CROP_WIDTH)
        {
            width = _TIFFClampDoubleToUInt32(crop->width * scale *
                                             (double)image->xres);
        }
        else
        {
            width = image->width - lmargin - rmargin;
        }

        if (crop->crop_mode & CROP_LENGTH)
        {
            length = _TIFFClampDoubleToUInt32(crop->length * scale *
                                              (double)image->yres);
        }
        else
        {
            length = image->length - tmargin - bmargin;
        }
    }

    off->tmargin = tmargin;
    off->bmargin = bmargin;
    off->lmargin = lmargin;
    off->rmargin = rmargin;

    /* Calculate regions defined by margins, width, and length.
     * Coordinates expressed as 0 to imagewidth - 1, imagelength - 1,
     * since they are used to compute offsets into buffers */
    switch (crop->edge_ref)
    {
        case EDGE_BOTTOM:
            startx = lmargin;
            if ((startx + width) >= (image->width - rmargin))
            {
                endx = image->width - rmargin - 1;
            }
            else
            {
                endx = startx + width - 1;
            }

            endy = image->length - bmargin - 1;
            if ((endy - length) <= tmargin)
            {
                starty = tmargin;
            }
            else
            {
                starty = endy - length + 1;
            }
            break;
        case EDGE_RIGHT:
            endx = image->width - rmargin - 1;
            if ((endx - width) <= lmargin)
            {
                startx = lmargin;
            }
            else
            {
                startx = endx - width + 1;
            }

            starty = tmargin;
            if ((starty + length) >= (image->length - bmargin))
            {
                endy = image->length - bmargin - 1;
            }
            else
            {
                endy = starty + length - 1;
            }
            break;
        case EDGE_TOP: /* width from left, length from top */
        case EDGE_LEFT:
        default:
            startx = lmargin;
            if ((startx + width) >= (image->width - rmargin))
            {
                endx = image->width - rmargin - 1;
            }
            else
            {
                endx = startx + width - 1;
            }

            starty = tmargin;
            if ((starty + length) >= (image->length - bmargin))
            {
                endy = image->length - bmargin - 1;
            }
            else
            {
                endy = starty + length - 1;
            }
            break;
    }
    off->startx = startx;
    off->starty = starty;
    off->endx = endx;
    off->endy = endy;

    /* Silence Coverity Scan warning because this seems to be a false positive.
     * "endx is known to be equal to 4294967295" might not be right here. */
    /* coverity[overflow_const:SUPPRESS] */
    if (endx + 1 <= startx)
    {
        TIFFError(
            "computeInputPixelOffsets",
            "Invalid left/right margins and /or image crop width requested");
        return (-1);
    }
    crop_width = endx - startx + 1;
    if (crop_width > image->width)
    {
        crop_width = image->width;
    }

    if (endy + 1 <= starty)
    {
        TIFFError(
            "computeInputPixelOffsets",
            "Invalid top/bottom margins and /or image crop length requested");
        return (-1);
    }
    crop_length = endy - starty + 1;
    if (crop_length > image->length)
    {
        crop_length = image->length;
    }

    off->crop_width = crop_width;
    off->crop_length = crop_length;

    return (0);
} /* end computeInputPixelOffsets */

/*
 * Translate crop options into pixel offsets for one or more regions of the
 * image. Options are applied in this order: margins, specific width and length,
 * zones, but all are optional. Margins are relative to each edge. Width, length
 * and zones are relative to the specified reference edge. Zones are expressed
 * as X:Y where X is the ordinal value in a set of Y equal sized portions. eg.
 * 2:3 would indicate the middle third of the region qualified by margins and
 * any explicit width and length specified. Regions are specified by coordinates
 * of the top left and lower right corners with range 1 to width or height.
 */

int tiffcrop_getCropOffsets(struct image_data *image, struct crop_mask *crop,
                            struct dump_opts *dump)
{
    struct offset offsets;
    int i;
    uint32_t uaux;
    uint32_t seg, total, need_buff = 0;
    uint32_t buffsize;
    uint32_t zwidth, zlength;

    memset(&offsets, '\0', sizeof(struct offset));
    crop->bufftotal = 0;
    crop->combined_width = (uint32_t)0;
    crop->combined_length = (uint32_t)0;
    crop->selections = 0;

    /* Compute pixel offsets if margins or fixed width or length specified */
    if ((crop->crop_mode & CROP_MARGINS) || (crop->crop_mode & CROP_REGIONS) ||
        (crop->crop_mode & CROP_LENGTH) || (crop->crop_mode & CROP_WIDTH))
    {
        if (computeInputPixelOffsets(crop, image, &offsets))
        {
            TIFFError("getCropOffsets", "Unable to compute crop margins");
            return (-1);
        }
        need_buff = TRUE;
        crop->selections = crop->regions;
        /* Regions are only calculated from top and left edges with no margins
         */
        if (crop->crop_mode & CROP_REGIONS)
        {
            return (0);
        }
    }
    else
    { /* cropped area is the full image */
        offsets.tmargin = 0;
        offsets.lmargin = 0;
        offsets.bmargin = 0;
        offsets.rmargin = 0;
        offsets.crop_width = image->width;
        offsets.crop_length = image->length;
        offsets.startx = 0;
        offsets.endx = image->width - 1;
        offsets.starty = 0;
        offsets.endy = image->length - 1;
        need_buff = FALSE;
    }

    if (dump->outfile != NULL)
    {
        tiffcrop_dump_info(dump->outfile, dump->format, "",
                           "Margins: Top: %" PRIu32 "  Left: %" PRIu32
                           "  Bottom: %" PRIu32 "  Right: %" PRIu32,
                           offsets.tmargin, offsets.lmargin, offsets.bmargin,
                           offsets.rmargin);
        tiffcrop_dump_info(
            dump->outfile, dump->format, "",
            "Crop region within margins: Adjusted Width:  %6" PRIu32
            "  Length: %6" PRIu32,
            offsets.crop_width, offsets.crop_length);
    }

    if (!(crop->crop_mode & CROP_ZONES)) /* no crop zones requested */
    {
        if (need_buff == FALSE) /* No margins or fixed width or length areas */
        {
            crop->selections = 0;
            crop->combined_width = image->width;
            crop->combined_length = image->length;
            return (0);
        }
        else
        {
            /* Use one region for margins and fixed width or length areas
             * even though it was not formally declared as a region.
             */
            crop->selections = 1;
            crop->zones = 1;
            crop->zonelist[0].total = 1;
            crop->zonelist[0].position = 1;
        }
    }
    else
    {
        crop->selections = crop->zones;
    }

    /* Initialize regions iterator i */
    i = 0;
    for (int j = 0; j < crop->zones; j++)
    {
        seg = (uint32_t)crop->zonelist[j].position;
        total = (uint32_t)crop->zonelist[j].total;

        /* check for not allowed zone cases like 0:0; 4:3; or negative ones etc.
         * and skip that input */
        if (crop->zonelist[j].position < 0 || crop->zonelist[j].total < 0)
        {
            TIFFError("getCropOffsets",
                      "Negative crop zone values %d:%d are not allowed, thus "
                      "skipped.",
                      crop->zonelist[j].position, crop->zonelist[j].total);
            continue;
        }
        if (seg == 0 || total == 0 || seg > total)
        {
            TIFFError("getCropOffsets",
                      "Crop zone %u:%u is out of specification, thus skipped.",
                      seg, total);
            continue;
        }

        switch (crop->edge_ref)
        {
            case EDGE_LEFT: /* zones from left to right, length from top */
                zlength = offsets.crop_length;
                crop->regionlist[i].y1 = offsets.starty;
                crop->regionlist[i].y2 = offsets.endy;

                crop->regionlist[i].x1 =
                    offsets.startx +
                    (uint32_t)(offsets.crop_width * 1.0 * (seg - 1) / total);
                /* FAULT: IMHO in the old code here, the calculation of x2 was
                 * based on wrong assumptions. The whole image was assumed and
                 * 'endy' and 'starty' are not respected anymore!*/
                /* NEW PROPOSED Code: Assumption: offsets are within image with
                 * top left corner as origin (0,0) and 'start' <= 'end'. */
                if (crop->regionlist[i].x1 > offsets.endx)
                {
                    crop->regionlist[i].x1 = offsets.endx;
                }
                else if (crop->regionlist[i].x1 >= image->width)
                {
                    crop->regionlist[i].x1 = image->width - 1;
                }

                crop->regionlist[i].x2 =
                    offsets.startx +
                    (uint32_t)(offsets.crop_width * 1.0 * seg / total);
                if (crop->regionlist[i].x2 > 0)
                {
                    crop->regionlist[i].x2 = crop->regionlist[i].x2 - 1;
                }
                if (crop->regionlist[i].x2 < crop->regionlist[i].x1)
                {
                    crop->regionlist[i].x2 = crop->regionlist[i].x1;
                }
                else if (crop->regionlist[i].x2 > offsets.endx)
                {
                    crop->regionlist[i].x2 = offsets.endx;
                }
                else if (crop->regionlist[i].x2 >= image->width)
                {
                    crop->regionlist[i].x2 = image->width - 1;
                }
                zwidth = crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;

                /* This is passed to extractCropZone or extractCompositeZones */
                crop->combined_length = zlength;
                if (crop->exp_mode == COMPOSITE_IMAGES)
                {
                    if (tiffcrop_safeAccumUInt32(&crop->combined_width, zwidth,
                                                 "getCropOffsets",
                                                 "zone width"))
                    {
                        return -1;
                    }
                }
                else
                {
                    crop->combined_width = zwidth;
                }

                /* When the degrees clockwise rotation is 90 or 270, check the
                 * boundary */
                if (((crop->rotation == 90) || (crop->rotation == 270)) &&
                    ((crop->combined_length > image->width) ||
                     (crop->combined_width > image->length)))
                {
                    TIFFError("getCropOffsets",
                              "The crop size exceeds the image boundary size");
                    return -1;
                }

                break;
            case EDGE_BOTTOM: /* width from left, zones from bottom to top */
                zwidth = offsets.crop_width;
                crop->regionlist[i].x1 = offsets.startx;
                crop->regionlist[i].x2 = offsets.endx;

                /* FAULT: IMHO in the old code here, the calculation of y1/y2
                 * was based on wrong assumptions. The whole image was assumed
                 * and 'endy' and 'starty' are not respected anymore!*/
                /* NEW PROPOSED Code: Assumption: offsets are within image with
                 * top left corner as origin (0,0) and 'start' <= 'end'. */
                uaux = (uint32_t)(offsets.crop_length * 1.0 * seg / total);
                if (uaux <= offsets.endy + 1)
                {
                    crop->regionlist[i].y1 = offsets.endy - uaux + 1;
                }
                else
                {
                    crop->regionlist[i].y1 = 0;
                }
                if (crop->regionlist[i].y1 < offsets.starty)
                {
                    crop->regionlist[i].y1 = offsets.starty;
                }

                uaux =
                    (uint32_t)(offsets.crop_length * 1.0 * (seg - 1) / total);
                if (uaux <= offsets.endy)
                {
                    crop->regionlist[i].y2 = offsets.endy - uaux;
                }
                else
                {
                    crop->regionlist[i].y2 = 0;
                }
                if (crop->regionlist[i].y2 < offsets.starty)
                {
                    crop->regionlist[i].y2 = offsets.starty;
                }
                zlength = crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;

                /* This is passed to extractCropZone or extractCompositeZones */
                if (crop->exp_mode == COMPOSITE_IMAGES)
                {
                    if (tiffcrop_safeAccumUInt32(&crop->combined_length,
                                                 zlength, "getCropOffsets",
                                                 "zone length"))
                    {
                        return -1;
                    }
                }
                else
                {
                    crop->combined_length = zlength;
                }
                crop->combined_width = zwidth;

                /* When the degrees clockwise rotation is 90 or 270, check the
                 * boundary */
                if (((crop->rotation == 90) || (crop->rotation == 270)) &&
                    ((crop->combined_length > image->width) ||
                     (crop->combined_width > image->length)))
                {
                    TIFFError("getCropOffsets",
                              "The crop size exceeds the image boundary size");
                    return -1;
                }

                break;
            case EDGE_RIGHT: /* zones from right to left, length from top */
                zlength = offsets.crop_length;
                crop->regionlist[i].y1 = offsets.starty;
                crop->regionlist[i].y2 = offsets.endy;

                crop->regionlist[i].x1 =
                    offsets.startx + (uint32_t)((double)offsets.crop_width *
                                                (double)(total - seg) / total);
                /* FAULT: IMHO from here on, the calculation of y2 are based on
                 * wrong assumptions. The whole image is assumed and 'endy' and
                 * 'starty' are not respected anymore!*/
                /* NEW PROPOSED Code: Assumption: offsets are within image with
                 * top left corner as origin (0,0) and 'start' <= 'end'. */
                uaux = (uint32_t)(offsets.crop_width * 1.0 * seg / total);
                if (uaux <= offsets.endx + 1)
                {
                    crop->regionlist[i].x1 = offsets.endx - uaux + 1;
                }
                else
                {
                    crop->regionlist[i].x1 = 0;
                }
                if (crop->regionlist[i].x1 < offsets.startx)
                {
                    crop->regionlist[i].x1 = offsets.startx;
                }

                uaux = (uint32_t)(offsets.crop_width * 1.0 * (seg - 1) / total);
                if (uaux <= offsets.endx)
                {
                    crop->regionlist[i].x2 = offsets.endx - uaux;
                }
                else
                {
                    crop->regionlist[i].x2 = 0;
                }
                if (crop->regionlist[i].x2 < offsets.startx)
                {
                    crop->regionlist[i].x2 = offsets.startx;
                }
                if (crop->regionlist[i].x2 < crop->regionlist[i].x1)
                {
                    TIFFError("getCropOffsets", "Invalid zone width");
                    return -1;
                }
                zwidth = crop->regionlist[i].x2 - crop->regionlist[i].x1 + 1;

                /* This is passed to extractCropZone or extractCompositeZones */
                crop->combined_length = zlength;
                if (crop->exp_mode == COMPOSITE_IMAGES)
                {
                    if (tiffcrop_safeAccumUInt32(&crop->combined_width, zwidth,
                                                 "getCropOffsets",
                                                 "zone width"))
                    {
                        return -1;
                    }
                }
                else
                {
                    crop->combined_width = zwidth;
                }

                /* When the degrees clockwise rotation is 90 or 270, check the
                 * boundary */
                if (((crop->rotation == 90) || (crop->rotation == 270)) &&
                    ((crop->combined_length > image->width) ||
                     (crop->combined_width > image->length)))
                {
                    TIFFError("getCropOffsets",
                              "The crop size exceeds the image boundary size");
                    return -1;
                }

                break;
            case EDGE_TOP: /* width from left, zones from top to bottom */
            default:
                zwidth = offsets.crop_width;
                crop->regionlist[i].x1 = offsets.startx;
                crop->regionlist[i].x2 = offsets.endx;

                crop->regionlist[i].y1 =
                    offsets.starty +
                    (uint32_t)(offsets.crop_length * 1.0 * (seg - 1) / total);
                if (crop->regionlist[i].y1 > offsets.endy)
                {
                    crop->regionlist[i].y1 = offsets.endy;
                }
                else if (crop->regionlist[i].y1 >= image->length)
                {
                    crop->regionlist[i].y1 = image->length - 1;
                }

                /* FAULT: IMHO from here on, the calculation of y2 are based on
                 * wrong assumptions. The whole image is assumed and 'endy' and
                 * 'starty' are not respected anymore!*/
                /* OLD Code:
                test = offsets.starty + (uint32_t)(offsets.crop_length * 1.0 *
                seg / total); if (test < 1 ) crop->regionlist[i].y2 = 0; else
                  {
                  if (test > (int32_t)(image->length - 1))
                    crop->regionlist[i].y2 = image->length - 1;
                  else
                    crop->regionlist[i].y2 = test - 1;
                  }
                */
                /* NEW PROPOSED Code: Assumption: offsets are within image with
                 * top left corner as origin (0,0) and 'start' <= 'end'. */
                crop->regionlist[i].y2 =
                    offsets.starty +
                    (uint32_t)(offsets.crop_length * 1.0 * seg / total);
                if (crop->regionlist[i].y2 > 0)
                {
                    crop->regionlist[i].y2 = crop->regionlist[i].y2 - 1;
                }
                if (crop->regionlist[i].y2 < crop->regionlist[i].y1)
                {
                    crop->regionlist[i].y2 = crop->regionlist[i].y1;
                }
                else if (crop->regionlist[i].y2 > offsets.endy)
                {
                    crop->regionlist[i].y2 = offsets.endy;
                }
                else if (crop->regionlist[i].y2 >= image->length)
                {
                    crop->regionlist[i].y2 = image->length - 1;
                }

                zlength = crop->regionlist[i].y2 - crop->regionlist[i].y1 + 1;

                /* This is passed to extractCropZone or extractCompositeZones */
                if (crop->exp_mode == COMPOSITE_IMAGES)
                {
                    if (tiffcrop_safeAccumUInt32(&crop->combined_length,
                                                 zlength, "getCropOffsets",
                                                 "zone length"))
                    {
                        return -1;
                    }
                }
                else
                {
                    crop->combined_length = zlength;
                }
                crop->combined_width = zwidth;

                /* When the degrees clockwise rotation is 90 or 270, check the
                 * boundary */
                if (((crop->rotation == 90) || (crop->rotation == 270)) &&
                    ((crop->combined_length > image->width) ||
                     (crop->combined_width > image->length)))
                {
                    TIFFError("getCropOffsets",
                              "The crop size exceeds the image boundary size");
                    return -1;
                }

                break;
        } /* end switch statement */

        if (tiffcrop_computeCropBufferSize32(&buffsize, zwidth, zlength,
                                             image->spp, image->bps,
                                             "getCropOffsets"))
        {
            return (-1);
        }
        crop->regionlist[i].width = zwidth;
        crop->regionlist[i].length = zlength;
        crop->regionlist[i].buffsize = buffsize;
        {
            uint64_t bufftotal64 =
                _TIFFAdd64(NULL, crop->bufftotal, buffsize, "getCropOffsets");
            uint32_t bufftotal32 =
                _TIFFCastUInt64ToUInt32(NULL, bufftotal64, "getCropOffsets");
            if (bufftotal64 == 0 || (bufftotal32 == 0 && bufftotal64 != 0))
            {
                TIFFError("getCropOffsets",
                          "Integer overflow detected while accumulating crop "
                          "buffer size");
                return (-1);
            }
            crop->bufftotal = bufftotal32;
        }

        if (dump->outfile != NULL)
        {
            tiffcrop_dump_info(dump->outfile, dump->format, "",
                               "Zone %d, width: %4" PRIu32 ", length: %4" PRIu32
                               ", x1: %4" PRIu32 "  x2: %4" PRIu32
                               "  y1: %4" PRIu32 "  y2: %4" PRIu32,
                               i + 1, zwidth, zlength, crop->regionlist[i].x1,
                               crop->regionlist[i].x2, crop->regionlist[i].y1,
                               crop->regionlist[i].y2);
        }
        /* increment regions iterator */
        i++;
    }
    /* set number of generated regions out of given zones */
    crop->selections = (uint16_t)i;
    return (0);
} /* end tiffcrop_getCropOffsets */

int tiffcrop_computeOutputPixelOffsets(struct crop_mask *crop,
                                       struct image_data *image,
                                       struct pagedef *page,
                                       struct pageseg *sections,
                                       struct dump_opts *dump)
{
    double scale;
    double pwidth, plength;    /* Output page width and length in user units*/
    uint32_t iwidth, ilength;  /* Input image width and length in pixels*/
    uint32_t owidth, olength;  /* Output image width and length in pixels*/
    uint32_t orows, ocols;     /* rows and cols for output */
    uint32_t hmargin, vmargin; /* Horizontal and vertical margins */
    uint32_t x1, x2, y1, y2, line_bytes;
    /* unsigned int orientation; */
    uint32_t i, j, k;

    scale = 1.0;
    if (page->res_unit == RESUNIT_NONE)
    {
        page->res_unit = image->res_unit;
    }

    switch (image->res_unit)
    {
        case RESUNIT_CENTIMETER:
            if (page->res_unit == RESUNIT_INCH)
            {
                scale = 1.0 / 2.54;
            }
            break;
        case RESUNIT_INCH:
            if (page->res_unit == RESUNIT_CENTIMETER)
            {
                scale = 2.54;
            }
            break;
        case RESUNIT_NONE: /* Dimensions in pixels */
        default:
            break;
    }

    /* get width, height, resolutions of input image selection */
    if (crop->combined_width > 0)
    {
        iwidth = crop->combined_width;
    }
    else
    {
        iwidth = image->width;
    }
    if (crop->combined_length > 0)
    {
        ilength = crop->combined_length;
    }
    else
    {
        ilength = image->length;
    }

    if (page->hres <= 1.0)
    {
        page->hres = (double)image->xres;
    }
    if (page->vres <= 1.0)
    {
        page->vres = (double)image->yres;
    }

    if ((page->hres < 1.0) || (page->vres < 1.0))
    {
        TIFFError("computeOutputPixelOffsets",
                  "Invalid horizontal or vertical resolution specified or read "
                  "from input image");
        return (1);
    }

    /* If no page sizes are being specified, we just use the input image size to
     * calculate maximum margins that can be taken from image.
     */
    if (page->width <= 0)
    {
        pwidth = iwidth;
    }
    else
    {
        pwidth = page->width;
    }

    if (page->length <= 0)
    {
        plength = ilength;
    }
    else
    {
        plength = page->length;
    }

    if (dump->debug)
    {
        TIFFError("",
                  "Page size: %s, Vres: %3.2f, Hres: %3.2f, "
                  "Hmargin: %3.2f, Vmargin: %3.2f",
                  page->name, page->vres, page->hres, page->hmargin,
                  page->vmargin);
        TIFFError("",
                  "Res_unit: %" PRIu16
                  ", Scale: %3.2f, Page width: %3.2f, length: %3.2f",
                  page->res_unit, scale, pwidth, plength);
    }

    /* compute margins at specified unit and resolution */
    if (page->mode & PAGE_MODE_MARGINS)
    {
        /* whole bytes per sample */
        const uint32_t bytes_per_sample = ((uint32_t)image->bps + 7) / 8;

        if (page->res_unit == RESUNIT_INCH ||
            page->res_unit == RESUNIT_CENTIMETER)
        { /* inches or centimeters specified */
            hmargin = _TIFFClampDoubleToUInt32(page->hmargin * scale *
                                               page->hres * bytes_per_sample);
            vmargin = _TIFFClampDoubleToUInt32(page->vmargin * scale *
                                               page->vres * bytes_per_sample);
        }
        else
        { /* Otherwise user has specified pixels as reference unit */
            hmargin = _TIFFClampDoubleToUInt32(page->hmargin * scale *
                                               bytes_per_sample);
            vmargin = _TIFFClampDoubleToUInt32(page->vmargin * scale *
                                               bytes_per_sample);
        }

        if (hmargin == 0xFFFFFFFFU || (hmargin * 2.0) > (pwidth * page->hres))
        {
            TIFFError("computeOutputPixelOffsets",
                      "Combined left and right margins exceed page width");
            return (-1);
        }
        if (vmargin == 0xFFFFFFFFU || (vmargin * 2.0) > (plength * page->vres))
        {
            TIFFError("computeOutputPixelOffsets",
                      "Combined top and bottom margins exceed page length");
            return (-1);
        }
    }
    else
    {
        hmargin = 0;
        vmargin = 0;
    }

    if (page->mode & PAGE_MODE_ROWSCOLS)
    {
        /* Maybe someday but not for now */
        if (page->mode & PAGE_MODE_MARGINS)
        {
            TIFFError(
                "computeOutputPixelOffsets",
                "Output margins cannot be specified with rows and columns");
        }

        owidth = TIFFhowmany(iwidth, page->cols);
        olength = TIFFhowmany(ilength, page->rows);
    }
    else
    {
        if (page->mode & PAGE_MODE_PAPERSIZE)
        {
            owidth =
                _TIFFClampDoubleToUInt32((pwidth * page->hres) - (hmargin * 2));
            olength = _TIFFClampDoubleToUInt32((plength * page->vres) -
                                               (vmargin * 2));
        }
        else
        {
            owidth =
                _TIFFClampDoubleToUInt32(iwidth - (hmargin * 2 * page->hres));
            olength =
                _TIFFClampDoubleToUInt32(ilength - (vmargin * 2 * page->vres));
        }
    }

    if (owidth > iwidth)
    {
        owidth = iwidth;
    }
    if (olength > ilength)
    {
        olength = ilength;
    }

    if (owidth == 0 || olength == 0)
    {
        TIFFError("computeOutputPixelOffsets",
                  "Integer overflow when calculating the number of pages");
        exit(EXIT_FAILURE);
    }

    /* Compute the number of pages required for Portrait or Landscape */
    switch (page->orient)
    {
        case ORIENTATION_NONE:
        case ORIENTATION_PORTRAIT:
            ocols = TIFFhowmany(iwidth, owidth);
            orows = TIFFhowmany(ilength, olength);
            /* orientation = ORIENTATION_PORTRAIT; */
            break;

        case ORIENTATION_LANDSCAPE:
            ocols = TIFFhowmany(iwidth, olength);
            orows = TIFFhowmany(ilength, owidth);
            x1 = olength;
            olength = owidth;
            owidth = x1;
            /* orientation = ORIENTATION_LANDSCAPE; */
            break;

        case ORIENTATION_AUTO:
        default:
            x1 = TIFFhowmany(iwidth, owidth);
            x2 = TIFFhowmany(ilength, olength);
            y1 = TIFFhowmany(iwidth, olength);
            y2 = TIFFhowmany(ilength, owidth);

            {
                uint64_t portrait_pages =
                    _TIFFMultiply64(NULL, x1, x2, "page count");
                uint64_t landscape_pages =
                    _TIFFMultiply64(NULL, y1, y2, "page count");
                if ((portrait_pages == 0 && x1 != 0 && x2 != 0) ||
                    (landscape_pages == 0 && y1 != 0 && y2 != 0))
                {
                    TIFFError("computeOutputPixelOffsets",
                              "Integer overflow detected while calculating "
                              "page count");
                    return (1);
                }
                if (portrait_pages < landscape_pages)
                { /* Portrait */
                    ocols = x1;
                    orows = x2;
                    /* orientation = ORIENTATION_PORTRAIT; */
                }
                else
                { /* Landscape */
                    ocols = y1;
                    orows = y2;
                    x1 = olength;
                    olength = owidth;
                    owidth = x1;
                    /* orientation = ORIENTATION_LANDSCAPE; */
                }
            }
    }

    if (ocols < 1)
    {
        ocols = 1;
    }
    if (orows < 1)
    {
        orows = 1;
    }

    /* Always return rows and cols from calculation above.
     * (correct values needed external to this function)
     * Warn, if user input settings has been changed.
     */

    if ((page->rows > 0) && (page->rows != orows))
    {
        TIFFError("computeOutputPixelOffsets",
                  "Number of user input section rows down (%" PRIu32
                  ") was changed to (%" PRIu32 ")",
                  page->rows, orows);
    }
    page->rows = orows;
    if ((page->cols > 0) && (page->cols != ocols))
    {
        TIFFError("computeOutputPixelOffsets",
                  "Number of user input section cols across (%" PRIu32
                  ") was changed to (%" PRIu32 ")",
                  page->cols, ocols);
    }
    page->cols = ocols;

    if ((orows == 0) || (ocols == 0) || (ocols > (MAX_SECTIONS / orows)))
    {
        TIFFError("computeOutputPixelOffsets",
                  "Rows and Columns exceed maximum sections\nIncrease "
                  "resolution or reduce sections");
        return (-1);
    }
    {
        uint64_t total_sections64 =
            _TIFFMultiply64(NULL, orows, ocols, "subdivision count");
        page->total_sections = _TIFFCastUInt64ToUInt32(NULL, total_sections64,
                                                       "subdivision count");
        if (total_sections64 == 0 || page->total_sections == 0)
        {
            TIFFError("computeOutputPixelOffsets",
                      "Integer overflow computing subdivision count");
            return (-1);
        }
    }

    {
        uint64_t line_bytes64 = _TIFFComputeRowSize64(
            NULL, owidth, image->spp, image->bps, "section row size");
        if (line_bytes64 == 0)
        {
            TIFFError("computeOutputPixelOffsets",
                      "Integer overflow detected while calculating row size");
            return (-1);
        }
        line_bytes =
            _TIFFCastUInt64ToUInt32(NULL, line_bytes64, "section row size");
        if (line_bytes == 0)
        {
            TIFFError("computeOutputPixelOffsets",
                      "Section row size exceeds UINT32_MAX");
            return (-1);
        }
    }

    /* build the list of offsets for each output section */
    for (k = 0, i = 0; i < orows; i++)
    {
        y1 = (olength * i);
        y2 = olength * (i + 1) - 1;
        if (y2 >= ilength)
        {
            y2 = ilength - 1;
        }
        for (j = 0; (j < ocols) && (k < MAX_SECTIONS); j++, k++)
        {
            x1 = (owidth * j);
            x2 = owidth * (j + 1) - 1;
            if (x2 >= iwidth)
            {
                x2 = iwidth - 1;
            }
            sections[k].x1 = x1;
            sections[k].x2 = x2;
            sections[k].y1 = y1;
            sections[k].y2 = y2;
            {
                uint64_t buffsize64 = _TIFFMultiply64(NULL, line_bytes, olength,
                                                      "section buffer size");
                uint32_t buffsize = _TIFFCastUInt64ToUInt32(
                    NULL, buffsize64, "section buffer size");
                if (buffsize64 == 0 || buffsize == 0)
                {
                    TIFFError("computeOutputPixelOffsets",
                              "Section buffer size exceeds UINT32_MAX");
                    return (-1);
                }
                sections[k].buffsize = buffsize;
            }
            sections[k].position = (int)(k + 1);
            sections[k].total = (int)page->total_sections;
        }
    }
    return (0);
} /* end tiffcrop_computeOutputPixelOffsets */
