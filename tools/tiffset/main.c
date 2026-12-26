/******************************************************************************
 * Project:  libtiff tools
 * Purpose:  Mainline for setting metadata in existing TIFF files.
 * Author:   Frank Warmerdam, warmerdam@pobox.com
 *
 ******************************************************************************
 * Copyright (c) 2000, Frank Warmerdam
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
 ******************************************************************************
 */

#include "tif_config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffset.h"

#ifdef NEED_LIBPORT
#include "libport.h"
#endif

/*
  Visual Studio does not support _fseeki64 and _ftelli64 until the 2005 release.
  Without these interfaces, files over 2GB in size are not supported for
  Windows.
  For MinGW, __MSVCRT_VERSION__ must be at least 0x800 to expose these
  interfaces. The MinGW compiler must support the requested version.  MinGW
  does not distribute the CRT (it is supplied by Microsoft) so the correct CRT
  must be available on the target computer in order for the program to run.
*/
#if defined(_WIN32) && !(defined(_MSC_VER) && _MSC_VER < 1400) &&              \
    !(defined(__MSVCRT_VERSION__) && __MSVCRT_VERSION__ < 0x800)
#define TIFFfseek(stream, offset, whence)                                      \
    _fseeki64(stream, /* __int64 */ offset, whence)
#define TIFFftell(stream) /* __int64 */ _ftelli64(stream)
#pragma message("...... _fseeki64 defined ....")
#else
#define TIFFfseek(stream, offset, whence) fseek(stream, offset, whence)
#define TIFFftell(stream) ftell(stream)
#endif

int main(int argc, char *argv[])
{
    /* On an error, tiffset exits without closing the file, as closing
     * would write out the changes made so far.  Static, so that the
     * abandoned handle is still reachable at exit and is not reported as
     * a leak. */
    static TIFF *tiff;
    int arg_index;

    if (argc < 2)
    {
        tiffset_usage(EXIT_FAILURE);
    }
    /* The last argument is the file, which is opened before the options
     * are processed; so look for a help request, or an option given
     * without a file, first. */
    if (tiffset_IsHelpOption(argv[1]) || tiffset_IsHelpOption(argv[argc - 1]))
    {
        tiffset_usage(EXIT_SUCCESS);
    }
    if (argc == 2 && argv[1][0] == '-' && argv[1][1] != '\0')
    {
        fprintf(stderr, "Missing file name after %s.\n", argv[1]);
        tiffset_usage(EXIT_FAILURE);
    }

    tiff = TIFFOpen(argv[argc - 1], "r+");
    if (tiff == NULL)
    {
        return EXIT_FAILURE;
    }

    for (arg_index = 1; arg_index < argc - 1; arg_index++)
    {
        if (strcmp(argv[arg_index], "-d") == 0 && arg_index < argc - 2)
        {
            arg_index++;
            tdir_t dirn;
            if (!TIFFToolsParseUInt32(argv[arg_index], NULL, 0, UINT32_MAX,
                                      &dirn) ||
                TIFFSetDirectory(tiff, dirn) != 1)
            {
                fprintf(stderr, "Failed to set directory=%s\n",
                        argv[arg_index]);
                return EXIT_FAILURE;
            }
            arg_index++;
        }
        if (strcmp(argv[arg_index], "-sd") == 0 && arg_index < argc - 2)
        {
            arg_index++;
            uint64_t diroff;
            if (!TIFFToolsParseUInt64(argv[arg_index], NULL, 0, UINT64_MAX,
                                      &diroff) ||
                TIFFSetSubDirectory(tiff, diroff) != 1)
            {
                fprintf(stderr, "Failed to set sub directory=%s\n",
                        argv[arg_index]);
                return EXIT_FAILURE;
            }
            arg_index++;
        }
        /* Add unset option to tiffset -- Zach Baker (niquil@niquil.net)
         * 11/14/2012 */
        if (strcmp(argv[arg_index], "-u") == 0 && arg_index < argc - 2)
        {
            const TIFFField *fip;
            const char *tagname;
            arg_index++;
            tagname = argv[arg_index];
            fip = tiffset_GetField(tiff, tagname);
            if (!fip)
            {
                return EXIT_FAILURE;
            }

            if (TIFFUnsetField(tiff, TIFFFieldTag(fip)) != 1)
            {
                fprintf(stderr, "Failed to unset %s\n", TIFFFieldName(fip));
                return EXIT_FAILURE;
            }
            arg_index++;
        }
        else if (strcmp(argv[arg_index], "-s") == 0 && arg_index < argc - 3)
        {
            const TIFFField *fip;
            const char *tagname;

            arg_index++;
            tagname = argv[arg_index];
            fip = tiffset_GetField(tiff, tagname);

            if (!fip)
            {
                return EXIT_FAILURE;
            }

            arg_index++;
            if (TIFFFieldDataType(fip) == TIFF_ASCII)
            {
                if (TIFFFieldPassCount(fip))
                {
                    size_t len;
                    len = strlen(argv[arg_index]) + 1;
                    if (len > UINT16_MAX ||
                        TIFFSetField(tiff, TIFFFieldTag(fip), (uint16_t)len,
                                     argv[arg_index]) != 1)
                    {
                        fprintf(stderr, "Failed to set %s=%s\n",
                                TIFFFieldName(fip), argv[arg_index]);
                        return EXIT_FAILURE;
                    }
                }
                else
                {
                    if (TIFFSetField(tiff, TIFFFieldTag(fip),
                                     argv[arg_index]) != 1)
                    {
                        fprintf(stderr, "Failed to set %s=%s\n",
                                TIFFFieldName(fip), argv[arg_index]);
                        return EXIT_FAILURE;
                    }
                }
            }
            else if (TIFFFieldTag(fip) == TIFFTAG_TRANSFERFUNCTION ||
                     TIFFFieldTag(fip) == TIFFTAG_COLORMAP)
            {
                int used = 0;
                if (!tiffset_SetCurveField(tiff, fip, argv + arg_index,
                                           argc - 1 - arg_index, &used))
                {
                    return EXIT_FAILURE;
                }
                /* Leave arg_index at the last value, which the loop steps
                 * past. */
                arg_index += used - 1;
            }
            else if (TIFFFieldWriteCount(fip) > 0 ||
                     (TIFFFieldWriteCount(fip) == TIFF_VARIABLE &&
                      (TIFFFieldPassCount(fip) ||
                       tiffset_IsSingleValueField(fip))) ||
                     (TIFFFieldWriteCount(fip) == TIFF_VARIABLE2 &&
                      TIFFFieldPassCount(fip)))
            {
                /* TIFF_VARIABLE2 fields, such as "ICC Profile" and
                 * XMLPacket, take a 32-bit count. */
                const int variable =
                    TIFFFieldWriteCount(fip) == TIFF_VARIABLE ||
                    TIFFFieldWriteCount(fip) == TIFF_VARIABLE2;
                int ret = 1;
                int wc;
                const int single = tiffset_IsSingleValueField(fip);
                TagValue v = {0};

                if (variable)
                {
                    int count;
                    /* A 16-bit count, or a 32-bit one, which the arguments
                     * bound well below INT_MAX. */
                    const int max_count =
                        TIFFFieldWriteCount(fip) == TIFF_VARIABLE2 ? INT_MAX
                                                                   : SHRT_MAX;
                    if (!TIFFToolsParseInt(argv[arg_index], NULL, 0, max_count,
                                           &count))
                    {
                        fprintf(stderr, "Invalid count %s for %s tag\n",
                                argv[arg_index], TIFFFieldName(fip));
                        return EXIT_FAILURE;
                    }
                    arg_index++;
                    wc = count;
                }
                else
                {
                    wc = TIFFFieldWriteCount(fip);
                }

                if (wc < 0)
                {
                    fprintf(stderr, "Invalid count %d for %s tag\n", wc,
                            TIFFFieldName(fip));
                    return EXIT_FAILURE;
                }
                /* The values come before the file name. */
                if (argc - 1 - arg_index < wc)
                {
                    fprintf(stderr,
                            "Number of tag values is not enough. "
                            "Expected %d values for %s tag, got %d\n",
                            wc, TIFFFieldName(fip), argc - 1 - arg_index);
                    return EXIT_FAILURE;
                }

                if (single &&
                    !tiffset_ParseSingleValue(fip, argv + arg_index, wc, &v))
                {
                    ret = 0;
                }
                else if (!single && (wc > 1 || variable))
                {
                    int i, size;
                    tmsize_t array_size;
                    void *array;

                    switch (TIFFFieldDataType(fip))
                    {
                        /*
                         * XXX: We can't use TIFFDataWidth()
                         * to determine the space needed to store
                         * the value. For TIFF_RATIONAL values
                         * TIFFDataWidth() returns 8, but we use 4-byte
                         * float to represent rationals.
                         */
                        case TIFF_BYTE:
                        case TIFF_ASCII:
                        case TIFF_SBYTE:
                        case TIFF_UNDEFINED:
                            size = 1;
                            break;

                        case TIFF_SHORT:
                        case TIFF_SSHORT:
                            size = 2;
                            break;

                        case TIFF_LONG:
                        case TIFF_SLONG:
                        case TIFF_FLOAT:
                        case TIFF_RATIONAL:
                        case TIFF_SRATIONAL:
                            size = 4;
                            break;

                        case TIFF_IFD:
                            /* Stored as 64-bit values, like IFD8, when the
                             * field has the IFD8 set/get type, which
                             * TIFFMergeFieldInfo() and unknown tags give. */
                            size = TIFFFieldSetGetSize(fip) == 8 ? 8 : 4;
                            break;

                        case TIFF_LONG8:
                        case TIFF_SLONG8:
                        case TIFF_IFD8:
                        case TIFF_DOUBLE:
                            size = 8;
                            break;
                        case TIFF_NOTYPE:
                        default:
                            size = 1;
                            break;
                    }

                    array_size = _TIFFMultiplySSize(NULL, (tmsize_t)wc, size,
                                                    "tag array size");
                    if (array_size == 0)
                    {
                        fprintf(stderr, "Invalid size for %s tag\n", tagname);
                        return EXIT_FAILURE;
                    }
                    array = tiffset_limitMalloc(array_size);
                    if (!array)
                    {
                        fprintf(stderr, "No space for %s tag\n", tagname);
                        return EXIT_FAILURE;
                    }
                    /* No element is left holding heap contents, even of a
                     * type that is not stored below. */
                    memset(array, 0, (size_t)array_size);

                    for (i = 0; i < wc; i++)
                    {
                        if (!tiffset_ParseTagValue(argv[arg_index + i], fip,
                                                   &v))
                        {
                            _TIFFfree(array);
                            return EXIT_FAILURE;
                        }
                        switch (TIFFFieldDataType(fip))
                        {
                            case TIFF_BYTE:
                            case TIFF_UNDEFINED:
                                ((uint8_t *)array)[i] = (uint8_t)v.u;
                                break;
                            case TIFF_SHORT:
                                ((uint16_t *)array)[i] = (uint16_t)v.u;
                                break;
                            case TIFF_SBYTE:
                                ((int8_t *)array)[i] = (int8_t)v.i;
                                break;
                            case TIFF_SSHORT:
                                ((int16_t *)array)[i] = (int16_t)v.i;
                                break;
                            case TIFF_LONG:
                                ((uint32_t *)array)[i] = (uint32_t)v.u;
                                break;
                            case TIFF_SLONG:
                                ((int32_t *)array)[i] = (int32_t)v.i;
                                break;
                            case TIFF_IFD:
                                if (size == 8)
                                {
                                    ((uint64_t *)array)[i] = v.u;
                                }
                                else
                                {
                                    ((uint32_t *)array)[i] = (uint32_t)v.u;
                                }
                                break;
                            case TIFF_LONG8:
                            case TIFF_IFD8:
                                ((uint64_t *)array)[i] = v.u;
                                break;
                            case TIFF_SLONG8:
                                ((int64_t *)array)[i] = v.i;
                                break;
                            case TIFF_DOUBLE:
                                ((double *)array)[i] = v.d;
                                break;
                            case TIFF_RATIONAL:
                            case TIFF_SRATIONAL:
                            case TIFF_FLOAT:
                                ((float *)array)[i] = (float)v.d;
                                break;
                            case TIFF_NOTYPE:
                            case TIFF_ASCII:
                            default:
                                break;
                        }
                    }

                    if (TIFFFieldPassCount(fip) &&
                        TIFFFieldWriteCount(fip) == TIFF_VARIABLE2)
                    {
                        ret = TIFFSetField(tiff, TIFFFieldTag(fip),
                                           (uint32_t)wc, array);
                    }
                    else if (TIFFFieldPassCount(fip))
                    {
                        ret = TIFFSetField(tiff, TIFFFieldTag(fip), wc, array);
                    }
                    else if (TIFFFieldTag(fip) == TIFFTAG_PAGENUMBER ||
                             TIFFFieldTag(fip) == TIFFTAG_HALFTONEHINTS ||
                             TIFFFieldTag(fip) == TIFFTAG_YCBCRSUBSAMPLING ||
                             TIFFFieldTag(fip) == TIFFTAG_DOTRANGE)
                    {
                        if (TIFFFieldDataType(fip) == TIFF_BYTE)
                        {
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip),
                                               ((uint8_t *)array)[0],
                                               ((uint8_t *)array)[1]);
                        }
                        else if (TIFFFieldDataType(fip) == TIFF_SHORT)
                        {
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip),
                                               ((uint16_t *)array)[0],
                                               ((uint16_t *)array)[1]);
                        }
                    }
                    else
                    {
                        /* An array of a fixed count, such as
                         * ReferenceBlackWhite or WhitePoint: variable
                         * counts without a count argument are refused
                         * above. */
                        ret = TIFFSetField(tiff, TIFFFieldTag(fip), array);
                    }

                    _TIFFfree(array);
                }
                else
                {
                    /* A single-value field has been parsed above. */
                    if (!single &&
                        !tiffset_ParseTagValue(argv[arg_index], fip, &v))
                    {
                        return EXIT_FAILURE;
                    }
                    switch (TIFFFieldDataType(fip))
                    {
                        case TIFF_BYTE:
                        case TIFF_SHORT:
                        case TIFF_UNDEFINED:
                            ret =
                                TIFFSetField(tiff, TIFFFieldTag(fip), (int)v.u);
                            break;
                        case TIFF_SBYTE:
                        case TIFF_SSHORT:
                            ret =
                                TIFFSetField(tiff, TIFFFieldTag(fip), (int)v.i);
                            break;
                        case TIFF_LONG:
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip),
                                               (uint32_t)v.u);
                            break;
                        case TIFF_SLONG:
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip),
                                               (int32_t)v.i);
                            break;
                        case TIFF_IFD:
                            /* The argument width follows the set/get type, as
                             * for the array above. */
                            if (TIFFFieldSetGetSize(fip) == 8)
                            {
                                ret =
                                    TIFFSetField(tiff, TIFFFieldTag(fip), v.u);
                            }
                            else
                            {
                                ret = TIFFSetField(tiff, TIFFFieldTag(fip),
                                                   (uint32_t)v.u);
                            }
                            break;
                        case TIFF_LONG8:
                        case TIFF_IFD8:
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip), v.u);
                            break;
                        case TIFF_SLONG8:
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip), v.i);
                            break;
                        case TIFF_DOUBLE:
                        case TIFF_RATIONAL:
                        case TIFF_SRATIONAL:
                        case TIFF_FLOAT:
                        case TIFF_NOTYPE:
                            /* TIFF_NOTYPE is TIFF_ANY: SMinSampleValue and
                             * SMaxSampleValue, the only such fields that
                             * tiffset_ParseTagValue() accepts. */
                            ret = TIFFSetField(tiff, TIFFFieldTag(fip), v.d);
                            break;
                        case TIFF_ASCII:
                        default:
                            break;
                    }
                }

                if (ret != 1)
                {
                    fprintf(stderr, "Failed to set %s\n", TIFFFieldName(fip));
                    return EXIT_FAILURE;
                }
                /* Leave arg_index at the last value, which the loop steps
                 * past, so that a following option is not skipped. */
                arg_index += wc - 1;
            }
            else
            {
                /* TIFFSetField() takes neither a count nor a single value
                 * for a variable number of values of some fields, and
                 * tiffset does not know what it does take (GrayResponseCurve,
                 * StripOffsets, ...).  Any other field that tiffset cannot
                 * set is refused too, rather than skipped. */
                fprintf(stderr, "tiffset cannot set %s\n", TIFFFieldName(fip));
                return EXIT_FAILURE;
            }
        }
        else if (strcmp(argv[arg_index], "-sf") == 0 && arg_index < argc - 3)
        {
            FILE *fp;
            const TIFFField *fip;
            char *text;
            size_t len;
            int ret;
            int64_t fsize;

            arg_index++;
            fip = tiffset_GetField(tiff, argv[arg_index]);

            if (!fip)
            {
                return EXIT_FAILURE;
            }

            if (TIFFFieldDataType(fip) != TIFF_ASCII)
            {
                fprintf(stderr,
                        "Only ASCII tags can be set from file. "
                        "%s is not ASCII tag.\n",
                        TIFFFieldName(fip));
                return EXIT_FAILURE;
            }

            arg_index++;
            fp = fopen(argv[arg_index], "rt");
            if (fp == NULL)
            {
                fprintf(stderr, "%s: %s\n", argv[arg_index], strerror(errno));
                return EXIT_FAILURE;
            }

            /* Get file size and enlarge it for some space in buffer.
             * Maximum ASCII tag size is limited by uint32_t count.
             */
            TIFFfseek(fp, 0L, SEEK_END);
            fsize = TIFFftell(fp) + 1;
            TIFFfseek(fp, 0L, SEEK_SET);

            /* for x32 tmsize_t is only int32_t. The - 1 is just here to make
             * Coverity Scan happy on 64 bit builds where the condition would
             * be always true otherwise.
             */
            if (fsize > TIFF_TMSIZE_T_MAX - 1 || fsize <= 0)
            {
                fprintf(
                    stderr,
                    "Contents of %s is too large to store in an ASCII tag.\n",
                    argv[arg_index]);
                fclose(fp);
                return EXIT_FAILURE;
            }
            text = (char *)tiffset_limitMalloc((tmsize_t)fsize);
            if (text == NULL)
            {
                fprintf(stderr, "Memory allocation error\n");
                fclose(fp);
                return EXIT_FAILURE;
            }
            len = fread(text, 1, (size_t)(fsize - 1), fp);
            text[len] = '\0';

            fclose(fp);

            if (TIFFFieldPassCount(fip))
            {
                ret =
                    TIFFSetField(tiff, TIFFFieldTag(fip), (uint16_t)len, text);
            }
            else
            {
                ret = TIFFSetField(tiff, TIFFFieldTag(fip), text);
            }
            if (!ret)
            {
                fprintf(stderr, "Failed to set %s from file %s\n",
                        TIFFFieldName(fip), argv[arg_index]);
                _TIFFfree(text);
                return EXIT_FAILURE;
            }

            _TIFFfree(text);
            arg_index++;
        }
        else if (strcmp(argv[arg_index], "-m") == 0)
        {
            arg_index++;
            if (!TIFFToolsParseMemoryLimitMiB(argv[arg_index],
                                              &tiffset_maxMalloc))
            {
                tiffset_usage(EXIT_FAILURE);
            }
        }
        else if (tiffset_IsHelpOption(argv[arg_index]))
        {
            tiffset_usage(EXIT_SUCCESS);
        }
        else
        {
            fprintf(stderr,
                    "Unrecognised option: %s  or too few parameters left "
                    "for this option.\n",
                    argv[arg_index]);
            tiffset_usage(EXIT_FAILURE);
        }
    }

    if (!TIFFRewriteDirectory(tiff))
    {
        /* TIFFRewriteDirectory() has reported the error. */
        return EXIT_FAILURE;
    }
    TIFFClose(tiff);
    return EXIT_SUCCESS;
}
