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

#include <stdint.h>

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

uint16_t tiff2ps_samplesperpixel;
uint16_t tiff2ps_bitspersample;
uint16_t tiff2ps_planarconfiguration;
uint16_t tiff2ps_photometric;
uint16_t tiff2ps_compression;
uint16_t tiff2ps_extrasamples;
int tiff2ps_alpha;

/* The colour samples each photometric interpretation needs, once extra
 * samples are excluded; tiff2ps always emits four components for
 * separated (CMYK) data. */
uint16_t tiff2ps_colourSamplesNeeded(uint16_t photometric_interp)
{
    switch (photometric_interp)
    {
        case PHOTOMETRIC_RGB:
        case PHOTOMETRIC_YCBCR:
            return 3;
        case PHOTOMETRIC_SEPARATED:
            return 4;
        default:
            return 1;
    }
}

const char *tiff2ps_photometricName(uint16_t photometric_interp)
{
    switch (photometric_interp)
    {
        case PHOTOMETRIC_RGB:
            return "RGB";
        case PHOTOMETRIC_YCBCR:
            return "YCbCr";
        case PHOTOMETRIC_SEPARATED:
            return "CMYK";
        case PHOTOMETRIC_PALETTE:
            return "palette";
        default:
            return "greyscale";
    }
}

int tiff2ps_checkImage(TIFF *tif)
{
    switch (tiff2ps_photometric)
    {
        case PHOTOMETRIC_YCBCR:
            if ((tiff2ps_compression == COMPRESSION_JPEG ||
                 tiff2ps_compression == COMPRESSION_OJPEG) &&
                tiff2ps_planarconfiguration == PLANARCONFIG_CONTIG)
            {
                /* can rely on libjpeg to convert to RGB */
                TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
                tiff2ps_photometric = PHOTOMETRIC_RGB;
            }
            else
            {
                if (tiff2ps_level2 || tiff2ps_level3)
                {
                    break;
                }
                TIFFError(tiff2ps_filename, "Can not handle image with %s",
                          "PhotometricInterpretation=YCbCr");
                return (0);
            }
            TIFF_FALLTHROUGH;
        case PHOTOMETRIC_RGB:
            if (tiff2ps_alpha && tiff2ps_bitspersample != 8)
            {
                TIFFError(tiff2ps_filename,
                          "Can not handle %" PRIu16
                          "-bit/sample RGB image with alpha",
                          tiff2ps_bitspersample);
                return (0);
            }
            TIFF_FALLTHROUGH;
        case PHOTOMETRIC_SEPARATED:
        case PHOTOMETRIC_PALETTE:
        case PHOTOMETRIC_MINISBLACK:
        case PHOTOMETRIC_MINISWHITE:
            break;
        case PHOTOMETRIC_LOGL:
        case PHOTOMETRIC_LOGLUV:
            if (tiff2ps_compression != COMPRESSION_SGILOG &&
                tiff2ps_compression != COMPRESSION_SGILOG24)
            {
                TIFFError(
                    tiff2ps_filename,
                    "Can not handle %s data with compression other than SGILog",
                    (tiff2ps_photometric == PHOTOMETRIC_LOGL) ? "LogL"
                                                              : "LogLuv");
                return (0);
            }
            /* rely on library to convert to RGB/greyscale */
            TIFFSetField(tif, TIFFTAG_SGILOGDATAFMT, SGILOGDATAFMT_8BIT);
            tiff2ps_photometric = (tiff2ps_photometric == PHOTOMETRIC_LOGL)
                                      ? PHOTOMETRIC_MINISBLACK
                                      : PHOTOMETRIC_RGB;
            tiff2ps_bitspersample = 8;
            break;
        case PHOTOMETRIC_CIELAB:
        default:
            TIFFError(
                tiff2ps_filename,
                "Can not handle image with PhotometricInterpretation=%" PRIu16,
                tiff2ps_photometric);
            return (0);
    }
    if (tiff2ps_extrasamples > tiff2ps_samplesperpixel ||
        tiff2ps_samplesperpixel - tiff2ps_extrasamples <
            tiff2ps_colourSamplesNeeded(tiff2ps_photometric))
    {
        TIFFError(tiff2ps_filename,
                  "Can not handle %s image with %d colour samples "
                  "(SamplesPerPixel=%" PRIu16 ", ExtraSamples=%" PRIu16 ")",
                  tiff2ps_photometricName(tiff2ps_photometric),
                  tiff2ps_extrasamples > tiff2ps_samplesperpixel
                      ? 0
                      : (int)(tiff2ps_samplesperpixel - tiff2ps_extrasamples),
                  tiff2ps_samplesperpixel, tiff2ps_extrasamples);
        return (0);
    }
    switch (tiff2ps_bitspersample)
    {
        case 1:
        case 2:
        case 4:
        case 8:
        case 16:
            break;
        default:
            TIFFError(tiff2ps_filename,
                      "Can not handle %" PRIu16 "-bit/sample image",
                      tiff2ps_bitspersample);
            return (0);
    }
    if (tiff2ps_planarconfiguration == PLANARCONFIG_SEPARATE &&
        tiff2ps_extrasamples > 0)
    {
        TIFFWarning(tiff2ps_filename, "Ignoring extra samples");
    }
    return (1);
}
