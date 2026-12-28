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

#ifndef TIFF2PS_H
#define TIFF2PS_H

/**
 * @file tiff2ps.h
 * @brief Declarations private to the modules of the tiff2ps tool.
 */

#include <stdint.h>
#include <stdio.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

/*
 * Define EXP_ASCII85ENCODER if you want to use an experimental
 * version of the ASCII85 encoding routine.  The advantage of
 * using this routine is that tiff2ps will convert to ASCII85
 * encoding at between 3 and 4 times the speed as compared to
 * using the old (non-experimental) encoder.  The disadvantage
 * is that you will be using a new (and unproven) encoding
 * routine.  So user beware, you have been warned!
 */

#define EXP_ASCII85ENCODER

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define PS_UNIT_SIZE 72.0f

#define MAXLINE 36

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief The allocation limit in bytes, or 0 for none (-M). */
    extern tmsize_t maxMalloc;

    /** @brief Non-zero to use ASCII85 encoding (-2, -3, -8). */
    extern int ascii85_g;

    /** @brief Non-zero to interpolate level 2 images (-i). */
    extern int interpolate;

    /** @brief Non-zero to write PostScript level 2 (-2). */
    extern int level2;

    /** @brief Non-zero to write PostScript level 3 (-3). */
    extern int level3;

    /** @brief Non-zero to convert every directory (-a). */
    extern int printAll;

    /** @brief Non-zero to write Encapsulated PostScript. */
    extern int generateEPSF;

    /** @brief Non-zero for duplex printing (-D). */
    extern int PSduplex;

    /** @brief Non-zero to bind on the top edge (-T). */
    extern int PStumble;

    /** @brief Non-zero to keep clear of the printer's deadzone (-z clears). */
    extern int PSavoiddeadzone;

    /** @brief Height in inches at which to split an image (-H). */
    extern double maxPageHeight;

    /** @brief Width in inches at which to split an image (-W). */
    extern double maxPageWidth;

    /** @brief Overlap in inches of split pages (-L). */
    extern double splitOverlap;

    /** @brief Rotation angle (-r). */
    extern int rotation_g;

    /** @brief Non-zero to rotate each image to fit (-r auto). */
    extern int auto_rotate_g;

    /** @brief Name of the input file. */
    extern char *filename;

    /** @brief Document title (-t). */
    extern char *title;

    /** @brief Document creator (-C). */
    extern char *creator;

    /** @brief The PageOrientation DSC comment (-P), or empty. */
    extern char pageOrientation[12];

    /** @brief Non-zero to use imagemask instead of image (-m). */
    extern int useImagemask;

    /** @brief Resolution unit (-x, -y, or from the file). */
    extern uint16_t res_unit;

    /** @brief Characters left on the current ASCII85 line. */
    extern int ascii85breaklen;

    /** @brief SamplesPerPixel of the current image. */
    extern uint16_t samplesperpixel;

    /** @brief BitsPerSample of the current image. */
    extern uint16_t bitspersample;

    /** @brief PlanarConfiguration of the current image. */
    extern uint16_t planarconfiguration;

    /** @brief PhotometricInterpretation of the current image. */
    extern uint16_t photometric;

    /** @brief Compression of the current image. */
    extern uint16_t compression;

    /** @brief ExtraSamples of the current image. */
    extern uint16_t extrasamples;

    /** @brief Non-zero if the current image has an alpha channel. */
    extern int alpha;

    /** @brief Bytes in a row of the input. */
    extern tsize_t tf_bytesperrow;

    /** @brief Rows in a strip of the current image. */
    extern uint32_t tf_rowsperstrip;

    /** @brief Strips in the current image. */
    extern uint32_t tf_numberstrips;

    /** @brief The hexadecimal digits. */
    extern const char *hex;

    /** @brief Allocate, refusing more than the -M limit. */
    void *limitMalloc(tmsize_t s);

    /** @brief Whether the current image can be converted. */
    int checkImage(TIFF *tif);

    /**
     * @brief Write the operators which place and rotate an image; non-zero on
     * failure.
     */
    int psRotateImage(FILE *fd, int rotation, double pswidth, double psheight,
                      double left_offset, double bottom_offset);

    /**
     * @brief Write the operators which place, rotate and scale an image;
     * non-zero on failure.
     */
    int psScaleImage(FILE *fd, double scale, int rotation, int center,
                     double reqwidth, double reqheight, double pswidth,
                     double psheight, double left_offset, double bottom_offset);

    /** @brief Write the page size operators; non-zero on failure. */
    int psPageSize(FILE *fd, int rotation, double pgwidth, double pgheight,
                   double reqwidth, double reqheight, double pswidth,
                   double psheight);

    /**
     * @brief Write an image over several pages, updating *npages; the number of
     * pages written so far, or -1.
     */
    int psMaskImage(FILE *fd, TIFF *tif, int rotation, int center, int *npages,
                    double pixwidth, double pixheight, double left_margin,
                    double bottom_margin, double pgwidth, double pgheight,
                    double pswidth, double psheight, double scale);

    /**
     * @brief Set the scale of an image and, before the first page, write the
     * document header; non-zero on failure.
     */
    int psStart(FILE *fd, int npages, int auto_rotate, int *rotation,
                double *scale, double ox, double oy, double pgwidth,
                double pgheight, double reqwidth, double reqheight,
                double pswidth, double psheight, double left_offset,
                double bottom_offset);

    /**
     * @brief Set the size of the area of a page which holds the image; returns
     * 0.
     */
    int get_viewport(double pgwidth, double pgheight, double pswidth,
                     double psheight, double *view_width, double *view_height,
                     int rotation);

    /**
     * @brief Convert the directories of a file; the pages written so far, or -1
     * on failure (1 if the viewport cannot be set).
     */
    int TIFF2PS(FILE *fd, TIFF *tif, double pgwidth, double pgheight, double lm,
                double bm, int center);

    /** @brief Write the DSC header and the prologue. */
    void PSHead(FILE *fd, double pagewidth, double pageheight, double xoff,
                double yoff);

    /** @brief Write the DSC trailer. */
    void PSTail(FILE *fd, int npages);

    /** @brief The depth of the values of a colormap, 8 or 16. */
    int checkcmap(TIFF *tif, int n, uint16_t *r, uint16_t *g, uint16_t *b);

    /** @brief Swap the bytes of 16-bit samples, when the file needs it. */
    void PS_FlipBytes(unsigned char *buf, tsize_t count);

    /**
     * @brief Write an image as PostScript level 2 or 3; FALSE if it cannot be.
     */
    int PS_Lvl2page(FILE *fd, TIFF *tif, uint32_t w, uint32_t h);

    /** @brief Write one image. */
    void PSpage(FILE *fd, TIFF *tif, uint32_t w, uint32_t h);

    /** @brief Start a run of ASCII85 data. */
    void Ascii85Init(void);

    /** @brief Add one byte to the ASCII85 data being written. */
    void Ascii85Put(unsigned char code, FILE *fd);

    /** @brief Write the pending bytes and the end of data mark. */
    void Ascii85Flush(FILE *fd);

#ifdef EXP_ASCII85ENCODER
    /** @brief Encode a block as ASCII85 into a buffer; its length. */
    tsize_t Ascii85EncodeBlock(uint8_t *ascii85_p, unsigned f_eod,
                               const uint8_t *raw_p, tsize_t raw_l);
#endif

    /** @brief Print the usage text and exit with the given status. */
    void usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* TIFF2PS_H */
