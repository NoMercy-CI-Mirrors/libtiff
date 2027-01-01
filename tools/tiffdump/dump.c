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

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_SYS_TYPES_H
#include <sys/types.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "tiffdump.h"
#include "tiffio.h"
#include "tiffiop.h"

static union
{
    TIFFHeaderClassic classic;
    TIFFHeaderBig big;
    TIFFHeaderCommon common;
} hdr;

void tiffdump_dump(int fd, uint64_t diroff)
{
    unsigned i, j;
    uint64_t *visited_diroff = NULL;
    unsigned int count_visited_dir = 0;

    _TIFF_lseek_f(fd, (_TIFF_off_t)0, 0);
    if (read(fd, (char *)&hdr, sizeof(TIFFHeaderCommon)) !=
        sizeof(TIFFHeaderCommon))
    {
        tiffdump_ReadError("TIFF header");
    }
    if (hdr.common.tiff_magic != TIFF_BIGENDIAN &&
        hdr.common.tiff_magic != TIFF_LITTLEENDIAN &&
#if HOST_BIGENDIAN
        /* MDI is sensitive to the host byte order, unlike TIFF */
        MDI_BIGENDIAN != hdr.common.tiff_magic
#else
        MDI_LITTLEENDIAN != hdr.common.tiff_magic
#endif
    )
    {
        tiffdump_Fatal("Not a TIFF or MDI file, bad magic number %u (%#x)",
                       hdr.common.tiff_magic, hdr.common.tiff_magic);
    }
    if (hdr.common.tiff_magic == TIFF_BIGENDIAN ||
        hdr.common.tiff_magic == MDI_BIGENDIAN)
    {
        tiffdump_swabflag = !tiffdump_bigendian;
    }
    else
    {
        tiffdump_swabflag = tiffdump_bigendian;
    }
    if (tiffdump_swabflag)
    {
        TIFFSwabShort(&hdr.common.tiff_version);
    }
    if (hdr.common.tiff_version == 42)
    {
        if (read(fd,
                 ((char *)&hdr.classic) +
                     offsetof(TIFFHeaderClassic, tiff_diroff),
                 4) != 4)
        {
            tiffdump_ReadError("TIFF header");
        }
        if (tiffdump_swabflag)
        {
            TIFFSwabLong(&hdr.classic.tiff_diroff);
        }
        printf("Magic: %#x <%s-endian> Version: %#x <%s>\n",
               (unsigned)hdr.classic.tiff_magic,
               hdr.classic.tiff_magic == TIFF_BIGENDIAN ? "big" : "little",
               (unsigned)42, "ClassicTIFF");
        if (diroff == 0)
        {
            diroff = hdr.classic.tiff_diroff;
        }
    }
    else if (hdr.common.tiff_version == 43)
    {
        if (read(fd,
                 ((char *)&hdr.big) + offsetof(TIFFHeaderBig, tiff_offsetsize),
                 12) != 12)
        {
            tiffdump_ReadError("TIFF header");
        }
        if (tiffdump_swabflag)
        {
            TIFFSwabShort(&hdr.big.tiff_offsetsize);
            TIFFSwabShort(&hdr.big.tiff_unused);
            TIFFSwabLong8(&hdr.big.tiff_diroff);
        }
        printf("Magic: %#x <%s-endian> Version: %#x <%s>\n",
               (unsigned)hdr.big.tiff_magic,
               hdr.big.tiff_magic == TIFF_BIGENDIAN ? "big" : "little",
               (unsigned)43, "BigTIFF");
        printf("OffsetSize: %#x Unused: %#x\n",
               (unsigned)hdr.big.tiff_offsetsize,
               (unsigned)hdr.big.tiff_unused);
        if (diroff == 0)
        {
            diroff = hdr.big.tiff_diroff;
        }
        tiffdump_bigtiff = 1;
    }
    else
    {
        tiffdump_Fatal("Not a TIFF file, bad version number %u (%#x)",
                       hdr.common.tiff_version, hdr.common.tiff_version);
    }
    for (i = 0; diroff != 0; i++)
    {
        for (j = 0; j < count_visited_dir; j++)
        {
            if (visited_diroff[j] == diroff)
            {
                free(visited_diroff);
                tiffdump_Fatal(
                    "Cycle detected in chaining of TIFF directories!");
            }
        }
        {
            size_t alloc_size;
            alloc_size = TIFFSafeMultiply(size_t, (count_visited_dir + 1),
                                          sizeof(uint64_t));
            if (alloc_size == 0)
            {
                if (visited_diroff)
                {
                    free(visited_diroff);
                }
                visited_diroff = 0;
            }
            else
            {
                uint64_t *new_visited_diroff =
                    (uint64_t *)realloc(visited_diroff, alloc_size);
                if (new_visited_diroff == NULL)
                {
                    free(visited_diroff);
                }
                visited_diroff = new_visited_diroff;
            }
        }
        if (!visited_diroff)
        {
            tiffdump_Fatal("Out of memory");
        }
        visited_diroff[count_visited_dir] = diroff;
        count_visited_dir++;

        if (i > 0)
        {
            putchar('\n');
        }
        diroff = tiffdump_ReadDirectory(fd, i, diroff);
    }
    if (visited_diroff)
    {
        free(visited_diroff);
    }
}

static const int datawidth[] = {
    0, /* 00 = undefined */
    1, /* 01 = TIFF_BYTE */
    1, /* 02 = TIFF_ASCII */
    2, /* 03 = TIFF_SHORT */
    4, /* 04 = TIFF_LONG */
    8, /* 05 = TIFF_RATIONAL */
    1, /* 06 = TIFF_SBYTE */
    1, /* 07 = TIFF_UNDEFINED */
    2, /* 08 = TIFF_SSHORT */
    4, /* 09 = TIFF_SLONG */
    8, /* 10 = TIFF_SRATIONAL */
    4, /* 11 = TIFF_FLOAT */
    8, /* 12 = TIFF_DOUBLE */
    4, /* 13 = TIFF_IFD */
    0, /* 14 = undefined */
    0, /* 15 = undefined */
    8, /* 16 = TIFF_LONG8 */
    8, /* 17 = TIFF_SLONG8 */
    8, /* 18 = TIFF_IFD8 */
};
#define NWIDTHS (sizeof(datawidth) / sizeof(datawidth[0]))

/*
 * Read the next TIFF directory from a file
 * and convert it to the internal format.
 * We read directories sequentially.
 */
uint64_t tiffdump_ReadDirectory(int fd, unsigned int ix, uint64_t off)
{
    uint16_t dircount;
    uint32_t direntrysize;
    void *dirmem = NULL;
    uint64_t nextdiroff = 0;
    uint32_t n;
    tmsize_t nread;
    tmsize_t dirsize;
    uint8_t *dp;
    uint8_t *dirend;

    if (off == 0) /* no more directories */
    {
        goto done;
    }
    if (_TIFF_lseek_f(fd, (_TIFF_off_t)off, SEEK_SET) != (_TIFF_off_t)off)
    {
        tiffdump_Fatal("Seek error accessing TIFF directory");
    }
    if (!tiffdump_bigtiff)
    {
        if (read(fd, (char *)&dircount, sizeof(uint16_t)) != sizeof(uint16_t))
        {
            tiffdump_ReadError("directory count");
        }
        if (tiffdump_swabflag)
        {
            TIFFSwabShort(&dircount);
        }
        direntrysize = 12;
    }
    else
    {
        uint64_t dircount64 = 0;
        if (read(fd, (char *)&dircount64, sizeof(uint64_t)) != sizeof(uint64_t))
        {
            tiffdump_ReadError("directory count");
        }
        if (tiffdump_swabflag)
        {
            TIFFSwabLong8(&dircount64);
        }
        if (dircount64 > 0xFFFF)
        {
            tiffdump_Error("Sanity check on directory count failed");
            goto done;
        }
        dircount = (uint16_t)dircount64;
        direntrysize = 20;
    }
    dirsize =
        _TIFFMultiplySSize(NULL, dircount, direntrysize, "directory size");
    if (dirsize == 0 && dircount != 0)
    {
        tiffdump_Fatal("Integer overflow reading TIFF directory");
    }

    if (dirsize > INT_MAX)
    {
        tiffdump_Fatal("TIFF directory too large");
    }

    /* _TIFFmalloc(0) returns NULL, so allocate a byte for a directory
     * with no entries. */
    dirmem = _TIFFmalloc(dirsize > 0 ? dirsize : 1);
    if (dirmem == NULL)
    {
        tiffdump_Fatal("No space for TIFF directory");
    }

    nread = (tmsize_t)read(fd, (char *)dirmem, (uint32_t)dirsize);
    if (nread < 0 || nread != dirsize)
    {
        if (nread <= 0)
        {
            n = 0;
        }
        else
        {
            n = (uint32_t)(nread / direntrysize);
        }

        tiffdump_Error("Could only read %" PRIu32 " of %" PRIu16
                       " entries in directory at offset %" PRIu64,
                       n, dircount, off);
        dircount = (uint16_t)n;
        nextdiroff = 0;
    }
    else
    {
        if (!tiffdump_bigtiff)
        {
            uint32_t nextdiroff32;
            if (read(fd, (char *)&nextdiroff32, sizeof(uint32_t)) !=
                sizeof(uint32_t))
            {
                nextdiroff32 = 0;
            }
            if (tiffdump_swabflag)
            {
                TIFFSwabLong(&nextdiroff32);
            }
            nextdiroff = nextdiroff32;
        }
        else
        {
            if (read(fd, (char *)&nextdiroff, sizeof(uint64_t)) !=
                sizeof(uint64_t))
            {
                nextdiroff = 0;
            }
            if (tiffdump_swabflag)
            {
                TIFFSwabLong8(&nextdiroff);
            }
        }
    }
    printf("Directory %u: offset %" PRIu64 " (%#" PRIx64 ") next %" PRIu64
           " (%#" PRIx64 ")\n",
           ix, off, off, nextdiroff, nextdiroff);
    /* Walk only the entries that were read: dircount has been reduced to
     * the whole entries in nread bytes, and the end pointer makes that
     * bound explicit. */
    dirend = (uint8_t *)dirmem + (nread > 0 ? (size_t)nread : 0);
    for (dp = (uint8_t *)dirmem, n = dircount;
         n > 0 && (size_t)(dirend - dp) >= (size_t)direntrysize; n--)
    {
        uint16_t tag;
        uint16_t type;
        uint16_t typewidth;
        uint64_t count;
        uint64_t datasize;
        int datafits;
        void *datamem = NULL;
        void *datavalptr = NULL;
        uint64_t dataoffset;
        int datatruncated;
        int datasizeoverflow;

        memcpy(&tag, dp, sizeof(uint16_t));
        if (tiffdump_swabflag)
        {
            TIFFSwabShort(&tag);
        }
        dp += sizeof(uint16_t);
        memcpy(&type, dp, sizeof(uint16_t));
        dp += sizeof(uint16_t);
        if (tiffdump_swabflag)
        {
            TIFFSwabShort(&type);
        }
        tiffdump_PrintTag(stdout, tag);
        putchar(' ');
        tiffdump_PrintType(stdout, type);
        putchar(' ');
        if (!tiffdump_bigtiff)
        {
            uint32_t count32;
            memcpy(&count32, dp, sizeof(uint32_t));
            if (tiffdump_swabflag)
            {
                TIFFSwabLong(&count32);
            }
            dp += sizeof(uint32_t);
            count = count32;
        }
        else
        {
            memcpy(&count, dp, sizeof(uint64_t));
            if (tiffdump_swabflag)
            {
                TIFFSwabLong8(&count);
            }
            dp += sizeof(uint64_t);
        }
        printf("%" PRIu64 "<", count);
        if (type >= NWIDTHS)
        {
            typewidth = 0;
        }
        else
        {
            typewidth = (uint16_t)datawidth[type];
        }
        datasize = TIFFSafeMultiply(uint64_t, count, typewidth);
        datasizeoverflow = (typewidth > 0 && datasize / typewidth != count);
        datafits = 1;
        datavalptr = (void *)dp;
        dataoffset = 0;
        datatruncated = 0;
        if (!tiffdump_bigtiff)
        {
            if (datasizeoverflow || datasize > 4)
            {
                uint32_t dataoffset32;
                datafits = 0;
                memcpy(&dataoffset32, dp, sizeof(uint32_t));
                if (tiffdump_swabflag)
                {
                    TIFFSwabLong(&dataoffset32);
                }
                dataoffset = dataoffset32;
            }
            dp += sizeof(uint32_t);
        }
        else
        {
            if (datasizeoverflow || datasize > 8)
            {
                datafits = 0;
                memcpy(&dataoffset, dp, sizeof(uint64_t));
                if (tiffdump_swabflag)
                {
                    TIFFSwabLong8(&dataoffset);
                }
            }
            dp += sizeof(uint64_t);
        }
        if (datasizeoverflow || datasize > 0x10000)
        {
            datatruncated = 1;
            count = (uint64_t)(0x10000 / typewidth);
            datasize = TIFFSafeMultiply(uint64_t, count, typewidth);
        }
        if (count > tiffdump_maxitems)
        {
            datatruncated = 1;
            count = tiffdump_maxitems;
            datasize = TIFFSafeMultiply(uint64_t, count, typewidth);
        }

        /* Values within IFD-buffer 'dirmem' are either 2 byte-aligned for
         * ClassicTIFF, or 4-byte aligned for BigTIFF.
         * Thus, to be on the safe side for "unaligned memory access", the data
         * values need to be freshly aligned in an extra allocated buffer for
         * the values.
         * BTW: malloc() gets memory aligned for every data type.
         */
        datamem = NULL;
        if (datasize != 0)
        {
            datamem = _TIFFmalloc((tmsize_t)datasize);
        }
        if (datamem)
        {
            if (!datafits)
            {
                if (_TIFF_lseek_f(fd, (_TIFF_off_t)dataoffset, 0) !=
                    (_TIFF_off_t)dataoffset)
                {
                    tiffdump_Error("Seek error accessing tag %u value", tag);
                    _TIFFfree(datamem);
                    datamem = NULL;
                }
                else if (read(fd, datamem, (TIFFIOSize_t)datasize) !=
                         (tmsize_t)datasize)
                {
                    tiffdump_Error("Read error accessing tag %u value", tag);
                    _TIFFfree(datamem);
                    datamem = NULL;
                }
            }
            else
            {
                /* Align values from IFD-buffer */
                memcpy(datamem, datavalptr, (size_t)datasize);
            }
        }
        else
        {
            tiffdump_Error("No space for data for tag %u", tag);
        }

        if (datamem)
        {
            if (tiffdump_swabflag)
            {
                switch (type)
                {
                    case TIFF_BYTE:
                    case TIFF_ASCII:
                    case TIFF_SBYTE:
                    case TIFF_UNDEFINED:
                        break;
                    case TIFF_SHORT:
                    case TIFF_SSHORT:
                        TIFFSwabArrayOfShort((uint16_t *)datamem,
                                             (tmsize_t)count);
                        break;
                    case TIFF_LONG:
                    case TIFF_SLONG:
                    case TIFF_FLOAT:
                    case TIFF_IFD:
                        TIFFSwabArrayOfLong((uint32_t *)datamem,
                                            (tmsize_t)count);
                        break;
                    case TIFF_RATIONAL:
                    case TIFF_SRATIONAL:
                    {
                        tmsize_t count_s = _TIFFCastUInt64ToSSize(
                            NULL, count, "rational word count");
                        tmsize_t word_count = _TIFFMultiplySSize(
                            NULL, count_s, 2, "rational word count");
                        if ((count_s == 0 && count != 0) ||
                            (word_count == 0 && count_s != 0))
                        {
                            tiffdump_Error("Integer overflow swabbing tag %u",
                                           tag);
                            break;
                        }
                        TIFFSwabArrayOfLong((uint32_t *)datamem, word_count);
                        break;
                    }
                    case TIFF_DOUBLE:
                    case TIFF_LONG8:
                    case TIFF_SLONG8:
                    case TIFF_IFD8:
                        TIFFSwabArrayOfLong8((uint64_t *)datamem,
                                             (tmsize_t)count);
                        break;
                    default:
                        break;
                }
            }
            /* Silence Coverity Scan warning about tainted_data: Passing tainted
             * expression *datamem to tiffdump_PrintData, which uses it as a
             * divisor or modulus. False positive because division by zero is
             * checked in tiffdump_PrintData(). */
            /* coverity[tainted_data:SUPPRESS] */
            tiffdump_PrintData(stdout, type, (uint32_t)count,
                               (unsigned char *)datamem);
            if (datatruncated)
            {
                printf(" ...");
            }

            _TIFFfree(datamem);
            datamem = NULL;
        }
        printf(">\n");
    }
done:
    if (dirmem)
    {
        _TIFFfree((char *)dirmem);
    }
    return (nextdiroff);
}
