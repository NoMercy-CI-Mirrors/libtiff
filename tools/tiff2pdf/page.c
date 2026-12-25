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

#include <limits.h>
#include <math.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

static void t2p_compose_pdf_page_orient(T2P_BOX *, uint16_t);
static void t2p_compose_pdf_page_orient_flip(T2P_BOX *, uint16_t);

/*
        This function composes the page size and image and tile locations on a
   page.
*/

void t2p_compose_pdf_page(T2P *t2p)
{

    uint32_t i = 0;
    uint32_t i2 = 0;
    T2P_TILE *tiles = NULL;
    T2P_BOX *boxp = NULL;
    uint32_t tilecountx = 0;
    uint32_t tilecounty = 0;
    uint32_t tilewidth = 0;
    uint32_t tilelength = 0;
    int istiled = 0;
    float f = 0;
    float width_ratio = 0;
    float length_ratio = 0;

    t2p->pdf_xres = t2p->tiff_xres;
    t2p->pdf_yres = t2p->tiff_yres;
    if (t2p->pdf_overrideres)
    {
        t2p->pdf_xres = t2p->pdf_defaultxres;
        t2p->pdf_yres = t2p->pdf_defaultyres;
    }
    if (TIFF_FLOAT_EQ(t2p->pdf_xres, 0.0f))
    {
        t2p->pdf_xres = t2p->pdf_defaultxres;
    }
    if (TIFF_FLOAT_EQ(t2p->pdf_yres, 0.0f))
    {
        t2p->pdf_yres = t2p->pdf_defaultyres;
    }
    if (t2p->pdf_image_fillpage)
    {
        width_ratio = t2p->pdf_defaultpagewidth / (float)t2p->tiff_width;
        length_ratio = t2p->pdf_defaultpagelength / (float)t2p->tiff_length;
        if (width_ratio < length_ratio)
        {
            t2p->pdf_imagewidth = t2p->pdf_defaultpagewidth;
            t2p->pdf_imagelength = (float)t2p->tiff_length * width_ratio;
        }
        else
        {
            t2p->pdf_imagewidth = (float)t2p->tiff_width * length_ratio;
            t2p->pdf_imagelength = t2p->pdf_defaultpagelength;
        }
    }
    else if (t2p->tiff_resunit != RESUNIT_CENTIMETER /* RESUNIT_NONE and */
             && t2p->tiff_resunit != RESUNIT_INCH)
    { /* other cases */
        t2p->pdf_imagewidth = ((float)(t2p->tiff_width)) / t2p->pdf_xres;
        t2p->pdf_imagelength = ((float)(t2p->tiff_length)) / t2p->pdf_yres;
    }
    else
    {
        t2p->pdf_imagewidth =
            ((float)(t2p->tiff_width)) * PS_UNIT_SIZE / t2p->pdf_xres;
        t2p->pdf_imagelength =
            ((float)(t2p->tiff_length)) * PS_UNIT_SIZE / t2p->pdf_yres;
    }
    if (t2p->pdf_overridepagesize != 0)
    {
        t2p->pdf_pagewidth = t2p->pdf_defaultpagewidth;
        t2p->pdf_pagelength = t2p->pdf_defaultpagelength;
    }
    else
    {
        t2p->pdf_pagewidth = t2p->pdf_imagewidth;
        t2p->pdf_pagelength = t2p->pdf_imagelength;
    }
    t2p->pdf_mediabox.x1 = 0.0f;
    t2p->pdf_mediabox.y1 = 0.0f;
    t2p->pdf_mediabox.x2 = t2p->pdf_pagewidth;
    t2p->pdf_mediabox.y2 = t2p->pdf_pagelength;
    t2p->pdf_imagebox.x1 = 0.0f;
    t2p->pdf_imagebox.y1 = 0.0f;
    t2p->pdf_imagebox.x2 = t2p->pdf_imagewidth;
    t2p->pdf_imagebox.y2 = t2p->pdf_imagelength;
    if (t2p->pdf_overridepagesize != 0)
    {
        t2p->pdf_imagebox.x1 +=
            ((t2p->pdf_pagewidth - t2p->pdf_imagewidth) / 2.0f);
        t2p->pdf_imagebox.y1 +=
            ((t2p->pdf_pagelength - t2p->pdf_imagelength) / 2.0f);
        t2p->pdf_imagebox.x2 +=
            ((t2p->pdf_pagewidth - t2p->pdf_imagewidth) / 2.0f);
        t2p->pdf_imagebox.y2 +=
            ((t2p->pdf_pagelength - t2p->pdf_imagelength) / 2.0f);
    }
    if (t2p->tiff_orientation > 4)
    {
        f = t2p->pdf_mediabox.x2;
        t2p->pdf_mediabox.x2 = t2p->pdf_mediabox.y2;
        t2p->pdf_mediabox.y2 = f;
    }
    istiled = ((t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecount == 0) ? 0 : 1;
    if (istiled == 0)
    {
        t2p_compose_pdf_page_orient(&(t2p->pdf_imagebox),
                                    t2p->tiff_orientation);
        return;
    }
    else
    {
        tilewidth = (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilewidth;
        tilelength = (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilelength;
        if (tilewidth > INT_MAX || tilelength > INT_MAX ||
            t2p->tiff_width > INT_MAX - tilewidth ||
            t2p->tiff_length > INT_MAX - tilelength)
        {
            TIFFError(TIFF2PDF_MODULE, "Integer overflow");
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
        tilecountx = (t2p->tiff_width + tilewidth - 1) / tilewidth;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecountx = tilecountx;
        tilecounty = (t2p->tiff_length + tilelength - 1) / tilelength;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecounty = tilecounty;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_edgetilewidth =
            t2p->tiff_width % tilewidth;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_edgetilelength =
            t2p->tiff_length % tilelength;
        tiles = (t2p->tiff_tiles[t2p->pdf_page]).tiles_tiles;
        for (i2 = 0; i2 < tilecounty - 1; i2++)
        {
            for (i = 0; i < tilecountx - 1; i++)
            {
                boxp = &(tiles[i2 * tilecountx + i].tile_box);
                boxp->x1 =
                    t2p->pdf_imagebox.x1 +
                    ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                     (float)t2p->tiff_width);
                boxp->x2 =
                    t2p->pdf_imagebox.x1 +
                    ((t2p->pdf_imagewidth * (float)(i + 1) * (float)tilewidth) /
                     (float)t2p->tiff_width);
                boxp->y1 = t2p->pdf_imagebox.y2 -
                           ((t2p->pdf_imagelength * (float)(i2 + 1) *
                             (float)tilelength) /
                            (float)t2p->tiff_length);
                boxp->y2 =
                    t2p->pdf_imagebox.y2 -
                    ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                     (float)t2p->tiff_length);
            }
            boxp = &(tiles[i2 * tilecountx + i].tile_box);
            boxp->x1 = t2p->pdf_imagebox.x1 +
                       ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                        (float)t2p->tiff_width);
            boxp->x2 = t2p->pdf_imagebox.x2;
            boxp->y1 =
                t2p->pdf_imagebox.y2 -
                ((t2p->pdf_imagelength * (float)(i2 + 1) * (float)tilelength) /
                 (float)t2p->tiff_length);
            boxp->y2 = t2p->pdf_imagebox.y2 -
                       ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                        (float)t2p->tiff_length);
        }
        for (i = 0; i < tilecountx - 1; i++)
        {
            boxp = &(tiles[i2 * tilecountx + i].tile_box);
            boxp->x1 = t2p->pdf_imagebox.x1 +
                       ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                        (float)t2p->tiff_width);
            boxp->x2 =
                t2p->pdf_imagebox.x1 +
                ((t2p->pdf_imagewidth * (float)(i + 1) * (float)tilewidth) /
                 (float)t2p->tiff_width);
            boxp->y1 = t2p->pdf_imagebox.y1;
            boxp->y2 = t2p->pdf_imagebox.y2 -
                       ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                        (float)t2p->tiff_length);
        }
        boxp = &(tiles[i2 * tilecountx + i].tile_box);
        boxp->x1 = t2p->pdf_imagebox.x1 +
                   ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                    (float)t2p->tiff_width);
        boxp->x2 = t2p->pdf_imagebox.x2;
        boxp->y1 = t2p->pdf_imagebox.y1;
        boxp->y2 = t2p->pdf_imagebox.y2 -
                   ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                    (float)t2p->tiff_length);
    }
    if (t2p->tiff_orientation == 0 || t2p->tiff_orientation == 1)
    {
        for (i = 0; i < (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecount; i++)
        {
            t2p_compose_pdf_page_orient(&(tiles[i].tile_box), 0);
        }
        return;
    }
    for (i = 0; i < (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecount; i++)
    {
        boxp = &(tiles[i].tile_box);
        boxp->x1 -= t2p->pdf_imagebox.x1;
        boxp->x2 -= t2p->pdf_imagebox.x1;
        boxp->y1 -= t2p->pdf_imagebox.y1;
        boxp->y2 -= t2p->pdf_imagebox.y1;
        if (t2p->tiff_orientation == 2 || t2p->tiff_orientation == 3)
        {
            boxp->x1 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x1;
            boxp->x2 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x2;
        }
        if (t2p->tiff_orientation == 3 || t2p->tiff_orientation == 4)
        {
            boxp->y1 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y1;
            boxp->y2 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y2;
        }
        if (t2p->tiff_orientation == 8 || t2p->tiff_orientation == 5)
        {
            boxp->y1 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y1;
            boxp->y2 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y2;
        }
        if (t2p->tiff_orientation == 5 || t2p->tiff_orientation == 6)
        {
            boxp->x1 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x1;
            boxp->x2 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x2;
        }
        if (t2p->tiff_orientation > 4)
        {
            f = boxp->x1;
            boxp->x1 = boxp->y1;
            boxp->y1 = f;
            f = boxp->x2;
            boxp->x2 = boxp->y2;
            boxp->y2 = f;
            t2p_compose_pdf_page_orient_flip(boxp, t2p->tiff_orientation);
        }
        else
        {
            t2p_compose_pdf_page_orient(boxp, t2p->tiff_orientation);
        }
    }
}

static void t2p_compose_pdf_page_orient(T2P_BOX *boxp, uint16_t orientation)
{

    float m1[9];
    float f = 0.0f;

    if (boxp->x1 > boxp->x2)
    {
        f = boxp->x1;
        boxp->x1 = boxp->x2;
        boxp->x2 = f;
    }
    if (boxp->y1 > boxp->y2)
    {
        f = boxp->y1;
        boxp->y1 = boxp->y2;
        boxp->y2 = f;
    }
    boxp->mat[0] = m1[0] = boxp->x2 - boxp->x1;
    boxp->mat[1] = m1[1] = 0.0f;
    boxp->mat[2] = m1[2] = 0.0f;
    boxp->mat[3] = m1[3] = 0.0f;
    boxp->mat[4] = m1[4] = boxp->y2 - boxp->y1;
    boxp->mat[5] = m1[5] = 0.0f;
    boxp->mat[6] = m1[6] = boxp->x1;
    boxp->mat[7] = m1[7] = boxp->y1;
    boxp->mat[8] = m1[8] = 1.0f;
    switch (orientation)
    {
        case 0:
        case 1:
            break;
        case 2:
            boxp->mat[0] = 0.0f - m1[0];
            boxp->mat[6] += m1[0];
            break;
        case 3:
            boxp->mat[0] = 0.0f - m1[0];
            boxp->mat[4] = 0.0f - m1[4];
            boxp->mat[6] += m1[0];
            boxp->mat[7] += m1[4];
            break;
        case 4:
            boxp->mat[4] = 0.0f - m1[4];
            boxp->mat[7] += m1[4];
            break;
        case 5:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[0];
            boxp->mat[3] = 0.0f - m1[4];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[4];
            boxp->mat[7] += m1[0];
            break;
        case 6:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[0];
            boxp->mat[3] = m1[4];
            boxp->mat[4] = 0.0f;
            boxp->mat[7] += m1[0];
            break;
        case 7:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[0];
            boxp->mat[3] = m1[4];
            boxp->mat[4] = 0.0f;
            break;
        case 8:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[0];
            boxp->mat[3] = 0.0f - m1[4];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[4];
            break;
        default:
            break;
    }
}

static void t2p_compose_pdf_page_orient_flip(T2P_BOX *boxp,
                                             uint16_t orientation)
{

    float m1[9];
    float f = 0.0f;

    if (boxp->x1 > boxp->x2)
    {
        f = boxp->x1;
        boxp->x1 = boxp->x2;
        boxp->x2 = f;
    }
    if (boxp->y1 > boxp->y2)
    {
        f = boxp->y1;
        boxp->y1 = boxp->y2;
        boxp->y2 = f;
    }
    boxp->mat[0] = m1[0] = boxp->x2 - boxp->x1;
    boxp->mat[1] = m1[1] = 0.0f;
    boxp->mat[2] = m1[2] = 0.0f;
    boxp->mat[3] = m1[3] = 0.0f;
    boxp->mat[4] = m1[4] = boxp->y2 - boxp->y1;
    boxp->mat[5] = m1[5] = 0.0f;
    boxp->mat[6] = m1[6] = boxp->x1;
    boxp->mat[7] = m1[7] = boxp->y1;
    boxp->mat[8] = m1[8] = 1.0f;
    switch (orientation)
    {
        case 5:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[4];
            boxp->mat[3] = 0.0f - m1[0];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[0];
            boxp->mat[7] += m1[4];
            break;
        case 6:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[4];
            boxp->mat[3] = m1[0];
            boxp->mat[4] = 0.0f;
            boxp->mat[7] += m1[4];
            break;
        case 7:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[4];
            boxp->mat[3] = m1[0];
            boxp->mat[4] = 0.0f;
            break;
        case 8:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[4];
            boxp->mat[3] = 0.0f - m1[0];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[0];
            break;
        default:
            break;
    }
}
