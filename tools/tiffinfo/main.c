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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_STRINGS_H
#include <strings.h>
#endif

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff_tools.h"
#include "tiffinfo.h"
#include "tiffiop.h"

int main(int argc, char *argv[])
{
    int dirnum = -1, multiplefiles, c;
    uint16_t order = 0;
    TIFF *tif;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif
    long flags = 0;
    uint64_t diroff = 0;
    int chopstrips = 0; /* disable strip chopping */
    int warn_about_unknown_tags = FALSE;
    long v;
    int prev_optind = optind;
    int arg_index = 0;    /* argv index of the current option letter */
    int more_letters = 0; /* letters remain in argv[arg_index] */
    int in_dirnum = 0;    /* the previous option was a digit of -# */

    while ((c = getopt(argc, argv, "A:f:o:M:cdDjirswz0123456789hW")) != -1)
    {
        int continue_dirnum = in_dirnum;

        /* getopt() advances optind only after the last option letter of an
         * argument, so optind equals the index of the current argument while
         * letters remain.  When a new argument starts, a permuting getopt()
         * (glibc) may first skip operands, so find the argument by skipping
         * non-option arguments from the previous optind, as getopt() does.
         * Within one argument, getopt() neither skips nor permutes. */
        if (!more_letters)
        {
            arg_index = prev_optind;
            while (arg_index < argc &&
                   !(argv[arg_index][0] == '-' && argv[arg_index][1] != '\0'))
            {
                arg_index++;
            }
        }
        more_letters = (optind == arg_index);
        prev_optind = optind;
        in_dirnum = 0;
        switch (c)
        {
            case '0':
            case '1':
            case '2':
            case '3':
            case '4':
            case '5':
            case '6':
            case '7':
            case '8':
            case '9':
                /* getopt() returns the digits of -# one at a time: build up
                 * the directory number from consecutive digits. */
                if (!continue_dirnum)
                {
                    dirnum = 0;
                }
                if (dirnum > ((long)TIFF_MAX_DIR_COUNT - 1 - (c - '0')) / 10)
                {
                    fprintf(stderr,
                            "tiffinfo: Directory number is too large "
                            "(maximum %ld).\n",
                            (long)TIFF_MAX_DIR_COUNT - 1);
                    exit(EXIT_FAILURE);
                }
                dirnum = dirnum * 10 + (c - '0');
                in_dirnum = more_letters;
                break;
            case 'd':
                tiffinfo_showdata++;
                TIFF_FALLTHROUGH;
            case 'D':
                tiffinfo_readdata++;
                break;
            case 'c':
                flags |= TIFFPRINT_COLORMAP | TIFFPRINT_CURVES;
                break;
            case 'f': /* fill order */
                if (streq(optarg, "lsb2msb"))
                {
                    order = FILLORDER_LSB2MSB;
                }
                else if (streq(optarg, "msb2lsb"))
                {
                    order = FILLORDER_MSB2LSB;
                }
                else
                {
                    tiffinfo_usage(EXIT_FAILURE);
                }
                break;
            case 'i':
                tiffinfo_stoponerr = 0;
                break;
            case 'A':
                if (!TIFFToolsParseMemoryLimitMiB(optarg,
                                                  &tiffinfo_maxCumulatedMalloc))
                {
                    tiffinfo_usage(EXIT_FAILURE);
                }
                break;
            case 'M':
                if (!TIFFToolsParseMemoryLimitMiB(optarg, &tiffinfo_maxMalloc))
                {
                    tiffinfo_usage(EXIT_FAILURE);
                }
                break;
            case 'o':
                v = strtol(optarg, NULL, 0);
                if (v < 0)
                {
                    tiffinfo_usage(EXIT_FAILURE);
                }
                diroff = (unsigned long)v;
                break;
            case 'j':
                /* TIFFPRINT_JPEGDCTABLES has the same value as
                 * TIFFPRINT_JPEGACTABLES, so this prints all of the tables. */
                flags |= TIFFPRINT_JPEGQTABLES | TIFFPRINT_JPEGACTABLES;
                break;
            case 'r':
                tiffinfo_rawdata = 1;
                break;
            case 's':
                flags |= TIFFPRINT_STRIPS;
                break;
            case 'w':
                tiffinfo_showwords = 1;
                break;
            case 'z':
                chopstrips = 1;
                break;
            case 'h':
                tiffinfo_usage(EXIT_SUCCESS);
            case 'W':
                warn_about_unknown_tags = TRUE;
                break;
            case '?':
                tiffinfo_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (optind >= argc)
    {
        tiffinfo_usage(EXIT_FAILURE);
    }

    tiffinfo_old_error_handler =
        TIFFSetErrorHandler(tiffinfo_PrivateErrorHandler);

    multiplefiles = (argc - optind > 1);
    for (; optind < argc; optind++)
    {
        if (multiplefiles)
        {
            printf("File %s:\n", argv[optind]);
        }
        TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
        if (opts == NULL)
        {
            tiffinfo_status = EXIT_FAILURE;
            break;
        }
        TIFFOpenOptionsSetMaxSingleMemAlloc(opts, tiffinfo_maxMalloc);
        TIFFOpenOptionsSetMaxCumulatedMemAlloc(opts,
                                               tiffinfo_maxCumulatedMalloc);
        TIFFOpenOptionsSetWarnAboutUnknownTags(opts, warn_about_unknown_tags);
        tif = TIFFOpenExt(argv[optind], chopstrips ? "rC" : "rc", opts);
        TIFFOpenOptionsFree(opts);
        if (tif != NULL)
        {
            if (dirnum != -1)
            {
                if (TIFFSetDirectory(tif, (tdir_t)dirnum))
                {
                    tiffinfo_tiffinfo(tif, order, flags, 1);
                }
                else
                {
                    fprintf(stderr,
                            "tiffinfo: %s: Directory %d does not exist or "
                            "cannot be read.\n",
                            argv[optind], dirnum);
                    tiffinfo_status = EXIT_FAILURE;
                }
            }
            else if (diroff != 0)
            {
                if (TIFFSetSubDirectory(tif, diroff))
                {
                    tiffinfo_tiffinfo(tif, order, flags, 1);
                }
                else
                {
                    fprintf(stderr,
                            "tiffinfo: %s: Cannot read directory at offset "
                            "%" PRIu64 ".\n",
                            argv[optind], diroff);
                    tiffinfo_status = EXIT_FAILURE;
                }
            }
            else
            {
                do
                {
                    toff_t offset = 0;
                    tdir_t curdir = TIFFCurrentDirectory(tif);
                    printf("=== TIFF directory %u ===\n", curdir);
                    tiffinfo_tiffinfo(tif, order, flags, 1);
                    if (TIFFGetField(tif, TIFFTAG_EXIFIFD, &offset))
                    {
                        printf("--- EXIF directory within directory %u \n",
                               curdir);
                        if (TIFFReadEXIFDirectory(tif, offset))
                        {
                            tiffinfo_tiffinfo(tif, order, flags, 0);
                            /*-- Go back to previous directory, (directory is
                             * reloaded from file!) */
                            TIFFSetDirectory(tif, curdir);
                        }
                    }
                    if (TIFFGetField(tif, TIFFTAG_GPSIFD, &offset))
                    {
                        printf("--- GPS directory within directory %u \n",
                               curdir);
                        if (TIFFReadGPSDirectory(tif, offset))
                        {
                            tiffinfo_tiffinfo(tif, order, flags, 0);
                            TIFFSetDirectory(tif, curdir);
                        }
                    }
                    /*-- Check for SubIFDs --*/
                    uint16_t nCount;
                    void *vPtr;
                    uint64_t *subIFDoffsets = NULL;
                    if (TIFFGetField(tif, TIFFTAG_SUBIFD, &nCount, &vPtr) &&
                        nCount > 0)
                    {
                        tmsize_t subIFDoffsets_size = _TIFFMultiplySSize(
                            tif, nCount, sizeof(uint64_t), "SubIFD offsets");
                        if (subIFDoffsets_size == 0)
                        {
                            break;
                        }
                        /* Not _TIFFCheckMalloc(): under the -A budget it
                         * returns a block that only libtiff can free. */
                        if (tiffinfo_maxMalloc != 0 &&
                            subIFDoffsets_size > tiffinfo_maxMalloc)
                        {
                            tiffinfo_MemoryLimitExceeded(subIFDoffsets_size);
                        }
                        else
                        {
                            subIFDoffsets =
                                (uint64_t *)_TIFFmalloc(subIFDoffsets_size);
                        }
                        if (subIFDoffsets != NULL)
                        {
                            memcpy(subIFDoffsets, vPtr,
                                   (size_t)subIFDoffsets_size);
                            printf("--- SubIFD image descriptor tag within "
                                   "TIFF directory %u with array of %d "
                                   "SubIFD chains ---\n",
                                   curdir, nCount);
                            for (int i = 0; i < nCount; i++)
                            {
                                offset = subIFDoffsets[i];
                                int s = 0;
                                if (TIFFSetSubDirectory(tif, offset))
                                {
                                    /* print info and check for SubIFD chain
                                     */
                                    do
                                    {
                                        printf("--- SubIFD %d of chain %d "
                                               "at offset 0x%" PRIx64
                                               " (%" PRIu64 "):\n",
                                               s, i, offset, offset);
                                        tiffinfo_tiffinfo(tif, order, flags, 0);
                                        s++;
                                    } while (TIFFReadDirectory(tif));
                                }
                            }
                            TIFFSetDirectory(tif, curdir);
                            _TIFFfree(subIFDoffsets);
                            subIFDoffsets = NULL;
                        }
                        else
                        {
                            fprintf(stderr,
                                    "Error: Could not allocate memory for "
                                    "SubIFDs list. SubIFDs not parsed.\n");
                            tiffinfo_status = EXIT_FAILURE;
                        }
                    }
                    printf("\n");
                } while (TIFFReadDirectory(tif));
            }
            TIFFClose(tif);
        }
    }
    return (tiffinfo_status);
}
