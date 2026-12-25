/*
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 *
 *  Revised:  2/18/01 BAR -- added syntax for extracting single images from
 *                          multi-image TIFF files.
 *
 *    New syntax is:  sourceFileName,image#
 *
 * image# ranges from 0..<n-1> where n is the # of images in the file.
 * There may be no white space between the comma and the filename or
 * image number.
 *
 *    Example:   tiffcp source.tif,1 destination.tif
 *
 * Copies the 2nd image in source.tif to the destination.
 *
 *****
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

#ifndef TIFFCP_H
#define TIFFCP_H

/**
 * @file tiffcp.h
 * @brief Declarations private to the modules of the tiffcp tool.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define streq(a, b) (strcmp(a, b) == 0)
#define strneq(a, b, n) (strncmp(a, b, n) == 0)

#define TRUE 1
#define FALSE 0

#define DEFAULT_MAX_MALLOC (256 * 1024 * 1024)

#define CopyField(tag, v)                                                      \
    do                                                                         \
    {                                                                          \
        if (TIFFGetField(in, tag, &(v)))                                       \
            TIFFSetField(out, tag, v);                                         \
    } while (0)
#define CopyFieldFloat(tag, v)                                                 \
    do                                                                         \
    {                                                                          \
        if (TIFFGetField(in, tag, &(v)))                                       \
            TIFFSetField(out, tag, (double)(v));                               \
    } while (0)
#define CopyField2(tag, v1, v2)                                                \
    do                                                                         \
    {                                                                          \
        if (TIFFGetField(in, tag, &(v1), &(v2)))                               \
            TIFFSetField(out, tag, v1, v2);                                    \
    } while (0)
#define CopyField4(tag, v1, v2, v3, v4)                                        \
    do                                                                         \
    {                                                                          \
        if (TIFFGetField(in, tag, &(v1), &(v2), &(v3), &(v4)))                 \
            TIFFSetField(out, tag, v1, v2, v3, v4);                            \
    } while (0)

#define CopyTag(tag, count, type) tiffcp_cpTag(in, out, tag, count, type)

typedef int (*copyFunc)(TIFF *in, TIFF *out, uint32_t l, uint32_t w,
                        uint16_t samplesperpixel);

/*
 * Copy Functions.
 */
#define DECLAREcpFunc(x)                                                       \
    static int x(TIFF *in, TIFF *out, uint32_t imagelength,                    \
                 uint32_t imagewidth, tsample_t spp)

#define DECLAREreadFunc(x)                                                     \
    int x(TIFF *in, uint8_t *buf, uint32_t imagelength, uint32_t imagewidth,   \
          tsample_t spp)
typedef int (*readFunc)(TIFF *, uint8_t *, uint32_t, uint32_t, tsample_t);

#define DECLAREwriteFunc(x)                                                    \
    int x(TIFF *out, uint8_t *buf, uint32_t imagelength, uint32_t imagewidth,  \
          tsample_t spp)
typedef int (*writeFunc)(TIFF *, uint8_t *, uint32_t, uint32_t, tsample_t);

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Largest single allocation in bytes, 0 for no limit (-m). */
    extern tmsize_t tiffcp_maxMalloc;

    /** @brief Write tiles (1) or strips (0); -1 to follow the input. */
    extern int tiffcp_outtiled;

    /** @brief Tile width of the output, (uint32_t)-1 if not given. */
    extern uint32_t tiffcp_tilewidth;

    /** @brief Tile length of the output, (uint32_t)-1 if not given. */
    extern uint32_t tiffcp_tilelength;

    /** @brief Planar configuration of the output. */
    extern uint16_t tiffcp_config;

    /** @brief Compression scheme of the output. */
    extern uint16_t tiffcp_compression;

    /** @brief LERC maximum error. */
    extern double tiffcp_max_z_error;

    /** @brief JPEG 2000 target PSNR, 0 for none. */
    extern double tiffcp_jpeg2000_psnr;

    /** @brief JPEG 2000 target compression ratio, 0 for none. */
    extern double tiffcp_jpeg2000_ratio;

    /** @brief Lerc2 version, -1 if not given. */
    extern int tiffcp_lerc_version;

    /** @brief Predictor of the output. */
    extern uint16_t tiffcp_predictor;

    /** @brief Compression level, -1 if not given. */
    extern int tiffcp_preset;

    /** @brief Fill order of the output, 0 to copy the input's. */
    extern uint16_t tiffcp_fillorder;

    /** @brief Rows per strip of the output, 0 if not given. */
    extern uint32_t tiffcp_rowsperstrip;

    /** @brief Group 3 options of the output. */
    extern uint32_t tiffcp_g3opts;

    /** @brief Ignore read errors (-i). */
    extern int tiffcp_ignore;

    /** @brief Group 3 options given by -c, (uint32_t)-1 if none. */
    extern uint32_t tiffcp_defg3opts;

    /** @brief JPEG quality. */
    extern int tiffcp_quality;

    /** @brief Photometric interpretation of JPEG output. */
    extern int tiffcp_jpeg_photometric;

    /** @brief Compression given by -c, (uint16_t)-1 if none. */
    extern uint16_t tiffcp_defcompression;

    /** @brief Predictor given by -c, (uint16_t)-1 if none. */
    extern uint16_t tiffcp_defpredictor;

    /** @brief Compression level given by -c, -1 if none. */
    extern int tiffcp_defpreset;

    /** @brief Deflate or LERC subcodec, -1 if not given. */
    extern int tiffcp_subcodec;

    /** @brief JPEG XL effort, -1 if not given. */
    extern int tiffcp_jxl_effort;

    /** @brief JPEG XL distance, -1 if not given. */
    extern double tiffcp_jxl_distance;

    /** @brief JPEG XL alpha distance, -1 if not given. */
    extern double tiffcp_jxl_alpha_distance;

    /** @brief Separator of image numbers in an input name (-,). */
    extern char tiffcp_comma;

    /** @brief Bias image to subtract from the inputs, or NULL (-b). */
    extern TIFF *tiffcp_bias;

    /** @brief Next page number to write; -1 with a single input. */
    extern int tiffcp_pageNum;

    /** @brief Number the output pages in sequence (-x). */
    extern int tiffcp_pageInSeq;

    /** @brief Allocate, refusing sizes over the limit. */
    void *tiffcp_limitMalloc(tmsize_t s);

    /**
     * @brief Seek to the next image named in imageSpec; returns 0 if there is
     * none.
     */
    int tiffcp_nextSrcImage(TIFF *tif, char **imageSpec);

    /**
     * @brief Open an input, given as a filename optionally followed by image
     * numbers.
     */
    TIFF *tiffcp_openSrcImage(char **imageSpec);

    /**
     * @brief Parse the argument of -o; returns 0 if it is not a valid offset.
     */
    int tiffcp_ParseOffset(const char *arg, uint64_t *value);

    /** @brief Close the output of a failed run, and remove it if removable. */
    void tiffcp_AbandonOutput(TIFF *out, const char *name, int removable);

    /** @brief Parse a -c argument; returns 0 for an unknown scheme. */
    int tiffcp_processCompressOptions(char *opt);

    /** @brief Print the usage text and exit with code. */
    void tiffcp_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

    /** @brief Write the output directory, with the input's EXIF directory. */
    int tiffcp_cpWriteDirectory(TIFF *in, TIFF *out);

    /** @brief Copy the input's EXIF directory to an output directory. */
    int tiffcp_cpExif(TIFF *in, TIFF *out, tdir_t outdir);

    /**
     * @brief Test whether an EXIF tag can be copied, optionally warning if not.
     */
    int tiffcp_cpExifTagCopyable(TIFF *in, uint32_t tag, int warn);

    /** @brief Copy one tag from the input to the output. */
    void tiffcp_cpTag(TIFF *in, TIFF *out, uint16_t tag, uint16_t count,
                      TIFFDataType type);

    /** @brief Copy the tags of YCbCr samples which are not converted. */
    void tiffcp_cpYCbCrTags(TIFF *in, TIFF *out);

    /** @brief Copy the current directory of the input to the output. */
    int tiffcp_tiffcp(TIFF *in, TIFF *out);

    /** @brief Copy an image through a buffer holding all of it. */
    int tiffcp_cpImage(TIFF *in, TIFF *out, readFunc fin, writeFunc fout,
                       uint32_t imagelength, uint32_t imagewidth,
                       tsample_t spp);

    /** @brief Read contiguous strips into an image buffer. */
    DECLAREreadFunc(tiffcp_readContigStripsIntoBuffer);

    /** @brief Read separate strips into a contiguous image buffer. */
    DECLAREreadFunc(tiffcp_readSeparateStripsIntoBuffer);

    /** @brief Read contiguous tiles into an image buffer. */
    DECLAREreadFunc(tiffcp_readContigTilesIntoBuffer);

    /** @brief Read separate tiles into a contiguous image buffer. */
    DECLAREreadFunc(tiffcp_readSeparateTilesIntoBuffer);

    /** @brief Write an image buffer as contiguous strips. */
    DECLAREwriteFunc(tiffcp_writeBufferToContigStrips);

    /** @brief Write an image buffer as separate strips. */
    DECLAREwriteFunc(tiffcp_writeBufferToSeparateStrips);

    /** @brief Write an image buffer as contiguous tiles. */
    DECLAREwriteFunc(tiffcp_writeBufferToContigTiles);

    /** @brief Write an image buffer as separate tiles. */
    DECLAREwriteFunc(tiffcp_writeBufferToSeparateTiles);

    /** @brief Select the routine which copies the image data. */
    copyFunc tiffcp_pickCopyFunc(TIFF *in, TIFF *out, uint16_t bitspersample,
                                 uint16_t samplesperpixel);

#ifdef __cplusplus
}
#endif

#endif /* TIFFCP_H */
