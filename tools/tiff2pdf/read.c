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

#include <stdlib.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

static int t2p_cmp_t2p_page(const void *, const void *);
#ifdef JPEG_SUPPORT
static int t2p_ycbcr_raw_reencodable(T2P *, TIFF *);
#endif

#ifdef JPEG_SUPPORT
static uint64_t checkAdd64(uint64_t summand1, uint64_t summand2, T2P *t2p)
{
    uint64_t bytes =
        _TIFFAdd64(NULL, summand1, summand2, "tiff2pdf size computation");

    if (bytes == 0 && (summand1 != 0 || summand2 != 0))
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    return bytes;
}
#endif /* JPEG_SUPPORT */

static uint64_t checkMultiply64(uint64_t first, uint64_t second, T2P *t2p)
{
    uint64_t bytes =
        _TIFFMultiply64(NULL, first, second, "tiff2pdf size computation");

    if (bytes == 0 && first != 0 && second != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    return bytes;
}

/*
        This function scans the input TIFF file for pages.  It attempts
        to determine which IFD's of the TIFF file contain image document
        pages.  For each, it gathers some information that has to do
        with the output of the PDF document as a whole.
*/

void t2p_read_tiff_init(T2P *t2p, TIFF *input)
{

    tdir_t directorycount = 0;
    tdir_t i = 0;
    uint16_t pagen = 0;
    uint16_t paged = 0;
    uint16_t xuint16 = 0;
    uint16_t tiff_transferfunctioncount = 0;
    uint16_t *tiff_transferfunction[3];

    directorycount = TIFFNumberOfDirectories(input);
    if (directorycount > TIFF_DIR_MAX)
    {
        TIFFError(TIFF2PDF_MODULE, "TIFF contains too many directories, %s",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    t2p->tiff_pages = (T2P_PAGE *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_PAGE)));
    if (t2p->tiff_pages == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for tiff_pages array, %s",
                  sizeof(T2P_PAGE) * directorycount, TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    _TIFFmemset(t2p->tiff_pages, 0x00,
                TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_PAGE)));
    t2p->tiff_tiles = (T2P_TILES *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_TILES)));
    if (t2p->tiff_tiles == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for tiff_tiles array, %s",
                  sizeof(T2P_TILES) * directorycount, TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    _TIFFmemset(t2p->tiff_tiles, 0x00,
                TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_TILES)));
    for (i = 0; i < directorycount; i++)
    {
        uint32_t subfiletype = 0;

        if (!TIFFSetDirectory(input, i))
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't set directory %u of input file %s", i,
                      TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
        if (TIFFGetField(input, TIFFTAG_PAGENUMBER, &pagen, &paged))
        {
            if ((pagen > paged) && (paged != 0))
            {
                t2p->tiff_pages[t2p->tiff_pagecount].page_number = paged;
            }
            else
            {
                t2p->tiff_pages[t2p->tiff_pagecount].page_number = pagen;
            }
            goto ispage2;
        }
        if (TIFFGetField(input, TIFFTAG_SUBFILETYPE, &subfiletype))
        {
            if (((subfiletype & FILETYPE_PAGE) != 0) || (subfiletype == 0))
            {
                goto ispage;
            }
            else
            {
                goto isnotpage;
            }
        }
        if (TIFFGetField(input, TIFFTAG_OSUBFILETYPE, &subfiletype))
        {
            if ((subfiletype == OFILETYPE_IMAGE) ||
                (subfiletype == OFILETYPE_PAGE) || (subfiletype == 0))
            {
                goto ispage;
            }
            else
            {
                goto isnotpage;
            }
        }
    ispage:
        t2p->tiff_pages[t2p->tiff_pagecount].page_number = t2p->tiff_pagecount;
    ispage2:
        t2p->tiff_pages[t2p->tiff_pagecount].page_directory = i;
        if (TIFFIsTiled(input))
        {
            t2p->tiff_pages[t2p->tiff_pagecount].page_tilecount =
                TIFFNumberOfTiles(input);
        }
        t2p->tiff_pagecount++;
    isnotpage:
        (void)0;
    }

    qsort((void *)t2p->tiff_pages, t2p->tiff_pagecount, sizeof(T2P_PAGE),
          t2p_cmp_t2p_page);

    for (i = 0; i < t2p->tiff_pagecount; i++)
    {
        t2p->pdf_xrefcount += 5;
        TIFFSetDirectory(input, t2p->tiff_pages[i].page_directory);
        if ((TIFFGetField(input, TIFFTAG_PHOTOMETRIC, &xuint16) &&
             (xuint16 == PHOTOMETRIC_PALETTE)) ||
            TIFFGetField(input, TIFFTAG_INDEXED, &xuint16))
        {
            t2p->tiff_pages[i].page_extra++;
            t2p->pdf_xrefcount++;
        }
#ifdef ZIP_SUPPORT
        if (TIFFGetField(input, TIFFTAG_COMPRESSION, &xuint16))
        {
            if ((xuint16 == COMPRESSION_DEFLATE ||
                 xuint16 == COMPRESSION_ADOBE_DEFLATE) &&
                ((t2p->tiff_pages[i].page_tilecount != 0) ||
                 TIFFNumberOfStrips(input) == 1) &&
                (t2p->pdf_nopassthrough == 0) && t2p->pdf_minorversion < 2)
            {
                t2p->pdf_minorversion = 2;
            }
        }
#endif
        if (TIFFGetField(
                input, TIFFTAG_TRANSFERFUNCTION, &(tiff_transferfunction[0]),
                &(tiff_transferfunction[1]), &(tiff_transferfunction[2])))
        {

            if ((tiff_transferfunction[1] != (uint16_t *)NULL) &&
                (tiff_transferfunction[2] != (uint16_t *)NULL))
            {
                tiff_transferfunctioncount = 3;
            }
            else
            {
                tiff_transferfunctioncount = 1;
            }
        }
        else
        {
            tiff_transferfunctioncount = 0;
        }

        if (i > 0 &&
            tiff_transferfunctioncount != t2p->tiff_transferfunctioncount)
        {
            TIFFError(TIFF2PDF_MODULE, "Different transfer function on page %u",
                      i);
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }

        t2p->tiff_transferfunctioncount = tiff_transferfunctioncount;
        t2p->tiff_transferfunction[0] = tiff_transferfunction[0];
        t2p->tiff_transferfunction[1] = tiff_transferfunction[1];
        t2p->tiff_transferfunction[2] = tiff_transferfunction[2];
        if (tiff_transferfunctioncount == 3)
        {
            t2p->tiff_pages[i].page_extra += 4;
            t2p->pdf_xrefcount += 4;
            if (t2p->pdf_minorversion < 2)
            {
                t2p->pdf_minorversion = 2;
            }
        }
        else if (tiff_transferfunctioncount == 1)
        {
            t2p->tiff_pages[i].page_extra += 2;
            t2p->pdf_xrefcount += 2;
            if (t2p->pdf_minorversion < 2)
            {
                t2p->pdf_minorversion = 2;
            }
        }

        if (TIFFGetField(input, TIFFTAG_ICCPROFILE,
                         &(t2p->tiff_iccprofilelength),
                         &(t2p->tiff_iccprofile)) != 0)
        {
            t2p->tiff_pages[i].page_extra++;
            t2p->pdf_xrefcount++;
            if (t2p->pdf_minorversion < 3)
            {
                t2p->pdf_minorversion = 3;
            }
        }
        t2p->tiff_tiles[i].tiles_tilecount = t2p->tiff_pages[i].page_tilecount;
        if ((TIFFGetField(input, TIFFTAG_PLANARCONFIG, &xuint16) != 0) &&
            (xuint16 == PLANARCONFIG_SEPARATE))
        {
            if (!TIFFGetField(input, TIFFTAG_SAMPLESPERPIXEL, &xuint16))
            {
                TIFFError(TIFF2PDF_MODULE, "Missing SamplesPerPixel, %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if ((t2p->tiff_tiles[i].tiles_tilecount % xuint16) != 0)
            {
                TIFFError(TIFF2PDF_MODULE, "Invalid tile count, %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->tiff_tiles[i].tiles_tilecount /= xuint16;
        }
        if (t2p->tiff_tiles[i].tiles_tilecount > 0)
        {
            t2p->pdf_xrefcount += (t2p->tiff_tiles[i].tiles_tilecount - 1) * 2;
            TIFFGetField(input, TIFFTAG_TILEWIDTH,
                         &(t2p->tiff_tiles[i].tiles_tilewidth));
            if (t2p->tiff_tiles[i].tiles_tilewidth < 1)
            {
                TIFFError(TIFF2PDF_MODULE, "Invalid tile width (%u), %s",
                          t2p->tiff_tiles[i].tiles_tilewidth,
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            TIFFGetField(input, TIFFTAG_TILELENGTH,
                         &(t2p->tiff_tiles[i].tiles_tilelength));
            if (t2p->tiff_tiles[i].tiles_tilelength < 1)
            {
                TIFFError(TIFF2PDF_MODULE, "Invalid tile length (%u), %s",
                          t2p->tiff_tiles[i].tiles_tilelength,
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->tiff_tiles[i].tiles_tiles = (T2P_TILE *)_TIFFmalloc(
                TIFFSafeMultiply(tmsize_t, t2p->tiff_tiles[i].tiles_tilecount,
                                 sizeof(T2P_TILE)));
            if (t2p->tiff_tiles[i].tiles_tiles == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SIZE_FORMAT
                          " bytes of memory for t2p_read_tiff_init, %s",
                          sizeof(T2P_TILE) * t2p->tiff_tiles[i].tiles_tilecount,
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            _TIFFmemset(t2p->tiff_tiles[i].tiles_tiles, 0,
                        TIFFSafeMultiply(tmsize_t,
                                         t2p->tiff_tiles[i].tiles_tilecount,
                                         sizeof(T2P_TILE)));
        }
    }
}

/*
 * This function is used by qsort to sort a T2P_PAGE* array of page structures
 * by page number. If the page numbers are the same, we fall back to comparing
 * directory numbers to preserve the order of the input file.
 */

static int t2p_cmp_t2p_page(const void *e1, const void *e2)
{

    int d;
    d = (int32_t)(((const T2P_PAGE *)e1)->page_number) -
        (int32_t)(((const T2P_PAGE *)e2)->page_number);
    if (d == 0)
    {
        d = (int32_t)(((const T2P_PAGE *)e1)->page_directory) -
            (int32_t)(((const T2P_PAGE *)e2)->page_directory);
    }
    return d;
}

#ifdef JPEG_SUPPORT
/*
 * This function tells whether @hor and @ver are YCbCrSubsampling values
 * that the JPEG output can keep: each 1, 2 or 4, as TIFF allows, and at
 * most 10 blocks per MCU, as libjpeg allows in one interleaved scan (so
 * not 4x4).  The factors are checked before they are multiplied, so the
 * product cannot overflow.  Returns 1 if so, else 0.
 */
int t2p_jpeg_subsampling_ok(uint16_t hor, uint16_t ver)
{
    if ((hor != 1 && hor != 2 && hor != 4) ||
        (ver != 1 && ver != 2 && ver != 4))
    {
        return 0;
    }
    return hor * ver + 2 <= 10;
}

/*
 * This function tells whether -j can re-encode the contiguous YCbCr image
 * @input from its raw samples, which libjpeg takes as they are in
 * JPEGCOLORMODE_RAW, with the same result as re-encoding its RGB
 * conversion.  That needs all of:
 *
 * - not OJPEG, which is always decoded to RGB (#1146);
 * - 8 bits and 3 samples per pixel, as libjpeg takes them;
 * - a subsampling libjpeg can encode in one interleaved scan, at most 10
 *   blocks per MCU (so not 4x4);
 * - the JFIF YCbCrCoefficients and full-range ReferenceBlackWhite, which
 *   DCTDecode assumes: other values must be applied by the RGB conversion;
 * - strips that hold whole rows of blocks, as Technical Note #2 requires,
 *   so that they can be joined.
 *
 * Partial right-edge tiles need nothing more: t2p_readwrite_pdf_image_tile()
 * crops their packed samples by whole subsampling blocks.
 *
 * The raw path keeps the chroma exactly, where the RGB conversion clips
 * colours outside the RGB gamut before libjpeg subsamples them again.
 * Returns 1 if so, else 0.
 */
static int t2p_ycbcr_raw_reencodable(T2P *t2p, TIFF *input)
{
    static const float jfif_coefficients[3] = {0.299F, 0.587F, 0.114F};
    static const float jfif_refblackwhite[6] = {0.0F,   255.0F, 128.0F,
                                                255.0F, 128.0F, 255.0F};
    uint16_t hor = 0;
    uint16_t ver = 0;
    float *coefficients = NULL;
    float *refblackwhite = NULL;
    int i;

    if (t2p->tiff_compression == COMPRESSION_OJPEG ||
        t2p->tiff_bitspersample != 8 || t2p->tiff_samplesperpixel != 3)
    {
        return 0;
    }
    TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver);
    if (!t2p_jpeg_subsampling_ok(hor, ver))
    {
        return 0;
    }
    if (!TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRCOEFFICIENTS,
                               &coefficients) ||
        !TIFFGetFieldDefaulted(input, TIFFTAG_REFERENCEBLACKWHITE,
                               &refblackwhite))
    {
        return 0;
    }
    for (i = 0; i < 3; i++)
    {
        const float d = coefficients[i] - jfif_coefficients[i];
        if (d > 0.0005F || d < -0.0005F)
        {
            return 0;
        }
    }
    for (i = 0; i < 6; i++)
    {
        const float d = refblackwhite[i] - jfif_refblackwhite[i];
        if (d > 0.5F || d < -0.5F)
        {
            return 0;
        }
    }
    if (!TIFFIsTiled(input))
    {
        uint32_t rowsperstrip = 0;
        TIFFGetFieldDefaulted(input, TIFFTAG_ROWSPERSTRIP, &rowsperstrip);
        if (rowsperstrip < t2p->tiff_length && rowsperstrip % ver != 0)
        {
            return 0;
        }
    }
    return 1;
}
#endif

/*
        This function sets the input directory to the directory of a given
        page and determines information about the image.  It checks
        the image characteristics to determine if it is possible to convert
        the image data into a page of PDF output, setting values of the T2P
        struct for this page.  It determines what color space is used in
        the output PDF to represent the image.

        It determines if the image can be converted as raw data without
        requiring transcoding of the image data.
*/

void t2p_read_tiff_data(T2P *t2p, TIFF *input)
{

    int i = 0;
    uint16_t *r = NULL;
    uint16_t *g = NULL;
    uint16_t *b = NULL;
    uint16_t *a = NULL;
    uint16_t xuint16;
    uint16_t *xuint16p;
    float *xfloatp;
    int palette_16bit = 0;
    int palette_shift = 8;

    t2p->pdf_transcode = T2P_TRANSCODE_ENCODE;
    t2p->pdf_sample = T2P_SAMPLE_NOTHING;
    t2p->pdf_switchdecode = t2p->pdf_colorspace_invert;

    TIFFSetDirectory(input, t2p->tiff_pages[t2p->pdf_page].page_directory);

    TIFFGetField(input, TIFFTAG_IMAGEWIDTH, &(t2p->tiff_width));
    if (t2p->tiff_width == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for %s with zero width",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    TIFFGetField(input, TIFFTAG_IMAGELENGTH, &(t2p->tiff_length));
    if (t2p->tiff_length == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for %s with zero length",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    if (TIFFGetField(input, TIFFTAG_COMPRESSION, &(t2p->tiff_compression)) == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for %s with no compression tag",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    if (TIFFIsCODECConfigured(t2p->tiff_compression) == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "No support for %s with compression type %" PRIu16
                  ":  not configured",
                  TIFFFileName(input), t2p->tiff_compression);
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_BITSPERSAMPLE,
                          &(t2p->tiff_bitspersample));
    switch (t2p->tiff_bitspersample)
    {
        case 1:
        case 2:
        case 4:
        case 8:
            break;
        case 0:
            TIFFWarning(TIFF2PDF_MODULE,
                        "Image %s has 0 bits per sample, assuming 1",
                        TIFFFileName(input));
            t2p->tiff_bitspersample = 1;
            break;
        default:
            TIFFError(TIFF2PDF_MODULE,
                      "No support for %s with %" PRIu16 " bits per sample",
                      TIFFFileName(input), t2p->tiff_bitspersample);
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_SAMPLESPERPIXEL,
                          &(t2p->tiff_samplesperpixel));
    if (t2p->tiff_samplesperpixel > 4)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "No support for %s with %" PRIu16 " samples per pixel",
                  TIFFFileName(input), t2p->tiff_samplesperpixel);
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    if (t2p->tiff_samplesperpixel == 0)
    {
        TIFFWarning(TIFF2PDF_MODULE,
                    "Image %s has 0 samples per pixel, assuming 1",
                    TIFFFileName(input));
        t2p->tiff_samplesperpixel = 1;
    }

    if (TIFFGetField(input, TIFFTAG_SAMPLEFORMAT, &xuint16) != 0)
    {
        switch (xuint16)
        {
            case 0:
            case 1:
            case 4:
                break;
            default:
                TIFFError(TIFF2PDF_MODULE,
                          "No support for %s with sample format %" PRIu16,
                          TIFFFileName(input), xuint16);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
        }
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_FILLORDER, &(t2p->tiff_fillorder));

    if (TIFFGetField(input, TIFFTAG_PHOTOMETRIC, &(t2p->tiff_photometric)) == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "No support for %s with no photometric interpretation tag",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    switch (t2p->tiff_photometric)
    {
        case PHOTOMETRIC_MINISWHITE:
        case PHOTOMETRIC_MINISBLACK:
            if (t2p->tiff_bitspersample == 1)
            {
                t2p->pdf_colorspace = T2P_CS_BILEVEL;
                if (t2p->tiff_photometric == PHOTOMETRIC_MINISWHITE)
                {
                    t2p->pdf_switchdecode ^= 1;
                }
            }
            else
            {
                t2p->pdf_colorspace = T2P_CS_GRAY;
                if (t2p->tiff_photometric == PHOTOMETRIC_MINISWHITE)
                {
                    t2p->pdf_switchdecode ^= 1;
                }
            }
            break;
        case PHOTOMETRIC_RGB:
            t2p->pdf_colorspace = T2P_CS_RGB;
            if (t2p->tiff_samplesperpixel == 3)
            {
                break;
            }
            if (TIFFGetField(input, TIFFTAG_INDEXED, &xuint16) && xuint16 == 1)
            {
                goto photometric_palette;
            }
            if (t2p->tiff_samplesperpixel > 3)
            {
                if (t2p->tiff_samplesperpixel == 4)
                {
                    t2p->pdf_colorspace = T2P_CS_RGB;
                    if (TIFFGetField(input, TIFFTAG_EXTRASAMPLES, &xuint16,
                                     &xuint16p) &&
                        xuint16 == 1)
                    {
                        if (xuint16p[0] == EXTRASAMPLE_ASSOCALPHA)
                        {
                            if (t2p->tiff_bitspersample != 8)
                            {
                                TIFFError(
                                    TIFF2PDF_MODULE,
                                    "No support for BitsPerSample=%" PRIu16
                                    " for RGBA",
                                    t2p->tiff_bitspersample);
                                t2p->t2p_error = T2P_ERR_ERROR;
                                return;
                            }
                            t2p->pdf_sample = T2P_SAMPLE_RGBAA_TO_RGB;
                            break;
                        }
                        if (xuint16p[0] == EXTRASAMPLE_UNASSALPHA)
                        {
                            if (t2p->tiff_bitspersample != 8)
                            {
                                TIFFError(
                                    TIFF2PDF_MODULE,
                                    "No support for BitsPerSample=%" PRIu16
                                    " for RGBA",
                                    t2p->tiff_bitspersample);
                                t2p->t2p_error = T2P_ERR_ERROR;
                                return;
                            }
                            t2p->pdf_sample = T2P_SAMPLE_RGBA_TO_RGB;
                            break;
                        }
                        TIFFWarning(TIFF2PDF_MODULE,
                                    "RGB image %s has 4 samples per pixel, "
                                    "assuming RGBA",
                                    TIFFFileName(input));
                        break;
                    }
                    t2p->pdf_colorspace = T2P_CS_CMYK;
                    t2p->pdf_switchdecode ^= 1;
                    TIFFWarning(TIFF2PDF_MODULE,
                                "RGB image %s has 4 samples per pixel, "
                                "assuming inverse CMYK",
                                TIFFFileName(input));
                    break;
                }
                else
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "No support for RGB image %s with %" PRIu16
                              " samples per pixel",
                              TIFFFileName(input), t2p->tiff_samplesperpixel);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    break;
                }
            }
            else
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for RGB image %s with %" PRIu16
                          " samples per pixel",
                          TIFFFileName(input), t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                break;
            }
        case PHOTOMETRIC_PALETTE:
        photometric_palette:
            if (t2p->tiff_samplesperpixel != 1)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for palettized image %s with not one "
                          "sample per pixel",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_colorspace = (t2p_cs_t)(T2P_CS_RGB | T2P_CS_PALETTE);
            t2p->pdf_palettesize = (uint16_t)(1 << t2p->tiff_bitspersample);
            if (!TIFFGetField(input, TIFFTAG_COLORMAP, &r, &g, &b))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Palettized image %s has no color map",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (r == NULL || g == NULL || b == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error getting 3 components from color map");
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->pdf_palette != NULL)
            {
                _TIFFfree(t2p->pdf_palette);
                t2p->pdf_palette = NULL;
            }
            t2p->pdf_palette = (unsigned char *)_TIFFmalloc(
                TIFFSafeMultiply(tmsize_t, t2p->pdf_palettesize, 3));
            if (t2p->pdf_palette == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" PRIu16
                          " bytes of memory for t2p_read_tiff_image, %s",
                          t2p->pdf_palettesize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            /* Some older tiffs may have colors in the palette
             * ranging from 0 to 255 rather than 0 to 65535. */
            for (i = 0; i < t2p->pdf_palettesize; i++)
            {
                if ((r[i] > 255) || (g[i] > 255) || (b[i] > 255))
                {
                    palette_16bit = 1;
                    break;
                }
            }
            if (palette_16bit == 0)
            {
                TIFFWarning(TIFFFileName(input), "Assuming 8-bit colormap");
                palette_shift = 0;
            }
            for (i = 0; i < t2p->pdf_palettesize; i++)
            {
                t2p->pdf_palette[(ptrdiff_t)i * 3] =
                    (unsigned char)(r[i] >> palette_shift);
                t2p->pdf_palette[(i * 3) + 1] =
                    (unsigned char)(g[i] >> palette_shift);
                t2p->pdf_palette[(i * 3) + 2] =
                    (unsigned char)(b[i] >> palette_shift);
            }
            t2p->pdf_palettesize = (uint16_t)(t2p->pdf_palettesize * 3);
            break;
        case PHOTOMETRIC_SEPARATED:
            if (TIFFGetField(input, TIFFTAG_INDEXED, &xuint16) && xuint16 == 1)
            {
                goto photometric_palette_cmyk;
            }
            if (TIFFGetField(input, TIFFTAG_INKSET, &xuint16))
            {
                if (xuint16 != INKSET_CMYK)
                {
                    TIFFError(
                        TIFF2PDF_MODULE,
                        "No support for %s because its inkset is not CMYK",
                        TIFFFileName(input));
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return;
                }
            }
            if (t2p->tiff_samplesperpixel == 4)
            {
                t2p->pdf_colorspace = T2P_CS_CMYK;
            }
            else
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for %s because it has %" PRIu16
                          " samples per pixel",
                          TIFFFileName(input), t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            break;
        photometric_palette_cmyk:
            if (t2p->tiff_samplesperpixel != 1)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for palettized CMYK image %s with not "
                          "one sample per pixel",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_colorspace = (t2p_cs_t)(T2P_CS_CMYK | T2P_CS_PALETTE);
            t2p->pdf_palettesize = (uint16_t)(1 << t2p->tiff_bitspersample);
            if (!TIFFGetField(input, TIFFTAG_COLORMAP, &r, &g, &b, &a))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Palettized image %s has no color map",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (r == NULL || g == NULL || b == NULL || a == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error getting 4 components from color map");
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->pdf_palette != NULL)
            {
                _TIFFfree(t2p->pdf_palette);
                t2p->pdf_palette = NULL;
            }
            t2p->pdf_palette = (unsigned char *)_TIFFmalloc(
                TIFFSafeMultiply(tmsize_t, t2p->pdf_palettesize, 4));
            if (t2p->pdf_palette == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" PRIu16
                          " bytes of memory for t2p_read_tiff_image, %s",
                          t2p->pdf_palettesize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            for (i = 0; i < t2p->pdf_palettesize; i++)
            {
                t2p->pdf_palette[(ptrdiff_t)i * 4] = (unsigned char)(r[i] >> 8);
                t2p->pdf_palette[(i * 4) + 1] = (unsigned char)(g[i] >> 8);
                t2p->pdf_palette[(i * 4) + 2] = (unsigned char)(b[i] >> 8);
                t2p->pdf_palette[(i * 4) + 3] = (unsigned char)(a[i] >> 8);
            }
            t2p->pdf_palettesize = (uint16_t)(t2p->pdf_palettesize * 4);
            break;
        case PHOTOMETRIC_YCBCR:
            t2p->pdf_colorspace = T2P_CS_RGB;
            if (t2p->tiff_samplesperpixel == 1)
            {
                t2p->pdf_colorspace = T2P_CS_GRAY;
                t2p->tiff_photometric = PHOTOMETRIC_MINISBLACK;
                break;
            }
            t2p->pdf_sample = T2P_SAMPLE_YCBCR_TO_RGB;
            break;
        case PHOTOMETRIC_CIELAB:
            if (t2p->tiff_samplesperpixel != 3)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Unsupported samplesperpixel = %" PRIu16
                          " for CIELAB",
                          t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->tiff_bitspersample != 8)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Invalid bitspersample = %" PRIu16 " for CIELAB",
                          t2p->tiff_bitspersample);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_labrange[0] = -127;
            t2p->pdf_labrange[1] = 127;
            t2p->pdf_labrange[2] = -127;
            t2p->pdf_labrange[3] = 127;
            t2p->pdf_sample = T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED;
            t2p->pdf_colorspace = T2P_CS_LAB;
            break;
        case PHOTOMETRIC_ICCLAB:
            t2p->pdf_labrange[0] = 0;
            t2p->pdf_labrange[1] = 255;
            t2p->pdf_labrange[2] = 0;
            t2p->pdf_labrange[3] = 255;
            t2p->pdf_colorspace = T2P_CS_LAB;
            break;
        case PHOTOMETRIC_ITULAB:
            if (t2p->tiff_samplesperpixel != 3)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Unsupported samplesperpixel = %" PRIu16
                          " for ITULAB",
                          t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->tiff_bitspersample != 8)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Invalid bitspersample = %" PRIu16 " for ITULAB",
                          t2p->tiff_bitspersample);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_labrange[0] = -85;
            t2p->pdf_labrange[1] = 85;
            t2p->pdf_labrange[2] = -75;
            t2p->pdf_labrange[3] = 124;
            t2p->pdf_sample = T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED;
            t2p->pdf_colorspace = T2P_CS_LAB;
            break;
        case PHOTOMETRIC_LOGL:
        case PHOTOMETRIC_LOGLUV:
            TIFFError(
                TIFF2PDF_MODULE,
                "No support for %s with photometric interpretation LogL/LogLuv",
                TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        default:
            TIFFError(
                TIFF2PDF_MODULE,
                "No support for %s with photometric interpretation %" PRIu16,
                TIFFFileName(input), t2p->tiff_photometric);
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
    }

    if (TIFFGetField(input, TIFFTAG_PLANARCONFIG, &(t2p->tiff_planar)))
    {
        switch (t2p->tiff_planar)
        {
            case 0:
                TIFFWarning(TIFF2PDF_MODULE,
                            "Image %s has planar configuration 0, assuming 1",
                            TIFFFileName(input));
                t2p->tiff_planar = PLANARCONFIG_CONTIG;
                TIFF_FALLTHROUGH;
            case PLANARCONFIG_CONTIG:
                break;
            case PLANARCONFIG_SEPARATE:
                t2p->pdf_sample = T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG;
                if (t2p->tiff_bitspersample != 8)
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "No support for %s with separated planar "
                              "configuration and %" PRIu16 " bits per sample",
                              TIFFFileName(input), t2p->tiff_bitspersample);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return;
                }
                break;
            default:
                TIFFError(
                    TIFF2PDF_MODULE,
                    "No support for %s with planar configuration %" PRIu16,
                    TIFFFileName(input), t2p->tiff_planar);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
        }
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_ORIENTATION, &(t2p->tiff_orientation));
    if (t2p->tiff_orientation > 8)
    {
        TIFFWarning(TIFF2PDF_MODULE,
                    "Image %s has orientation %" PRIu16 ", assuming 0",
                    TIFFFileName(input), t2p->tiff_orientation);
        t2p->tiff_orientation = 0;
    }

    if (TIFFGetField(input, TIFFTAG_XRESOLUTION, &(t2p->tiff_xres)) == 0)
    {
        t2p->tiff_xres = 0.0f;
    }
    if (TIFFGetField(input, TIFFTAG_YRESOLUTION, &(t2p->tiff_yres)) == 0)
    {
        t2p->tiff_yres = 0.0f;
    }
    TIFFGetFieldDefaulted(input, TIFFTAG_RESOLUTIONUNIT, &(t2p->tiff_resunit));
    if (t2p->tiff_resunit == RESUNIT_CENTIMETER ||
        (t2p->tiff_resunit != RESUNIT_INCH && t2p->pdf_centimeters != 0))
    {
        t2p->tiff_xres *= 2.54f;
        t2p->tiff_yres *= 2.54f;
    }

    t2p_compose_pdf_page(t2p);
    if (t2p->t2p_error == T2P_ERR_ERROR)
    {
        return;
    }

    t2p->pdf_transcode = T2P_TRANSCODE_ENCODE;
    /* It seems that T2P_TRANSCODE_RAW mode doesn't support separate->contig */
    /* conversion. At least t2p_read_tiff_size and t2p_read_tiff_size_tile */
    /* do not take into account the number of samples, and thus */
    /* that can cause heap buffer overflows such as in */
    /* http://bugzilla.maptools.org/show_bug.cgi?id=2715 */
    if (t2p->pdf_nopassthrough == 0 &&
        t2p->tiff_planar != PLANARCONFIG_SEPARATE)
    {
#ifdef CCITT_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_CCITTFAX4)
        {
            if (TIFFIsTiled(input) || (TIFFNumberOfStrips(input) == 1))
            {
                t2p->pdf_transcode = T2P_TRANSCODE_RAW;
                t2p->pdf_compression = T2P_COMPRESS_G4;
            }
        }
#endif
#ifdef ZIP_SUPPORT
        /* Deflate data is passed through only when its samples are what
         * the PDF colour space declares.  YCbCr is not: the raw strip or
         * tile holds packed, possibly subsampled YCbCr, so it must be
         * decoded like the data of any other codec, and converted to RGB
         * or, with -j, re-encoded. */
        if ((t2p->tiff_compression == COMPRESSION_ADOBE_DEFLATE ||
             t2p->tiff_compression == COMPRESSION_DEFLATE) &&
            t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
        {
            if (TIFFIsTiled(input) || (TIFFNumberOfStrips(input) == 1))
            {
                uint16_t predictor;
                t2p->pdf_transcode = T2P_TRANSCODE_RAW;
                t2p->pdf_compression = T2P_COMPRESS_ZIP;
                if (TIFFGetField(input, TIFFTAG_PREDICTOR, &predictor))
                {
                    t2p->pdf_compressionquality = predictor;
                }
                else
                {
                    t2p->pdf_compressionquality = PREDICTOR_NONE;
                }
                /* TIFFTAG_ZIPQUALITY is always Z_DEFAULT_COMPRESSION on reading
                 */
            }
        }
#endif
        /* OJPEG is always decoded: passing it through would mean repeating
         * the table, interchange format and subsampling handling of
         * tif_ojpeg.c (#1146). */
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            int passthrough_ok = 1;
            if (!TIFFIsTiled(input) && TIFFNumberOfStrips(input) > 1)
            {
                /* Raw passthrough of a multi-strip image inserts restart
                 * markers between the strips, together with a DRI marker
                 * giving the number of MCUs per strip as the restart
                 * interval.  That count must fit into the 16-bit field of
                 * the DRI marker, and the total height into the 16-bit
                 * height field of the SOF marker; re-encode the image when
                 * they cannot. */
                uint16_t hs = 1, vs = 1;
                uint32_t rowsperstrip = 0;
                uint64_t mcus_per_row, mcu_rows_in_strip;
                if (t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
                {
                    TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRSUBSAMPLING, &hs,
                                          &vs);
                    if (hs < 1 || hs > 4)
                    {
                        hs = 1;
                    }
                    if (vs < 1 || vs > 4)
                    {
                        vs = 1;
                    }
                }
                TIFFGetFieldDefaulted(input, TIFFTAG_ROWSPERSTRIP,
                                      &rowsperstrip);
                if (rowsperstrip > t2p->tiff_length)
                {
                    rowsperstrip = t2p->tiff_length;
                }
                mcus_per_row =
                    ((uint64_t)t2p->tiff_width + (uint64_t)hs * 8 - 1) /
                    ((uint64_t)hs * 8);
                mcu_rows_in_strip =
                    ((uint64_t)rowsperstrip + (uint64_t)vs * 8 - 1) /
                    ((uint64_t)vs * 8);
                if (t2p->tiff_length > 65535 ||
                    mcus_per_row * mcu_rows_in_strip > 65535)
                {
                    TIFFWarning(
                        TIFF2PDF_MODULE,
                        "Can't pass through JPEG data of %s: the restart "
                        "interval or image height is not representable, "
                        "re-encoding it",
                        TIFFFileName(input));
                    passthrough_ok = 0;
                }
                /* Only the tables of JPEGTables and of the first strip are
                 * written, before the frame: tables cannot change within
                 * the scan that the strips are joined into. */
                if (passthrough_ok)
                {
                    tstrip_t strip = 0;
                    switch (t2p_jpeg_strips_share_tables(input, &strip,
                                                         t2p->tiff_maxdatasize))
                    {
                        case 1:
                            break;
                        case 0:
                            TIFFWarning(TIFF2PDF_MODULE,
                                        "Can't pass through JPEG data of %s: "
                                        "strip %" PRIu32
                                        " has tables other than those of "
                                        "the first strip, re-encoding it",
                                        TIFFFileName(input), strip);
                            passthrough_ok = 0;
                            break;
                        case 2:
                            TIFFWarning(TIFF2PDF_MODULE,
                                        "Can't pass through JPEG data of %s: "
                                        "strip %" PRIu32
                                        " has a frame or scan header other "
                                        "than that of the first strip, "
                                        "re-encoding it",
                                        TIFFFileName(input), strip);
                            passthrough_ok = 0;
                            break;
                        case -1:
                            TIFFWarning(TIFF2PDF_MODULE,
                                        "Can't pass through JPEG data of %s: "
                                        "the tables of strip %" PRIu32
                                        " cannot be read, re-encoding it",
                                        TIFFFileName(input), strip);
                            passthrough_ok = 0;
                            break;
                        default:
                            /* over the -m limit, reported */
                            t2p->t2p_error = T2P_ERR_ERROR;
                            return;
                    }
                }
            }
            if (passthrough_ok)
            {
                t2p->pdf_transcode = T2P_TRANSCODE_RAW;
                t2p->pdf_compression = T2P_COMPRESS_JPEG;
            }
        }
#endif
        (void)0;
    }

    if (t2p->pdf_transcode != T2P_TRANSCODE_RAW)
    {
        t2p->pdf_compression = t2p->pdf_defaultcompression;
    }

#ifdef JPEG_SUPPORT
    t2p_read_jpeg_padded_tiles(t2p, input);
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return;
    }

    /* With -j, JPEG data passed through keeps its YCbCr.  Other YCbCr is
     * re-encoded from its samples when they are exactly what DCTDecode
     * shows, partial right-edge tiles cropped by whole subsampling blocks.
     * The RGB conversion is for the images whose samples DCTDecode cannot
     * show as they are: YCbCrCoefficients or ReferenceBlackWhite other than
     * JFIF's, which DCTDecode would not apply, 4x4 subsampling, OJPEG, and
     * strips that do not hold whole rows of blocks (#1213). */
    if ((t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB) &&
        t2p->pdf_defaultcompression == T2P_COMPRESS_JPEG)
    {
        if (t2p->pdf_transcode == T2P_TRANSCODE_RAW ||
            t2p_ycbcr_raw_reencodable(t2p, input))
        {
            t2p->pdf_sample = T2P_SAMPLE_NOTHING;
        }
        else
        {
            t2p->tiff_photometric = PHOTOMETRIC_RGB;
        }
    }
    if (t2p->pdf_defaultcompression == T2P_COMPRESS_JPEG &&
        (t2p->pdf_colorspace & T2P_CS_PALETTE))
    {
        t2p->pdf_sample =
            (t2p_sample_t)(t2p->pdf_sample | T2P_SAMPLE_REALIZE_PALETTE);
        t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace ^ T2P_CS_PALETTE);
        t2p->tiff_pages[t2p->pdf_page].page_extra--;
    }
    if (t2p->tiff_compression == COMPRESSION_JPEG)
    {
        if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "No support for %s with JPEG compression and separated "
                      "planar configuration",
                      TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
    }
#endif
#ifdef OJPEG_SUPPORT
    if (t2p->tiff_compression == COMPRESSION_OJPEG)
    {
        if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "No support for %s with OJPEG compression and separated "
                      "planar configuration",
                      TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
    }
#endif

    if (t2p->pdf_sample & T2P_SAMPLE_REALIZE_PALETTE)
    {
        if (t2p->pdf_colorspace & T2P_CS_CMYK)
        {
            t2p->tiff_samplesperpixel = 4;
            t2p->tiff_photometric = PHOTOMETRIC_SEPARATED;
        }
        else
        {
            t2p->tiff_samplesperpixel = 3;
            t2p->tiff_photometric = PHOTOMETRIC_RGB;
        }
    }

    if (TIFFGetField(
            input, TIFFTAG_TRANSFERFUNCTION, &(t2p->tiff_transferfunction[0]),
            &(t2p->tiff_transferfunction[1]), &(t2p->tiff_transferfunction[2])))
    {
        if ((t2p->tiff_transferfunction[1] != (uint16_t *)NULL) &&
            (t2p->tiff_transferfunction[2] != (uint16_t *)NULL))
        {
            t2p->tiff_transferfunctioncount = 3;
        }
        else
        {
            t2p->tiff_transferfunctioncount = 1;
        }
    }
    else
    {
        t2p->tiff_transferfunctioncount = 0;
    }
    if (TIFFGetField(input, TIFFTAG_WHITEPOINT, &xfloatp) != 0)
    {
        t2p->tiff_whitechromaticities[0] = xfloatp[0];
        t2p->tiff_whitechromaticities[1] = xfloatp[1];
        if (t2p->pdf_colorspace & T2P_CS_GRAY)
        {
            t2p->pdf_colorspace =
                (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_CALGRAY);
        }
        if (t2p->pdf_colorspace & T2P_CS_RGB)
        {
            t2p->pdf_colorspace =
                (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_CALRGB);
        }
    }
    if (TIFFGetField(input, TIFFTAG_PRIMARYCHROMATICITIES, &xfloatp) != 0)
    {
        t2p->tiff_primarychromaticities[0] = xfloatp[0];
        t2p->tiff_primarychromaticities[1] = xfloatp[1];
        t2p->tiff_primarychromaticities[2] = xfloatp[2];
        t2p->tiff_primarychromaticities[3] = xfloatp[3];
        t2p->tiff_primarychromaticities[4] = xfloatp[4];
        t2p->tiff_primarychromaticities[5] = xfloatp[5];
        if (t2p->pdf_colorspace & T2P_CS_RGB)
        {
            t2p->pdf_colorspace =
                (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_CALRGB);
        }
    }
    if (t2p->pdf_colorspace & T2P_CS_LAB)
    {
        if (TIFFGetField(input, TIFFTAG_WHITEPOINT, &xfloatp) != 0)
        {
            t2p->tiff_whitechromaticities[0] = xfloatp[0];
            t2p->tiff_whitechromaticities[1] = xfloatp[1];
        }
        else
        {
            t2p->tiff_whitechromaticities[0] = 0.3457f; /* 0.3127f; */
            t2p->tiff_whitechromaticities[1] = 0.3585f; /* 0.3290f; */
        }
    }
    if (TIFFGetField(input, TIFFTAG_ICCPROFILE, &(t2p->tiff_iccprofilelength),
                     &(t2p->tiff_iccprofile)) != 0)
    {
        t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_ICCBASED);
    }
    else
    {
        t2p->tiff_iccprofilelength = 0;
        t2p->tiff_iccprofile = NULL;
    }

#ifdef CCITT_SUPPORT
    if (t2p->tiff_bitspersample == 1 && t2p->tiff_samplesperpixel == 1)
    {
        t2p->pdf_compression = T2P_COMPRESS_G4;
    }
#endif
}

/**
 * checks for overflow
 */
static void t2p_set_tiff_datasize(T2P *t2p, uint64_t k)
{
    if (k != (uint64_t)(tmsize_t)k || (tmsize_t)k < 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    t2p->tiff_datasize = (tmsize_t)k;
}

/**
        This function returns the necessary size of a data buffer to contain the
   raw or uncompressed image data from the input TIFF for a page.
*/
void t2p_read_tiff_size(T2P *t2p, TIFF *input)
{

    uint64_t *sbc = NULL;
#ifdef JPEG_SUPPORT
    unsigned char *jpt = NULL;
    tstrip_t i = 0;
    tstrip_t stripcount = 0;
#endif
    uint64_t k = 0;

    (void)sbc; /* unused when no raw-transcodable codec is configured */
    if (t2p->pdf_transcode == T2P_TRANSCODE_RAW)
    {
#if defined(CCITT_SUPPORT) || defined(ZIP_SUPPORT)
#if defined(CCITT_SUPPORT) && defined(ZIP_SUPPORT)
        if (t2p->pdf_compression == T2P_COMPRESS_G4 ||
            t2p->pdf_compression == T2P_COMPRESS_ZIP)
#elif defined(CCITT_SUPPORT)
        if (t2p->pdf_compression == T2P_COMPRESS_G4)
#else
        if (t2p->pdf_compression == T2P_COMPRESS_ZIP)
#endif
        {
            if (!TIFFGetField(input, TIFFTAG_STRIPBYTECOUNTS, &sbc))
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Input file %s missing field: TIFFTAG_STRIPBYTECOUNTS",
                    TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p_set_tiff_datasize(t2p, sbc[0]);
            return;
        }
#endif
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            uint32_t count = 0;

            /* SOI marker */
            k = checkAdd64(k, 2, t2p);

            if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) != 0 &&
                count > 4)
            {
                /* count > 4, so dropping the markers cannot wrap. */
                uint32_t used = count - 2; /* don't use EOI of header */
                if (jpt[0] == 0xff && jpt[1] == 0xd8)
                {
                    used -= 2; /* don't use SOI of header */
                }
                k = checkAdd64(k, used, t2p);
            }

            /* APP14 marker */
            if (t2p->tiff_photometric == PHOTOMETRIC_RGB)
            {
                k = checkAdd64(k, sizeof(t2p_jpeg_app14_marker), t2p);
            }

            stripcount = TIFFNumberOfStrips(input);
            if (!TIFFGetField(input, TIFFTAG_STRIPBYTECOUNTS, &sbc))
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Input file %s missing field: TIFFTAG_STRIPBYTECOUNTS",
                    TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            for (i = 0; i < stripcount; i++)
            {
                /* don't count SOI and EOI of strip */
                k = checkAdd64(k, sbc[i] >= 4 ? sbc[i] - 4 : sbc[i], t2p);

                /* Add reset marker space if this is not the last strip and if
                 * we have multiple */
                if (stripcount > 1 && i != stripcount - 1)
                {
                    k = checkAdd64(k, 2, t2p);
                }
            }

            /* We only add DRI markers when there is more than 1 stripe */
            if (stripcount > 1)
            {
                k = checkAdd64(k, 6, t2p); /* for DRI marker of first strip */
            }

            k = checkAdd64(k, 2, t2p); /* for EOI marker after last strip */
            t2p_set_tiff_datasize(t2p, k);
            return;
        }
#endif
        (void)0;
    }
#ifdef JPEG_SUPPORT
    if (t2p->pdf_compression == T2P_COMPRESS_JPEG &&
        t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
    {
        k = checkMultiply64(TIFFNumberOfStrips(input),
                            (uint64_t)TIFFStripSize(input), t2p);
    }
    else
#endif
    {
        k = checkMultiply64((uint64_t)TIFFScanlineSize(input), t2p->tiff_length,
                            t2p);
        if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
        {
            k = checkMultiply64(k, t2p->tiff_samplesperpixel, t2p);
        }
    }
    if (k == 0)
    {
        /* Assume we had overflow inside TIFFScanlineSize */
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    t2p_set_tiff_datasize(t2p, k);
}

/*
        This function returns the necessary size of a data buffer to contain the
   raw or uncompressed image data from the input TIFF for a tile of a page.
*/

void t2p_read_tiff_size_tile(T2P *t2p, TIFF *input, ttile_t tile)
{

    uint64_t *tbc = NULL;
    uint16_t edge = 0;
#ifdef JPEG_SUPPORT
    unsigned char *jpt;
#endif
    uint64_t k;

    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_right_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));
    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_bottom_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));

    if (t2p->pdf_transcode == T2P_TRANSCODE_RAW)
    {
        if (edge
#ifdef JPEG_SUPPORT
            && !(t2p->pdf_compression == T2P_COMPRESS_JPEG)
#endif
        )
        {
            t2p->tiff_datasize = TIFFTileSize(input);
            if (t2p->tiff_datasize == 0)
            {
                /* Assume we had overflow inside TIFFTileSize */
                t2p->t2p_error = T2P_ERR_ERROR;
            }
            return;
        }
        else
        {
            TIFFGetField(input, TIFFTAG_TILEBYTECOUNTS, &tbc);
            if (!tbc)
            {
                t2p->t2p_error = T2P_ERR_ERROR;
                t2p_set_tiff_datasize(t2p, 0);
                return;
            }
            k = tbc[tile];
#ifdef JPEG_SUPPORT
            if (t2p->tiff_compression == COMPRESSION_JPEG)
            {
                uint32_t count = 0;
                if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) !=
                        0 &&
                    count > 4)
                {
                    /* don't use EOI of header or SOI of tile */
                    k = checkAdd64(k, count - 2, t2p);
                }
            }
#endif
            t2p_set_tiff_datasize(t2p, k);
            return;
        }
    }
    k = (uint64_t)TIFFTileSize(input);
    if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
    {
        k = checkMultiply64(k, t2p->tiff_samplesperpixel, t2p);
    }
    if (k == 0)
    {
        /* Assume we had overflow inside TIFFTileSize */
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    t2p_set_tiff_datasize(t2p, k);
}

/*
 * This functions returns a non-zero value when the tile is on the right edge
 * and does not have full imaged tile width.
 */

int t2p_tile_is_right_edge(T2P_TILES tiles, ttile_t tile)
{

    if (((tile + 1) % tiles.tiles_tilecountx == 0) &&
        (tiles.tiles_edgetilewidth != 0))
    {
        return (1);
    }
    else
    {
        return (0);
    }
}

/*
 * This functions returns a non-zero value when the tile is on the bottom edge
 * and does not have full imaged tile length.
 */

int t2p_tile_is_bottom_edge(T2P_TILES tiles, ttile_t tile)
{

    if (((tile + 1) > (tiles.tiles_tilecount - tiles.tiles_tilecountx)) &&
        (tiles.tiles_edgetilelength != 0))
    {
        return (1);
    }
    else
    {
        return (0);
    }
}
