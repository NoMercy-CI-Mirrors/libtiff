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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

void tiffcrop_initPageSetup(struct pagedef *page, struct pageseg *pagelist,
                            struct buffinfo seg_buffs[])
{
    int i;

    strcpy(page->name, "");
    page->mode = PAGE_MODE_NONE;
    page->res_unit = RESUNIT_NONE;
    page->hres = 0.0;
    page->vres = 0.0;
    page->width = 0.0;
    page->length = 0.0;
    page->hmargin = 0.0;
    page->vmargin = 0.0;
    page->rows = 0;
    page->cols = 0;
    page->total_sections = 0;
    page->orient = ORIENTATION_NONE;

    for (i = 0; i < MAX_SECTIONS; i++)
    {
        pagelist[i].x1 = (uint32_t)0;
        pagelist[i].x2 = (uint32_t)0;
        pagelist[i].y1 = (uint32_t)0;
        pagelist[i].y2 = (uint32_t)0;
        pagelist[i].buffsize = (uint32_t)0;
        pagelist[i].position = 0;
        pagelist[i].total = 0;
    }

    for (i = 0; i < MAX_OUTBUFFS; i++)
    {
        seg_buffs[i].size = 0;
        seg_buffs[i].buffer = NULL;
    }
}

void tiffcrop_initImageData(struct image_data *image)
{
    image->xres = 0.0f;
    image->yres = 0.0f;
    image->width = 0;
    image->length = 0;
    image->res_unit = RESUNIT_NONE;
    image->bps = 0;
    image->spp = 0;
    image->planar = 0;
    image->photometric = 0;
    image->orientation = 0;
    image->compression = COMPRESSION_NONE;
    image->adjustments = 0;
}

void tiffcrop_initCropMasks(struct crop_mask *cps)
{
    int i;

    cps->crop_mode = CROP_NONE;
    cps->res_unit = RESUNIT_NONE;
    cps->edge_ref = EDGE_TOP;
    cps->width = 0;
    cps->length = 0;
    for (i = 0; i < 4; i++)
    {
        cps->margins[i] = 0.0;
    }
    cps->bufftotal = (uint32_t)0;
    cps->combined_width = (uint32_t)0;
    cps->combined_length = (uint32_t)0;
    cps->rotation = (uint16_t)0;
    cps->photometric = INVERT_DATA_AND_TAG;
    cps->mirror = (uint16_t)0;
    cps->invert = (uint16_t)0;
    cps->zones = (uint32_t)0;
    cps->regions = (uint32_t)0;
    cps->selections = (uint16_t)0;
    for (i = 0; i < MAX_REGIONS; i++)
    {
        cps->corners[i].X1 = 0.0;
        cps->corners[i].X2 = 0.0;
        cps->corners[i].Y1 = 0.0;
        cps->corners[i].Y2 = 0.0;
        cps->regionlist[i].x1 = 0;
        cps->regionlist[i].x2 = 0;
        cps->regionlist[i].y1 = 0;
        cps->regionlist[i].y2 = 0;
        cps->regionlist[i].width = 0;
        cps->regionlist[i].length = 0;
        cps->regionlist[i].buffsize = 0;
        cps->zonelist[i].position = 0;
        cps->zonelist[i].total = 0;
    }
    cps->exp_mode = ONE_FILE_COMPOSITE;
    cps->img_mode = COMPOSITE_IMAGES;
}

void tiffcrop_initDumpOptions(struct dump_opts *dump)
{
    dump->debug = 0;
    dump->format = DUMP_NONE;
    dump->level = 1;
    snprintf(dump->mode, sizeof(dump->mode), "w");
    memset(dump->infilename, '\0', PATH_MAX + 1);
    memset(dump->outfilename, '\0', PATH_MAX + 1);
    dump->infile = NULL;
    dump->outfile = NULL;
}
