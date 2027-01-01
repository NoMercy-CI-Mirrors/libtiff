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

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "raw2tiff.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

int raw2tiff_guessSize(int fd, TIFFDataType dtype, _TIFF_off_t hdr_size,
                       uint32_t nbands, int swab, uint32_t *width,
                       uint32_t *length)
{
    const float longt = 40.0f; /* maximum possible height/width ratio */
    char *buf1, *buf2;
    _TIFF_stat_s filestat;
    uint32_t w, h, scanlinesize, imagesize;
    uint32_t depth = (uint32_t)TIFFDataWidth(dtype);
    uint64_t depth64 = (uint64_t)depth;
    double cor_coef = 0, tmp;

    if (_TIFF_fstat_f(fd, &filestat) == -1)
    {
        fprintf(stderr, "Failed to obtain file size.\n");
        return -1;
    }

    if (filestat.st_size < hdr_size)
    {
        fprintf(stderr, "Too large header size specified.\n");
        return -1;
    }

    if (depth == 0)
    {
        fprintf(stderr, "Invalid sample data type.\n");
        return -1;
    }

    if (((filestat.st_size - hdr_size) / nbands / depth) > UINT32_MAX)
    {
        fprintf(stderr, "Too large image size calculated.\n");
        return -1;
    }
    else
    {
        imagesize = (uint32_t)((filestat.st_size - hdr_size) / nbands / depth);
    }

    if (*width != 0 && *length == 0)
    {
        fprintf(stderr, "Image height is not specified.\n");

        *length = imagesize / *width;

        fprintf(stderr, "Height is guessed as %" PRIu32 ".\n", *length);

        return 1;
    }
    else if (*width == 0 && *length != 0)
    {
        fprintf(stderr, "Image width is not specified.\n");

        *width = imagesize / *length;

        fprintf(stderr, "Width is guessed as %" PRIu32 ".\n", *width);

        return 1;
    }
    else if (*width == 0 && *length == 0)
    {
        unsigned int fail = 0;
        fprintf(stderr, "Image width and height are not specified.\n");
        w = (uint32_t)sqrt((double)imagesize / (double)longt);
        if (w == 0)
        {
            fprintf(stderr, "Too small image size.\n");
            return -1;
        }

        for (; w < (uint32_t)sqrt((double)imagesize * (double)longt); w++)
        {
            if (imagesize % w == 0)
            {
                {
                    uint64_t scanlinesize64 =
                        _TIFFMultiply64(NULL, w, depth64, "scanline size");
                    scanlinesize = _TIFFCastUInt64ToUInt32(NULL, scanlinesize64,
                                                           "scanline size");
                    if (scanlinesize64 == 0 || scanlinesize == 0)
                    {
                        fprintf(stderr, "scanline size overflow.\n");
                        fail = 1;
                        break;
                    }
                }
                h = imagesize / w;
                if (h < 2)
                {
                    continue;
                }
                /* reads 2 lines at the middle of the image and calculate their
                 * correlation. it works for h >= 2. (in this case it will
                 * compare line 0 and line 1 */
                buf1 = (char *)_TIFFmalloc(scanlinesize);
                buf2 = (char *)_TIFFmalloc(scanlinesize);
                if (buf1 == NULL || buf2 == NULL)
                {
                    fprintf(stderr, "No space for scanline buffers.\n");
                    _TIFFfree(buf1);
                    _TIFFfree(buf2);
                    return -1;
                }
                do
                {
                    uint64_t seek_row = ((h - 1) / 2);
                    uint64_t data_offset64 = _TIFFMultiply64(
                        NULL, seek_row, scanlinesize, "scanline file offset");
                    uint64_t seek_offset64 =
                        _TIFFAdd64(NULL, (uint64_t)hdr_size, data_offset64,
                                   "scanline file offset");
                    if ((data_offset64 == 0 && seek_row != 0 &&
                         scanlinesize != 0) ||
                        (seek_offset64 == 0 &&
                         ((uint64_t)hdr_size != 0 || data_offset64 != 0)) ||
                        _TIFF_lseek_f(fd, (_TIFF_off_t)seek_offset64,
                                      SEEK_SET) == (_TIFF_off_t)-1)
                    {
                        fprintf(stderr, "seek error.\n");
                        fail = 1;
                        break;
                    }
                    /* read line (h-1)/2 */
                    if (read(fd, buf1, scanlinesize) != (long)scanlinesize)
                    {
                        fprintf(stderr, "read error.\n");
                        fail = 1;
                        break;
                    }
                    /* read line ((h-1)/2)+1 */
                    if (read(fd, buf2, scanlinesize) != (long)scanlinesize)
                    {
                        fprintf(stderr, "read error.\n");
                        fail = 1;
                        break;
                    }
                    if (swab)
                    {
                        raw2tiff_swapBytesInScanline(buf1, w, dtype);
                        raw2tiff_swapBytesInScanline(buf2, w, dtype);
                    }
                    if (0 == memcmp(buf1, buf2, scanlinesize))
                    {
                        *width = w;
                        *length = h;
                    }
                    else
                    {
                        tmp = fabs(raw2tiff_correlation(buf1, buf2, w, dtype));
                        if (tmp > cor_coef)
                        {
                            cor_coef = tmp;
                            *width = w;
                            *length = h;
                        }
                    }
                } while (0);

                _TIFFfree(buf1);
                _TIFFfree(buf2);
            }
        }

        if (fail)
        {
            return -1;
        }

        fprintf(stderr,
                "Width is guessed as %" PRIu32 ", height is guessed as %" PRIu32
                ".\n",
                *width, *length);

        return 1;
    }
    else
    {
        uint64_t needed_size64 =
            _TIFFMultiply64(NULL, *width, *length, "input image size");
        needed_size64 =
            _TIFFMultiply64(NULL, needed_size64, nbands, "input image size");
        needed_size64 =
            _TIFFMultiply64(NULL, needed_size64, depth64, "input image size");
        needed_size64 = _TIFFAdd64(NULL, (uint64_t)hdr_size, needed_size64,
                                   "input image size");
        if (needed_size64 == 0 || (uint64_t)filestat.st_size < needed_size64)
        {
            fprintf(stderr, "Input file too small.\n");
            return -1;
        }
    }

    return 1;
}

/* Calculate correlation coefficient between two numeric vectors */
double raw2tiff_correlation(void *buf1, void *buf2, uint32_t n_elem,
                            TIFFDataType dtype)
{
    double X, Y, M1 = 0.0, M2 = 0.0, D1 = 0.0, D2 = 0.0, K = 0.0;
    uint32_t i;

    switch (dtype)
    {
        case TIFF_BYTE:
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
            for (i = 0; i < n_elem; i++)
            {
                X = ((unsigned char *)buf1)[i];
                Y = ((unsigned char *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_SBYTE:
            for (i = 0; i < n_elem; i++)
            {
                X = ((signed char *)buf1)[i];
                Y = ((signed char *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_SHORT:
            for (i = 0; i < n_elem; i++)
            {
                X = ((uint16_t *)buf1)[i];
                Y = ((uint16_t *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_SSHORT:
            for (i = 0; i < n_elem; i++)
            {
                X = ((int16_t *)buf1)[i];
                Y = ((int16_t *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_LONG:
            for (i = 0; i < n_elem; i++)
            {
                X = ((uint32_t *)buf1)[i];
                Y = ((uint32_t *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_SLONG:
            for (i = 0; i < n_elem; i++)
            {
                X = ((int32_t *)buf1)[i];
                Y = ((int32_t *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_FLOAT:
            for (i = 0; i < n_elem; i++)
            {
                X = (double)((float *)buf1)[i];
                Y = (double)((float *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
        case TIFF_DOUBLE:
            for (i = 0; i < n_elem; i++)
            {
                X = ((double *)buf1)[i];
                Y = ((double *)buf2)[i];
                M1 += X;
                M2 += Y;
                D1 += X * X;
                D2 += Y * Y;
                K += X * Y;
            }
            break;
    }

    M1 /= n_elem;
    M2 /= n_elem;
    D1 -= M1 * M1 * n_elem;
    D2 -= M2 * M2 * n_elem;
    if (TIFF_DOUBLE_EQ(D1 * D2, 0.0))
    {
        return 0.0; /* avoid divide by zero */
    }
    K = (K - M1 * M2 * n_elem) / sqrt(D1 * D2);

    return K;
}
