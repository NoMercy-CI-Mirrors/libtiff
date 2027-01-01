/*
 * Copyright (c) 1994-1997 Sam Leffler
 * Copyright (c) 1994-1997 Silicon Graphics, Inc.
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

#ifndef THUMBNAIL_H
#define THUMBNAIL_H

/**
 * @file thumbnail.h
 * @brief Declarations private to the modules of the thumbnail tool.
 */

#include <stdint.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

typedef enum
{
    EXP50,
    EXP60,
    EXP70,
    EXP80,
    EXP90,
    EXP,
    LINEAR
} Contrast;

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Width of the thumbnail (-w). */
    extern uint32_t thumbnail_tnw;

    /** @brief Height of the thumbnail (-h). */
    extern uint32_t thumbnail_tnh;

    /** @brief Contrast curve (-c). */
    extern Contrast thumbnail_contrast;

    /**
     * @brief The pixels of the thumbnail, thumbnail_tnw by thumbnail_tnh, which
     * main() allocates.
     */
    extern uint8_t *thumbnail_thumbnail;

    /**
     * @brief Photometric of the raster, which selects the direction of the
     * contrast curve; kept from one directory to the next.
     */
    extern uint16_t thumbnail_photometric;

    /** @brief The source width for which the stepping tables were made. */
    extern uint32_t thumbnail_stepSrcWidth;

    /** @brief The thumbnail width for which the stepping tables were made. */
    extern uint32_t thumbnail_stepDstWidth;

    /** @brief The mask of the first byte of each filter window. */
    extern uint8_t *thumbnail_src0;

    /** @brief The number of whole bytes of each filter window. */
    extern uint16_t *thumbnail_src1;

    /** @brief The mask of the last byte of each filter window. */
    extern uint8_t *thumbnail_src2;

    /** @brief The byte of a source row at which each filter window starts. */
    extern uint32_t *thumbnail_rowoff;

    /** @brief The width of each filter window in pixels. */
    extern uint32_t *thumbnail_winwidth;

    /** @brief The grey of each level of a filter window. */
    extern uint8_t thumbnail_cmap[256];

    /** @brief The number of bits set in each byte value. */
    extern uint8_t thumbnail_bits[256];

    /**
     * @brief Copy one tag of the given type and count from in to out, if in has
     * it.
     */
    void thumbnail_cpTag(TIFF *in, TIFF *out, uint16_t tag, uint16_t count,
                         TIFFDataType type);

    /** @brief Copy the tags of the table from in to out. */
    void thumbnail_cpTags(TIFF *in, TIFF *out);

    /**
     * @brief Copy the tags and the image data of the current directory of in to
     * out; 0 on failure.
     */
    int thumbnail_cpIFD(TIFF *in, TIFF *out);

    /**
     * @brief Build the map from the level of a filter window to a grey, for the
     * contrast curve and the photometric.
     */
    void thumbnail_setupCmap(void);

    /**
     * @brief Allocate the scale tables, which are thumbnail_tnw long, and build
     * the bit count table; exits if a table cannot be allocated.
     */
    void thumbnail_initScale(void);

    /**
     * @brief Scale the bilevel raster of rw by rh pixels into
     * thumbnail_thumbnail; 0 on failure.
     */
    int thumbnail_setImage(const uint8_t *br, uint32_t rw, uint32_t rh);

    /**
     * @brief Write the thumbnail of the current directory of in to out, as a
     * directory of its own with a SubIFD; 0 on failure.
     */
    int thumbnail_generateThumbnail(TIFF *in, TIFF *out);

    /** @brief Copy the strips of in to out as they are; 0 on failure. */
    int thumbnail_cpStrips(TIFF *in, TIFF *out);

    /** @brief Copy the tiles of in to out as they are; 0 on failure. */
    int thumbnail_cpTiles(TIFF *in, TIFF *out);

    /** @brief Fill thumbnail_bits. */
    void thumbnail_setupBitsTables(void);

    /**
     * @brief Set the entries from 1 to n - 1 of pct to an exponential curve
     * over its first p percent and to 0 after that; n is 256 in the tool.
     */
    void thumbnail_expFill(float pct[], uint32_t p, uint32_t n);

    /**
     * @brief Make the tables of the filter windows of a source row of sw
     * pixels, if they were made for another source or thumbnail width.
     */
    void thumbnail_setupStepTables(uint32_t sw);

    /**
     * @brief Write one row of the thumbnail from the nrows source rows, using
     * the stepping tables and thumbnail_cmap.
     */
    void thumbnail_setrow(uint8_t *row, uint32_t nrows, const uint8_t *rows[]);

    /**
     * @brief Scale the raster of rw by rh pixels into thumbnail_thumbnail,
     * with the stepping tables already made for rw.
     */
    void thumbnail_setImage1(const uint8_t *br, uint32_t rw, uint32_t rh);

    /** @brief Print the usage text and exit with the given status. */
    void thumbnail_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* THUMBNAIL_H */
