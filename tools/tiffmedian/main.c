/*
 * Apply median cut on an image.
 *
 * tiffmedian [-c n] [-f] input output
 *     -C n		- set colortable size.  Default is 256.
 *     -f		- use Floyd-Steinberg dithering.
 *     -c lzw		- compress output with LZW
 *     -c none		- use no compression on output
 *     -c packbits	- use packbits compression on output
 *     -r n		- create output with n rows/strip of data
 * (by default the compression scheme and rows/strip are taken
 *  from the input file)
 *
 * Notes:
 *
 * [1] Floyd-Steinberg dither:
 *  I should point out that the actual fractions we used were, assuming
 *  you are at X, moving left to right:
 *
 *		    X     7/16
 *	     3/16   5/16  1/16
 *
 *  Note that the error goes to four neighbors, not three.  I think this
 *  will probably do better (at least for black and white) than the
 *  3/8-3/8-1/4 distribution, at the cost of greater processing.  I have
 *  seen the 3/8-3/8-1/4 distribution described as "our" algorithm before,
 *  but I have no idea who the credit really belongs to.

 *  Also, I should add that if you do zig-zag scanning (see my immediately
 *  previous message), it is sufficient (but not quite as good) to send
 *  half the error one pixel ahead (e.g. to the right on lines you scan
 *  left to right), and half one pixel straight down.  Again, this is for
 *  black and white;  I've not tried it with color.
 *  --
 *					    Lou Steinberg
 *
 * [2] Color Image Quantization for Frame Buffer Display, Paul Heckbert,
 *	Siggraph '82 proceedings, pp. 297-307
 */

#include "libport.h"
#include "tif_config.h"

#include <stdio.h>
#include <stdlib.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"
#include "tiffmedian.h"

#define CopyField(tag, v)                                                      \
    if (TIFFGetField(tiffmedian_in, tag, &(v)))                                \
    TIFFSetField(tiffmedian_out, tag, v)
#define CopyFieldFloat(tag, v)                                                 \
    if (TIFFGetField(tiffmedian_in, tag, &(v)))                                \
    TIFFSetField(tiffmedian_out, tag, (double)(v))

int main(int argc, char *argv[])
{
    int i, dither = 0;
    int outremovable, ok;
    uint16_t shortv, config, photometric;
    Colorbox *box_list, *ptr;
    float floatv;
    uint32_t longv;
    int c;
#if !HAVE_DECL_OPTARG
    extern int optind;
    extern char *optarg;
#endif

    tiffmedian_num_colors = MAX_CMAP_SIZE;
    while ((c = getopt(argc, argv, "c:C:r:fh")) != -1)
    {
        switch (c)
        {
            case 'c': /* compression scheme */
                if (!tiffmedian_processCompressOptions(optarg))
                {
                    tiffmedian_usage(EXIT_FAILURE);
                }
                break;
            case 'C': /* set colormap size */
                if (!TIFFToolsParseInt(optarg, NULL, INT_MIN, INT_MAX,
                                       &tiffmedian_num_colors))
                {
                    tiffmedian_usage(EXIT_FAILURE);
                }
                if (tiffmedian_num_colors > MAX_CMAP_SIZE)
                {
                    fprintf(stderr, "-C: colormap too big, max %d\n",
                            MAX_CMAP_SIZE);
                    tiffmedian_usage(EXIT_FAILURE);
                }
                if (tiffmedian_num_colors < 2)
                {
                    fprintf(stderr, "-C: colormap too small, min %d\n", 2);
                    tiffmedian_usage(EXIT_FAILURE);
                }
                break;
            case 'f': /* dither */
                dither = 1;
                break;
            case 'r': /* rows/strip */
                if (!TIFFToolsParseRowsPerStrip(optarg,
                                                &tiffmedian_rowsperstrip))
                {
                    tiffmedian_usage(EXIT_FAILURE);
                }
                break;
            case 'h':
                tiffmedian_usage(EXIT_SUCCESS);
            case '?':
                tiffmedian_usage(EXIT_FAILURE);
            default:
                break;
        }
    }
    if (argc - optind != 2)
    {
        tiffmedian_usage(EXIT_FAILURE);
    }
    tiffmedian_in = TIFFOpen(argv[optind], "r");
    if (tiffmedian_in == NULL)
    {
        return (EXIT_FAILURE);
    }
    TIFFGetField(tiffmedian_in, TIFFTAG_IMAGEWIDTH, &tiffmedian_imagewidth);
    TIFFGetField(tiffmedian_in, TIFFTAG_IMAGELENGTH, &tiffmedian_imagelength);
    TIFFGetField(tiffmedian_in, TIFFTAG_BITSPERSAMPLE,
                 &tiffmedian_bitspersample);
    TIFFGetField(tiffmedian_in, TIFFTAG_SAMPLESPERPIXEL,
                 &tiffmedian_samplesperpixel);
    if (tiffmedian_bitspersample != 8)
    {
        fprintf(stderr, "%s: Image must have 8-bits/sample\n", argv[optind]);
        TIFFClose(tiffmedian_in);
        return (EXIT_FAILURE);
    }
    if (!TIFFGetField(tiffmedian_in, TIFFTAG_PHOTOMETRIC, &photometric) ||
        photometric != PHOTOMETRIC_RGB || tiffmedian_samplesperpixel < 3)
    {
        fprintf(stderr, "%s: Image must have RGB data\n", argv[optind]);
        TIFFClose(tiffmedian_in);
        return (EXIT_FAILURE);
    }
    TIFFGetField(tiffmedian_in, TIFFTAG_PLANARCONFIG, &config);
    if (config != PLANARCONFIG_CONTIG)
    {
        fprintf(stderr, "%s: Can only handle contiguous data packing\n",
                argv[optind]);
        TIFFClose(tiffmedian_in);
        return (EXIT_FAILURE);
    }

    /*
     * STEP 1:  create empty boxes
     */
    tiffmedian_usedboxes = NULL;
    box_list = tiffmedian_freeboxes = (Colorbox *)_TIFFCheckMalloc(
        tiffmedian_in, tiffmedian_num_colors, sizeof(Colorbox), "color boxes");
    if (box_list == NULL)
    {
        exit(EXIT_FAILURE);
    }
    tiffmedian_freeboxes[0].next = &tiffmedian_freeboxes[1];
    tiffmedian_freeboxes[0].prev = NULL;
    for (i = 1; i < tiffmedian_num_colors - 1; ++i)
    {
        tiffmedian_freeboxes[i].next = &tiffmedian_freeboxes[i + 1];
        tiffmedian_freeboxes[i].prev = &tiffmedian_freeboxes[i - 1];
    }
    tiffmedian_freeboxes[tiffmedian_num_colors - 1].next = NULL;
    tiffmedian_freeboxes[tiffmedian_num_colors - 1].prev =
        &tiffmedian_freeboxes[tiffmedian_num_colors - 2];

    /*
     * STEP 2: get histogram, initialize first box
     */
    ptr = tiffmedian_freeboxes;
    tiffmedian_freeboxes = ptr->next;
    if (tiffmedian_freeboxes)
    {
        tiffmedian_freeboxes->prev = NULL;
    }
    ptr->next = tiffmedian_usedboxes;
    tiffmedian_usedboxes = ptr;
    if (ptr->next)
    {
        ptr->next->prev = ptr;
    }
    tiffmedian_get_histogram(tiffmedian_in, ptr);

    /*
     * STEP 3: continually subdivide boxes until no more free
     * boxes remain or until all colors assigned.
     */
    while (tiffmedian_freeboxes != NULL)
    {
        ptr = tiffmedian_largest_box();
        if (ptr != NULL)
        {
            tiffmedian_splitbox(ptr);
        }
        else
        {
            tiffmedian_freeboxes = NULL;
        }
    }

    /*
     * STEP 4: assign colors to all boxes
     */
    for (i = 0, ptr = tiffmedian_usedboxes; ptr != NULL; ++i, ptr = ptr->next)
    {
        tiffmedian_rm[i] =
            (uint16_t)(((ptr->rmin + ptr->rmax) << COLOR_SHIFT) / 2);
        tiffmedian_gm[i] =
            (uint16_t)(((ptr->gmin + ptr->gmax) << COLOR_SHIFT) / 2);
        tiffmedian_bm[i] =
            (uint16_t)(((ptr->bmin + ptr->bmax) << COLOR_SHIFT) / 2);
    }

    /* We're done with the boxes now */
    _TIFFfree(box_list);
    tiffmedian_freeboxes = tiffmedian_usedboxes = NULL;

    /*
     * STEP 5: scan histogram and map all values to closest color
     */
    /* 5a: create cell list as described in Heckbert[2] */
    tiffmedian_ColorCells = (C_cell **)_TIFFCheckMalloc(
        tiffmedian_in, C_LEN * C_LEN * C_LEN, sizeof(C_cell *), "color cells");
    if (tiffmedian_ColorCells == NULL)
    {
        exit(EXIT_FAILURE);
    }
    _TIFFmemset((void *)tiffmedian_ColorCells, 0,
                C_LEN * C_LEN * C_LEN * sizeof(C_cell *));
    /* 5b: create mapping from truncated pixel space to color
       table entries */
    tiffmedian_map_colortable();

    /*
     * STEP 6: scan image, match input values to table entries
     */
    tiffmedian_out =
        TIFFToolsOpenOutput(argv[optind + 1], "w", NULL, &outremovable);
    if (tiffmedian_out == NULL)
    {
        for (i = 0; i < C_LEN * C_LEN * C_LEN; i++)
        {
            _TIFFfree(tiffmedian_ColorCells[i]);
        }
        _TIFFfree((void *)tiffmedian_ColorCells);
        TIFFClose(tiffmedian_in);
        return (EXIT_FAILURE);
    }

    CopyField(TIFFTAG_SUBFILETYPE, longv);
    CopyField(TIFFTAG_IMAGEWIDTH, longv);
    TIFFSetField(tiffmedian_out, TIFFTAG_BITSPERSAMPLE, (short)COLOR_DEPTH);
    if (tiffmedian_compression != (uint16_t)-1)
    {
        TIFFSetField(tiffmedian_out, TIFFTAG_COMPRESSION,
                     tiffmedian_compression);
        switch (tiffmedian_compression)
        {
            case COMPRESSION_LZW:
            case COMPRESSION_ADOBE_DEFLATE:
            case COMPRESSION_DEFLATE:
                if (tiffmedian_predictor != 0)
                {
                    TIFFSetField(tiffmedian_out, TIFFTAG_PREDICTOR,
                                 tiffmedian_predictor);
                }
                break;
            default:
                break;
        }
    }
    else
    {
        CopyField(TIFFTAG_COMPRESSION, tiffmedian_compression);
    }
    TIFFSetField(tiffmedian_out, TIFFTAG_PHOTOMETRIC,
                 (short)PHOTOMETRIC_PALETTE);
    CopyField(TIFFTAG_ORIENTATION, shortv);
    TIFFSetField(tiffmedian_out, TIFFTAG_SAMPLESPERPIXEL, (short)1);
    CopyField(TIFFTAG_PLANARCONFIG, shortv);
    TIFFSetField(tiffmedian_out, TIFFTAG_ROWSPERSTRIP,
                 TIFFDefaultStripSize(tiffmedian_out, tiffmedian_rowsperstrip));
    CopyField(TIFFTAG_MINSAMPLEVALUE, shortv);
    CopyField(TIFFTAG_MAXSAMPLEVALUE, shortv);
    CopyField(TIFFTAG_RESOLUTIONUNIT, shortv);
    CopyFieldFloat(TIFFTAG_XRESOLUTION, floatv);
    CopyFieldFloat(TIFFTAG_YRESOLUTION, floatv);
    CopyFieldFloat(TIFFTAG_XPOSITION, floatv);
    CopyFieldFloat(TIFFTAG_YPOSITION, floatv);

    if (dither)
    {
        ok = tiffmedian_quant_fsdither(tiffmedian_in, tiffmedian_out);
    }
    else
    {
        ok = tiffmedian_quant(tiffmedian_in, tiffmedian_out);
    }
    /*
     * Scale colormap to TIFF-required 16-bit values.
     */
#define SCALE(x) ((uint16_t)(((x) * ((1 << 16) - 1)) / 255))
    for (i = 0; i < MAX_CMAP_SIZE; ++i)
    {
        tiffmedian_rm[i] = SCALE(tiffmedian_rm[i]);
        tiffmedian_gm[i] = SCALE(tiffmedian_gm[i]);
        tiffmedian_bm[i] = SCALE(tiffmedian_bm[i]);
    }
    TIFFSetField(tiffmedian_out, TIFFTAG_COLORMAP, tiffmedian_rm, tiffmedian_gm,
                 tiffmedian_bm);
    /* TIFFClose() would not report that the last writes failed. */
    if (ok && !TIFFFlush(tiffmedian_out))
    {
        ok = 0;
    }
    TIFFClose(tiffmedian_out);
    if (!ok && outremovable)
    {
        (void)remove(argv[optind + 1]);
    }
    TIFFClose(tiffmedian_in);

    for (i = 0; i < C_LEN * C_LEN * C_LEN; i++)
    {
        _TIFFfree(tiffmedian_ColorCells[i]);
    }
    _TIFFfree((void *)tiffmedian_ColorCells);
    return (ok ? EXIT_SUCCESS : EXIT_FAILURE);
}
