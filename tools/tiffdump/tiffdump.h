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

#ifndef TIFFDUMP_H
#define TIFFDUMP_H

/**
 * @file tiffdump.h
 * @brief Declarations private to the modules of the tiffdump tool.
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

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Name the program was run by, for the usage text. */
    extern char *tiffdump_appname;

    /** @brief Name of the file being dumped, for diagnostics. */
    extern char *tiffdump_curfile;

    /** @brief The file's byte order differs from the host's. */
    extern int tiffdump_swabflag;

    /** @brief The host is big-endian; set by main(). */
    extern int tiffdump_bigendian;

    /** @brief The file is a BigTIFF; main() clears it for each file. */
    extern int tiffdump_bigtiff;

    /** @brief Most values printed of one entry (-m). */
    extern uint32_t tiffdump_maxitems;

    /** @brief Print integer values in hexadecimal (-h). */
    extern unsigned int tiffdump_hex_mode;

    /** @brief Print the usage text and exit with a failure status. */
    void tiffdump_usage(void) TIFF_ATTRIBUTE((__noreturn__));

    /**
     * @brief Print the header and directories of the file open on fd, starting
     * at diroff if it is not 0.
     */
    void tiffdump_dump(int fd, uint64_t diroff);

    /**
     * @brief Read and print the directory at off, the ix-th, and return the
     * offset of the next, or 0.
     */
    uint64_t tiffdump_ReadDirectory(int fd, unsigned int ix, uint64_t off);

    /** @brief Print the name and number of a tag. */
    void tiffdump_PrintTag(FILE *fd, uint16_t tag);

    /** @brief Print the name and number of a field type. */
    void tiffdump_PrintType(FILE *fd, uint16_t type);

    /** @brief Print cc characters, escaping what does not print. */
    void tiffdump_PrintASCII(FILE *fd, uint32_t cc, const unsigned char *cp);

    /** @brief Print count values of the given type. */
    void tiffdump_PrintData(FILE *fd, uint16_t type, uint32_t count,
                            unsigned char *data);

    /** @brief Report that reading what failed, and exit. */
    void tiffdump_ReadError(const char *what) TIFF_ATTRIBUTE((__noreturn__));

    /** @brief Report a diagnostic about the current file. */
    void tiffdump_Error(const char *fmt, ...)
        TIFF_ATTRIBUTE((__format__(__printf__, 1, 2)));

    /** @brief Report a diagnostic about the current file, and exit. */
    void tiffdump_Fatal(const char *fmt, ...) TIFF_ATTRIBUTE((__noreturn__))
        TIFF_ATTRIBUTE((__format__(__printf__, 1, 2)));

#ifdef __cplusplus
}
#endif

#endif /* TIFFDUMP_H */
