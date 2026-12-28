/*
 * Project:  libtiff tools
 * Purpose:  Convert raw byte sequences in TIFF images
 * Author:   Andrey Kiselev, dron@ak4719.spb.edu
 *
 ******************************************************************************
 * Copyright (c) 2002, Andrey Kiselev <dron@ak4719.spb.edu>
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_FCNTL_H
#include <fcntl.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "raw2tiff.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

#ifndef O_BINARY
#define O_BINARY 0
#endif

typedef enum
{
    PIXEL,
    BAND
} InterleavingType;

int main(int argc, char *argv[])
{
    uint32_t width = 0, length = 0, linebytes, bufsize;
    uint32_t nbands = 1;      /* number of bands in input image*/
    _TIFF_off_t hdr_size = 0; /* size of the header to skip */
    TIFFDataType dtype = TIFF_BYTE;
    int16_t depth = 1;                     /* bytes per pixel in input image */
    int swab = 0;                          /* byte swapping flag */
    InterleavingType interleaving = PIXEL; /* interleaving type flag */
    uint32_t rowsperstrip = (uint32_t)-1;
    uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    uint16_t config = PLANARCONFIG_CONTIG;
    uint16_t fillorder = FILLORDER_LSB2MSB;
    int fd;
    char *outfilename = NULL;
    TIFF *out;
    int outremovable;
    uint32_t row, col, band;
    int c;
    int row_ok;
    uint64_t depth64;
    unsigned char *buf = NULL, *buf1 = NULL;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    while ((c = getopt(argc, argv, "c:r:H:w:l:b:d:LMp:si:o:h")) != -1)
    {
        switch (c)
        {
            case 'c': /* compression scheme */
                if (!raw2tiff_processCompressOptions(optarg))
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &rowsperstrip))
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'H': /* size of input image file header */
            {
                int size;
                if (!TIFFToolsParseInt(optarg, NULL, 0, INT_MAX, &size))
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                hdr_size = size;
                break;
            }
            case 'w': /* input image width */
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX, &width))
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'l': /* input image length */
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX, &length))
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'b': /* number of bands in input image */
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX, &nbands))
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'd': /* type of samples in input image */
                if (strncmp(optarg, "byte", 4) == 0)
                {
                    dtype = TIFF_BYTE;
                }
                else if (strncmp(optarg, "short", 5) == 0)
                {
                    dtype = TIFF_SHORT;
                }
                else if (strncmp(optarg, "long", 4) == 0)
                {
                    dtype = TIFF_LONG;
                }
                else if (strncmp(optarg, "sbyte", 5) == 0)
                {
                    dtype = TIFF_SBYTE;
                }
                else if (strncmp(optarg, "sshort", 6) == 0)
                {
                    dtype = TIFF_SSHORT;
                }
                else if (strncmp(optarg, "slong", 5) == 0)
                {
                    dtype = TIFF_SLONG;
                }
                else if (strncmp(optarg, "float", 5) == 0)
                {
                    dtype = TIFF_FLOAT;
                }
                else if (strncmp(optarg, "double", 6) == 0)
                {
                    dtype = TIFF_DOUBLE;
                }
                else
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                depth = (int16_t)TIFFDataWidth(dtype);
                break;
            case 'L': /* input has lsb-to-msb fillorder */
                fillorder = FILLORDER_LSB2MSB;
                break;
            case 'M': /* input has msb-to-lsb fillorder */
                fillorder = FILLORDER_MSB2LSB;
                break;
            case 'p': /* photometric interpretation */
                if (strncmp(optarg, "miniswhite", 10) == 0)
                {
                    photometric = PHOTOMETRIC_MINISWHITE;
                }
                else if (strncmp(optarg, "minisblack", 10) == 0)
                {
                    photometric = PHOTOMETRIC_MINISBLACK;
                }
                else if (strncmp(optarg, "rgb", 3) == 0)
                {
                    photometric = PHOTOMETRIC_RGB;
                }
                else if (strncmp(optarg, "cmyk", 4) == 0)
                {
                    photometric = PHOTOMETRIC_SEPARATED;
                }
                else if (strncmp(optarg, "ycbcr", 5) == 0)
                {
                    photometric = PHOTOMETRIC_YCBCR;
                }
                else if (strncmp(optarg, "cielab", 6) == 0)
                {
                    photometric = PHOTOMETRIC_CIELAB;
                }
                else if (strncmp(optarg, "icclab", 6) == 0)
                {
                    photometric = PHOTOMETRIC_ICCLAB;
                }
                else if (strncmp(optarg, "itulab", 6) == 0)
                {
                    photometric = PHOTOMETRIC_ITULAB;
                }
                else
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 's': /* do we need to swap bytes? */
                swab = 1;
                break;
            case 'i': /* type of interleaving */
                if (strncmp(optarg, "pixel", 4) == 0)
                {
                    interleaving = PIXEL;
                }
                else if (strcmp(optarg, "band") == 0)
                {
                    interleaving = BAND;
                }
                else
                {
                    raw2tiff_usage(EXIT_FAILURE);
                }
                break;
            case 'o':
                outfilename = optarg;
                break;
            case 'h':
                raw2tiff_usage(EXIT_SUCCESS);
            case '?':
                raw2tiff_usage(EXIT_FAILURE);
            default:
                break;
        }
    }

    if (argc - optind < 2)
    {
        raw2tiff_usage(EXIT_FAILURE);
    }

    fd = open(argv[optind], O_RDONLY | O_BINARY, 0);
    if (fd < 0)
    {
        fprintf(stderr, "%s: %s: Cannot open input file.\n", argv[0],
                argv[optind]);
        return (EXIT_FAILURE);
    }

    if (nbands == 0)
    {
        fprintf(stderr, "The number of bands is illegal.\n");
        close(fd);
        return (-1);
    }

    if (raw2tiff_guessSize(fd, dtype, hdr_size, nbands, swab, &width, &length) <
        0)
    {
        close(fd);
        return EXIT_FAILURE;
    }

    /* check for integer overflow in */
    /* hdr_size + (*width) * (*length) * nbands * depth */

    if ((width == 0) || (length == 0))
    {
        fprintf(stderr, "Too large nbands value specified.\n");
        close(fd);
        return (EXIT_FAILURE);
    }

    if (hdr_size < 0)
    {
        fprintf(stderr, "Invalid header size specified.\n");
        close(fd);
        return (EXIT_FAILURE);
    }

    if (depth <= 0)
    {
        fprintf(stderr, "Too large nbands value specified.\n");
        close(fd);
        return (EXIT_FAILURE);
    }
    depth64 = (uint64_t)depth;

    {
        uint64_t image_size64 =
            _TIFFMultiply64(NULL, depth64, nbands, "input image size");
        uint64_t total_size64;
        image_size64 =
            _TIFFMultiply64(NULL, image_size64, length, "input image size");
        image_size64 =
            _TIFFMultiply64(NULL, image_size64, width, "input image size");
        total_size64 = _TIFFAdd64(NULL, (uint64_t)hdr_size, image_size64,
                                  "input image size");
        if (image_size64 == 0 || total_size64 == 0 || total_size64 > UINT_MAX)
        {
            fprintf(stderr, "Too large image size specified.\n");
            close(fd);
            return (EXIT_FAILURE);
        }
    }

    if (outfilename == NULL)
    {
        outfilename = argv[optind + 1];
    }
    out = TIFFToolsOpenOutput(outfilename, "w", NULL, &outremovable);
    if (out == NULL)
    {
        fprintf(stderr, "%s: %s: Cannot open file for output.\n", argv[0],
                outfilename);
        close(fd);
        return (EXIT_FAILURE);
    }
    TIFFSetField(out, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(out, TIFFTAG_IMAGELENGTH, length);
    TIFFSetField(out, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(out, TIFFTAG_SAMPLESPERPIXEL, nbands);
    TIFFSetField(out, TIFFTAG_BITSPERSAMPLE, depth * 8);
    TIFFSetField(out, TIFFTAG_FILLORDER, fillorder);
    TIFFSetField(out, TIFFTAG_PLANARCONFIG, config);
    TIFFSetField(out, TIFFTAG_PHOTOMETRIC, photometric);
    switch (dtype)
    {
        case TIFF_BYTE:
        case TIFF_SHORT:
        case TIFF_LONG:
            TIFFSetField(out, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
            break;
        case TIFF_SBYTE:
        case TIFF_SSHORT:
        case TIFF_SLONG:
            TIFFSetField(out, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT);
            break;
        case TIFF_FLOAT:
        case TIFF_DOUBLE:
            TIFFSetField(out, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP);
            break;
        case TIFF_NOTYPE:
        case TIFF_ASCII:
        case TIFF_RATIONAL:
        case TIFF_UNDEFINED:
        case TIFF_SRATIONAL:
        case TIFF_IFD:
        case TIFF_LONG8:
        case TIFF_SLONG8:
        case TIFF_IFD8:
        default:
            TIFFSetField(out, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_VOID);
            break;
    }
    if (raw2tiff_compression == (uint16_t)-1)
    {
        raw2tiff_compression = COMPRESSION_PACKBITS;
    }
    TIFFSetField(out, TIFFTAG_COMPRESSION, raw2tiff_compression);
    switch (raw2tiff_compression)
    {
        case COMPRESSION_JPEG:
            if (photometric == PHOTOMETRIC_RGB && nbands == 3 &&
                raw2tiff_jpegcolormode == JPEGCOLORMODE_RGB)
            {
                /* Write YCbCr: the codec converts the RGB input. */
                photometric = PHOTOMETRIC_YCBCR;
                TIFFSetField(out, TIFFTAG_PHOTOMETRIC, photometric);
            }
            TIFFSetField(out, TIFFTAG_JPEGQUALITY, raw2tiff_quality);
            TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, raw2tiff_jpegcolormode);
            break;
        case COMPRESSION_LZW:
        case COMPRESSION_ADOBE_DEFLATE:
        case COMPRESSION_DEFLATE:
            if (raw2tiff_predictor != 0)
            {
                TIFFSetField(out, TIFFTAG_PREDICTOR, raw2tiff_predictor);
            }
            break;
        default:
            break;
    }
    /*
     * At this point depth * nbands * length * width has been checked
     * not to exceed UINT_MAX, and length is non-zero. Therefore the
     * per-scanline calculations below cannot overflow uint32_t.
     */
    switch (interleaving)
    {
        case BAND: /* band interleaved data */
        {
            uint64_t linebytes64 =
                _TIFFMultiply64(out, depth64, width, "scanline size");
            linebytes =
                _TIFFCastUInt64ToUInt32(out, linebytes64, "scanline size");
            if (linebytes64 == 0 || linebytes == 0)
            {
                fprintf(stderr, "Too large image size specified.\n");
                goto fail;
            }
            buf = (unsigned char *)_TIFFCheckMalloc(
                out, linebytes, sizeof(unsigned char), "scanline buffer");
            if (buf == NULL)
            {
                goto fail;
            }
            break;
        }
        case PIXEL: /* pixel interleaved data */
        default:
        {
            uint64_t linebytes64 =
                _TIFFMultiply64(out, depth64, width, "scanline size");
            linebytes64 =
                _TIFFMultiply64(out, linebytes64, nbands, "scanline size");
            linebytes =
                _TIFFCastUInt64ToUInt32(out, linebytes64, "scanline size");
            if (linebytes64 == 0 || linebytes == 0)
            {
                fprintf(stderr, "Too large image size specified.\n");
                goto fail;
            }
            break;
        }
    }
    {
        uint64_t bufsize64 =
            _TIFFMultiply64(out, depth64, width, "input buffer size");
        bufsize64 =
            _TIFFMultiply64(out, bufsize64, nbands, "input buffer size");
        bufsize = _TIFFCastUInt64ToUInt32(out, bufsize64, "input buffer size");
        if (bufsize64 == 0 || bufsize == 0)
        {
            fprintf(stderr, "Too large image size specified.\n");
            goto fail;
        }
    }
    buf1 = (unsigned char *)_TIFFCheckMalloc(
        out, bufsize, sizeof(unsigned char), "input buffer");
    if (buf1 == NULL)
    {
        goto fail;
    }

    rowsperstrip = TIFFDefaultStripSize(out, rowsperstrip);
    if (rowsperstrip > length)
    {
        rowsperstrip = length;
    }
    TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, rowsperstrip);

    _TIFF_lseek_f(fd, (_TIFF_off_t)hdr_size,
                  SEEK_SET); /* Skip the file header */
    for (row = 0; row < length; row++)
    {
        row_ok = 1;
        switch (interleaving)
        {
            case BAND: /* band interleaved data */
                for (band = 0; band < nbands; band++)
                {
                    uint64_t band_rows64 =
                        _TIFFMultiply64(out, length, band, "band file offset");
                    uint64_t band_row64 =
                        _TIFFAdd64(out, band_rows64, row, "band file offset");
                    uint64_t data_offset64 = _TIFFMultiply64(
                        out, band_row64, linebytes, "band file offset");
                    uint64_t seek_offset64 =
                        _TIFFAdd64(out, (uint64_t)hdr_size, data_offset64,
                                   "band file offset");
                    if ((band_rows64 == 0 && length != 0 && band != 0) ||
                        (band_row64 == 0 && (band_rows64 != 0 || row != 0)) ||
                        (data_offset64 == 0 &&
                         (band_row64 != 0 && linebytes != 0)) ||
                        (seek_offset64 == 0 &&
                         ((uint64_t)hdr_size != 0 || data_offset64 != 0)))
                    {
                        fprintf(stderr, "Too large image size specified.\n");
                        row_ok = 0;
                        break;
                    }
                    if (_TIFF_lseek_f(fd, (_TIFF_off_t)seek_offset64,
                                      SEEK_SET) == (_TIFF_off_t)-1)
                    {
                        fprintf(stderr,
                                "%s: %s: scanline %" PRIu32 ": seek error.\n",
                                argv[0], argv[optind], row);
                        break;
                    }
                    if (read(fd, buf, linebytes) < 0)
                    {
                        fprintf(stderr,
                                "%s: %s: scanline %" PRIu32 ": Read error.\n",
                                argv[0], argv[optind], row);
                        break;
                    }
                    if (swab) /* Swap bytes if needed */
                    {
                        raw2tiff_swapBytesInScanline(buf, width, dtype);
                    }
                    for (col = 0; col < width; col++)
                    {
                        uint64_t sample_index64 =
                            _TIFFMultiply64(out, col, nbands, "sample offset");
                        uint64_t dst_sample64 = _TIFFAdd64(
                            out, sample_index64, band, "sample offset");
                        uint64_t dst_offset64 = _TIFFMultiply64(
                            out, dst_sample64, depth64, "sample offset");
                        uint64_t src_offset64 =
                            _TIFFMultiply64(out, col, depth64, "sample offset");
                        tmsize_t dst_offset = _TIFFCastUInt64ToSSize(
                            out, dst_offset64, "sample offset");
                        tmsize_t src_offset = _TIFFCastUInt64ToSSize(
                            out, src_offset64, "sample offset");
                        if ((sample_index64 == 0 && col != 0 && nbands != 0) ||
                            (dst_sample64 == 0 &&
                             (sample_index64 != 0 || band != 0)) ||
                            (dst_offset64 == 0 &&
                             (dst_sample64 != 0 && depth64 != 0)) ||
                            (src_offset64 == 0 && col != 0 && depth64 != 0) ||
                            (dst_offset == 0 && dst_offset64 != 0) ||
                            (src_offset == 0 && src_offset64 != 0))
                        {
                            fprintf(stderr,
                                    "Too large image size specified.\n");
                            row_ok = 0;
                            break;
                        }
                        memcpy(buf1 + dst_offset, buf + src_offset,
                               (size_t)depth);
                    }
                    if (!row_ok)
                    {
                        break;
                    }
                }
                break;
            case PIXEL: /* pixel interleaved data */
            default:
                if (read(fd, buf1, bufsize) < 0)
                {
                    fprintf(stderr,
                            "%s: %s: scanline %" PRIu32 ": Read error.\n",
                            argv[0], argv[optind], row);
                    break;
                }
                if (swab) /* Swap bytes if needed */
                {
                    raw2tiff_swapBytesInScanline(buf1, width, dtype);
                }
                break;
        }
        if (!row_ok)
        {
            goto fail;
        }

        if (TIFFWriteScanline(out, buf1, row, 0) < 0)
        {
            fprintf(stderr, "%s: %s: scanline %" PRIu32 ": Write error.\n",
                    argv[0], outfilename, row);
            goto fail;
        }
    }
    /* TIFFClose() would not report that the last writes failed. */
    if (!TIFFFlush(out))
    {
        goto fail;
    }
    _TIFFfree(buf);
    _TIFFfree(buf1);
    TIFFClose(out);
    close(fd);
    return (EXIT_SUCCESS);

fail:
    _TIFFfree(buf);
    _TIFFfree(buf1);
    TIFFClose(out);
    if (outremovable)
    {
        (void)remove(outfilename);
    }
    close(fd);
    return (EXIT_FAILURE);
}
