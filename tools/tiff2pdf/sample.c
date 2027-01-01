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

#include <string.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

tsize_t t2p_sample_planar_separate_to_contig(T2P *t2p, unsigned char *buffer,
                                             unsigned char *samplebuffer,
                                             tsize_t samplebuffersize)
{

    tsize_t stride = 0;
    tsize_t i = 0;
    tsize_t j = 0;

    stride = samplebuffersize / t2p->tiff_samplesperpixel;
    for (i = 0; i < stride; i++)
    {
        for (j = 0; j < t2p->tiff_samplesperpixel; j++)
        {
            buffer[i * t2p->tiff_samplesperpixel + j] =
                samplebuffer[i + j * stride];
        }
    }

    return (samplebuffersize);
}

tsize_t t2p_sample_realize_palette(T2P *t2p, unsigned char *buffer)
{

    uint32_t sample_count = 0;
    uint64_t sample_count64 = 0;
    uint16_t component_count = 0;
    uint32_t palette_offset = 0;
    uint32_t sample_offset = 0;
    uint32_t i = 0;
    uint32_t j = 0;
    size_t data_size;
    sample_count64 = _TIFFMultiply64(NULL, t2p->tiff_width, t2p->tiff_length,
                                     "palette sample count");
    sample_count =
        _TIFFCastUInt64ToUInt32(NULL, sample_count64, "palette sample count");
    if (sample_count64 == 0 || sample_count == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow computing palette sample count");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 1;
    }
    component_count = t2p->tiff_samplesperpixel;
    data_size = TIFFSafeMultiply(size_t, sample_count, component_count);
    if ((data_size == 0U) || (t2p->tiff_datasize < 0) ||
        (data_size > (size_t)t2p->tiff_datasize))
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Error: sample_count * component_count > t2p->tiff_datasize");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 1;
    }

    for (i = sample_count; i > 0; i--)
    {
        uint64_t palette_end;
        uint64_t sample_offset64;
        palette_offset = (uint32_t)(buffer[i - 1] * component_count);
        sample_offset64 = _TIFFMultiply64(NULL, i - 1, component_count,
                                          "palette sample offset");
        sample_offset = _TIFFCastUInt64ToUInt32(NULL, sample_offset64,
                                                "palette sample offset");
        palette_end =
            _TIFFAdd64(NULL, palette_offset, component_count, "palette offset");
        if ((sample_offset64 == 0 && i != 1) ||
            (sample_offset == 0 && sample_offset64 != 0) || palette_end == 0)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Integer overflow computing palette sample offset");
            t2p->t2p_error = T2P_ERR_ERROR;
            return 1;
        }
        if (palette_end > t2p->pdf_palettesize)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Error: palette_offset + component_count > "
                      "t2p->pdf_palettesize");
            return 1;
        }
        for (j = 0; j < component_count; j++)
        {
            buffer[sample_offset + j] = t2p->pdf_palette[palette_offset + j];
        }
    }

    return (0);
}

/*
        This functions converts in place a buffer of ABGR interleaved data
        into RGB interleaved data, discarding A.
*/

tsize_t t2p_sample_abgr_to_rgb(tdata_t data, uint32_t samplecount)
{
    tmsize_t i = 0;
    tmsize_t samplecount_s;
    uint32_t sample = 0;

    if (!t2p_check_sample_byte_count(samplecount, 4, "ABGR input size") ||
        !t2p_check_sample_byte_count(samplecount, 3, "ABGR sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < samplecount_s; i++)
    {
        sample = ((uint32_t *)data)[i];
        ((char *)data)[i * 3] = (char)(sample & 0xff);
        ((char *)data)[i * 3 + 1] = (char)((sample >> 8) & 0xff);
        ((char *)data)[i * 3 + 2] = (char)((sample >> 16) & 0xff);
    }

    return t2p_sample_count_to_rgb_size(samplecount, "ABGR sample size");
}

/*
 * This functions converts in place a buffer of RGBA interleaved data
 * into RGB interleaved data, discarding A.
 */

tsize_t t2p_sample_rgbaa_to_rgb(tdata_t data, uint32_t samplecount)
{
    tmsize_t i;
    tmsize_t samplecount_s;

    /* For the 3 first samples, there is overlap between source and
     * destination, so use memmove().
     * See http://bugzilla.maptools.org/show_bug.cgi?id=2577
     */
    if (!t2p_check_sample_byte_count(samplecount, 4, "RGBAA input size") ||
        !t2p_check_sample_byte_count(samplecount, 3, "RGBAA sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < 3 && i < samplecount_s; i++)
    {
        memmove((uint8_t *)data + i * 3, (uint8_t *)data + i * 4, 3);
    }
    for (; i < samplecount_s; i++)
    {
        memcpy((uint8_t *)data + i * 3, (uint8_t *)data + i * 4, 3);
    }

    return t2p_sample_count_to_rgb_size(samplecount, "RGBAA sample size");
}

/*
 * This functions converts in place a buffer of RGBA interleaved data
 * into RGB interleaved data, adding 255-A to each component sample.
 */

tsize_t t2p_sample_rgba_to_rgb(tdata_t data, uint32_t samplecount)
{
    tmsize_t i = 0;
    tmsize_t samplecount_s;
    uint32_t sample = 0;
    uint8_t alpha = 0;

    if (!t2p_check_sample_byte_count(samplecount, 4, "RGBA input size") ||
        !t2p_check_sample_byte_count(samplecount, 3, "RGBA sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < samplecount_s; i++)
    {
        sample = ((uint32_t *)data)[i];
        alpha = (uint8_t)((255 - ((sample >> 24) & 0xff)));
        ((uint8_t *)data)[i * 3 + 2] =
            (uint8_t)(((sample >> 16) & 0xff) + alpha);
        ((uint8_t *)data)[i * 3 + 1] =
            (uint8_t)(((sample >> 8) & 0xff) + alpha);
        ((uint8_t *)data)[i * 3] = (uint8_t)((sample & 0xff) + alpha);
    }

    return t2p_sample_count_to_rgb_size(samplecount, "RGBA sample size");
}

/*
        This function converts the a and b samples of Lab data from signed
        to unsigned.
*/

tsize_t t2p_sample_lab_signed_to_unsigned(tdata_t buffer, uint32_t samplecount)
{

    tmsize_t i = 0;
    tmsize_t samplecount_s;

    if (!t2p_check_sample_byte_count(samplecount, 3, "Lab sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < samplecount_s; i++)
    {
        if ((((unsigned char *)buffer)[(i * 3) + 1] & 0x80) != 0)
        {
            ((unsigned char *)buffer)[(i * 3) + 1] =
                (unsigned char)(0x80 + ((char *)buffer)[(i * 3) + 1]);
        }
        else
        {
            ((unsigned char *)buffer)[(i * 3) + 1] |= 0x80;
        }
        if ((((unsigned char *)buffer)[(i * 3) + 2] & 0x80) != 0)
        {
            ((unsigned char *)buffer)[(i * 3) + 2] =
                (unsigned char)(0x80 + ((char *)buffer)[(i * 3) + 2]);
        }
        else
        {
            ((unsigned char *)buffer)[(i * 3) + 2] |= 0x80;
        }
    }

    return t2p_sample_count_to_rgb_size(samplecount, "Lab sample size");
}
