/*
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 *
 *  Revised:  2/18/01 BAR -- added syntax for extracting single images from
 *                          multi-image TIFF files.
 *
 *    New syntax is:  sourceFileName,image#
 *
 * image# ranges from 0..<n-1> where n is the # of images in the file.
 * There may be no white space between the comma and the filename or
 * image number.
 *
 *    Example:   tiffcp source.tif,1 destination.tif
 *
 * Copies the 2nd image in source.tif to the destination.
 *
 *****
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

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiffcp.h"
#include "tiffio.h"
#include "tiffiop.h"

static uint16_t orientation;
int tiffcp_pageNum = 0;
int tiffcp_pageInSeq = 0;

/*
 * Close the output of a failed run, and remove it, rather than leave a
 * partial file behind, when TIFFToolsOutputRemovable() allowed that.
 */
void tiffcp_AbandonOutput(TIFF *out, const char *name, int removable)
{
    TIFFClose(out);
    if (removable)
    {
        (void)remove(name);
    }
}

/*
 * Write the current output directory, copying the EXIF IFD of the current
 * input directory to the output when there is one.  The EXIF copy is
 * best-effort: EXIF content that the output cannot reproduce is skipped
 * with a warning instead of failing the copy, which would reject files
 * that tiffcp without EXIF support copies successfully.
 */
int tiffcp_cpWriteDirectory(TIFF *in, TIFF *out)
{
    uint64_t exifoffset = 0;
    uint64_t indiroffset = 0;
    int copyable = 0;

    if (!TIFFGetField(in, TIFFTAG_EXIFIFD, &exifoffset))
    {
        return TIFFWriteDirectory(out);
    }

    /* Read the input EXIF directory and decide up front whether any of
     * its content can be copied.  The input position is saved by offset,
     * not by directory index: the current directory may belong to a
     * SubIFD chain selected with -o, which directory indices cannot
     * reach. */
    indiroffset = TIFFCurrentDirOffset(in);
    if (!TIFFReadEXIFDirectory(in, exifoffset))
    {
        TIFFWarning(TIFFFileName(in),
                    "Ignoring unreadable EXIF directory at offset %" PRIu64,
                    exifoffset);
    }
    else
    {
        int tag_count = TIFFGetTagListCount(in);
        int tag_index;

        for (tag_index = 0; tag_index < tag_count; ++tag_index)
        {
            if (tiffcp_cpExifTagCopyable(in, TIFFGetTagListEntry(in, tag_index),
                                         TRUE))
            {
                copyable++;
            }
        }
        if (copyable == 0)
        {
            TIFFWarning(TIFFFileName(in),
                        "Ignoring EXIF directory at offset %" PRIu64
                        ": it has no copyable tags",
                        exifoffset);
        }
    }

    if (copyable == 0)
    {
        if (!TIFFSetSubDirectory(in, indiroffset))
        {
            TIFFError(TIFFFileName(in),
                      "Failed to restore input directory at offset %" PRIu64,
                      indiroffset);
            return FALSE;
        }
        return TIFFWriteDirectory(out);
    }

    /* Reserve an entry for the final EXIF IFD offset so that the
     * directory rewrite in tiffcp_cpExif() overwrites the directory in place
     * instead of orphaning it and appending the rewritten directory at
     * the end of the file. */
    if (!TIFFSetField(out, TIFFTAG_EXIFIFD, (uint64_t)0))
    {
        TIFFError(TIFFFileName(out), "Failed to reserve the EXIFIFD field");
        return FALSE;
    }
    if (!TIFFWriteDirectory(out))
    {
        return FALSE;
    }
    if (!tiffcp_cpExif(in, out, TIFFCurrentDirectory(out)))
    {
        return FALSE;
    }
    if (!TIFFSetSubDirectory(in, indiroffset))
    {
        TIFFError(TIFFFileName(in),
                  "Failed to restore input directory at offset %" PRIu64,
                  indiroffset);
        return FALSE;
    }
    return TRUE;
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
    {TIFFTAG_SMINSAMPLEVALUE, 1, TIFF_DOUBLE},
    {TIFFTAG_SMAXSAMPLEVALUE, 1, TIFF_DOUBLE},
    {TIFFTAG_STONITS, 1, TIFF_DOUBLE},
};
#define NTAGS (sizeof(tags) / sizeof(tags[0]))

/*
 * Check that this build can decode or encode the compression scheme of
 * tif, and report it if not: the codec itself would do so only when used.
 */
static int CheckCodecConfigured(TIFF *tif, uint16_t scheme)
{
    const TIFFCodec *codec;

    if (TIFFIsCODECConfigured(scheme))
    {
        return TRUE;
    }
    codec = TIFFFindCODEC(scheme);
    if (codec != NULL)
    {
        TIFFError(TIFFFileName(tif), "%s compression support is not configured",
                  codec->name);
    }
    else
    {
        TIFFError(TIFFFileName(tif),
                  "Compression scheme %" PRIu16 " is not supported", scheme);
    }
    return FALSE;
}

/* PODD */

int tiffcp_tiffcp(TIFF *in, TIFF *out)
{
    uint16_t bitspersample = 1, samplesperpixel = 1;
    uint16_t input_compression, input_photometric = PHOTOMETRIC_MINISBLACK;
    int ycbcr_samples = FALSE; /* YCbCr samples are copied unconverted */
    copyFunc cf;
    uint32_t width, length;
    const struct cpTag *p;

    CopyField(TIFFTAG_IMAGEWIDTH, width);
    CopyField(TIFFTAG_IMAGELENGTH, length);
    CopyField(TIFFTAG_BITSPERSAMPLE, bitspersample);
    CopyField(TIFFTAG_SAMPLESPERPIXEL, samplesperpixel);
    /* TransferFunction, copied below, needs ExtraSamples to know whether
     * one or three curves are expected. */
    CopyTag(TIFFTAG_EXTRASAMPLES, (uint16_t)-1, TIFF_SHORT);
    if (tiffcp_compression != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_COMPRESSION, tiffcp_compression);
    }
    else
    {
        CopyField(TIFFTAG_COMPRESSION, tiffcp_compression);
    }
    if (!CheckCodecConfigured(out, tiffcp_compression))
    {
        return FALSE;
    }
    TIFFGetFieldDefaulted(in, TIFFTAG_COMPRESSION, &input_compression);
    if (!CheckCodecConfigured(in, input_compression))
    {
        return FALSE;
    }
    TIFFGetFieldDefaulted(in, TIFFTAG_PHOTOMETRIC, &input_photometric);
    /* 16-bit JPEG is lossless JPEG, which has no colour conversion or
     * subsampling: copy its samples unchanged. */
    if (input_compression == COMPRESSION_JPEG && bitspersample != 16)
    {
        /* Force conversion to RGB */
        TIFFSetField(in, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    else if (input_photometric == PHOTOMETRIC_YCBCR)
    {
        /* Otherwise, can't handle subsampled input */
        uint16_t subsamplinghor, subsamplingver;

        TIFFGetFieldDefaulted(in, TIFFTAG_YCBCRSUBSAMPLING, &subsamplinghor,
                              &subsamplingver);
        if (subsamplinghor != 1 || subsamplingver != 1)
        {
            fprintf(stderr,
                    "tiffcp: %s: Can't copy/convert subsampled image.\n",
                    TIFFFileName(in));
            return FALSE;
        }
        /* The YCbCr samples are copied unchanged, and stay YCbCr */
        ycbcr_samples = TRUE;
    }
    if (tiffcp_compression == COMPRESSION_JPEG)
    {
        /* Only JPEG input is converted to RGB, when reading it */
        if (ycbcr_samples && tiffcp_jpeg_photometric == PHOTOMETRIC_RGB)
        {
            fprintf(stderr,
                    "tiffcp: %s: Can't convert YCbCr image to RGB for JPEG "
                    "output.\n",
                    TIFFFileName(in));
            return FALSE;
        }
        /* RGB samples, including YCbCr converted to RGB when reading, are
         * compressed as tiffcp_jpeg_photometric.  16-bit (lossless) JPEG has no
         * colour conversion. */
        if ((input_photometric == PHOTOMETRIC_RGB ||
             (input_photometric == PHOTOMETRIC_YCBCR && !ycbcr_samples)) &&
            bitspersample != 16)
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, tiffcp_jpeg_photometric);
            if (tiffcp_jpeg_photometric == PHOTOMETRIC_YCBCR)
            {
                uint16_t subsamplinghor = 2, subsamplingver = 2;
                if (input_compression == COMPRESSION_JPEG &&
                    input_photometric == PHOTOMETRIC_YCBCR)
                {
                    TIFFGetFieldDefaulted(in, TIFFTAG_YCBCRSUBSAMPLING,
                                          &subsamplinghor, &subsamplingver);

                    float *refBW = NULL;
                    if (TIFFGetField(in, TIFFTAG_REFERENCEBLACKWHITE, &refBW))
                    {
                        TIFFSetField(out, TIFFTAG_REFERENCEBLACKWHITE, refBW);
                    }
                }
                TIFFSetField(out, TIFFTAG_YCBCRSUBSAMPLING, subsamplinghor,
                             subsamplingver);
            }
        }
        else
        {
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, input_photometric);
            if (ycbcr_samples)
            {
                tiffcp_cpYCbCrTags(in, out);
            }
        }
    }
    else if (tiffcp_compression == COMPRESSION_SGILOG ||
             tiffcp_compression == COMPRESSION_SGILOG24)
    {
        TIFFSetField(out, TIFFTAG_PHOTOMETRIC,
                     samplesperpixel == 1 ? PHOTOMETRIC_LOGL
                                          : PHOTOMETRIC_LOGLUV);
    }
    else
    {
        if (input_photometric == PHOTOMETRIC_YCBCR && !ycbcr_samples)
        {
            /* Converted to RGB when reading */
            TIFFSetField(out, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        }
        else
        {
            CopyTag(TIFFTAG_PHOTOMETRIC, 1, TIFF_SHORT);
            if (ycbcr_samples)
            {
                tiffcp_cpYCbCrTags(in, out);
            }
        }
    }
    if (tiffcp_fillorder != 0)
    {
        TIFFSetField(out, TIFFTAG_FILLORDER, tiffcp_fillorder);
    }
    else
    {
        CopyTag(TIFFTAG_FILLORDER, 1, TIFF_SHORT);
    }
    /*
     * Will copy `Orientation' tag from input image
     */
    TIFFGetFieldDefaulted(in, TIFFTAG_ORIENTATION, &orientation);
    TIFFSetField(out, TIFFTAG_ORIENTATION, orientation);
    /*
     * Choose tiles/strip for the output image according to
     * the command line arguments (-tiles, -strips) and the
     * structure of the input image.
     */
    if (tiffcp_outtiled == -1)
    {
        tiffcp_outtiled = TIFFIsTiled(in);
    }
    if (tiffcp_outtiled)
    {
        /*
         * Setup output file's tile width&height.  If either
         * is not specified, use either the value from the
         * input image or, if nothing is defined, use the
         * library default.
         */
        if (tiffcp_tilewidth == (uint32_t)-1)
        {
            TIFFGetField(in, TIFFTAG_TILEWIDTH, &tiffcp_tilewidth);
        }
        if (tiffcp_tilelength == (uint32_t)-1)
        {
            TIFFGetField(in, TIFFTAG_TILELENGTH, &tiffcp_tilelength);
        }
        TIFFDefaultTileSize(out, &tiffcp_tilewidth, &tiffcp_tilelength);
        TIFFSetField(out, TIFFTAG_TILEWIDTH, tiffcp_tilewidth);
        TIFFSetField(out, TIFFTAG_TILELENGTH, tiffcp_tilelength);
    }
    else
    {
        /*
         * RowsPerStrip is left unspecified: use either the
         * value from the input image or, if nothing is defined,
         * use the library default.
         */
        if (tiffcp_rowsperstrip == (uint32_t)0)
        {
            if (!TIFFGetField(in, TIFFTAG_ROWSPERSTRIP, &tiffcp_rowsperstrip))
            {
                tiffcp_rowsperstrip =
                    TIFFDefaultStripSize(out, tiffcp_rowsperstrip);
            }
            if (tiffcp_rowsperstrip > length &&
                tiffcp_rowsperstrip != (uint32_t)-1)
            {
                tiffcp_rowsperstrip = length;
            }
        }
        else if (tiffcp_rowsperstrip == (uint32_t)-1)
        {
            tiffcp_rowsperstrip = length;
        }
        TIFFSetField(out, TIFFTAG_ROWSPERSTRIP, tiffcp_rowsperstrip);
    }
    if (tiffcp_config != (uint16_t)-1)
    {
        TIFFSetField(out, TIFFTAG_PLANARCONFIG, tiffcp_config);
    }
    else
    {
        CopyField(TIFFTAG_PLANARCONFIG, tiffcp_config);
    }
    if (samplesperpixel <= 4)
    {
        CopyTag(TIFFTAG_TRANSFERFUNCTION, 4, TIFF_SHORT);
    }
    CopyTag(TIFFTAG_COLORMAP, 4, TIFF_SHORT);
    /* SMinSampleValue & SMaxSampleValue */
    switch (tiffcp_compression)
    {
        case COMPRESSION_JPEG:
            TIFFSetField(out, TIFFTAG_JPEGQUALITY, tiffcp_quality);
            /* For 3 sample images, the input data provided to libtiff is
             * RGB, not YCbCr subsampled, unless YCbCr samples are copied
             * unconverted.  16-bit (lossless) JPEG keeps the input
             * photometric, without conversion. */
            if (bitspersample != 16 && !ycbcr_samples)
            {
                TIFFSetField(out, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
            }
            break;
        case COMPRESSION_JBIG:
            CopyTag(TIFFTAG_FAXRECVPARAMS, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXRECVTIME, 1, TIFF_LONG);
            CopyTag(TIFFTAG_FAXSUBADDRESS, 1, TIFF_ASCII);
            CopyTag(TIFFTAG_FAXDCS, 1, TIFF_ASCII);
            break;
        case COMPRESSION_LERC:
            if (tiffcp_max_z_error > 0 &&
                TIFFSetField(out, TIFFTAG_LERC_MAXZERROR, tiffcp_max_z_error) !=
                    1)
            {
                return FALSE;
            }
            if (tiffcp_lerc_version != -1 &&
                TIFFSetField(out, TIFFTAG_LERC_VERSION, tiffcp_lerc_version) !=
                    1)
            {
                return FALSE;
            }
            if (tiffcp_subcodec != -1 &&
                TIFFSetField(out, TIFFTAG_LERC_ADD_COMPRESSION,
                             tiffcp_subcodec) != 1)
            {
                return FALSE;
            }
            if (tiffcp_preset != -1)
            {
                switch (tiffcp_subcodec)
                {
                    case LERC_ADD_COMPRESSION_DEFLATE:
                        if (TIFFSetField(out, TIFFTAG_ZIPQUALITY,
                                         tiffcp_preset) != 1)
                        {
                            return FALSE;
                        }
                        break;
                    case LERC_ADD_COMPRESSION_ZSTD:
                        if (TIFFSetField(out, TIFFTAG_ZSTD_LEVEL,
                                         tiffcp_preset) != 1)
                        {
                            return FALSE;
                        }
                        break;
                    default:
                        break;
                }
            }
            break;
        case COMPRESSION_LZW:
        case COMPRESSION_ADOBE_DEFLATE:
        case COMPRESSION_DEFLATE:
        case COMPRESSION_LZMA:
        case COMPRESSION_ZSTD:
            if (tiffcp_predictor != (uint16_t)-1)
            {
                TIFFSetField(out, TIFFTAG_PREDICTOR, tiffcp_predictor);
            }
            else if (input_compression == COMPRESSION_LZW ||
                     input_compression == COMPRESSION_ADOBE_DEFLATE ||
                     input_compression == COMPRESSION_DEFLATE ||
                     input_compression == COMPRESSION_LZMA ||
                     input_compression == COMPRESSION_ZSTD)
            {
                CopyField(TIFFTAG_PREDICTOR, tiffcp_predictor);
            }
            if (tiffcp_compression == COMPRESSION_ADOBE_DEFLATE ||
                tiffcp_compression == COMPRESSION_DEFLATE)
            {
                if (tiffcp_subcodec != -1 &&
                    TIFFSetField(out, TIFFTAG_DEFLATE_SUBCODEC,
                                 tiffcp_subcodec) != 1)
                {
                    return FALSE;
                }
            }
            if (tiffcp_preset != -1)
            {
                switch (tiffcp_compression)
                {
                    case COMPRESSION_ADOBE_DEFLATE:
                    case COMPRESSION_DEFLATE:
                        TIFFSetField(out, TIFFTAG_ZIPQUALITY, tiffcp_preset);
                        break;
                    case COMPRESSION_LZMA:
                        TIFFSetField(out, TIFFTAG_LZMAPRESET, tiffcp_preset);
                        break;
                    case COMPRESSION_ZSTD:
                        TIFFSetField(out, TIFFTAG_ZSTD_LEVEL, tiffcp_preset);
                        break;
                    default:
                        break;
                }
            }
            break;
        case COMPRESSION_JP2000:
            if (tiffcp_jpeg2000_psnr > 0 &&
                TIFFSetField(out, TIFFTAG_JPEG2000_PSNR,
                             tiffcp_jpeg2000_psnr) != 1)
            {
                return FALSE;
            }
            if (tiffcp_jpeg2000_ratio > 0 &&
                TIFFSetField(out, TIFFTAG_JPEG2000_RATIO,
                             tiffcp_jpeg2000_ratio) != 1)
            {
                return FALSE;
            }
            break;
        case COMPRESSION_JXL_DNG_1_7:
            if (tiffcp_jxl_effort > 0 &&
                TIFFSetField(out, TIFFTAG_JXL_EFFORT, tiffcp_jxl_effort) != 1)
            {
                return FALSE;
            }
            if (tiffcp_jxl_distance >= 0 &&
                (TIFFSetField(out, TIFFTAG_JXL_LOSSYNESS, JXL_LOSSY) != 1 ||
                 TIFFSetField(out, TIFFTAG_JXL_DISTANCE, tiffcp_jxl_distance) !=
                     1))
            {
                return FALSE;
            }
            if (tiffcp_jxl_alpha_distance >= 0 &&
                (TIFFSetField(out, TIFFTAG_JXL_LOSSYNESS, JXL_LOSSY) != 1 ||
                 TIFFSetField(out, TIFFTAG_JXL_ALPHA_DISTANCE,
                              tiffcp_jxl_alpha_distance) != 1))
            {
                return FALSE;
            }
            break;
        case COMPRESSION_WEBP:
            if (tiffcp_preset != -1)
            {
                if (tiffcp_preset == 100)
                {
                    TIFFSetField(out, TIFFTAG_WEBP_LOSSLESS, TRUE);
                }
                else
                {
                    TIFFSetField(out, TIFFTAG_WEBP_LEVEL, tiffcp_preset);
                }
            }
            break;
        case COMPRESSION_CCITTFAX3:
        case COMPRESSION_CCITTFAX4:
            if (tiffcp_compression == COMPRESSION_CCITTFAX3)
            {
                if (tiffcp_g3opts != (uint32_t)-1)
                {
                    TIFFSetField(out, TIFFTAG_GROUP3OPTIONS, tiffcp_g3opts);
                }
                else if (input_compression == COMPRESSION_CCITTFAX3)
                {
                    CopyField(TIFFTAG_GROUP3OPTIONS, tiffcp_g3opts);
                }
            }
            else if (input_compression == COMPRESSION_CCITTFAX4)
            {
                CopyTag(TIFFTAG_GROUP4OPTIONS, 1, TIFF_LONG);
            }
            if (input_compression == COMPRESSION_CCITTFAX3 ||
                input_compression == COMPRESSION_CCITTFAX4)
            {
                CopyTag(TIFFTAG_BADFAXLINES, 1, TIFF_LONG);
                CopyTag(TIFFTAG_CLEANFAXDATA, 1, TIFF_LONG);
                CopyTag(TIFFTAG_CONSECUTIVEBADFAXLINES, 1, TIFF_LONG);
            }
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
                size_t inknameslen = strlen(inknames) + 1;
                const char *cp = inknames;
                while (ninks > 1)
                {
                    cp = strchr(cp, '\0');
                    cp++;
                    inknameslen += (strlen(cp) + 1);
                    ninks--;
                }
                if (inknameslen <= INT_MAX)
                {
                    /* The setter reads char *, but only copies the names. */
                    TIFFSetField(out, TIFFTAG_INKNAMES, (int)inknameslen,
                                 TIFF_CONST_CAST(char *, inknames));
                }
                else
                {
                    TIFFError(TIFFFileName(in),
                              "Error, length of inknames= %" PRIu64
                              " exceeds size of int ",
                              (uint64_t)inknameslen);
                }
            }
        }
    }
    {
        unsigned short pg0, pg1;

        if (tiffcp_pageInSeq == 1)
        {
            if (tiffcp_pageNum < 0) /* only one input file */
            {
                if (TIFFGetField(in, TIFFTAG_PAGENUMBER, &pg0, &pg1))
                {
                    TIFFSetField(out, TIFFTAG_PAGENUMBER, pg0, pg1);
                }
            }
            else
            {
                TIFFSetField(out, TIFFTAG_PAGENUMBER, tiffcp_pageNum++, 0);
            }
        }
        else
        {
            if (TIFFGetField(in, TIFFTAG_PAGENUMBER, &pg0, &pg1))
            {
                if (tiffcp_pageNum < 0) /* only one input file */
                {
                    TIFFSetField(out, TIFFTAG_PAGENUMBER, pg0, pg1);
                }
                else
                {
                    TIFFSetField(out, TIFFTAG_PAGENUMBER, tiffcp_pageNum++, 0);
                }
            }
        }
    }

    for (p = tags; p < &tags[NTAGS]; p++)
    {
        CopyTag(p->tag, p->count, p->type);
    }

    cf = tiffcp_pickCopyFunc(in, out, bitspersample, samplesperpixel);
    return (cf ? (*cf)(in, out, length, width, samplesperpixel) : FALSE);
}
