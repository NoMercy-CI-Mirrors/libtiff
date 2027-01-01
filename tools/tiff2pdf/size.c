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

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

/* This is a helper function. */
uint32_t t2p_cast_ssize_to_uint32(tmsize_t val, const char *module)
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

tsize_t t2p_sample_count_to_rgb_size(uint32_t samplecount, const char *where)
{
    uint64_t size64 = _TIFFMultiply64(NULL, samplecount, 3U, where);
    tmsize_t size;

    if (size64 == 0 && samplecount != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    size = _TIFFCastUInt64ToSSize(NULL, size64, where);
    if (size == 0 && size64 != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    return size;
}

int t2p_check_sample_byte_count(uint32_t samplecount, uint32_t bytes_per_sample,
                                const char *where)
{
    uint64_t size64 =
        _TIFFMultiply64(NULL, samplecount, bytes_per_sample, where);
    tmsize_t size;

    if (size64 == 0 && samplecount != 0 && bytes_per_sample != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    size = _TIFFCastUInt64ToSSize(NULL, size64, where);
    if (size == 0 && size64 != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    return 1;
}

int t2p_transfer_function_sizes(T2P *t2p, uint32_t *entry_count,
                                tmsize_t *stream_size)
{
    uint16_t bps = t2p->tiff_bitspersample;
    uint64_t entry_count64;
    uint64_t stream_size64;

    if (bps >= 32)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow computing transfer function size");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 0;
    }
    entry_count64 = 1ULL << bps;
    stream_size64 = 1ULL << (bps + 1);
    *entry_count =
        _TIFFCastUInt64ToUInt32(NULL, entry_count64, "transfer function size");
    *stream_size =
        _TIFFCastUInt64ToSSize(NULL, stream_size64, "transfer function size");
    if (*entry_count == 0 || *stream_size == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow computing transfer function size");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 0;
    }
    return 1;
}
