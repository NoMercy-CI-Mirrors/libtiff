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
#include "tiff_tools.h"
#include "tiffiop.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h> /* for atof */
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiffio.h"

#include "tiff2ps.h"

/*
 * Revision history
 * 2013-Jan-21
 *    Richard Nolde: Fix bug in auto rotate option code. Once a
 *    rotation angle was set by the auto rotate check, it was
 *    retained for all pages that followed instead of being
 *    retested for each page.
 *
 * 2010-Sep-17
 *    Richard Nolde: Reinstate code from Feb 2009 that never got
 *    accepted into CVS with major modifications to handle -H and -W
 *    options. Replaced original PlaceImage function with several
 *    new functions that make support for multiple output pages
 *    from a single image easier to understand. Added additional
 *    warning messages for incompatible command line options.
 *    Add new command line options to specify PageOrientation
 *    Document Structuring Comment for landscape or portrait
 *    and code to determine the values from output width and height
 *    if not specified on the command line.
 *    Add new command line option to specify document creator
 *    as an alterntive to the string "tiff2ps" following model
 *    of patch submitted by Thomas Jarosch for specifying a
 *    document title which is also supported now.
 *
 * 2009-Feb-11
 *    Richard Nolde: Added support for rotations of 90, 180, 270
 *    and auto using -r <90|180|270|auto>.  Auto picks the best
 *    fit for the image on the specified paper size (eg portrait
 *    or landscape) if -h or -w is specified. Rotation is in
 *    degrees counterclockwise since that is how Postscript does
 *    it. The auto opption rotates the image 90 degrees ccw to
 *    produce landscape if that is a better fit than portrait.
 *
 *    Cleaned up code in TIFF2PS and broke into smaller functions
 *    to simplify rotations.
 *
 *    Identified incompatible options and returned errors, eg
 *    -i for imagemask operator is only available for Level2 or
 *    Level3 Postscript in the current implementation since there
 *    is a difference in the way the operands are called for Level1
 *    and there is no function to provide the Level1 version.
 *    -H was not handled properly if -h and/or -w were specified.
 *    It should only clip the masked images if the scaled image
 *    exceeds the maxPageHeight specified with -H.
 *
 *    New design allows for all of the following combinations:
 *    Conversion of TIFF to Postscript with optional rotations
 *    of 90, 180, 270, or auto degrees counterclockwise
 *    Conversion of TIFF to Postscript with entire image scaled
 *    to maximum of values specified with -h or -w while
 *    maintaining aspect ratio. Same rotations apply.
 *    Conversion of TIFF to Postscript with clipping of output
 *    viewport to height specified with -H, producing multiple
 *    pages at this height and original width as needed.
 *    Same rotations apply.
 *    Conversion of TIFF to Postscript with image scaled to
 *    maximum specified by -h and -w and the resulting scaled
 *    image is presented in an output viewport clipped by -H height.
 *    The same rotations apply.
 *
 *    Added maxPageWidth option using -W flag. MaxPageHeight and
 *    MaxPageWidth are mutually exclusive since the aspect ratio
 *    cannot be maintained if you set both.
 *    Rewrote PlaceImage to allow maxPageHeight and maxPageWidth
 *    options to work with values smaller or larger than the
 *    physical paper size and still preserve the aspect ratio.
 *    This is accomplished by creating multiple pages across
 *    as well as down if need be.
 *
 * 2001-Mar-21
 *    I (Bruce A. Mallett) added this revision history comment ;)
 *
 *    Fixed PS_Lvl2page() code which outputs non-ASCII85 raw
 *    data.  Moved test for when to output a line break to
 *    *after* the output of a character.  This just serves
 *    to fix an eye-nuisance where the first line of raw
 *    data was one character shorter than subsequent lines.
 *
 *    Added an experimental ASCII85 encoder which can be used
 *    only when there is a single buffer of bytes to be encoded.
 *    This version is much faster at encoding a straight-line
 *    buffer of data because it can avoid a lot of the loop
 *    overhead of the byte-by-byte version.  To use this version
 *    you need to define EXP_ASCII85ENCODER (experimental ...).
 *
 *    Added bug fix given by Michael Schmidt to PS_Lvl2page()
 *    in which an end-of-data marker ('>') was not being output
 *    when producing non-ASCII85 encoded PostScript Level 2
 *    data.
 *
 *    Fixed PS_Lvl2colorspace() so that it no longer assumes that
 *    a TIFF having more than 2 planes is a CMYK.  This routine
 *    no longer looks at the samples per pixel but instead looks
 *    at the "photometric" value.  This change allows support of
 *    CMYK TIFFs.
 *
 *    Modified the PostScript L2 imaging loop so as to test if
 *    the input stream is still open before attempting to do a
 *    flushfile on it.  This was done because some RIPs close
 *    the stream after doing the image operation.
 *
 *    Got rid of the realloc() being done inside a loop in the
 *    PSRawDataBW() routine.  The code now walks through the
 *    byte-size array outside the loop to determine the largest
 *    size memory block that will be needed.
 *
 *    Added "-m" switch to ask tiff2ps to, where possible, use the
 *    "imagemask" operator instead of the "image" operator.
 *
 *    Added the "-i #" switch to allow interpolation to be disabled.
 *
 *    Unrolled a loop or two to improve performance.
 */

int main(int argc, char *argv[])
{
    int dirnum = -1, c, np = 0;
    int centered = 0;
    double bottommargin = 0;
    double leftmargin = 0;
    double pageWidth = 0;
    double pageHeight = 0;
    uint32_t diroff = 0;
#if !HAVE_DECL_OPTARG
    extern char *optarg;
    extern int optind;
#endif
    FILE *output = stdout;

    pageOrientation[0] = '\0';

    /* A second -O leaves the first stream open until the process ends, which
     * the analyser reports now that it reads main() alone. */
    /* NOLINTNEXTLINE(clang-analyzer-unix.Stream) */
    while ((c = getopt(argc, argv,
                       "b:d:h:H:W:L:M:i:w:l:o:O:P:C:r:t:acemxyzps1238DT")) !=
           -1)
    {
        switch (c)
        {
            case 'M':
                if (!TIFFToolsParseMemoryLimitMiB(optarg, &maxMalloc))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'b':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &bottommargin))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'c':
                centered = 1;
                break;
            case 'C':
                creator = optarg;
                break;
            case 'd': /* without -a, this only processes one image at this IFD
                       */
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX, &dirnum))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'D':
                PSduplex = TRUE;
                break;
            case 'i':
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                       &interpolate))
                {
                    usage(EXIT_FAILURE);
                }
                interpolate = interpolate ? TRUE : FALSE;
                break;
            case 'T':
                PStumble = TRUE;
                break;
            case 'e':
                PSavoiddeadzone = FALSE;
                generateEPSF = TRUE;
                break;
            case 'h':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &pageHeight))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'H':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &maxPageHeight))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'W':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &maxPageWidth))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'L':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &splitOverlap))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'm':
                useImagemask = TRUE;
                break;
            case 'o':
                switch (optarg[0])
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
                        diroff = (uint32_t)strtoul(optarg, NULL, 0);
                        break;
                    default:
                        TIFFError("-o", "Offset must be a numeric value.");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'O': /* XXX too bad -o is already taken */
                output = fopen(optarg, "w");
                if (output == NULL)
                {
                    fprintf(stderr, "%s: %s: Cannot open output file.\n",
                            argv[0], optarg);
                    exit(EXIT_FAILURE);
                }
                break;
            case 'P':
                switch (optarg[0])
                {
                    case 'l':
                    case 'L':
                        strcpy(pageOrientation, "Landscape");
                        break;
                    case 'p':
                    case 'P':
                        strcpy(pageOrientation, "Portrait");
                        break;
                    default:
                        TIFFError(
                            "-P",
                            "Page orientation must be Landscape or Portrait");
                        exit(EXIT_FAILURE);
                }
                break;
            case 'l':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &leftmargin))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'a': /* removed fall through to generate warning below, R Nolde
                         09-01-2010 */
                printAll = TRUE;
                break;
            case 'p':
                generateEPSF = FALSE;
                break;
            case 'r':
                if (strcmp(optarg, "auto") == 0)
                {
                    rotation_g = 0;
                    auto_rotate_g = TRUE;
                }
                else
                {
                    if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                           &rotation_g))
                    {
                        fprintf(stderr, "Rotation angle must be 90, 180, 270 "
                                        "(degrees ccw) or auto\n");
                        exit(EXIT_FAILURE);
                    }
                    auto_rotate_g = FALSE;
                }
                switch (rotation_g)
                {
                    case 0:
                    case 90:
                    case 180:
                    case 270:
                        break;
                    default:
                        fprintf(stderr, "Rotation angle must be 90, 180, 270 "
                                        "(degrees ccw) or auto\n");
                        exit(EXIT_FAILURE);
                }
                break;
            case 's':
                printAll = FALSE;
                break;
            case 't':
                title = optarg;
                break;
            case 'w':
                if (!TIFFToolsParseDouble(optarg, NULL, -DBL_MAX, DBL_MAX,
                                          &pageWidth))
                {
                    usage(EXIT_FAILURE);
                }
                break;
            case 'z':
                PSavoiddeadzone = FALSE;
                break;
            case '1':
                level2 = FALSE;
                level3 = FALSE;
                ascii85_g = FALSE;
                break;
            case '2':
                level2 = TRUE;
                ascii85_g = TRUE; /* default to yes */
                break;
            case '3':
                level3 = TRUE;
                ascii85_g = TRUE; /* default to yes */
                break;
            case '8':
                ascii85_g = FALSE;
                break;
            case 'x':
                res_unit = RESUNIT_CENTIMETER;
                break;
            case 'y':
                res_unit = RESUNIT_INCH;
                break;
            case '?':
                usage(EXIT_FAILURE);
            default:
                break;
        }
    }

    if (useImagemask == TRUE)
    {
        if ((level2 == FALSE) && (level3 == FALSE))
        {
            TIFFError(
                "-m ",
                " imagemask operator requires Postscript Level2 or Level3");
            exit(EXIT_FAILURE);
        }
    }

    if ((!TIFF_DOUBLE_EQ(pageWidth, 0.0)) && (maxPageWidth > pageWidth))
    {
        TIFFError("-W", "Max viewport width cannot exceed page width");
        exit(EXIT_FAILURE);
    }

    /* auto rotate requires a specified page width and height */
    if (auto_rotate_g == TRUE)
    {
        /*
      if ((pageWidth == 0) || (pageHeight == 0))
        TIFFWarning ("-r auto", " requires page height and width specified with
      -h and -w");
        */
        if ((maxPageWidth > 0) || (maxPageHeight > 0))
        {
            TIFFError("-r auto", " is incompatible with maximum page "
                                 "width/height specified by -H or -W");
            exit(EXIT_FAILURE);
        }
    }
    if ((maxPageWidth > 0) && (maxPageHeight > 0))
    {
        TIFFError("-H and -W",
                  " Use only one of -H or -W to define a viewport");
        exit(EXIT_FAILURE);
    }

    if ((generateEPSF == TRUE) && (printAll == TRUE))
    {
        TIFFError(" -e and -a", "Warning: Cannot generate Encapsulated "
                                "Postscript for multiple images");
        generateEPSF = FALSE;
    }

    if ((generateEPSF == TRUE) && (PSduplex == TRUE))
    {
        TIFFError(
            " -e and -D",
            "Warning: Encapsulated Postscript does not support Duplex option");
        PSduplex = FALSE;
    }

    if ((generateEPSF == TRUE) && (PStumble == TRUE))
    {
        TIFFError(" -e and -T", "Warning: Encapsulated Postscript does not "
                                "support Top Edge Binding option");
        PStumble = FALSE;
    }

    if ((generateEPSF == TRUE) && (PSavoiddeadzone == TRUE))
    {
        PSavoiddeadzone = FALSE;
    }

    for (; argc - optind > 0; optind++)
    {
        TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
        if (opts == NULL)
        {
            return EXIT_FAILURE;
        }
        TIFFOpenOptionsSetMaxSingleMemAlloc(opts, maxMalloc);
        TIFF *tif = TIFFOpenExt(filename = argv[optind], "r", opts);
        TIFFOpenOptionsFree(opts);
        if (tif != NULL)
        {
            if ((dirnum != -1 && !TIFFSetDirectory(tif, (tdir_t)dirnum)) ||
                (diroff != 0 && !TIFFSetSubDirectory(tif, diroff)))
            {
                TIFFClose(tif);
                return (EXIT_FAILURE);
            }
            np = TIFF2PS(output, tif, pageWidth, pageHeight, leftmargin,
                         bottommargin, centered);
            if (np < 0)
            {
                TIFFError("Error", "Unable to process %s", filename);
            }
            TIFFClose(tif);
        }
    }
    if (np)
    {
        PSTail(output, np);
    }
    else
    {
        usage(EXIT_FAILURE);
    }
    /* The write errors of the whole run are checked here. */
    int write_error = fflush(output) != 0 || ferror(output);
    if (output != stdout && fclose(output) != 0)
    {
        write_error = 1;
    }
    if (write_error)
    {
        fprintf(stderr, "%s: Write error.\n", argv[0]);
        return (EXIT_FAILURE);
    }
    return (EXIT_SUCCESS);
}
