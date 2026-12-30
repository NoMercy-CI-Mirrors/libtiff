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

static int writeBufferToContigStrips(TIFF *, uint8_t *, uint32_t);
static int writeBufferToContigTiles(TIFF *, uint8_t *, uint32_t, uint32_t,
                                    tsample_t, struct dump_opts *);
static int writeBufferToSeparateStrips(TIFF *, uint8_t *, uint32_t, uint32_t,
                                       tsample_t, struct dump_opts *);
static int writeBufferToSeparateTiles(TIFF *, uint8_t *, uint32_t, uint32_t,
                                      tsample_t, struct dump_opts *);
static int writeSingleSection(TIFF *, TIFF *, struct image_data *,
                              struct dump_opts *, uint32_t, uint32_t, double,
                              double, unsigned char *);

#define MAX_EXPORT_PAGES 999999 /* maximum number of export pages per file */
uint32_t tiffcrop_tilewidth = 0;
uint32_t tiffcrop_tilelength = 0;

uint16_t tiffcrop_config = 0;
uint16_t tiffcrop_compression = 0;
uint16_t tiffcrop_predictor = 0;
uint16_t tiffcrop_fillorder = 0;
uint32_t tiffcrop_g3opts = 0;
int tiffcrop_pageNum = 0;
/* YCbCr-only tags misdescribe samples that have been converted to RGB. */
static int isYCbCrOnlyTag(uint32_t tag)
{
    return tag == TIFFTAG_YCBCRCOEFFICIENTS ||
           tag == TIFFTAG_YCBCRSUBSAMPLING || tag == TIFFTAG_YCBCRPOSITIONING ||
           tag == TIFFTAG_REFERENCEBLACKWHITE;
}

static int writeBufferToContigStrips(TIFF *out, uint8_t *buf,
                                     uint32_t imagelength)
{
    uint32_t row, nrows, local_rowsperstrip;
    tstrip_t strip = 0;
    tsize_t stripsize;

    TIFFGetFieldDefaulted(out, TIFFTAG_ROWSPERSTRIP, &local_rowsperstrip);
    for (row = 0; row < imagelength; row += local_rowsperstrip)
    {
        nrows = (row + local_rowsperstrip > imagelength) ? imagelength - row
                                                         : local_rowsperstrip;
        stripsize = TIFFVStripSize(out, nrows);
        if (TIFFWriteEncodedStrip(out, strip++, buf, stripsize) < 0)
        {
            TIFFError(TIFFFileName(out), "Error, can't write strip %" PRIu32,
                      strip - 1);
            return 1;
        }
        buf += stripsize;
    }

    return 0;
}

/* Abandon plans to modify code so that plannar orientation separate images
 * do not have all samples for each channel written before all samples
 * for the next channel have been abandoned.
 * Libtiff internals seem to depend on all data for a given sample
 * being contiguous within a strip or tile when PLANAR_CONFIG is
 * separate. All strips or tiles of a given plane are written
 * before any strips or tiles of a different plane are stored.
 */
static int writeBufferToSeparateStrips(TIFF *out, uint8_t *buf, uint32_t length,
                                       uint32_t width, uint16_t spp,
                                       struct dump_opts *dump)
{
    uint8_t *src;
    uint16_t bps;
    uint32_t row, nrows, rowsize, local_rowsperstrip;
    uint32_t bytes_per_sample;
    tsample_t s;
    tstrip_t strip = 0;
    tsize_t stripsize;
    tsize_t rowstripsize, scanlinesize = TIFFScanlineSize(out);
    tmsize_t padded_rowstripsize;
    tdata_t obuf;

    (void)TIFFGetFieldDefaulted(out, TIFFTAG_ROWSPERSTRIP, &local_rowsperstrip);
    (void)TIFFGetFieldDefaulted(out, TIFFTAG_BITSPERSAMPLE, &bps);
    bytes_per_sample = (uint32_t)((bps + 7) / 8);
    if (tiffcrop_computeRowSize32(&rowsize, width, spp, bps, __func__))
    {
        return 1; /* source has interleaved samples */
    }
    if (bytes_per_sample == 0 ||
        local_rowsperstrip > UINT32_MAX / bytes_per_sample ||
        local_rowsperstrip * bytes_per_sample > UINT32_MAX / (width + 1))
    {
        TIFFError(TIFFFileName(out),
                  "Error, uint32_t overflow when computing rowsperstrip * "
                  "bytes_per_sample * (width + 1)");
        return 1;
    }
    rowstripsize = (tsize_t)local_rowsperstrip * bytes_per_sample * (width + 1);

    /* Add 3 padding bytes for extractContigSamples32bits */
    if (tiffcrop_computePaddedSize(&padded_rowstripsize, rowstripsize,
                                   __func__))
    {
        return 1;
    }
    obuf = tiffcrop_limitMalloc(padded_rowstripsize);
    if (obuf == NULL)
    {
        return 1;
    }

    for (s = 0; s < spp; s++)
    {
        for (row = 0; row < length; row += local_rowsperstrip)
        {
            nrows = (row + local_rowsperstrip > length) ? length - row
                                                        : local_rowsperstrip;

            stripsize = TIFFVStripSize(out, nrows);
            {
                tmsize_t row_offset =
                    _TIFFComputeRowOffset(out, rowsize, row, __func__);
                if (row_offset == 0 && row != 0)
                {
                    TIFFError(__func__,
                              "Integer overflow detected while calculating row "
                              "offset");
                    _TIFFfree(obuf);
                    return 1;
                }
                src = buf + row_offset;
            }
            memset(obuf, '\0', (size_t)padded_rowstripsize);
            if (tiffcrop_extractContigSamplesToBuffer(
                    (uint8_t *)obuf, src, nrows, width, s, spp, bps, dump))
            {
                _TIFFfree(obuf);
                return 1;
            }
            if ((dump->outfile != NULL) && (dump->level == 1))
            {
                if ((uint64_t)scanlinesize > 0x0ffffffffULL)
                {
                    tiffcrop_dump_info(
                        dump->infile, dump->format, "loadImage",
                        "Attention: scanlinesize %" PRIu64
                        " is larger than UINT32_MAX.\nFollowing dump "
                        "might be wrong.",
                        (uint64_t)scanlinesize);
                }
                tiffcrop_dump_info(
                    dump->outfile, dump->format, "",
                    "Sample %2d, Strip: %2u, bytes: %4" PRId64
                    ", Row %4u, bytes: %4u, Input offset: %6" PRId64,
                    s + 1, strip + 1, (int64_t)stripsize, row + 1,
                    (uint32_t)scanlinesize, (int64_t)(src - buf));
                tiffcrop_dump_buffer(dump->outfile, dump->format, nrows,
                                     (uint32_t)scanlinesize, row,
                                     (unsigned char *)obuf);
            }

            if (TIFFWriteEncodedStrip(out, strip++, obuf, stripsize) < 0)
            {
                TIFFError(TIFFFileName(out),
                          "Error, can't write strip %" PRIu32, strip - 1);
                _TIFFfree(obuf);
                return 1;
            }
        }
    }

    _TIFFfree(obuf);
    return 0;
}

/* Extract all planes from contiguous buffer into a single tile buffer
 * to be written out as a tile.
 */
static int writeBufferToContigTiles(TIFF *out, uint8_t *buf,
                                    uint32_t imagelength, uint32_t imagewidth,
                                    tsample_t spp, struct dump_opts *dump)
{
    uint16_t bps;
    uint32_t tl, tw;
    uint32_t row, col, nrow, ncol;
    uint32_t src_rowsize;
    tmsize_t col_offset;
    tmsize_t tile_rowsize = TIFFTileRowSize(out);
    uint8_t *bufp = buf;
    tsize_t tile_buffsize = 0;
    tsize_t tilesize = TIFFTileSize(out);
    tmsize_t padded_tile_buffsize;
    unsigned char *tilebuf = NULL;

    if (!TIFFGetField(out, TIFFTAG_TILELENGTH, &tl) ||
        !TIFFGetField(out, TIFFTAG_TILEWIDTH, &tw) ||
        !TIFFGetField(out, TIFFTAG_BITSPERSAMPLE, &bps))
    {
        return 1;
    }

    if (tilesize == 0 || tile_rowsize == 0 || tl == 0 || tw == 0)
    {
        TIFFError(
            "writeBufferToContigTiles",
            "Tile size, tile row size, tile width, or tile length is zero");
        exit(EXIT_FAILURE);
    }

    {
        tmsize_t calculated_tile_size =
            _TIFFMultiplySSize(out, tile_rowsize, tl, "tile buffer size");
        if (calculated_tile_size == 0)
        {
            TIFFError("writeBufferToContigTiles",
                      "Integer overflow when calculating buffer size");
            exit(EXIT_FAILURE);
        }
        tile_buffsize = tilesize;
        if (tilesize < calculated_tile_size)
        {
#ifdef DEBUG2
            TIFFError("writeBufferToContigTiles",
                      "Tilesize %" TIFF_SSIZE_FORMAT
                      " is too small, using alternate calculation "
                      "%" TIFF_SSIZE_FORMAT,
                      tilesize, calculated_tile_size);
#endif
            tile_buffsize = calculated_tile_size;
        }
    }

    {
        uint64_t src_rowsize64 =
            _TIFFComputeRowSize64(out, imagewidth, spp, bps, "source row size");
        src_rowsize =
            _TIFFCastUInt64ToUInt32(out, src_rowsize64, "source row size");
        if (src_rowsize64 == 0 || src_rowsize == 0)
        {
            TIFFError(TIFFFileName(out),
                      "Error, integer overflow when computing source row size");
            return 1;
        }
    }

    /* Add 3 padding bytes for extractContigSamples32bits */
    if (tiffcrop_computePaddedSize(&padded_tile_buffsize, tile_buffsize,
                                   __func__))
    {
        return 1;
    }
    tilebuf = (unsigned char *)tiffcrop_limitMalloc(padded_tile_buffsize);
    if (tilebuf == 0)
    {
        return 1;
    }
    memset(tilebuf, 0, (size_t)padded_tile_buffsize);
    for (row = 0; row < imagelength; row += tl)
    {
        nrow = (row + tl > imagelength) ? imagelength - row : tl;
        for (col = 0; col < imagewidth; col += tw)
        {
            /* Calculate visible portion of tile. */
            if (col + tw > imagewidth)
            {
                ncol = imagewidth - col;
            }
            else
            {
                ncol = tw;
            }

            {
                uint64_t col_bits =
                    _TIFFComputeBitOffset(out, col, spp, bps, "column offset");
                uint64_t col_offset64 = TIFFhowmany8_64(col_bits);
                tmsize_t row_offset =
                    _TIFFComputeRowOffset(out, src_rowsize, row, "row offset");
                col_offset =
                    _TIFFCastUInt64ToSSize(out, col_offset64, "column offset");
                if ((col_bits == 0 && col != 0) ||
                    (col_offset == 0 && col_offset64 != 0) ||
                    (row_offset == 0 && row != 0))
                {
                    TIFFError(TIFFFileName(out),
                              "Error, integer overflow when computing tile "
                              "buffer offset");
                    _TIFFfree(tilebuf);
                    return 1;
                }
                {
                    tmsize_t total_offset = _TIFFAddSSize(
                        out, row_offset, col_offset, "tile buffer offset");
                    if (total_offset == 0 &&
                        (row_offset != 0 || col_offset != 0))
                    {
                        TIFFError(TIFFFileName(out),
                                  "Error, integer overflow when computing tile "
                                  "buffer offset");
                        _TIFFfree(tilebuf);
                        return 1;
                    }
                    bufp = buf + total_offset;
                }
            }
            if (tiffcrop_extractContigSamplesToTileBuffer(
                    tilebuf, bufp, nrow, ncol, imagewidth, tw, 0, spp, spp, bps,
                    dump) > 0)
            {
                TIFFError("writeBufferToContigTiles",
                          "Unable to extract data to tile for row %" PRIu32
                          ", col %" PRIu32,
                          row, col);
                _TIFFfree(tilebuf);
                return 1;
            }

            if (TIFFWriteTile(out, tilebuf, col, row, 0, 0) < 0)
            {
                TIFFError("writeBufferToContigTiles",
                          "Cannot write tile at %" PRIu32 " %" PRIu32, col,
                          row);
                _TIFFfree(tilebuf);
                return 1;
            }
        }
    }
    _TIFFfree(tilebuf);

    return 0;
} /* end writeBufferToContigTiles */

/* Extract each plane from contiguous buffer into a single tile buffer
 * to be written out as a tile.
 */
static int writeBufferToSeparateTiles(TIFF *out, uint8_t *buf,
                                      uint32_t imagelength, uint32_t imagewidth,
                                      tsample_t spp, struct dump_opts *dump)
{
    /* Add 3 padding bytes for extractContigSamples32bits */
    tmsize_t tilesize = TIFFTileSize(out);
    tmsize_t padded_tilesize;
    tdata_t obuf;
    uint32_t tl, tw;
    uint32_t row, col, nrow, ncol;
    uint32_t src_rowsize;
    tmsize_t col_offset;
    uint16_t bps;
    tsample_t s;
    uint8_t *bufp = buf;

    if (tiffcrop_computePaddedSize(&padded_tilesize, tilesize, __func__))
    {
        return 1;
    }
    obuf = tiffcrop_limitMalloc(padded_tilesize);
    if (obuf == NULL)
    {
        return 1;
    }
    memset(obuf, 0, (size_t)padded_tilesize);

    if (!TIFFGetField(out, TIFFTAG_TILELENGTH, &tl) ||
        !TIFFGetField(out, TIFFTAG_TILEWIDTH, &tw) ||
        !TIFFGetField(out, TIFFTAG_BITSPERSAMPLE, &bps))
    {
        _TIFFfree(obuf);
        return 1;
    }

    {
        uint64_t src_rowsize64 =
            _TIFFComputeRowSize64(out, imagewidth, spp, bps, "source row size");
        src_rowsize =
            _TIFFCastUInt64ToUInt32(out, src_rowsize64, "source row size");
        if (src_rowsize64 == 0 || src_rowsize == 0)
        {
            TIFFError(TIFFFileName(out),
                      "Error, integer overflow when computing source row size");
            _TIFFfree(obuf);
            return 1;
        }
    }

    for (row = 0; row < imagelength; row += tl)
    {
        nrow = (row + tl > imagelength) ? imagelength - row : tl;
        for (col = 0; col < imagewidth; col += tw)
        {
            /* Calculate visible portion of tile. */
            if (col + tw > imagewidth)
            {
                ncol = imagewidth - col;
            }
            else
            {
                ncol = tw;
            }

            {
                uint64_t col_bits =
                    _TIFFComputeBitOffset(out, col, spp, bps, "column offset");
                uint64_t col_offset64 = TIFFhowmany8_64(col_bits);
                tmsize_t row_offset =
                    _TIFFComputeRowOffset(out, src_rowsize, row, "row offset");
                col_offset =
                    _TIFFCastUInt64ToSSize(out, col_offset64, "column offset");
                if ((col_bits == 0 && col != 0) ||
                    (col_offset == 0 && col_offset64 != 0) ||
                    (row_offset == 0 && row != 0))
                {
                    TIFFError(TIFFFileName(out),
                              "Error, integer overflow when computing tile "
                              "buffer offset");
                    _TIFFfree(obuf);
                    return 1;
                }
                {
                    tmsize_t total_offset = _TIFFAddSSize(
                        out, row_offset, col_offset, "tile buffer offset");
                    if (total_offset == 0 &&
                        (row_offset != 0 || col_offset != 0))
                    {
                        TIFFError(TIFFFileName(out),
                                  "Error, integer overflow when computing tile "
                                  "buffer offset");
                        _TIFFfree(obuf);
                        return 1;
                    }
                    bufp = buf + total_offset;
                }
            }

            for (s = 0; s < spp; s++)
            {
                if (tiffcrop_extractContigSamplesToTileBuffer(
                        (uint8_t *)obuf, bufp, nrow, ncol, imagewidth, tw, s, 1,
                        spp, bps, dump) > 0)
                {
                    TIFFError("writeBufferToSeparateTiles",
                              "Unable to extract data to tile for row %" PRIu32
                              ", col %" PRIu32 " sample %" PRIu16,
                              row, col, s);
                    _TIFFfree(obuf);
                    return 1;
                }

                if (TIFFWriteTile(out, obuf, col, row, 0, s) < 0)
                {
                    TIFFError("writeBufferToseparateTiles",
                              "Cannot write tile at %" PRIu32 " %" PRIu32
                              " sample %" PRIu16,
                              col, row, s);
                    _TIFFfree(obuf);
                    return 1;
                }
            }
        }
    }
    _TIFFfree(obuf);

    return 0;
} /* end writeBufferToSeparateTiles */

#define CopyField(tag, v)                                                      \
    if (TIFFGetField(in, tag, &(v)))                                           \
    TIFFSetField(out, tag, v)
#define CopyFieldFloat(tag, v)                                                 \
    if (TIFFGetField(in, tag, &(v)))                                           \
    TIFFSetField(out, tag, (double)(v))
#define CopyField2(tag, v1, v2)                                                \
    if (TIFFGetField(in, tag, &(v1), &(v2)))                                   \
    TIFFSetField(out, tag, v1, v2)
#define CopyField4(tag, v1, v2, v3, v4)                                        \
    if (TIFFGetField(in, tag, &(v1), &(v2), &(v3), &(v4)))                     \
    TIFFSetField(out, tag, v1, v2, v3, v4)

static void cpTag(TIFF *in, TIFF *out, uint16_t tag, uint16_t count,
                  TIFFDataType type)
{
    switch (type)
    {
        case TIFF_SHORT:
            if (count == 1)
            {
                uint16_t shortv;
                CopyField(tag, shortv);
            }
            else if (count == 2)
            {
                uint16_t shortv1, shortv2;
                CopyField2(tag, shortv1, shortv2);
            }
            else if (count == 4)
            {
                /* TIFFGetField() sets one or three of these. */
                uint16_t *tr = NULL, *tg = NULL, *tb = NULL, *ta = NULL;
                CopyField4(tag, tr, tg, tb, ta);
            }
            else if (count == (uint16_t)-1)
            {
                uint16_t shortv1;
                uint16_t *shortav;
                CopyField2(tag, shortv1, shortav);
            }
            break;
        case TIFF_LONG:
        {
            uint32_t longv;
            CopyField(tag, longv);
        }
        break;
        case TIFF_RATIONAL:
            if (count == 1)
            {
                float floatv;
                CopyFieldFloat(tag, floatv);
            }
            else if (count == (uint16_t)-1)
            {
                float *floatav;
                CopyField(tag, floatav);
            }
            break;
        case TIFF_ASCII:
        {
            char *stringv;
            CopyField(tag, stringv);
        }
        break;
        case TIFF_DOUBLE:
            if (count == 1)
            {
                double doublev;
                CopyField(tag, doublev);
            }
            else if (count == (uint16_t)-1)
            {
                double *doubleav;
                CopyField(tag, doubleav);
            }
            break;
        case TIFF_NOTYPE:
        case TIFF_BYTE:
        case TIFF_SBYTE:
        case TIFF_UNDEFINED:
        case TIFF_SSHORT:
        case TIFF_SLONG:
        case TIFF_SRATIONAL:
        case TIFF_FLOAT:
        case TIFF_IFD:
        case TIFF_LONG8:
        case TIFF_SLONG8:
        case TIFF_IFD8:
        default:
            TIFFError(TIFFFileName(in),
                      "Data type %u is not supported, tag %u skipped",
                      (unsigned)type, (unsigned)tag);
    }
}

static const struct cpTag
{
    uint16_t tag;
    uint16_t count;
    TIFFDataType type;
} tags[] = {
    {TIFFTAG_SUBFILETYPE, 1, TIFF_LONG},
    {TIFFTAG_THRESHHOLDING, 1, TIFF_SHORT},
    {TIFFTAG_DOCUMENTNAME, 1, TIFF_ASCII},
    {TIFFTAG_IMAGEDESCRIPTION, 1, TIFF_ASCII},
    {TIFFTAG_MAKE, 1, TIFF_ASCII},
    {TIFFTAG_MODEL, 1, TIFF_ASCII},
    {TIFFTAG_MINSAMPLEVALUE, 1, TIFF_SHORT},
    {TIFFTAG_MAXSAMPLEVALUE, 1, TIFF_SHORT},
    {TIFFTAG_XRESOLUTION, 1, TIFF_RATIONAL},
    {TIFFTAG_YRESOLUTION, 1, TIFF_RATIONAL},
    {TIFFTAG_PAGENAME, 1, TIFF_ASCII},
    {TIFFTAG_XPOSITION, 1, TIFF_RATIONAL},
    {TIFFTAG_YPOSITION, 1, TIFF_RATIONAL},
    {TIFFTAG_RESOLUTIONUNIT, 1, TIFF_SHORT},
    {TIFFTAG_SOFTWARE, 1, TIFF_ASCII},
    {TIFFTAG_DATETIME, 1, TIFF_ASCII},
    {TIFFTAG_ARTIST, 1, TIFF_ASCII},
    {TIFFTAG_HOSTCOMPUTER, 1, TIFF_ASCII},
    {TIFFTAG_WHITEPOINT, (uint16_t)-1, TIFF_RATIONAL},
    {TIFFTAG_PRIMARYCHROMATICITIES, (uint16_t)-1, TIFF_RATIONAL},
    {TIFFTAG_HALFTONEHINTS, 2, TIFF_SHORT},
    {TIFFTAG_INKSET, 1, TIFF_SHORT},
    {TIFFTAG_DOTRANGE, 2, TIFF_SHORT},
    {TIFFTAG_TARGETPRINTER, 1, TIFF_ASCII},
    {TIFFTAG_SAMPLEFORMAT, 1, TIFF_SHORT},
    {TIFFTAG_YCBCRCOEFFICIENTS, (uint16_t)-1, TIFF_RATIONAL},
    {TIFFTAG_YCBCRSUBSAMPLING, 2, TIFF_SHORT},
    {TIFFTAG_YCBCRPOSITIONING, 1, TIFF_SHORT},
    {TIFFTAG_REFERENCEBLACKWHITE, (uint16_t)-1, TIFF_RATIONAL},
    {TIFFTAG_EXTRASAMPLES, (uint16_t)-1, TIFF_SHORT},
    {TIFFTAG_SMINSAMPLEVALUE, 1, TIFF_DOUBLE},
    {TIFFTAG_SMAXSAMPLEVALUE, 1, TIFF_DOUBLE},
    {TIFFTAG_STONITS, 1, TIFF_DOUBLE},
};
#define NTAGS (sizeof(tags) / sizeof(tags[0]))

#define CopyTag(tag, count, type) cpTag(in, out, tag, count, type)

/* Start a new output file if one has not been previously opened or
 * autoindex is set to non-zero. Update page and file counters
 * so TIFFTAG PAGENUM will be correct in image.
 */
int tiffcrop_update_output_file(TIFF **tiffout, char *mode, int autoindex,
                                char *outname, unsigned int *page)
{
    static int findex = 0; /* file sequence indicator */
    size_t basename_len;
    char *sep;
    char export_ext[16];
    char exportname[PATH_MAX];

    if (autoindex && (*tiffout != NULL))
    {
        /* Close any export file that was previously opened */
        TIFFClose(*tiffout);
        *tiffout = NULL;
    }

    memcpy(export_ext, ".tiff", 6);
    memset(exportname, '\0', sizeof(exportname));

/* Leave room for page number portion of the new filename :
 * hyphen + 6 digits + dot + 4 extension characters + null terminator */
#define FILENUM_MAX_LENGTH (1 + 6 + 1 + 4 + 1)
    strncpy(exportname, outname, sizeof(exportname) - FILENUM_MAX_LENGTH);
    if (*tiffout == NULL) /* This is a new export file */
    {
        if (autoindex)
        { /* create a new filename for each export */
            findex++;
            sep = strstr(exportname, ".tif");
            if (sep == NULL)
            {
                sep = strstr(exportname, ".TIF");
            }
            if (sep != NULL)
            {
                strncpy(export_ext, sep, 5);
                *sep = '\0';
            }
            else
            {
                memcpy(export_ext, ".tiff", 5);
            }
            export_ext[5] = '\0';
            basename_len = strlen(exportname);

            /* MAX_EXPORT_PAGES limited to 6 digits to prevent string overflow
             * of pathname */
            if (findex > MAX_EXPORT_PAGES)
            {
                TIFFError("update_output_file",
                          "Maximum of %d pages per file exceeded",
                          MAX_EXPORT_PAGES);
                return 1;
            }

            /* We previously assured that there will be space left */
            snprintf(exportname + basename_len,
                     sizeof(exportname) - basename_len, "-%03d%.5s", findex,
                     export_ext);
        }
        exportname[sizeof(exportname) - 1] = '\0';

        TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
        if (opts == NULL)
        {
            return 1;
        }
        TIFFOpenOptionsSetMaxSingleMemAlloc(opts, tiffcrop_maxMalloc);
        *tiffout = TIFFOpenExt(exportname, mode, opts);
        TIFFOpenOptionsFree(opts);
        if (*tiffout == NULL)
        {
            TIFFError("update_output_file", "Unable to open output file %s",
                      exportname);
            return 1;
        }
        *page = 0;

        return 0;
    }
    else
    {
        (*page)++;
    }

    return 0;
} /* end tiffcrop_update_output_file */

int tiffcrop_writeSelections(TIFF *in, TIFF **out, struct crop_mask *crop,
                             struct image_data *image, struct dump_opts *dump,
                             struct buffinfo seg_buffs[], char *mp,
                             char *filename, unsigned int *page,
                             unsigned int total_pages)
{
    int i, page_count;
    int autoindex = 0;
    unsigned char *crop_buff = NULL;

    /* Where we open a new file depends on the export mode */
    switch (crop->exp_mode)
    {
        case ONE_FILE_COMPOSITE: /* Regions combined into single image */
            autoindex = 0;
            crop_buff = seg_buffs[0].buffer;
            if (tiffcrop_update_output_file(out, mp, autoindex, filename, page))
            {
                return (1);
            }
            if (tiffcrop_writeCroppedImage(in, *out, image, dump,
                                           crop->combined_width,
                                           crop->combined_length, crop_buff,
                                           (int)*page, (int)total_pages))
            {
                TIFFError("writeRegions", "Unable to write new image");
                return (-1);
            }
            break;
        case ONE_FILE_SEPARATED: /* Regions as separated images */
            autoindex = 0;
            if (tiffcrop_update_output_file(out, mp, autoindex, filename, page))
            {
                return (1);
            }
            {
                uint64_t page_count64 = _TIFFMultiply64(
                    in, crop->selections, total_pages, "page count");
                if ((page_count64 == 0 && crop->selections != 0 &&
                     total_pages != 0) ||
                    page_count64 > (uint64_t)INT_MAX)
                {
                    TIFFError("writeSelections",
                              "Integer overflow detected while calculating "
                              "page count");
                    return (1);
                }
                page_count = (int)page_count64;
            }
            for (i = 0; i < crop->selections; i++)
            {
                crop_buff = seg_buffs[i].buffer;
                if (tiffcrop_writeCroppedImage(
                        in, *out, image, dump, crop->regionlist[i].width,
                        crop->regionlist[i].length, crop_buff, (int)*page,
                        page_count))
                {
                    TIFFError("writeRegions", "Unable to write new image");
                    return (-1);
                }
            }
            break;
        case FILE_PER_IMAGE_COMPOSITE: /* Regions as composite image */
            autoindex = 1;
            if (tiffcrop_update_output_file(out, mp, autoindex, filename, page))
            {
                return (1);
            }

            crop_buff = seg_buffs[0].buffer;
            if (tiffcrop_writeCroppedImage(in, *out, image, dump,
                                           crop->combined_width,
                                           crop->combined_length, crop_buff,
                                           (int)*page, (int)total_pages))
            {
                TIFFError("writeRegions", "Unable to write new image");
                return (-1);
            }
            break;
        case FILE_PER_IMAGE_SEPARATED: /* Regions as separated images */
            autoindex = 1;
            page_count = (int)crop->selections;
            if (tiffcrop_update_output_file(out, mp, autoindex, filename, page))
            {
                return (1);
            }

            for (i = 0; i < crop->selections; i++)
            {
                crop_buff = seg_buffs[i].buffer;
                /* Write the current region to the current file */
                if (tiffcrop_writeCroppedImage(
                        in, *out, image, dump, crop->regionlist[i].width,
                        crop->regionlist[i].length, crop_buff, (int)*page,
                        page_count))
                {
                    TIFFError("writeRegions", "Unable to write new image");
                    return (-1);
                }
            }
            break;
        case FILE_PER_SELECTION:
            autoindex = 1;
            page_count = 1;
            for (i = 0; i < crop->selections; i++)
            {
                if (tiffcrop_update_output_file(out, mp, autoindex, filename,
                                                page))
                {
                    return (1);
                }

                crop_buff = seg_buffs[i].buffer;
                /* Write the current region to the current file */
                if (tiffcrop_writeCroppedImage(
                        in, *out, image, dump, crop->regionlist[i].width,
                        crop->regionlist[i].length, crop_buff, (int)*page,
                        page_count))
                {
                    TIFFError("writeRegions", "Unable to write new image");
                    return (-1);
                }
            }
            break;
        default:
            return (1);
    }

    return (0);
} /* end writeRegions */

int tiffcrop_writeImageSections(TIFF *in, TIFF *out, struct image_data *image,
                                struct pagedef *page, struct pageseg *sections,
                                struct dump_opts *dump, unsigned char *src_buff,
                                unsigned char **sect_buff_ptr)
{
    double hres, vres;
    uint32_t i, k, width, length, sectsize;
    unsigned char *sect_buff;

    if ((page->cols == 0) || (page->rows == 0))
    {
        TIFFError("Invalid subdivisions", "Rows and columns must be non-zero");
        return (-1);
    }

    if (page->cols > (MAX_SECTIONS / page->rows))
    {
        TIFFError("writeImageSections",
                  "Rows and Columns exceed maximum sections\n"
                  "Increase resolution or reduce sections");
        return (-1);
    }
    if (page->total_sections == 0)
    {
        uint64_t total_sections64 =
            _TIFFMultiply64(in, page->cols, page->rows, "subdivision count");
        page->total_sections =
            _TIFFCastUInt64ToUInt32(in, total_sections64, "subdivision count");
        if (total_sections64 == 0 || page->total_sections == 0)
        {
            return (-1);
        }
    }

    hres = page->hres;
    vres = page->vres;

    k = page->total_sections;
    if ((k < 1) || (k > MAX_SECTIONS))
    {
        TIFFError("writeImageSections",
                  "%" PRIu32 " Rows and Columns exceed maximum "
                  "sections\nIncrease resolution or reduce sections",
                  k);
        return (-1);
    }

    for (i = 0; i < k; i++)
    {
        width = sections[i].x2 - sections[i].x1 + 1;
        length = sections[i].y2 - sections[i].y1 + 1;
        {
            uint64_t bpr64 = _TIFFComputeRowSize64(
                in, width, image->spp, image->bps, "section row size");
            uint64_t sectsize64;
            if (bpr64 == 0)
            {
                TIFFError(
                    "writeImageSections",
                    "Integer overflow detected while calculating row size");
                return (-1);
            }
            sectsize64 =
                _TIFFMultiply64(in, bpr64, length, "section buffer size");
            if (sectsize64 == 0)
            {
                TIFFError("writeImageSections",
                          "Integer overflow detected while calculating section "
                          "size");
                return (-1);
            }
            if (sectsize64 > (uint64_t)UINT32_MAX - NUM_BUFF_OVERSIZE_BYTES)
            {
                TIFFError("writeImageSections",
                          "Section size exceeds UINT32_MAX");
                return (-1);
            }
            sectsize = (uint32_t)sectsize64;
        }
        /* allocate a buffer if we don't have one already */
        if (tiffcrop_createImageSection(sectsize, sect_buff_ptr))
        {
            TIFFError("writeImageSections",
                      "Unable to allocate section buffer");
            exit(EXIT_FAILURE);
        }
        sect_buff = *sect_buff_ptr;

        if (tiffcrop_extractImageSection(image, &sections[i], src_buff,
                                         sect_buff))
        {
            TIFFError("writeImageSections", "Unable to extract image sections");
            exit(EXIT_FAILURE);
        }

        /* call the write routine here instead of outside the loop */
        if (writeSingleSection(in, out, image, dump, width, length, hres, vres,
                               sect_buff))
        {
            TIFFError("writeImageSections", "Unable to write image section");
            exit(EXIT_FAILURE);
        }
    }

    return (0);
} /* end tiffcrop_writeImageSections */

/* Code in this function is heavily indebted to code in tiffcp
 * with modifications by Richard Nolde to handle orientation correctly.
 * It will have to be updated significantly if support is added to
 * extract one or more samples from original image since the
 * original code assumes we are always copying all samples.
 */
static int writeSingleSection(TIFF *in, TIFF *out, struct image_data *image,
                              struct dump_opts *dump, uint32_t width,
                              uint32_t length, double hres, double vres,
                              unsigned char *sect_buff)
{
    uint16_t bps, spp;
    int status;
    uint16_t input_compression, input_photometric;
    uint16_t input_planar;
    int rgb_from_ycbcr = 0;
    const struct cpTag *p;

    /*  Calling this seems to reset the compression mode on the TIFF *in file.
    TIFFGetField(in, TIFFTAG_JPEGCOLORMODE, &input_jpeg_colormode);
    */
    input_compression = image->compression;
    input_photometric = image->photometric;

    spp = image->spp;
    bps = image->bps;
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, spp);

#ifdef DEBUG2
    TIFFError("writeSingleSection", "Input compression: %s",
              (input_compression == COMPRESSION_OJPEG)
                  ? "Old Jpeg"
                  : ((input_compression == COMPRESSION_JPEG) ? "New Jpeg"
                                                             : "Non Jpeg"));
#endif
    /* This is the global variable compression which is set
     * if the user has specified a command line option for
     * a compression option.  Should be passed around in one
     * of the parameters instead of as a global. If no user
     * option specified it will still be (uint16_t) -1. */
    if (tiffcrop_compression != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_COMPRESSION, tiffcrop_compression);
    }
    else
    { /* OJPEG is no longer supported for writing so upgrade to JPEG */
        if (input_compression == COMPRESSION_OJPEG)
        {
            tiffcrop_compression = COMPRESSION_JPEG;
            tiffcrop_jpegcolormode = JPEGCOLORMODE_RAW;
            TIFFSetField(out, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
        }
        else /* Use the compression from the input file */
        {
            CopyField(TIFFTAG_COMPRESSION, tiffcrop_compression);
        }
    }

    if (tiffcrop_compression == COMPRESSION_JPEG)
    {
        if ((input_photometric ==
             PHOTOMETRIC_PALETTE) ||                 /* color map indexed */
            (input_photometric == PHOTOMETRIC_MASK)) /* holdout mask */
        {
            TIFFError("writeSingleSection",
                      "JPEG compression cannot be used with %s image data",
                      (input_photometric == PHOTOMETRIC_PALETTE) ? "palette"
                                                                 : "mask");
            return (-1);
        }
        if (tiffcrop_jpegcolormode == JPEGCOLORMODE_RGB &&
            input_photometric == PHOTOMETRIC_YCBCR)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
            rgb_from_ycbcr = 1;
        }
        else if (tiffcrop_jpegcolormode == -1 &&
                 input_photometric == PHOTOMETRIC_RGB)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        }
        else
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, input_photometric);
        }
    }
    else
    {
        if (tiffcrop_compression == COMPRESSION_SGILOG ||
            tiffcrop_compression == COMPRESSION_SGILOG24)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC,
                         spp == 1 ? PHOTOMETRIC_LOGL : PHOTOMETRIC_LOGLUV);
        }
        else if (input_compression == COMPRESSION_JPEG &&
                 input_photometric == PHOTOMETRIC_YCBCR)
        {
            /* See tiffcrop_writeCroppedImage(): the buffer holds full-size RGB.
             */
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
            rgb_from_ycbcr = 1;
        }
        else
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, image->photometric);
        }
    }

#ifdef DEBUG2
    TIFFError("writeSingleSection", "Input photometric: %s",
              (input_photometric == PHOTOMETRIC_RGB)
                  ? "RGB"
                  : ((input_photometric == PHOTOMETRIC_YCBCR)
                         ? "YCbCr"
                         : "Not RGB or YCbCr"));
#endif

    if (((input_photometric == PHOTOMETRIC_LOGL) ||
         (input_photometric == PHOTOMETRIC_LOGLUV)) &&
        ((tiffcrop_compression != COMPRESSION_SGILOG) &&
         (tiffcrop_compression != COMPRESSION_SGILOG24)))
    {
        TIFFError("writeSingleSection", "LogL and LogLuv source data require "
                                        "SGI_LOG or SGI_LOG24 compression");
        return (-1);
    }

    if (tiffcrop_fillorder != 0)
    {
        TIFFSetField(out, TIFFTAG_FILLORDER, tiffcrop_fillorder);
    }
    else
    {
        CopyTag(TIFFTAG_FILLORDER, 1, TIFF_SHORT);
    }

    /* The loadimage function reads input orientation and sets
     * image->orientation. The correct_image_orientation function
     * applies the required rotation and mirror operations to
     * present the data in TOPLEFT orientation and updates
     * image->orientation if any transforms are performed,
     * as per EXIF standard.
     */
    TIFFSetField(out, TIFFTAG_ORIENTATION, image->orientation);

    /*
     * Choose tiles/strip for the output image according to
     * the command line arguments (-tiles, -strips) and the
     * structure of the input image.
     */
    if (tiffcrop_outtiled == -1)
    {
        tiffcrop_outtiled = TIFFIsTiled(in);
    }
    if (tiffcrop_outtiled)
    {
        /*
         * Setup output file's tile width&height.  If either
         * is not specified, use either the value from the
         * input image or, if nothing is defined, use the
         * library default.
         */
        if (tiffcrop_tilewidth == (uint32_t)0)
        {
            TIFFGetField(in, TIFFTAG_TILEWIDTH, &tiffcrop_tilewidth);
        }
        if (tiffcrop_tilelength == (uint32_t)0)
        {
            TIFFGetField(in, TIFFTAG_TILELENGTH, &tiffcrop_tilelength);
        }

        if (tiffcrop_tilewidth == 0 || tiffcrop_tilelength == 0)
        {
            TIFFDefaultTileSize(out, &tiffcrop_tilewidth, &tiffcrop_tilelength);
        }
        TIFFDefaultTileSize(out, &tiffcrop_tilewidth, &tiffcrop_tilelength);
        TIFFSetField(out, TIFFTAG_TILEWIDTH, tiffcrop_tilewidth);
        TIFFSetField(out, TIFFTAG_TILELENGTH, tiffcrop_tilelength);
    }
    else
    {
        /*
         * RowsPerStrip is left unspecified: use either the
         * value from the input image or, if nothing is defined,
         * use the library default.
         */
        if (tiffcrop_rowsperstrip == (uint32_t)0)
        {
            if (!TIFFGetField(in, TIFFTAG_ROWSPERSTRIP, &tiffcrop_rowsperstrip))
            {
                tiffcrop_rowsperstrip =
                    TIFFDefaultStripSize(out, tiffcrop_rowsperstrip);
            }
            if (tiffcrop_compression != COMPRESSION_JPEG)
            {
                if (tiffcrop_rowsperstrip > length)
                {
                    tiffcrop_rowsperstrip = length;
                }
            }
        }
        else if (tiffcrop_rowsperstrip == (uint32_t)-1)
        {
            tiffcrop_rowsperstrip = length;
        }
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, tiffcrop_rowsperstrip);
    }

    TIFFGetFieldDefaulted(in, TIFFTAG_PLANARCONFIG, &input_planar);
    if (tiffcrop_config != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_PLANARCONFIG, tiffcrop_config);
    }
    else
    {
        CopyField(TIFFTAG_PLANARCONFIG, tiffcrop_config);
    }
    if (spp <= 4)
    {
        CopyTag(TIFFTAG_TRANSFERFUNCTION, 4, TIFF_SHORT);
    }
    CopyTag(TIFFTAG_COLORMAP, 4, TIFF_SHORT);

    /* SMinSampleValue & SMaxSampleValue */
    switch (tiffcrop_compression)
    {
        /* These are references to GLOBAL variables set by defaults
         * and /or the compression flag
         */
        case COMPRESSION_JPEG:
            if (((bps % 8) == 0) || ((bps % 12) == 0))
            {
                TIFFSetField(out, TIFFTAG_JPEGQUALITY, tiffcrop_quality);
                TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
            }
            else
            {
                TIFFError("writeSingleSection",
                          "JPEG compression requires 8 or 12 bits per sample");
                return (-1);
            }
            break;
        case COMPRESSION_LZW:
        case COMPRESSION_ADOBE_DEFLATE:
        case COMPRESSION_DEFLATE:
            if (tiffcrop_predictor != (uint16_t)-1)
            {
                TIFFSetField(out, TIFFTAG_PREDICTOR, tiffcrop_predictor);
            }
            else
            {
                CopyField(TIFFTAG_PREDICTOR, tiffcrop_predictor);
            }
            break;
        case COMPRESSION_CCITTFAX3:
        case COMPRESSION_CCITTFAX4:
            if (bps != 1)
            {
                TIFFError("writeCroppedImage",
                          "Group 3/4 compression is not usable with bps > 1");
                return (-1);
            }
            if (tiffcrop_compression == COMPRESSION_CCITTFAX3)
            {
                if (tiffcrop_g3opts != (uint32_t)-1)
                {
                    TIFFSetField(out, TIFFTAG_GROUP3OPTIONS, tiffcrop_g3opts);
                }
                else
                {
                    CopyField(TIFFTAG_GROUP3OPTIONS, tiffcrop_g3opts);
                }
            }
            else
            {
                CopyTag(TIFFTAG_GROUP4OPTIONS, 1, TIFF_LONG);
            }
            CopyTag(TIFFTAG_BADFAXLINES, 1, TIFF_LONG);
            CopyTag(TIFFTAG_CLEANFAXDATA, 1, TIFF_LONG);
            CopyTag(TIFFTAG_CONSECUTIVEBADFAXLINES, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXRECVPARAMS, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXRECVTIME, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXSUBADDRESS, 1, TIFF_ASCII);
            break;
        default:
            break;
    }
    {
        uint32_t len32;
        void **data;
        if (TIFFGetField(in, TIFFTAG_ICCPROFILE, &len32, &data))
        {
            TIFFSetField(out, TIFFTAG_ICCPROFILE, len32, data);
        }
    }
    {
        uint16_t ninks;
        const char *inknames;
        if (TIFFGetField(in, TIFFTAG_NUMBEROFINKS, &ninks))
        {
            TIFFSetField(out, TIFFTAG_NUMBEROFINKS, ninks);
            if (TIFFGetField(in, TIFFTAG_INKNAMES, &inknames))
            {
                int inknameslen = (int)strlen(inknames) + 1;
                const char *cp = inknames;
                while (ninks > 1)
                {
                    cp = strchr(cp, '\0');
                    if (cp)
                    {
                        cp++;
                        inknameslen += ((int)strlen(cp) + 1);
                    }
                    ninks--;
                }
                /* The setter reads char *, but only copies the names. */
                TIFFSetField(out, TIFFTAG_INKNAMES, inknameslen,
                             TIFF_CONST_CAST(char *, inknames));
            }
        }
    }
    {
        unsigned short pg0, pg1;
        if (TIFFGetField(in, TIFFTAG_PAGENUMBER, &pg0, &pg1))
        {
            if (tiffcrop_pageNum < 0) /* only one input file */
            {
                TIFFSetField(out, TIFFTAG_PAGENUMBER, pg0, pg1);
            }
            else
            {
                TIFFSetField(out, TIFFTAG_PAGENUMBER, tiffcrop_pageNum++, 0);
            }
        }
    }

    for (p = tags; p < &tags[NTAGS]; p++)
    {
        if (rgb_from_ycbcr && isYCbCrOnlyTag(p->tag))
        {
            /* The samples are no longer subsampled YCbCr. */
            continue;
        }
        CopyTag(p->tag, p->count, p->type);
    }

    /* Update these since they are overwritten from input res by loop above */
    TIFFSetField(out, TIFFTAG_XRESOLUTION, hres);
    TIFFSetField(out, TIFFTAG_YRESOLUTION, vres);

    /* Compute the tile or strip dimensions and write to disk */
    if (tiffcrop_outtiled)
    {
        if (tiffcrop_config == PLANARCONFIG_CONTIG)
        {
            status = writeBufferToContigTiles(out, sect_buff, length, width,
                                              spp, dump);
        }
        else
        {
            status = writeBufferToSeparateTiles(out, sect_buff, length, width,
                                                spp, dump);
        }
    }
    else
    {
        if (tiffcrop_config == PLANARCONFIG_CONTIG)
        {
            status = writeBufferToContigStrips(out, sect_buff, length);
        }
        else
        {
            status = writeBufferToSeparateStrips(out, sect_buff, length, width,
                                                 spp, dump);
        }
    }
    if (status)
    {
        TIFFError("writeSingleSection", "Unable to write image data");
        return (-1);
    }

    if (!TIFFWriteDirectory(out))
    {
        TIFFClose(out);
        return (-1);
    }

    return (0);
} /* end writeSingleSection */

/* Code in this function is heavily indebted to code in tiffcp
 * with modifications by Richard Nolde to handle orientation correctly.
 * It will have to be updated significantly if support is added to
 * extract one or more samples from original image since the
 * original code assumes we are always copying all samples.
 * Use of global variables for config, compression and others
 * should be replaced by addition to the crop_mask struct (which
 * will be renamed to proc_opts indicating that is controls
 * user supplied processing options, not just cropping) and
 * then passed in as an argument.
 */
int tiffcrop_writeCroppedImage(TIFF *in, TIFF *out, struct image_data *image,
                               struct dump_opts *dump, uint32_t width,
                               uint32_t length, unsigned char *crop_buff,
                               int pagenum, int total_pages)
{
    uint16_t bps, spp;
    uint16_t input_compression, input_photometric;
    uint16_t input_planar;
    int rgb_from_ycbcr = 0;
    const struct cpTag *p;

    input_compression = image->compression;
    input_photometric = image->photometric;
    spp = image->spp;
    bps = image->bps;

    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, bps);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, spp);

#ifdef DEBUG2
    TIFFError("writeCroppedImage", "Input compression: %s",
              (input_compression == COMPRESSION_OJPEG)
                  ? "Old Jpeg"
                  : ((input_compression == COMPRESSION_JPEG) ? "New Jpeg"
                                                             : "Non Jpeg"));
#endif

    if (tiffcrop_compression != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_COMPRESSION, tiffcrop_compression);
    }
    else
    {
        if (input_compression == COMPRESSION_OJPEG)
        {
            tiffcrop_compression = COMPRESSION_JPEG;
            tiffcrop_jpegcolormode = JPEGCOLORMODE_RAW;
            TIFFSetField(out, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
        }
        else
        {
            CopyField(TIFFTAG_COMPRESSION, tiffcrop_compression);
        }
    }

    if (tiffcrop_compression == COMPRESSION_JPEG)
    {
        if ((input_photometric ==
             PHOTOMETRIC_PALETTE) ||                 /* color map indexed */
            (input_photometric == PHOTOMETRIC_MASK)) /* $holdout mask */
        {
            TIFFError("writeCroppedImage",
                      "JPEG compression cannot be used with %s image data",
                      (input_photometric == PHOTOMETRIC_PALETTE) ? "palette"
                                                                 : "mask");
            return (-1);
        }
        if (tiffcrop_jpegcolormode == JPEGCOLORMODE_RGB &&
            input_photometric == PHOTOMETRIC_YCBCR)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
            rgb_from_ycbcr = 1;
        }
        else if (tiffcrop_jpegcolormode == -1 &&
                 input_photometric == PHOTOMETRIC_RGB)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
        }
        else
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, input_photometric);
        }
    }
    else
    {
        if (tiffcrop_compression == COMPRESSION_SGILOG ||
            tiffcrop_compression == COMPRESSION_SGILOG24)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC,
                         spp == 1 ? PHOTOMETRIC_LOGL : PHOTOMETRIC_LOGLUV);
        }
        else
        {
            if (input_compression == COMPRESSION_SGILOG ||
                input_compression == COMPRESSION_SGILOG24)
            {
                TIFFSetField(out, TIFFTAG_PHOTOMETRIC,
                             spp == 1 ? PHOTOMETRIC_LOGL : PHOTOMETRIC_LOGLUV);
            }
            else if (input_compression == COMPRESSION_JPEG &&
                     input_photometric == PHOTOMETRIC_YCBCR)
            {
                /* tiffcrop_loadImage() asks the JPEG codec for
                 * JPEGCOLORMODE_RGB, so the buffer holds full-size RGB samples.
                 * Label the output RGB too: with PHOTOMETRIC_YCBCR libtiff
                 * sizes tiles and strips for subsampled data and the RGB rows
                 * overrun them. */
                TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
                rgb_from_ycbcr = 1;
            }
            else
            {
                TIFFSetField(out, TIFFTAG_PHOTOMETRIC, image->photometric);
            }
        }
    }

    if (((input_photometric == PHOTOMETRIC_LOGL) ||
         (input_photometric == PHOTOMETRIC_LOGLUV)) &&
        ((tiffcrop_compression != COMPRESSION_SGILOG) &&
         (tiffcrop_compression != COMPRESSION_SGILOG24)))
    {
        TIFFError("writeCroppedImage", "LogL and LogLuv source data require "
                                       "SGI_LOG or SGI_LOG24 compression");
        return (-1);
    }

    if (tiffcrop_fillorder != 0)
    {
        TIFFSetField(out, TIFFTAG_FILLORDER, tiffcrop_fillorder);
    }
    else
    {
        CopyTag(TIFFTAG_FILLORDER, 1, TIFF_SHORT);
    }

    /* The loadimage function reads input orientation and sets
     * image->orientation. The correct_image_orientation function
     * applies the required rotation and mirror operations to
     * present the data in TOPLEFT orientation and updates
     * image->orientation if any transforms are performed,
     * as per EXIF standard.
     */
    TIFFSetField(out, TIFFTAG_ORIENTATION, image->orientation);

    /*
     * Choose tiles/strip for the output image according to
     * the command line arguments (-tiles, -strips) and the
     * structure of the input image.
     */
    if (tiffcrop_outtiled == -1)
    {
        tiffcrop_outtiled = TIFFIsTiled(in);
    }
    if (tiffcrop_outtiled)
    {
        /*
         * Setup output file's tile width&height.  If either
         * is not specified, use either the value from the
         * input image or, if nothing is defined, use the
         * library default.
         */
        if (tiffcrop_tilewidth == (uint32_t)0)
        {
            TIFFGetField(in, TIFFTAG_TILEWIDTH, &tiffcrop_tilewidth);
        }
        if (tiffcrop_tilelength == (uint32_t)0)
        {
            TIFFGetField(in, TIFFTAG_TILELENGTH, &tiffcrop_tilelength);
        }

        if (tiffcrop_tilewidth == 0 || tiffcrop_tilelength == 0)
        {
            TIFFDefaultTileSize(out, &tiffcrop_tilewidth, &tiffcrop_tilelength);
        }
        TIFFSetField(out, TIFFTAG_TILEWIDTH, tiffcrop_tilewidth);
        TIFFSetField(out, TIFFTAG_TILELENGTH, tiffcrop_tilelength);
    }
    else
    {
        /*
         * RowsPerStrip is left unspecified: use either the
         * value from the input image or, if nothing is defined,
         * use the library default.
         */
        if (tiffcrop_rowsperstrip == (uint32_t)0)
        {
            if (!TIFFGetField(in, TIFFTAG_ROWSPERSTRIP, &tiffcrop_rowsperstrip))
            {
                tiffcrop_rowsperstrip =
                    TIFFDefaultStripSize(out, tiffcrop_rowsperstrip);
            }
            if (tiffcrop_compression != COMPRESSION_JPEG)
            {
                if (tiffcrop_rowsperstrip > length)
                {
                    tiffcrop_rowsperstrip = length;
                }
            }
        }
        else if (tiffcrop_rowsperstrip == (uint32_t)-1)
        {
            tiffcrop_rowsperstrip = length;
        }
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, tiffcrop_rowsperstrip);
    }

    TIFFGetFieldDefaulted(in, TIFFTAG_PLANARCONFIG, &input_planar);
    if (tiffcrop_config != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_PLANARCONFIG, tiffcrop_config);
    }
    else
    {
        CopyField(TIFFTAG_PLANARCONFIG, tiffcrop_config);
    }
    if (spp <= 4)
    {
        CopyTag(TIFFTAG_TRANSFERFUNCTION, 4, TIFF_SHORT);
    }
    CopyTag(TIFFTAG_COLORMAP, 4, TIFF_SHORT);

    /* SMinSampleValue & SMaxSampleValue */
    switch (tiffcrop_compression)
    {
        case COMPRESSION_JPEG:
            if (((bps % 8) == 0) || ((bps % 12) == 0))
            {
                TIFFSetField(out, TIFFTAG_JPEGQUALITY, tiffcrop_quality);
                TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
            }
            else
            {
                TIFFError("writeCroppedImage",
                          "JPEG compression requires 8 or 12 bits per sample");
                return (-1);
            }
            break;
        case COMPRESSION_LZW:
        case COMPRESSION_ADOBE_DEFLATE:
        case COMPRESSION_DEFLATE:
            if (tiffcrop_predictor != (uint16_t)-1)
            {
                TIFFSetField(out, TIFFTAG_PREDICTOR, tiffcrop_predictor);
            }
            else
            {
                CopyField(TIFFTAG_PREDICTOR, tiffcrop_predictor);
            }
            break;
        case COMPRESSION_CCITTFAX3:
        case COMPRESSION_CCITTFAX4:
            if (bps != 1)
            {
                TIFFError("writeCroppedImage",
                          "Group 3/4 compression is not usable with bps > 1");
                return (-1);
            }
            if (tiffcrop_compression == COMPRESSION_CCITTFAX3)
            {
                if (tiffcrop_g3opts != (uint32_t)-1)
                {
                    TIFFSetField(out, TIFFTAG_GROUP3OPTIONS, tiffcrop_g3opts);
                }
                else
                {
                    CopyField(TIFFTAG_GROUP3OPTIONS, tiffcrop_g3opts);
                }
            }
            else
            {
                CopyTag(TIFFTAG_GROUP4OPTIONS, 1, TIFF_LONG);
            }
            CopyTag(TIFFTAG_BADFAXLINES, 1, TIFF_LONG);
            CopyTag(TIFFTAG_CLEANFAXDATA, 1, TIFF_LONG);
            CopyTag(TIFFTAG_CONSECUTIVEBADFAXLINES, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXRECVPARAMS, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXRECVTIME, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXSUBADDRESS, 1, TIFF_ASCII);
            break;
        case COMPRESSION_NONE:
        default:
            break;
    }
    {
        uint32_t len32;
        void **data;
        if (TIFFGetField(in, TIFFTAG_ICCPROFILE, &len32, &data))
        {
            TIFFSetField(out, TIFFTAG_ICCPROFILE, len32, data);
        }
    }
    {
        uint16_t ninks;
        const char *inknames;
        if (TIFFGetField(in, TIFFTAG_NUMBEROFINKS, &ninks))
        {
            TIFFSetField(out, TIFFTAG_NUMBEROFINKS, ninks);
            if (TIFFGetField(in, TIFFTAG_INKNAMES, &inknames))
            {
                int inknameslen = (int)strlen(inknames) + 1;
                const char *cp = inknames;
                while (ninks > 1)
                {
                    cp = strchr(cp, '\0');
                    if (cp)
                    {
                        cp++;
                        inknameslen += ((int)strlen(cp) + 1);
                    }
                    ninks--;
                }
                /* The setter reads char *, but only copies the names. */
                TIFFSetField(out, TIFFTAG_INKNAMES, inknameslen,
                             TIFF_CONST_CAST(char *, inknames));
            }
        }
    }
    {
        unsigned short pg0, pg1;
        if (TIFFGetField(in, TIFFTAG_PAGENUMBER, &pg0, &pg1))
        {
            TIFFSetField(out, TIFFTAG_PAGENUMBER, pagenum, total_pages);
        }
    }

    for (p = tags; p < &tags[NTAGS]; p++)
    {
        if (rgb_from_ycbcr && isYCbCrOnlyTag(p->tag))
        {
            /* The samples are no longer subsampled YCbCr. */
            continue;
        }
        CopyTag(p->tag, p->count, p->type);
    }

    /* Compute the tile or strip dimensions and write to disk */
    if (tiffcrop_outtiled)
    {
        if (tiffcrop_config == PLANARCONFIG_CONTIG)
        {
            if (writeBufferToContigTiles(out, crop_buff, length, width, spp,
                                         dump))
            {
                TIFFError("",
                          "Unable to write contiguous tile data for page %d",
                          pagenum);
                return (-1);
            }
        }
        else
        {
            if (writeBufferToSeparateTiles(out, crop_buff, length, width, spp,
                                           dump))
            {
                TIFFError("", "Unable to write separate tile data for page %d",
                          pagenum);
                return (-1);
            }
        }
    }
    else
    {
        if (tiffcrop_config == PLANARCONFIG_CONTIG)
        {
            if (writeBufferToContigStrips(out, crop_buff, length))
            {
                TIFFError("",
                          "Unable to write contiguous strip data for page %d",
                          pagenum);
                return (-1);
            }
        }
        else
        {
            if (writeBufferToSeparateStrips(out, crop_buff, length, width, spp,
                                            dump))
            {
                TIFFError("", "Unable to write separate strip data for page %d",
                          pagenum);
                return (-1);
            }
        }
    }

    if (!TIFFWriteDirectory(out))
    {
        TIFFError("", "Failed to write IFD for page number %d", pagenum);
        return (-1);
    }

    return (0);
} /* end tiffcrop_writeCroppedImage */
