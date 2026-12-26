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

#ifndef TIFFCMP_H
#define TIFFCMP_H

/**
 * @file tiffcmp.h
 * @brief Declarations private to the modules of the tiffcmp tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Data differences still to list before the program exits, or 0 to
     * list every one (-l, -z).
     */
    extern int tiffcmp_stopondiff;

    /** @brief Whether to stop at the first differing tag (cleared by -t). */
    extern int tiffcmp_stoponfirsttag;

    /** @brief BitsPerSample of the first file's current image. */
    extern uint16_t tiffcmp_bitspersample;

    /** @brief SamplesPerPixel of the first file's current image. */
    extern uint16_t tiffcmp_samplesperpixel;

    /** @brief SampleFormat of the first file's current image. */
    extern uint16_t tiffcmp_sampleformat;

    /** @brief ImageWidth of the first file's current image. */
    extern uint32_t tiffcmp_imagewidth;

    /** @brief ImageLength of the first file's current image. */
    extern uint32_t tiffcmp_imagelength;

    /** @brief Set once a difference has been reported. */
    extern int tiffcmp_differences;

    /** @brief Set once the files could not be compared. */
    extern int tiffcmp_comparefailed;

    /**
     * @brief Record a data difference, and exit once the number to list has
     * been reported.
     */
    void tiffcmp_NoteDataDifference(void);

    /** @brief Print the usage text and exit with the given status. */
    void tiffcmp_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

    /**
     * @brief Compare the current directories of two files; 0 if the comparison
     * must not go on.
     */
    int tiffcmp_tiffcmp(TIFF *tif1, TIFF *tif2);

    /**
     * @brief Compare the tags of two directories; 0 at the first difference
     * unless -t was given.
     */
    int tiffcmp_cmptags(TIFF *tif1, TIFF *tif2);

    /**
     * @brief Whether tiffcmp_ContigCompare() compares samples of the current
     * depth and format.
     */
    int tiffcmp_ContigSupported(void);

    /**
     * @brief Compare two scanlines of sample, or of all samples if it is -1, of
     * size bytes.
     */
    int tiffcmp_ContigCompare(int sample, uint32_t row, unsigned char *p1,
                              unsigned char *p2, tsize_t size);

    /** @brief Report two differing integer samples, or packed bytes. */
    void tiffcmp_PrintIntDiff(uint32_t row, int sample, uint32_t pix,
                              uint32_t w1, uint32_t w2);

    /** @brief Report two differing floating-point samples. */
    void tiffcmp_PrintFloatDiff(uint32_t row, int sample, uint32_t pix,
                                double w1, double w2);

    /**
     * @brief Compare one sample of a contiguous scanline with the scanline of
     * that sample's plane.
     */
    int tiffcmp_SeparateCompare(int reversed, int sample, uint32_t row,
                                unsigned char *cp1, unsigned char *p2);

    /** @brief Compare a SHORT tag; 0 if it differs. */
    int tiffcmp_CheckShortTag(TIFF *tif1, TIFF *tif2, int tag,
                              const char *name);

    /** @brief Compare a tag of two SHORT values; 0 if it differs. */
    int tiffcmp_CheckShort2Tag(TIFF *tif1, TIFF *tif2, int tag,
                               const char *name);

    /** @brief Compare a counted SHORT array tag; 0 if it differs. */
    int tiffcmp_CheckShortArrayTag(TIFF *tif1, TIFF *tif2, int tag,
                                   const char *name);

    /** @brief Compare a LONG tag; 0 if it differs. */
    int tiffcmp_CheckLongTag(TIFF *tif1, TIFF *tif2, int tag, const char *name);

    /** @brief Compare a float tag; 0 if it differs. */
    int tiffcmp_CheckFloatTag(TIFF *tif1, TIFF *tif2, int tag,
                              const char *name);

    /** @brief Compare a string tag; 0 if it differs. */
    int tiffcmp_CheckStringTag(TIFF *tif1, TIFF *tif2, int tag,
                               const char *name);

    /**
     * @brief Report that a file could not be read at a scanline, of sample s
     * unless it is -1.
     */
    void tiffcmp_leof(const char *name, uint32_t row, int s);

#ifdef __cplusplus
}
#endif

#endif /* TIFFCMP_H */
