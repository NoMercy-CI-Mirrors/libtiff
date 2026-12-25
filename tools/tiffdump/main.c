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

#include "libport.h"
#include "tif_config.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_FCNTL_H
#include <fcntl.h>
#endif

#ifdef HAVE_SYS_TYPES_H
#include <sys/types.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "tiffdump.h"

#ifndef O_BINARY
#define O_BINARY 0
#endif

#if !HAVE_DECL_OPTARG
extern int optind;
extern char *optarg;
#endif

int main(int argc, char *argv[])
{
    int one = 1, fd;
    int multiplefiles = (argc > 1);
    int c;
    uint64_t diroff = 0;
    long v;
    tiffdump_hex_mode = 0;
    tiffdump_bigendian = (*(char *)&one == 0);

    tiffdump_appname = argv[0];
    while ((c = getopt(argc, argv, "m:o:h")) != -1)
    {
        switch (c)
        {
            case 'h': /* print values in hex */
                tiffdump_hex_mode = 1;
                break;
            case 'o':
                v = strtol(optarg, NULL, 0);
                if (v < 0)
                {
                    tiffdump_usage();
                }
                diroff = (uint64_t)v;
                break;
            case 'm':
                v = strtol(optarg, NULL, 0);
                if (v < 0)
                {
                    tiffdump_usage();
                }
                tiffdump_maxitems = (uint32_t)v;
                break;
            default:
                tiffdump_usage();
        }
    }
    if (optind >= argc)
    {
        tiffdump_usage();
    }
    for (; optind < argc; optind++)
    {
        fd = open(argv[optind], O_RDONLY | O_BINARY, 0);
        if (fd < 0)
        {
            fprintf(stderr, "%s: %s: %s\n", argv[0], argv[optind],
                    strerror(errno));
            return (EXIT_FAILURE);
        }
        if (multiplefiles)
        {
            printf("%s:\n", argv[optind]);
        }
        tiffdump_curfile = argv[optind];
        tiffdump_swabflag = 0;
        tiffdump_bigtiff = 0;
        tiffdump_dump(fd, diroff);
        close(fd);
    }
    return (EXIT_SUCCESS);
}
