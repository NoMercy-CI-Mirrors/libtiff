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

int tiff2ps_interpolate = TRUE; /* interpolate level2 image */

int tiff2ps_checkcmap(TIFF *tif, int n, uint16_t *r, uint16_t *g, uint16_t *b)
{
    (void)tif;
    while (n-- > 0)
    {
        if (*r++ >= 256 || *g++ >= 256 || *b++ >= 256)
        {
            return (16);
        }
    }
    TIFFWarning(tiff2ps_filename, "Assuming 8-bit colormap");
    return (8);
}

static void PS_Lvl2colorspace(FILE *fd, TIFF *tif)
{
    uint16_t *rmap, *gmap, *bmap;
    int i, num_colors;
    const char *colorspace_p;

    switch (tiff2ps_photometric)
    {
        case PHOTOMETRIC_SEPARATED:
            colorspace_p = "CMYK";
            break;

        case PHOTOMETRIC_RGB:
            colorspace_p = "RGB";
            break;

        default:
            colorspace_p = "Gray";
    }

    /*
     * Set up PostScript Level 2 colorspace according to
     * section 4.8 in the PostScript reference manual.
     */
    fputs("% PostScript Level 2 only.\n", fd);
    if (tiff2ps_photometric != PHOTOMETRIC_PALETTE)
    {
        if (tiff2ps_photometric == PHOTOMETRIC_YCBCR)
        {
            /* MORE CODE HERE */
        }
        fprintf(fd, "/Device%s setcolorspace\n", colorspace_p);
        return;
    }

    /*
     * Set up an indexed/palette colorspace
     */
    num_colors = (1 << tiff2ps_bitspersample);
    if (!TIFFGetField(tif, TIFFTAG_COLORMAP, &rmap, &gmap, &bmap))
    {
        TIFFError(tiff2ps_filename, "Palette image w/o \"Colormap\" tag");
        return;
    }
    if (tiff2ps_checkcmap(tif, num_colors, rmap, gmap, bmap) == 16)
    {
        /*
         * Convert colormap to 8-bits values.
         */
#define CVT(x) ((uint16_t)(((x) * 255) / ((1 << 16) - 1)))
        for (i = 0; i < num_colors; i++)
        {
            rmap[i] = CVT(rmap[i]);
            gmap[i] = CVT(gmap[i]);
            bmap[i] = CVT(bmap[i]);
        }
#undef CVT
    }
    fprintf(fd, "[ /Indexed /DeviceRGB %d", num_colors - 1);
    if (tiff2ps_ascii85_g)
    {
        tiff2ps_Ascii85Init();
        fputs("\n<~", fd);
        tiff2ps_ascii85breaklen -= 2;
    }
    else
    {
        fputs(" <", fd);
    }
    for (i = 0; i < num_colors; i++)
    {
        if (tiff2ps_ascii85_g)
        {
            tiff2ps_Ascii85Put((unsigned char)rmap[i], fd);
            tiff2ps_Ascii85Put((unsigned char)gmap[i], fd);
            tiff2ps_Ascii85Put((unsigned char)bmap[i], fd);
        }
        else
        {
            fputs((i % 8) ? " " : "\n  ", fd);
            fprintf(fd, "%02" PRIx16 "%02" PRIx16 "%02" PRIx16 "", rmap[i],
                    gmap[i], bmap[i]);
        }
    }
    if (tiff2ps_ascii85_g)
    {
        tiff2ps_Ascii85Flush(fd);
    }
    else
    {
        fputs(">\n", fd);
    }
    fputs("] setcolorspace\n", fd);
}

static int PS_Lvl2ImageDict(FILE *fd, TIFF *tif, uint32_t w, uint32_t h)
{
    int use_rawdata;
    uint32_t tile_width, tile_height;
    uint16_t predictor, minsamplevalue, maxsamplevalue;
    uint32_t repeat_count;
    char im_h[64], im_x[64], im_y[64];
    const char *imageOp = "image";

    if (tiff2ps_useImagemask && (tiff2ps_bitspersample == 1))
    {
        imageOp = "imagemask";
    }

    (void)strcpy(im_x, "0");
    (void)snprintf(im_y, sizeof(im_y), "%" PRIu32, h);
    (void)snprintf(im_h, sizeof(im_h), "%" PRIu32, h);
    tile_width = w;
    tile_height = h;
    if (TIFFIsTiled(tif))
    {
        repeat_count = TIFFNumberOfTiles(tif);
        TIFFGetField(tif, TIFFTAG_TILEWIDTH, &tile_width);
        TIFFGetField(tif, TIFFTAG_TILELENGTH, &tile_height);
        if (tile_width > w || tile_height > h || (w % tile_width) != 0 ||
            (h % tile_height != 0))
        {
            /*
             * The tiles does not fit image width and height.
             * Set up a clip rectangle for the image unit square.
             */
            fputs("0 0 1 1 rectclip\n", fd);
        }
        if (tile_width < w)
        {
            fputs("/im_x 0 def\n", fd);
            (void)strcpy(im_x, "im_x neg");
        }
        if (tile_height < h)
        {
            fputs("/im_y 0 def\n", fd);
            (void)snprintf(im_y, sizeof(im_y), "%" PRIu32 " im_y sub", h);
        }
    }
    else
    {
        repeat_count = tiff2ps_tf_numberstrips;
        tile_height = tiff2ps_tf_rowsperstrip;
        if (tile_height > h)
        {
            tile_height = h;
        }
        if (repeat_count > 1)
        {
            fputs("/im_y 0 def\n", fd);
            fprintf(fd, "/im_h %" PRIu32 " def\n", tile_height);
            (void)strcpy(im_h, "im_h");
            (void)snprintf(im_y, sizeof(im_y), "%" PRIu32 " im_y sub", h);
        }
    }

    /*
     * Output start of exec block
     */
    fputs("{ % exec\n", fd);

    if (repeat_count > 1)
    {
        fprintf(fd, "%" PRIu32 " { %% repeat\n", repeat_count);
    }

    /*
     * Output filter options and image dictionary.
     */
    if (tiff2ps_ascii85_g)
    {
        fputs(" /im_stream currentfile /ASCII85Decode filter def\n", fd);
    }
    fputs(" <<\n", fd);
    fputs("  /ImageType 1\n", fd);
    fprintf(fd, "  /Width %" PRIu32 "\n", tile_width);
    /*
     * Workaround for some software that may crash when last strip
     * of image contains fewer number of scanlines than specified
     * by the `/Height' variable. So for stripped images with multiple
     * strips we will set `/Height' as `im_h', because one is
     * recalculated for each strip - including the (smaller) final strip.
     * For tiled images and images with only one strip `/Height' will
     * contain number of scanlines in tile (or image height in case of
     * one-stripped image).
     */
    if (TIFFIsTiled(tif) || tiff2ps_tf_numberstrips == 1)
    {
        fprintf(fd, "  /Height %" PRIu32 "\n", tile_height);
    }
    else
    {
        fprintf(fd, "  /Height im_h\n");
    }

    if (tiff2ps_planarconfiguration == PLANARCONFIG_SEPARATE &&
        tiff2ps_samplesperpixel > 1)
    {
        fputs("  /MultipleDataSources true\n", fd);
    }
    fprintf(fd, "  /ImageMatrix [ %" PRIu32 " 0 0 %" PRId32 " %s %s ]\n", w,
            -(int32_t)h, im_x, im_y);
    fprintf(fd, "  /BitsPerComponent %" PRIu16 "\n", tiff2ps_bitspersample);
    fprintf(fd, "  /Interpolate %s\n", tiff2ps_interpolate ? "true" : "false");

    switch (tiff2ps_samplesperpixel - tiff2ps_extrasamples)
    {
        case 1:
            switch (tiff2ps_photometric)
            {
                case PHOTOMETRIC_MINISBLACK:
                    fputs("  /Decode [0 1]\n", fd);
                    break;
                case PHOTOMETRIC_MINISWHITE:
                    switch (tiff2ps_compression)
                    {
                        case COMPRESSION_CCITTRLE:
                        case COMPRESSION_CCITTRLEW:
                        case COMPRESSION_CCITTFAX3:
                        case COMPRESSION_CCITTFAX4:
                            /*
                             * Manage inverting with /Blackis1 flag
                             * since there might be uncompressed parts
                             */
                            fputs("  /Decode [0 1]\n", fd);
                            break;
                        default:
                            /*
                             * ERROR...
                             */
                            fputs("  /Decode [1 0]\n", fd);
                            break;
                    }
                    break;
                case PHOTOMETRIC_PALETTE:
                    TIFFGetFieldDefaulted(tif, TIFFTAG_MINSAMPLEVALUE,
                                          &minsamplevalue);
                    TIFFGetFieldDefaulted(tif, TIFFTAG_MAXSAMPLEVALUE,
                                          &maxsamplevalue);
                    fprintf(fd, "  /Decode [%" PRIu16 " %" PRIu16 "]\n",
                            minsamplevalue, maxsamplevalue);
                    break;
                default:
                    /*
                     * ERROR ?
                     */
                    fputs("  /Decode [0 1]\n", fd);
                    break;
            }
            break;
        case 3:
            /*
             * Expected to be RGB; anything else is an error??
             */
            fputs("  /Decode [0 1 0 1 0 1]\n", fd);
            break;
        case 4:
            /*
             * ERROR??
             */
            fputs("  /Decode [0 1 0 1 0 1 0 1]\n", fd);
            break;
        default:
            break;
    }
    fputs("  /DataSource", fd);
    if (tiff2ps_planarconfiguration == PLANARCONFIG_SEPARATE &&
        tiff2ps_samplesperpixel > 1)
    {
        fputs(" [", fd);
    }
    if (tiff2ps_ascii85_g)
    {
        fputs(" im_stream", fd);
    }
    else
    {
        fputs(" currentfile /ASCIIHexDecode filter", fd);
    }

    use_rawdata = TRUE;
    switch (tiff2ps_compression)
    {
        case COMPRESSION_NONE: /* 1: uncompressed */
            break;
        case COMPRESSION_CCITTRLE:  /* 2: CCITT modified Huffman RLE */
        case COMPRESSION_CCITTRLEW: /* 32771: #1 w/ word alignment */
        case COMPRESSION_CCITTFAX3: /* 3: CCITT Group 3 fax encoding */
        case COMPRESSION_CCITTFAX4: /* 4: CCITT Group 4 fax encoding */
            fputs("\n\t<<\n", fd);
            if (tiff2ps_compression == COMPRESSION_CCITTFAX3)
            {
                uint32_t g3_options;

                fputs("\t /EndOfLine true\n", fd);
                fputs("\t /EndOfBlock false\n", fd);
                if (!TIFFGetField(tif, TIFFTAG_GROUP3OPTIONS, &g3_options))
                {
                    g3_options = 0;
                }
                if (g3_options & GROUP3OPT_2DENCODING)
                {
                    fprintf(fd, "\t /K %s\n", im_h);
                }
                if (g3_options & GROUP3OPT_UNCOMPRESSED)
                {
                    fputs("\t /Uncompressed true\n", fd);
                }
                if (g3_options & GROUP3OPT_FILLBITS)
                {
                    fputs("\t /EncodedByteAlign true\n", fd);
                }
            }
            if (tiff2ps_compression == COMPRESSION_CCITTFAX4)
            {
                uint32_t g4_options = 0;

                fputs("\t /K -1\n", fd);
                TIFFGetFieldDefaulted(tif, TIFFTAG_GROUP4OPTIONS, &g4_options);
                if (g4_options & GROUP4OPT_UNCOMPRESSED)
                {
                    fputs("\t /Uncompressed true\n", fd);
                }
            }
            if (!(tile_width == w && w == 1728U))
            {
                fprintf(fd, "\t /Columns %" PRIu32 "\n", tile_width);
            }
            fprintf(fd, "\t /Rows %s\n", im_h);
            if (tiff2ps_compression == COMPRESSION_CCITTRLE ||
                tiff2ps_compression == COMPRESSION_CCITTRLEW)
            {
                fputs("\t /EncodedByteAlign true\n", fd);
                fputs("\t /EndOfBlock false\n", fd);
            }
            if (tiff2ps_photometric == PHOTOMETRIC_MINISBLACK)
            {
                fputs("\t /BlackIs1 true\n", fd);
            }
            fprintf(fd, "\t>> /CCITTFaxDecode filter");
            break;
        case COMPRESSION_LZW: /* 5: Lempel-Ziv & Welch */
            TIFFGetFieldDefaulted(tif, TIFFTAG_PREDICTOR, &predictor);
            if (predictor == 2)
            {
                fputs("\n\t<<\n", fd);
                fprintf(fd, "\t /Predictor %" PRIu16 "\n", predictor);
                fprintf(fd, "\t /Columns %" PRIu32 "\n", tile_width);
                fprintf(fd, "\t /Colors %" PRIu16 "\n",
                        tiff2ps_samplesperpixel);
                fprintf(fd, "\t /BitsPerComponent %" PRIu16 "\n",
                        tiff2ps_bitspersample);
                fputs("\t>>", fd);
            }
            fputs(" /LZWDecode filter", fd);
            break;
        case COMPRESSION_DEFLATE: /* 5: ZIP */
        case COMPRESSION_ADOBE_DEFLATE:
            if (tiff2ps_level3)
            {
                TIFFGetFieldDefaulted(tif, TIFFTAG_PREDICTOR, &predictor);
                if (predictor > 1)
                {
                    fprintf(fd, "\t %% PostScript Level 3 only.");
                    fputs("\n\t<<\n", fd);
                    fprintf(fd, "\t /Predictor %" PRIu16 "\n", predictor);
                    fprintf(fd, "\t /Columns %" PRIu32 "\n", tile_width);
                    fprintf(fd, "\t /Colors %" PRIu16 "\n",
                            tiff2ps_samplesperpixel);
                    fprintf(fd, "\t /BitsPerComponent %" PRIu16 "\n",
                            tiff2ps_bitspersample);
                    fputs("\t>>", fd);
                }
                fputs(" /FlateDecode filter", fd);
            }
            else
            {
                use_rawdata = FALSE;
            }
            break;
        case COMPRESSION_PACKBITS: /* 32773: Macintosh RLE */
            fputs(" /RunLengthDecode filter", fd);
            use_rawdata = TRUE;
            break;
        /* NOLINTNEXTLINE(bugprone-branch-clone): JPEG has disabled code */
        case COMPRESSION_OJPEG: /* 6: !6.0 JPEG */
        case COMPRESSION_JPEG:  /* 7: %JPEG DCT compression */
#ifdef notdef
            /*
             * Code not tested yet
             */
            fputs(" /DCTDecode filter", fd);
            use_rawdata = TRUE;
#else
            use_rawdata = FALSE;
#endif
            break;
        case COMPRESSION_NEXT:        /* 32766: NeXT 2-bit RLE */
        case COMPRESSION_THUNDERSCAN: /* 32809: ThunderScan RLE */
        case COMPRESSION_PIXARFILM:   /* 32908: Pixar companded 10bit LZW */
        case COMPRESSION_JBIG:        /* 34661: ISO JBIG */
            use_rawdata = FALSE;
            break;
        case COMPRESSION_SGILOG:   /* 34676: SGI LogL or LogLuv */
        case COMPRESSION_SGILOG24: /* 34677: SGI 24-bit LogLuv */
            use_rawdata = FALSE;
            break;
        default:
            /*
             * ERROR...
             */
            use_rawdata = FALSE;
            break;
    }
    if (tiff2ps_planarconfiguration == PLANARCONFIG_SEPARATE &&
        tiff2ps_samplesperpixel > 1)
    {
        uint16_t i;

        /*
         * NOTE: This code does not work yet...
         */
        for (i = 1; i < tiff2ps_samplesperpixel; i++)
        {
            fputs(" dup", fd);
        }
        fputs(" ]", fd);
    }

    fprintf(fd, "\n >> %s\n", imageOp);
    if (tiff2ps_ascii85_g)
    {
        fputs(" im_stream status { im_stream flushfile } if\n", fd);
    }
    if (repeat_count > 1)
    {
        if (tile_width < w)
        {
            fprintf(fd, " /im_x im_x %" PRIu32 " add def\n", tile_width);
            if (tile_height < h)
            {
                fprintf(fd, " im_x %" PRIu32 " ge {\n", w);
                fputs("  /im_x 0 def\n", fd);
                fprintf(fd, " /im_y im_y %" PRIu32 " add def\n", tile_height);
                fputs(" } if\n", fd);
            }
        }
        if (tile_height < h && tile_width >= w)
        {
            fprintf(fd, " /im_y im_y %" PRIu32 " add def\n", tile_height);
            if (!TIFFIsTiled(tif))
            {
                fprintf(fd, " /im_h %" PRIu32 " im_y sub", h);
                fprintf(fd, " dup %" PRIu32 " gt { pop", tile_height);
                fprintf(fd, " %" PRIu32 " } if def\n", tile_height);
            }
        }
        fputs("} repeat\n", fd);
    }
    /*
     * End of exec function
     */
    fputs("}\n", fd);

    return (use_rawdata);
}

/* Flip the byte order of buffers with 16 bit samples */
void tiff2ps_PS_FlipBytes(unsigned char *buf, tsize_t count)
{
    int i;
    unsigned char temp;

    if (count <= 0 || tiff2ps_bitspersample <= 8)
    {
        return;
    }

    count--;

    for (i = 0; i < count; i += 2)
    {
        temp = buf[i];
        buf[i] = buf[i + 1];
        buf[i + 1] = temp;
    }
}

int tiff2ps_PS_Lvl2page(FILE *fd, TIFF *tif, uint32_t w, uint32_t h)
{
    uint16_t fillorder;
    int use_rawdata, tiled_image, breaklen = MAXLINE;
    uint32_t chunk_no, num_chunks;
    uint64_t *bc;
    unsigned char *buf_data, *cp;
    tsize_t chunk_size, byte_count;

#ifdef EXP_ASCII85ENCODER
    tsize_t ascii85_l;      /* Length, in bytes, of ascii85_p[] data */
    uint8_t *ascii85_p = 0; /* Holds ASCII85 encoded data */
#endif
    /* A local copy, which the calls below cannot change. */
    const int ascii85 = tiff2ps_ascii85_g;

    PS_Lvl2colorspace(fd, tif);
    use_rawdata = PS_Lvl2ImageDict(fd, tif, w, h);

/* See http://bugzilla.remotesensing.org/show_bug.cgi?id=80 */
#ifdef ENABLE_BROKEN_BEGINENDDATA
    fputs("%%BeginData:\n", fd);
#endif
    fputs("exec\n", fd);

    tiled_image = TIFFIsTiled(tif);
    if (tiled_image)
    {
        num_chunks = TIFFNumberOfTiles(tif);
        if (!TIFFGetField(tif, TIFFTAG_TILEBYTECOUNTS, &bc))
        {
            TIFFError(tiff2ps_filename,
                      "Can't read bytecounts of tiles at PS_Lvl2page()");
            return (FALSE);
        }
    }
    else
    {
        num_chunks = TIFFNumberOfStrips(tif);
        if (!TIFFGetField(tif, TIFFTAG_STRIPBYTECOUNTS, &bc))
        {
            TIFFError(tiff2ps_filename,
                      "Can't read bytecounts of strips at PS_Lvl2page()");
            return (FALSE);
        }
    }

    if (use_rawdata)
    {
        chunk_size = (tsize_t)bc[0];
        for (chunk_no = 1; chunk_no < num_chunks; chunk_no++)
        {
            if ((tsize_t)bc[chunk_no] > chunk_size)
            {
                chunk_size = (tsize_t)bc[chunk_no];
            }
        }
    }
    else
    {
        if (tiled_image)
        {
            chunk_size = TIFFTileSize(tif);
        }
        else
        {
            chunk_size = TIFFStripSize(tif);
        }
    }
    buf_data = (unsigned char *)tiff2ps_limitMalloc(chunk_size);
    if (!buf_data)
    {
        TIFFError(tiff2ps_filename,
                  "Can't alloc %" TIFF_SSIZE_FORMAT " bytes for %s.",
                  chunk_size, tiled_image ? "tiles" : "strips");
        return (FALSE);
    }

#ifdef EXP_ASCII85ENCODER
    if (ascii85)
    {
        tmsize_t ascii85_size;
        /*
         * Allocate a buffer to hold the ASCII85 encoded data.  Note
         * that it is allocated with sufficient room to hold the
         * encoded data (5*chunk_size/4) plus the EOD marker (+8)
         * and formatting line breaks.  The line breaks are more
         * than taken care of by using 6*chunk_size/4 rather than
         * 5*chunk_size/4.
         */

        ascii85_size =
            _TIFFAddSSize(tif, chunk_size, chunk_size / 2, "ASCII85 buffer");
        if (ascii85_size == 0 && chunk_size != 0)
        {
            _TIFFfree(buf_data);
            TIFFError(tiff2ps_filename,
                      "Cannot allocate ASCII85 encoding buffer.");
            return (FALSE);
        }
        ascii85_size = _TIFFAddSSize(tif, ascii85_size, 8, "ASCII85 buffer");
        if (ascii85_size == 0)
        {
            _TIFFfree(buf_data);
            TIFFError(tiff2ps_filename,
                      "Cannot allocate ASCII85 encoding buffer.");
            return (FALSE);
        }
        ascii85_p = (uint8_t *)tiff2ps_limitMalloc(ascii85_size);

        if (!ascii85_p)
        {
            _TIFFfree(buf_data);

            TIFFError(tiff2ps_filename,
                      "Cannot allocate ASCII85 encoding buffer.");
            return (FALSE);
        }
    }
#endif

    TIFFGetFieldDefaulted(tif, TIFFTAG_FILLORDER, &fillorder);
    for (chunk_no = 0; chunk_no < num_chunks; chunk_no++)
    {
        if (ascii85)
        {
            tiff2ps_Ascii85Init();
        }
        else
        {
            breaklen = MAXLINE;
        }
        if (use_rawdata)
        {
            if (tiled_image)
            {
                byte_count =
                    TIFFReadRawTile(tif, chunk_no, buf_data, chunk_size);
            }
            else
            {
                byte_count =
                    TIFFReadRawStrip(tif, chunk_no, buf_data, chunk_size);
            }
            if (fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buf_data, byte_count);
            }
        }
        else
        {
            if (tiled_image)
            {
                byte_count =
                    TIFFReadEncodedTile(tif, chunk_no, buf_data, chunk_size);
            }
            else
            {
                byte_count =
                    TIFFReadEncodedStrip(tif, chunk_no, buf_data, chunk_size);
            }
        }
        if (byte_count < 0)
        {
            TIFFError(tiff2ps_filename, "Can't read %s %" PRIu32 ".",
                      tiled_image ? "tile" : "strip", chunk_no);
            if (ascii85)
            {
                tiff2ps_Ascii85Put('\0', fd);
            }
        }
        /*
         * for 16 bits, the two bytes must be most significant
         * byte first
         */
        if (tiff2ps_bitspersample == 16 && !TIFFIsBigEndian(tif))
        {
            tiff2ps_PS_FlipBytes(buf_data, byte_count);
        }
        /*
         * For images with alpha, matte against a white background;
         * i.e. Cback * (1 - Aimage) where Cback = 1. We will fill the
         * lower part of the buffer with the modified values.
         *
         * XXX: needs better solution
         */
        if (tiff2ps_alpha)
        {
            int adjust, i, j = 0;
            int ncomps = tiff2ps_samplesperpixel - tiff2ps_extrasamples;
            for (i = 0; (i + ncomps) < byte_count; i += tiff2ps_samplesperpixel)
            {
                adjust = 255 - buf_data[i + ncomps];
                switch (ncomps)
                {
                    case 1:
                        buf_data[j++] = (unsigned char)(buf_data[i] + adjust);
                        break;
                    case 2:
                        buf_data[j++] = (unsigned char)(buf_data[i] + adjust);
                        buf_data[j++] =
                            (unsigned char)(buf_data[i + 1] + adjust);
                        break;
                    case 3:
                        buf_data[j++] = (unsigned char)(buf_data[i] + adjust);
                        buf_data[j++] =
                            (unsigned char)(buf_data[i + 1] + adjust);
                        buf_data[j++] =
                            (unsigned char)(buf_data[i + 2] + adjust);
                        break;
                    default:
                        break;
                }
            }
            byte_count -= j;
        }

        if (ascii85)
        {
#ifdef EXP_ASCII85ENCODER
            ascii85_l =
                tiff2ps_Ascii85EncodeBlock(ascii85_p, 1, buf_data, byte_count);

            if (ascii85_l > 0)
            {
                fwrite(ascii85_p, (size_t)ascii85_l, 1, fd);
            }
#else
            for (cp = buf_data; byte_count > 0; byte_count--)
            {
                tiff2ps_Ascii85Put(*cp++, fd);
            }
#endif
        }
        else
        {
            for (cp = buf_data; byte_count > 0; byte_count--)
            {
                putc(tiff2ps_hex[((*cp) >> 4) & 0xf], fd);
                putc(tiff2ps_hex[(*cp) & 0xf], fd);
                cp++;

                if (--breaklen <= 0)
                {
                    putc('\n', fd);
                    breaklen = MAXLINE;
                }
            }
        }

        if (!ascii85)
        {
            if (tiff2ps_level2 || tiff2ps_level3)
            {
                putc('>', fd);
            }
            putc('\n', fd);
        }
#ifndef EXP_ASCII85ENCODER
        else
        {
            tiff2ps_Ascii85Flush(fd);
        }
#endif
    }

#ifdef EXP_ASCII85ENCODER
    if (ascii85_p)
    {
        _TIFFfree(ascii85_p);
    }
#endif

    _TIFFfree(buf_data);
#ifdef ENABLE_BROKEN_BEGINENDDATA
    fputs("%%EndData\n", fd);
#endif
    return (TRUE);
}
