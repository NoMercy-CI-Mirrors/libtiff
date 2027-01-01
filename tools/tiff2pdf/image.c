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
#include <string.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

static int t2p_read_rgba_file_order(T2P *, TIFF *, uint32_t *, uint32_t,
                                    uint32_t, uint32_t, uint32_t);
static unsigned char *t2p_read_tile_ycbcr_to_rgb(T2P *, TIFF *, ttile_t);
static int t2p_tile_collapse_left(tdata_t, tsize_t, uint32_t, uint32_t,
                                  uint32_t);

/*
 * This function returns a non-zero value when the tile is a right edge tile
 * or a bottom edge tile.
 */

/*
        This function returns a non-zero value when the tile is a right edge
   tile and a bottom edge tile.
*/

/*
        This function reads the raster image data from the input TIFF for an
   image and writes the data to the output PDF XObject image dictionary stream.
   It returns the amount written or zero on error.
*/

tsize_t t2p_readwrite_pdf_image(T2P *t2p, TIFF *input, TIFF *output)
{

    tsize_t written = 0;
    unsigned char *buffer = NULL;
    unsigned char *samplebuffer = NULL;
    tsize_t bufferoffset = 0;
    tsize_t samplebufferoffset = 0;
    tsize_t read = 0;
    tstrip_t i = 0;
    tstrip_t j = 0;
    tstrip_t stripcount = 0;
    tsize_t stripsize = 0;
    tsize_t sepstripcount = 0;
    tsize_t sepstripsize = 0;
#ifdef JPEG_SUPPORT
    unsigned char *jpt;
    float *xfloatp;
    uint64_t *sbc;
    unsigned char *stripbuffer;
    tsize_t striplength = 0;
    uint64_t max_striplength = 0;
#endif /* ifdef JPEG_SUPPORT */
    const char mod[] = "t2p_readwrite_pdf_image()";
    tsize_t tsdummy = 0;
    (void)tsdummy;
    (void)mod; /* unused when no raw-transcodable codec is configured */

    /* Fail if prior error (in particular, can't trust tiff_datasize) */
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return (0);
    }

    if (t2p->pdf_transcode == T2P_TRANSCODE_RAW)
    {
#ifdef CCITT_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_G4)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for "
                          "t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawStrip(input, 0, (tdata_t)buffer,
                                 t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                _TIFFfree(buffer);
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                /*
                 * make sure is lsb-to-msb
                 * bit-endianness fill order
                 */
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif /* ifdef CCITT_SUPPORT */
#ifdef ZIP_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_ZIP)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawStrip(input, 0, (tdata_t)buffer,
                                 t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                _TIFFfree(buffer);
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif /* ifdef ZIP_SUPPORT */
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            uint32_t count = 0;
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);

            stripcount = TIFFNumberOfStrips(input);
            TIFFGetField(input, TIFFTAG_STRIPBYTECOUNTS, &sbc);
            for (i = 0; i < stripcount; i++)
            {
                if (sbc[i] > max_striplength)
                {
                    max_striplength = sbc[i];
                }
            }
            stripbuffer = NULL;
            if (max_striplength != 0)
            {
                stripbuffer =
                    (unsigned char *)_TIFFmalloc((tmsize_t)max_striplength);
            }
            if (stripbuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" PRIu64
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          max_striplength, TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(stripbuffer, 0, max_striplength);

            /* Write SOI marker */
            _TIFFmemcpy(buffer, t2p_jpeg_soi_marker,
                        sizeof(t2p_jpeg_soi_marker));
            bufferoffset += (int)sizeof(t2p_jpeg_soi_marker);

            /* Inject an APP14 (Adobe) marker, which is needed to render JPEG
             * with raw 'R', 'G', 'B' components correctly in some viewers
             * such as Apple's Preview program, unless the image already
             * carries one, which is then copied from the first strip. */
            if (t2p->tiff_photometric == PHOTOMETRIC_RGB)
            {
                striplength =
                    TIFFReadRawStrip(input, 0, (tdata_t)stripbuffer, -1);
                if (striplength < 0)
                {
                    TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                    _TIFFfree(stripbuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                if (!t2p_jpeg_data_has_marker(stripbuffer, striplength, 0xee))
                {
                    _TIFFmemcpy(&(buffer[bufferoffset]), t2p_jpeg_app14_marker,
                                sizeof(t2p_jpeg_app14_marker));
                    bufferoffset += (int)sizeof(t2p_jpeg_app14_marker);
                }
            }

            if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) != 0 &&
                count > 4)
            {
                /* Check for SOI marker in JPEG tables */
                if (jpt[0] == 0xff && jpt[1] == 0xd8)
                {
                    /* Copy without SOI and EOI marker */
                    _TIFFmemcpy(&(buffer[bufferoffset]), &(jpt[2]), count - 4);
                    bufferoffset += count - 4;
                }
                else
                {
                    /* Copy without EOI marker */
                    _TIFFmemcpy(&(buffer[bufferoffset]), jpt, count - 2);
                    bufferoffset += count - 2;
                }
            }

            for (i = 0; i < stripcount; i++)
            {
                striplength =
                    TIFFReadRawStrip(input, i, (tdata_t)stripbuffer, -1);
                if (striplength < 0)
                {
                    TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                    _TIFFfree(stripbuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                if (!t2p_process_jpeg_strip(stripbuffer, &striplength, buffer,
                                            t2p->tiff_datasize, &bufferoffset,
                                            i, stripcount, t2p->tiff_length))
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "Can't process JPEG data in input file %s",
                              TIFFFileName(input));
                    _TIFFfree(stripbuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
            }
            add_t2pWriteFile_check(output, buffer, bufferoffset, mod, tsdummy);
            add_t2pWriteFile_check(output, t2p_jpeg_eoi_marker,
                                   sizeof(t2p_jpeg_eoi_marker), mod, tsdummy);
            _TIFFfree(stripbuffer);
            _TIFFfree(buffer);
            return (bufferoffset);
        }
#endif /* ifdef JPEG_SUPPORT */
        (void)0;
    }

    if (t2p->pdf_sample == T2P_SAMPLE_NOTHING)
    {
        buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
        if (buffer == NULL)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't allocate %" TIFF_SSIZE_FORMAT
                      " bytes of memory for t2p_readwrite_pdf_image, %s",
                      t2p->tiff_datasize, TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        memset(buffer, 0, (size_t)t2p->tiff_datasize);
        stripsize = TIFFStripSize(input);
        stripcount = TIFFNumberOfStrips(input);
        for (i = 0; i < stripcount; i++)
        {
            if (bufferoffset >= t2p->tiff_datasize)
            {
                break; /* buffer is full */
            }
            read = TIFFReadEncodedStrip(
                input, i, (tdata_t)&buffer[bufferoffset],
                TIFFmin(stripsize, t2p->tiff_datasize - bufferoffset));
            if (read < 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error on decoding strip %" PRIu32 " of %s", i,
                          TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            bufferoffset += read;
        }
    }
    else
    {
        if (t2p->pdf_sample & T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG)
        {

            sepstripsize = TIFFStripSize(input);
            sepstripcount = TIFFNumberOfStrips(input);

            stripsize = _TIFFMultiplySSize(input, sepstripsize,
                                           t2p->tiff_samplesperpixel,
                                           "separate strip buffer size");
            if (stripsize == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing separate strip buffer "
                          "size for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            stripcount = t2p_cast_ssize_to_uint32(sepstripcount /
                                                      t2p->tiff_samplesperpixel,
                                                  "t2p_readwrite_pdf_image");

            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            samplebuffer = (unsigned char *)_TIFFmalloc(stripsize);
            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            for (i = 0; i < stripcount; i++)
            {
                samplebufferoffset = 0;
                for (j = 0; j < t2p->tiff_samplesperpixel; j++)
                {
                    uint64_t sampleoffset64 = _TIFFMultiply64(
                        input, j, stripcount, "separate strip index");
                    uint64_t stripindex64 = _TIFFAdd64(input, sampleoffset64, i,
                                                       "separate strip index");
                    tstrip_t stripindex = _TIFFCastUInt64ToUInt32(
                        input, stripindex64, "separate strip index");
                    if ((sampleoffset64 == 0 && j != 0 && stripcount != 0) ||
                        (stripindex64 == 0 &&
                         (sampleoffset64 != 0 || i != 0)) ||
                        (stripindex == 0 && stripindex64 != 0))
                    {
                        t2p->t2p_error = T2P_ERR_ERROR;
                        _TIFFfree(samplebuffer);
                        _TIFFfree(buffer);
                        return (0);
                    }
                    if (samplebufferoffset >= stripsize)
                    {
                        break; /* sample buffer is full */
                    }
                    read = TIFFReadEncodedStrip(
                        input, stripindex,
                        (tdata_t) & (samplebuffer[samplebufferoffset]),
                        TIFFmin(sepstripsize, stripsize - samplebufferoffset));
                    if (read < 0)
                    {
                        TIFFError(TIFF2PDF_MODULE,
                                  "Error on decoding strip %" PRIu32 " of %s",
                                  stripindex, TIFFFileName(input));
                        t2p->t2p_error = T2P_ERR_ERROR;
                        _TIFFfree(samplebuffer);
                        _TIFFfree(buffer);
                        return (0);
                    }
                    samplebufferoffset += read;
                }
                t2p_sample_planar_separate_to_contig(
                    t2p, &(buffer[bufferoffset]), samplebuffer,
                    samplebufferoffset);
                bufferoffset += samplebufferoffset;
            }
            _TIFFfree(samplebuffer);
            goto dataready;
        }

        buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
        if (buffer == NULL)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't allocate %" TIFF_SSIZE_FORMAT
                      " bytes of memory for t2p_readwrite_pdf_image, %s",
                      t2p->tiff_datasize, TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        memset(buffer, 0, (size_t)t2p->tiff_datasize);
        stripsize = TIFFStripSize(input);
        /* t2p_read_rgba_file_order() below decodes YCbCr images itself.
         * Decoding their strips here as well would fail when the image
         * length is not a multiple of the vertical subsampling: the buffer
         * holds whole rows, but the last strip ends in a whole block row. */
        stripcount = (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
                         ? 0
                         : TIFFNumberOfStrips(input);
        for (i = 0; i < stripcount; i++)
        {
            if (bufferoffset >= t2p->tiff_datasize)
            {
                break; /* buffer is full */
            }
            read = TIFFReadEncodedStrip(
                input, i, (tdata_t)&buffer[bufferoffset],
                TIFFmin(stripsize, t2p->tiff_datasize - bufferoffset));
            if (read < 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error on decoding strip %" PRIu32 " of %s", i,
                          TIFFFileName(input));
                _TIFFfree(samplebuffer);
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            bufferoffset += read;
        }

        if (t2p->pdf_sample & T2P_SAMPLE_REALIZE_PALETTE)
        {
            tmsize_t new_size = TIFFSafeMultiply(tmsize_t, t2p->tiff_datasize,
                                                 t2p->tiff_samplesperpixel);

            if (new_size == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow while expanding palette for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }

            samplebuffer =
                (unsigned char *)_TIFFrealloc((tdata_t)buffer, new_size);

            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            else
            {
                buffer = samplebuffer;
                t2p->tiff_datasize *= t2p->tiff_samplesperpixel;
            }
            t2p_sample_realize_palette(t2p, buffer);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "sample count");
            uint32_t samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgba_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBAA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "sample count");
            uint32_t samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgbaa_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "RGBA raster size");
            uint64_t raster_size64;
            uint32_t samplecount;
            tmsize_t raster_size;

            if (samplecount64 == 0)
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Integer overflow while allocating RGBA raster for %s",
                    TIFFFileName(input));

                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            raster_size64 = _TIFFMultiply64(
                input, samplecount64, sizeof(uint32_t), "RGBA raster size");
            samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            raster_size = _TIFFCastUInt64ToSSize(input, raster_size64,
                                                 "RGBA raster size");
            if (raster_size64 == 0 || samplecount == 0 || raster_size == 0)
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Integer overflow while allocating RGBA raster for %s",
                    TIFFFileName(input));

                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }

            samplebuffer =
                (unsigned char *)_TIFFrealloc((tdata_t)buffer, raster_size);
            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            else
            {
                buffer = samplebuffer;
            }
            /* The strips are not decoded beforehand, so this is the only
             * check of their data. */
            if (!t2p_read_rgba_file_order(t2p, input,
                                          /* reallocated above */
                                          TIFF_ALIGNED_CAST(uint32_t *, buffer),
                                          0, 0, t2p->tiff_width,
                                          t2p->tiff_length))
            {
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_abgr_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "sample count");
            uint32_t samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_lab_signed_to_unsigned((tdata_t)buffer, samplecount);
        }
    }

dataready:

    t2p_disable(output);
    TIFFSetField(output, TIFFTAG_PHOTOMETRIC, t2p->tiff_photometric);
    TIFFSetField(output, TIFFTAG_BITSPERSAMPLE, t2p->tiff_bitspersample);
    TIFFSetField(output, TIFFTAG_SAMPLESPERPIXEL, t2p->tiff_samplesperpixel);
    TIFFSetField(output, TIFFTAG_IMAGEWIDTH, t2p->tiff_width);
    TIFFSetField(output, TIFFTAG_IMAGELENGTH, t2p->tiff_length);
    TIFFSetField(output, TIFFTAG_ROWSPERSTRIP, t2p->tiff_length);
    TIFFSetField(output, TIFFTAG_PLANARCONFIG, t2p->tiff_planar);
    TIFFSetField(output, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

    switch (t2p->pdf_compression)
    {
        case T2P_COMPRESS_NONE:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
            break;
#ifdef CCITT_SUPPORT
        case T2P_COMPRESS_G4:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
            break;
#endif /* ifdef CCITT_SUPPORT */
#ifdef JPEG_SUPPORT
        case T2P_COMPRESS_JPEG:
            if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
            {
                /* Keep the chroma resolution of YCbCr input re-encoded
                 * from RGB, which would be subsampled 2x2 by default, where
                 * TIFF and libjpeg allow it. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
            }
            if (t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
            {
                /* YCbCr re-encoded from its samples, which
                 * t2p_ycbcr_raw_reencodable() allows.  Separate-plane
                 * YCbCr also comes here, with a subsampling that libtiff
                 * does not check, so check it again. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
                if (TIFFGetField(input, TIFFTAG_REFERENCEBLACKWHITE,
                                 &xfloatp) != 0)
                {
                    TIFFSetField(output, TIFFTAG_REFERENCEBLACKWHITE, xfloatp);
                }
            }
            if (TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_JPEG) ==
                0)
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Unable to use JPEG compression for input %s and output %s",
                    TIFFFileName(input), TIFFFileName(output));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            TIFFSetField(output, TIFFTAG_JPEGTABLESMODE, 0);

            if (t2p->pdf_colorspace & (T2P_CS_RGB | T2P_CS_LAB))
            {
                TIFFSetField(output, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
                if (t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RGB);
                }
                else
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RAW);
                }
            }
            if (t2p->pdf_colorspace & T2P_CS_GRAY)
            {
                (void)0;
            }
            if (t2p->pdf_colorspace & T2P_CS_CMYK)
            {
                (void)0;
            }
            if (t2p->pdf_defaultcompressionquality != 0)
            {
                TIFFSetField(output, TIFFTAG_JPEGQUALITY,
                             t2p->pdf_defaultcompressionquality);
            }

            break;
#endif /* ifdef JPEG_SUPPORT */
#ifdef ZIP_SUPPORT
        case T2P_COMPRESS_ZIP:
            TIFFSetField(output, TIFFTAG_COMPRESSION,
                         COMPRESSION_ADOBE_DEFLATE);
            if (t2p->pdf_defaultcompressionquality % 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_PREDICTOR,
                             t2p->pdf_defaultcompressionquality % 100);
            }
            if (t2p->pdf_defaultcompressionquality / 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_ZIPQUALITY,
                             (t2p->pdf_defaultcompressionquality / 100));
            }
            break;
#endif /* ifdef ZIP_SUPPORT */
        default:
            break;
    }

    t2p_enable(output);
    t2p->outputwritten = 0;
#ifdef JPEG_SUPPORT
    if (t2p->pdf_compression == T2P_COMPRESS_JPEG &&
        t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
    {
        tmsize_t write_size = _TIFFMultiplySSize(output, stripsize, stripcount,
                                                 "JPEG strip buffer size");
        if (write_size == 0)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Integer overflow computing JPEG strip buffer size");
            if (buffer != NULL)
            {
                _TIFFfree(buffer);
            }
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        bufferoffset =
            TIFFWriteEncodedStrip(output, (tstrip_t)0, buffer, write_size);
    }
    else
#endif /* ifdef JPEG_SUPPORT */
    {
        bufferoffset = TIFFWriteEncodedStrip(output, (tstrip_t)0, buffer,
                                             t2p->tiff_datasize);
    }
    if (buffer != NULL)
    {
        _TIFFfree(buffer);
        buffer = NULL;
    }

    if (bufferoffset == (tsize_t)-1)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Error writing encoded strip to output PDF %s",
                  TIFFFileName(output));
        t2p->t2p_error = T2P_ERR_ERROR;
        return (0);
    }

    written = t2p->outputwritten;
    return (written);
}

/*
 * This function reads the @width by @length area at column @col and row
 * @row of the image into @raster as ABGR with the RGBA interface, in the
 * order of the file: the page applies the TIFF orientation
 * (t2p_compose_pdf_page()), so it must not be applied here as well.  The
 * callers check that @col and @row are at most INT_MAX.  It stops at the
 * first decoding error.  It returns 1 on success, and 0 after reporting an
 * error.
 */

static int t2p_read_rgba_file_order(T2P *t2p, TIFF *input, uint32_t *raster,
                                    uint32_t col, uint32_t row, uint32_t width,
                                    uint32_t length)
{
    TIFFRGBAImage img;
    char emsg[1024] = "";
    int ok;

    if (!TIFFRGBAImageBegin(&img, input, 1, emsg))
    {
        TIFFError(TIFF2PDF_MODULE, "Can't convert %s to RGB: %s",
                  TIFFFileName(input), emsg);
        t2p->t2p_error = T2P_ERR_ERROR;
        return 0;
    }
    img.req_orientation = img.orientation;
    img.col_offset = (int)col;
    img.row_offset = (int)row;
    ok = TIFFRGBAImageGet(&img, raster, width, length);
    TIFFRGBAImageEnd(&img);
    if (!ok)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't convert %s to RGB at column %" PRIu32 ", row %" PRIu32,
                  TIFFFileName(input), col, row);
        t2p->t2p_error = T2P_ERR_ERROR;
    }
    return ok;
}

/*
 * This function decodes tile @tile of a YCbCr image to RGB with
 * t2p_read_rgba_file_order().  It returns a buffer holding the part of
 * the tile inside the image, cropped at the right and bottom edges, in the
 * order of the file, and sets t2p->tiff_datasize to its size.  It returns
 * NULL on error.
 */

static unsigned char *t2p_read_tile_ycbcr_to_rgb(T2P *t2p, TIFF *input,
                                                 ttile_t tile)
{
    const T2P_TILES *tiles = &t2p->tiff_tiles[t2p->pdf_page];
    uint64_t col64;
    uint64_t row64;
    uint32_t width;
    uint32_t length;
    uint64_t samplecount64;
    uint64_t raster_size64;
    tmsize_t raster_size;
    uint32_t samplecount;
    uint32_t *raster;

    if (tiles->tiles_tilecountx == 0 || tiles->tiles_tilewidth == 0 ||
        tiles->tiles_tilelength == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Invalid tile geometry in %s",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    col64 = (uint64_t)(tile % tiles->tiles_tilecountx) * tiles->tiles_tilewidth;
    row64 =
        (uint64_t)(tile / tiles->tiles_tilecountx) * tiles->tiles_tilelength;
    if (col64 >= t2p->tiff_width || row64 >= t2p->tiff_length ||
        col64 > INT_MAX || row64 > INT_MAX)
    {
        TIFFError(TIFF2PDF_MODULE, "Tile %" PRIu32 " is outside %s", tile,
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    width = (uint32_t)TIFFmin(tiles->tiles_tilewidth,
                              (uint64_t)t2p->tiff_width - col64);
    length = (uint32_t)TIFFmin(tiles->tiles_tilelength,
                               (uint64_t)t2p->tiff_length - row64);

    samplecount64 =
        _TIFFMultiply64(input, width, length, "RGBA tile raster size");
    raster_size64 = _TIFFMultiply64(input, samplecount64, sizeof(uint32_t),
                                    "RGBA tile raster size");
    samplecount =
        _TIFFCastUInt64ToUInt32(input, samplecount64, "tile sample count");
    raster_size =
        _TIFFCastUInt64ToSSize(input, raster_size64, "RGBA tile raster size");
    if (samplecount == 0 || raster_size == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow while allocating RGBA tile raster for %s",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    raster = (uint32_t *)_TIFFmalloc(raster_size);
    if (raster == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SSIZE_FORMAT
                  " bytes of memory for t2p_read_tile_ycbcr_to_rgb, %s",
                  raster_size, TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }

    /* The tile is not decoded otherwise, so this is the only check of its
     * data. */
    if (!t2p_read_rgba_file_order(t2p, input, raster, (uint32_t)col64,
                                  (uint32_t)row64, width, length))
    {
        _TIFFfree(raster);
        return NULL;
    }

    t2p->tiff_datasize = t2p_sample_abgr_to_rgb((tdata_t)raster, samplecount);
    if (t2p->tiff_datasize == 0)
    {
        _TIFFfree(raster);
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    return (unsigned char *)raster;
}

/*
 * This function reads the raster image data from the input TIFF for an image
 * tile and writes the data to the output PDF XObject image dictionary stream
 * for the tile.  It returns the amount written or zero on error.
 */

tsize_t t2p_readwrite_pdf_image_tile(T2P *t2p, TIFF *input, TIFF *output,
                                     ttile_t tile)
{

    uint16_t edge = 0;
    tsize_t written = 0;
    unsigned char *buffer = NULL;
    tsize_t bufferoffset = 0;
    unsigned char *samplebuffer = NULL;
    tsize_t samplebufferoffset = 0;
    tsize_t read = 0;
    uint16_t i = 0;
    ttile_t tilecount = 0;
    /* tsize_t tilesize=0; */
    ttile_t septilecount = 0;
    tsize_t septilesize = 0;
#ifdef JPEG_SUPPORT
    unsigned char *jpt;
    float *xfloatp;
    tmsize_t xint = 0;
#endif
    const char mod[] = "t2p_readwrite_pdf_image_tile()";
    tsize_t tsdummy = 0;
    (void)tsdummy;
    (void)mod; /* unused when no raw-transcodable codec is configured */

    /* Fail if prior error (in particular, can't trust tiff_datasize) */
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return (0);
    }

    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_right_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));
    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_bottom_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));

    if ((t2p->pdf_transcode == T2P_TRANSCODE_RAW) &&
        ((edge == 0)
#ifdef JPEG_SUPPORT
         || (t2p->pdf_compression == T2P_COMPRESS_JPEG)
#endif
             ))
    {
#ifdef CCITT_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_G4)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawTile(input, tile, (tdata_t)buffer,
                                t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawTile() failed");
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif
#ifdef ZIP_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_ZIP)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawTile(input, tile, (tdata_t)buffer,
                                t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawTile() failed");
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            unsigned char table_end[2];
            uint32_t count = 0;
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) != 0 &&
                count > 4)
            {
                tsize_t retTIFFReadRawTile;
                /* Ignore EOI marker of JpegTables */
                _TIFFmemcpy(buffer, jpt, count - 2);
                bufferoffset += count - 2;
                /* Store last 2 bytes of the JpegTables */
                table_end[0] = buffer[bufferoffset - 2];
                table_end[1] = buffer[bufferoffset - 1];
                xint = bufferoffset;
                bufferoffset -= 2;
                retTIFFReadRawTile = TIFFReadRawTile(
                    input, tile, (tdata_t) & ((buffer)[bufferoffset]), -1);
                if (retTIFFReadRawTile < 0)
                {
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                bufferoffset += retTIFFReadRawTile;
                /* Overwrite SOI marker of image scan with previously */
                /* saved end of JpegTables */
                buffer[xint - 2] = table_end[0];
                buffer[xint - 1] = table_end[1];
            }
            else
            {
                /* Without JPEGTables, the tile holds its own tables
                 * (JPEGTABLESMODE 0), and is a whole JPEG stream. */
                bufferoffset = TIFFReadRawTile(input, tile, (tdata_t)buffer,
                                               t2p->tiff_datasize);
                if (bufferoffset < 0)
                {
                    TIFFError(TIFF2PDF_MODULE, "TIFFReadRawTile() failed");
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
            }
            add_t2pWriteFile_check(output, buffer, bufferoffset, mod, tsdummy);
            _TIFFfree(buffer);
            return (bufferoffset);
        }
#endif
        (void)0;
    }

    if (t2p->pdf_sample == T2P_SAMPLE_NOTHING)
    {
        buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
        if (buffer == NULL)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't allocate %" TIFF_SSIZE_FORMAT
                      " bytes of memory for "
                      "t2p_readwrite_pdf_image_tile, %s",
                      t2p->tiff_datasize, TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        memset(buffer, 0, (size_t)t2p->tiff_datasize);

        read = TIFFReadEncodedTile(input, tile, (tdata_t)&buffer[bufferoffset],
                                   t2p->tiff_datasize);
        if (read == -1)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Error on decoding tile %" PRIu32 " of %s", tile,
                      TIFFFileName(input));
            _TIFFfree(buffer);
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
    }
    else
    {

        if (t2p->pdf_sample == T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG)
        {
            septilesize = TIFFTileSize(input);
            septilecount = TIFFNumberOfTiles(input);
            /* tilesize=septilesize*t2p->tiff_samplesperpixel; */
            tilecount = septilecount / t2p->tiff_samplesperpixel;
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            samplebuffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(samplebuffer, 0, (size_t)t2p->tiff_datasize);
            samplebufferoffset = 0;
            for (i = 0; i < t2p->tiff_samplesperpixel; i++)
            {
                uint64_t sampleoffset64 =
                    _TIFFMultiply64(input, i, tilecount, "separate tile index");
                uint64_t tileindex64 = _TIFFAdd64(input, sampleoffset64, tile,
                                                  "separate tile index");
                ttile_t tileindex = _TIFFCastUInt64ToUInt32(
                    input, tileindex64, "separate tile index");
                if ((sampleoffset64 == 0 && i != 0 && tilecount != 0) ||
                    (tileindex64 == 0 && (sampleoffset64 != 0 || tile != 0)) ||
                    (tileindex == 0 && tileindex64 != 0))
                {
                    _TIFFfree(samplebuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                read = TIFFReadEncodedTile(
                    input, tileindex,
                    (tdata_t) & (samplebuffer[samplebufferoffset]),
                    septilesize);
                if (read == -1)
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "Error on decoding tile %" PRIu32 " of %s",
                              tileindex, TIFFFileName(input));
                    _TIFFfree(samplebuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                samplebufferoffset += read;
            }
            t2p_sample_planar_separate_to_contig(
                t2p, &(buffer[bufferoffset]), samplebuffer, samplebufferoffset);
            bufferoffset += samplebufferoffset;
            _TIFFfree(samplebuffer);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
        {
            buffer = t2p_read_tile_ycbcr_to_rgb(t2p, input, tile);
            if (buffer == NULL)
            {
                return (0);
            }
        }

        if (buffer == NULL)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            read =
                TIFFReadEncodedTile(input, tile, (tdata_t)&buffer[bufferoffset],
                                    t2p->tiff_datasize);
            if (read == -1)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error on decoding tile %" PRIu32 " of %s", tile,
                          TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength,
                "tile sample count");
            uint32_t samplecount = _TIFFCastUInt64ToUInt32(input, samplecount64,
                                                           "tile sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing tile sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgba_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBAA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength,
                "tile sample count");
            uint32_t samplecount = _TIFFCastUInt64ToUInt32(input, samplecount64,
                                                           "tile sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing tile sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgbaa_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength,
                "tile sample count");
            uint32_t samplecount = _TIFFCastUInt64ToUInt32(input, samplecount64,
                                                           "tile sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing tile sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_lab_signed_to_unsigned((tdata_t)buffer, samplecount);
        }
    }

    /* t2p_read_tile_ycbcr_to_rgb() returns edge tiles already cropped. */
    if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile) != 0 &&
        t2p->tiff_photometric == PHOTOMETRIC_YCBCR &&
        t2p->tiff_planar == PLANARCONFIG_CONTIG &&
        !(t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB))
    {
        /* The packed samples of contiguous YCbCr are blocks of hor x ver
         * luma samples followed by Cb and Cr, a row of blocks at a time
         * (TIFFVTileSize() of ver rows), so crop whole blocks: keep the
         * first edgetilewidth / hor blocks of each row, rounded up.  The JPEG
         * raw encoder pads the last MCU by replication, as for a strip of
         * that width (#1213). */
        uint16_t hor = 1, ver = 1;
        const T2P_TILES *tiles = &t2p->tiff_tiles[t2p->pdf_page];
        TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver);
        if (hor == 0 || ver == 0 || tiles->tiles_tilewidth % hor != 0 ||
            tiles->tiles_tilelength % ver != 0 ||
            !t2p_tile_collapse_left(
                buffer, TIFFVTileSize(input, ver), tiles->tiles_tilewidth / hor,
                (tiles->tiles_edgetilewidth + hor - 1) / hor,
                tiles->tiles_tilelength / ver))
        {
            TIFFError(TIFF2PDF_MODULE, "Can't crop tile %" PRIu32 " of %s",
                      tile, TIFFFileName(input));
            _TIFFfree(buffer);
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
    }
    else if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile) !=
                 0 &&
             !(t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB))
    {
        if ((uint64_t)t2p->tiff_datasize <
            (uint64_t)TIFFTileRowSize(input) *
                (uint64_t)t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength)
        {
            /* we don't know how to handle PLANARCONFIG_CONTIG,
             * PHOTOMETRIC_YCBCR with 3 samples per pixel */
            TIFFWarning(TIFF2PDF_MODULE,
                        "Don't know how to collapse tile to the left");
        }
        else
        {
            if (!t2p_tile_collapse_left(
                    buffer, TIFFTileRowSize(input),
                    t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                    t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilewidth,
                    t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow while collapsing tile for %s",
                          TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
        }
    }

    t2p_disable(output);
    /* A tile converted from YCbCr holds RGB, which is not subsampled. */
    TIFFSetField(output, TIFFTAG_PHOTOMETRIC,
                 (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
                     ? PHOTOMETRIC_RGB
                     : t2p->tiff_photometric);
    TIFFSetField(output, TIFFTAG_BITSPERSAMPLE, t2p->tiff_bitspersample);
    TIFFSetField(output, TIFFTAG_SAMPLESPERPIXEL, t2p->tiff_samplesperpixel);
    if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile) == 0)
    {
        TIFFSetField(output, TIFFTAG_IMAGEWIDTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth);
    }
    else
    {
        TIFFSetField(output, TIFFTAG_IMAGEWIDTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilewidth);
    }
    if (t2p_tile_is_bottom_edge(t2p->tiff_tiles[t2p->pdf_page], tile) == 0)
    {
        TIFFSetField(output, TIFFTAG_IMAGELENGTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength);
        TIFFSetField(output, TIFFTAG_ROWSPERSTRIP,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength);
    }
    else
    {
        TIFFSetField(output, TIFFTAG_IMAGELENGTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilelength);
        TIFFSetField(output, TIFFTAG_ROWSPERSTRIP,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilelength);
    }
    TIFFSetField(output, TIFFTAG_PLANARCONFIG, t2p->tiff_planar);
    TIFFSetField(output, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

    switch (t2p->pdf_compression)
    {
        case T2P_COMPRESS_NONE:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
            break;
#ifdef CCITT_SUPPORT
        case T2P_COMPRESS_G4:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
            break;
#endif
#ifdef JPEG_SUPPORT
        case T2P_COMPRESS_JPEG:
            if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
            {
                /* Keep the chroma resolution of YCbCr input re-encoded
                 * from RGB, which would be subsampled 2x2 by default, where
                 * TIFF and libjpeg allow it. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
            }
            if (t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
            {
                /* YCbCr re-encoded from its samples, which
                 * t2p_ycbcr_raw_reencodable() allows.  Separate-plane
                 * YCbCr also comes here, with a subsampling that libtiff
                 * does not check, so check it again. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
                if (TIFFGetField(input, TIFFTAG_REFERENCEBLACKWHITE,
                                 &xfloatp) != 0)
                {
                    TIFFSetField(output, TIFFTAG_REFERENCEBLACKWHITE, xfloatp);
                }
            }
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
            TIFFSetField(output, TIFFTAG_JPEGTABLESMODE,
                         0); /* JPEGTABLESMODE_NONE */
            if (t2p->pdf_colorspace & (T2P_CS_RGB | T2P_CS_LAB))
            {
                TIFFSetField(output, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
                if (t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RGB);
                }
                else
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RAW);
                }
            }
            if (t2p->pdf_colorspace & T2P_CS_GRAY)
            {
                (void)0;
            }
            if (t2p->pdf_colorspace & T2P_CS_CMYK)
            {
                (void)0;
            }
            if (t2p->pdf_defaultcompressionquality != 0)
            {
                TIFFSetField(output, TIFFTAG_JPEGQUALITY,
                             t2p->pdf_defaultcompressionquality);
            }
            break;
#endif
#ifdef ZIP_SUPPORT
        case T2P_COMPRESS_ZIP:
            TIFFSetField(output, TIFFTAG_COMPRESSION,
                         COMPRESSION_ADOBE_DEFLATE);
            if (t2p->pdf_defaultcompressionquality % 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_PREDICTOR,
                             t2p->pdf_defaultcompressionquality % 100);
            }
            if (t2p->pdf_defaultcompressionquality / 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_ZIPQUALITY,
                             (t2p->pdf_defaultcompressionquality / 100));
            }
            break;
#endif
        default:
            break;
    }

    if (TIFFStripSize(output) > t2p->tiff_datasize)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Size mismatch input %" PRId64 ", output %" PRId64,
                  (int64_t)t2p->tiff_datasize, (int64_t)TIFFStripSize(output));
        _TIFFfree(buffer);
        t2p->t2p_error = T2P_ERR_ERROR;
        return (0);
    }
    t2p_enable(output);
    t2p->outputwritten = 0;
    bufferoffset = TIFFWriteEncodedStrip(output, (tstrip_t)0, buffer,
                                         TIFFStripSize(output));
    if (buffer != NULL)
    {
        _TIFFfree(buffer);
        buffer = NULL;
    }
    if (bufferoffset == -1)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Error writing encoded tile to output PDF %s",
                  TIFFFileName(output));
        t2p->t2p_error = T2P_ERR_ERROR;
        return (0);
    }

    written = t2p->outputwritten;

    return (written);
}

/*
        This functions converts a tilewidth x tilelength buffer of samples into
   an edgetilewidth x tilelength buffer of samples.
*/
static int t2p_tile_collapse_left(tdata_t buffer, tsize_t scanwidth,
                                  uint32_t tilewidth, uint32_t edgetilewidth,
                                  uint32_t tilelength)
{

    uint32_t i;
    tsize_t edgescanwidth = 0;
    uint64_t edgebytes64;
    uint64_t edgebytes_rounded64;

    if (scanwidth <= 0 || tilewidth == 0)
    {
        return 0;
    }
    edgebytes64 = _TIFFMultiply64(NULL, (uint64_t)scanwidth, edgetilewidth,
                                  "edge tile scanline width");
    if (edgebytes64 == 0 && edgetilewidth != 0)
    {
        return 0;
    }
    edgebytes_rounded64 = _TIFFAdd64(NULL, edgebytes64, tilewidth - 1,
                                     "edge tile scanline width");
    if (edgebytes_rounded64 == 0 && (edgebytes64 != 0 || tilewidth != 1))
    {
        return 0;
    }
    edgescanwidth = _TIFFCastUInt64ToSSize(
        NULL, edgebytes_rounded64 / tilewidth, "edge tile scanline width");
    if (edgescanwidth == 0 && edgebytes_rounded64 != 0)
    {
        return 0;
    }
    for (i = 0; i < tilelength; i++)
    {
        tmsize_t dst_offset =
            _TIFFComputeRowOffset(NULL, edgescanwidth, i, "tile row offset");
        tmsize_t src_offset =
            _TIFFComputeRowOffset(NULL, scanwidth, i, "tile row offset");
        if ((dst_offset == 0 && i != 0) || (src_offset == 0 && i != 0))
        {
            return 0;
        }
        /* We use memmove() since there can be overlaps in src and dst buffers
         * for the first items */
        memmove(&(((char *)buffer)[dst_offset]),
                &(((char *)buffer)[src_offset]), (size_t)edgescanwidth);
    }

    return 1;
}
