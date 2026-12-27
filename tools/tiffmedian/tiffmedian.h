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

#ifndef TIFFMEDIAN_H
#define TIFFMEDIAN_H

/**
 * @file tiffmedian.h
 * @brief Declarations private to the modules of the tiffmedian tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define MAX_CMAP_SIZE 256

#define COLOR_DEPTH 8
#define MAX_COLOR 256

#define B_DEPTH 5 /* # bits/pixel to use */
#define B_LEN (1 << B_DEPTH)

#define C_DEPTH 2
#define C_LEN (1 << C_DEPTH) /* # cells/color to use */

#define COLOR_SHIFT (COLOR_DEPTH - B_DEPTH)

typedef struct colorbox
{
    struct colorbox *next, *prev;
    int rmin, rmax;
    int gmin, gmax;
    int bmin, bmax;
    uint32_t total;
} Colorbox;

typedef struct
{
    int num_ents;
    int entries[MAX_CMAP_SIZE][2];
} C_cell;

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief The red of each colour map entry. */
    extern uint16_t tiffmedian_rm[MAX_CMAP_SIZE];

    /** @brief The green of each colour map entry. */
    extern uint16_t tiffmedian_gm[MAX_CMAP_SIZE];

    /** @brief The blue of each colour map entry. */
    extern uint16_t tiffmedian_bm[MAX_CMAP_SIZE];

    /** @brief Number of colour map entries (-C). */
    extern int tiffmedian_num_colors;

    /**
     * @brief Pixel count of each colour bin; tiffmedian_map_colortable()
     * replaces each count with the bin's colour map entry, or -1.
     */
    extern uint32_t tiffmedian_histogram[B_LEN][B_LEN][B_LEN];

    /** @brief The colour boxes not yet used. */
    extern Colorbox *tiffmedian_freeboxes;

    /** @brief The colour boxes which hold colours. */
    extern Colorbox *tiffmedian_usedboxes;

    /** @brief The colour cells of the inverse colour map, made as needed. */
    extern C_cell **tiffmedian_ColorCells;

    /** @brief The input file. */
    extern TIFF *tiffmedian_in;

    /** @brief The output file. */
    extern TIFF *tiffmedian_out;

    /** @brief Rows per strip of the output (-r); -1 for the default. */
    extern uint32_t tiffmedian_rowsperstrip;

    /** @brief Compression of the output (-c); -1 to copy the input's. */
    extern uint16_t tiffmedian_compression;

    /** @brief BitsPerSample of the input. */
    extern uint16_t tiffmedian_bitspersample;

    /** @brief SamplesPerPixel of the input. */
    extern uint16_t tiffmedian_samplesperpixel;

    /** @brief ImageWidth of the input. */
    extern uint32_t tiffmedian_imagewidth;

    /** @brief ImageLength of the input. */
    extern uint32_t tiffmedian_imagelength;

    /** @brief Predictor of the output, from -c; 0 for none. */
    extern uint16_t tiffmedian_predictor;

    /**
     * @brief Set compression and predictor from the argument of -c; 0 if it is
     * not a scheme.
     */
    int tiffmedian_processCompressOptions(char *opt);

    /** @brief Print the usage text and exit with the given status. */
    void tiffmedian_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

    /**
     * @brief Count the colours of the input into histogram and set the bounds
     * and total of box; exits on failure.
     */
    void tiffmedian_get_histogram(TIFF *local_in, Colorbox *box);

    /**
     * @brief The used box with the most pixels which has more than one bin, or
     * NULL.
     */
    Colorbox *tiffmedian_largest_box(void);

    /**
     * @brief Split a box at the median of its longest side, taking a free box.
     */
    void tiffmedian_splitbox(Colorbox *ptr);

    /** @brief Shrink a box to the bins which hold pixels. */
    void tiffmedian_shrinkbox(Colorbox *box);

    /**
     * @brief Make the colour cell of the bin of a colour, store it in
     * tiffmedian_ColorCells and return it; exits on failure.
     */
    C_cell *tiffmedian_create_colorcell(int red, int green, int blue);

    /**
     * @brief Replace each count in histogram with the colour map entry for the
     * bin.
     */
    void tiffmedian_map_colortable(void);

    /**
     * @brief Map each pixel to the colour map and write the rows; 0 if the
     * output cannot be written.
     */
    int tiffmedian_quant(TIFF *local_in, TIFF *local_out);

    /**
     * @brief As tiffmedian_quant(), with Floyd-Steinberg dithering; 0 also if a
     * buffer cannot be allocated.
     */
    int tiffmedian_quant_fsdither(TIFF *local_in, TIFF *local_out);

#ifdef __cplusplus
}
#endif

#endif /* TIFFMEDIAN_H */
