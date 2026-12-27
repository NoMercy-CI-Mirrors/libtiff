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
    extern uint32_t tnw;

    /** @brief Height of the thumbnail (-h). */
    extern uint32_t tnh;

    /** @brief Contrast curve (-c). */
    extern Contrast contrast;

    /**
     * @brief The pixels of the thumbnail, tnw by tnh, which main() allocates.
     */
    extern uint8_t *thumbnail;

    /**
     * @brief Photometric of the raster, which selects the direction of the
     * contrast curve; kept from one directory to the next.
     */
    extern uint16_t photometric;

    /**
     * @brief Copy one tag of the given type and count from in to out, if in has
     * it.
     */
    void cpTag(TIFF *in, TIFF *out, uint16_t tag, uint16_t count,
               TIFFDataType type);

    /** @brief Copy the tags of the table from in to out. */
    void cpTags(TIFF *in, TIFF *out);

    /**
     * @brief Copy the tags and the image data of the current directory of in to
     * out; 0 on failure.
     */
    int cpIFD(TIFF *in, TIFF *out);

    /**
     * @brief Build the map from the level of a filter window to a grey, for the
     * contrast curve and the photometric.
     */
    void setupCmap(void);

    /**
     * @brief Allocate the scale tables, which are tnw long, and build the bit
     * count table; exits if a table cannot be allocated.
     */
    void initScale(void);

    /**
     * @brief Scale the bilevel raster of rw by rh pixels into thumbnail; 0 on
     * failure.
     */
    int setImage(const uint8_t *br, uint32_t rw, uint32_t rh);

    /**
     * @brief Write the thumbnail of the current directory of in to out, as a
     * directory of its own with a SubIFD; 0 on failure.
     */
    int generateThumbnail(TIFF *in, TIFF *out);

    /** @brief Print the usage text and exit with the given status. */
    void usage(int code) TIFF_ATTRIBUTE((__noreturn__));

#ifdef __cplusplus
}
#endif

#endif /* THUMBNAIL_H */
