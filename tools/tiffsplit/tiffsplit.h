/*
 * Copyright (c) 1992-1997 Sam Leffler
 * Copyright (c) 1992-1997 Silicon Graphics, Inc.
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

#ifndef TIFFSPLIT_H
#define TIFFSPLIT_H

/**
 * @file tiffsplit.h
 * @brief Declarations private to the modules of the tiffsplit tool.
 */

#include "tiffio.h"

/** @brief Size in bytes of #tiffsplit_fname, the output file name buffer. */
#define PATH_LENGTH 8192

/** @brief Initial value of #tiffsplit_maxMalloc, in bytes (256 MiB). */
#define DEFAULT_MAX_MALLOC (256 * 1024 * 1024)

/** @brief Number of the last output file made from one prefix. */
#define MAXFILES 9999999U

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Largest single allocation, in bytes, that tiffsplit permits.
     *
     * Zero disables the limit.  The -M option sets it, and main() also
     * passes it to TIFFOpenOptionsSetMaxSingleMemAlloc().  Defined in
     * alloc.c.
     */
    extern tmsize_t tiffsplit_maxMalloc;

    /**
     * @brief Output file name, without the ".tif" suffix.
     *
     * Before the first call to tiffsplit_newfilename() it holds the prefix from
     * the command line, or an empty string for the default prefix.
     * tiffsplit_newfilename() then maintains the name of the current output
     * file in it.  Defined in filename.c.
     */
    extern char tiffsplit_fname[PATH_LENGTH];

    /**
     * @brief Allocate memory, subject to the #tiffsplit_maxMalloc limit.
     *
     * If the limit is enabled and @p s is negative or larger than it, a
     * diagnostic is written to standard error and nothing is allocated.
     *
     * @param s Number of bytes to allocate.
     * @return The new block, to be released with _TIFFfree(), or NULL if
     *         the request is over the limit or the allocation fails.
     */
    void *tiffsplit_limitMalloc(tmsize_t s);

    /**
     * @brief Resize a block, subject to the #tiffsplit_maxMalloc limit.
     *
     * If the limit is enabled and @p s is negative or larger than it, a
     * diagnostic is written to standard error and @p buf is freed.  If the
     * request is within the limit but _TIFFrealloc() fails, @p buf is not
     * freed.
     *
     * @param buf Block to resize, or NULL.
     * @param s New size in bytes.
     * @return The resized block, or NULL if the request is over the limit
     *         or the reallocation fails.
     */
    void *tiffsplit_limitRealloc(void *buf, tmsize_t s);

    /**
     * @brief Set #tiffsplit_fname to the name of the next output file.
     *
     * A seven-digit sequence number, starting at 0000001, follows the
     * prefix.  The prefix is the one found in #tiffsplit_fname on the first
     * call, or "x" if #tiffsplit_fname was empty.  After #MAXFILES files, the
     * default prefix advances from "x" to "y" and then "z"; once "z" is used
     * up, or as soon as a given prefix is, a diagnostic is written to standard
     * error and the program exits with EXIT_FAILURE.
     *
     * The position in the sequence is kept between calls and cannot be
     * reset.  A given prefix must leave room in #tiffsplit_fname for the
     * number.
     */
    void tiffsplit_newfilename(void);

    /**
     * @brief Copy the current directory of @p in to @p out.
     *
     * Copies a fixed set of tags, then the image data as raw (still
     * encoded) strips or tiles.  Tags outside that set are not copied.
     * The output directory is not written here; the caller does that, for
     * example by closing @p out.
     *
     * @param in Input file, positioned on the directory to copy.
     * @param out Output file, open for writing.
     * @return 1 on success, or 0 if the byte counts are missing, a buffer
     *         cannot be allocated, or reading or writing the image data
     *         fails.
     */
    int tiffsplit_tiffcp(TIFF *in, TIFF *out);

#ifdef __cplusplus
}
#endif

#endif /* TIFFSPLIT_H */
