/*
 * Copyright (c) 1994-1997 Sam Leffler
 * Copyright (c) 1994-1997 Silicon Graphics, Inc.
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

#include "thumbnail.h"
#include "tiffio.h"
#include "tiffiop.h"

uint8_t *thumbnail_thumbnail;

int thumbnail_generateThumbnail(TIFF *in, TIFF *out)
{
    unsigned char *raster;
    unsigned char *rp;
    uint32_t sw, sh, rps;
    uint16_t bps, spp;
    tsize_t rowsize, rastersize;
    tstrip_t s, ns = TIFFNumberOfStrips(in);
    toff_t diroff[1];

    TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &sw);
    TIFFGetField(in, TIFFTAG_IMAGELENGTH, &sh);
    TIFFGetFieldDefaulted(in, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(in, TIFFTAG_SAMPLESPERPIXEL, &spp);
    TIFFGetFieldDefaulted(in, TIFFTAG_ROWSPERSTRIP, &rps);
    if (spp != 1 || bps != 1)
    {
        TIFFError(TIFFFileName(in),
                  "Not a bilevel image (%" PRIu16 " samples of %" PRIu16
                  " bits): only 1-bit images with one sample are supported",
                  spp, bps);
        return 0;
    }
    rowsize = TIFFScanlineSize(in);
    rastersize = _TIFFMultiplySSize(in, rowsize, sh, "raster buffer size");
    if (rastersize == 0 || (uint64_t)rastersize > (uint64_t)INT32_MAX - 3U)
    {
        TIFFError(TIFFFileName(in), "Image is too large to fit in memory");
        return 0;
    }
    /* +3 : add a few guard bytes since thumbnail_setrow() can read a bit */
    /* outside buffer */
    raster = (unsigned char *)_TIFFmalloc(rastersize + 3);
    if (!raster)
    {
        TIFFError(TIFFFileName(in), "Can't allocate space for raster buffer.");
        return 0;
    }
    raster[rastersize] = 0;
    raster[rastersize + 1] = 0;
    raster[rastersize + 2] = 0;
    rp = raster;
    for (s = 0; s < ns; s++)
    {
        /* The library reports the error; scaling a partly read raster
         * would give a wrong thumbnail. */
        if (TIFFReadEncodedStrip(in, s, rp, -1) < 0)
        {
            _TIFFfree(raster);
            return 0;
        }
        {
            /* NOLINTBEGIN(readability-suspicious-call-argument): rowsize is
             * the row stride and rps the row count */
            tmsize_t strip_offset =
                _TIFFComputeRowOffset(in, rowsize, rps, "strip buffer offset");
            /* NOLINTEND(readability-suspicious-call-argument) */
            if (strip_offset == 0 && rps != 0 && rowsize != 0)
            {
                _TIFFfree(raster);
                return 0;
            }
            rp += strip_offset;
        }
    }
    TIFFGetField(in, TIFFTAG_PHOTOMETRIC, &thumbnail_photometric);
    thumbnail_setupCmap();
    if (!thumbnail_setImage(raster, sw, sh))
    {
        _TIFFfree(raster);
        return 0;
    }
    _TIFFfree(raster);

    TIFFSetField(out, TIFFTAG_SUBFILETYPE, FILETYPE_REDUCEDIMAGE);
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, thumbnail_tnw);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, thumbnail_tnh);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, (uint16_t)8);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, (uint16_t)1);
    TIFFSetField(out, TIFFTAG_COMPRESSION, COMPRESSION_PACKBITS);
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(out, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    thumbnail_cpTag(in, out, TIFFTAG_SOFTWARE, (uint16_t)-1, TIFF_ASCII);
    thumbnail_cpTag(in, out, TIFFTAG_IMAGEDESCRIPTION, (uint16_t)-1,
                    TIFF_ASCII);
    thumbnail_cpTag(in, out, TIFFTAG_DATETIME, (uint16_t)-1, TIFF_ASCII);
    thumbnail_cpTag(in, out, TIFFTAG_HOSTCOMPUTER, (uint16_t)-1, TIFF_ASCII);
    diroff[0] = 0UL;
    TIFFSetField(out, TIFFTAG_SUBIFD, 1, diroff);
    {
        uint32_t thumbsize = _TIFFMultiply32(out, thumbnail_tnw, thumbnail_tnh,
                                             "thumbnail strip size");
        if (thumbsize == 0)
        {
            return 0;
        }
        return (TIFFWriteEncodedStrip(out, 0, thumbnail_thumbnail, thumbsize) !=
                    -1 &&
                TIFFWriteDirectory(out) != 0);
    }
}
