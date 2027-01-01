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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiff2pdf.h"
#include "tiff_tools.h"
#include "tiffio.h"

/*

  This is the main function.

  The program converts one TIFF file to one PDF file, including multiple page
  TIFF files, tiled TIFF files, black and white. grayscale, and color TIFF
  files that contain data of TIFF photometric interpretations of bilevel,
  grayscale, RGB, YCbCr, CMYK separation, and ICC L*a*b* as supported by
  libtiff and PDF.

  If you have multiple TIFF files to convert into one PDF file then use tiffcp
  or other program to concatenate the files into a multiple page TIFF file.
  If the input TIFF file is of huge dimensions (greater than 10000 pixels height
  or width) convert the input image to a tiled TIFF if it is not already.

  The standard output is standard output.  Set the output file name with the
  "-o output.pdf" option.

  All black and white files are compressed into a single strip CCITT G4 Fax
  compressed PDF, unless tiled, where tiled black and white images are
  compressed into tiled CCITT G4 Fax compressed PDF, libtiff CCITT support
  is assumed.

  Color and grayscale data can be compressed using either JPEG compression,
  ITU-T T.81, or Zip/Deflate LZ77 compression, per PNG 1.2 and RFC 1951.  Set
  the compression type using the -j or -z options.  JPEG compression support
  requires that libtiff be configured with JPEG support, and Zip/Deflate
  compression support requires that libtiff is configured with Zip support,
  in tiffconf.h.  Use only one or the other of -j and -z.  The -q option
  sets the image compression quality, that is 1-100 with libjpeg JPEG
  compression and one of 1, 10, 11, 12, 13, 14, or 15 for PNG group compression
  predictor methods, add 100, 200, ..., 900 to set zlib compression quality 1-9.
  PNG Group differencing predictor methods are not currently implemented.

  If the input TIFF contains single strip CCITT G4 Fax compressed information,
  then that is written to the PDF file without transcoding, unless the options
  of no compression and no passthrough are set, -d and -n.

  If the input TIFF contains JPEG or single strip Zip/Deflate compressed
  information, and they are configured, then that is written to the PDF file
  without transcoding, unless the options of no compression and no passthrough
  are set.

  The default page size upon which the TIFF image is placed is determined by
  the resolution and extent of the image data.  Default values for the TIFF
  image resolution can be set using the -x and -y options.  The page size can
  be set using the -p option for paper size, or -w and -l for paper width and
  length, then each page of the TIFF image is centered on its page.  The
  distance unit for default resolution and page width and length can be set
  by the -u option, the default unit is inch.

  Various items of the output document information can be set with the -e, -c,
  -a, -t, -s, and -k tags.  Setting the argument of the option to "" for these
  tags causes the relevant document information field to be not written.  Some
  of the document information values otherwise get their information from the
  input TIFF image, the software, author, document name, and image description.

  The output PDF file conforms to the PDF 1.1 specification or PDF 1.2 if using
  Zip/Deflate compression.

  The Portable Document Format (PDF) specification is copyrighted by Adobe
  Systems, Incorporated.  Todos derechos reservados.

  Here is a listing of the usage example and the options to the tiff2pdf
  program that is part of the libtiff distribution.  Options followed by
  a colon have a required argument.

    usage:  tiff2pdf [options] input.tif

    options:
    -o: output to file name

#ifdef JPEG_SUPPORT
    -j: compress with JPEG (requires libjpeg configured with libtiff)
#endif
#ifdef ZIP_SUPPORT
printf	(-z: compress with Zip/Deflate (requires zlib configured with libtiff));
#endif
    -q: compression quality
    -n: no compressed data passthrough
    -d: do not compress (decompress) - except monochrome to CCITT Group 4
    -i: invert colors
    -u: set distance unit, 'i' for inch, 'm' for centimeter
    -x: set x resolution default
    -y: set y resolution default
    -w: width in units
    -l: length in units
    -r: 'd' for resolution default, 'o' for resolution override
    -p: paper size, eg "letter", "legal", "a4"
    -F: make the tiff fill the PDF page
    -f: set pdf "fit window" user preference
    -b:	set PDF "Interpolate" user preference
    -e: date, overrides image or current date/time default, YYYYMMDDHHMMSS
    -c: creator, overrides image software default
    -a: author, overrides image artist default
    -t: title, overrides image document name default
    -s: subject, overrides image image description default
    -k: keywords

    -h: usage

    examples:

        tiff2pdf -o output.pdf input.tiff

    The above example would generate the file output.pdf from input.tiff.

        tiff2pdf input.tiff

    The above example would generate PDF output from input.tiff and write it
    to standard output.

        tiff2pdf -j -p letter -o output.pdf input.tiff

    The above example would generate the file output.pdf from input.tiff,
    putting the image pages on a letter sized page, compressing the output
    with JPEG.

        Please report bugs through:

        http://bugzilla.remotesensing.org/buglist.cgi?product=libtiff

    See also libtiff.3t, tiffcp.
  */

int main(int argc, char **argv)
{
#if !HAVE_DECL_OPTARG
    extern char *optarg;
    extern int optind;
#endif
    const char *outfilename = NULL;
    T2P *t2p = NULL;
    TIFF *input = NULL, *output = NULL;
    int c, ret = EXIT_SUCCESS;

    t2p = t2p_init();

    if (t2p == NULL)
    {
        TIFFError(TIFF2PDF_MODULE, "Can't initialize context");
        goto fail;
    }

    while ((c = getopt(argc, argv,
                       "m:o:q:u:x:y:w:l:r:p:e:c:a:t:s:k:jzndifbhF")) != -1)
    {
        switch (c)
        {
            case 'm':
                if (!TIFFToolsParseMemoryLimitMiB(optarg,
                                                  &t2p->tiff_maxdatasize))
                {
                    t2p_usage_info(EXIT_FAILURE);
                }
                break;
            case 'o':
                outfilename = optarg;
                break;
#ifdef JPEG_SUPPORT
            case 'j':
                t2p->pdf_defaultcompression = T2P_COMPRESS_JPEG;
                break;
#endif
#ifndef JPEG_SUPPORT
            case 'j':
                TIFFWarning(TIFF2PDF_MODULE,
                            "JPEG support in libtiff required for JPEG "
                            "compression, ignoring option");
                break;
#endif
#ifdef ZIP_SUPPORT
            case 'z':
                t2p->pdf_defaultcompression = (t2p_compress_t)T2P_COMPRESS_ZIP;
                break;
#endif
#ifndef ZIP_SUPPORT
            case 'z':
                TIFFWarning(TIFF2PDF_MODULE,
                            "Zip support in libtiff required for Zip "
                            "compression, ignoring option");
                break;
#endif
            case 'q':
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &t2p->pdf_defaultcompressionquality))
                {
                    t2p_usage_info(EXIT_FAILURE);
                    goto fail;
                }
                break;
            case 'n':
                t2p->pdf_nopassthrough = 1;
                break;
            case 'd':
                t2p->pdf_defaultcompression = T2P_COMPRESS_NONE;
                break;
            case 'u':
                if (optarg[0] == 'm')
                {
                    t2p->pdf_centimeters = 1;
                }
                break;
            case 'x':
            case 'y':
            case 'w':
            case 'l':
            {
                float value;
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &value))
                {
                    t2p_usage_info(EXIT_FAILURE);
                    goto fail;
                }
                const float unit = t2p->pdf_centimeters ? 2.54f : 1.0f;
                if (c == 'x')
                {
                    t2p->pdf_defaultxres = value / unit;
                }
                else if (c == 'y')
                {
                    t2p->pdf_defaultyres = value / unit;
                }
                else if (c == 'w')
                {
                    t2p->pdf_overridepagesize = 1;
                    t2p->pdf_defaultpagewidth = (value * PS_UNIT_SIZE) / unit;
                }
                else
                {
                    t2p->pdf_overridepagesize = 1;
                    t2p->pdf_defaultpagelength = (value * PS_UNIT_SIZE) / unit;
                }
                break;
            }
            case 'r':
                if (optarg[0] == 'o')
                {
                    t2p->pdf_overrideres = 1;
                }
                break;
            case 'p':
                if (tiff2pdf_match_paper_size(&(t2p->pdf_defaultpagewidth),
                                              &(t2p->pdf_defaultpagelength),
                                              optarg))
                {
                    t2p->pdf_overridepagesize = 1;
                }
                else
                {
                    TIFFError(TIFF2PDF_MODULE, "Unknown paper size %s", optarg);
                    goto fail;
                }
                break;
            case 'i':
                t2p->pdf_colorspace_invert = 1;
                break;
            case 'F':
                t2p->pdf_image_fillpage = 1;
                break;
            case 'f':
                t2p->pdf_fitwindow = 1;
                break;
            case 'e':
                if (strlen(optarg) == 0)
                {
                    t2p->pdf_datetime[0] = '\0';
                }
                else
                {
                    t2p->pdf_datetime[0] = 'D';
                    t2p->pdf_datetime[1] = ':';
                    strncpy(t2p->pdf_datetime + 2, optarg,
                            sizeof(t2p->pdf_datetime) - 3);
                    t2p->pdf_datetime[sizeof(t2p->pdf_datetime) - 1] = '\0';
                }
                break;
            case 'c':
                strncpy(t2p->pdf_creator, optarg, sizeof(t2p->pdf_creator) - 1);
                t2p->pdf_creator[sizeof(t2p->pdf_creator) - 1] = '\0';
                t2p->pdf_creator_set = 1;
                break;
            case 'a':
                strncpy(t2p->pdf_author, optarg, sizeof(t2p->pdf_author) - 1);
                t2p->pdf_author[sizeof(t2p->pdf_author) - 1] = '\0';
                t2p->pdf_author_set = 1;
                break;
            case 't':
                strncpy(t2p->pdf_title, optarg, sizeof(t2p->pdf_title) - 1);
                t2p->pdf_title[sizeof(t2p->pdf_title) - 1] = '\0';
                t2p->pdf_title_set = 1;
                break;
            case 's':
                strncpy(t2p->pdf_subject, optarg, sizeof(t2p->pdf_subject) - 1);
                t2p->pdf_subject[sizeof(t2p->pdf_subject) - 1] = '\0';
                t2p->pdf_subject_set = 1;
                break;
            case 'k':
                strncpy(t2p->pdf_keywords, optarg,
                        sizeof(t2p->pdf_keywords) - 1);
                t2p->pdf_keywords[sizeof(t2p->pdf_keywords) - 1] = '\0';
                t2p->pdf_keywords_set = 1;
                break;
            case 'b':
                t2p->pdf_image_interpolate = 1;
                break;
            case 'h':
                t2p_usage_info(EXIT_SUCCESS);
                goto success;
            case '?':
                t2p_usage_info(EXIT_FAILURE);
                goto fail;
            default:
                break;
        }
    }

    /*
     * Input
     */
    if (argc > optind)
    {
        input = TIFFOpen(argv[optind++], "r");
        if (input == NULL)
        {
            TIFFError(TIFF2PDF_MODULE, "Can't open input file %s for reading",
                      argv[optind - 1]);
            goto fail;
        }
    }
    else
    {
        TIFFError(TIFF2PDF_MODULE, "No input file specified");
        t2p_usage_info(EXIT_FAILURE);
        goto fail;
    }

    if (argc > optind)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for multiple input files");
        t2p_usage_info(EXIT_FAILURE);
        goto fail;
    }

    /*
     * Output
     */
    t2p->outputdisable = 1;
    if (outfilename)
    {
        t2p->outputfile = fopen(outfilename, "wb");
        if (t2p->outputfile == NULL)
        {
            TIFFError(TIFF2PDF_MODULE, "Can't open output file %s for writing",
                      outfilename);
            goto fail;
        }
    }
    else
    {
        outfilename = "-";
        t2p->outputfile = stdout;
    }

    output = TIFFClientOpen(outfilename, "w", (thandle_t)t2p, t2p_readproc,
                            t2p_writeproc, t2p_seekproc, t2p_closeproc,
                            t2p_sizeproc, t2p_mapproc, t2p_unmapproc);
    t2p->outputdisable = 0;
    t2p->output = output;
    t2p->outputname = outfilename;
    if (output == NULL)
    {
        TIFFError(TIFF2PDF_MODULE, "Can't initialize output descriptor");
        goto fail;
    }

    /*
     * Validate
     */
    t2p_validate(t2p);
    t2pSeekFile(output, (toff_t)0, SEEK_SET);

    /*
     * Write
     */
    t2p_write_pdf(t2p, input, output);
    output = t2p->output;
    if (t2p->t2p_error != 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "An error occurred creating output PDF file");
        goto fail;
    }
    /* A write before fclose() may already have failed. */
    if (fflush(t2p->outputfile) != 0 || ferror(t2p->outputfile))
    {
        TIFFError(TIFF2PDF_MODULE, "Error writing output PDF file %s",
                  outfilename);
        goto fail;
    }

    goto success;
fail:
    ret = EXIT_FAILURE;
success:
    if (input != NULL)
    {
        TIFFClose(input);
    }
    if (output != NULL)
    {
        TIFFClose(output);
    }
    if (t2p != NULL)
    {
        if (t2p->outputfile != NULL && fclose(t2p->outputfile) != 0 &&
            ret == EXIT_SUCCESS)
        {
            TIFFError(TIFF2PDF_MODULE, "Error closing output PDF file %s",
                      outfilename);
            ret = EXIT_FAILURE;
        }
        t2p_free(t2p);
    }
    return ret;
}
