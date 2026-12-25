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

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiff_tools.h"
#include "tiffcp.h"
#include "tiffio.h"

int tiffcp_outtiled = -1;
uint32_t tiffcp_tilewidth;
uint32_t tiffcp_tilelength;

uint16_t tiffcp_config;
uint16_t tiffcp_compression;
double tiffcp_max_z_error = 0.0;
double tiffcp_jpeg2000_psnr = 0.0;  /* JPEG 2000 target PSNR, 0 for none */
double tiffcp_jpeg2000_ratio = 0.0; /* JPEG 2000 target ratio, 0 for none */
int tiffcp_lerc_version = -1;
uint16_t tiffcp_predictor;
int tiffcp_preset;
uint16_t tiffcp_fillorder;
uint32_t tiffcp_rowsperstrip;
uint32_t tiffcp_g3opts;
int tiffcp_ignore = FALSE; /* if true, ignore read errors */
uint32_t tiffcp_defg3opts = (uint32_t)-1;
int tiffcp_quality = 75; /* JPEG quality */
int tiffcp_jpeg_photometric = PHOTOMETRIC_YCBCR;
uint16_t tiffcp_defcompression = (uint16_t)-1;
uint16_t tiffcp_defpredictor = (uint16_t)-1;
int tiffcp_defpreset = -1;
int tiffcp_subcodec = -1;
int tiffcp_jxl_effort = -1;
double tiffcp_jxl_distance = -1;
double tiffcp_jxl_alpha_distance = -1;

static void processZIPOptions(char *cp)
{
    cp = strchr(cp, ':');
    if (cp)
    {
        do
        {
            cp++;
            if (isdigit((int)*cp))
            {
                if (!TIFFToolsParseSuboptUInt16(cp, 0, UINT16_MAX,
                                                &tiffcp_defpredictor))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 'p')
            {
                if (!TIFFToolsParseSuboptInt(++cp, INT_MIN, INT_MAX,
                                             &tiffcp_defpreset))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 's')
            {
                if (!TIFFToolsParseSuboptInt(++cp, INT_MIN, INT_MAX,
                                             &tiffcp_subcodec))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else
            {
                tiffcp_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
}

static void processLERCOptions(char *cp)
{
    cp = strchr(cp, ':');
    if (cp)
    {
        do
        {
            cp++;
            if (isdigit((int)*cp))
            {
                if (!TIFFToolsParseSuboptDouble(cp, 0, DBL_MAX,
                                                &tiffcp_max_z_error))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 's')
            {
                if (!TIFFToolsParseSuboptInt(++cp, INT_MIN, INT_MAX,
                                             &tiffcp_subcodec))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 'p')
            {
                if (!TIFFToolsParseSuboptInt(++cp, INT_MIN, INT_MAX,
                                             &tiffcp_defpreset))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 'v')
            {
                /* The codec validates the version; -1 means "not given". */
                if (!TIFFToolsParseSuboptInt(++cp, 0, INT_MAX,
                                             &tiffcp_lerc_version))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else
            {
                tiffcp_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
}

static void processJPEG2000Options(char *cp)
{
    /* Each option replaces both targets, so that the last one given
     * decides and a plain "jpeg2000" is lossless. */
    double psnr = 0;
    double ratio = 0;
    cp = strchr(cp, ':');
    if (cp)
    {
        do
        {
            cp++;
            /* The limits are the library's, so that a bad value is
             * reported before any output file is created. */
            if (*cp == 'p')
            {
                if (!TIFFToolsParseSuboptDouble(++cp, 0, 1000, &psnr) ||
                    (psnr > 0 && psnr < 0.01))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 'r')
            {
                if (!TIFFToolsParseSuboptDouble(++cp, 0, 1e9, &ratio) ||
                    (ratio > 0 && ratio <= 1))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else
            {
                tiffcp_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
    if (psnr > 0 && ratio > 0)
    {
        fprintf(stderr,
                "tiffcp: JPEG 2000 PSNR and ratio targets cannot both be "
                "set\n");
        tiffcp_usage(EXIT_FAILURE);
    }
    tiffcp_jpeg2000_psnr = psnr;
    tiffcp_jpeg2000_ratio = ratio;
}

static void processJXLOptions(char *cp)
{
    cp = strchr(cp, ':');
    if (cp)
    {
        do
        {
            cp++;
            if (*cp == 'e')
            {
                if (!TIFFToolsParseSuboptInt(++cp, 1, 9, &tiffcp_jxl_effort))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 'd')
            {
                if (!TIFFToolsParseSuboptDouble(++cp, 0, 15,
                                                &tiffcp_jxl_distance))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (*cp == 'a')
            {
                if (!TIFFToolsParseSuboptDouble(++cp, 0, 15,
                                                &tiffcp_jxl_alpha_distance))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else
            {
                tiffcp_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
}

static void processG3Options(char *cp)
{
    cp = strchr(cp, ':');
    if (cp)
    {
        if (tiffcp_defg3opts == (uint32_t)-1)
        {
            tiffcp_defg3opts = 0;
        }
        do
        {
            cp++;
            if (strneq(cp, "1d", 2))
            {
                tiffcp_defg3opts &= ~(uint32_t)GROUP3OPT_2DENCODING;
            }
            else if (strneq(cp, "2d", 2))
            {
                tiffcp_defg3opts |= GROUP3OPT_2DENCODING;
            }
            else if (strneq(cp, "fill", 4))
            {
                tiffcp_defg3opts |= GROUP3OPT_FILLBITS;
            }
            else
            {
                tiffcp_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
}

int tiffcp_processCompressOptions(char *opt)
{
    if (streq(opt, "none"))
    {
        tiffcp_defcompression = COMPRESSION_NONE;
    }
    else if (streq(opt, "packbits"))
    {
        tiffcp_defcompression = COMPRESSION_PACKBITS;
    }
    /* Before "jpeg", which matches any option with that prefix. */
    else if (strneq(opt, "jpeg2000", 8) && (opt[8] == '\0' || opt[8] == ':'))
    {
        processJPEG2000Options(opt);
        tiffcp_defcompression = COMPRESSION_JP2000;
    }
    else if (strneq(opt, "jpeg", 4))
    {
        char *cp = strchr(opt, ':');

        tiffcp_defcompression = COMPRESSION_JPEG;
        while (cp)
        {
            if (isdigit((int)cp[1]))
            {
                if (!TIFFToolsParseSuboptInt(cp + 1, 0, INT_MAX,
                                             &tiffcp_quality))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
            }
            else if (cp[1] == 'r')
            {
                tiffcp_jpeg_photometric = PHOTOMETRIC_RGB;
            }
            else
            {
                tiffcp_usage(EXIT_FAILURE);
            }

            cp = strchr(cp + 1, ':');
        }
    }
    else if (strneq(opt, "jxl", 3))
    {
        processJXLOptions(opt);
        tiffcp_defcompression = COMPRESSION_JXL_DNG_1_7;
    }
    else if (strneq(opt, "g3", 2))
    {
        processG3Options(opt);
        tiffcp_defcompression = COMPRESSION_CCITTFAX3;
    }
    else if (streq(opt, "g4"))
    {
        tiffcp_defcompression = COMPRESSION_CCITTFAX4;
    }
    else if (strneq(opt, "lzw", 3))
    {
        char *cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffcp_defpredictor))
        {
            tiffcp_usage(EXIT_FAILURE);
        }
        tiffcp_defcompression = COMPRESSION_LZW;
    }
    else if (strneq(opt, "zip", 3))
    {
        processZIPOptions(opt);
        tiffcp_defcompression = COMPRESSION_ADOBE_DEFLATE;
    }
    else if (strneq(opt, "lerc", 4))
    {
        processLERCOptions(opt);
        tiffcp_defcompression = COMPRESSION_LERC;
    }
    else if (strneq(opt, "lzma", 4))
    {
        processZIPOptions(opt);
        tiffcp_defcompression = COMPRESSION_LZMA;
    }
    else if (strneq(opt, "zstd", 4))
    {
        processZIPOptions(opt);
        tiffcp_defcompression = COMPRESSION_ZSTD;
    }
    else if (strneq(opt, "webp", 4))
    {
        processZIPOptions(opt);
        tiffcp_defcompression = COMPRESSION_WEBP;
    }
    else if (strneq(opt, "jbig", 4))
    {
        tiffcp_defcompression = COMPRESSION_JBIG;
    }
    else if (strneq(opt, "sgilog", 6))
    {
        tiffcp_defcompression = COMPRESSION_SGILOG;
    }
    else
    {
        return (0);
    }
    return (1);
}

static const char usage_info[] =
    "Copy, convert, or combine TIFF files\n\n"
    "usage: tiffcp [options] input... output\n"
    "where options are:\n"
    " -a              append to output instead of overwriting\n"
    " -o offset       set initial directory offset\n"
    " -p contig       pack samples contiguously (e.g. RGBRGB...)\n"
    " -p separate     store samples separately (e.g. RRR...GGG...BBB...)\n"
    " -s              write output in strips\n"
    " -t              write output in tiles\n"
    " -x              force the merged tiff pages in sequence\n"
    " -8              write BigTIFF instead of default ClassicTIFF\n"
    " -B              write big-endian instead of native byte order\n"
    " -L              write little-endian instead of native byte order\n"
    " -M              disable use of memory-mapped files\n"
    " -C              disable strip chopping\n"
    " -i              ignore read errors\n"
    " -b file[,#]     bias (dark) monochrome image to be subtracted from all "
    "others\n"
    " -,=%            use % rather than , to separate image #'s (per Note "
    "below)\n"
    " -m size         set maximum memory allocation size (MiB). 0 to disable "
    "limit.\n"
    "\n"
    " -r #            make each strip have no more than # rows\n"
    " -w #            set output tile width (pixels)\n"
    " -l #            set output tile length (pixels)\n"
    "\n"
    " -f lsb2msb      force lsb-to-msb FillOrder for output\n"
    " -f msb2lsb      force msb-to-lsb FillOrder for output\n"
    "\n"
#ifdef LZW_SUPPORT
    " -c lzw[:opts]   compress output with Lempel-Ziv & Welch encoding\n"
    /* "    LZW options:" */
    "    #            set predictor value\n"
    "    For example, -c lzw:2 for LZW-encoded data with horizontal "
    "differencing\n"
#endif
#ifdef ZIP_SUPPORT
    " -c zip[:opts]   compress output with deflate encoding\n"
    /* "    Deflate (ZIP) options:", */
    "    #            set predictor value\n"
    "    p#           set compression level (preset)\n"
    "    For example, -c zip:3:p9 for maximum compression level and floating\n"
    "                 point predictor.\n"
#endif
#if defined(ZIP_SUPPORT) && defined(LIBDEFLATE_SUPPORT)
    "    s#           set subcodec: 0=zlib, 1=libdeflate (default 1)\n"
/* "                 (only for Deflate/ZIP)", */
#endif
#ifdef LERC_SUPPORT
    " -c lerc[:opts]  compress output with LERC encoding\n"
    /* "    LERC options:", */
    "    #            set max_z_error value\n"
    "    p#           set compression level (preset)\n"
    "    v#           set Lerc2 version: 2 to 6 (default 4)\n"
#ifdef ZSTD_SUPPORT
    "    s#           set subcodec: 0=none, 1=deflate, 2=zstd (default 0)\n"
    "    For example, -c lerc:0.5:s2:p22 for max_z_error 0.5,\n"
    "    zstd additional compression with maximum compression level.\n"
#else
    "    s#           set subcodec: 0=none, 1=deflate (default 0)\n"
    "    For example, -c lerc:0.5:s1:p12 for max_z_error 0.5,\n"
    "    deflate additional compression with maximum compression level.\n"
#endif
#endif
#ifdef LZMA_SUPPORT
    " -c lzma[:opts]  compress output with LZMA2 encoding\n"
    /* "    LZMA options:", */
    "    #            set predictor value\n"
    "    p#           set compression level (preset)\n"
#endif
#ifdef ZSTD_SUPPORT
    " -c zstd[:opts]  compress output with ZSTD encoding\n"
    /* "    ZSTD options:", */
    "    #            set predictor value\n"
    "    p#           set compression level (preset)\n"
#endif
#ifdef WEBP_SUPPORT
    " -c webp[:opts]  compress output with WEBP encoding\n"
    /* "    WEBP options:", */
    "    p#           set lossy quality level (1-99, default 75)\n"
    "    p100         use lossless compression\n"
#endif
    ;

/* usage split into 2 parts to remain below 4095 characters */
static const char usage_info2[] =
#ifdef JPEG_SUPPORT
    " -c jpeg[:opts]  compress output with JPEG encoding\n"
    /* "    JPEG options:", */
    "    #            set compression quality level (0-100, default 75)\n"
    "    r            output color image as RGB rather than YCbCr\n"
    "    For example, -c jpeg:r:50 for JPEG-encoded RGB with 50% comp. "
    "quality\n"
#endif
#ifdef JPEG2000_SUPPORT
    " -c jpeg2000[:opts]\n"
    "                 compress output with JPEG 2000 encoding\n"
    "    p#           target PSNR in dB, 0.01 to 1000 (lossy), or 0 for none\n"
    "    r#           target compression ratio, over 1 to 1e9 (lossy), or 0\n"
    "                 for none\n"
    "    At most one of p and r may be non-zero; with neither, the output is\n"
    "    lossless.\n"
#endif
#ifdef JXL_SUPPORT
    " -c jxl[:opts]\n"
    "                 compress output with JPEG-XL encoding\n"
    "    e#           level of effort (1-9, default 5)\n"
    "    d#           distance level for lossy compression\n"
    "                 (0-15, lower value = higher quality).\n"
    "    a#           distance level for lossy compression of alpha channel\n"
    "                 (0-15, lower value = higher quality).\n"
#endif
#ifdef JBIG_SUPPORT
    " -c jbig         compress output with ISO JBIG encoding\n"
#endif
#ifdef PACKBITS_SUPPORT
    " -c packbits     compress output with packbits encoding\n"
#endif
#ifdef CCITT_SUPPORT
    " -c g3[:opts]    compress output with CCITT Group 3 encoding\n"
    /* "    CCITT Group 3 options:", */
    "    1d           use default CCITT Group 3 1D-encoding\n"
    "    2d           use optional CCITT Group 3 2D-encoding\n"
    "    fill         byte-align EOL codes\n"
    "    For example, -c g3:2d:fill for G3-2D-encoded data with byte-aligned "
    "EOLs\n"
    " -c g4           compress output with CCITT Group 4 encoding\n"
#endif
#ifdef LOGLUV_SUPPORT
    " -c sgilog       compress output with SGILOG encoding\n"
#endif
#if defined(LZW_SUPPORT) || defined(ZIP_SUPPORT) || defined(LZMA_SUPPORT) ||   \
    defined(ZSTD_SUPPORT) || defined(WEBP_SUPPORT) || defined(JPEG_SUPPORT) || \
    defined(JBIG_SUPPORT) || defined(PACKBITS_SUPPORT) ||                      \
    defined(CCITT_SUPPORT) || defined(LOGLUV_SUPPORT) ||                       \
    defined(LERC_SUPPORT) || defined(JPEG2000_SUPPORT)
    " -c none         use no compression algorithm on output\n"
#endif
    "\n"
    "Note that input filenames may be of the form filename,x,y,z\n"
    "where x, y, and z specify image numbers in the filename to copy.\n"
    "example: tiffcp -b esp.tif,1 esp.tif,0 test.tif\n"
    "    subtract 2nd image in esp.tif from 1st yielding result test.tif\n";

void tiffcp_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s%s", usage_info, usage_info2);
    exit(code);
}
