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

#include <stdint.h>
#include <stdio.h>

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

/*
 * ASCII85 Encoding Support.
 */
static unsigned char ascii85buf[10];
static int ascii85count;
int tiff2ps_ascii85breaklen;

void tiff2ps_Ascii85Init(void)
{
    tiff2ps_ascii85breaklen = 2 * MAXLINE;
    ascii85count = 0;
}

static char *Ascii85Encode(unsigned char *raw)
{
    static char encoded[6];
    uint32_t word;

    word = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) |
           ((uint32_t)raw[2] << 8) | (uint32_t)raw[3];
    if (word != 0L)
    {
        uint32_t q;
        uint16_t w1;

        q = word / (85L * 85 * 85 * 85); /* actually only a byte */
        encoded[0] = (char)(q + '!');

        word -= q * (uint32_t)(85L * 85 * 85 * 85);
        q = word / (uint32_t)(85L * 85 * 85);
        encoded[1] = (char)(q + '!');

        word -= q * (uint32_t)(85L * 85 * 85);
        q = word / (uint32_t)(85 * 85);
        encoded[2] = (char)(q + '!');

        w1 = (uint16_t)(word - q * (85L * 85));
        encoded[3] = (char)((w1 / 85) + '!');
        encoded[4] = (char)((w1 % 85) + '!');
        encoded[5] = '\0';
    }
    else
    {
        encoded[0] = 'z';
        encoded[1] = '\0';
    }
    return (encoded);
}

void tiff2ps_Ascii85Put(unsigned char code, FILE *fd)
{
    ascii85buf[ascii85count++] = code;
    if (ascii85count >= 4)
    {
        unsigned char *p;
        int n;

        for (n = ascii85count, p = ascii85buf; n >= 4; n -= 4, p += 4)
        {
            char *cp;
            for (cp = Ascii85Encode(p); *cp; cp++)
            {
                putc(*cp, fd);
                if (--tiff2ps_ascii85breaklen == 0)
                {
                    putc('\n', fd);
                    tiff2ps_ascii85breaklen = 2 * MAXLINE;
                }
            }
        }
        _TIFFmemcpy(ascii85buf, p, n);
        ascii85count = n;
    }
}

void tiff2ps_Ascii85Flush(FILE *fd)
{
    if (ascii85count > 0)
    {
        char *res;
        _TIFFmemset(&ascii85buf[ascii85count], 0, 3);
        res = Ascii85Encode(ascii85buf);
        fwrite(res[0] == 'z' ? "!!!!" : res, (size_t)ascii85count + 1, 1, fd);
    }
    fputs("~>\n", fd);
}
#ifdef EXP_ASCII85ENCODER

#define A85BREAKCNTR tiff2ps_ascii85breaklen
#define A85BREAKLEN (2 * MAXLINE)

/*****************************************************************************
 *
 * Name:         tiff2ps_Ascii85EncodeBlock( ascii85_p, f_eod, raw_p, raw_l )
 *
 * Description:  This routine will encode the raw data in the buffer described
 *               by raw_p and raw_l into ASCII85 format and store the encoding
 *               in the buffer given by ascii85_p.
 *
 * Parameters:   ascii85_p   -   A buffer supplied by the caller which will
 *                               contain the encoded ASCII85 data.
 *               f_eod       -   Flag: Nz means to end the encoded buffer with
 *                               an End-Of-Data marker.
 *               raw_p       -   Pointer to the buffer of data to be encoded
 *               raw_l       -   Number of bytes in raw_p[] to be encoded
 *
 * Returns:      (int)   <   0   Error, see errno
 *                       >=  0   Number of bytes written to ascii85_p[].
 *
 * Notes:        An external variable given by A85BREAKCNTR is used to
 *               determine when to insert newline characters into the
 *               encoded data.  As each byte is placed into ascii85_p this
 *               external is decremented.  If the variable is decrement to
 *               or past zero then a newline is inserted into ascii85_p
 *               and the A85BREAKCNTR is then reset to A85BREAKLEN.
 *                   Note:  for efficiency reasons the A85BREAKCNTR variable
 *                          is not actually checked on *every* character
 *                          placed into ascii85_p but often only for every
 *                          5 characters.
 *
 *               THE CALLER IS RESPONSIBLE FOR ENSURING THAT ASCII85_P[] IS
 *               SUFFICIENTLY LARGE TO THE ENCODED DATA!
 *                   You will need at least 5 * (raw_l/4) bytes plus space for
 *                   newline characters and space for an EOD marker (if
 *                   requested).  A safe calculation is to use 6*(raw_l/4) + 8
 *                   to size ascii85_p.
 *
 *****************************************************************************/

tsize_t tiff2ps_Ascii85EncodeBlock(uint8_t *ascii85_p, unsigned f_eod,
                                   const uint8_t *raw_p, tsize_t raw_l)

{
    char ascii85[5];   /* Encoded 5 tuple */
    tsize_t ascii85_l; /* Number of bytes written to ascii85_p[] */
    int rc;            /* Return code */
    uint32_t val32;    /* Unencoded 4 tuple */

    ascii85_l = 0; /* Nothing written yet */

    if (raw_p)
    {
        --raw_p; /* Prepare for pre-increment fetches */

        for (; raw_l > 3; raw_l -= 4)
        {
            val32 = (uint32_t)*(++raw_p) << 24;
            val32 += (uint32_t)*(++raw_p) << 16;
            val32 += (uint32_t)*(++raw_p) << 8;
            val32 += (uint32_t)*(++raw_p);

            if (val32 == 0) /* Special case */
            {
                ascii85_p[ascii85_l] = 'z';
                rc = 1;
            }

            else
            {
                ascii85[4] = (char)((val32 % 85) + 33);
                val32 /= 85;

                ascii85[3] = (char)((val32 % 85) + 33);
                val32 /= 85;

                ascii85[2] = (char)((val32 % 85) + 33);
                val32 /= 85;

                ascii85[1] = (char)((val32 % 85) + 33);
                ascii85[0] = (char)((val32 / 85) + 33);

                _TIFFmemcpy(&ascii85_p[ascii85_l], ascii85, sizeof(ascii85));
                rc = sizeof(ascii85);
            }

            ascii85_l += rc;

            A85BREAKCNTR -= rc;
            if (A85BREAKCNTR <= 0)
            {
                ascii85_p[ascii85_l] = '\n';
                ++ascii85_l;
                A85BREAKCNTR = A85BREAKLEN;
            }
        }

        /*
         * Output any straggler bytes:
         */

        if (raw_l > 0)
        {
            tsize_t len; /* Output this many bytes */

            len = raw_l + 1;
            val32 = (uint32_t)*++raw_p << 24; /* Prime the pump */

            if (--raw_l > 0)
            {
                val32 += (uint32_t)(*(++raw_p) << 16);
            }
            if (--raw_l > 0)
            {
                val32 += (uint32_t)(*(++raw_p) << 8);
            }

            val32 /= 85;

            ascii85[3] = (char)((val32 % 85) + 33);
            val32 /= 85;

            ascii85[2] = (char)((val32 % 85) + 33);
            val32 /= 85;

            ascii85[1] = (char)((val32 % 85) + 33);
            ascii85[0] = (char)((val32 / 85) + 33);

            _TIFFmemcpy(&ascii85_p[ascii85_l], ascii85, len);
            ascii85_l += len;
        }
    }

    /*
     * If requested add an ASCII85 End Of Data marker:
     */

    if (f_eod)
    {
        ascii85_p[ascii85_l++] = '~';
        ascii85_p[ascii85_l++] = '>';
        ascii85_p[ascii85_l++] = '\n';
    }

    return (ascii85_l);

} /* tiff2ps_Ascii85EncodeBlock() */

#endif /* EXP_ASCII85ENCODER */
