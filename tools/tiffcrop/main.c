/* clang-format off */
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
 *
 * Some portions of the current code are derived from tiffcp, primarily in
 * the areas of lowlevel reading and writing of TAGS, scanlines and tiles though
 * some of the original functions have been extended to support arbitrary bit
 * depths. These functions are presented at the top of this file.
 *
 * Add support for the options below to extract sections of image(s)
 * and to modify the whole image or selected portions of each image by
 * rotations, mirroring, and colorscale/colormap inversion of selected
 * types of TIFF images when appropriate. Some color model dependent
 * functions are restricted to bilevel or 8 bit per sample data.
 * See the man page for the full explanations.
 *
 * New Options:
 * -h             Display the syntax guide.
 * -v             Report the version and last build date for tiffcrop
 *                and libtiff.
 * -z x1,y1,x2,y2:x3,y3,x4,y4:..xN,yN,xN + 1, yN + 1
 *                Specify a series of coordinates to define rectangular
 *                regions by the top left and lower right corners.
 * -e c|d|i|m|s   export mode for images and selections from input images
 *   combined     All images and selections are written to a single
 *                file (default) with multiple selections from one image
 *                combined into a single image
 *   divided      All images and selections are written to a single file
 *                with each selection from one image written to a new image
 *   image        Each input image is written to a new file
 *                (numeric filename sequence) with multiple selections from
 *                the image combined into one image
 *   multiple     Each input image is written to a new file
 *                (numeric filename sequence) with each selection from
 *                the image written to a new image
 *   separated    Individual selections from each image are written
 *                to separate files
 * -U units       [in, cm, px ] inches, centimeters or pixels
 * -H #           Set horizontal resolution of output images to #
 * -V #           Set vertical resolution of output images to #
 * -J #           Horizontal margin of output page to # expressed in current
 *                units when sectioning image into columns x rows
 *                using the -S cols:rows option.
 * -K #           Vertical margin of output page to # expressed in current
 *                units when sectioning image into columns x rows
 *                using the -S cols:rows option.
 * -X #           Horizontal dimension of region to extract expressed in current
 *                units, relative to the specified origin reference 'edge' left
 *                (default for X) or right.
 * -Y #           Vertical dimension of region to extract expressed in current
 *                units, relative to the specified origin reference 'edge' top
 *                (default for Y) or bottom.
 * -O orient      Orientation for output image, portrait, landscape, auto
 * -P page        Page size for output image segments, eg letter, legal, tabloid,
 *                etc.
 * -S cols:rows   Divide the image into equal sized segments using cols across
 *                and rows down
 * -E t|l|r|b     Edge to use as origin (i.e. 'side' of the image not 'corner')
 *                  top    = width from left, zones from top to bottom (default)
 *                  bottom = width from left, zones from bottom to top
 *                  left   = zones from left to right, length from top
 *                  right  = zones from right to left, length from top
 * -m #,#,#,#     Margins from edges for selection: top, left, bottom, right
 *                (commas separated)
 * -Z #:#,#:#     Zones of the image designated as zone X of Y,
 *                eg 1:3 would be first of three equal portions measured
 *                from reference edge (i.e. 'side' not corner)
 * -N odd|even|#,#-#,#|last
 *                Select sequences and/or ranges of images within file
 *                to process. The words odd or even may be used to specify
 *                all odd or even numbered images the word last may be used
 *                in place of a number in the sequence to indicate the final
 *                image in the file without knowing how many images there are.
 * -R #           Rotate image or crop selection by 90,180,or 270 degrees
 *                clockwise
 * -F h|v         Flip (mirror) image or crop selection horizontally
 *                or vertically
 * -I [black|white|data|both]
 *                Invert color space, eg dark to light for bilevel and
 *                grayscale images If argument is white or black, set the
 *                PHOTOMETRIC_INTERPRETATION tag to MinIsBlack or MinIsWhite
 *                without altering the image data. If the argument is data
 *                or both, the image data are modified:
 *                both inverts the data and the PHOTOMETRIC_INTERPRETATION tag,
 *                data inverts the data but not the PHOTOMETRIC_INTERPRETATION tag
 * -D input:<filename1>,output:<filename2>,format:<raw|txt>,level:N,debug:N
 *                Dump raw data for input and/or output images to individual
 *                files in raw (binary) format or text (ASCII) representing
 *                binary data as strings of 1s and 0s. The filename arguments
 *                are used as stems from which individual files are created for
 *                each image. Text format includes annotations for image
 *                parameters and scanline info. Level selects which functions
 *                dump data, with higher numbers selecting lower level,
 *                scanline level routines. Debug reports a limited set
 *                of messages to monitor progress without enabling dump logs.
 *
 * Note 1:  The (-X|-Y), -Z, -z and -S options are mutually exclusive.
 *          In no case should the options be applied to a given
 *          selection successively.
 * Note 2:  Any of the -X, -Y, -Z and -z options together with other
 *          PAGE_MODE_x options such as -H, -V, -P, -J or -K are not supported
 *          and may cause buffer overflows.
 */
/* clang-format on */

#include "libport.h"
#include "tif_config.h"
#include "tiff_tools.h"
#include "tiffiop.h"

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiffio.h"

#include "tiffcrop.h"

#define TIFF_DIR_MAX 65534

int main(int argc, char *argv[])
{

#if !HAVE_DECL_OPTARG
    extern int optind;
#endif
    uint16_t defconfig = (uint16_t)-1;
    uint16_t deffillorder = 0;
    uint32_t deftilewidth = (uint32_t)0;
    uint32_t deftilelength = (uint32_t)0;
    uint32_t defrowsperstrip = (uint32_t)0;
    uint32_t dirnum = 0;

    TIFF *in = NULL;
    TIFF *out = NULL;
    char mode[10];
    char *mp = mode;

    /** RJN additions **/
    struct image_data image; /* Image parameters for one image */
    struct crop_mask crop;   /* Cropping parameters for all images */
    struct pagedef page;     /* Page definition for output pages */
    struct pageseg sections[MAX_SECTIONS]; /* Sections of one output page */
    struct buffinfo
        seg_buffs[MAX_SECTIONS];     /* Segment buffer sizes and pointers */
    struct dump_opts dump;           /* Data dump options */
    unsigned char *read_buff = NULL; /* Input image data buffer */
    unsigned char *crop_buff = NULL; /* Crop area buffer */
    unsigned char *sect_buff = NULL; /* Image section buffer */
    unsigned char *sect_src = NULL;  /* Image section buffer pointer */
    unsigned int imagelist[MAX_IMAGES + 1]; /* individually specified images */
    unsigned int image_count = 0;
    unsigned int dump_images = 0;
    unsigned int next_image = 0;
    unsigned int next_page = 0;
    unsigned int total_pages = 0;
    unsigned int total_images = 0;
    unsigned int end_of_input = FALSE;
    int seg;
    size_t length;
    char temp_filename[PATH_MAX + 16]; /* Extra space keeps the compiler from
                                          complaining */
    int retval = 0;                    /* return value of tiffcrop */

    assert(NUM_BUFF_OVERSIZE_BYTES >= 3);

    tiffcrop_initImageData(&image);
    tiffcrop_initCropMasks(&crop);
    tiffcrop_initPageSetup(&page, sections, seg_buffs);
    tiffcrop_initDumpOptions(&dump);

    tiffcrop_process_command_opts(argc, argv, mp, mode, &dirnum, &defconfig,
                                  &deffillorder, &deftilewidth, &deftilelength,
                                  &defrowsperstrip, &crop, &page, &dump,
                                  imagelist, &image_count);

    if (argc - optind < 2)
    {
        tiffcrop_usage(EXIT_FAILURE);
    }

    if ((argc - optind) == 2)
    {
        tiffcrop_pageNum = -1;
    }

    /* Read multiple input files and write to output file(s) */
    while (optind < argc - 1)
    {

        TIFFOpenOptions *opts = TIFFOpenOptionsAlloc();
        if (opts == NULL)
        {
            return EXIT_FAILURE;
        }
        TIFFOpenOptionsSetMaxSingleMemAlloc(opts, tiffcrop_maxMalloc);
        in = TIFFOpenExt(argv[optind], "r", opts);
        TIFFOpenOptionsFree(opts);
        if (in == NULL)
        {
            TIFFError("An input file cannot be opened: ", "%s", argv[optind]);
            retval = EXIT_FAILURE;
            goto failure;
        }

        /* If only one input file is specified, we can use directory count */
        total_images = TIFFNumberOfDirectories(in);
        if (total_images == 0)
        {
            TIFFError(TIFFFileName(in),
                      "File contains no readable directories");
            retval = 1;
            goto failure;
        }
        if (total_images > TIFF_DIR_MAX)
        {
            TIFFError(TIFFFileName(in), "File contains too many directories");
            retval = 1;
            goto failure;
        }
        if (image_count == 0)
        {
            dirnum = 0;
            total_pages = total_images; /* Only valid with single input file */
        }
        else
        {
            dirnum = (tdir_t)(imagelist[next_image] - 1);
            next_image++;

            /* Total pages only valid for enumerated list of pages not derived
             * using odd, even, or last keywords.
             */
            if (image_count > total_images)
            {
                image_count = total_images;
            }

            total_pages = image_count;
        }

        /* MAX_IMAGES is used for special case "last" in selection list */
        if (dirnum == (MAX_IMAGES - 1))
        {
            dirnum = total_images - 1;
        }

        if (dirnum > (total_images))
        {
            TIFFError(TIFFFileName(in),
                      "Invalid image number %" PRIu32
                      ", File contains only %" PRIu32 " images",
                      dirnum + 1u, total_images);
            retval = 1;
            goto failure;
        }

        if (dirnum != 0 && !TIFFSetDirectory(in, (tdir_t)dirnum))
        {
            TIFFError(TIFFFileName(in),
                      "Error, setting subdirectory at %" PRIu32, dirnum);
            retval = 1;
            goto failure;
        }

        end_of_input = FALSE;
        while (end_of_input == FALSE)
        {
            tiffcrop_config = defconfig;
            tiffcrop_compression = tiffcrop_defcompression;
            tiffcrop_predictor = tiffcrop_defpredictor;
            tiffcrop_fillorder = deffillorder;
            tiffcrop_rowsperstrip = defrowsperstrip;
            tiffcrop_tilewidth = deftilewidth;
            tiffcrop_tilelength = deftilelength;
            tiffcrop_g3opts = tiffcrop_defg3opts;

            if (dump.format != DUMP_NONE)
            {
                /* manage input and/or output dump files here */
                dump_images++;
                length = strlen(dump.infilename);
                if (length > 0)
                {
                    if (dump.infile != NULL)
                    {
                        fclose(dump.infile);
                    }

                    /* dump.infilename is guaranteed to be NUL terminated and
                       have 20 bytes fewer than PATH_MAX */
                    snprintf(temp_filename, sizeof(temp_filename),
                             "%s-read-%03u.%s", dump.infilename, dump_images,
                             (dump.format == DUMP_TEXT) ? "txt" : "raw");
                    dump.infile = fopen(temp_filename, dump.mode);
                    if (dump.infile == NULL)
                    {
                        TIFFError("Unable to open dump file for writing", "%s",
                                  temp_filename);
                        retval = EXIT_FAILURE;
                        goto failure;
                    }
                    tiffcrop_dump_info(dump.infile, dump.format,
                                       "Reading image", "%u from %s",
                                       dump_images, TIFFFileName(in));
                }
                length = strlen(dump.outfilename);
                if (length > 0)
                {
                    if (dump.outfile != NULL)
                    {
                        fclose(dump.outfile);
                    }

                    /* dump.outfilename is guaranteed to be NUL terminated and
                       have 20 bytes fewer than PATH_MAX */
                    snprintf(temp_filename, sizeof(temp_filename),
                             "%s-write-%03u.%s", dump.outfilename, dump_images,
                             (dump.format == DUMP_TEXT) ? "txt" : "raw");
                    dump.outfile = fopen(temp_filename, dump.mode);
                    if (dump.outfile == NULL)
                    {
                        TIFFError("Unable to open dump file for writing", "%s",
                                  temp_filename);
                        retval = EXIT_FAILURE;
                        goto failure;
                    }
                    tiffcrop_dump_info(dump.outfile, dump.format,
                                       "Writing image", "%u from %s",
                                       dump_images, TIFFFileName(in));
                }
            }

            if (dump.debug)
            {
                TIFFError("main", "Reading image %4u of %4u total pages.",
                          dirnum + 1, total_pages);
            }

            if (tiffcrop_loadImage(in, &image, &dump, &read_buff))
            {
                TIFFError("main", "Unable to load source image");
                retval = EXIT_FAILURE;
                goto failure;
            }

            /* Correct the image orientation if it was not ORIENTATION_TOPLEFT.
             */
            if (image.adjustments != 0 &&
                tiffcrop_correct_orientation(&image, &read_buff))
            {
                TIFFError("main", "Unable to correct image orientation");
            }

            if (tiffcrop_getCropOffsets(&image, &crop, &dump))
            {
                TIFFError("main", "Unable to define crop regions");
                retval = EXIT_FAILURE;
                goto failure;
            }

            /* Crop input image and copy zones and regions from input image into
             * seg_buffs or crop_buff. */
            if (crop.selections > 0)
            {
                if (tiffcrop_processCropSelections(&image, &crop, &read_buff,
                                                   seg_buffs))
                {
                    TIFFError("main", "Unable to process image selections");
                    retval = EXIT_FAILURE;
                    goto failure;
                }
            }
            else /* Single image segment without zones or regions */
            {
                if (tiffcrop_createCroppedImage(&image, &crop, &read_buff,
                                                &crop_buff))
                {
                    TIFFError("main", "Unable to create output image");
                    retval = EXIT_FAILURE;
                    goto failure;
                }
            }
            /* Format and write selected image parts to output file(s). */
            if (page.mode == PAGE_MODE_NONE)
            { /* Whole image or sections not based on output page size */
                if (crop.selections > 0)
                {
                    if (tiffcrop_writeSelections(in, &out, &crop, &image, &dump,
                                                 seg_buffs, mp, argv[argc - 1],
                                                 &next_page, total_pages))
                    {
                        TIFFError("main",
                                  "Unable to write new image selections");
                        retval = EXIT_FAILURE;
                        goto failure;
                    }
                }
                else /* One file all images and sections */
                {
                    if (tiffcrop_update_output_file(&out, mp, crop.exp_mode,
                                                    argv[argc - 1], &next_page))
                    {
                        retval = EXIT_FAILURE;
                        goto failure;
                    }
                    if (tiffcrop_writeCroppedImage(
                            in, out, &image, &dump, crop.combined_width,
                            crop.combined_length, crop_buff, (int)next_page,
                            (int)total_pages))
                    {
                        TIFFError("main", "Unable to write new image");
                        retval = EXIT_FAILURE;
                        goto failure;
                    }
                }
            }
            else
            {
                /* If we used a crop buffer, our data is there, otherwise it is
                 * in the read_buffer
                 */
                if (crop_buff != NULL)
                {
                    sect_src = crop_buff;
                }
                else
                {
                    sect_src = read_buff;
                }
                /* Break input image into pages or rows and columns */
                if (tiffcrop_computeOutputPixelOffsets(&crop, &image, &page,
                                                       sections, &dump))
                {
                    TIFFError("main", "Unable to compute output section data");
                    retval = EXIT_FAILURE;
                    goto failure;
                }
                /* If there are multiple files on the command line, the final
                 * one is assumed to be the output filename into which the
                 * images are written.
                 */
                if (tiffcrop_update_output_file(&out, mp, crop.exp_mode,
                                                argv[argc - 1], &next_page))
                {
                    retval = EXIT_FAILURE;
                    goto failure;
                }

                if (tiffcrop_writeImageSections(in, out, &image, &page,
                                                sections, &dump, sect_src,
                                                &sect_buff))
                {
                    TIFFError("main", "Unable to write image sections");
                    retval = EXIT_FAILURE;
                    goto failure;
                }
            }

            /* No image list specified, just read the next image */
            if (image_count == 0)
            {
                dirnum++;
            }
            else
            {
                dirnum = (tdir_t)(imagelist[next_image] - 1);
                next_image++;
            }

            if (dirnum == MAX_IMAGES - 1)
            {
                dirnum = total_images - 1;
            }

            if (!TIFFSetDirectory(in, (tdir_t)dirnum))
            {
                end_of_input = TRUE;
            }
        }
        TIFFClose(in);
        in = NULL;
        optind++;
    }

failure:
    /* In error case all files needs to be closed and
     * all buffers need to be released. */

    /* If we did not use the read buffer as the crop buffer */
    if (read_buff && read_buff != crop_buff)
    {
        _TIFFfree(read_buff);
    }

    if (crop_buff)
    {
        _TIFFfree(crop_buff);
    }

    if (sect_buff)
    {
        _TIFFfree(sect_buff);
    }

    /* Clean up any segment buffers used for zones or regions */
    for (seg = 0; seg < crop.selections; seg++)
    {
        _TIFFfree(seg_buffs[seg].buffer);
    }

    if (dump.format != DUMP_NONE)
    {
        if (dump.infile != NULL)
        {
            fclose(dump.infile);
        }

        if (dump.outfile != NULL)
        {
            tiffcrop_dump_info(dump.outfile, dump.format, "",
                               "Completed run for %s",
                               out ? TIFFFileName(out) : "(not opened)");
            fclose(dump.outfile);
        }
    }

    if (in != NULL)
    {
        TIFFClose(in);
    }

    if (out != NULL)
    {
        TIFFClose(out);
    }

    return (retval);
} /* end main */
