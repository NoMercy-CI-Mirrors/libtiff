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

#ifndef TIFF2PDF_H
#define TIFF2PDF_H

/**
 * @file tiff2pdf.h
 * @brief Declarations private to the modules of the tiff2pdf tool.
 */

#include <stdio.h>
#include <stdlib.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#define TIFF2PDF_MODULE "tiff2pdf"

#define PS_UNIT_SIZE 72.0f

#define TIFF_DIR_MAX 65534

#define DEFAULT_MAX_MALLOC (256 * 1024 * 1024)

/* This type is of PDF color spaces. */
typedef enum
{
    T2P_CS_BILEVEL = 0x01,   /* Bilevel, black and white */
    T2P_CS_GRAY = 0x02,      /* Single channel */
    T2P_CS_RGB = 0x04,       /* Three channel tristimulus RGB */
    T2P_CS_CMYK = 0x08,      /* Four channel CMYK print inkset */
    T2P_CS_LAB = 0x10,       /* Three channel L*a*b* color space */
    T2P_CS_PALETTE = 0x1000, /* One of the above with a color map */
    T2P_CS_CALGRAY = 0x20,   /* Calibrated single channel */
    T2P_CS_CALRGB = 0x40,    /* Calibrated three channel tristimulus RGB */
    T2P_CS_ICCBASED = 0x80   /* ICC profile color specification */
} t2p_cs_t;

/* This type is of PDF compression types.  */
typedef enum
{
    T2P_COMPRESS_NONE = 0x00
#ifdef CCITT_SUPPORT
    ,
    T2P_COMPRESS_G4 = 0x01
#endif
#ifdef JPEG_SUPPORT
    ,
    T2P_COMPRESS_JPEG = 0x02
#endif
#ifdef ZIP_SUPPORT
    ,
    T2P_COMPRESS_ZIP = 0x04
#endif
} t2p_compress_t;

/* This type is whether TIFF image data can be used in PDF without transcoding.
 */
typedef enum
{
    T2P_TRANSCODE_RAW = 0x01, /* The raw data from the input can be used without
                                 recompressing */
    T2P_TRANSCODE_ENCODE =
        0x02 /* The data from the input is perhaps unencoded and reencoded */
} t2p_transcode_t;

/* This type is of information about the data samples of the input image. */
typedef enum
{
    T2P_SAMPLE_NOTHING =
        0x0000, /* The unencoded samples are normal for the output colorspace */
    T2P_SAMPLE_ABGR_TO_RGB =
        0x0001, /* The unencoded samples are the result of ReadRGBAImage */
    T2P_SAMPLE_RGBA_TO_RGB =
        0x0002, /* The unencoded samples are contiguous RGBA */
    T2P_SAMPLE_RGBAA_TO_RGB =
        0x0004, /* The unencoded samples are RGBA with premultiplied alpha */
    T2P_SAMPLE_YCBCR_TO_RGB = 0x0008,
    T2P_SAMPLE_YCBCR_TO_LAB = 0x0010,
    T2P_SAMPLE_REALIZE_PALETTE =
        0x0020, /* The unencoded samples are indexes into the color map */
    T2P_SAMPLE_SIGNED_TO_UNSIGNED =
        0x0040, /* The unencoded samples are signed instead of unsigned */
    T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED =
        0x0040, /* The L*a*b* samples have a* and b* signed */
    T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG =
        0x0100 /* The unencoded samples are separate instead of contiguous */
} t2p_sample_t;

/* This type is of error status of the T2P struct. */
typedef enum
{
    T2P_ERR_OK =
        0, /* This is the value of t2p->t2p_error when there is no error */
    T2P_ERR_ERROR =
        1 /* This is the value of t2p->t2p_error when there was an error */
} t2p_err_t;

/* This struct defines a logical page of a TIFF. */
typedef struct
{
    tdir_t page_directory;
    uint32_t page_number;
    ttile_t page_tilecount;
    uint32_t page_extra;
} T2P_PAGE;

/* This struct defines a PDF rectangle's coordinates. */
typedef struct
{
    float x1;
    float y1;
    float x2;
    float y2;
    float mat[9];
} T2P_BOX;

/* This struct defines a tile of a PDF.  */
typedef struct
{
    T2P_BOX tile_box;
    /* Nonzero for a right-edge or bottom-edge tile whose JPEG data, passed
       through, codes the whole padded tile width or length. */
    int tile_padwidth;
    int tile_padlength;
} T2P_TILE;

/* This struct defines information about the tiles on a PDF page. */
typedef struct
{
    ttile_t tiles_tilecount;
    uint32_t tiles_tilewidth;
    uint32_t tiles_tilelength;
    uint32_t tiles_tilecountx;
    uint32_t tiles_tilecounty;
    uint32_t tiles_edgetilewidth;
    uint32_t tiles_edgetilelength;
    T2P_TILE *tiles_tiles;
} T2P_TILES;

/* This struct is the context of a function to generate PDF from a TIFF. */
typedef struct
{
    t2p_err_t t2p_error;
    T2P_PAGE *tiff_pages;
    T2P_TILES *tiff_tiles;
    tdir_t tiff_pagecount;
    uint16_t tiff_compression;
    uint16_t tiff_photometric;
    uint16_t tiff_fillorder;
    uint16_t tiff_bitspersample;
    uint16_t tiff_samplesperpixel;
    uint16_t tiff_planar;
    uint32_t tiff_width;
    uint32_t tiff_length;
    float tiff_xres;
    float tiff_yres;
    uint16_t tiff_orientation;
    tsize_t tiff_datasize;
    tsize_t tiff_maxdatasize;
    uint16_t tiff_resunit;
    uint16_t pdf_centimeters;
    uint16_t pdf_overrideres;
    uint16_t pdf_overridepagesize;
    float pdf_defaultxres;
    float pdf_defaultyres;
    float pdf_xres;
    float pdf_yres;
    float pdf_defaultpagewidth;
    float pdf_defaultpagelength;
    float pdf_pagewidth;
    float pdf_pagelength;
    float pdf_imagewidth;
    float pdf_imagelength;
    int pdf_image_fillpage; /* 0 (default: no scaling, 1:scale imagesize to
                               pagesize */
    T2P_BOX pdf_mediabox;
    T2P_BOX pdf_imagebox;
    uint16_t pdf_majorversion;
    uint16_t pdf_minorversion;
    uint32_t pdf_catalog;
    uint32_t pdf_pages;
    uint32_t pdf_info;
    uint32_t pdf_palettecs;
    uint16_t pdf_fitwindow;
    uint32_t pdf_startxref;
#define TIFF2PDF_FILEID_SIZE 33
    char pdf_fileid[TIFF2PDF_FILEID_SIZE];
#define TIFF2PDF_DATETIME_SIZE 17
    char pdf_datetime[TIFF2PDF_DATETIME_SIZE];
#define TIFF2PDF_CREATOR_SIZE 512
    char pdf_creator[TIFF2PDF_CREATOR_SIZE];
    int pdf_creator_set;
#define TIFF2PDF_AUTHOR_SIZE 512
    char pdf_author[TIFF2PDF_AUTHOR_SIZE];
    int pdf_author_set;
#define TIFF2PDF_TITLE_SIZE 512
    char pdf_title[TIFF2PDF_TITLE_SIZE];
    int pdf_title_set;
#define TIFF2PDF_SUBJECT_SIZE 512
    char pdf_subject[TIFF2PDF_SUBJECT_SIZE];
    int pdf_subject_set;
#define TIFF2PDF_KEYWORDS_SIZE 512
    char pdf_keywords[TIFF2PDF_KEYWORDS_SIZE];
    int pdf_keywords_set;
    t2p_cs_t pdf_colorspace;
    uint16_t pdf_colorspace_invert;
    uint16_t pdf_switchdecode;
    uint16_t pdf_palettesize;
    unsigned char *pdf_palette;
    int pdf_labrange[4];
    t2p_compress_t pdf_defaultcompression;
    uint16_t pdf_defaultcompressionquality;
    t2p_compress_t pdf_compression;
    uint16_t
        pdf_compressionquality; /* for deflate : 100 * zipquality + predictor */
    uint16_t pdf_nopassthrough;
    t2p_transcode_t pdf_transcode;
    t2p_sample_t pdf_sample;
    uint32_t *pdf_xrefoffsets;
    uint32_t pdf_xrefcount;
    tdir_t pdf_page;
    float tiff_whitechromaticities[2];
    float tiff_primarychromaticities[6];
    float tiff_referenceblackwhite[2];
    uint16_t *tiff_transferfunction[3];
    int pdf_image_interpolate; /* 0 (default) : do not interpolate,
                                  1 : interpolate */
    uint16_t tiff_transferfunctioncount;
    uint32_t pdf_icccs;
    uint32_t tiff_iccprofilelength;
    tdata_t tiff_iccprofile;

    /* fields for custom read/write procedures */
    FILE *outputfile;
    int outputdisable;
    tsize_t outputwritten;
    TIFF *output;           /* the current output TIFF handle */
    const char *outputname; /* its name, for reopening it */
} T2P;

#ifdef __cplusplus
extern "C"
{
#endif

    /* These functions are called by main. */

    /**
     * @brief Print the usage text; to stdout if the argument is EXIT_SUCCESS.
     */
    void t2p_usage_info(int);

    /** @brief Look up a paper size name, giving its size in points. */
    int tiff2pdf_match_paper_size(float *, float *, char *);

    /* These functions are used to generate a PDF from a TIFF. */

    /** @brief Allocate a context with the default settings. */
    T2P *t2p_init(void);

    /** @brief Check and normalise the compression settings. */
    void t2p_validate(T2P *);

    /** @brief Write the whole PDF file for the input TIFF. */
    tsize_t t2p_write_pdf(T2P *, TIFF *, TIFF *);

    /** @brief Free a context and what it owns. */
    void t2p_free(T2P *);

    /** @brief Scan the directories of the input and build the page list. */
    void t2p_read_tiff_init(T2P *, TIFF *);

    /** @brief Read the tags of the current page and choose its PDF form. */
    void t2p_read_tiff_data(T2P *, TIFF *);

    /** @brief Compute the image data size of the current page. */
    void t2p_read_tiff_size(T2P *, TIFF *);

    /** @brief Compute the image data size of one tile. */
    void t2p_read_tiff_size_tile(T2P *, TIFF *, ttile_t);

    /** @brief Test whether a tile is in the last column. */
    int t2p_tile_is_right_edge(T2P_TILES, ttile_t);

    /** @brief Test whether a tile is in the last row. */
    int t2p_tile_is_bottom_edge(T2P_TILES, ttile_t);

    /** @brief Write the image data of the current page. */
    tsize_t t2p_readwrite_pdf_image(T2P *, TIFF *, TIFF *);

    /** @brief Write the image data of one tile. */
    tsize_t t2p_readwrite_pdf_image_tile(T2P *, TIFF *, TIFF *, ttile_t);

#ifdef JPEG_SUPPORT
    /** @brief Append the JPEG data of one strip to a single JPEG stream. */
    int t2p_process_jpeg_strip(unsigned char *, tsize_t *, unsigned char *,
                               tsize_t, tsize_t *, tstrip_t, tstrip_t,
                               uint32_t);

    /** @brief Test whether JPEG supports a YCbCr subsampling. */
    int t2p_jpeg_subsampling_ok(uint16_t, uint16_t);

    /** @brief Note which edge tiles code their padded size. */
    void t2p_read_jpeg_padded_tiles(T2P *, TIFF *);

    /** @brief Test whether JPEG strips share their tables and headers. */
    int t2p_jpeg_strips_share_tables(TIFF *, tstrip_t *, tmsize_t);
#endif

    /** @brief Interleave separate sample planes. */
    tsize_t t2p_sample_planar_separate_to_contig(T2P *, unsigned char *,
                                                 unsigned char *, tsize_t);

    /** @brief Replace palette indexes with their colors. */
    tsize_t t2p_sample_realize_palette(T2P *, unsigned char *);

    /** @brief Pack ABGR words into RGB bytes. */
    tsize_t t2p_sample_abgr_to_rgb(tdata_t, uint32_t);

    /** @brief Composite RGBA on white, giving RGB. */
    tsize_t t2p_sample_rgba_to_rgb(tdata_t, uint32_t);

    /** @brief Drop the alpha of premultiplied RGBA. */
    tsize_t t2p_sample_rgbaa_to_rgb(tdata_t, uint32_t);

    /** @brief Convert signed a* and b* samples to unsigned. */
    tsize_t t2p_sample_lab_signed_to_unsigned(tdata_t, uint32_t);

    /** @brief Write data into a stream. */
    tsize_t t2p_write_pdf_stream(tdata_t, tsize_t, TIFF *);

    /** @brief Write the length entry of a stream dictionary. */
    tsize_t t2p_write_pdf_stream_dict(tsize_t, uint32_t, TIFF *);

    /** @brief Write the PDF file header. */
    tsize_t t2p_write_pdf_header(T2P *t2p, TIFF *output);

    /** @brief Write the start of an indirect object. */
    tsize_t t2p_write_pdf_obj_start(uint32_t number, TIFF *output);

    /** @brief Write the end of an indirect object. */
    tsize_t t2p_write_pdf_obj_end(TIFF *output);

    /** @brief Write a string object, escaping as needed. */
    tsize_t t2p_write_pdf_string(const char *pdfstr, TIFF *output);

    /** @brief Write the value of a stream length object. */
    tsize_t t2p_write_pdf_stream_length(tsize_t len, TIFF *output);

    /** @brief Set the document date from the input, or the current time. */
    void t2p_pdf_tifftime(T2P *t2p, TIFF *input);

    /** @brief Write the cross-reference table. */
    tsize_t t2p_write_pdf_xreftable(T2P *t2p, TIFF *output);

    /** @brief Write the trailer. */
    tsize_t t2p_write_pdf_trailer(T2P *t2p, TIFF *output);

    /** @brief Compute the media box and image placement of a page. */
    void t2p_compose_pdf_page(T2P *);

    /** @brief Set the matrix of an image box for a TIFF orientation. */
    void t2p_compose_pdf_page_orient(T2P_BOX *boxp, uint16_t orientation);

    /** @brief As t2p_compose_pdf_page_orient(), for a transposed tile box. */
    void t2p_compose_pdf_page_orient_flip(T2P_BOX *boxp, uint16_t orientation);

    /** @brief Write the dictionary of an image XObject. */
    tsize_t t2p_write_pdf_xobject_stream_dict(ttile_t, T2P *, TIFF *);

    /** @brief Write the palette of an indexed color space. */
    tsize_t t2p_write_pdf_xobject_palettecs_stream(T2P *, TIFF *);

    /** @brief Write the references to the transfer functions. */
    tsize_t t2p_write_pdf_transfer(T2P *, TIFF *);

    /** @brief Write the dictionary of a transfer function. */
    tsize_t t2p_write_pdf_transfer_dict(T2P *, TIFF *, uint16_t);

    /** @brief Write the samples of a transfer function. */
    tsize_t t2p_write_pdf_transfer_stream(T2P *, TIFF *, uint16_t);

    /** @brief Write the dictionary of an ICC profile stream. */
    tsize_t t2p_write_pdf_xobject_icccs_dict(T2P *, TIFF *);

    /** @brief Write the ICC profile data. */
    tsize_t t2p_write_pdf_xobject_icccs_stream(T2P *, TIFF *);

    /** @brief Convert to uint32_t, reporting a value out of range. */
    uint32_t t2p_cast_ssize_to_uint32(tmsize_t val, const char *module);

    /** @brief Make the output handle discard what is written to it. */
    void t2p_disable(TIFF *tif);

    /** @brief Make the output handle write to the output file again. */
    void t2p_enable(TIFF *tif);

    /** @brief Write through the output handle's write procedure. */
    tmsize_t t2pWriteFile(TIFF *tif, const void *data, tmsize_t size);

    /** @brief Seek through the output handle's seek procedure. */
    uint64_t t2pSeekFile(TIFF *tif, toff_t offset, int whence);

    /** @brief Read procedure of the output handle; always fails. */
    tmsize_t t2p_readproc(thandle_t handle, tdata_t data, tmsize_t size);

    /** @brief Write procedure of the output handle. */
    tmsize_t t2p_writeproc(thandle_t handle, tdata_t data, tmsize_t size);

    /** @brief Seek procedure of the output handle. */
    uint64_t t2p_seekproc(thandle_t handle, uint64_t offset, int whence);

    /** @brief Close procedure of the output handle; does nothing. */
    int t2p_closeproc(thandle_t handle);

    /** @brief Size procedure of the output handle; always fails. */
    uint64_t t2p_sizeproc(thandle_t handle);

    /** @brief Map procedure of the output handle; always fails. */
    int t2p_mapproc(thandle_t handle, void **data, toff_t *offset);

    /** @brief Unmap procedure of the output handle; does nothing. */
    void t2p_unmapproc(thandle_t handle, void *data, toff_t offset);

    /** @brief Size of an RGB buffer of this many samples. */
    tsize_t t2p_sample_count_to_rgb_size(uint32_t samplecount,
                                         const char *where);

    /** @brief Check that a buffer holds this many samples. */
    int t2p_check_sample_byte_count(uint32_t samplecount,
                                    uint32_t bytes_per_sample,
                                    const char *where);

    /** @brief Get the entry count and size of the transfer functions. */
    int t2p_transfer_function_sizes(T2P *t2p, uint32_t *entry_count,
                                    tmsize_t *stream_size);

#ifdef JPEG_SUPPORT
    /** @brief JPEG start-of-image marker. */
    extern const unsigned char t2p_jpeg_soi_marker[2];

    /** @brief JPEG end-of-image marker. */
    extern const unsigned char t2p_jpeg_eoi_marker[2];

    /** @brief Adobe APP14 marker segment, for no color transform. */
    extern const unsigned char t2p_jpeg_app14_marker[16];

    /** @brief Test whether JPEG data has a marker segment before its scan. */
    int t2p_jpeg_data_has_marker(const unsigned char *data, tsize_t len,
                                 unsigned char marker);

    /** @brief Get the frame size of JPEG data from its SOF segment. */
    int t2p_jpeg_frame_size(const unsigned char *data, tsize_t len,
                            uint32_t *width, uint32_t *length,
                            uint64_t *needed);

    /** @brief Test whether JPEG data defines no other tables than another. */
    int t2p_jpeg_same_tables(const unsigned char *data, tsize_t len,
                             const unsigned char *first, tsize_t firstlen,
                             unsigned char marker);
#endif

#ifdef __cplusplus
}
#endif

/* Suppress MSVC warning about constant conditional expression in do-while(0)
 * macros */
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127) /* conditional expression is constant */
#endif

#define check_snprintf_ret(t2p, rv, buf)                                       \
    do                                                                         \
    {                                                                          \
        if ((rv) < 0)                                                          \
            (rv) = 0;                                                          \
        else if ((rv) >= (int)sizeof(buf))                                     \
            (rv) = sizeof(buf) - 1;                                            \
        else                                                                   \
            break;                                                             \
        if ((t2p) != NULL)                                                     \
            (t2p)->t2p_error = T2P_ERR_ERROR;                                  \
    } while (0)

/* Avoid Coverity issues: Don't add negative error return values to counter of
 * written bytes. */
#define add_t2pWriteFile_check(tiff, data, size, modulename, addwrittento)     \
    do                                                                         \
    {                                                                          \
        tmsize_t retwritevalue = t2pWriteFile(tiff, data, size);               \
        if (retwritevalue < 0)                                                 \
        {                                                                      \
            TIFFError(TIFF2PDF_MODULE, "%s", modulename);                      \
            t2p->t2p_error = T2P_ERR_ERROR;                                    \
        }                                                                      \
        else                                                                   \
        {                                                                      \
            (addwrittento) += retwritevalue;                                   \
        }                                                                      \
    } while (0)

/* A second macro(with suffix "_2") is necessary because in some subroutines
 * the parameter "t2p" is not available. */
#define add_t2pWriteFile_check_2(tiff, data, size, modulename, addwrittento)   \
    do                                                                         \
    {                                                                          \
        tmsize_t retwritevalue = t2pWriteFile(tiff, data, size);               \
        if (retwritevalue < 0)                                                 \
        {                                                                      \
            TIFFError(TIFF2PDF_MODULE, "%s", modulename);                      \
        }                                                                      \
        else                                                                   \
        {                                                                      \
            (addwrittento) += retwritevalue;                                   \
        }                                                                      \
    } while (0)

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#endif /* TIFF2PDF_H */
