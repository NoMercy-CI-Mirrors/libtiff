/*
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 *
 *  Revised:  2/18/01 BAR -- added syntax for extracting single images from
 *                          multi-image TIFF files.
 *
 *    New syntax is:  sourceFileName,image#
 *
 * image# ranges from 0..<n-1> where n is the # of images in the file.
 * There may be no white space between the comma and the filename or
 * image number.
 *
 *    Example:   tiffcp source.tif,1 destination.tif
 *
 * Copies the 2nd image in source.tif to the destination.
 *
 *****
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

#include "tiffcp.h"
#include "tiffio.h"
#include "tiffiop.h"

static void cpStripToTile(uint8_t *out, uint8_t *in, uint32_t rows,
                          uint32_t cols, int64_t outskew, int64_t inskew)
{
    while (rows > 0)
    {
        rows--;
        uint32_t j = cols;
        while (j > 0)
        {
            j--;
            *out++ = *in++;
        }
        out += outskew;
        in += inskew;
    }
}

static void cpContigBufToSeparateBuf(uint8_t *out, uint8_t *in, uint32_t rows,
                                     uint32_t cols, int64_t outskew,
                                     int64_t inskew, tsample_t spp,
                                     int bytes_per_sample)
{
    while (rows > 0)
    {
        rows--;
        uint32_t j = cols;
        while (j > 0)
        {
            j--;
            int n = bytes_per_sample;

            while (n--)
            {
                *out++ = *in++;
            }
            in += (ptrdiff_t)(spp - 1) * bytes_per_sample;
        }
        out += outskew;
        in += inskew;
    }
}

static void cpSeparateBufToContigBuf(uint8_t *out, uint8_t *in, uint32_t rows,
                                     uint32_t cols, int64_t outskew,
                                     int64_t inskew, tsample_t spp,
                                     int bytes_per_sample)
{
    while (rows > 0)
    {
        rows--;
        uint32_t j = cols;
        while (j > 0)
        {
            j--;
            int n = bytes_per_sample;

            while (n--)
            {
                *out++ = *in++;
            }
            out += (ptrdiff_t)(spp - 1) * bytes_per_sample;
        }
        out += outskew;
        in += inskew;
    }
}

int tiffcp_cpImage(TIFF *in, TIFF *out, readFunc fin, writeFunc fout,
                   uint32_t imagelength, uint32_t imagewidth, tsample_t spp)
{
    int status = 0;
    tdata_t buf = NULL;
    tsize_t scanlinesize = TIFFRasterScanlineSize(in);

    if (scanlinesize && imagelength)
    {
        tsize_t bytes =
            _TIFFMultiplySSize(in, scanlinesize, imagelength, "image buffer");
        if (bytes == 0)
        {
            return 0;
        }
        buf = tiffcp_limitMalloc(bytes);
        if (buf)
        {
            if ((*fin)(in, (uint8_t *)buf, imagelength, imagewidth, spp))
            {
                status =
                    (*fout)(out, (uint8_t *)buf, imagelength, imagewidth, spp);
            }
            _TIFFfree(buf);
        }
        else
        {
            TIFFError(TIFFFileName(in),
                      "Error, can't allocate space for image buffer");
        }
    }
    else
    {
        TIFFError(TIFFFileName(in),
                  "Error, no space for image buffer - integer overflow");
    }

    return status;
}

DECLAREreadFunc(tiffcp_readContigStripsIntoBuffer)
{
    tsize_t scanlinesize = TIFFScanlineSize(in);
    uint8_t *bufp = buf;
    uint32_t row;

    (void)imagewidth;
    (void)spp;
    for (row = 0; row < imagelength; row++)
    {
        if (TIFFReadScanline(in, (tdata_t)bufp, row, 0) < 0 && !tiffcp_ignore)
        {
            TIFFError(TIFFFileName(in), "Error, can't read scanline %" PRIu32,
                      row);
            return 0;
        }
        bufp += scanlinesize;
    }

    return 1;
}

DECLAREreadFunc(tiffcp_readSeparateStripsIntoBuffer)
{
    int status = 1;
    tsize_t scanlinesize = TIFFScanlineSize(in);
    tsize_t rowstride;
    tdata_t scanline;
    uint16_t bps = 0, bytes_per_sample;
    if (!scanlinesize)
    {
        return 0;
    }
    rowstride =
        _TIFFMultiplySSize(in, scanlinesize, spp, "separate row stride");
    if (rowstride == 0)
    {
        return 0;
    }

    /* Interleaving samples requires whole bytes per sample. With a single
     * sample per pixel the separate and contiguous layouts are identical,
     * so rows are copied whole and any bit depth is accepted. */
    (void)TIFFGetField(in, TIFFTAG_BITSPERSAMPLE, &bps);
    if (bps == 0 || spp == 0 || (spp > 1 && (bps % 8) != 0))
    {
        TIFFError(TIFFFileName(in),
                  "Error, cannot handle BitsPerSample=%" PRIu16 " with %" PRIu16
                  " samples/pixel in %s",
                  bps, spp, "readSeparateStripsIntoBuffer");
        return 0;
    }
    bytes_per_sample = bps / 8;

    scanline = tiffcp_limitMalloc(scanlinesize);
    if (!scanline)
    {
        return 0;
    }
    _TIFFmemset(scanline, 0, scanlinesize);
    (void)imagewidth;
    if (scanline)
    {
        uint8_t *bufp = buf;
        uint32_t row;
        tsample_t s;
        for (row = 0; row < imagelength; row++)
        {
            /* merge channels */
            for (s = 0; s < spp; s++)
            {
                uint8_t *bp = bufp + (tmsize_t)s * bytes_per_sample;
                tsize_t n = scanlinesize;
                uint8_t *sbuf = (uint8_t *)scanline;

                if (TIFFReadScanline(in, scanline, row, s) < 0 &&
                    !tiffcp_ignore)
                {
                    TIFFError(TIFFFileName(in),
                              "Error, can't read scanline %" PRIu32, row);
                    status = 0;
                    goto done;
                }
                if (spp == 1)
                {
                    _TIFFmemcpy(bp, sbuf, scanlinesize);
                    continue;
                }
                while (n >= (tsize_t)bytes_per_sample)
                {
                    _TIFFmemcpy(bp, sbuf, bytes_per_sample);
                    bp += (tmsize_t)spp * bytes_per_sample;
                    sbuf += bytes_per_sample;
                    n -= bytes_per_sample;
                }
            }
            bufp += rowstride;
        }
    }

done:
    _TIFFfree(scanline);
    return status;
}

/* This is a helper function. */
static uint32_t _TIFFCastSSizeToUInt32(tmsize_t val, const char *module)
{
    if (val < 0)
    {
        TIFFError(module, "Unsigned integer underflow (negative)");
        return 0;
    }
    /* sizeof(tmsize_t) is determined by SIZEOF_SIZE_T */
#ifdef SIZEOF_SIZE_T
#if SIZEOF_SIZE_T > 4
    if (val > UINT32_MAX)
    {
        TIFFError(module, "Integer overflow");
        return 0;
    }
#endif
#else
#pragma message(                                                               \
    "---- Error: SIZEOF_SIZE_T not defined. Generate a compile error. ----")
    SIZEOF_SIZE_T
#endif
    return (uint32_t)val;
}

DECLAREreadFunc(tiffcp_readContigTilesIntoBuffer)
{
    int status = 1;
    tsize_t tilesize = TIFFTileSize(in);
    tdata_t tilebuf;
    uint32_t imagew = _TIFFCastSSizeToUInt32(TIFFScanlineSize(in),
                                             "readContigTilesIntoBuffer");
    uint32_t tilew = _TIFFCastSSizeToUInt32(TIFFTileRowSize(in),
                                            "readContigTilesIntoBuffer");
    int64_t iskew = (int64_t)imagew - (int64_t)tilew;
    uint8_t *bufp = buf;
    uint32_t tw, tl;
    uint32_t row;

    (void)spp;
    tilebuf = tiffcp_limitMalloc(tilesize);
    if (tilebuf == 0)
    {
        return 0;
    }
    _TIFFmemset(tilebuf, 0, tilesize);
    (void)TIFFGetField(in, TIFFTAG_TILEWIDTH, &tw);
    (void)TIFFGetField(in, TIFFTAG_TILELENGTH, &tl);
    if (tw == 0 || tl == 0)
    {
        status = 0;
        goto done;
    }

    for (row = 0; row < imagelength; row += tl)
    {
        uint32_t nrow = (row + tl > imagelength) ? imagelength - row : tl;
        uint32_t colb = 0;
        uint32_t col;

        for (col = 0; col < imagewidth && colb < imagew; col += tw)
        {
            if (TIFFReadTile(in, tilebuf, col, row, 0, 0) < 0 && !tiffcp_ignore)
            {
                TIFFError(TIFFFileName(in),
                          "Error, can't read tile at %" PRIu32 " %" PRIu32, col,
                          row);
                status = 0;
                goto done;
            }
            if (tilew > imagew - colb)
            {
                uint32_t width = imagew - colb;
                int64_t oskew = (int64_t)tilew - (int64_t)width;
                cpStripToTile(bufp + colb, (uint8_t *)tilebuf, nrow, width,
                              oskew + iskew, oskew);
            }
            else
            {
                cpStripToTile(bufp + colb, (uint8_t *)tilebuf, nrow, tilew,
                              iskew, 0);
            }
            if (tilew > UINT32_MAX - colb)
            {
                status = 0;
                goto done;
            }
            colb += tilew;
        }
        {
            tmsize_t row_advance =
                _TIFFComputeRowOffset(in, imagew, nrow, "image row offset");
            if (row_advance == 0 && nrow != 0 && imagew != 0)
            {
                status = 0;
                goto done;
            }
            bufp += row_advance;
        }
    }
done:
    _TIFFfree(tilebuf);
    return status;
}

DECLAREreadFunc(tiffcp_readSeparateTilesIntoBuffer)
{
    int status = 1;
    uint32_t imagew = _TIFFCastSSizeToUInt32(TIFFRasterScanlineSize(in),
                                             "readSeparateTilesIntoBuffer");
    uint32_t tilew = _TIFFCastSSizeToUInt32(TIFFTileRowSize(in),
                                            "readSeparateTilesIntoBuffer");
    int64_t iskew;
    tsize_t tilesize = TIFFTileSize(in);
    tdata_t tilebuf;
    uint8_t *bufp = buf;
    uint32_t tw, tl;
    uint32_t row;
    uint16_t bps = 0, bytes_per_sample;
    uint32_t tilew_spp;
    uint32_t sample_stride;

    {
        uint64_t tilew_spp64 =
            _TIFFMultiply64(in, tilew, spp, "tile row stride");
        tilew_spp = _TIFFCastUInt64ToUInt32(in, tilew_spp64, "tile row stride");
        if ((tilew_spp64 == 0 && tilew != 0 && spp != 0) ||
            (tilew_spp == 0 && tilew_spp64 != 0))
        {
            TIFFError(TIFFFileName(in),
                      "Error, cannot handle that much samples per tile row "
                      "(Tile Width * Samples/Pixel)");
            return 0;
        }
    }

    if (tilew_spp > imagew || (imagew - tilew_spp) > INT_MAX)
    {
        TIFFError(TIFFFileName(in),
                  "Error, image raster scan line size is too large");
        return 0;
    }

    iskew = (int64_t)imagew - (int64_t)tilew_spp;
    tilebuf = tiffcp_limitMalloc(tilesize);
    if (tilebuf == 0)
    {
        return 0;
    }
    _TIFFmemset(tilebuf, 0, tilesize);
    (void)TIFFGetField(in, TIFFTAG_TILEWIDTH, &tw);
    (void)TIFFGetField(in, TIFFTAG_TILELENGTH, &tl);
    (void)TIFFGetField(in, TIFFTAG_BITSPERSAMPLE, &bps);
    if (tw == 0 || tl == 0)
    {
        status = 0;
        goto done;
    }
    if (bps == 0)
    {
        TIFFError(TIFFFileName(in), "Error, cannot read BitsPerSample");
        status = 0;
        goto done;
    }
    if ((bps % 8) != 0)
    {
        TIFFError(
            TIFFFileName(in),
            "Error, cannot handle BitsPerSample that is not a multiple of 8");
        status = 0;
        goto done;
    }
    bytes_per_sample = bps / 8;
    if (spp == 0 || bytes_per_sample == 0)
    {
        TIFFError(TIFFFileName(in), "Error, invalid sample size");
        status = 0;
        goto done;
    }
    {
        uint64_t sample_stride64 =
            _TIFFMultiply64(in, spp, bytes_per_sample, "sample stride");
        sample_stride =
            _TIFFCastUInt64ToUInt32(in, sample_stride64, "sample stride");
        if ((sample_stride64 == 0 && spp != 0) || tilew_spp == 0 ||
            sample_stride == 0)
        {
            status = 0;
            goto done;
        }
    }

    for (row = 0; row < imagelength; row += tl)
    {
        uint32_t nrow = (row + tl > imagelength) ? imagelength - row : tl;
        uint32_t colb = 0;
        uint32_t col;

        for (col = 0; col < imagewidth; col += tw)
        {
            tsample_t s;

            if (colb >= imagew)
            {
                break;
            }
            for (s = 0; s < spp; s++)
            {
                if (TIFFReadTile(in, tilebuf, col, row, 0, s) < 0 &&
                    !tiffcp_ignore)
                {
                    TIFFError(TIFFFileName(in),
                              "Error, can't read tile at %" PRIu32 " %" PRIu32
                              ", "
                              "sample %" PRIu16,
                              col, row, s);
                    status = 0;
                    goto done;
                }
                /*
                 * Tile is clipped horizontally.  Calculate
                 * visible portion and skewing factors.
                 */
                if (tilew_spp > imagew - colb)
                {
                    uint32_t width = imagew - colb;
                    int64_t oskew = (int64_t)tilew_spp - (int64_t)width;
                    uint64_t sample_offset64 = _TIFFMultiply64(
                        in, s, bytes_per_sample, "sample offset");
                    tmsize_t sample_offset = _TIFFCastUInt64ToSSize(
                        in, sample_offset64, "sample offset");
                    tmsize_t input_offset =
                        _TIFFAddSSize(in, colb, sample_offset, "input offset");
                    if ((sample_offset64 == 0 && s != 0) ||
                        (sample_offset == 0 && sample_offset64 != 0) ||
                        (input_offset == 0 &&
                         (colb != 0 || sample_offset != 0)))
                    {
                        status = 0;
                        goto done;
                    }
                    cpSeparateBufToContigBuf(
                        bufp + input_offset, (uint8_t *)tilebuf, nrow,
                        width / sample_stride, oskew + iskew, oskew / spp, spp,
                        bytes_per_sample);
                }
                else
                {
                    uint64_t sample_offset64 = _TIFFMultiply64(
                        in, s, bytes_per_sample, "sample offset");
                    tmsize_t sample_offset = _TIFFCastUInt64ToSSize(
                        in, sample_offset64, "sample offset");
                    tmsize_t input_offset =
                        _TIFFAddSSize(in, colb, sample_offset, "input offset");
                    if ((sample_offset64 == 0 && s != 0) ||
                        (sample_offset == 0 && sample_offset64 != 0) ||
                        (input_offset == 0 &&
                         (colb != 0 || sample_offset != 0)))
                    {
                        status = 0;
                        goto done;
                    }
                    cpSeparateBufToContigBuf(bufp + input_offset,
                                             (uint8_t *)tilebuf, nrow, tw,
                                             iskew, 0, spp, bytes_per_sample);
                }
            }
            if (tilew_spp > UINT32_MAX - colb)
            {
                status = 0;
                goto done;
            }
            colb += tilew_spp;
        }
        {
            tmsize_t row_advance =
                _TIFFComputeRowOffset(in, imagew, nrow, "image row offset");
            if (row_advance == 0 && nrow != 0 && imagew != 0)
            {
                status = 0;
                goto done;
            }
            bufp += row_advance;
        }
    }
done:
    _TIFFfree(tilebuf);
    return status;
}

DECLAREwriteFunc(tiffcp_writeBufferToContigStrips)
{
    uint32_t row;
    tstrip_t strip = 0;

    (void)imagewidth;
    (void)spp;
    (void)TIFFGetFieldDefaulted(out, TIFFTAG_ROWSPERSTRIP,
                                &tiffcp_rowsperstrip);
    for (row = 0; row < imagelength; row += tiffcp_rowsperstrip)
    {
        uint32_t nrows = (row + tiffcp_rowsperstrip > imagelength)
                             ? imagelength - row
                             : tiffcp_rowsperstrip;
        tsize_t stripsize = TIFFVStripSize(out, nrows);
        if (TIFFWriteEncodedStrip(out, strip++, buf, stripsize) < 0)
        {
            TIFFError(TIFFFileName(out), "Error, can't write strip %" PRIu32,
                      strip - 1u);
            return 0;
        }
        buf += stripsize;
    }
    return 1;
}

DECLAREwriteFunc(tiffcp_writeBufferToSeparateStrips)
{
    tmsize_t rowsize;
    uint64_t rowsize64;
    tsize_t stripsize = TIFFStripSize(out);
    tdata_t obuf;
    tstrip_t strip = 0;
    tsample_t s;
    uint16_t bps = 0, bytes_per_sample;

    obuf = tiffcp_limitMalloc(stripsize);
    if (obuf == NULL)
    {
        return (0);
    }
    _TIFFmemset(obuf, 0, stripsize);
    (void)TIFFGetFieldDefaulted(out, TIFFTAG_ROWSPERSTRIP,
                                &tiffcp_rowsperstrip);
    (void)TIFFGetField(out, TIFFTAG_BITSPERSAMPLE, &bps);
    if (bps == 0)
    {
        TIFFError(TIFFFileName(out), "Error, cannot read BitsPerSample");
        _TIFFfree(obuf);
        return 0;
    }
    if ((bps % 8) != 0)
    {
        TIFFError(
            TIFFFileName(out),
            "Error, cannot handle BitsPerSample that is not a multiple of 8");
        _TIFFfree(obuf);
        return 0;
    }
    bytes_per_sample = bps / 8;
    rowsize64 = _TIFFMultiply64(out, imagewidth, spp, "separate row stride");
    rowsize64 = _TIFFMultiply64(out, rowsize64, bytes_per_sample,
                                "separate row stride");
    if (rowsize64 == 0 && imagewidth != 0 && spp != 0)
    {
        _TIFFfree(obuf);
        return 0;
    }
    rowsize = _TIFFCastUInt64ToSSize(out, rowsize64, "separate row stride");
    if (rowsize == 0 && rowsize64 != 0)
    {
        _TIFFfree(obuf);
        return 0;
    }
    for (s = 0; s < spp; s++)
    {
        uint32_t row;
        for (row = 0; row < imagelength; row += tiffcp_rowsperstrip)
        {
            uint32_t nrows = (row + tiffcp_rowsperstrip > imagelength)
                                 ? imagelength - row
                                 : tiffcp_rowsperstrip;
            stripsize = TIFFVStripSize(out, nrows);

            {
                tmsize_t row_offset;
                tmsize_t in_offset;
                if (row == 0 || rowsize == 0)
                {
                    row_offset = 0;
                }
                else
                {
                    row_offset =
                        _TIFFComputeRowOffset(out, rowsize, row, "row offset");
                }
                if (row_offset == 0 && row != 0 && rowsize != 0)
                {
                    _TIFFfree(obuf);
                    return 0;
                }
                in_offset = _TIFFAddSSize(out, row_offset,
                                          (tmsize_t)s * bytes_per_sample,
                                          "input buffer offset");
                if (in_offset == 0 && (row_offset != 0 || s != 0))
                {
                    _TIFFfree(obuf);
                    return 0;
                }
                cpContigBufToSeparateBuf((uint8_t *)obuf, buf + in_offset,
                                         nrows, imagewidth, 0, 0, spp,
                                         bytes_per_sample);
            }
            if (TIFFWriteEncodedStrip(out, strip++, obuf, stripsize) < 0)
            {
                TIFFError(TIFFFileName(out),
                          "Error, can't write strip %" PRIu32, strip - 1u);
                _TIFFfree(obuf);
                return 0;
            }
        }
    }
    _TIFFfree(obuf);
    return 1;
}

DECLAREwriteFunc(tiffcp_writeBufferToContigTiles)
{
    uint32_t imagew = _TIFFCastSSizeToUInt32(TIFFScanlineSize(out),
                                             "writeBufferToContigTiles");
    uint32_t tilew = _TIFFCastSSizeToUInt32(TIFFTileRowSize(out),
                                            "writeBufferToContigTiles");
    int64_t iskew = (int64_t)imagew - (int64_t)tilew;
    tsize_t tilesize = TIFFTileSize(out);
    tdata_t obuf;
    uint8_t *bufp = buf;
    uint32_t tl, tw;
    uint32_t row;

    (void)spp;

    obuf = tiffcp_limitMalloc(TIFFTileSize(out));
    if (obuf == NULL)
    {
        return 0;
    }
    _TIFFmemset(obuf, 0, tilesize);
    (void)TIFFGetField(out, TIFFTAG_TILELENGTH, &tl);
    (void)TIFFGetField(out, TIFFTAG_TILEWIDTH, &tw);
    if (tw == 0 || tl == 0)
    {
        _TIFFfree(obuf);
        return 0;
    }
    for (row = 0; row < imagelength; row += tiffcp_tilelength)
    {
        uint32_t nrow = (row + tl > imagelength) ? imagelength - row : tl;
        uint32_t colb = 0;
        uint32_t col;

        for (col = 0; col < imagewidth && colb < imagew; col += tw)
        {
            /*
             * Tile is clipped horizontally.  Calculate
             * visible portion and skewing factors.
             */
            if (tilew > imagew - colb)
            {
                uint32_t width = imagew - colb;
                int64_t oskew = (int64_t)tilew - (int64_t)width;
                cpStripToTile((uint8_t *)obuf, bufp + colb, nrow, width, oskew,
                              oskew + iskew);
            }
            else
            {
                cpStripToTile((uint8_t *)obuf, bufp + colb, nrow, tilew, 0,
                              iskew);
            }
            if (TIFFWriteTile(out, obuf, col, row, 0, 0) < 0)
            {
                TIFFError(TIFFFileName(out),
                          "Error, can't write tile at %" PRIu32 " %" PRIu32,
                          col, row);
                _TIFFfree(obuf);
                return 0;
            }
            if (tilew > UINT32_MAX - colb)
            {
                _TIFFfree(obuf);
                return 0;
            }
            colb += tilew;
        }
        {
            tmsize_t row_advance =
                _TIFFComputeRowOffset(out, imagew, nrow, "image row offset");
            if (row_advance == 0 && nrow != 0 && imagew != 0)
            {
                _TIFFfree(obuf);
                return 0;
            }
            bufp += row_advance;
        }
    }
    _TIFFfree(obuf);
    return 1;
}

DECLAREwriteFunc(tiffcp_writeBufferToSeparateTiles)
{
    uint32_t imagew = _TIFFCastSSizeToUInt32(TIFFScanlineSize(out),
                                             "writeBufferToSeparateTiles");
    uint32_t tilew = _TIFFCastSSizeToUInt32(TIFFTileRowSize(out),
                                            "writeBufferToSeparateTiles");
    uint32_t iimagew = _TIFFCastSSizeToUInt32(TIFFRasterScanlineSize(out),
                                              "writeBufferToSeparateTiles");
    int64_t iskew;
    tsize_t tilesize = TIFFTileSize(out);
    tdata_t obuf;
    uint8_t *bufp = buf;
    uint32_t tl, tw;
    uint32_t row;
    uint16_t bps = 0, bytes_per_sample;
    uint64_t tilew_spp64;

    tilew_spp64 = _TIFFMultiply64(out, tilew, spp, "tile row stride");
    if ((tilew_spp64 == 0 && tilew != 0 && spp != 0) ||
        tilew_spp64 > (uint64_t)INT64_MAX)
    {
        return 0;
    }
    iskew = (int64_t)iimagew - (int64_t)tilew_spp64;
    obuf = tiffcp_limitMalloc(TIFFTileSize(out));
    if (obuf == NULL)
    {
        return 0;
    }
    _TIFFmemset(obuf, 0, tilesize);
    (void)TIFFGetField(out, TIFFTAG_TILELENGTH, &tl);
    (void)TIFFGetField(out, TIFFTAG_TILEWIDTH, &tw);
    (void)TIFFGetField(out, TIFFTAG_BITSPERSAMPLE, &bps);
    if (tw == 0 || tl == 0)
    {
        _TIFFfree(obuf);
        return 0;
    }
    if (bps == 0)
    {
        TIFFError(TIFFFileName(out), "Error, cannot read BitsPerSample");
        _TIFFfree(obuf);
        return 0;
    }
    if ((bps % 8) != 0)
    {
        TIFFError(
            TIFFFileName(out),
            "Error, cannot handle BitsPerSample that is not a multiple of 8");
        _TIFFfree(obuf);
        return 0;
    }
    bytes_per_sample = bps / 8;

    for (row = 0; row < imagelength; row += tl)
    {
        uint32_t nrow = (row + tl > imagelength) ? imagelength - row : tl;
        uint32_t colb = 0;
        uint32_t col;

        for (col = 0; col < imagewidth; col += tw)
        {
            tsample_t s;
            if (colb >= imagew)
            {
                break;
            }
            for (s = 0; s < spp; s++)
            {
                uint64_t col_offset64 =
                    _TIFFMultiply64(out, colb, spp, "input buffer offset");
                uint64_t sample_offset64 =
                    _TIFFMultiply64(out, s, bytes_per_sample, "sample offset");
                uint64_t input_offset64 = _TIFFAdd64(
                    out, col_offset64, sample_offset64, "input buffer offset");
                tmsize_t input_offset = _TIFFCastUInt64ToSSize(
                    out, input_offset64, "input buffer offset");
                if ((col_offset64 == 0 && colb != 0 && spp != 0) ||
                    (input_offset64 == 0 && (col_offset64 != 0 || s != 0)) ||
                    (input_offset == 0 && input_offset64 != 0))
                {
                    _TIFFfree(obuf);
                    return 0;
                }
                /*
                 * Tile is clipped horizontally.  Calculate
                 * visible portion and skewing factors.
                 */
                if (tilew > imagew - colb)
                {
                    uint32_t width = (imagew - colb);
                    int64_t oskew = (int64_t)tilew - (int64_t)width;
                    uint64_t oskew_spp64 =
                        _TIFFMultiply64(out, (uint64_t)oskew, spp, "tile skew");
                    int64_t clipped_iskew;
                    if ((oskew_spp64 == 0 && oskew != 0 && spp != 0) ||
                        oskew_spp64 > (uint64_t)INT64_MAX)
                    {
                        _TIFFfree(obuf);
                        return 0;
                    }
                    if (iskew > 0 && (int64_t)oskew_spp64 > INT64_MAX - iskew)
                    {
                        _TIFFfree(obuf);
                        return 0;
                    }
                    clipped_iskew = (int64_t)oskew_spp64 + iskew;

                    cpContigBufToSeparateBuf(
                        (uint8_t *)obuf, bufp + input_offset, nrow,
                        width / bytes_per_sample, oskew, clipped_iskew, spp,
                        bytes_per_sample);
                }
                else
                {
                    cpContigBufToSeparateBuf(
                        (uint8_t *)obuf, bufp + input_offset, nrow,
                        tiffcp_tilewidth, 0, iskew, spp, bytes_per_sample);
                }
                if (TIFFWriteTile(out, obuf, col, row, 0, s) < 0)
                {
                    TIFFError(TIFFFileName(out),
                              "Error, can't write tile at %" PRIu32 " %" PRIu32
                              " sample %" PRIu16,
                              col, row, s);
                    _TIFFfree(obuf);
                    return 0;
                }
            }
            if (tilew > UINT32_MAX - colb)
            {
                _TIFFfree(obuf);
                return 0;
            }
            colb += tilew;
        }
        {
            tmsize_t row_advance =
                _TIFFComputeRowOffset(out, iimagew, nrow, "image row offset");
            if (row_advance == 0 && nrow != 0 && iimagew != 0)
            {
                _TIFFfree(obuf);
                return 0;
            }
            bufp += row_advance;
        }
    }
    _TIFFfree(obuf);
    return 1;
}
