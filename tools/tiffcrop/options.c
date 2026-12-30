/* tiffcrop.c -- a port of tiffcp.c extended to include manipulations of
 * the image data through additional options listed below
 *
 * Original code:
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 * Additions (c) Richard Nolde 2006-2010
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
 * IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS OR ANY OTHER COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL
 * DAMAGES OF ANY KIND, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND
 * ON ANY THEORY OF LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE
 * OR PERFORMANCE OF THIS SOFTWARE.
 */

#include "libport.h"
#include "tif_config.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff_tools.h"
#include "tiffcrop.h"
#include "tiffio.h"
#include "tiffiop.h"

static int processCompressOptions(char *);
static int get_page_geometry(char *, struct pagedef *);
static void BadNumber(const char *what, const char *arg)
    TIFF_ATTRIBUTE((__noreturn__));

/* To avoid mode buffer overflow */
#define MAX_MODESTRING_LEN 9

#define MAX_PAPERNAMES                                                         \
    (sizeof(PaperTable) / sizeof(PaperTable[0])) /* was 49                     \
                                                  */
#define MAX_PAPERNAME_LENGTH 15

struct paperdef
{
    char name[MAX_PAPERNAME_LENGTH];
    double width;
    double length;
    double asratio;
};

/* European page sizes corrected from update sent by
 * thomas . jarosch @ intra2net . com on 5/7/2010
 * Paper Size       Width   Length  Aspect Ratio */
static const struct paperdef PaperTable[/*MAX_PAPERNAMES*/] = {
    {"default", 8.500, 14.000, 0.607},
    {"pa4", 8.264, 11.000, 0.751},
    {"letter", 8.500, 11.000, 0.773},
    {"legal", 8.500, 14.000, 0.607},
    {"half-letter", 8.500, 5.514, 1.542},
    {"executive", 7.264, 10.528, 0.690},
    {"tabloid", 11.000, 17.000, 0.647},
    {"11x17", 11.000, 17.000, 0.647},
    {"ledger", 17.000, 11.000, 1.545},
    {"archa", 9.000, 12.000, 0.750},
    {"archb", 12.000, 18.000, 0.667},
    {"archc", 18.000, 24.000, 0.750},
    {"archd", 24.000, 36.000, 0.667},
    {"arche", 36.000, 48.000, 0.750},
    {"csheet", 17.000, 22.000, 0.773},
    {"dsheet", 22.000, 34.000, 0.647},
    {"esheet", 34.000, 44.000, 0.773},
    {"superb", 11.708, 17.042, 0.687},
    {"commercial", 4.139, 9.528, 0.434},
    {"monarch", 3.889, 7.528, 0.517},
    {"envelope-dl", 4.333, 8.681, 0.499},
    {"envelope-c5", 6.389, 9.028, 0.708},
    {"europostcard", 4.139, 5.833, 0.710},
    {"a0", 33.110, 46.811, 0.707},
    {"a1", 23.386, 33.110, 0.706},
    {"a2", 16.535, 23.386, 0.707},
    {"a3", 11.693, 16.535, 0.707},
    {"a4", 8.268, 11.693, 0.707},
    {"a5", 5.827, 8.268, 0.705},
    {"a6", 4.134, 5.827, 0.709},
    {"a7", 2.913, 4.134, 0.705},
    {"a8", 2.047, 2.913, 0.703},
    {"a9", 1.457, 2.047, 0.712},
    {"a10", 1.024, 1.457, 0.703},
    {"b0", 39.370, 55.669, 0.707},
    {"b1", 27.835, 39.370, 0.707},
    {"b2", 19.685, 27.835, 0.707},
    {"b3", 13.898, 19.685, 0.706},
    {"b4", 9.843, 13.898, 0.708},
    {"b5", 6.929, 9.843, 0.704},
    {"b6", 4.921, 6.929, 0.710},
    {"c0", 36.102, 51.063, 0.707},
    {"c1", 25.512, 36.102, 0.707},
    {"c2", 18.031, 25.512, 0.707},
    {"c3", 12.756, 18.031, 0.707},
    {"c4", 9.016, 12.756, 0.707},
    {"c5", 6.378, 9.016, 0.707},
    {"c6", 4.488, 6.378, 0.704},
    {"", 0.000, 0.000, 1.000}};

/* globals */
int tiffcrop_outtiled = -1;
uint32_t tiffcrop_rowsperstrip = 0;
int tiffcrop_ignore = FALSE; /* if true, ignore read errors */
uint32_t tiffcrop_defg3opts = UINT32_MAX;
int tiffcrop_quality = 100;      /* JPEG quality */
int tiffcrop_jpegcolormode = -1; /* means YCbCr or to not convert */
uint16_t tiffcrop_defcompression = (uint16_t)-1;
uint16_t tiffcrop_defpredictor = (uint16_t)-1;

/* End function declarations */
/* Functions derived in whole or in part from tiffcp */
/* The following functions are taken largely intact from tiffcp */

#define DEFAULT_MAX_MALLOC (256 * 1024 * 1024)

/* malloc size limit (in bytes)
 * disabled when set to 0 */
tmsize_t tiffcrop_maxMalloc = DEFAULT_MAX_MALLOC;

/**
 * This custom malloc function enforce a maximum allocation size
 */
void *tiffcrop_limitMalloc(tmsize_t s)
{
    if (s < 0 || (tiffcrop_maxMalloc && (s > tiffcrop_maxMalloc)))
    {
        fprintf(stderr,
                "MemoryLimitError: allocation of %" PRIu64
                " bytes is forbidden. Limit is %" PRIu64 ".\n",
                (uint64_t)s, (uint64_t)tiffcrop_maxMalloc);
        fprintf(stderr, "                  use -k option to change limit.\n");
        return NULL;
    }
    return _TIFFmalloc(s);
}

/* Note: Usage info split into multiple chunks to avoid C99 length limit of 4095
 * chars */
static const char usage_info1[] =
    "Copy, crop, convert, extract, and/or process TIFF files\n\n"
    "usage: tiffcrop [options] source1 ... sourceN  destination\n"
    "where options are:\n"
    " -h       Print this syntax listing\n"
    " -v       Print tiffcrop version identifier and last revision date\n"
    " \n"
    " -a       Append to output instead of overwriting\n"
    " -B       Force output to be written with Big - Endian byte order.\n"
    " -L       Force output to be written with Little-Endian byte order.\n"
    " -M       Suppress the use of memory-mapped files when reading images.\n"
    " -C       Suppress the use of \"strip chopping\" when reading images that "
    "have a single strip/tile of uncompressed data.\n"
    " \n"
    " -d offset     Set initial directory offset, counting first image as one, "
    "not zero\n"
    " -p contig     Pack samples contiguously (e.g. RGBRGB...)\n"
    " -p separate   Store samples separately (e.g. RRR...GGG...BBB...)\n"
    " -s       Write output in strips\n"
    " -t       Write output in tiles\n"
    " -i       Ignore read errors\n"
    " -k size  Set the memory allocation limit in MiB. 0 to disable limit\n"
    " \n"
    " -r #     Make each strip have no more than # rows\n"
    " -w #     Set output tile width (pixels)\n"
    " -l #     Set output tile length (pixels)\n"
    " \n"
    " -f lsb2msb     Force lsb-to-msb FillOrder for output\n"
    " -f msb2lsb     Force msb-to-lsb FillOrder for output\n"
    "\n"
#ifdef LZW_SUPPORT
    " -c lzw[:opts]  Compress output with Lempel-Ziv & Welch encoding\n"
    /* "    LZW options:\n" */
    "    #        Set predictor value\n"
    "    For example, -c lzw:2 for LZW-encoded data with horizontal "
    "differencing\n"
#endif
#ifdef ZIP_SUPPORT
    " -c zip[:opts]  Compress output with deflate encoding\n"
    /* "          Deflate (ZIP) options:\n" */
    "    #        Set predictor value\n"
#endif
#ifdef JPEG_SUPPORT
    " -c jpeg[:opts] Compress output with JPEG encoding\n"
    /* "    JPEG options:\n" */
    "    #        Set compression quality level (0-100, default 100)\n"
    "    raw      Output same colorspace image as input\n"
    "    rgb      Output color image as RGB (default is YCbCr)\n"
    "    For example, -c jpeg:raw:50 for JPEG-encoded with 50% comp. "
    "quality and the same colorspace\n"
#endif
#ifdef PACKBITS_SUPPORT
    " -c packbits Compress output with packbits encoding\n"
#endif
#ifdef CCITT_SUPPORT
    " -c g3[:opts] Compress output with CCITT Group 3 encoding\n"
    /* "    CCITT Group 3 options:\n" */
    "    1d        Use default CCITT Group 3 1D-encoding\n"
    "    2d        Use optional CCITT Group 3 2D-encoding\n"
    "    fill      Byte-align EOL codes\n"
    "    For example, -c g3:2d:fill for G3-2D-encoded data with byte-aligned "
    "EOLs\n"
    " -c g4        Compress output with CCITT Group 4 encoding\n"
#endif
#if defined(LZW_SUPPORT) || defined(ZIP_SUPPORT) || defined(JPEG_SUPPORT) ||   \
    defined(PACKBITS_SUPPORT) || defined(CCITT_SUPPORT)
    " -c none      Use no compression algorithm on output\n"
#endif
    "\n";

static const char usage_info2[] =
    "Page and selection options:\n"
    " -N odd|even|#,#-#,#|last         sequences and ranges of images within "
    "file to process\n"
    "             The words odd or even may be used to specify all odd or even "
    "numbered images.\n"
    "             The word last may be used in place of a number in the "
    "sequence to indicate.\n"
    "             The final image in the file without knowing how many images "
    "there are.\n"
    "             Numbers are counted from one even though TIFF IFDs are "
    "counted from zero.\n"
    "\n"
    " -E t|l|r|b  edge to use as origin for width and length of crop region\n"
    " -U units    [in, cm, px ] inches, centimeters or pixels\n"
    " \n"
    " -m #,#,#,#  margins from edges for selection: top, left, bottom, right "
    "separated by commas\n"
    " -X #        horizontal dimension of region to extract expressed in "
    "current units\n"
    " -Y #        vertical dimension of region to extract expressed in current "
    "units\n"
    " -Z #:#,#:#  zones of the image designated as position X of Y,\n"
    "             eg 1:3 would be first of three equal portions measured from "
    "reference edge\n"
    " -z x1,y1,x2,y2:...:xN,yN,xN+1,yN+1\n"
    "             regions of the image designated by upper left and lower "
    "right coordinates\n"
    "\n";

static const char usage_info3[] =
    "Export grouping options:\n"
    " -e c|d|i|m|s    export mode for images and selections from input "
    "images.\n"
    "                 When exporting a composite image from multiple zones or "
    "regions\n"
    "                 (combined and image modes), the selections must have "
    "equal sizes\n"
    "                 for the axis perpendicular to the edge specified with "
    "-E.\n"
    "    c|combined   All images and selections are written to a single file "
    "(default).\n"
    "                 with multiple selections from one image combined into a "
    "single image.\n"
    "    d|divided    All images and selections are written to a single file\n"
    "                 with each selection from one image written to a new "
    "image.\n"
    "    i|image      Each input image is written to a new file (numeric "
    "filename sequence)\n"
    "                 with multiple selections from the image combined into "
    "one image.\n"
    "    m|multiple   Each input image is written to a new file (numeric "
    "filename sequence)\n"
    "                 with each selection from the image written to a new "
    "image.\n"
    "    s|separated  Individual selections from each image are written to "
    "separate files.\n"
    "\n"
    "Output options:\n"
    " -H #        Set horizontal resolution of output images to #\n"
    " -V #        Set vertical resolution of output images to #\n"
    " -J #        Set horizontal margin of output page to # expressed in "
    "current units\n"
    "             when sectioning image into columns x rows using the -S "
    "cols:rows option\n"
    " -K #        Set verticalal margin of output page to # expressed in "
    "current units\n"
    "             when sectioning image into columns x rows using the -S "
    "cols:rows option\n"
    " \n"
    " -O orient    orientation for output image, portrait, landscape, auto\n"
    " -P page      page size for output image segments, eg letter, legal, "
    "tabloid, etc\n"
    "              use #.#x#.# to specify a custom page size in the currently "
    "defined units\n"
    "              where #.# represents the width and length\n"
    " -S cols:rows Divide the image into equal sized segments using cols "
    "across and rows down.\n"
    "\n"
    " -F hor|vert|both\n"
    "             flip (mirror) image or region horizontally, vertically, or "
    "both\n"
    " -R #        [90,180,or 270] degrees clockwise rotation of image or "
    "extracted region\n"
    " -I [black|white|data|both]\n"
    "             invert color space, eg dark to light for bilevel and "
    "grayscale images\n"
    "             If argument is white or black, set the "
    "PHOTOMETRIC_INTERPRETATION \n"
    "             tag to MinIsBlack or MinIsWhite without altering the image "
    "data\n"
    "             If the argument is data or both, the image data are "
    "modified:\n"
    "             both inverts the data and the PHOTOMETRIC_INTERPRETATION "
    "tag,\n"
    "             data inverts the data but not the PHOTOMETRIC_INTERPRETATION "
    "tag\n"
    "\n";

static const char usage_info4[] =
    "-D opt1:value1,opt2:value2,opt3:value3:opt4:value4\n"
    "             Debug/dump program progress and/or data to non-TIFF files.\n"
    "             Options include the following and must be joined as a comma\n"
    "             separate list. The use of this option is generally limited "
    "to\n"
    "             program debugging and development of future options.\n"
    "\n"
    "   debug:N   Display limited program progress indicators where larger N\n"
    "             increase the level of detail. Note: Tiffcrop may be compiled "
    "with\n"
    "             -DDEVELMODE to enable additional very low level debug "
    "reporting.\n"
    "\n"
    "   Format:txt|raw  Format any logged data as ASCII text or raw binary \n"
    "             values. ASCII text dumps include strings of ones and zeroes\n"
    "             representing the binary values in the image data plus "
    "identifying headers.\n"
    "\n"
    "   level:N   Specify the level of detail presented in the dump files.\n"
    "             This can vary from dumps of the entire input or output image "
    "data to dumps\n"
    "             of data processed by specific functions. Current range of "
    "levels is 1 to 3.\n"
    "\n"
    "   input:full-path-to-directory/input-dumpname\n"
    "\n"
    "   output:full-path-to-directory/output-dumpnaem\n"
    "\n"
    "             When dump files are being written, each image will be "
    "written to a separate\n"
    "             file with the name built by adding a numeric sequence value "
    "to the dumpname\n"
    "             and an extension of .txt for ASCII dumps or .bin for binary "
    "dumps.\n"
    "\n"
    "             The four debug/dump options are independent, though it makes "
    "little sense to\n"
    "             specify a dump file without specifying a detail level.\n"
    "\n"
    "Note 1:      The (-X|-Y), -Z, -z and -S options are mutually exclusive.\n"
    "             In no case should the options be applied to a given "
    "selection successively.\n"
    "\n"
    "Note 2:      Any of the -X, -Y, -Z and -z options together with other "
    "PAGE_MODE_x options\n"
    "             such as - H, -V, -P, -J or -K are not supported and may "
    "cause buffer overflows.\n"
    "\n";

static void processG3Options(char *cp)
{
    cp = strchr(cp, ':');
    if (cp)
    {
        if (tiffcrop_defg3opts == UINT32_MAX)
        {
            tiffcrop_defg3opts = 0;
        }
        do
        {
            cp++;
            if (strneq(cp, "1d", 2))
            {
                tiffcrop_defg3opts &= (uint32_t)~GROUP3OPT_2DENCODING;
            }
            else if (strneq(cp, "2d", 2))
            {
                tiffcrop_defg3opts |= GROUP3OPT_2DENCODING;
            }
            else if (strneq(cp, "fill", 4))
            {
                tiffcrop_defg3opts |= GROUP3OPT_FILLBITS;
            }
            else
            {
                tiffcrop_usage(EXIT_FAILURE);
            }
        } while ((cp = strchr(cp, ':')));
    }
}

static int processCompressOptions(char *opt)
{
    char *cp = NULL;

    if (strneq(opt, "none", 4))
    {
        tiffcrop_defcompression = COMPRESSION_NONE;
    }
    else if (streq(opt, "packbits"))
    {
        tiffcrop_defcompression = COMPRESSION_PACKBITS;
    }
    else if (strneq(opt, "jpeg", 4))
    {
        cp = strchr(opt, ':');
        tiffcrop_defcompression = COMPRESSION_JPEG;

        while (cp)
        {
            if (isdigit((int)cp[1]))
            {
                if (!TIFFToolsParseSuboptInt(cp + 1, 0, INT_MAX,
                                             &tiffcrop_quality))
                {
                    tiffcrop_usage(EXIT_FAILURE);
                }
            }
            else if (strneq(cp + 1, "raw", 3))
            {
                tiffcrop_jpegcolormode = JPEGCOLORMODE_RAW;
            }
            else if (strneq(cp + 1, "rgb", 3))
            {
                tiffcrop_jpegcolormode = JPEGCOLORMODE_RGB;
            }
            else
            {
                tiffcrop_usage(EXIT_FAILURE);
            }
            cp = strchr(cp + 1, ':');
        }
    }
    else if (strneq(opt, "g3", 2))
    {
        processG3Options(opt);
        tiffcrop_defcompression = COMPRESSION_CCITTFAX3;
    }
    else if (streq(opt, "g4"))
    {
        tiffcrop_defcompression = COMPRESSION_CCITTFAX4;
    }
    else if (strneq(opt, "lzw", 3))
    {
        cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffcrop_defpredictor))
        {
            tiffcrop_usage(EXIT_FAILURE);
        }
        tiffcrop_defcompression = COMPRESSION_LZW;
    }
    else if (strneq(opt, "zip", 3))
    {
        cp = strchr(opt, ':');
        if (cp && !TIFFToolsParseSuboptUInt16(cp + 1, 0, UINT16_MAX,
                                              &tiffcrop_defpredictor))
        {
            tiffcrop_usage(EXIT_FAILURE);
        }
        tiffcrop_defcompression = COMPRESSION_ADOBE_DEFLATE;
    }
    else
    {
        return (0);
    }

    return (1);
}

void tiffcrop_usage(int code)
{
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "\n%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", usage_info1);
    fprintf(out, "%s", usage_info2);
    fprintf(out, "%s", usage_info3);
    fprintf(out, "%s", usage_info4);
    exit(code);
}

/* Report a numeric option argument that is not a number in the valid
 * range, and exit, as for the other invalid options. */
static void BadNumber(const char *what, const char *arg)
{
    TIFFError("Invalid number", "%s %s", what, arg);
    TIFFError("For valid options type", "tiffcrop -h");
    exit(EXIT_FAILURE);
}

/* Parse a -z region "X1,Y1,X2,Y2". */
static int ParseCorners(const char *str, struct coordpairs *corners)
{
    double v[4];
    const char *p = str;
    int i;

    for (i = 0; i < 4; i++)
    {
        const char *end = NULL;
        if (!TIFFToolsParseDouble(p, &end, -DBL_MAX, DBL_MAX, &v[i]) ||
            *end != (i < 3 ? ',' : '\0'))
        {
            return 0;
        }
        p = end + 1;
    }
    corners->X1 = v[0];
    corners->Y1 = v[1];
    corners->X2 = v[2];
    corners->Y2 = v[3];
    return 1;
}

/* Parse a -P custom page size "WIDTHxLENGTH". */
static int ParsePageSize(const char *str, double *width, double *length)
{
    const char *end = NULL;
    double w, l;

    if (!TIFFToolsParseDouble(str, &end, -DBL_MAX, DBL_MAX, &w) ||
        *end != 'x' ||
        !TIFFToolsParseDouble(end + 1, NULL, -DBL_MAX, DBL_MAX, &l))
    {
        return 0;
    }
    *width = w;
    *length = l;
    return 1;
}

/* Parse an image number in a -N list, or exit. */
static unsigned int ParseImageNumber(const char *str)
{
    uint32_t v;

    if (!TIFFToolsParseUInt32(str, NULL, 0, UINT32_MAX, &v))
    {
        BadNumber("for -N", str);
    }
    return v;
}

/* Parse a -S column or row count, or exit. */
static unsigned int ParseSections(const char *str)
{
    uint32_t v;

    if (!TIFFToolsParseUInt32(str, NULL, 0, UINT32_MAX, &v))
    {
        BadNumber("for -S", str);
    }
    return v;
}

/* Functions written by Richard Nolde, with exceptions noted. */
void tiffcrop_process_command_opts(
    int argc, char *argv[], char *mp, char *mode, uint32_t *dirnum,
    uint16_t *defconfig, uint16_t *deffillorder, uint32_t *deftilewidth,
    uint32_t *deftilelength, uint32_t *defrowsperstrip,
    struct crop_mask *crop_data, struct pagedef *page, struct dump_opts *dump,
    unsigned int *imagelist, unsigned int *image_count)
{
    int c;
    char *opt_offset = NULL; /* Position in string of value sought */
    char *opt_ptr = NULL;    /* Pointer to next token in option set */
    char *sep = NULL;        /* Pointer to a token separator */
    unsigned int i, j, start, end;
    long v;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    *mp++ = 'w';
    *mp = '\0';
    while ((c = getopt(argc, argv,
                       "ac:d:e:f:hik:l:m:p:r:stvw:z:BCD:E:F:H:I:J:K:LMN:O:P:R:"
                       "S:U:V:X:Y:Z:")) != -1)
    {
        switch (c)
        {
            case 'a':
                mode[0] = 'a'; /* append to output */
                break;
            case 'c':
                if (!processCompressOptions(optarg)) /* compression scheme */
                {
                    TIFFError("Unknown compression option", "%s", optarg);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
                break;
            case 'd':
                v = strtol(optarg, NULL, 0);
                if (v < 0)
                {
                    tiffcrop_usage(EXIT_FAILURE);
                }
                start = (unsigned int)v; /* initial IFD offset */
                if (start == 0)
                {
                    TIFFError("", "Directory offset must be greater than zero");
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
                *dirnum = start - 1;
                break;
            case 'e':
                switch (tolower((int)optarg[0])) /* image export modes*/
                {
                    case 'c':
                        crop_data->exp_mode = ONE_FILE_COMPOSITE;
                        crop_data->img_mode = COMPOSITE_IMAGES;
                        break; /* Composite */
                    case 'd':
                        crop_data->exp_mode = ONE_FILE_SEPARATED;
                        crop_data->img_mode = SEPARATED_IMAGES;
                        break; /* Divided */
                    case 'i':
                        crop_data->exp_mode = FILE_PER_IMAGE_COMPOSITE;
                        crop_data->img_mode = COMPOSITE_IMAGES;
                        break; /* Image */
                    case 'm':
                        crop_data->exp_mode = FILE_PER_IMAGE_SEPARATED;
                        crop_data->img_mode = SEPARATED_IMAGES;
                        break; /* Multiple */
                    case 's':
                        crop_data->exp_mode = FILE_PER_SELECTION;
                        crop_data->img_mode = SEPARATED_IMAGES;
                        break; /* Sections */
                    default:
                        TIFFError("Unknown export mode", "%s", optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'f':
                if (streq(optarg, "lsb2msb")) /* fill order */
                {
                    *deffillorder = FILLORDER_LSB2MSB;
                }
                else if (streq(optarg, "msb2lsb"))
                {
                    *deffillorder = FILLORDER_MSB2LSB;
                }
                else
                {
                    TIFFError("Unknown fill order", "%s", optarg);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
                break;
            case 'h':
                tiffcrop_usage(EXIT_SUCCESS);
            case 'i':
                tiffcrop_ignore = TRUE; /* ignore errors */
                break;
            case 'k':
                if (!TIFFToolsParseMemoryLimitMiB(optarg, &tiffcrop_maxMalloc))
                {
                    tiffcrop_usage(EXIT_FAILURE);
                }
                break;
            case 'l':
                tiffcrop_outtiled = TRUE; /* tile length */
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX,
                                          deftilelength))
                {
                    BadNumber("for -l", optarg);
                }
                break;
            case 'p': /* planar configuration */
                if (streq(optarg, "separate"))
                {
                    *defconfig = PLANARCONFIG_SEPARATE;
                }
                else if (streq(optarg, "contig"))
                {
                    *defconfig = PLANARCONFIG_CONTIG;
                }
                else
                {
                    TIFFError("Unknown planar configuration", "%s", optarg);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg, defrowsperstrip))
                {
                    BadNumber("for -r", optarg);
                }
                break;
            case 's': /* generate stripped output */
                tiffcrop_outtiled = FALSE;
                break;
            case 't': /* generate tiled output */
                tiffcrop_outtiled = TRUE;
                break;
            case 'v':
                printf("Library Release: %s\n", TIFFGetVersion());
                printf("Tiffcp code: Copyright (c) 1988-1997 Sam Leffler\n");
                printf("           : Copyright (c) 1991-1997 Silicon Graphics, "
                       "Inc\n");
                printf("Tiffcrop additions: Copyright (c) 2007-2010 Richard "
                       "Nolde\n");
                exit(EXIT_SUCCESS);
            case 'w': /* tile width */
                tiffcrop_outtiled = TRUE;
                if (!TIFFToolsParseUInt32(optarg, NULL, 0, UINT32_MAX,
                                          deftilewidth))
                {
                    BadNumber("for -w", optarg);
                }
                break;
            case 'z': /* regions of an image specified as
                         x1,y1,x2,y2:x3,y3,x4,y4 etc */
                crop_data->crop_mode |= CROP_REGIONS;
                for (i = 0, opt_ptr = strtok(optarg, ":");
                     ((opt_ptr != NULL) && (i < MAX_REGIONS));
                     (opt_ptr = strtok(NULL, ":")), i++)
                {
                    crop_data->regions++;
                    if (!ParseCorners(opt_ptr, &crop_data->corners[i]))
                    {
                        TIFFError("Unable to parse coordinates for region",
                                  "%u %s", i, optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                    }
                }
                /*  check for remaining elements over MAX_REGIONS */
                if ((opt_ptr != NULL) && (i >= MAX_REGIONS))
                {
                    TIFFError("Region list exceeds limit of", "%d regions %s",
                              MAX_REGIONS, optarg);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
                break;
                /* options for file open modes */
            case 'B':
            {
                if (mp < mode + MAX_MODESTRING_LEN)
                {
                    *mp++ = 'b';
                    *mp = '\0';
                }
                else
                {
                    TIFFError("To many options for output file open modes. "
                              "Maximum allowed ",
                              "%d", MAX_MODESTRING_LEN);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
            }
            break;
            case 'L':
            {
                if (mp < mode + MAX_MODESTRING_LEN)
                {
                    *mp++ = 'l';
                    *mp = '\0';
                }
                else
                {
                    TIFFError("To many options for output file open modes. "
                              "Maximum allowed ",
                              "%d", MAX_MODESTRING_LEN);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
            }
            break;
            case 'M':
            {
                if (mp < mode + MAX_MODESTRING_LEN)
                {
                    *mp++ = 'm';
                    *mp = '\0';
                }
                else
                {
                    TIFFError("To many options for output file open modes. "
                              "Maximum allowed ",
                              "%d", MAX_MODESTRING_LEN);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
            }
            break;
            case 'C':
            {
                if (mp < mode + MAX_MODESTRING_LEN)
                {
                    *mp++ = 'c';
                    *mp = '\0';
                }
                else
                {
                    TIFFError("To many options for output file open modes. "
                              "Maximum allowed ",
                              "%d", MAX_MODESTRING_LEN);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
            }
            break;
            /* options for Debugging / data dump */
            case 'D':
                for (opt_ptr = strtok(optarg, ","); (opt_ptr != NULL);
                     opt_ptr = strtok(NULL, ","))
                {
                    opt_offset = strpbrk(opt_ptr, ":=");
                    if (opt_offset == NULL)
                    {
                        TIFFError("Invalid dump option", "%s", optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                    }

                    *opt_offset = '\0';
                    /* convert option to lowercase */
                    end = (unsigned int)strlen(opt_ptr);
                    for (i = 0; i < end; i++)
                    {
                        *(opt_ptr + i) = (char)tolower((int)*(opt_ptr + i));
                    }
                    /* Look for dump format specification */
                    if (strncmp(opt_ptr, "for", 3) == 0)
                    {
                        /* convert value to lowercase */
                        end = (unsigned int)strlen(opt_offset + 1);
                        for (i = 1; i <= end; i++)
                        {
                            *(opt_offset + i) =
                                (char)tolower((int)*(opt_offset + i));
                        }
                        /* check dump format value */
                        if (strncmp(opt_offset + 1, "txt", 3) == 0)
                        {
                            dump->format = DUMP_TEXT;
                            strcpy(dump->mode, "w");
                        }
                        else
                        {
                            if (strncmp(opt_offset + 1, "raw", 3) == 0)
                            {
                                dump->format = DUMP_RAW;
                                strcpy(dump->mode, "wb");
                            }
                            else
                            {
                                TIFFError("parse_command_opts",
                                          "Unknown dump format %s",
                                          opt_offset + 1);
                                TIFFError("For valid options type",
                                          "tiffcrop -h");
                                exit(EXIT_FAILURE);
                            }
                        }
                    }
                    else
                    { /* Look for dump level specification */
                        if (strncmp(opt_ptr, "lev", 3) == 0 &&
                            !TIFFToolsParseInt(opt_offset + 1, NULL, INT_MIN,
                                               INT_MAX, &dump->level))
                        {
                            BadNumber("for -D lev", optarg);
                        }
                        /* Look for input data dump file name */
                        if (strncmp(opt_ptr, "in", 2) == 0)
                        {
                            strncpy(dump->infilename, opt_offset + 1,
                                    PATH_MAX - 20);
                            dump->infilename[PATH_MAX - 20] = '\0';
                        }
                        /* Look for output data dump file name */
                        if (strncmp(opt_ptr, "out", 3) == 0)
                        {
                            strncpy(dump->outfilename, opt_offset + 1,
                                    PATH_MAX - 20);
                            dump->outfilename[PATH_MAX - 20] = '\0';
                        }
                        if (strncmp(opt_ptr, "deb", 3) == 0 &&
                            !TIFFToolsParseInt(opt_offset + 1, NULL, INT_MIN,
                                               INT_MAX, &dump->debug))
                        {
                            BadNumber("for -D debug", optarg);
                        }
                    }
                }
                if ((strlen(dump->infilename)) || (strlen(dump->outfilename)))
                {
                    if (dump->level == 1)
                    {
                        TIFFError("", "Defaulting to dump level 1, no data.");
                    }
                    if (dump->format == DUMP_NONE)
                    {
                        TIFFError(
                            "",
                            "You must specify a dump format for dump files");
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                    }
                }
                break;

            /* image manipulation routine options */
            case 'm': /* margins to exclude from selection, uppercase M was
                         already used */
                /* order of values must be TOP, LEFT, BOTTOM, RIGHT */
                crop_data->crop_mode |= CROP_MARGINS;
                for (i = 0, opt_ptr = strtok(optarg, ",:");
                     ((opt_ptr != NULL) && (i < 4));
                     (opt_ptr = strtok(NULL, ",:")), i++)
                {
                    if (!TIFFToolsParseDouble(opt_ptr, NULL, -DBL_MAX, DBL_MAX,
                                              &crop_data->margins[i]))
                    {
                        BadNumber("for -m", opt_ptr);
                    }
                }
                break;
            case 'E': /* edge reference */
                switch (tolower((int)optarg[0]))
                {
                    case 't':
                        crop_data->edge_ref = EDGE_TOP;
                        break;
                    case 'b':
                        crop_data->edge_ref = EDGE_BOTTOM;
                        break;
                    case 'l':
                        crop_data->edge_ref = EDGE_LEFT;
                        break;
                    case 'r':
                        crop_data->edge_ref = EDGE_RIGHT;
                        break;
                    default:
                        TIFFError("Edge reference must be top, bottom, left, "
                                  "or right",
                                  "%s", optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'F': /* flip eg mirror image or cropped segment, M was already
                         used */
                crop_data->crop_mode |= CROP_MIRROR;
                switch (tolower((int)optarg[0]))
                {
                    case 'h':
                        crop_data->mirror = MIRROR_HORIZ;
                        break;
                    case 'v':
                        crop_data->mirror = MIRROR_VERT;
                        break;
                    case 'b':
                        crop_data->mirror = MIRROR_BOTH;
                        break;
                    default:
                        TIFFError("Flip mode must be horiz, vert, or both",
                                  "%s", optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'H': /* set horizontal resolution to new value */
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &page->hres))
                {
                    BadNumber("for -H", optarg);
                }
                page->mode |= PAGE_MODE_RESOLUTION;
                break;
            case 'I': /* invert the color space, eg black to white */
                crop_data->crop_mode |= CROP_INVERT;
                /* The PHOTOMETIC_INTERPRETATION tag may be updated */
                if (streq(optarg, "black"))
                {
                    crop_data->photometric = PHOTOMETRIC_MINISBLACK;
                    continue;
                }
                if (streq(optarg, "white"))
                {
                    crop_data->photometric = PHOTOMETRIC_MINISWHITE;
                    continue;
                }
                if (streq(optarg, "data"))
                {
                    crop_data->photometric = INVERT_DATA_ONLY;
                    continue;
                }
                if (streq(optarg, "both"))
                {
                    crop_data->photometric = INVERT_DATA_AND_TAG;
                    continue;
                }

                TIFFError("Missing or unknown option for inverting "
                          "PHOTOMETRIC_INTERPRETATION",
                          "%s", optarg);
                TIFFError("For valid options type", "tiffcrop -h");
                exit(EXIT_FAILURE);
            case 'J': /* horizontal margin for sectioned output pages */
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &page->hmargin))
                {
                    BadNumber("for -J", optarg);
                }
                page->mode |= PAGE_MODE_MARGINS;
                break;
            case 'K': /* vertical margin for sectioned output pages*/
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &page->vmargin))
                {
                    BadNumber("for -K", optarg);
                }
                page->mode |= PAGE_MODE_MARGINS;
                break;
            case 'N': /* list of images to process */
                for (i = 0, opt_ptr = strtok(optarg, ",");
                     ((opt_ptr != NULL) && (i < MAX_IMAGES));
                     (opt_ptr = strtok(NULL, ",")))
                { /* We do not know how many images are in file yet
                   * so we build a list to include the maximum allowed
                   * and follow it until we hit the end of the file.
                   * Image count is not accurate for odd, even, last
                   * so page numbers won't be valid either.
                   */
                    if (streq(opt_ptr, "odd"))
                    {
                        unsigned int needed = (MAX_IMAGES + 1) / 2;

                        if (i + needed > MAX_IMAGES)
                        {
                            TIFFError("tiffcrop input error",
                                      "Image selection list exceeds maximum "
                                      "limit (%d).",
                                      MAX_IMAGES);
                            exit(EXIT_FAILURE);
                        }

                        for (j = 1; j <= MAX_IMAGES; j += 2)
                        {
                            imagelist[i++] = j;
                        }
                        *image_count = (MAX_IMAGES - 1) / 2;
                        break;
                    }
                    else
                    {
                        if (streq(opt_ptr, "even"))
                        {
                            unsigned int needed = MAX_IMAGES / 2;

                            if (i + needed > MAX_IMAGES)
                            {
                                TIFFError("tiffcrop input error",
                                          "Image selection list exceeds "
                                          "maximum limit (%d).",
                                          MAX_IMAGES);
                                exit(EXIT_FAILURE);
                            }

                            for (j = 2; j <= MAX_IMAGES; j += 2)
                            {
                                imagelist[i++] = j;
                            }
                            *image_count = MAX_IMAGES / 2;
                            break;
                        }
                        else
                        {
                            if (streq(opt_ptr, "last"))
                            {
                                imagelist[i++] = MAX_IMAGES;
                            }
                            else /* single value between commas */
                            {
                                sep = strpbrk(opt_ptr, ":-");
                                if (!sep)
                                {
                                    imagelist[i++] = ParseImageNumber(opt_ptr);
                                }
                                else
                                {
                                    *sep = '\0';
                                    start = ParseImageNumber(opt_ptr);
                                    if (!strcmp((sep + 1), "last"))
                                    {
                                        end = MAX_IMAGES;
                                    }
                                    else
                                    {
                                        end = ParseImageNumber(sep + 1);
                                    }
                                    for (j = start;
                                         j <= end && j - start + i < MAX_IMAGES;
                                         j++)
                                    {
                                        imagelist[i++] = j;
                                    }
                                }
                            }
                        }
                    }
                }
                *image_count = i;
                break;
            case 'O': /* page orientation */
                switch (tolower((int)optarg[0]))
                {
                    case 'a':
                        page->orient = ORIENTATION_AUTO;
                        break;
                    case 'p':
                        page->orient = ORIENTATION_PORTRAIT;
                        break;
                    case 'l':
                        page->orient = ORIENTATION_LANDSCAPE;
                        break;
                    default:
                        TIFFError(
                            "Orientation must be portrait, landscape, or auto.",
                            "%s", optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'P': /* page size selection */
                if (ParsePageSize(optarg, &page->width, &page->length))
                {
                    strcpy(page->name, "Custom");
                    page->mode |= PAGE_MODE_PAPERSIZE;
                    break;
                }
                if (get_page_geometry(optarg, page))
                {
                    if (!strcmp(optarg, "list"))
                    {
                        TIFFError("",
                                  "Name            Width   Length (in inches)");
                        for (i = 0; i < MAX_PAPERNAMES - 1; i++)
                        {
                            TIFFError("", "%-15.15s %5.2f   %5.2f",
                                      PaperTable[i].name, PaperTable[i].width,
                                      PaperTable[i].length);
                        }
                        exit(EXIT_FAILURE);
                    }

                    TIFFError("Invalid paper size", "%s", optarg);
                    TIFFError("", "Select one of:");
                    TIFFError("", "Name            Width   Length (in inches)");
                    for (i = 0; i < MAX_PAPERNAMES - 1; i++)
                    {
                        TIFFError("", "%-15.15s %5.2f   %5.2f",
                                  PaperTable[i].name, PaperTable[i].width,
                                  PaperTable[i].length);
                    }
                    exit(EXIT_FAILURE);
                }
                else
                {
                    page->mode |= PAGE_MODE_PAPERSIZE;
                }
                break;
            case 'R': /* rotate image or cropped segment */
                crop_data->crop_mode |= CROP_ROTATE;
                switch (strtoul(optarg, NULL, 0))
                {
                    case 90:
                        crop_data->rotation = (uint16_t)90;
                        break;
                    case 180:
                        crop_data->rotation = (uint16_t)180;
                        break;
                    case 270:
                        crop_data->rotation = (uint16_t)270;
                        break;
                    default:
                        TIFFError("Rotation must be 90, 180, or 270 degrees "
                                  "clockwise",
                                  "%s", optarg);
                        TIFFError("For valid options type", "tiffcrop -h");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'S': /* subdivide into Cols:Rows sections, eg 3:2 would be 3
                         across and 2 down */
                sep = strpbrk(optarg, ",:");
                if (sep)
                {
                    *sep = '\0';
                    page->cols = ParseSections(optarg);
                    page->rows = ParseSections(sep + 1);
                }
                else
                {
                    page->cols = ParseSections(optarg);
                    page->rows = page->cols;
                }
                if ((page->cols == 0) || (page->rows == 0))
                {
                    TIFFError("Invalid subdivisions",
                              "Rows and columns must be non-zero");
                    exit(EXIT_FAILURE);
                }

                if (page->cols > (MAX_SECTIONS / page->rows))
                {
                    TIFFError(
                        "Limit for subdivisions, ie rows x columns, exceeded",
                        "%d", MAX_SECTIONS);
                    exit(EXIT_FAILURE);
                }
                {
                    uint64_t total_sections64 = _TIFFMultiply64(
                        NULL, page->cols, page->rows, "subdivision count");
                    page->total_sections = _TIFFCastUInt64ToUInt32(
                        NULL, total_sections64, "subdivision count");
                    if (total_sections64 == 0 || page->total_sections == 0)
                    {
                        TIFFError("No subdivisions", "%u", 0U);
                        exit(EXIT_FAILURE);
                    }
                }
                page->mode |= PAGE_MODE_ROWSCOLS;
                break;
            case 'U': /* units for measurements and offsets */
                if (streq(optarg, "in"))
                {
                    crop_data->res_unit = RESUNIT_INCH;
                    page->res_unit = RESUNIT_INCH;
                }
                else if (streq(optarg, "cm"))
                {
                    crop_data->res_unit = RESUNIT_CENTIMETER;
                    page->res_unit = RESUNIT_CENTIMETER;
                }
                else if (streq(optarg, "px"))
                {
                    crop_data->res_unit = RESUNIT_NONE;
                    page->res_unit = RESUNIT_NONE;
                }
                else
                {
                    TIFFError("Illegal unit of measure", "%s", optarg);
                    TIFFError("For valid options type", "tiffcrop -h");
                    exit(EXIT_FAILURE);
                }
                break;
            case 'V': /* set vertical resolution to new value */
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &page->vres))
                {
                    BadNumber("for -V", optarg);
                }
                page->mode |= PAGE_MODE_RESOLUTION;
                break;
            case 'X': /* selection width */
                crop_data->crop_mode |= CROP_WIDTH;
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &crop_data->width))
                {
                    BadNumber("for -X", optarg);
                }
                break;
            case 'Y': /* selection length */
                crop_data->crop_mode |= CROP_LENGTH;
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &crop_data->length))
                {
                    BadNumber("for -Y", optarg);
                }
                break;
            case 'Z': /* zones of an image X:Y read as zone X of Y */
                crop_data->crop_mode |= CROP_ZONES;
                for (i = 0, opt_ptr = strtok(optarg, ",");
                     ((opt_ptr != NULL) && (i < MAX_REGIONS));
                     (opt_ptr = strtok(NULL, ",")), i++)
                {
                    crop_data->zones++;
                    opt_offset = strchr(opt_ptr, ':');
                    if (!opt_offset)
                    {
                        TIFFError("Wrong parameter syntax for -Z",
                                  "tiffcrop -h");
                        exit(EXIT_FAILURE);
                    }
                    *opt_offset = '\0';
                    if (!TIFFToolsParseInt(opt_ptr, NULL, INT_MIN, INT_MAX,
                                           &crop_data->zonelist[i].position) ||
                        !TIFFToolsParseInt(opt_offset + 1, NULL, INT_MIN,
                                           INT_MAX,
                                           &crop_data->zonelist[i].total))
                    {
                        BadNumber("for -Z", opt_ptr);
                    }
                }
                /*  check for remaining elements over MAX_REGIONS */
                if ((opt_ptr != NULL) && (i >= MAX_REGIONS))
                {
                    TIFFError("Zone list exceeds region limit", "%d",
                              MAX_REGIONS);
                    exit(EXIT_FAILURE);
                }
                break;
            case '?':
                TIFFError("For valid options type", "tiffcrop -h");
                exit(EXIT_FAILURE);
                /*NOTREACHED*/
            default:
                break;
        }
    }
    /*-- Check for not allowed combinations (e.g. -X, -Y and -Z, -z and -S are
     * mutually exclusive) --*/
    char XY, Z, R, S;
    XY = ((crop_data->crop_mode & CROP_WIDTH) ||
          (crop_data->crop_mode & CROP_LENGTH))
             ? 1
             : 0;
    Z = (crop_data->crop_mode & CROP_ZONES) ? 1 : 0;
    R = (crop_data->crop_mode & CROP_REGIONS) ? 1 : 0;
    S = (page->mode & PAGE_MODE_ROWSCOLS) ? 1 : 0;
    if (XY + Z + R + S > 1)
    {
        TIFFError("tiffcrop input error", "The crop options(-X|-Y), -Z, -z and "
                                          "-S are mutually exclusive.->exit");
        exit(EXIT_FAILURE);
    }

    /* Check for not allowed combination:
     * Any of the -X, -Y, -Z and -z options together with other PAGE_MODE_x
options
     * such as -H, -V, -P, -J or -K are not supported and may cause buffer
overflows.
.    */
    if ((XY + Z + R > 0) && page->mode != PAGE_MODE_NONE)
    {
        TIFFError("tiffcrop input error",
                  "Any of the crop options -X, -Y, -Z and -z together with "
                  "other PAGE_MODE_x options such as - H, -V, -P, -J or -K is "
                  "not supported and may cause buffer overflows..->exit");
        exit(EXIT_FAILURE);
    }

} /* end tiffcrop_process_command_opts */

static int get_page_geometry(char *name, struct pagedef *page)
{
    char *ptr;
    unsigned int n;

    for (ptr = name; *ptr; ptr++)
    {
        *ptr = (char)tolower((int)*ptr);
    }

    for (n = 0; n < MAX_PAPERNAMES; n++)
    {
        if (strcmp(name, PaperTable[n].name) == 0)
        {
            page->width = PaperTable[n].width;
            page->length = PaperTable[n].length;
            strncpy(page->name, PaperTable[n].name, 15);
            page->name[15] = '\0';
            return (0);
        }
    }

    return (1);
}
