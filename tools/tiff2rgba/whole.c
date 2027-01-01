/*
 * Copyright (c) 1991-1997 Sam Leffler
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

#include <stdint.h>

#include "tiff2rgba.h"
#include "tiffio.h"
#include "tiffiop.h"

/*
 * tiff2rgba_cvt_whole_image()
 *
 * read the whole image into one big RGBA buffer and then write out
 * strips from that.  This is using the traditional TIFFReadRGBAImage()
 * API that we trust.
 */

int tiff2rgba_cvt_whole_image(TIFF *in, TIFF *out)

{
    uint32_t *raster;       /* retrieve RGBA image */
    uint32_t width, height; /* image width & height */
    uint32_t row;
    uint64_t pixel_count64;
    tmsize_t pixel_count;
    tmsize_t raster_bytes;

    TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(in, TIFFTAG_IMAGELENGTH, &height);

    if (!width || !height)
    {
        TIFFError(
            TIFFFileName(in),
            "Malformed input file; can't allocate buffer for raster of %" PRIu32
            "x%" PRIu32 " size",
            width, height);
        return 0;
    }

    pixel_count64 = _TIFFMultiply64(in, width, height, "raster buffer size");
    if (pixel_count64 == 0)
    {
        return 0;
    }

    pixel_count =
        _TIFFCastUInt64ToSSize(in, pixel_count64, "raster buffer size");
    if (pixel_count == 0)
    {
        return 0;
    }

    raster_bytes = _TIFFMultiplySSize(in, pixel_count, sizeof(uint32_t),
                                      "raster buffer size");
    if (raster_bytes == 0)
    {
        return 0;
    }

    if (tiff2rgba_maxMalloc != 0 && raster_bytes > tiff2rgba_maxMalloc)
    {
        TIFFError(TIFFFileName(in),
                  "Raster size %" TIFF_SIZE_FORMAT
                  " over memory limit (%" TIFF_SSIZE_FORMAT "), try -b option.",
                  (size_t)raster_bytes, tiff2rgba_maxMalloc);
        return 0;
    }

    tiff2rgba_rowsperstrip = TIFFDefaultStripSize(out, tiff2rgba_rowsperstrip);
    TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, tiff2rgba_rowsperstrip);

    raster = (uint32_t *)_TIFFCheckMalloc(in, pixel_count, sizeof(uint32_t),
                                          "raster buffer");
    if (raster == 0)
    {
        TIFFError(TIFFFileName(in),
                  "Failed to allocate buffer (%" TIFF_SIZE_FORMAT
                  " elements of %" TIFF_SIZE_FORMAT " each)",
                  (size_t)pixel_count, sizeof(uint32_t));
        return (0);
    }

    /* Read the image in one chunk into an RGBA array */
    if (!TIFFReadRGBAImageOriented(in, width, height, raster,
                                   ORIENTATION_TOPLEFT, 0))
    {
        _TIFFfree(raster);
        return (0);
    }

    /*
     * XXX: raster array has 4-byte unsigned integer type, that is why
     * we should rearrange it here.
     */
#if HOST_BIGENDIAN
    TIFFSwabArrayOfLong(raster, pixel_count);
#endif

    /*
     * Do we want to strip away alpha components?
     */
    if (tiff2rgba_no_alpha)
    {
        tmsize_t count = pixel_count;
        unsigned char *src, *dst;

        src = dst = (unsigned char *)raster;
        while (count > 0)
        {
            /* do alpha compositing */
            const int src_alpha = src[3];
            const int background_contribution =
                tiff2rgba_background * (0xFF - src_alpha);
            *(dst++) =
                (unsigned char)((*(src)*src_alpha + background_contribution) /
                                0xFF);
            src++;
            *(dst++) =
                (unsigned char)((*(src)*src_alpha + background_contribution) /
                                0xFF);
            src++;
            *(dst++) =
                (unsigned char)((*(src)*src_alpha + background_contribution) /
                                0xFF);
            src++;
            src++;
            count--;
        }
    }

    /*
     * Write out the result in strips
     */
    for (row = 0; row < height; row += tiff2rgba_rowsperstrip)
    {
        unsigned char *raster_strip;
        int rows_to_write;
        int bytes_per_pixel;
        tmsize_t raster_rowbytes;
        tmsize_t raster_offset;
        tmsize_t write_size;

        if (tiff2rgba_no_alpha)
        {
            bytes_per_pixel = 3;
        }
        else
        {
            bytes_per_pixel = 4;
        }
        raster_rowbytes = _TIFFMultiplySSize(
            in, (tmsize_t)width, bytes_per_pixel, "raster row size");
        if (raster_rowbytes == 0)
        {
            _TIFFfree(raster);
            return 0;
        }
        raster_offset = _TIFFComputeRowOffset(in, raster_rowbytes, row,
                                              "raster row offset");
        if (raster_offset == 0 && row != 0)
        {
            _TIFFfree(raster);
            return 0;
        }
        raster_strip = ((unsigned char *)raster) + raster_offset;

        if (row + tiff2rgba_rowsperstrip > height)
        {
            rows_to_write = (int)(height - row);
        }
        else
        {
            rows_to_write = (int)tiff2rgba_rowsperstrip;
        }

        write_size = _TIFFMultiplySSize(in, raster_rowbytes, rows_to_write,
                                        "strip write buffer size");
        if (write_size == 0 ||
            TIFFWriteEncodedStrip(out, row / tiff2rgba_rowsperstrip,
                                  raster_strip, write_size) == -1)
        {
            _TIFFfree(raster);
            return 0;
        }
    }

    _TIFFfree(raster);

    return 1;
}
