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
#include <stdlib.h>

#include "tiff2rgba.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiff2rgba_cvt_by_tile(TIFF *in, TIFF *out)

{
    uint32_t *raster;       /* retrieve RGBA image */
    uint32_t width, height; /* image width & height */
    uint32_t tile_width, tile_height;
    uint32_t row, col;
    uint32_t *wrk_line;
    int ok = 1;
    tmsize_t raster_pixels, rastersize, wrk_linesize;

    TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(in, TIFFTAG_IMAGELENGTH, &height);

    if (!TIFFGetField(in, TIFFTAG_TILEWIDTH, &tile_width) ||
        !TIFFGetField(in, TIFFTAG_TILELENGTH, &tile_height))
    {
        TIFFError(TIFFFileName(in), "Source image not tiled");
        return (0);
    }

    /*
     * tile_height is used as a divisor in the overflow check below.
     * Validate it before performing the reverse calculation.
     */
    if (tile_height == 0)
    {
        TIFFError(TIFFFileName(in), "Invalid zero tile length");
        exit(EXIT_FAILURE);
    }
    TIFFSetField(out, TIFFTAG_TILEWIDTH, tile_width);
    TIFFSetField(out, TIFFTAG_TILELENGTH, tile_height);

    /*
     * Allocate tile buffer
     */
    raster_pixels = _TIFFMultiplySSize(in, (tmsize_t)tile_width,
                                       (tmsize_t)tile_height, "raster buffer");
    rastersize = _TIFFMultiplySSize(in, raster_pixels, sizeof(uint32_t),
                                    "raster buffer");
    if (raster_pixels == 0 || rastersize == 0)
    {
        exit(EXIT_FAILURE);
    }
    raster = (uint32_t *)_TIFFmalloc(rastersize);
    if (raster == 0)
    {
        TIFFError(TIFFFileName(in), "No space for raster buffer");
        return (0);
    }

    /*
     * Allocate a scanline buffer for swapping during the vertical
     * mirroring pass.
     */
    wrk_linesize = _TIFFMultiplySSize(in, (tmsize_t)tile_width,
                                      sizeof(uint32_t), "wrk_line buffer");
    if (wrk_linesize == 0)
    {
        exit(EXIT_FAILURE);
    }
    wrk_line = (uint32_t *)_TIFFmalloc(wrk_linesize);
    if (!wrk_line)
    {
        TIFFError(TIFFFileName(in), "No space for raster scanline buffer");
        ok = 0;
    }

    /*
     * Loop over the tiles.
     */
    for (row = 0; ok && row < height; row += tile_height)
    {
        for (col = 0; ok && col < width; col += tile_width)
        {
            uint32_t i_row;

            /* Read the tile into an RGBA array */
            if (!TIFFReadRGBATile(in, col, row, raster))
            {
                ok = 0;
                break;
            }

            /*
             * XXX: raster array has 4-byte unsigned integer type, that is why
             * we should rearrange it here.
             */
#if HOST_BIGENDIAN
            TIFFSwabArrayOfLong(raster, raster_pixels);
#endif

            /*
             * For some reason the TIFFReadRGBATile() function chooses the
             * lower left corner as the origin.  Vertically mirror scanlines.
             */
            for (i_row = 0; i_row < tile_height / 2; i_row++)
            {
                uint32_t *top_line, *bottom_line;

                tmsize_t top_offset = _TIFFComputeRowOffset(
                    in, tile_width, i_row, "tile row offset");
                uint32_t bottom_row = tile_height - i_row - 1;
                tmsize_t bottom_offset = _TIFFComputeRowOffset(
                    in, tile_width, bottom_row, "tile row offset");
                if ((top_offset == 0 && i_row != 0) ||
                    (bottom_offset == 0 && bottom_row != 0))
                {
                    ok = 0;
                    break;
                }

                top_line = raster + top_offset;
                bottom_line = raster + bottom_offset;

                _TIFFmemcpy(wrk_line, top_line, wrk_linesize);
                _TIFFmemcpy(top_line, bottom_line, wrk_linesize);
                _TIFFmemcpy(bottom_line, wrk_line, wrk_linesize);
            }

            if (!ok)
            {
                break;
            }

            /*
             * Write out the result in a tile.
             */

            if (TIFFWriteEncodedTile(out, TIFFComputeTile(out, col, row, 0, 0),
                                     raster, rastersize) == -1)
            {
                ok = 0;
                break;
            }
        }
    }

    _TIFFfree(raster);
    _TIFFfree(wrk_line);

    return ok;
}

int tiff2rgba_cvt_by_strip(TIFF *in, TIFF *out)

{
    uint32_t *raster;       /* retrieve RGBA image */
    uint32_t width, height; /* image width & height */
    uint32_t row;
    uint32_t *wrk_line;
    int ok = 1;
    tmsize_t raster_pixels, rastersize, wrk_linesize;

    TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(in, TIFFTAG_IMAGELENGTH, &height);

    if (!TIFFGetField(in, TIFFTAG_ROWSPERSTRIP, &tiff2rgba_rowsperstrip))
    {
        TIFFError(TIFFFileName(in), "Source image not in strips");
        return (0);
    }

    /*
     * tiff2rgba_rowsperstrip is used as a divisor in the overflow check below.
     * Validate it before performing the reverse calculation.
     */
    if (tiff2rgba_rowsperstrip == 0)
    {
        TIFFError(TIFFFileName(in), "Invalid zero rows per strip");
        exit(EXIT_FAILURE);
    }

    TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, tiff2rgba_rowsperstrip);

    /*
     * Allocate strip buffer
     */
    raster_pixels =
        _TIFFMultiplySSize(in, width, tiff2rgba_rowsperstrip, "raster buffer");
    rastersize = _TIFFMultiplySSize(in, raster_pixels, sizeof(uint32_t),
                                    "raster buffer");
    if (raster_pixels == 0 || rastersize == 0)
    {
        exit(EXIT_FAILURE);
    }
    raster = (uint32_t *)_TIFFmalloc(rastersize);
    if (raster == 0)
    {
        TIFFError(TIFFFileName(in), "No space for raster buffer");
        return (0);
    }

    /*
     * Allocate a scanline buffer for swapping during the vertical
     * mirroring pass.
     */
    wrk_linesize =
        _TIFFMultiplySSize(in, width, sizeof(uint32_t), "wrk_line buffer");
    if (wrk_linesize == 0)
    {
        exit(EXIT_FAILURE);
    }
    wrk_line = (uint32_t *)_TIFFmalloc(wrk_linesize);
    if (!wrk_line)
    {
        TIFFError(TIFFFileName(in), "No space for raster scanline buffer");
        ok = 0;
    }

    /*
     * Loop over the strips.
     */
    for (row = 0; ok && row < height; row += tiff2rgba_rowsperstrip)
    {
        int rows_to_write, i_row;

        /* Read the strip into an RGBA array */
        if (!TIFFReadRGBAStrip(in, row, raster))
        {
            ok = 0;
            break;
        }

        /*
         * XXX: raster array has 4-byte unsigned integer type, that is why
         * we should rearrange it here.
         */
#if HOST_BIGENDIAN
        TIFFSwabArrayOfLong(raster, raster_pixels);
#endif

        /*
         * Figure out the number of scanlines actually in this strip.
         */
        if (row + tiff2rgba_rowsperstrip > height)
        {
            rows_to_write = (int)(height - row);
        }
        else
        {
            rows_to_write = (int)tiff2rgba_rowsperstrip;
        }

        /*
         * For some reason the TIFFReadRGBAStrip() function chooses the
         * lower left corner as the origin.  Vertically mirror scanlines.
         */

        for (i_row = 0; i_row < rows_to_write / 2; i_row++)
        {
            uint32_t *top_line, *bottom_line;
            uint32_t bottom_row = (uint32_t)(rows_to_write - i_row - 1);
            tmsize_t top_offset = _TIFFComputeRowOffset(
                in, width, (uint32_t)i_row, "raster row offset");
            tmsize_t bottom_offset = _TIFFComputeRowOffset(
                in, width, bottom_row, "raster row offset");

            if ((top_offset == 0 && i_row != 0) ||
                (bottom_offset == 0 && bottom_row != 0))
            {
                ok = 0;
                break;
            }

            top_line = raster + top_offset;
            bottom_line = raster + bottom_offset;

            _TIFFmemcpy(wrk_line, top_line, wrk_linesize);
            _TIFFmemcpy(top_line, bottom_line, wrk_linesize);
            _TIFFmemcpy(bottom_line, wrk_line, wrk_linesize);
        }

        if (!ok)
        {
            break;
        }

        /*
         * Write out the result in a strip
         */
        {
            tmsize_t write_size =
                _TIFFMultiplySSize(in, wrk_linesize, (tmsize_t)rows_to_write,
                                   "strip write buffer size");
            if (write_size == 0 ||
                TIFFWriteEncodedStrip(out, row / tiff2rgba_rowsperstrip, raster,
                                      write_size) == -1)
            {
                ok = 0;
                break;
            }
        }
    }

    _TIFFfree(raster);
    _TIFFfree(wrk_line);

    return ok;
}
