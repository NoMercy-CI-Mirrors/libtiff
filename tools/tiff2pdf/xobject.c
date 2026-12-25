/*
 *
 * tiff2pdf - converts a TIFF image to a PDF document
 *
 * Copyright (c) 2003 Ross Finlayson
 *
 * Permission to use, copy, modify, distribute, and sell this software and
 * its documentation for any purpose is hereby granted without fee, provided
 * that (i) the above copyright notices and this permission notice appear in
 * all copies of the software and related documentation, and (ii) the name of
 * Ross Finlayson may not be used in any advertising or
 * publicity relating to the software without the specific, prior written
 * permission of Ross Finlayson.
 *
 * THE SOFTWARE IS PROVIDED "AS-IS" AND WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS, IMPLIED OR OTHERWISE, INCLUDING WITHOUT LIMITATION, ANY
 * WARRANTY OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 *
 * IN NO EVENT SHALL ROSS FINLAYSON BE LIABLE FOR
 * ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL DAMAGES OF ANY KIND,
 * OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
 * WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND ON ANY THEORY OF
 * LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
 * OF THIS SOFTWARE.
 */

/* Before any system header, as they can select 64-bit file offsets. */
#include "libport.h"
#include "tif_config.h"

#include <math.h>
#include <stdio.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

static tsize_t t2p_write_pdf_xobject_cs(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_calcs(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_icccs(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_decode(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_stream_filter(ttile_t, T2P *, TIFF *);

/*
        This function writes a PDF Image XObject stream dictionary to output.
*/

tsize_t t2p_write_pdf_xobject_stream_dict(ttile_t tile, T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_xobject_stream_dict()";

    written += t2p_write_pdf_stream_dict(0, t2p->pdf_xrefcount + 1, output);
    add_t2pWriteFile_check(output,
                           "/Type /XObject \n/Subtype /Image \n/Name /Im", 42,
                           mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu16,
                      (uint16_t)(t2p->pdf_page + 1u));
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    if (tile != 0)
    {
        add_t2pWriteFile_check(output, "_", 1, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, tile);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    }
    add_t2pWriteFile_check(output, "\n/Width ", 8, mod, written);
    if (tile == 0)
    {
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->tiff_width);
    }
    else
    {
        /* a padded tile passed through is declared whole, and clipped by
         * the page content stream */
        if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile - 1) !=
                0 &&
            !t2p->tiff_tiles[t2p->pdf_page].tiles_tiles[tile - 1].tile_padwidth)
        {
            buflen =
                snprintf(buffer, sizeof(buffer), "%" PRIu32,
                         t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilewidth);
        }
        else
        {
            buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                              t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth);
        }
    }
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "\n/Height ", 9, mod, written);
    if (tile == 0)
    {
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->tiff_length);
    }
    else
    {
        if (t2p_tile_is_bottom_edge(t2p->tiff_tiles[t2p->pdf_page], tile - 1) !=
                0 &&
            !t2p->tiff_tiles[t2p->pdf_page]
                 .tiles_tiles[tile - 1]
                 .tile_padlength)
        {
            buflen =
                snprintf(buffer, sizeof(buffer), "%" PRIu32,
                         t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilelength);
        }
        else
        {
            buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                              t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength);
        }
    }
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "\n/BitsPerComponent ", 19, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%" PRIu16, t2p->tiff_bitspersample);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "\n/ColorSpace ", 13, mod, written);
    written += t2p_write_pdf_xobject_cs(t2p, output);
    if (t2p->pdf_image_interpolate)
    {
        add_t2pWriteFile_check(output, "\n/Interpolate true", 18, mod, written);
    }
    if ((t2p->pdf_switchdecode != 0)
#ifdef CCITT_SUPPORT
        && !(t2p->pdf_colorspace & T2P_CS_BILEVEL &&
             t2p->pdf_compression == T2P_COMPRESS_G4)
#endif
    )
    {
        written += t2p_write_pdf_xobject_decode(t2p, output);
    }
    written += t2p_write_pdf_xobject_stream_filter(tile, t2p, output);

    return (written);
}

/* used to normalize the White Point */
#define normalizePoint(x, y, z)                                                \
    do                                                                         \
    {                                                                          \
        if (!TIFF_FLOAT_EQ(y, 0.0f))                                           \
        {                                                                      \
            (x) /= (y);                                                        \
            (z) /= (y);                                                        \
            (y) = 1.0f;                                                        \
        }                                                                      \
    } while (0)

/*
 * This function writes a PDF Image XObject Colorspace name to output.
 */

/* Recursion: an indexed colour space calls this again for its base colour
 * space, with T2P_CS_PALETTE cleared, so the recursion is one level deep.
 * NOLINTNEXTLINE(misc-no-recursion) */
static tsize_t t2p_write_pdf_xobject_cs(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[128];
    int buflen = 0;

    float X_W = 1.0f;
    float Y_W = 1.0f;
    float Z_W = 1.0f;
    const char mod[] = "t2p_write_pdf_xobject_cs()";

    if ((t2p->pdf_colorspace & T2P_CS_ICCBASED) != 0)
    {
        written += t2p_write_pdf_xobject_icccs(t2p, output);
        return (written);
    }
    if ((t2p->pdf_colorspace & T2P_CS_PALETTE) != 0)
    {
        add_t2pWriteFile_check(output, "[ /Indexed ", 11, mod, written);
        t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace ^ T2P_CS_PALETTE);
        written += t2p_write_pdf_xobject_cs(t2p, output);
        t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_PALETTE);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                          (uint32_t)(0x1u << t2p->tiff_bitspersample) - 1u);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " ", 1, mod, written);
        buflen =
            snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_palettecs);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ]\n", 7, mod, written);
        return (written);
    }
    if (t2p->pdf_colorspace & T2P_CS_BILEVEL)
    {
        add_t2pWriteFile_check(output, "/DeviceGray \n", 13, mod, written);
    }
    if (t2p->pdf_colorspace & T2P_CS_GRAY)
    {
        if (t2p->pdf_colorspace & T2P_CS_CALGRAY)
        {
            written += t2p_write_pdf_xobject_calcs(t2p, output);
        }
        else
        {
            add_t2pWriteFile_check(output, "/DeviceGray \n", 13, mod, written);
        }
    }
    if (t2p->pdf_colorspace & T2P_CS_RGB)
    {
        if (t2p->pdf_colorspace & T2P_CS_CALRGB)
        {
            written += t2p_write_pdf_xobject_calcs(t2p, output);
        }
        else
        {
            add_t2pWriteFile_check(output, "/DeviceRGB \n", 12, mod, written);
        }
    }
    if (t2p->pdf_colorspace & T2P_CS_CMYK)
    {
        add_t2pWriteFile_check(output, "/DeviceCMYK \n", 13, mod, written);
    }
    if (t2p->pdf_colorspace & T2P_CS_LAB)
    {
        add_t2pWriteFile_check(output, "[/Lab << \n", 10, mod, written);
        add_t2pWriteFile_check(output, "/WhitePoint ", 12, mod, written);
        X_W = t2p->tiff_whitechromaticities[0];
        Y_W = t2p->tiff_whitechromaticities[1];
        Z_W = 1.0f - (X_W + Y_W);
        normalizePoint(X_W, Y_W, Z_W);
        buflen = snprintf(buffer, sizeof(buffer), "[%.4f %.4f %.4f] \n",
                          (double)X_W, (double)Y_W, (double)Z_W);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, "/Range ", 7, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "[%d %d %d %d] \n",
                          t2p->pdf_labrange[0], t2p->pdf_labrange[1],
                          t2p->pdf_labrange[2], t2p->pdf_labrange[3]);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, ">>] \n", 5, mod, written);
    }

    return (written);
}

tsize_t t2p_write_pdf_transfer(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_transfer()";

    add_t2pWriteFile_check(output, "<< /Type /ExtGState \n/TR ", 25, mod,
                           written);
    if (t2p->tiff_transferfunctioncount == 1)
    {
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                          t2p->pdf_xrefcount + 1u);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
    }
    else
    {
        add_t2pWriteFile_check(output, "[ ", 2, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                          t2p->pdf_xrefcount + 1u);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                          t2p->pdf_xrefcount + 2u);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                          t2p->pdf_xrefcount + 3u);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
        add_t2pWriteFile_check(output, "/Identity ] ", 12, mod, written);
    }

    add_t2pWriteFile_check(output, " >> \n", 5, mod, written);

    return (written);
}

tsize_t t2p_write_pdf_transfer_dict(T2P *t2p, TIFF *output, uint16_t i)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    uint32_t entry_count;
    tmsize_t stream_size;
    (void)i; /* XXX */
    const char mod[] = "t2p_write_pdf_transfer_dict()";

    if (!t2p_transfer_function_sizes(t2p, &entry_count, &stream_size))
    {
        return 0;
    }

    add_t2pWriteFile_check(output, "/FunctionType 0 \n", 17, mod, written);
    add_t2pWriteFile_check(output, "/Domain [0.0 1.0] \n", 19, mod, written);
    add_t2pWriteFile_check(output, "/Range [0.0 1.0] \n", 18, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "/Size [%" PRIu32 "] \n", entry_count);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "/BitsPerSample 16 \n", 19, mod, written);
    written += t2p_write_pdf_stream_dict(stream_size, 0, output);

    return (written);
}

tsize_t t2p_write_pdf_transfer_stream(T2P *t2p, TIFF *output, uint16_t i)
{

    tsize_t written = 0;
    uint32_t entry_count;
    tmsize_t stream_size;

    if (!t2p_transfer_function_sizes(t2p, &entry_count, &stream_size))
    {
        return 0;
    }
    (void)entry_count;

    written += t2p_write_pdf_stream(t2p->tiff_transferfunction[i], stream_size,
                                    output);

    return (written);
}

/*
        This function writes a PDF Image XObject Colorspace array to output.
*/

static tsize_t t2p_write_pdf_xobject_calcs(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[256];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_xobject_calcs()";

    float X_W = 0.0f;
    float Y_W = 0.0f;
    float Z_W = 0.0f;
    float X_R = 0.0f;
    float Y_R = 0.0f;
    float Z_R = 0.0f;
    float X_G = 0.0f;
    float Y_G = 0.0f;
    float Z_G = 0.0f;
    float X_B = 0.0f;
    float Y_B = 0.0f;
    float Z_B = 0.0f;
    float x_w = 0.0f;
    float y_w = 0.0f;
    float z_w = 0.0f;
    float x_r = 0.0f;
    float y_r = 0.0f;
    float x_g = 0.0f;
    float y_g = 0.0f;
    float x_b = 0.0f;
    float y_b = 0.0f;
    float R = 1.0f;
    float G = 1.0f;
    float B = 1.0f;

    add_t2pWriteFile_check(output, "[", 1, mod, written);
    if (t2p->pdf_colorspace & T2P_CS_CALGRAY)
    {
        add_t2pWriteFile_check(output, "/CalGray ", 9, mod, written);
        X_W = t2p->tiff_whitechromaticities[0];
        Y_W = t2p->tiff_whitechromaticities[1];
        Z_W = 1.0f - (X_W + Y_W);
        normalizePoint(X_W, Y_W, Z_W);
    }
    if (t2p->pdf_colorspace & T2P_CS_CALRGB)
    {
        add_t2pWriteFile_check(output, "/CalRGB ", 8, mod, written);
        x_w = t2p->tiff_whitechromaticities[0];
        y_w = t2p->tiff_whitechromaticities[1];
        x_r = t2p->tiff_primarychromaticities[0];
        y_r = t2p->tiff_primarychromaticities[1];
        x_g = t2p->tiff_primarychromaticities[2];
        y_g = t2p->tiff_primarychromaticities[3];
        x_b = t2p->tiff_primarychromaticities[4];
        y_b = t2p->tiff_primarychromaticities[5];
        z_w = y_w * ((x_g - x_b) * y_r - (x_r - x_b) * y_g + (x_r - x_g) * y_b);
        Y_R = (y_r / R) *
              ((x_g - x_b) * y_w - (x_w - x_b) * y_g + (x_w - x_g) * y_b) / z_w;
        X_R = Y_R * x_r / y_r;
        Z_R = Y_R * (((1 - x_r) / y_r) - 1);
        Y_G = ((0.0f - (y_g)) / G) *
              ((x_r - x_b) * y_w - (x_w - x_b) * y_r + (x_w - x_r) * y_b) / z_w;
        X_G = Y_G * x_g / y_g;
        Z_G = Y_G * (((1 - x_g) / y_g) - 1);
        Y_B = (y_b / B) *
              ((x_r - x_g) * y_w - (x_w - x_g) * y_r + (x_w - x_r) * y_g) / z_w;
        X_B = Y_B * x_b / y_b;
        Z_B = Y_B * (((1 - x_b) / y_b) - 1);
        X_W = (X_R * R) + (X_G * G) + (X_B * B);
        Y_W = (Y_R * R) + (Y_G * G) + (Y_B * B);
        Z_W = (Z_R * R) + (Z_G * G) + (Z_B * B);
        normalizePoint(X_W, Y_W, Z_W);
    }
    add_t2pWriteFile_check(output, "<< \n", 4, mod, written);
    if (t2p->pdf_colorspace & T2P_CS_CALGRAY)
    {
        add_t2pWriteFile_check(output, "/WhitePoint ", 12, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "[%.4f %.4f %.4f] \n",
                          (double)X_W, (double)Y_W, (double)Z_W);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, "/Gamma 2.2 \n", 12, mod, written);
    }
    if (t2p->pdf_colorspace & T2P_CS_CALRGB)
    {
        add_t2pWriteFile_check(output, "/WhitePoint ", 12, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "[%.4f %.4f %.4f] \n",
                          (double)X_W, (double)Y_W, (double)Z_W);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, "/Matrix ", 8, mod, written);
        buflen = snprintf(buffer, sizeof(buffer),
                          "[%.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f] \n",
                          (double)X_R, (double)Y_R, (double)Z_R, (double)X_G,
                          (double)Y_G, (double)Z_G, (double)X_B, (double)Y_B,
                          (double)Z_B);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, "/Gamma [2.2 2.2 2.2] \n", 22, mod,
                               written);
    }
    add_t2pWriteFile_check(output, ">>] \n", 5, mod, written);

    return (written);
}

/*
        This function writes a PDF Image XObject Colorspace array to output.
*/

static tsize_t t2p_write_pdf_xobject_icccs(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_xobject_icccs()";

    add_t2pWriteFile_check(output, "[/ICCBased ", 11, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_icccs);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " 0 R] \n", 7, mod, written);

    return (written);
}

tsize_t t2p_write_pdf_xobject_icccs_dict(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_xobject_icccs_dict()";

    add_t2pWriteFile_check(output, "/N ", 3, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu16 " \n",
                      t2p->tiff_samplesperpixel);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "/Alternate ", 11, mod, written);
    t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace ^ T2P_CS_ICCBASED);
    written += t2p_write_pdf_xobject_cs(t2p, output);
    t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_ICCBASED);
    written += t2p_write_pdf_stream_dict(t2p->tiff_iccprofilelength, 0, output);

    return (written);
}

tsize_t t2p_write_pdf_xobject_icccs_stream(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;

    written += t2p_write_pdf_stream(
        t2p->tiff_iccprofile, (tsize_t)t2p->tiff_iccprofilelength, output);

    return (written);
}

/*
        This function writes a palette stream for an indexed color space to
   output.
*/

tsize_t t2p_write_pdf_xobject_palettecs_stream(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;

    written += t2p_write_pdf_stream((tdata_t)t2p->pdf_palette,
                                    (tsize_t)t2p->pdf_palettesize, output);

    return (written);
}

/*
        This function writes a PDF Image XObject Decode array to output.
*/

static tsize_t t2p_write_pdf_xobject_decode(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    int i = 0;
    const char mod[] = "t2p_write_pdf_xobject_decode()";

    add_t2pWriteFile_check(output, "/Decode [ ", 10, mod, written);
    for (i = 0; i < t2p->tiff_samplesperpixel; i++)
    {
        add_t2pWriteFile_check(output, "1 0 ", 4, mod, written);
    }
    add_t2pWriteFile_check(output, "]\n", 2, mod, written);

    return (written);
}

/*
        This function writes a PDF Image XObject stream filter name and
   parameters to output.
*/

static tsize_t t2p_write_pdf_xobject_stream_filter(ttile_t tile, T2P *t2p,
                                                   TIFF *output)
{

    tsize_t written = 0;
#if defined(CCITT_SUPPORT) || defined(ZIP_SUPPORT)
    char buffer[32];
    int buflen = 0;
#endif
    const char mod[] = "t2p_write_pdf_xobject_stream_filter()";

#if !defined(CCITT_SUPPORT) && !defined(JPEG_SUPPORT)
    (void)tile; /* only needed for the CCITT Group 4 and JPEG parameters */
#endif
    if (t2p->pdf_compression == T2P_COMPRESS_NONE)
    {
        return (written);
    }
    add_t2pWriteFile_check(output, "/Filter ", 8, mod, written);
    switch (t2p->pdf_compression)
    {
        case T2P_COMPRESS_NONE:
            break;
#ifdef CCITT_SUPPORT
        case T2P_COMPRESS_G4:
            add_t2pWriteFile_check(output, "/CCITTFaxDecode ", 16, mod,
                                   written);
            add_t2pWriteFile_check(output, "/DecodeParms ", 13, mod, written);
            add_t2pWriteFile_check(output, "<< /K -1 ", 9, mod, written);
            if (tile == 0)
            {
                add_t2pWriteFile_check(output, "/Columns ", 9, mod, written);
                buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                                  t2p->tiff_width);
                check_snprintf_ret(t2p, buflen, buffer);
                add_t2pWriteFile_check(output, buffer, buflen, mod, written);
                add_t2pWriteFile_check(output, " /Rows ", 7, mod, written);
                buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                                  t2p->tiff_length);
                check_snprintf_ret(t2p, buflen, buffer);
                add_t2pWriteFile_check(output, buffer, buflen, mod, written);
            }
            else
            {
                if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page],
                                           tile - 1) == 0)
                {
                    add_t2pWriteFile_check(output, "/Columns ", 9, mod,
                                           written);
                    buflen = snprintf(
                        buffer, sizeof(buffer), "%" PRIu32,
                        t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth);
                    check_snprintf_ret(t2p, buflen, buffer);
                    add_t2pWriteFile_check(output, buffer, buflen, mod,
                                           written);
                }
                else
                {
                    add_t2pWriteFile_check(output, "/Columns ", 9, mod,
                                           written);
                    buflen = snprintf(
                        buffer, sizeof(buffer), "%" PRIu32,
                        t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilewidth);
                    check_snprintf_ret(t2p, buflen, buffer);
                    add_t2pWriteFile_check(output, buffer, buflen, mod,
                                           written);
                }
                if (t2p_tile_is_bottom_edge(t2p->tiff_tiles[t2p->pdf_page],
                                            tile - 1) == 0)
                {
                    add_t2pWriteFile_check(output, " /Rows ", 7, mod, written);
                    buflen = snprintf(
                        buffer, sizeof(buffer), "%" PRIu32,
                        t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength);
                    check_snprintf_ret(t2p, buflen, buffer);
                    add_t2pWriteFile_check(output, buffer, buflen, mod,
                                           written);
                }
                else
                {
                    add_t2pWriteFile_check(output, " /Rows ", 7, mod, written);
                    buflen = snprintf(
                        buffer, sizeof(buffer), "%" PRIu32,
                        t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilelength);
                    check_snprintf_ret(t2p, buflen, buffer);
                    add_t2pWriteFile_check(output, buffer, buflen, mod,
                                           written);
                }
            }
            if (t2p->pdf_switchdecode == 0)
            {
                add_t2pWriteFile_check(output, " /BlackIs1 true ", 16, mod,
                                       written);
            }
            add_t2pWriteFile_check(output, ">>\n", 3, mod, written);
            break;
#endif
#ifdef JPEG_SUPPORT
        case T2P_COMPRESS_JPEG:
            add_t2pWriteFile_check(output, "/DCTDecode ", 11, mod, written);

            /* The JPEG data of RGB tiles passed through codes the RGB
             * samples, not YCbCr (#1241).  That of RGB strips does too, but
             * they carry an APP14 marker that says so, which overrides the
             * dictionary.  The JPEG data of images in the CMYK colour space,
             * passed through or encoded with -j, codes their four samples,
             * not YCCK, and libtiff writes no APP14 marker for it; YCCK data
             * from other writers carries one, which overrides the
             * dictionary (#1252). */
            if ((tile != 0 && t2p->pdf_transcode == T2P_TRANSCODE_RAW &&
                 t2p->tiff_photometric == PHOTOMETRIC_RGB) ||
                (t2p->pdf_colorspace & T2P_CS_CMYK) != 0)
            {
                add_t2pWriteFile_check(output, "/DecodeParms ", 13, mod,
                                       written);
                add_t2pWriteFile_check(output, "<< /ColorTransform 0 >>\n", 24,
                                       mod, written);
            }
            else if (t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
            {
                add_t2pWriteFile_check(output, "/DecodeParms ", 13, mod,
                                       written);
                add_t2pWriteFile_check(output, "<< /ColorTransform 1 >>\n", 24,
                                       mod, written);
            }
            break;
#endif
#ifdef ZIP_SUPPORT
        case T2P_COMPRESS_ZIP:
            add_t2pWriteFile_check(output, "/FlateDecode ", 13, mod, written);
            if (t2p->pdf_compressionquality % 100)
            {
                add_t2pWriteFile_check(output, "/DecodeParms ", 13, mod,
                                       written);
                add_t2pWriteFile_check(output, "<< /Predictor ", 14, mod,
                                       written);
                buflen =
                    snprintf(buffer, sizeof(buffer), "%" PRIu16,
                             (uint16_t)(t2p->pdf_compressionquality % 100u));
                check_snprintf_ret(t2p, buflen, buffer);
                add_t2pWriteFile_check(output, buffer, buflen, mod, written);
                add_t2pWriteFile_check(output, " /Columns ", 10, mod, written);
                buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                                  t2p->tiff_width);
                check_snprintf_ret(t2p, buflen, buffer);
                add_t2pWriteFile_check(output, buffer, buflen, mod, written);
                add_t2pWriteFile_check(output, " /Colors ", 9, mod, written);
                buflen = snprintf(buffer, sizeof(buffer), "%" PRIu16,
                                  t2p->tiff_samplesperpixel);
                check_snprintf_ret(t2p, buflen, buffer);
                add_t2pWriteFile_check(output, buffer, buflen, mod, written);
                add_t2pWriteFile_check(output, " /BitsPerComponent ", 19, mod,
                                       written);
                buflen = snprintf(buffer, sizeof(buffer), "%" PRIu16,
                                  t2p->tiff_bitspersample);
                check_snprintf_ret(t2p, buflen, buffer);
                add_t2pWriteFile_check(output, buffer, buflen, mod, written);
                add_t2pWriteFile_check(output, ">>\n", 3, mod, written);
            }
            break;
#endif
        default:
            break;
    }

    return (written);
}
