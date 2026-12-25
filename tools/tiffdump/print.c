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

#include "libport.h"
#include "tif_config.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tiffdump.h"
#include "tiffio.h"
#include "tiffiop.h"

static const char bytefmt[] = "%s%#02" PRIx8; /* BYTE */
static const char sbytefmt[] = "%s%" PRId8;   /* SBYTE */
static const char shortfmtd[] = "%s%" PRIu16; /* SHORT */
static const char shortfmth[] = "%s%#" PRIx16;
static const char sshortfmtd[] = "%s%" PRId16; /* SSHORT */
static const char longfmtd[] = "%s%" PRIu32;   /* LONG */
static const char longfmth[] = "%s%#" PRIx32;
static const char slongfmtd[] = "%s%" PRId32; /* SLONG */
static const char slongfmth[] = "%s%#" PRIx32;
static const char ifdfmt[] = "%s%#04" PRIx32;  /* IFD offset */
static const char long8fmt[] = "%s%" PRIu64;   /* LONG8 */
static const char slong8fmt[] = "%s%" PRId64;  /* SLONG8 */
static const char ifd8fmt[] = "%s%#08" PRIx64; /* IFD offset8 */
static const char rationalfmt[] = "%s%g";      /* RATIONAL */
static const char srationalfmt[] = "%s%g";     /* SRATIONAL */
static const char floatfmt[] = "%s%g";         /* FLOAT */
static const char doublefmt[] = "%s%g";        /* DOUBLE */

static const struct tagname
{
    uint16_t tag;
    const char *name;
} tagnames[] = {
    {TIFFTAG_SUBFILETYPE, "SubFileType"},
    {TIFFTAG_OSUBFILETYPE, "OldSubFileType"},
    {TIFFTAG_IMAGEWIDTH, "ImageWidth"},
    {TIFFTAG_IMAGELENGTH, "ImageLength"},
    {TIFFTAG_BITSPERSAMPLE, "BitsPerSample"},
    {TIFFTAG_COMPRESSION, "Compression"},
    {TIFFTAG_PHOTOMETRIC, "Photometric"},
    {TIFFTAG_THRESHHOLDING, "Threshholding"},
    {TIFFTAG_CELLWIDTH, "CellWidth"},
    {TIFFTAG_CELLLENGTH, "CellLength"},
    {TIFFTAG_FILLORDER, "FillOrder"},
    {TIFFTAG_DOCUMENTNAME, "DocumentName"},
    {TIFFTAG_IMAGEDESCRIPTION, "ImageDescription"},
    {TIFFTAG_MAKE, "Make"},
    {TIFFTAG_MODEL, "Model"},
    {TIFFTAG_STRIPOFFSETS, "StripOffsets"},
    {TIFFTAG_ORIENTATION, "Orientation"},
    {TIFFTAG_SAMPLESPERPIXEL, "SamplesPerPixel"},
    {TIFFTAG_ROWSPERSTRIP, "RowsPerStrip"},
    {TIFFTAG_STRIPBYTECOUNTS, "StripByteCounts"},
    {TIFFTAG_MINSAMPLEVALUE, "MinSampleValue"},
    {TIFFTAG_MAXSAMPLEVALUE, "MaxSampleValue"},
    {TIFFTAG_XRESOLUTION, "XResolution"},
    {TIFFTAG_YRESOLUTION, "YResolution"},
    {TIFFTAG_PLANARCONFIG, "PlanarConfig"},
    {TIFFTAG_PAGENAME, "PageName"},
    {TIFFTAG_XPOSITION, "XPosition"},
    {TIFFTAG_YPOSITION, "YPosition"},
    {TIFFTAG_FREEOFFSETS, "FreeOffsets"},
    {TIFFTAG_FREEBYTECOUNTS, "FreeByteCounts"},
    {TIFFTAG_GRAYRESPONSEUNIT, "GrayResponseUnit"},
    {TIFFTAG_GRAYRESPONSECURVE, "GrayResponseCurve"},
    {TIFFTAG_GROUP3OPTIONS, "Group3Options"},
    {TIFFTAG_GROUP4OPTIONS, "Group4Options"},
    {TIFFTAG_RESOLUTIONUNIT, "ResolutionUnit"},
    {TIFFTAG_PAGENUMBER, "PageNumber"},
    {TIFFTAG_COLORRESPONSEUNIT, "ColorResponseUnit"},
    {TIFFTAG_TRANSFERFUNCTION, "TransferFunction"},
    {TIFFTAG_SOFTWARE, "Software"},
    {TIFFTAG_DATETIME, "DateTime"},
    {TIFFTAG_ARTIST, "Artist"},
    {TIFFTAG_HOSTCOMPUTER, "HostComputer"},
    {TIFFTAG_PREDICTOR, "Predictor"},
    {TIFFTAG_WHITEPOINT, "Whitepoint"},
    {TIFFTAG_PRIMARYCHROMATICITIES, "PrimaryChromaticities"},
    {TIFFTAG_COLORMAP, "Colormap"},
    {TIFFTAG_HALFTONEHINTS, "HalftoneHints"},
    {TIFFTAG_TILEWIDTH, "TileWidth"},
    {TIFFTAG_TILELENGTH, "TileLength"},
    {TIFFTAG_TILEOFFSETS, "TileOffsets"},
    {TIFFTAG_TILEBYTECOUNTS, "TileByteCounts"},
    {TIFFTAG_BADFAXLINES, "BadFaxLines"},
    {TIFFTAG_CLEANFAXDATA, "CleanFaxData"},
    {TIFFTAG_CONSECUTIVEBADFAXLINES, "ConsecutiveBadFaxLines"},
    {TIFFTAG_SUBIFD, "SubIFD"},
    {TIFFTAG_INKSET, "InkSet"},
    {TIFFTAG_INKNAMES, "InkNames"},
    {TIFFTAG_NUMBEROFINKS, "NumberOfInks"},
    {TIFFTAG_DOTRANGE, "DotRange"},
    {TIFFTAG_TARGETPRINTER, "TargetPrinter"},
    {TIFFTAG_EXTRASAMPLES, "ExtraSamples"},
    {TIFFTAG_SAMPLEFORMAT, "SampleFormat"},
    {TIFFTAG_SMINSAMPLEVALUE, "SMinSampleValue"},
    {TIFFTAG_SMAXSAMPLEVALUE, "SMaxSampleValue"},
    {TIFFTAG_JPEGPROC, "JPEGProcessingMode"},
    {TIFFTAG_JPEGIFOFFSET, "JPEGInterchangeFormat"},
    {TIFFTAG_JPEGIFBYTECOUNT, "JPEGInterchangeFormatLength"},
    {TIFFTAG_JPEGRESTARTINTERVAL, "JPEGRestartInterval"},
    {TIFFTAG_JPEGLOSSLESSPREDICTORS, "JPEGLosslessPredictors"},
    {TIFFTAG_JPEGPOINTTRANSFORM, "JPEGPointTransform"},
    {TIFFTAG_JPEGTABLES, "JPEGTables"},
    {TIFFTAG_JPEGQTABLES, "JPEGQTables"},
    {TIFFTAG_JPEGDCTABLES, "JPEGDCTables"},
    {TIFFTAG_JPEGACTABLES, "JPEGACTables"},
    {TIFFTAG_YCBCRCOEFFICIENTS, "YCbCrCoefficients"},
    {TIFFTAG_YCBCRSUBSAMPLING, "YCbCrSubsampling"},
    {TIFFTAG_YCBCRPOSITIONING, "YCbCrPositioning"},
    {TIFFTAG_REFERENCEBLACKWHITE, "ReferenceBlackWhite"},
    {TIFFTAG_REFPTS, "IgReferencePoints (Island Graphics)"},
    {TIFFTAG_REGIONTACKPOINT, "IgRegionTackPoint (Island Graphics)"},
    {TIFFTAG_REGIONWARPCORNERS, "IgRegionWarpCorners (Island Graphics)"},
    {TIFFTAG_REGIONAFFINE, "IgRegionAffine (Island Graphics)"},
    {TIFFTAG_MATTEING, "OBSOLETE Matteing (Silicon Graphics)"},
    {TIFFTAG_DATATYPE, "OBSOLETE DataType (Silicon Graphics)"},
    {TIFFTAG_IMAGEDEPTH, "ImageDepth (Silicon Graphics)"},
    {TIFFTAG_TILEDEPTH, "TileDepth (Silicon Graphics)"},
    {32768, "OLD BOGUS Matteing tag"},
    {TIFFTAG_COPYRIGHT, "Copyright"},
    {TIFFTAG_ICCPROFILE, "ICC Profile"},
    {TIFFTAG_JBIGOPTIONS, "JBIG Options"},
    {TIFFTAG_STONITS, "StoNits"},
    {TIFFTAG_GDAL_METADATA, "GDALMetadata"},
    {TIFFTAG_GDAL_NODATA, "GDALNoDataValue"},
};
#define NTAGS (sizeof(tagnames) / sizeof(tagnames[0]))

void tiffdump_PrintTag(FILE *fd, uint16_t tag)
{
    const struct tagname *tp;

    for (tp = tagnames; tp < &tagnames[NTAGS]; tp++)
    {
        if (tp->tag == tag)
        {
            fprintf(fd, "%s (%u)", tp->name, tag);
            return;
        }
    }
    fprintf(fd, "%u (%#x)", tag, tag);
}

void tiffdump_PrintType(FILE *fd, uint16_t type)
{
    static const char *typenames[] = {
        "0",         "BYTE",  "ASCII",     "SHORT",  "LONG",
        "RATIONAL",  "SBYTE", "UNDEFINED", "SSHORT", "SLONG",
        "SRATIONAL", "FLOAT", "DOUBLE",    "IFD",    "14",
        "15",        "LONG8", "SLONG8",    "IFD8"};
#define NTYPES (sizeof(typenames) / sizeof(typenames[0]))

    if (type < NTYPES)
    {
        fprintf(fd, "%s (%u)", typenames[type], type);
    }
    else
    {
        fprintf(fd, "%u (%#x)", type, type);
    }
}
#undef NTYPES

void tiffdump_PrintASCII(FILE *fd, uint32_t cc, const unsigned char *cp)
{
    for (; cc > 0; cc--, cp++)
    {
        const char *tp;

        if (isprint(*cp))
        {
            fputc(*cp, fd);
            continue;
        }
        for (tp = "\tt\bb\rr\nn\vv"; *tp; tp++)
        {
            if ((unsigned char)*tp++ == *cp)
            {
                break;
            }
        }
        if (*tp)
        {
            fprintf(fd, "\\%c", *tp);
        }
        else if (*cp)
        {
            fprintf(fd, "\\%03o", *cp);
        }
        else
        {
            fprintf(fd, "\\0");
        }
    }
}

void tiffdump_PrintData(FILE *fd, uint16_t type, uint32_t count,
                        unsigned char *data)
{
    const char *sep = "";

    /* data is always an allocated copy of the values, so it is aligned:
     * tiffdump_ReadDirectory() copies values stored in the entry into it too.
     */

    switch (type)
    {
        case TIFF_BYTE:
            while (count > 0)
            {
                count--;
                fprintf(fd, bytefmt, sep, *data++);
                sep = " ";
            }
            break;
        case TIFF_SBYTE:
            while (count > 0)
            {
                count--;
                fprintf(fd, sbytefmt, sep, *(char *)data++);
                sep = " ";
            }
            break;
        case TIFF_UNDEFINED:
            while (count > 0)
            {
                count--;
                fprintf(fd, bytefmt, sep, *data++);
                sep = " ";
            }
            break;
        case TIFF_ASCII:
            tiffdump_PrintASCII(fd, count, data);
            break;
        case TIFF_SHORT:
        {
            uint16_t *wp = TIFF_ALIGNED_CAST(uint16_t *, data);
            while (count > 0)
            {
                count--;
                fprintf(fd, tiffdump_hex_mode ? shortfmth : shortfmtd, sep,
                        *wp++);
                sep = " ";
            }
            break;
        }
        case TIFF_SSHORT:
        {
            int16_t *wp = TIFF_ALIGNED_CAST(int16_t *, data);
            while (count > 0)
            {
                count--;
                int16_t val = *wp++;
                if (tiffdump_hex_mode)
                {
                    fprintf(fd, "%s%#x", sep, (unsigned int)val);
                }
                else
                {
                    fprintf(fd, sshortfmtd, sep, val);
                }
                sep = " ";
            }
            break;
        }
        case TIFF_LONG:
        {
            uint32_t *lp = TIFF_ALIGNED_CAST(uint32_t *, data);
            while (count > 0)
            {
                count--;
                fprintf(fd, tiffdump_hex_mode ? longfmth : longfmtd, sep,
                        *lp++);
                sep = " ";
            }
            break;
        }
        case TIFF_SLONG:
        {
            int32_t *lp = TIFF_ALIGNED_CAST(int32_t *, data);
            while (count > 0)
            {
                count--;
                int32_t val = *lp++;
                if (tiffdump_hex_mode)
                {
                    fprintf(fd, slongfmth, sep, (uint32_t)val);
                }
                else
                {
                    fprintf(fd, slongfmtd, sep, val);
                }
                sep = " ";
            }
            break;
        }
        case TIFF_LONG8:
        {
            uint64_t *llp = TIFF_ALIGNED_CAST(uint64_t *, data);
            while (count > 0)
            {
                count--;
                uint64_t val;
                memcpy(&val, llp, sizeof(uint64_t));
                llp++;
                fprintf(fd, long8fmt, sep, val);
                sep = " ";
            }
            break;
        }
        case TIFF_SLONG8:
        {
            int64_t *llp = TIFF_ALIGNED_CAST(int64_t *, data);
            while (count > 0)
            {
                count--;
                int64_t val;
                memcpy(&val, llp, sizeof(int64_t));
                llp++;
                fprintf(fd, slong8fmt, sep, val);
                sep = " ";
            }
            break;
        }
        case TIFF_RATIONAL:
        {
            uint32_t *lp = TIFF_ALIGNED_CAST(uint32_t *, data);
            while (count > 0)
            {
                count--;
                if (lp[1] == 0)
                {
                    if (lp[0] == 0)
                    {
                        fprintf(fd, "%sNan (%" PRIu32 "/%" PRIu32 ")", sep,
                                lp[0], lp[1]);
                    }
                    else
                    {
                        fprintf(fd, "%sInf (%" PRIu32 "/%" PRIu32 ")", sep,
                                lp[0], lp[1]);
                    }
                }
                else
                {
                    fprintf(fd, rationalfmt, sep,
                            (double)lp[0] / (double)lp[1]);
                }
                sep = " ";
                lp += 2;
            }
            break;
        }
        case TIFF_SRATIONAL:
        {
            int32_t *lp = TIFF_ALIGNED_CAST(int32_t *, data);
            while (count > 0)
            {
                count--;
                if (lp[1] == 0)
                {
                    fprintf(fd, "%sNan (%" PRId32 "/%" PRId32 ")", sep, lp[0],
                            lp[1]);
                }
                else
                {
                    fprintf(fd, srationalfmt, sep,
                            (double)lp[0] / (double)lp[1]);
                }
                sep = " ";
                lp += 2;
            }
            break;
        }
        case TIFF_FLOAT:
        {
            float *fp = TIFF_ALIGNED_CAST(float *, data);
            while (count > 0)
            {
                count--;
                fprintf(fd, floatfmt, sep, (double)*fp++);
                sep = " ";
            }
            break;
        }
        case TIFF_DOUBLE:
        {
            double *dp = TIFF_ALIGNED_CAST(double *, data);
            while (count > 0)
            {
                count--;
                fprintf(fd, doublefmt, sep, *dp++);
                sep = " ";
            }
            break;
        }
        case TIFF_IFD:
        {
            uint32_t *lp = TIFF_ALIGNED_CAST(uint32_t *, data);
            while (count > 0)
            {
                count--;
                fprintf(fd, ifdfmt, sep, *lp++);
                sep = " ";
            }
            break;
        }
        case TIFF_IFD8:
        {
            uint64_t *llp = TIFF_ALIGNED_CAST(uint64_t *, data);
            while (count > 0)
            {
                count--;
                fprintf(fd, ifd8fmt, sep, *llp++);
                sep = " ";
            }
            break;
        }
        default:
            break;
    }
}
