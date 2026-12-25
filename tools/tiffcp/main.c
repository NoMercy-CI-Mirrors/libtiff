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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff_tools.h"
#include "tiffcp.h"
#include "tiffio.h"

int main(int argc, char *argv[])
{
    uint16_t defconfig = (uint16_t)-1;
    int outremovable;
    uint16_t deffillorder = 0;
    uint32_t deftilewidth = (uint32_t)-1;
    uint32_t deftilelength = (uint32_t)-1;
    uint32_t defrowsperstrip = (uint32_t)0;
    uint64_t diroff = 0;
    TIFF *in;
    TIFF *out;
    char mode[10];
    char *mp = mode;
    int c;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    *mp++ = 'w';
    *mp = '\0';
    while ((c = getopt(argc, argv, "m:,:b:c:f:l:o:p:r:w:aistBLMC8xh")) != -1)
    {
        switch (c)
        {
            case 'm':
                if (!TIFFToolsParseMemoryLimitMiB(optarg, &tiffcp_maxMalloc))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case ',':
                if (optarg[0] != '=')
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                tiffcp_comma = optarg[1];
                break;
            case 'b': /* this file is bias image subtracted from others */
                if (tiffcp_bias)
                {
                    fputs("Only 1 bias image may be specified\n", stderr);
                    exit(EXIT_FAILURE);
                }
                {
                    uint16_t samples = (uint16_t)-1;
                    char **biasFn = &optarg;
                    tiffcp_bias = tiffcp_openSrcImage(biasFn);
                    if (!tiffcp_bias)
                    {
                        exit(EXIT_FAILURE);
                    }
                    if (TIFFIsTiled(tiffcp_bias))
                    {
                        fputs("Bias image must be organized in strips\n",
                              stderr);
                        exit(EXIT_FAILURE);
                    }
                    TIFFGetField(tiffcp_bias, TIFFTAG_SAMPLESPERPIXEL,
                                 &samples);
                    if (samples != 1)
                    {
                        fputs("Bias image must be monochrome\n", stderr);
                        exit(EXIT_FAILURE);
                    }
                }
                break;
            case 'a': /* append to output */
                mode[0] = 'a';
                break;
            case 'c': /* compression scheme */
                if (!tiffcp_processCompressOptions(optarg))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 'f': /* fill order */
                if (streq(optarg, "lsb2msb"))
                {
                    deffillorder = FILLORDER_LSB2MSB;
                }
                else if (streq(optarg, "msb2lsb"))
                {
                    deffillorder = FILLORDER_MSB2LSB;
                }
                else
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 'i': /* ignore errors */
                tiffcp_ignore = TRUE;
                break;
            case 'l': /* tile length */
                tiffcp_outtiled = TRUE;
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX,
                                          &deftilelength))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 'o': /* initial directory offset */
                if (!tiffcp_ParseOffset(optarg, &diroff))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 'p': /* planar configuration */
                if (streq(optarg, "separate"))
                {
                    defconfig = PLANARCONFIG_SEPARATE;
                }
                else if (streq(optarg, "contig"))
                {
                    defconfig = PLANARCONFIG_CONTIG;
                }
                else
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, &defrowsperstrip))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 's': /* generate stripped output */
                tiffcp_outtiled = FALSE;
                break;
            case 't': /* generate tiled output */
                tiffcp_outtiled = TRUE;
                break;
            case 'w': /* tile width */
                tiffcp_outtiled = TRUE;
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX,
                                          &deftilewidth))
                {
                    tiffcp_usage(EXIT_FAILURE);
                }
                break;
            case 'B':
                if (strlen(mode) < (sizeof(mode) - 1))
                {
                    *mp++ = 'b';
                    *mp = '\0';
                }
                break;
            case 'L':
                if (strlen(mode) < (sizeof(mode) - 1))
                {
                    *mp++ = 'l';
                    *mp = '\0';
                }
                break;
            case 'M':
                if (strlen(mode) < (sizeof(mode) - 1))
                {
                    *mp++ = 'm';
                    *mp = '\0';
                }
                break;
            case 'C':
                if (strlen(mode) < (sizeof(mode) - 1))
                {
                    *mp++ = 'c';
                    *mp = '\0';
                }
                break;
            case '8':
                if (strlen(mode) < (sizeof(mode) - 1))
                {
                    *mp++ = '8';
                    *mp = '\0';
                }
                break;
            case 'x':
                tiffcp_pageInSeq = 1;
                break;
            case 'h':
                tiffcp_usage(EXIT_SUCCESS);
            case '?':
                tiffcp_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (argc - optind < 2)
    {
        tiffcp_usage(EXIT_FAILURE);
    }
    TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
    if (opts == NULL)
    {
        return EXIT_FAILURE;
    }
    TIFFOpenOptionsSetMaxSingleMemAlloc(opts, tiffcp_maxMalloc);
    out = TIFFToolsOpenOutput(argv[argc - 1], mode, opts, &outremovable);
    TIFFOpenOptionsFree(opts);
    if (out == NULL)
    {
        return (EXIT_FAILURE);
    }
    if ((argc - optind) == 2)
    {
        tiffcp_pageNum = -1;
    }
    for (; optind < argc - 1; optind++)
    {
        char *imageCursor = argv[optind];
        in = tiffcp_openSrcImage(&imageCursor);
        if (in == NULL)
        {
            tiffcp_AbandonOutput(out, argv[argc - 1], outremovable);
            return (EXIT_FAILURE);
        }
        if (diroff != 0 && !TIFFSetSubDirectory(in, diroff))
        {
            TIFFError(TIFFFileName(in),
                      "Error, setting subdirectory at %" PRIu64, diroff);
            TIFFClose(in);
            tiffcp_AbandonOutput(out, argv[argc - 1], outremovable);
            return (EXIT_FAILURE);
        }
        for (;;)
        {
            tiffcp_config = defconfig;
            tiffcp_compression = tiffcp_defcompression;
            tiffcp_predictor = tiffcp_defpredictor;
            tiffcp_preset = tiffcp_defpreset;
            tiffcp_fillorder = deffillorder;
            tiffcp_rowsperstrip = defrowsperstrip;
            tiffcp_tilewidth = deftilewidth;
            tiffcp_tilelength = deftilelength;
            tiffcp_g3opts = tiffcp_defg3opts;
            if (!tiffcp_tiffcp(in, out) || !tiffcp_cpWriteDirectory(in, out))
            {
                TIFFClose(in);
                tiffcp_AbandonOutput(out, argv[argc - 1], outremovable);
                return (EXIT_FAILURE);
            }
            if (imageCursor)
            { /* seek next image directory */
                if (!tiffcp_nextSrcImage(in, &imageCursor))
                {
                    break;
                }
            }
            else if (!TIFFReadDirectory(in))
            {
                break;
            }
        }
        TIFFClose(in);
    }

    TIFFClose(out);
    return (EXIT_SUCCESS);
}
