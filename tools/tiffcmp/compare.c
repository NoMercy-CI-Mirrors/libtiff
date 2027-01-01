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

#include "tif_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiffcmp.h"
#include "tiffio.h"
#include "tiffiop.h"

int tiffcmp_comparefailed; /* the files could not be compared */

#define checkEOF(tif, row, sample)                                             \
    do                                                                         \
    {                                                                          \
        tiffcmp_leof(TIFFFileName(tif), row, sample);                          \
        goto bad1;                                                             \
    } while (0)

int tiffcmp_tiffcmp(TIFF *tif1, TIFF *tif2)
{
    uint16_t config1, config2;
    tsize_t size1, size2;
    uint32_t row;
    tsample_t s;
    unsigned char *buf1, *buf2;

    if (!tiffcmp_CheckShortTag(tif1, tif2, TIFFTAG_BITSPERSAMPLE,
                               "BitsPerSample"))
    {
        return (0);
    }
    if (!tiffcmp_CheckShortTag(tif1, tif2, TIFFTAG_SAMPLESPERPIXEL,
                               "SamplesPerPixel"))
    {
        return (0);
    }
    if (!tiffcmp_CheckLongTag(tif1, tif2, TIFFTAG_IMAGEWIDTH, "ImageWidth"))
    {
        return (0);
    }
    if (!tiffcmp_cmptags(tif1, tif2))
    {
        return (1);
    }
    (void)TIFFGetField(tif1, TIFFTAG_BITSPERSAMPLE, &tiffcmp_bitspersample);
    (void)TIFFGetField(tif1, TIFFTAG_SAMPLESPERPIXEL, &tiffcmp_samplesperpixel);
    (void)TIFFGetField(tif1, TIFFTAG_SAMPLEFORMAT, &tiffcmp_sampleformat);
    (void)TIFFGetField(tif1, TIFFTAG_IMAGEWIDTH, &tiffcmp_imagewidth);
    (void)TIFFGetField(tif1, TIFFTAG_IMAGELENGTH, &tiffcmp_imagelength);
    (void)TIFFGetField(tif1, TIFFTAG_PLANARCONFIG, &config1);
    (void)TIFFGetField(tif2, TIFFTAG_PLANARCONFIG, &config2);
    buf1 = (unsigned char *)_TIFFmalloc(size1 = TIFFScanlineSize(tif1));
    buf2 = (unsigned char *)_TIFFmalloc(size2 = TIFFScanlineSize(tif2));
    if (buf1 == NULL || buf2 == NULL)
    {
        fprintf(stderr, "No space for scanline buffers\n");
        exit(2);
    }
    if (config1 != config2)
    {
        if (tiffcmp_bitspersample != 8 && tiffcmp_samplesperpixel > 1)
        {
            fprintf(stderr, "Can't handle different planar configuration w/ "
                            "different bits/sample\n");
            goto bad;
        }

        /* buffer size validation */
        tsize_t contig_size, separate_size;

        if (config1 == PLANARCONFIG_CONTIG)
        {
            contig_size = size1;
            separate_size = size2;
        }
        else
        {
            contig_size = size2;
            separate_size = size1;
        }

        {
            tmsize_t contig_min = _TIFFMultiplySSize(
                tif1, tiffcmp_imagewidth, tiffcmp_samplesperpixel,
                "mixed planar scanline size");
            if (contig_min == 0 && tiffcmp_imagewidth != 0 &&
                tiffcmp_samplesperpixel != 0)
            {
                goto bad;
            }
            if (contig_size < contig_min ||
                separate_size < (tsize_t)tiffcmp_imagewidth)
            {
                fprintf(stderr, "Inconsistent scanline size for mixed planar "
                                "configuration\n");
                goto bad;
            }
        }
    }
    if (config1 == config2 && size1 != size2)
    {
        /* Files with the same planar configuration but different scanline
         * sizes differ in layout (for example YCbCr subsampling). Comparing
         * a scanline of one file against a buffer sized for the other reads
         * past the end of that buffer, so the comparison is refused. */
        fprintf(stderr, "Inconsistent scanline size for files with the same "
                        "planar configuration\n");
        goto bad;
    }
#define pack(a, b) (((a) << 8) | (b))
    switch (pack(config1, config2))
    {
        case pack(PLANARCONFIG_SEPARATE, PLANARCONFIG_CONTIG):
            for (row = 0; row < tiffcmp_imagelength; row++)
            {
                if (TIFFReadScanline(tif2, buf2, row, 0) < 0)
                {
                    checkEOF(tif2, row, -1);
                }
                for (s = 0; s < tiffcmp_samplesperpixel; s++)
                {
                    if (TIFFReadScanline(tif1, buf1, row, s) < 0)
                    {
                        checkEOF(tif1, row, s);
                    }
                    if (tiffcmp_SeparateCompare(1, s, row, buf2, buf1) < 0)
                    {
                        goto bad;
                    }
                }
            }
            break;
        case pack(PLANARCONFIG_CONTIG, PLANARCONFIG_SEPARATE):
            for (row = 0; row < tiffcmp_imagelength; row++)
            {
                if (TIFFReadScanline(tif1, buf1, row, 0) < 0)
                {
                    checkEOF(tif1, row, -1);
                }
                for (s = 0; s < tiffcmp_samplesperpixel; s++)
                {
                    if (TIFFReadScanline(tif2, buf2, row, s) < 0)
                    {
                        checkEOF(tif2, row, s);
                    }
                    if (tiffcmp_SeparateCompare(0, s, row, buf1, buf2) < 0)
                    {
                        goto bad;
                    }
                }
            }
            break;
        case pack(PLANARCONFIG_SEPARATE, PLANARCONFIG_SEPARATE):
            for (s = 0; s < tiffcmp_samplesperpixel; s++)
            {
                for (row = 0; row < tiffcmp_imagelength; row++)
                {
                    if (TIFFReadScanline(tif1, buf1, row, s) < 0)
                    {
                        checkEOF(tif1, row, s);
                    }
                    if (TIFFReadScanline(tif2, buf2, row, s) < 0)
                    {
                        checkEOF(tif2, row, s);
                    }
                    if (tiffcmp_ContigCompare(s, row, buf1, buf2, size1) < 0)
                    {
                        goto bad;
                    }
                }
            }
            break;
        case pack(PLANARCONFIG_CONTIG, PLANARCONFIG_CONTIG):
            for (row = 0; row < tiffcmp_imagelength; row++)
            {
                if (TIFFReadScanline(tif1, buf1, row, 0) < 0)
                {
                    checkEOF(tif1, row, -1);
                }
                if (TIFFReadScanline(tif2, buf2, row, 0) < 0)
                {
                    checkEOF(tif2, row, -1);
                }
                if (tiffcmp_ContigCompare(-1, row, buf1, buf2, size1) < 0)
                {
                    goto bad;
                }
            }
            break;
        default:
            break;
    }
    if (buf1)
    {
        _TIFFfree(buf1);
    }
    if (buf2)
    {
        _TIFFfree(buf2);
    }
    return (1);
bad:
    tiffcmp_comparefailed = 1;
bad1:
    if (buf1)
    {
        _TIFFfree(buf1);
    }
    if (buf2)
    {
        _TIFFfree(buf2);
    }
    return (0);
}

/* True for the bit depths and sample formats that tiffcmp_ContigCompare
 * compares. */
int tiffcmp_ContigSupported(void)
{
    switch (tiffcmp_bitspersample)
    {
        case 1:
        case 2:
        case 4:
        case 8:
        case 16:
            return 1;
        case 32:
            return tiffcmp_sampleformat == SAMPLEFORMAT_UINT ||
                   tiffcmp_sampleformat == SAMPLEFORMAT_INT ||
                   tiffcmp_sampleformat == SAMPLEFORMAT_IEEEFP;
        default:
            return 0;
    }
}

int tiffcmp_ContigCompare(int sample, uint32_t row, unsigned char *p1,
                          unsigned char *p2, tsize_t size)
{
    uint32_t pix;
    int samples_to_test;

    if (memcmp(p1, p2, (size_t)size) == 0)
    {
        return 0;
    }

    samples_to_test = (sample == -1) ? tiffcmp_samplesperpixel : 1;

    if (tiffcmp_ContigSupported())
    {
        uint64_t total_bits = (uint64_t)tiffcmp_imagewidth *
                              (uint64_t)samples_to_test * tiffcmp_bitspersample;
        uint64_t needed = (total_bits + 7) / 8;
        if (needed > (uint64_t)size)
        {
            /* The scanline holds fewer bytes than its samples, as packed YCbCr
             * with chroma subsampling does. Its samples are not read, so no
             * byte past the scanline is touched. */
            printf("Scanline %" PRIu32 ": differs, samples not compared "
                   "(%" PRIu64 " bytes, %" PRIu64 " needed)\n",
                   row, (uint64_t)size, needed);
            tiffcmp_NoteDataDifference();
            return 0;
        }
    }

    switch (tiffcmp_bitspersample)
    {
        case 1:
        case 2:
        case 4:
        case 8:
        {
            unsigned char *pix1 = p1, *pix2 = p2;
            unsigned bits = 0;

            for (pix = 0; pix < tiffcmp_imagewidth; pix++)
            {
                int s;

                for (s = 0; s < samples_to_test; s++)
                {
                    if (*pix1 != *pix2)
                    {
                        if (sample == -1)
                        {
                            tiffcmp_PrintIntDiff(row, s, pix, *pix1, *pix2);
                        }
                        else
                        {
                            tiffcmp_PrintIntDiff(row, sample, pix, *pix1,
                                                 *pix2);
                        }
                    }

                    bits += tiffcmp_bitspersample;
                    pix1 += (bits / 8);
                    pix2 += (bits / 8);
                    bits &= 7;
                }
            }
            break;
        }
        case 16:
        {
            /* p1 and p2 are the allocated scanline buffers. */
            uint16_t *pix1 = TIFF_ALIGNED_CAST(uint16_t *, p1);
            uint16_t *pix2 = TIFF_ALIGNED_CAST(uint16_t *, p2);

            for (pix = 0; pix < tiffcmp_imagewidth; pix++)
            {
                int s;

                for (s = 0; s < samples_to_test; s++)
                {
                    if (*pix1 != *pix2)
                    {
                        tiffcmp_PrintIntDiff(row, sample, pix, *pix1, *pix2);
                    }

                    pix1++;
                    pix2++;
                }
            }
            break;
        }
        case 32:
            if (tiffcmp_sampleformat == SAMPLEFORMAT_UINT ||
                tiffcmp_sampleformat == SAMPLEFORMAT_INT)
            {
                /* p1 and p2 are the allocated scanline buffers. */
                uint32_t *pix1 = TIFF_ALIGNED_CAST(uint32_t *, p1);
                uint32_t *pix2 = TIFF_ALIGNED_CAST(uint32_t *, p2);

                for (pix = 0; pix < tiffcmp_imagewidth; pix++)
                {
                    int s;

                    for (s = 0; s < samples_to_test; s++)
                    {
                        if (*pix1 != *pix2)
                        {
                            tiffcmp_PrintIntDiff(row, sample, pix, *pix1,
                                                 *pix2);
                        }

                        pix1++;
                        pix2++;
                    }
                }
            }
            else if (tiffcmp_sampleformat == SAMPLEFORMAT_IEEEFP)
            {
                /* Compare the bit patterns, so that identical NaNs are
                 * equal and +0 and -0 differ, as the stored data do. */
                const uint32_t *pix1 =
                    TIFF_ALIGNED_CONST_CAST(const uint32_t *, p1);
                const uint32_t *pix2 =
                    TIFF_ALIGNED_CONST_CAST(const uint32_t *, p2);

                for (pix = 0; pix < tiffcmp_imagewidth; pix++)
                {
                    int s;

                    for (s = 0; s < samples_to_test; s++)
                    {
                        if (*pix1 != *pix2)
                        {
                            float f1, f2;
                            memcpy(&f1, pix1, sizeof(f1));
                            memcpy(&f2, pix2, sizeof(f2));
                            tiffcmp_PrintFloatDiff(row, sample, pix, (double)f1,
                                                   (double)f2);
                        }

                        pix1++;
                        pix2++;
                    }
                }
            }
            else
            {
                fprintf(stderr, "Sample format %" PRIu16 " is not supported.\n",
                        tiffcmp_sampleformat);
                return -1;
            }
            break;
        default:
            fprintf(stderr, "Bit depth %" PRIu16 " is not supported.\n",
                    tiffcmp_bitspersample);
            return -1;
    }

    return 0;
}

int tiffcmp_SeparateCompare(int reversed, int sample, uint32_t row,
                            unsigned char *cp1, unsigned char *p2)
{
    uint32_t npixels = tiffcmp_imagewidth;
    int pixel;

    cp1 += sample;
    for (pixel = 0; npixels > 0;
         npixels--, pixel++, cp1 += tiffcmp_samplesperpixel, p2++)
    {
        if (*cp1 != *p2)
        {
            printf("Scanline %" PRIu32 ", pixel %d, sample %d: ", row, pixel,
                   sample);
            if (reversed)
            {
                printf("%02x %02x\n", *p2, *cp1);
            }
            else
            {
                printf("%02x %02x\n", *cp1, *p2);
            }
            tiffcmp_NoteDataDifference();
        }
    }

    return 0;
}

void tiffcmp_leof(const char *name, uint32_t row, int s)
{
    /* A file that ends early differs from the other. */
    tiffcmp_differences = 1;
    printf("%s: EOF at scanline %" PRIu32, name, row);
    if (s >= 0)
    {
        printf(", sample %d", s);
    }
    printf("\n");
}
