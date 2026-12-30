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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

static int readContigStripsIntoBuffer(TIFF *, uint8_t *);
static int readSeparateStripsIntoBuffer(TIFF *, uint8_t *, uint32_t, uint32_t,
                                        tsample_t, struct dump_opts *);
static int readContigTilesIntoBuffer(TIFF *, uint8_t *, uint32_t, uint32_t,
                                     uint32_t, uint32_t, tsample_t, uint16_t);
static int readSeparateTilesIntoBuffer(TIFF *, uint8_t *, uint32_t, uint32_t,
                                       uint32_t, uint32_t, tsample_t, uint16_t);

#define STRIP 1
#define TILE 2
tmsize_t tiffcrop_check_buffsize = 0;

/* This function could be modified to pass starting sample offset
 * and number of samples as args to select fewer than spp
 * from input image. These would then be passed to individual
 * extractContigSampleXX routines.
 */
static int readContigTilesIntoBuffer(TIFF *in, uint8_t *buf,
                                     uint32_t imagelength, uint32_t imagewidth,
                                     uint32_t tw, uint32_t tl, tsample_t spp,
                                     uint16_t bps)
{
    int status = 1;
    tsample_t sample = 0;
    tsample_t count = spp;
    uint32_t row, col, trow;
    uint32_t nrow, ncol;
    uint32_t dst_rowsize, shift_width;
    uint32_t bytes_per_sample, bytes_per_pixel;
    uint32_t prev_trailing_bits;
    tmsize_t tile_rowsize = TIFFTileRowSize(in);
    tmsize_t src_offset, dst_offset;
    tmsize_t row_offset, col_offset;
    uint8_t *bufp = buf;
    unsigned char *src = NULL;
    unsigned char *dst = NULL;
    tsize_t tbytes = 0, tile_buffsize = 0;
    tsize_t tilesize = TIFFTileSize(in);
    unsigned char *tilebuf = NULL;

    bytes_per_sample = (uint32_t)((bps + 7) / 8);
    if (tiffcrop_computeRowSize32(&bytes_per_pixel, 1, spp, bps, __func__))
    {
        return 0;
    }

    if ((bps % 8) == 0)
    {
        shift_width = 0;
    }
    else
    {
        if (bytes_per_pixel < (bytes_per_sample + 1))
        {
            shift_width = bytes_per_pixel;
        }
        else
        {
            shift_width = bytes_per_sample + 1;
        }
    }

    tile_buffsize = tilesize;
    if (tilesize == 0 || tile_rowsize == 0)
    {
        TIFFError("readContigTilesIntoBuffer",
                  "Tile size or tile rowsize is zero");
        exit(EXIT_FAILURE);
    }

    {
        tmsize_t calculated_tile_size =
            _TIFFMultiplySSize(in, tile_rowsize, tl, "tile buffer size");
        if (calculated_tile_size == 0)
        {
            TIFFError("readContigTilesIntoBuffer",
                      "Integer overflow when calculating buffer size.");
            exit(EXIT_FAILURE);
        }
        if (tilesize < calculated_tile_size)
        {
#ifdef DEBUG2
            TIFFError("readContigTilesIntoBuffer",
                      "Tilesize %" TIFF_SSIZE_FORMAT
                      " is too small, using alternate calculation "
                      "%" TIFF_SSIZE_FORMAT,
                      tilesize, calculated_tile_size);
#endif
            tile_buffsize = calculated_tile_size;
        }
    }

    /* Add 3 padding bytes for tiffcrop_extractContigSamplesShifted32bits */
    {
        tmsize_t padded_tile_buffsize;
        if (tiffcrop_computePaddedSize(&padded_tile_buffsize, tile_buffsize,
                                       "readContigTilesIntoBuffer"))
        {
            exit(EXIT_FAILURE);
        }
        tilebuf = (unsigned char *)tiffcrop_limitMalloc(padded_tile_buffsize);
    }
    if (tilebuf == 0)
    {
        return 0;
    }
    tilebuf[tile_buffsize] = 0;
    tilebuf[tile_buffsize + 1] = 0;
    tilebuf[tile_buffsize + 2] = 0;

    {
        uint64_t dst_rowsize64 = _TIFFComputeRowSize64(in, imagewidth, spp, bps,
                                                       "destination row size");
        dst_rowsize =
            _TIFFCastUInt64ToUInt32(in, dst_rowsize64, "destination row size");
        if (dst_rowsize64 == 0 || dst_rowsize == 0)
        {
            TIFFError("readContigTilesIntoBuffer",
                      "Integer overflow detected while calculating row size");
            _TIFFfree(tilebuf);
            return 0;
        }
    }
    for (row = 0; row < imagelength; row += tl)
    {
        nrow = (row + tl > imagelength) ? imagelength - row : tl;
        for (col = 0; col < imagewidth; col += tw)
        {
            tbytes = TIFFReadTile(in, tilebuf, col, row, 0, 0);
            if (tbytes < tilesize && !tiffcrop_ignore)
            {
                TIFFError(TIFFFileName(in),
                          "Error, can't read tile at row %" PRIu32
                          " col %" PRIu32 ", Read %" TIFF_SSIZE_FORMAT
                          " bytes of %" TIFF_SSIZE_FORMAT,
                          col, row, tbytes, tilesize);
                status = 0;
                _TIFFfree(tilebuf);
                return status;
            }

            row_offset =
                _TIFFComputeRowOffset(in, dst_rowsize, row, "row offset");
            {
                uint64_t col_bits =
                    _TIFFComputeBitOffset(in, col, spp, bps, "column offset");
                uint64_t col_offset64 = TIFFhowmany8_64(col_bits);
                col_offset =
                    _TIFFCastUInt64ToSSize(in, col_offset64, "column offset");
                if ((col_bits == 0 && col != 0) ||
                    (col_offset == 0 && col_offset64 != 0))
                {
                    TIFFError("readContigTilesIntoBuffer",
                              "Integer overflow detected while calculating "
                              "column offset");
                    status = 0;
                    _TIFFfree(tilebuf);
                    return status;
                }
            }
            if (row_offset == 0 && row != 0)
            {
                TIFFError("readContigTilesIntoBuffer",
                          "Integer overflow detected while calculating row "
                          "offset");
                status = 0;
                _TIFFfree(tilebuf);
                return status;
            }
            {
                tmsize_t total_offset =
                    _TIFFAddSSize(in, row_offset, col_offset, "buffer offset");
                if (total_offset == 0 && (row_offset != 0 || col_offset != 0))
                {
                    TIFFError("readContigTilesIntoBuffer",
                              "Integer overflow detected while calculating "
                              "buffer offset");
                    status = 0;
                    _TIFFfree(tilebuf);
                    return status;
                }
                bufp = buf + total_offset;
            }

            if (col + tw > imagewidth)
            {
                ncol = imagewidth - col;
            }
            else
            {
                ncol = tw;
            }

            /* Each tile scanline will start on a byte boundary but it
             * has to be merged into the scanline for the entire
             * image buffer and the previous segment may not have
             * ended on a byte boundary
             */
            /* Optimization for common bit depths, all samples */
            if (((bps % 8) == 0) && (count == spp))
            {
                for (trow = 0; trow < nrow; trow++)
                {
                    tmsize_t copy_bytes;
                    uint64_t copy_bytes64;
                    src_offset = _TIFFComputeRowOffset(in, tile_rowsize, trow,
                                                       "tile row offset");
                    copy_bytes64 = _TIFFComputeRowSize64(in, ncol, spp, bps,
                                                         "tile copy size");
                    copy_bytes = _TIFFCastUInt64ToSSize(in, copy_bytes64,
                                                        "tile copy size");
                    if ((src_offset == 0 && trow != 0) || copy_bytes == 0)
                    {
                        TIFFError("readContigTilesIntoBuffer",
                                  "Integer overflow detected while calculating "
                                  "tile copy size");
                        status = 0;
                        _TIFFfree(tilebuf);
                        return status;
                    }
                    _TIFFmemcpy(bufp, tilebuf + src_offset, copy_bytes);
                    bufp += dst_rowsize;
                }
            }
            else
            {
                /* Bit depths not a multiple of 8 and/or extract fewer than spp
                 * samples.  No partial byte is carried over from the tile
                 * to the left: TIFF requires tile widths that are multiples
                 * of 16, so each tile column starts on a byte boundary. */
                prev_trailing_bits = 0;
                if (_TIFFComputeBitOffset(in, ncol, spp, bps,
                                          "tile trailing bits") == 0 &&
                    ncol != 0)
                {
                    TIFFError("readContigTilesIntoBuffer",
                              "Integer overflow detected while calculating "
                              "tile trailing bits");
                    status = 0;
                    _TIFFfree(tilebuf);
                    return status;
                }

                /*	for (trow = 0; tl < nrow; trow++) */
                for (trow = 0; trow < nrow; trow++)
                {
                    src_offset = _TIFFComputeRowOffset(in, tile_rowsize, trow,
                                                       "tile row offset");
                    if (src_offset == 0 && trow != 0)
                    {
                        TIFFError("readContigTilesIntoBuffer",
                                  "Integer overflow detected while calculating "
                                  "tile row offset");
                        status = 0;
                        _TIFFfree(tilebuf);
                        return status;
                    }
                    src = tilebuf + src_offset;
                    dst_offset = _TIFFComputeRowOffset(
                        in, dst_rowsize, row + trow, "row offset");
                    if (dst_offset == 0 && (row + trow) != 0)
                    {
                        TIFFError("readContigTilesIntoBuffer",
                                  "Integer overflow detected while calculating "
                                  "row offset");
                        status = 0;
                        _TIFFfree(tilebuf);
                        return status;
                    }
                    {
                        tmsize_t total_offset = _TIFFAddSSize(
                            in, dst_offset, col_offset, "buffer offset");
                        if (total_offset == 0 &&
                            (dst_offset != 0 || col_offset != 0))
                        {
                            TIFFError("readContigTilesIntoBuffer",
                                      "Integer overflow detected while "
                                      "calculating buffer offset");
                            status = 0;
                            _TIFFfree(tilebuf);
                            return status;
                        }
                        dst = buf + total_offset;
                    }
                    switch (shift_width)
                    {
                        case 0:
                            if (tiffcrop_extractContigSamplesBytes(
                                    src, dst, ncol, sample, spp, bps, count, 0,
                                    ncol))
                            {
                                TIFFError("readContigTilesIntoBuffer",
                                          "Unable to extract row %" PRIu32
                                          " from tile %" PRIu32,
                                          row, TIFFCurrentTile(in));
                                _TIFFfree(tilebuf);
                                return 1;
                            }
                            break;
                        case 1:
                            if (bps == 1)
                            {
                                if (tiffcrop_extractContigSamplesShifted8bits(
                                        src, dst, ncol, sample, spp, bps, count,
                                        0, ncol, (int)prev_trailing_bits))
                                {
                                    TIFFError("readContigTilesIntoBuffer",
                                              "Unable to extract row %" PRIu32
                                              " from tile %" PRIu32,
                                              row, TIFFCurrentTile(in));
                                    _TIFFfree(tilebuf);
                                    return 1;
                                }
                                break;
                            }
                            else if (tiffcrop_extractContigSamplesShifted16bits(
                                         src, dst, ncol, sample, spp, bps,
                                         count, 0, ncol,
                                         (int)prev_trailing_bits))
                            {
                                TIFFError("readContigTilesIntoBuffer",
                                          "Unable to extract row %" PRIu32
                                          " from tile %" PRIu32,
                                          row, TIFFCurrentTile(in));
                                _TIFFfree(tilebuf);
                                return 1;
                            }
                            break;
                        case 2:
                            if (tiffcrop_extractContigSamplesShifted24bits(
                                    src, dst, ncol, sample, spp, bps, count, 0,
                                    ncol, (int)prev_trailing_bits))
                            {
                                TIFFError("readContigTilesIntoBuffer",
                                          "Unable to extract row %" PRIu32
                                          " from tile %" PRIu32,
                                          row, TIFFCurrentTile(in));
                                _TIFFfree(tilebuf);
                                return 1;
                            }
                            break;
                        case 3:
                        case 4:
                        case 5:
                            if (tiffcrop_extractContigSamplesShifted32bits(
                                    src, dst, ncol, sample, spp, bps, count, 0,
                                    ncol, (int)prev_trailing_bits))
                            {
                                TIFFError("readContigTilesIntoBuffer",
                                          "Unable to extract row %" PRIu32
                                          " from tile %" PRIu32,
                                          row, TIFFCurrentTile(in));
                                _TIFFfree(tilebuf);
                                return 1;
                            }
                            break;
                        default:
                            TIFFError("readContigTilesIntoBuffer",
                                      "Unsupported bit depth %" PRIu16, bps);
                            _TIFFfree(tilebuf);
                            return 1;
                    }
                }
            }
        }
    }

    _TIFFfree(tilebuf);
    return status;
}

static int readSeparateTilesIntoBuffer(TIFF *in, uint8_t *obuf,
                                       uint32_t imagelength,
                                       uint32_t imagewidth, uint32_t tw,
                                       uint32_t tl, uint16_t spp, uint16_t bps)
{
    int i, status = 1, sample;
    int shift_width, bytes_per_pixel;
    uint16_t bytes_per_sample;
    uint32_t row, col;   /* Current row and col of image */
    uint32_t nrow, ncol; /* Number of rows and cols in current tile */
    tmsize_t row_offset, col_offset; /* Output buffer offsets */
    tmsize_t dst_rowsize;
    tsize_t tbytes = 0, tilesize = TIFFTileSize(in);
    tsample_t s;
    uint8_t *bufp = obuf;
    unsigned char *srcbuffs[MAX_SAMPLES];
    unsigned char *tbuff = NULL;

    bytes_per_sample = (uint16_t)((bps + 7) / 8);
    {
        uint64_t dst_rowsize64 = _TIFFComputeRowSize64(in, imagewidth, spp, bps,
                                                       "destination row size");
        dst_rowsize =
            _TIFFCastUInt64ToSSize(in, dst_rowsize64, "destination row size");
        if (dst_rowsize64 == 0 || dst_rowsize == 0)
        {
            TIFFError("readSeparateTilesIntoBuffer",
                      "Integer overflow detected while calculating row size");
            return 0;
        }
    }

    {
        tmsize_t padded_tilesize;
        if (tiffcrop_computePaddedSize(&padded_tilesize, tilesize,
                                       "readSeparateTilesIntoBuffer"))
        {
            return 0;
        }

        for (sample = 0; (sample < spp) && (sample < MAX_SAMPLES); sample++)
        {
            srcbuffs[sample] = NULL;
            tbuff = (unsigned char *)tiffcrop_limitMalloc(padded_tilesize);
            if (!tbuff)
            {
                TIFFError("readSeparateTilesIntoBuffer",
                          "Unable to allocate tile read buffer for sample %d",
                          sample);
                for (i = 0; i < sample; i++)
                {
                    _TIFFfree(srcbuffs[i]);
                }
                return 0;
            }
            srcbuffs[sample] = tbuff;
        }
    }
    /* Each tile contains only the data for a single plane
     * arranged in scanlines of tw * bytes_per_sample bytes.
     */
    for (row = 0; row < imagelength; row += tl)
    {
        nrow = (row + tl > imagelength) ? imagelength - row : tl;
        for (col = 0; col < imagewidth; col += tw)
        {
            for (s = 0; s < spp && s < MAX_SAMPLES; s++)
            { /* Read each plane of a tile set into srcbuffs[s] */
                tbytes = TIFFReadTile(in, srcbuffs[s], col, row, 0, s);
                if (tbytes < 0 && !tiffcrop_ignore)
                {
                    TIFFError(TIFFFileName(in),
                              "Error, can't read tile for row %" PRIu32
                              " col %" PRIu32 ", "
                              "sample %" PRIu16,
                              col, row, s);
                    status = 0;
                    for (sample = 0; (sample < spp) && (sample < MAX_SAMPLES);
                         sample++)
                    {
                        tbuff = srcbuffs[sample];
                        if (tbuff != NULL)
                        {
                            _TIFFfree(tbuff);
                        }
                    }
                    return status;
                }
            }
            /* Tiles on the right edge may be padded out to tw
             * which must be a multiple of 16.
             * Ncol represents the visible (non padding) portion.
             */
            if (col + tw > imagewidth)
            {
                ncol = imagewidth - col;
            }
            else
            {
                ncol = tw;
            }

            row_offset =
                _TIFFComputeRowOffset(in, dst_rowsize, row, "row offset");
            {
                uint64_t col_bits =
                    _TIFFComputeBitOffset(in, col, spp, bps, "column offset");
                uint64_t col_offset64 = TIFFhowmany8_64(col_bits);
                col_offset =
                    _TIFFCastUInt64ToSSize(in, col_offset64, "column offset");
                if ((col_bits == 0 && col != 0) ||
                    (col_offset == 0 && col_offset64 != 0))
                {
                    TIFFError("readSeparateTilesIntoBuffer",
                              "Integer overflow detected while calculating "
                              "column offset");
                    status = 0;
                    break;
                }
            }
            if (row_offset == 0 && row != 0)
            {
                TIFFError("readSeparateTilesIntoBuffer",
                          "Integer overflow detected while calculating row "
                          "offset");
                status = 0;
                break;
            }
            {
                tmsize_t total_offset =
                    _TIFFAddSSize(in, row_offset, col_offset, "buffer offset");
                if (total_offset == 0 && (row_offset != 0 || col_offset != 0))
                {
                    TIFFError("readSeparateTilesIntoBuffer",
                              "Integer overflow detected while calculating "
                              "buffer offset");
                    status = 0;
                    break;
                }
                bufp = obuf + total_offset;
            }

            if ((bps % 8) == 0)
            {
                if (tiffcrop_combineSeparateTileSamplesBytes(
                        srcbuffs, bufp, ncol, nrow, imagewidth, tw, spp, bps))
                {
                    status = 0;
                    break;
                }
            }
            else
            {
                uint32_t bytes_per_pixel32;
                if (tiffcrop_computeRowSize32(&bytes_per_pixel32, 1, spp, bps,
                                              __func__))
                {
                    status = 0;
                    break;
                }
                bytes_per_pixel = (int)bytes_per_pixel32;
                if (bytes_per_pixel < (bytes_per_sample + 1))
                {
                    shift_width = bytes_per_pixel;
                }
                else
                {
                    shift_width = bytes_per_sample + 1;
                }

                switch (shift_width)
                {
                    case 1:
                        if (tiffcrop_combineSeparateTileSamples8bits(
                                srcbuffs, bufp, ncol, nrow, imagewidth, tw, spp,
                                bps, NULL, 0, 0))
                        {
                            status = 0;
                            break;
                        }
                        break;
                    case 2:
                        if (tiffcrop_combineSeparateTileSamples16bits(
                                srcbuffs, bufp, ncol, nrow, imagewidth, tw, spp,
                                bps, NULL, 0, 0))
                        {
                            status = 0;
                            break;
                        }
                        break;
                    case 3:
                        if (tiffcrop_combineSeparateTileSamples24bits(
                                srcbuffs, bufp, ncol, nrow, imagewidth, tw, spp,
                                bps, NULL, 0, 0))
                        {
                            status = 0;
                            break;
                        }
                        break;
                    case 4:
                    case 5:
                    case 6:
                    case 7:
                    case 8:
                        if (tiffcrop_combineSeparateTileSamples32bits(
                                srcbuffs, bufp, ncol, nrow, imagewidth, tw, spp,
                                bps, NULL, 0, 0))
                        {
                            status = 0;
                            break;
                        }
                        break;
                    default:
                        TIFFError("readSeparateTilesIntoBuffer",
                                  "Unsupported bit depth: %" PRIu16, bps);
                        status = 0;
                        break;
                }
            }
        }
    }

    for (sample = 0; (sample < spp) && (sample < MAX_SAMPLES); sample++)
    {
        tbuff = srcbuffs[sample];
        if (tbuff != NULL)
        {
            _TIFFfree(tbuff);
        }
    }

    return status;
}

static int readContigStripsIntoBuffer(TIFF *in, uint8_t *buf)
{
    uint8_t *bufp = buf;
    tmsize_t bytes_read = 0;
    uint32_t strip, nstrips = TIFFNumberOfStrips(in);
    tmsize_t stripsize = TIFFStripSize(in);
    tmsize_t rows = 0;
    tsize_t scanline_size = TIFFScanlineSize(in);

    if (scanline_size == 0)
    {
        TIFFError("", "TIFF scanline size is zero!");
        return 0;
    }

    for (strip = 0; strip < nstrips; strip++)
    {
        bytes_read = TIFFReadEncodedStrip(in, strip, bufp, -1);
        rows = bytes_read / scanline_size;
        if ((strip < (nstrips - 1)) && (bytes_read != (int32_t)stripsize))
        {
            TIFFError("",
                      "Strip %" PRIu32 ": read %" PRIu64
                      " bytes, strip size %" PRIu64,
                      strip + 1, (uint64_t)bytes_read, (uint64_t)stripsize);
        }

        if (bytes_read < 0 && !tiffcrop_ignore)
        {
            TIFFError("",
                      "Error reading strip %" PRIu32 " after %" PRIu64 " rows",
                      strip, (uint64_t)rows);
            return 0;
        }
        bufp += stripsize;
    }

    return 1;
} /* end readContigStripsIntoBuffer */

static int readSeparateStripsIntoBuffer(TIFF *in, uint8_t *obuf,
                                        uint32_t length, uint32_t width,
                                        uint16_t spp, struct dump_opts *dump)
{
    int i, bytes_per_sample, bytes_per_pixel, shift_width, result = 1;
    uint32_t j;
    tmsize_t bytes_read = 0;
    uint16_t bps = 0, planar;
    uint32_t nstrips;
    uint32_t strips_per_sample;
    uint32_t src_rowsize, dst_rowsize, rows_processed, rps;
    uint32_t rows_this_strip = 0;
    tsample_t s;
    tstrip_t strip;
    tsize_t scanlinesize = TIFFScanlineSize(in);
    tsize_t stripsize = TIFFStripSize(in);
    unsigned char *srcbuffs[MAX_SAMPLES];
    unsigned char *buff = NULL;
    unsigned char *dst = NULL;

    if (obuf == NULL)
    {
        TIFFError("readSeparateStripsIntoBuffer", "Invalid buffer argument");
        return (0);
    }

    memset((void *)srcbuffs, '\0', sizeof(srcbuffs));
    TIFFGetFieldDefaulted(in, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(in, TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(in, TIFFTAG_ROWSPERSTRIP, &rps);
    if (rps > length)
    {
        rps = length;
    }

    bytes_per_sample = ((bps + 7) / 8);
    {
        uint32_t bytes_per_pixel32;
        if (tiffcrop_computeRowSize32(&bytes_per_pixel32, 1, spp, bps,
                                      __func__))
        {
            return (0);
        }
        bytes_per_pixel = (int)bytes_per_pixel32;
    }
    if (bytes_per_pixel < (bytes_per_sample + 1))
    {
        shift_width = bytes_per_pixel;
    }
    else
    {
        shift_width = (bytes_per_sample + 1);
    }

    if (tiffcrop_computeRowSize32(&src_rowsize, width, 1, bps, __func__) ||
        tiffcrop_computeRowSize32(&dst_rowsize, width, spp, bps, __func__))
    {
        return (0);
    }

    if ((dump->infile != NULL) && (dump->level == 3))
    {
        tiffcrop_dump_info(dump->infile, dump->format, "",
                           "Image width %" PRIu32 ", length %" PRIu32
                           ", Scanline size, %4" PRId64 " bytes",
                           width, length, scanlinesize);
        tiffcrop_dump_info(dump->infile, dump->format, "",
                           "Bits per sample %" PRIu16
                           ", Samples per pixel %" PRIu16 ", Shift width %d",
                           bps, spp, shift_width);
    }

    /* Libtiff seems to assume/require that data for separate planes are
     * written one complete plane after another and not interleaved in any way.
     * Multiple scanlines and possibly strips of the same plane must be
     * written before data for any other plane.
     */
    nstrips = TIFFNumberOfStrips(in);
    strips_per_sample = nstrips / spp;

    /* Add 3 padding bytes for tiffcrop_combineSeparateSamples32bits */
    {
        tmsize_t padded_stripsize;
        if (tiffcrop_computePaddedSize(&padded_stripsize, stripsize,
                                       "readSeparateStripsIntoBuffer"))
        {
            exit(EXIT_FAILURE);
        }

        for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
        {
            srcbuffs[s] = NULL;
            buff = (unsigned char *)tiffcrop_limitMalloc(padded_stripsize);
            if (!buff)
            {
                TIFFError(
                    "readSeparateStripsIntoBuffer",
                    "Unable to allocate strip read buffer for sample %" PRIu16,
                    s);
                for (i = 0; i < s; i++)
                {
                    _TIFFfree(srcbuffs[i]);
                }
                return 0;
            }
            buff[stripsize] = 0;
            buff[stripsize + 1] = 0;
            buff[stripsize + 2] = 0;
            srcbuffs[s] = buff;
        }
    }

    rows_processed = 0;
    for (j = 0; (j < strips_per_sample) && (result == 1); j++)
    {
        for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
        {
            buff = srcbuffs[s];
            {
                uint64_t strip_offset =
                    _TIFFMultiply64(in, s, strips_per_sample, "strip index");
                uint64_t strip64 =
                    _TIFFAdd64(in, strip_offset, j, "strip index");
                strip = _TIFFCastUInt64ToUInt32(in, strip64, "strip index");
                if ((strip_offset == 0 && s != 0 && strips_per_sample != 0) ||
                    (strip64 == 0 && (strip_offset != 0 || j != 0)) ||
                    (strip == 0 && strip64 != 0))
                {
                    result = 0;
                    break;
                }
            }
            bytes_read = TIFFReadEncodedStrip(in, strip, buff, stripsize);
            if (bytes_read < 0)
            {
                rows_this_strip = 0;
            }
            else
            {
                rows_this_strip = (uint32_t)(bytes_read / src_rowsize);
            }
            if (bytes_read < 0 && !tiffcrop_ignore)
            {
                TIFFError(TIFFFileName(in),
                          "Error, can't read strip %" PRIu32
                          " for sample %" PRIu32,
                          strip, s + 1u);
                result = 0;
                break;
            }
#ifdef DEVELMODE
            TIFFError("",
                      "Strip %2" PRIu32 ", read %5zd"
                      " bytes for %4" PRIu32 " scanlines, shift width %d",
                      strip, bytes_read, rows_this_strip, shift_width);
#endif
        }

        if (rps > rows_this_strip)
        {
            rps = rows_this_strip;
        }
        {
            tmsize_t dst_offset = _TIFFComputeRowOffset(
                in, dst_rowsize, rows_processed, "row offset");
            if (dst_offset == 0 && rows_processed != 0)
            {
                TIFFError("readSeparateStripsIntoBuffer",
                          "Integer overflow detected while calculating row "
                          "offset");
                result = 0;
                break;
            }
            dst = obuf + dst_offset;
        }
        if ((bps % 8) == 0)
        {
            if (tiffcrop_combineSeparateSamplesBytes(srcbuffs, dst, width, rps,
                                                     spp, bps, dump->infile,
                                                     dump->format, dump->level))
            {
                result = 0;
                break;
            }
        }
        else
        {
            switch (shift_width)
            {
                case 1:
                    if (tiffcrop_combineSeparateSamples8bits(
                            srcbuffs, dst, width, rps, spp, bps, dump->infile,
                            dump->format, dump->level))
                    {
                        result = 0;
                        break;
                    }
                    break;
                case 2:
                    if (tiffcrop_combineSeparateSamples16bits(
                            srcbuffs, dst, width, rps, spp, bps, dump->infile,
                            dump->format, dump->level))
                    {
                        result = 0;
                        break;
                    }
                    break;
                case 3:
                    if (tiffcrop_combineSeparateSamples24bits(
                            srcbuffs, dst, width, rps, spp, bps, dump->infile,
                            dump->format, dump->level))
                    {
                        result = 0;
                        break;
                    }
                    break;
                case 4:
                case 5:
                case 6:
                case 7:
                case 8:
                    if (tiffcrop_combineSeparateSamples32bits(
                            srcbuffs, dst, width, rps, spp, bps, dump->infile,
                            dump->format, dump->level))
                    {
                        result = 0;
                        break;
                    }
                    break;
                default:
                    TIFFError("readSeparateStripsIntoBuffer",
                              "Unsupported bit depth: %" PRIu16, bps);
                    result = 0;
                    break;
            }
        }

        if ((rows_processed + rps) > length)
        {
            rows_processed = length;
            rps = length - rows_processed;
        }
        else
        {
            rows_processed += rps;
        }
    }

    /* free any buffers allocated for each plane or scanline and
     * any temporary buffers
     */
    for (s = 0; (s < spp) && (s < MAX_SAMPLES); s++)
    {
        buff = srcbuffs[s];
        if (buff != NULL)
        {
            _TIFFfree(buff);
        }
    }

    return (result);
} /* end readSeparateStripsIntoBuffer */

int tiffcrop_loadImage(TIFF *in, struct image_data *image,
                       struct dump_opts *dump, unsigned char **read_ptr)
{
    uint32_t i;
    float xres = 0.0f, yres = 0.0f;
    uint32_t nstrips = 0, ntiles = 0;
    uint16_t planar = 0;
    uint16_t bps = 0, spp = 0, res_unit = 0;
    uint16_t orientation = 0;
    uint16_t input_compression = 0, input_photometric = 0;
    uint16_t subsampling_horiz, subsampling_vert;
    uint32_t width = 0, length = 0;
    tmsize_t stsize = 0, tlsize = 0, buffsize = 0;
    tmsize_t scanlinesize = 0;
    uint32_t tw = 0, tl = 0; /* Tile width and length */
    tmsize_t tile_rowsize = 0;
    unsigned char *read_buff = NULL;
    int readunit = 0;

    TIFFGetFieldDefaulted(in, TIFFTAG_BITSPERSAMPLE, &bps);
    TIFFGetFieldDefaulted(in, TIFFTAG_SAMPLESPERPIXEL, &spp);
    TIFFGetFieldDefaulted(in, TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(in, TIFFTAG_ORIENTATION, &orientation);
    if (!TIFFGetFieldDefaulted(in, TIFFTAG_PHOTOMETRIC, &input_photometric))
    {
        TIFFError("loadImage", "Image lacks Photometric interpretation tag");
    }
    if (!TIFFGetField(in, TIFFTAG_IMAGEWIDTH, &width))
    {
        TIFFError("loadimage", "Image lacks image width tag");
    }
    if (!TIFFGetField(in, TIFFTAG_IMAGELENGTH, &length))
    {
        TIFFError("loadimage", "Image lacks image length tag");
    }
    TIFFGetFieldDefaulted(in, TIFFTAG_XRESOLUTION, &xres);
    TIFFGetFieldDefaulted(in, TIFFTAG_YRESOLUTION, &yres);
    if (!TIFFGetFieldDefaulted(in, TIFFTAG_RESOLUTIONUNIT, &res_unit))
    {
        res_unit = RESUNIT_INCH;
    }
    if (!TIFFGetField(in, TIFFTAG_COMPRESSION, &input_compression))
    {
        input_compression = COMPRESSION_NONE;
    }

#ifdef DEBUG2
    char compressionid[16];

    switch (input_compression)
    {
        case COMPRESSION_NONE: /* 1  dump mode */
            strcpy(compressionid, "None/dump");
            break;
        case COMPRESSION_CCITTRLE: /* 2 CCITT modified Huffman RLE */
            strcpy(compressionid, "Huffman RLE");
            break;
        case COMPRESSION_CCITTFAX3: /* 3 CCITT Group 3 fax encoding */
            strcpy(compressionid, "Group3 Fax");
            break;
        case COMPRESSION_CCITTFAX4: /* 4 CCITT Group 4 fax encoding */
            strcpy(compressionid, "Group4 Fax");
            break;
        case COMPRESSION_LZW: /* 5 Lempel-Ziv  & Welch */
            strcpy(compressionid, "LZW");
            break;
        case COMPRESSION_OJPEG: /* 6 !6.0 JPEG */
            strcpy(compressionid, "Old Jpeg");
            break;
        case COMPRESSION_JPEG: /* 7 %JPEG DCT compression */
            strcpy(compressionid, "New Jpeg");
            break;
        case COMPRESSION_NEXT: /* 32766 NeXT 2-bit RLE */
            strcpy(compressionid, "Next RLE");
            break;
        case COMPRESSION_CCITTRLEW: /* 32771 #1 w/ word alignment */
            strcpy(compressionid, "CITTRLEW");
            break;
        case COMPRESSION_PACKBITS: /* 32773 Macintosh RLE */
            strcpy(compressionid, "Mac Packbits");
            break;
        case COMPRESSION_THUNDERSCAN: /* 32809 ThunderScan RLE */
            strcpy(compressionid, "Thunderscan");
            break;
        case COMPRESSION_IT8CTPAD: /* 32895 IT8 CT w/padding */
            strcpy(compressionid, "IT8 padded");
            break;
        case COMPRESSION_IT8LW: /* 32896 IT8 Linework RLE */
            strcpy(compressionid, "IT8 RLE");
            break;
        case COMPRESSION_IT8MP: /* 32897 IT8 Monochrome picture */
            strcpy(compressionid, "IT8 mono");
            break;
        case COMPRESSION_IT8BL: /* 32898 IT8 Binary line art */
            strcpy(compressionid, "IT8 lineart");
            break;
        case COMPRESSION_PIXARFILM: /* 32908 Pixar companded 10bit LZW */
            strcpy(compressionid, "Pixar 10 bit");
            break;
        case COMPRESSION_PIXARLOG: /* 32909 Pixar companded 11bit ZIP */
            strcpy(compressionid, "Pixar 11bit");
            break;
        case COMPRESSION_DEFLATE: /* 32946 Deflate compression */
            strcpy(compressionid, "Deflate");
            break;
        case COMPRESSION_ADOBE_DEFLATE: /* 8 Deflate compression */
            strcpy(compressionid, "Adobe deflate");
            break;
        default:
            strcpy(compressionid, "None/unknown");
            break;
    }
    TIFFError("loadImage", "Input compression %s", compressionid);
#endif

    scanlinesize = TIFFScanlineSize(in);
    image->bps = bps;
    image->spp = spp;
    image->planar = planar;
    image->width = width;
    image->length = length;
    image->xres = xres;
    image->yres = yres;
    image->res_unit = res_unit;
    image->compression = input_compression;
    image->photometric = input_photometric;
#ifdef DEBUG2
    char photometricid[12];

    switch (input_photometric)
    {
        case PHOTOMETRIC_MINISWHITE:
            strcpy(photometricid, "MinIsWhite");
            break;
        case PHOTOMETRIC_MINISBLACK:
            strcpy(photometricid, "MinIsBlack");
            break;
        case PHOTOMETRIC_RGB:
            strcpy(photometricid, "RGB");
            break;
        case PHOTOMETRIC_PALETTE:
            strcpy(photometricid, "Palette");
            break;
        case PHOTOMETRIC_MASK:
            strcpy(photometricid, "Mask");
            break;
        case PHOTOMETRIC_SEPARATED:
            strcpy(photometricid, "Separated");
            break;
        case PHOTOMETRIC_YCBCR:
            strcpy(photometricid, "YCBCR");
            break;
        case PHOTOMETRIC_CIELAB:
            strcpy(photometricid, "CIELab");
            break;
        case PHOTOMETRIC_ICCLAB:
            strcpy(photometricid, "ICCLab");
            break;
        case PHOTOMETRIC_ITULAB:
            strcpy(photometricid, "ITULab");
            break;
        case PHOTOMETRIC_LOGL:
            strcpy(photometricid, "LogL");
            break;
        case PHOTOMETRIC_LOGLUV:
            strcpy(photometricid, "LOGLuv");
            break;
        default:
            strcpy(photometricid, "Unknown");
            break;
    }
    TIFFError("loadImage", "Input photometric interpretation %s",
              photometricid);

#endif
    image->orientation = orientation;
    switch (orientation)
    {
        case 0:
        case ORIENTATION_TOPLEFT:
            image->adjustments = 0;
            break;
        case ORIENTATION_TOPRIGHT:
            image->adjustments = MIRROR_HORIZ;
            break;
        case ORIENTATION_BOTRIGHT:
            image->adjustments = ROTATECW_180;
            break;
        case ORIENTATION_BOTLEFT:
            image->adjustments = MIRROR_VERT;
            break;
        case ORIENTATION_LEFTTOP:
            image->adjustments = MIRROR_VERT | ROTATECW_90;
            break;
        case ORIENTATION_RIGHTTOP:
            image->adjustments = ROTATECW_90;
            break;
        case ORIENTATION_RIGHTBOT:
            image->adjustments = MIRROR_VERT | ROTATECW_270;
            break;
        case ORIENTATION_LEFTBOT:
            image->adjustments = ROTATECW_270;
            break;
        default:
            image->adjustments = 0;
            image->orientation = ORIENTATION_TOPLEFT;
    }

    if ((bps == 0) || (spp == 0))
    {
        TIFFError("loadImage",
                  "Invalid samples per pixel (%" PRIu16
                  ") or bits per sample (%" PRIu16 ")",
                  spp, bps);
        return (-1);
    }

    /* This clause is taken from Tom Lane's tiffcp patch. The JPEG colour
     * mode must be selected before the buffer sizes below are computed:
     * with JPEGCOLORMODE_RGB the size functions report upsampled RGB
     * sizes, which is what the reads deliver. */
    if (input_compression == COMPRESSION_JPEG)
    { /* Force conversion to RGB */
        TIFFSetField(in, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    else
    { /* Otherwise, can't handle subsampled input */
        if (input_photometric == PHOTOMETRIC_YCBCR)
        {
            TIFFGetFieldDefaulted(in, TIFFTAG_YCBCRSUBSAMPLING,
                                  &subsampling_horiz, &subsampling_vert);
            if (subsampling_horiz != 1 || subsampling_vert != 1)
            {
                TIFFError("loadImage",
                          "Can't copy/convert subsampled image with "
                          "subsampling %" PRIu16 " horiz %" PRIu16 " vert",
                          subsampling_horiz, subsampling_vert);
                return (-1);
            }
        }
    }

    if (TIFFIsTiled(in))
    {
        readunit = TILE;
        tlsize = TIFFTileSize(in);
        ntiles = TIFFNumberOfTiles(in);
        TIFFGetField(in, TIFFTAG_TILEWIDTH, &tw);
        TIFFGetField(in, TIFFTAG_TILELENGTH, &tl);

        tile_rowsize = TIFFTileRowSize(in);
        if (ntiles == 0 || tlsize == 0 || tile_rowsize == 0 || tl == 0)
        {
            TIFFError("loadImage",
                      "File appears to be tiled, but the number of tiles, tile "
                      "size, tile length, or tile rowsize is zero.");
            exit(EXIT_FAILURE);
        }
        buffsize = _TIFFMultiplySSize(in, tlsize, ntiles, "tile buffer size");
        if (buffsize == 0)
        {
            TIFFError("loadImage",
                      "Integer overflow when calculating buffer size");
            exit(EXIT_FAILURE);
        }
        {
            tmsize_t tile_rows =
                _TIFFMultiplySSize(in, tile_rowsize, tl, "tile buffer size");
            tmsize_t calculated_buffsize =
                _TIFFMultiplySSize(in, tile_rows, ntiles, "tile buffer size");
            if (tile_rows == 0 || calculated_buffsize == 0)
            {
                TIFFError("loadImage",
                          "Integer overflow when calculating buffer size");
                exit(EXIT_FAILURE);
            }
            if (buffsize < calculated_buffsize)
            {
                buffsize = calculated_buffsize;

#ifdef DEBUG2
                TIFFError("loadImage",
                          "Tilesize %" TIFF_SSIZE_FORMAT
                          " is too small, using ntiles * tilelength * "
                          "tilerowsize %" TIFF_SSIZE_FORMAT,
                          tlsize, buffsize);
#endif
            }
        }

        if (dump->infile != NULL)
        {
            tiffcrop_dump_info(dump->infile, dump->format, "",
                               "Tilesize: %" TIFF_SSIZE_FORMAT
                               ", Number of Tiles: %" PRIu32
                               ", Tile row size: %" TIFF_SSIZE_FORMAT,
                               tlsize, ntiles, tile_rowsize);
        }
    }
    else
    {
        tmsize_t buffsize_check;
        readunit = STRIP;
        TIFFGetFieldDefaulted(in, TIFFTAG_ROWSPERSTRIP, &tiffcrop_rowsperstrip);
        stsize = TIFFStripSize(in);
        nstrips = TIFFNumberOfStrips(in);
        if (nstrips == 0 || stsize == 0)
        {
            TIFFError("loadImage", "File appears to be striped, but the number "
                                   "of stipes or stripe size is zero.");
            exit(EXIT_FAILURE);
        }

        buffsize = _TIFFMultiplySSize(in, stsize, nstrips, "strip buffer size");
        if (buffsize == 0)
        {
            TIFFError("loadImage",
                      "Integer overflow when calculating buffer size");
            exit(EXIT_FAILURE);
        }
        /* The buffsize_check and the possible adaptation of buffsize
         * has to account also for padding of each line to a byte boundary.
         * This is assumed by tiffcrop_mirrorImage() and tiffcrop_rotateImage().
         * Furthermore, functions like
         * tiffcrop_extractContigSamplesShifted32bits() need a buffer, which is
         * at least 3 bytes larger than the actual image. Otherwise
         * buffer-overflow might occur there.
         */
        {
            uint64_t rowbytes64 = _TIFFComputeRowSize64(in, width, spp, bps,
                                                        "loadImage row size");
            tmsize_t rowbytes;
            if (rowbytes64 == 0)
            {
                TIFFError("loadImage", "Integer overflow detected.");
                exit(EXIT_FAILURE);
            }
            rowbytes =
                _TIFFCastUInt64ToSSize(in, rowbytes64, "loadImage row size");
            if (rowbytes == 0)
            {
                TIFFError("loadImage", "Integer overflow detected.");
                exit(EXIT_FAILURE);
            }
            buffsize_check = _TIFFMultiplySSize(in, (tmsize_t)length, rowbytes,
                                                "loadImage buffer size");
            if (buffsize_check == 0)
            {
                TIFFError("loadImage", "Integer overflow detected.");
                exit(EXIT_FAILURE);
            }
        }
        if (buffsize < buffsize_check)
        {
            buffsize = buffsize_check;
#ifdef DEBUG2
            TIFFError("loadImage",
                      "Stripsize %" TIFF_SSIZE_FORMAT
                      " is too small, using imagelength * row size = "
                      "%" TIFF_SSIZE_FORMAT,
                      stsize, buffsize);
#endif
        }

        if (dump->infile != NULL)
        {
            tiffcrop_dump_info(
                dump->infile, dump->format, "",
                "Stripsize: %" TIFF_SSIZE_FORMAT ", Number of Strips: %" PRIu32
                ", Rows per Strip: %" PRIu32
                ", Scanline size: %" TIFF_SSIZE_FORMAT,
                stsize, nstrips, tiffcrop_rowsperstrip, scanlinesize);
        }
    }

    read_buff = *read_ptr;
    /* +3 : add a few guard bytes since tiffcrop_reverseSamples16bits() can read
     * a bit outside buffer */
    /* Reuse of read_buff from previous image is quite unsafe, because other
     * functions (like tiffcrop_rotateImage() etc.) reallocate that buffer with
     * different size without updating the local prev_readsize value. */
    if (read_buff)
    {
        _TIFFfree(read_buff);
        *read_ptr = NULL;
    }
    {
        tmsize_t padded_buffsize;
        if (tiffcrop_computePaddedSize(&padded_buffsize, buffsize, "loadImage"))
        {
            return (-1);
        }
        read_buff = (unsigned char *)tiffcrop_limitMalloc(padded_buffsize);
        tiffcrop_check_buffsize = padded_buffsize;
    }
    if (!read_buff)
    {
        TIFFError("loadImage", "Unable to allocate read buffer");
        return (-1);
    }

    /* tiffcrop_extractContigSamplesShifted8bits() ORs samples into this buffer.
     */
    memset(read_buff, 0, (size_t)tiffcrop_check_buffsize);

    *read_ptr = read_buff;

    /* N.B. The read functions used copy separate plane data into a buffer as
     * interleaved samples rather than separate planes so the same logic works
     * to extract regions regardless of the way the data are organized in the
     * input file.
     */
    switch (readunit)
    {
        case STRIP:
            if (planar == PLANARCONFIG_CONTIG)
            {
                if (!(readContigStripsIntoBuffer(in, read_buff)))
                {
                    TIFFError("loadImage",
                              "Unable to read contiguous strips into buffer");
                    return (-1);
                }
            }
            else
            {
                if (!(readSeparateStripsIntoBuffer(in, read_buff, length, width,
                                                   spp, dump)))
                {
                    TIFFError("loadImage",
                              "Unable to read separate strips into buffer");
                    return (-1);
                }
            }
            break;

        case TILE:
            if (planar == PLANARCONFIG_CONTIG)
            {
                if (!(readContigTilesIntoBuffer(in, read_buff, length, width,
                                                tw, tl, spp, bps)))
                {
                    TIFFError("loadImage",
                              "Unable to read contiguous tiles into buffer");
                    return (-1);
                }
            }
            else
            {
                if (!(readSeparateTilesIntoBuffer(in, read_buff, length, width,
                                                  tw, tl, spp, bps)))
                {
                    TIFFError("loadImage",
                              "Unable to read separate tiles into buffer");
                    return (-1);
                }
            }
            break;
        default:
            TIFFError("loadImage", "Unsupported image file format");
            return (-1);
    }
    if ((dump->infile != NULL) && (dump->level == 2))
    {
        tiffcrop_dump_info(dump->infile, dump->format, "loadImage",
                           "Image width %" PRIu32 ", length %" PRIu32
                           ", Raw image data, %4" TIFF_SSIZE_FORMAT " bytes",
                           width, length, buffsize);
        tiffcrop_dump_info(dump->infile, dump->format, "",
                           "Bits per sample %" PRIu16
                           ", Samples per pixel %" PRIu16,
                           bps, spp);

        if ((uint64_t)scanlinesize > 0x0ffffffffULL)
        {
            tiffcrop_dump_info(
                dump->infile, dump->format, "loadImage",
                "Attention: scanlinesize %" PRIu64
                " is larger than UINT32_MAX.\nFollowing dump might be wrong.",
                (uint64_t)scanlinesize);
        }
        for (i = 0; i < length; i++)
        {
            tmsize_t scanline_offset = _TIFFComputeRowOffset(
                in, scanlinesize, i, "scanline buffer offset");
            if (scanline_offset == 0 && i != 0 && scanlinesize != 0)
            {
                return (-1);
            }
            tiffcrop_dump_buffer(dump->infile, dump->format, 1,
                                 (uint32_t)scanlinesize, i,
                                 read_buff + scanline_offset);
        }
    }
    return (0);
} /* end tiffcrop_loadImage */
