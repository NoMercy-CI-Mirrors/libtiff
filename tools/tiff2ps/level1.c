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
#include <string.h>

#include "tiff2ps.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

static void PSColorContigPreamble(FILE *, uint32_t, uint32_t, int);
static void PSColorSeparatePreamble(FILE *, uint32_t, uint32_t, int);
static void PSDataColorContig(FILE *, TIFF *, uint32_t, uint32_t, int);
static void PSDataColorSeparate(FILE *, TIFF *, uint32_t, uint32_t, int);
static void PSDataPalette(FILE *, TIFF *, uint32_t, uint32_t);
static void PSDataBW(FILE *, TIFF *, uint32_t, uint32_t);

static const char RGBcolorimage[] = "\
/bwproc {\n\
    rgbproc\n\
    dup length 3 idiv string 0 3 0\n\
    5 -1 roll {\n\
	add 2 1 roll 1 sub dup 0 eq {\n\
	    pop 3 idiv\n\
	    3 -1 roll\n\
	    dup 4 -1 roll\n\
	    dup 3 1 roll\n\
	    5 -1 roll put\n\
	    1 add 3 0\n\
	} { 2 1 roll } ifelse\n\
    } forall\n\
    pop pop pop\n\
} def\n\
/colorimage where {pop} {\n\
    /colorimage {pop pop /rgbproc exch def {bwproc} image} bind def\n\
} ifelse\n\
";

/*
 * Adobe Photoshop requires a comment line of the form:
 *
 * %ImageData: <cols> <rows> <depth>  <main channels> <pad channels>
 *	<block size> <1 for binary|2 for hex> "data start"
 *
 * It is claimed to be part of some future revision of the EPS spec.
 */
static void TIFF_ATTRIBUTE((__format__(__printf__, 6, 0)))
    PhotoshopBanner(FILE *fd, uint32_t w, uint32_t h, tmsize_t bs, int nc,
                    const char *startline)
{
    fprintf(fd,
            "%%ImageData: %" PRIu32 " %" PRIu32 " %" PRIu16
            " %d 0 %" TIFF_SSIZE_FORMAT " 2 \"",
            w, h, tiff2ps_bitspersample, nc, bs);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#endif
    fprintf(fd, startline, nc);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(__clang__)
#pragma clang diagnostic pop
#endif
    fprintf(fd, "\"\n");
}

tsize_t tiff2ps_tf_bytesperrow;
static tsize_t ps_bytesperrow;
const char *tiff2ps_hex = "0123456789abcdef";

void tiff2ps_PSpage(FILE *fd, TIFF *tif, uint32_t w, uint32_t h)
{
    const char *imageOp = "image";

    if (tiff2ps_useImagemask && (tiff2ps_bitspersample == 1))
    {
        imageOp = "imagemask";
    }

    if ((tiff2ps_level2 || tiff2ps_level3) &&
        tiff2ps_PS_Lvl2page(fd, tif, w, h))
    {
        return;
    }
    {
        uint64_t extra_sample_bits = _TIFFMultiply64(
            tif, tiff2ps_extrasamples, tiff2ps_bitspersample, "PS row size");
        uint64_t extra_sample_bytes = extra_sample_bits / 8;
        uint64_t extra_row_bytes =
            _TIFFMultiply64(tif, extra_sample_bytes, w, "PS row size");
        tmsize_t extra_row_size =
            _TIFFCastUInt64ToSSize(tif, extra_row_bytes, "PS row size");
        if ((extra_sample_bits == 0 && tiff2ps_extrasamples != 0 &&
             tiff2ps_bitspersample != 0) ||
            (extra_row_bytes == 0 && extra_sample_bytes != 0 && w != 0) ||
            (extra_row_size == 0 && extra_row_bytes != 0) ||
            extra_row_size > tiff2ps_tf_bytesperrow)
        {
            TIFFError(
                TIFFFileName(tif),
                "Integer overflow detected while calculating PS row size");
            return;
        }
        ps_bytesperrow = tiff2ps_tf_bytesperrow - extra_row_size;
    }
    switch (tiff2ps_photometric)
    {
        case PHOTOMETRIC_RGB:
            if (tiff2ps_planarconfiguration == PLANARCONFIG_CONTIG)
            {
                fprintf(fd, "%s", RGBcolorimage);
                PSColorContigPreamble(fd, w, h, 3);
                PSDataColorContig(fd, tif, w, h, 3);
            }
            else
            {
                PSColorSeparatePreamble(fd, w, h, 3);
                PSDataColorSeparate(fd, tif, w, h, 3);
            }
            break;
        case PHOTOMETRIC_SEPARATED:
            /* XXX should emit CMYKcolorimage */
            if (tiff2ps_planarconfiguration == PLANARCONFIG_CONTIG)
            {
                PSColorContigPreamble(fd, w, h, 4);
                PSDataColorContig(fd, tif, w, h, 4);
            }
            else
            {
                PSColorSeparatePreamble(fd, w, h, 4);
                PSDataColorSeparate(fd, tif, w, h, 4);
            }
            break;
        case PHOTOMETRIC_PALETTE:
            fprintf(fd, "%s", RGBcolorimage);
            PhotoshopBanner(fd, w, h, 1, 3, "false 3 colorimage");
            {
                tmsize_t palette_row_size = _TIFFMultiplySSize(
                    tif, ps_bytesperrow, 3, "palette row size");
                if (palette_row_size == 0 && ps_bytesperrow != 0)
                {
                    TIFFError(TIFFFileName(tif),
                              "Integer overflow detected while calculating "
                              "palette row size");
                    return;
                }
                fprintf(fd, "/scanLine %" TIFF_SSIZE_FORMAT " string def\n",
                        palette_row_size);
            }
            fprintf(fd, "%" PRIu32 " %" PRIu32 " 8\n", w, h);
            fprintf(fd, "[%" PRIu32 " 0 0 -%" PRIu32 " 0 %" PRIu32 "]\n", w, h,
                    h);
            fprintf(fd, "{currentfile scanLine readhexstring pop} bind\n");
            fprintf(fd, "false 3 colorimage\n");
            PSDataPalette(fd, tif, w, h);
            break;
        case PHOTOMETRIC_MINISBLACK:
        case PHOTOMETRIC_MINISWHITE:
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#endif
            PhotoshopBanner(fd, w, h, 1, 1, imageOp);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#elif defined(__clang__)
#pragma clang diagnostic pop
#endif
            fprintf(fd, "/scanLine %" TIFF_SSIZE_FORMAT " string def\n",
                    ps_bytesperrow);
            fprintf(fd, "%" PRIu32 " %" PRIu32 " %" PRIu16 "\n", w, h,
                    tiff2ps_bitspersample);
            fprintf(fd, "[%" PRIu32 " 0 0 -%" PRIu32 " 0 %" PRIu32 "]\n", w, h,
                    h);
            fprintf(fd, "{currentfile scanLine readhexstring pop} bind\n");
            fprintf(fd, "%s\n", imageOp);
            PSDataBW(fd, tif, w, h);
            break;
        default:
            break;
    }
    putc('\n', fd);
}

static void PSColorContigPreamble(FILE *fd, uint32_t w, uint32_t h, int nc)
{
    ps_bytesperrow = nc * (tiff2ps_tf_bytesperrow / tiff2ps_samplesperpixel);
    PhotoshopBanner(fd, w, h, 1, nc, "false %d colorimage");
    fprintf(fd, "/line %" TIFF_SSIZE_FORMAT " string def\n", ps_bytesperrow);
    fprintf(fd, "%" PRIu32 " %" PRIu32 " %" PRIu16 "\n", w, h,
            tiff2ps_bitspersample);
    fprintf(fd, "[%" PRIu32 " 0 0 -%" PRIu32 " 0 %" PRIu32 "]\n", w, h, h);
    fprintf(fd, "{currentfile line readhexstring pop} bind\n");
    fprintf(fd, "false %d colorimage\n", nc);
}

static void PSColorSeparatePreamble(FILE *fd, uint32_t w, uint32_t h, int nc)
{
    int i;
    PhotoshopBanner(fd, w, h, ps_bytesperrow, nc, "true %d colorimage");
    for (i = 0; i < nc; i++)
    {
        fprintf(fd, "/line%d %" TIFF_SSIZE_FORMAT " string def\n", i,
                ps_bytesperrow);
    }
    fprintf(fd, "%" PRIu32 " %" PRIu32 " %" PRIu16 "\n", w, h,
            tiff2ps_bitspersample);
    fprintf(fd, "[%" PRIu32 " 0 0 -%" PRIu32 " 0 %" PRIu32 "] \n", w, h, h);
    for (i = 0; i < nc; i++)
    {
        fprintf(fd, "{currentfile line%d readhexstring pop}bind\n", i);
    }
    fprintf(fd, "true %d colorimage\n", nc);
}

#define DOBREAK(len, howmany, fd)                                              \
    do                                                                         \
    {                                                                          \
        (len) -= (howmany);                                                    \
        if ((len) <= 0)                                                        \
        {                                                                      \
            putc('\n', fd);                                                    \
            (len) = MAXLINE - (howmany);                                       \
        }                                                                      \
    } while (0)

void tiff2ps_puthex(unsigned int c, FILE *fd)
{
    putc(tiff2ps_hex[((c) >> 4) & 0xf], fd);
    putc(tiff2ps_hex[(c) & 0xf], fd);
}

static void PSDataColorContig(FILE *fd, TIFF *tif, uint32_t w, uint32_t h,
                              int nc)
{
    uint32_t row;
    int breaklen = MAXLINE, es = tiff2ps_samplesperpixel - nc;
    tsize_t cc;
    unsigned char *tf_buf;
    unsigned char *cp, c;

    (void)w;
    if (es < 0)
    {
        TIFFError(tiff2ps_filename,
                  "Inconsistent value of es: %d (samplesperpixel=%" PRIu16
                  ", nc=%d)",
                  es, tiff2ps_samplesperpixel, nc);
        return;
    }
    tf_buf = (unsigned char *)tiff2ps_limitMalloc(tiff2ps_tf_bytesperrow);
    if (tf_buf == NULL)
    {
        TIFFError(tiff2ps_filename, "No space for scanline buffer");
        return;
    }
    for (row = 0; row < h; row++)
    {
        if (TIFFReadScanline(tif, tf_buf, row, 0) < 0)
        {
            break;
        }
        cp = tf_buf;
        /*
         * for 16 bits, the two bytes must be most significant
         * byte first
         */
        if (tiff2ps_bitspersample == 16 && !HOST_BIGENDIAN)
        {
            tiff2ps_PS_FlipBytes(cp, tiff2ps_tf_bytesperrow);
        }
        if (tiff2ps_alpha)
        {
            int adjust;
            /*
             * the code inside this loop reads nc bytes + 1 extra byte (for
             * adjust)
             */
            for (cc = 0; (cc + nc) < tiff2ps_tf_bytesperrow;
                 cc += tiff2ps_samplesperpixel)
            {
                DOBREAK(breaklen, nc, fd);
                /*
                 * For images with alpha, matte against
                 * a white background; i.e.
                 *    Cback * (1 - Aimage)
                 * where Cback = 1.
                 */
                adjust = 255 - cp[nc];
                for (int i = 0; i < nc; ++i)
                {
                    c = (unsigned char)(*cp++ + adjust);
                    tiff2ps_puthex(c, fd);
                }
                cp += es;
            }
        }
        else
        {
            /*
             * the code inside this loop reads nc bytes per iteration
             */
            for (cc = 0; (cc + nc) <= tiff2ps_tf_bytesperrow;
                 cc += tiff2ps_samplesperpixel)
            {
                DOBREAK(breaklen, nc, fd);
                for (int i = 0; i < nc; ++i)
                {
                    c = *cp++;
                    tiff2ps_puthex(c, fd);
                }
                cp += es;
            }
        }
    }
    _TIFFfree((char *)tf_buf);
}

static void PSDataColorSeparate(FILE *fd, TIFF *tif, uint32_t w, uint32_t h,
                                int nc)
{
    uint32_t row;
    int breaklen = MAXLINE;
    tsize_t cc;
    tsample_t s, maxs;
    unsigned char *tf_buf;
    unsigned char *cp, c;

    (void)w;
    tf_buf = (unsigned char *)tiff2ps_limitMalloc(tiff2ps_tf_bytesperrow);
    if (tf_buf == NULL)
    {
        TIFFError(tiff2ps_filename, "No space for scanline buffer");
        return;
    }
    maxs =
        (uint16_t)(tiff2ps_samplesperpixel > nc ? nc : tiff2ps_samplesperpixel);
    for (row = 0; row < h; row++)
    {
        for (s = 0; s < maxs; s++)
        {
            if (TIFFReadScanline(tif, tf_buf, row, s) < 0)
            {
                goto end_loop;
            }
            for (cp = tf_buf, cc = 0; cc < tiff2ps_tf_bytesperrow; cc++)
            {
                DOBREAK(breaklen, 1, fd);
                c = *cp++;
                tiff2ps_puthex(c, fd);
            }
        }
    }
end_loop:
    _TIFFfree((char *)tf_buf);
}

#define PUTRGBHEX(c, fd)                                                       \
    tiff2ps_puthex(rmap[c], fd);                                               \
    tiff2ps_puthex(gmap[c], fd);                                               \
    tiff2ps_puthex(bmap[c], fd)

static void PSDataPalette(FILE *fd, TIFF *tif, uint32_t w, uint32_t h)
{
    uint16_t *rmap, *gmap, *bmap;
    uint32_t row;
    int breaklen = MAXLINE, nc;
    tsize_t cc;
    unsigned char *tf_buf;
    unsigned char *cp, c;

    (void)w;
    if (!TIFFGetField(tif, TIFFTAG_COLORMAP, &rmap, &gmap, &bmap))
    {
        TIFFError(tiff2ps_filename, "Palette image w/o \"Colormap\" tag");
        return;
    }
    switch (tiff2ps_bitspersample)
    {
        case 8:
        case 4:
        case 2:
        case 1:
            break;
        default:
            TIFFError(tiff2ps_filename, "Depth %" PRIu16 " not supported",
                      tiff2ps_bitspersample);
            return;
    }
    nc = 3 * (8 / tiff2ps_bitspersample);
    tf_buf = (unsigned char *)tiff2ps_limitMalloc(tiff2ps_tf_bytesperrow);
    if (tf_buf == NULL)
    {
        TIFFError(tiff2ps_filename, "No space for scanline buffer");
        return;
    }
    if (tiff2ps_checkcmap(tif, 1 << tiff2ps_bitspersample, rmap, gmap, bmap) ==
        16)
    {
        int i;
#define CVT(x) ((unsigned short)(((x) * 255) / ((1 << 16) - 1)))
        for (i = (1 << tiff2ps_bitspersample) - 1; i >= 0; i--)
        {
            rmap[i] = CVT(rmap[i]);
            gmap[i] = CVT(gmap[i]);
            bmap[i] = CVT(bmap[i]);
        }
#undef CVT
    }
    for (row = 0; row < h; row++)
    {
        if (TIFFReadScanline(tif, tf_buf, row, 0) < 0)
        {
            goto end_loop;
        }
        for (cp = tf_buf, cc = 0; cc < tiff2ps_tf_bytesperrow; cc++)
        {
            DOBREAK(breaklen, nc, fd);
            switch (tiff2ps_bitspersample)
            {
                case 8:
                    c = *cp++;
                    PUTRGBHEX(c, fd);
                    break;
                case 4:
                    c = *cp++;
                    PUTRGBHEX(c & 0xf, fd);
                    c >>= 4;
                    PUTRGBHEX(c, fd);
                    break;
                case 2:
                    c = *cp++;
                    PUTRGBHEX(c & 0x3, fd);
                    c >>= 2;
                    PUTRGBHEX(c & 0x3, fd);
                    c >>= 2;
                    PUTRGBHEX(c & 0x3, fd);
                    c >>= 2;
                    PUTRGBHEX(c, fd);
                    break;
                case 1:
                    c = *cp++;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c & 0x1, fd);
                    c >>= 1;
                    PUTRGBHEX(c, fd);
                    break;
                default:
                    break;
            }
        }
    }
end_loop:
    _TIFFfree((char *)tf_buf);
}

static void PSDataBW(FILE *fd, TIFF *tif, uint32_t w, uint32_t h)
{
    int breaklen = MAXLINE;
    unsigned char *tf_buf;
    unsigned char *cp;
    tsize_t stripsize = TIFFStripSize(tif);
    tstrip_t s;

#ifdef EXP_ASCII85ENCODER
    tsize_t ascii85_l;      /* Length, in bytes, of ascii85_p[] data */
    uint8_t *ascii85_p = 0; /* Holds ASCII85 encoded data */
#endif
    /* A local copy, which the calls below cannot change. */
    const int ascii85 = tiff2ps_ascii85_g;

    (void)w;
    (void)h;
    tf_buf = (unsigned char *)tiff2ps_limitMalloc(stripsize);
    if (tf_buf == NULL)
    {
        TIFFError(tiff2ps_filename, "No space for scanline buffer");
        return;
    }

    // FIXME
    memset(tf_buf, 0, (size_t)stripsize);

#ifdef EXP_ASCII85ENCODER
    if (ascii85)
    {
        tmsize_t ascii85_size;
        /*
         * Allocate a buffer to hold the ASCII85 encoded data.  Note
         * that it is allocated with sufficient room to hold the
         * encoded data (5*stripsize/4) plus the EOD marker (+8)
         * and formatting line breaks.  The line breaks are more
         * than taken care of by using 6*stripsize/4 rather than
         * 5*stripsize/4.
         */

        ascii85_size =
            _TIFFAddSSize(tif, stripsize, stripsize / 2, "ASCII85 buffer");
        if (ascii85_size == 0 && stripsize != 0)
        {
            _TIFFfree(tf_buf);
            TIFFError(tiff2ps_filename,
                      "Cannot allocate ASCII85 encoding buffer.");
            return;
        }
        ascii85_size = _TIFFAddSSize(tif, ascii85_size, 8, "ASCII85 buffer");
        if (ascii85_size == 0)
        {
            _TIFFfree(tf_buf);
            TIFFError(tiff2ps_filename,
                      "Cannot allocate ASCII85 encoding buffer.");
            return;
        }
        ascii85_p = (uint8_t *)tiff2ps_limitMalloc(ascii85_size);

        if (!ascii85_p)
        {
            _TIFFfree(tf_buf);

            TIFFError(tiff2ps_filename,
                      "Cannot allocate ASCII85 encoding buffer.");
            return;
        }
    }
#endif

    if (ascii85)
    {
        tiff2ps_Ascii85Init();
    }

    for (s = 0; s < TIFFNumberOfStrips(tif); s++)
    {
        tmsize_t cc = TIFFReadEncodedStrip(tif, s, tf_buf, stripsize);
        if (cc < 0)
        {
            TIFFError(tiff2ps_filename, "Can't read strip");
            break;
        }
        cp = tf_buf;
        if (tiff2ps_photometric == PHOTOMETRIC_MINISWHITE)
        {
            for (cp += cc; --cp >= tf_buf;)
            {
                *cp = (unsigned char)~*cp;
            }
            cp++;
        }
        /*
         * for 16 bits, the two bytes must be most significant
         * byte first
         */
        if (tiff2ps_bitspersample == 16 && !HOST_BIGENDIAN)
        {
            tiff2ps_PS_FlipBytes(cp, cc);
        }
        if (ascii85)
        {
#ifdef EXP_ASCII85ENCODER
            if (tiff2ps_alpha)
            {
                int adjust, i;
                for (i = 0; i < (cc - 1); i += 2)
                {
                    adjust = 255 - cp[i + 1];
                    cp[i / 2] = (unsigned char)(cp[i] + adjust);
                }
                cc /= 2;
            }

            ascii85_l = tiff2ps_Ascii85EncodeBlock(ascii85_p, 1, cp, cc);

            if (ascii85_l > 0)
            {
                fwrite(ascii85_p, (size_t)ascii85_l, 1, fd);
            }
#else
            while (cc-- > 0)
            {
                tiff2ps_Ascii85Put(*cp++, fd);
            }
#endif /* EXP_ASCII85_ENCODER */
        }
        else
        {
            unsigned char c;

            if (tiff2ps_alpha)
            {
                int adjust;
                while (cc-- > 1)
                {
                    DOBREAK(breaklen, 1, fd);
                    /*
                     * For images with alpha, matte against
                     * a white background; i.e.
                     *    Cback * (1 - Aimage)
                     * where Cback = 1.
                     */
                    adjust = 255 - cp[1];
                    c = (unsigned char)(*cp++ + adjust);
                    tiff2ps_puthex(c, fd);
                    cp++;
                    cc--;
                }
            }
            else
            {
                while (cc-- > 0)
                {
                    c = *cp++;
                    DOBREAK(breaklen, 1, fd);
                    tiff2ps_puthex(c, fd);
                }
            }
        }
    }

    if (!ascii85)
    {
        if (tiff2ps_level2 || tiff2ps_level3)
        {
            fputs(">\n", fd);
        }
    }
#ifndef EXP_ASCII85ENCODER
    else
    {
        tiff2ps_Ascii85Flush(fd);
    }
#else
    if (ascii85_p)
    {
        _TIFFfree(ascii85_p);
    }
#endif

    _TIFFfree(tf_buf);
}
