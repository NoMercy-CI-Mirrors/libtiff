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

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiff2ps_printAll = FALSE;  /* print all images in file */
int tiff2ps_rotation_g = 0;    /* optional value for rotation angle */
int tiff2ps_auto_rotate_g = 0; /* rotate image for best fit on the page */
uint16_t tiff2ps_res_unit = 0; /* Resolution units: 2 - inches, 3 - cm */
#define PSUNITS(npix, res) ((float)(npix) * (PS_UNIT_SIZE / (float)(res)))

/*   Convert pixel width and height pw, ph, to points pprw, pprh
 *   using image resolution and resolution units from TIFF tags.
 *   pw : image width in pixels
 *   ph : image height in pixels
 * pprw : image width in PS units (72 dpi)
 * pprh : image height in PS units (72 dpi)
 */
static void setupPageState(TIFF *tif, uint32_t *pw, uint32_t *ph, double *pprw,
                           double *pprh)
{
    float xres = 0.0f, yres = 0.0f;

    TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, pw);
    TIFFGetField(tif, TIFFTAG_IMAGELENGTH, ph);
    /* Not specified as command line option */
    if (tiff2ps_res_unit == 0 &&
        !TIFFGetFieldDefaulted(tif, TIFFTAG_RESOLUTIONUNIT, &tiff2ps_res_unit))
    {
        tiff2ps_res_unit = RESUNIT_INCH;
    }
    /*
     * Calculate printable area.
     */
    if (!TIFFGetField(tif, TIFFTAG_XRESOLUTION, &xres) ||
        fabs((double)xres) < 0.0000001)
    {
        xres = PS_UNIT_SIZE;
    }
    if (!TIFFGetField(tif, TIFFTAG_YRESOLUTION, &yres) ||
        fabs((double)yres) < 0.0000001)
    {
        yres = PS_UNIT_SIZE;
    }
    switch (tiff2ps_res_unit)
    {
        case RESUNIT_CENTIMETER:
            xres *= 2.54f;
            yres *= 2.54f;
            break;
        case RESUNIT_INCH:
            break;
        case RESUNIT_NONE: /* Subsequent code assumes we have converted to
                              inches! */
            tiff2ps_res_unit = RESUNIT_INCH;
            break;
        default: /* Last ditch guess for unspecified RESUNIT case
                  * check that the resolution is not inches before scaling it.
                  * Moved to end of function with additional check, RJN,
                  * 08-31-2010 if (xres != PS_UNIT_SIZE || yres != PS_UNIT_SIZE)
                  * xres *= PS_UNIT_SIZE, yres *= PS_UNIT_SIZE;
                  */
            break;
    }
    /* This is a hack to deal with images that have no meaningful Resolution
     * Size but may have x and/or y resolutions of 1 pixel per undefined unit.
     */
    if ((xres > 1.0f) && (!TIFF_FLOAT_EQ(xres, PS_UNIT_SIZE)))
    {
        *pprw = (double)PSUNITS(*pw, xres);
    }
    else
    {
        *pprw = (double)PSUNITS(*pw, PS_UNIT_SIZE);
    }
    if ((yres > 1.0f) && (!TIFF_FLOAT_EQ(yres, PS_UNIT_SIZE)))
    {
        *pprh = (double)PSUNITS(*ph, yres);
    }
    else
    {
        *pprh = (double)PSUNITS(*ph, PS_UNIT_SIZE);
    }
}

int tiff2ps_isCCITTCompression(TIFF *tif)
{
    uint16_t compress;
    TIFFGetField(tif, TIFFTAG_COMPRESSION, &compress);
    return (compress == COMPRESSION_CCITTFAX3 ||
            compress == COMPRESSION_CCITTFAX4 ||
            compress == COMPRESSION_CCITTRLE ||
            compress == COMPRESSION_CCITTRLEW);
}
uint32_t tiff2ps_tf_rowsperstrip;
uint32_t tiff2ps_tf_numberstrips;

/* pgwidth and pgheight specify page width and height in inches from -h and -w
 * flags lm and bm are the LeftMargin and BottomMargin in inches center causes
 * the image to be centered on the page if the paper size is larger than the
 * image size returns the sequence number of the page processed or -1 on error
 */

int tiff2ps_TIFF2PS(FILE *fd, TIFF *tif, double pgwidth, double pgheight,
                    double lm, double bm, int center)
{
    uint32_t pixwidth = 0, pixheight = 0; /* Image width and height in pixels */
    double ox = 0.0, oy = 0.0; /* Offset from current Postscript origin */
    double pswidth,
        psheight; /* Original raw image width and height in points */
    double view_width, view_height; /* Viewport width and height in points */
    double scale = 1.0;
    double left_offset = lm * (double)PS_UNIT_SIZE;
    double bottom_offset = bm * (double)PS_UNIT_SIZE;
    uint32_t subfiletype;
    uint16_t *sampleinfo;
    static int npages = 0;

    if (!TIFFGetField(tif, TIFFTAG_XPOSITION, &ox))
    {
        ox = 0;
    }
    if (!TIFFGetField(tif, TIFFTAG_YPOSITION, &oy))
    {
        oy = 0;
    }

    /* Consolidated all the tag information into one code segment, Richard Nolde
     */
    do
    {
        tiff2ps_tf_numberstrips = TIFFNumberOfStrips(tif);
        TIFFGetFieldDefaulted(tif, TIFFTAG_ROWSPERSTRIP,
                              &tiff2ps_tf_rowsperstrip);
        TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE,
                              &tiff2ps_bitspersample);
        TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL,
                              &tiff2ps_samplesperpixel);
        TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG,
                              &tiff2ps_planarconfiguration);
        TIFFGetField(tif, TIFFTAG_COMPRESSION, &tiff2ps_compression);
        TIFFGetFieldDefaulted(tif, TIFFTAG_EXTRASAMPLES, &tiff2ps_extrasamples,
                              &sampleinfo);
        tiff2ps_alpha = (tiff2ps_extrasamples == 1 &&
                         sampleinfo[0] == EXTRASAMPLE_ASSOCALPHA);
        if (!TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &tiff2ps_photometric))
        {
            switch (tiff2ps_samplesperpixel - tiff2ps_extrasamples)
            {
                case 1:
                    if (tiff2ps_isCCITTCompression(tif))
                    {
                        tiff2ps_photometric = PHOTOMETRIC_MINISWHITE;
                    }
                    else
                    {
                        tiff2ps_photometric = PHOTOMETRIC_MINISBLACK;
                    }
                    break;
                case 3:
                    tiff2ps_photometric = PHOTOMETRIC_RGB;
                    break;
                case 4:
                    tiff2ps_photometric = PHOTOMETRIC_SEPARATED;
                    break;
                default:
                    break;
            }
        }

        /* Read image tags for width and height in pixels pixwidth, pixheight,
         * and convert to points pswidth, psheight
         */
        setupPageState(tif, &pixwidth, &pixheight, &pswidth, &psheight);
        view_width = pswidth;
        view_height = psheight;

        if (tiff2ps_get_viewport(pgwidth, pgheight, pswidth, psheight,
                                 &view_width, &view_height, tiff2ps_rotation_g))
        {
            TIFFError("get_viewport", "Unable to set image viewport");
            return (1);
        }

        /* Write the Postscript file header with Bounding Box and Page Size
         * definitions */
        if (tiff2ps_psStart(fd, npages, tiff2ps_auto_rotate_g,
                            &tiff2ps_rotation_g, &scale, ox, oy, pgwidth,
                            pgheight, view_width, view_height, pswidth,
                            psheight, left_offset, bottom_offset))
        {
            return (-1);
        }

        if (tiff2ps_checkImage(
                tif)) /* Aborts if unsupported image parameters */
        {
            tiff2ps_tf_bytesperrow = TIFFScanlineSize(tif);

            /* Set viewport clipping and scaling options */
            if ((!TIFF_DOUBLE_EQ(tiff2ps_maxPageHeight, 0.0)) ||
                (!TIFF_DOUBLE_EQ(tiff2ps_maxPageWidth, 0.0)) ||
                (!TIFF_DOUBLE_EQ(pgwidth, 0.0)) ||
                (!TIFF_DOUBLE_EQ(pgheight, 0.0)))
            {
                if ((!TIFF_DOUBLE_EQ(tiff2ps_maxPageHeight, 0.0)) ||
                    (!TIFF_DOUBLE_EQ(tiff2ps_maxPageWidth,
                                     0.0))) /* used -H or -W  option */
                {
                    if (tiff2ps_psMaskImage(
                            fd, tif, tiff2ps_rotation_g, center, &npages,
                            pixwidth, pixheight, left_offset, bottom_offset,
                            pgwidth, pgheight, pswidth, psheight, scale) < 0)
                    {
                        return (-1);
                    }
                }
                else /* N.B. Setting tiff2ps_maxPageHeight no longer sets
                        pgheight */
                {
                    if (!TIFF_DOUBLE_EQ(pgwidth, 0.0) ||
                        !TIFF_DOUBLE_EQ(pgheight, 0.0))
                    {
                        /* User did not specify a maximum page height or width
                         * using -H or -W flag but did use -h or -w flag to
                         * scale to a specific size page.
                         */
                        npages++;
                        fprintf(fd, "%%%%Page: %d %d\n", npages, npages);

                        /* Write out the PageSize info for non EPS files */
                        if (!tiff2ps_generateEPSF &&
                            (tiff2ps_level2 || tiff2ps_level3) &&
                            tiff2ps_psPageSize(fd, tiff2ps_rotation_g, pgwidth,
                                               pgheight, view_width,
                                               view_height, pswidth, psheight))
                        {
                            return (-1);
                        }
                        fprintf(fd, "gsave\n");
                        fprintf(fd, "100 dict begin\n");
                        if (tiff2ps_psScaleImage(fd, scale, tiff2ps_rotation_g,
                                                 center, view_width,
                                                 view_height, pswidth, psheight,
                                                 left_offset, bottom_offset))
                        {
                            return (-1);
                        }

                        tiff2ps_PSpage(fd, tif, pixwidth, pixheight);
                        fprintf(fd, "end\n");
                        fprintf(fd, "grestore\n");
                        fprintf(fd, "showpage\n");
                    }
                }
            }
            else /* Simple rotation: user did not use -H, -W, -h or -w */
            {
                npages++;
                fprintf(fd, "%%%%Page: %d %d\n", npages, npages);

                /* Write out the PageSize info for non EPS files */
                if (!tiff2ps_generateEPSF &&
                    (tiff2ps_level2 || tiff2ps_level3) &&
                    tiff2ps_psPageSize(fd, tiff2ps_rotation_g, pgwidth,
                                       pgheight, view_width, view_height,
                                       pswidth, psheight))
                {
                    return (-1);
                }
                fprintf(fd, "gsave\n");
                fprintf(fd, "100 dict begin\n");
                if (tiff2ps_psRotateImage(fd, tiff2ps_rotation_g, pswidth,
                                          psheight, left_offset, bottom_offset))
                {
                    return (-1);
                }

                tiff2ps_PSpage(fd, tif, pixwidth, pixheight);
                fprintf(fd, "end\n");
                fprintf(fd, "grestore\n");
                fprintf(fd, "showpage\n");
            }
        }
        if (tiff2ps_generateEPSF)
        {
            break;
        }
        if (tiff2ps_auto_rotate_g)
        {
            tiff2ps_rotation_g = 0;
        }
        TIFFGetFieldDefaulted(tif, TIFFTAG_SUBFILETYPE, &subfiletype);
    } while (((subfiletype & FILETYPE_PAGE) || tiff2ps_printAll) &&
             TIFFReadDirectory(tif));

    return (npages);
}
