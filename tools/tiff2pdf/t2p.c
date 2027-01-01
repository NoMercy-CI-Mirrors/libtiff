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

/*
 * This function allocates and initializes a T2P context struct pointer.
 */

T2P *t2p_init(void)
{
    T2P *t2p = (T2P *)_TIFFmalloc(sizeof(T2P));
    if (t2p == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for t2p_init",
                  sizeof(T2P));
        return ((T2P *)NULL);
    }
    _TIFFmemset(t2p, 0x00, sizeof(T2P));
    t2p->pdf_majorversion = 1;
    t2p->pdf_minorversion = 1;
    t2p->pdf_defaultxres = 300.0f;
    t2p->pdf_defaultyres = 300.0f;
    t2p->pdf_defaultpagewidth = 612.0f;
    t2p->pdf_defaultpagelength = 792.0f;
    t2p->pdf_xrefcount = 3; /* Catalog, Info, Pages */
    t2p->tiff_maxdatasize = DEFAULT_MAX_MALLOC;

    return (t2p);
}

/*
 * This function frees a T2P context struct pointer and any allocated data
 * fields of it.
 */

void t2p_free(T2P *t2p)
{
    unsigned int i = 0;

    if (t2p != NULL)
    {
        if (t2p->pdf_xrefoffsets != NULL)
        {
            _TIFFfree((tdata_t)t2p->pdf_xrefoffsets);
        }
        if (t2p->tiff_pages != NULL)
        {
            _TIFFfree((tdata_t)t2p->tiff_pages);
        }
        for (i = 0; i < t2p->tiff_pagecount; i++)
        {
            if (t2p->tiff_tiles[i].tiles_tiles != NULL)
            {
                _TIFFfree((tdata_t)t2p->tiff_tiles[i].tiles_tiles);
            }
        }
        if (t2p->tiff_tiles != NULL)
        {
            _TIFFfree((tdata_t)t2p->tiff_tiles);
        }
        if (t2p->pdf_palette != NULL)
        {
            _TIFFfree((tdata_t)t2p->pdf_palette);
        }
        _TIFFfree((tdata_t)t2p);
    }
}

/*
        This function validates the values of a T2P context struct pointer
        before calling t2p_write_pdf with it.
*/

void t2p_validate(T2P *t2p)
{
    (void)t2p;

#ifdef JPEG_SUPPORT
    if (t2p->pdf_defaultcompression == T2P_COMPRESS_JPEG)
    {
        if (t2p->pdf_defaultcompressionquality > 100 ||
            t2p->pdf_defaultcompressionquality < 1)
        {
            t2p->pdf_defaultcompressionquality = 0;
        }
    }
#endif
#ifdef ZIP_SUPPORT
    if (t2p->pdf_defaultcompression == T2P_COMPRESS_ZIP)
    {
        uint16_t m = t2p->pdf_defaultcompressionquality % 100;
        if (t2p->pdf_defaultcompressionquality / 100 > 9 || (m > 1 && m < 10) ||
            m > 15)
        {
            t2p->pdf_defaultcompressionquality = 0;
        }
        if (t2p->pdf_defaultcompressionquality % 100 != 0)
        {
            t2p->pdf_defaultcompressionquality =
                (uint16_t)(t2p->pdf_defaultcompressionquality / 100);
            t2p->pdf_defaultcompressionquality =
                (uint16_t)(t2p->pdf_defaultcompressionquality * 100);
            TIFFError(TIFF2PDF_MODULE,
                      "PNG Group predictor differencing not implemented, "
                      "assuming compression quality %" PRIu16,
                      t2p->pdf_defaultcompressionquality);
        }
        t2p->pdf_defaultcompressionquality %= 100;
        if (t2p->pdf_minorversion < 2)
        {
            t2p->pdf_minorversion = 2;
        }
    }
#endif
}
