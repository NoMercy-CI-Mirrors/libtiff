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

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#ifdef HAVE_FCNTL_H
#include <fcntl.h>
#endif

#ifdef HAVE_IO_H
#include <io.h>
#endif

#include "tiff_tools.h"
#include "tiffio.h"
#include "tiffiop.h"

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

/* This is a helper function. */
static uint32_t _TIFFCastSSizeToUInt32(tmsize_t val, const char *module)
{
    if (val < 0)
    {
        TIFFError(module, "Unsigned integer underflow (negative)");
        return 0;
    }
    /* sizeof(tmsize_t) is determined by SIZEOF_SIZE_T */
#ifdef SIZEOF_SIZE_T
#if SIZEOF_SIZE_T > 4
    if (val > UINT32_MAX)
    {
        TIFFError(module, "Integer overflow");
        return 0;
    }
#endif
#else
#pragma message(                                                               \
    "---- Error: SIZEOF_SIZE_T not defined. Generate a compile error. ----")
    SIZEOF_SIZE_T
#endif
    return (uint32_t)val;
}

/* These functions are called by main. */

static void usage_info(int);
static int tiff2pdf_match_paper_size(float *, float *, char *);

/* These functions are used to generate a PDF from a TIFF. */

#ifdef __cplusplus
extern "C"
{
#endif

    static T2P *t2p_init(void);
    static void t2p_validate(T2P *);
    static tsize_t t2p_write_pdf(T2P *, TIFF *, TIFF *);
    static void t2p_free(T2P *);

#ifdef __cplusplus
}
#endif

static void t2p_read_tiff_init(T2P *, TIFF *);
static int t2p_cmp_t2p_page(const void *, const void *);
static void t2p_read_tiff_data(T2P *, TIFF *);
static void t2p_read_tiff_size(T2P *, TIFF *);
static void t2p_read_tiff_size_tile(T2P *, TIFF *, ttile_t);
static int t2p_tile_is_right_edge(T2P_TILES, ttile_t);
static int t2p_tile_is_bottom_edge(T2P_TILES, ttile_t);
static tsize_t t2p_readwrite_pdf_image(T2P *, TIFF *, TIFF *);
static tsize_t t2p_readwrite_pdf_image_tile(T2P *, TIFF *, TIFF *, ttile_t);
static int t2p_read_rgba_file_order(T2P *, TIFF *, uint32_t *, uint32_t,
                                    uint32_t, uint32_t, uint32_t);
static unsigned char *t2p_read_tile_ycbcr_to_rgb(T2P *, TIFF *, ttile_t);
#ifdef JPEG_SUPPORT
static int t2p_process_jpeg_strip(unsigned char *, tsize_t *, unsigned char *,
                                  tsize_t, tsize_t *, tstrip_t, tstrip_t,
                                  uint32_t);
static int t2p_jpeg_subsampling_ok(uint16_t, uint16_t);
static int t2p_ycbcr_raw_reencodable(T2P *, TIFF *);
static int t2p_jpeg_frame_size(const unsigned char *, tsize_t, uint32_t *,
                               uint32_t *, uint64_t *);
static int t2p_read_jpeg_tile_frame(TIFF *, ttile_t, unsigned char **,
                                    tmsize_t *, uint32_t *, uint32_t *,
                                    tmsize_t);
static void t2p_read_jpeg_padded_tiles(T2P *, TIFF *);
static int t2p_jpeg_strips_share_tables(TIFF *, tstrip_t *, tmsize_t);
#endif
static int t2p_tile_collapse_left(tdata_t, tsize_t, uint32_t, uint32_t,
                                  uint32_t);
static void t2p_write_advance_directory(T2P *, TIFF *);
static tsize_t t2p_sample_planar_separate_to_contig(T2P *, unsigned char *,
                                                    unsigned char *, tsize_t);
static tsize_t t2p_sample_realize_palette(T2P *, unsigned char *);
static tsize_t t2p_sample_abgr_to_rgb(tdata_t, uint32_t);
static tsize_t t2p_sample_rgba_to_rgb(tdata_t, uint32_t);
static tsize_t t2p_sample_rgbaa_to_rgb(tdata_t, uint32_t);
static tsize_t t2p_sample_lab_signed_to_unsigned(tdata_t, uint32_t);
static tsize_t t2p_write_pdf_header(T2P *, TIFF *);
static tsize_t t2p_write_pdf_obj_start(uint32_t, TIFF *);
static tsize_t t2p_write_pdf_obj_end(TIFF *);
static tsize_t t2p_write_pdf_string(const char *, TIFF *);
static tsize_t t2p_write_pdf_stream(tdata_t, tsize_t, TIFF *);
static tsize_t t2p_write_pdf_stream_start(TIFF *);
static tsize_t t2p_write_pdf_stream_end(TIFF *);
static tsize_t t2p_write_pdf_stream_dict(tsize_t, uint32_t, TIFF *);
static tsize_t t2p_write_pdf_stream_dict_start(TIFF *);
static tsize_t t2p_write_pdf_stream_dict_end(TIFF *);
static tsize_t t2p_write_pdf_stream_length(tsize_t, TIFF *);
static tsize_t t2p_write_pdf_catalog(T2P *, TIFF *);
static tsize_t t2p_write_pdf_info(T2P *, TIFF *, TIFF *);
static void t2p_pdf_currenttime(T2P *);
static void t2p_pdf_tifftime(T2P *, TIFF *);
static tsize_t t2p_write_pdf_pages(T2P *, TIFF *);
static tsize_t t2p_write_pdf_page(uint32_t, T2P *, TIFF *);
static void t2p_compose_pdf_page(T2P *);
static void t2p_compose_pdf_page_orient(T2P_BOX *, uint16_t);
static void t2p_compose_pdf_page_orient_flip(T2P_BOX *, uint16_t);
tsize_t t2p_write_pdf_page_content(T2P *, TIFF *);
static tsize_t t2p_write_pdf_page_content_stream(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_stream_dict(ttile_t, T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_cs(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_palettecs_stream(T2P *, TIFF *);
static tsize_t t2p_write_pdf_transfer(T2P *, TIFF *);
static tsize_t t2p_write_pdf_transfer_dict(T2P *, TIFF *, uint16_t);
static tsize_t t2p_write_pdf_transfer_stream(T2P *, TIFF *, uint16_t);
static tsize_t t2p_write_pdf_xobject_calcs(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_icccs(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_icccs_dict(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_icccs_stream(T2P *, TIFF *);
tsize_t t2p_write_pdf_xobject_cs_stream(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_decode(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xobject_stream_filter(ttile_t, T2P *, TIFF *);
static tsize_t t2p_write_pdf_xreftable(T2P *, TIFF *);
static tsize_t t2p_write_pdf_trailer(T2P *, TIFF *);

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

static void t2p_disable(TIFF *tif)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, TIFFClientdata(tif));
    t2p->outputdisable = 1;
}

static void t2p_enable(TIFF *tif)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, TIFFClientdata(tif));
    t2p->outputdisable = 0;
}

/*
 * Procs for TIFFClientOpen
 */

static tmsize_t t2pWriteFile(TIFF *tif, const void *data, tmsize_t size)
{
    thandle_t client = TIFFClientdata(tif);
    TIFFReadWriteProc proc = TIFFGetWriteProc(tif);
    if (proc)
    {
        /* TIFFReadWriteProc is shared with reading, so its buffer is not
         * const; t2p_writeproc() does not change the data. */
        return proc(client, TIFF_CONST_CAST(void *, data), size);
    }
    return -1;
}

static uint64_t t2pSeekFile(TIFF *tif, toff_t offset, int whence)
{
    thandle_t client = TIFFClientdata(tif);
    TIFFSeekProc proc = TIFFGetSeekProc(tif);
    if (proc)
    {
        return proc(client, offset, whence);
    }
    return (uint64_t)-1;
}

static tmsize_t t2p_readproc(thandle_t handle, tdata_t data, tmsize_t size)
{
    (void)handle, (void)data, (void)size;
    return -1;
}

static tmsize_t t2p_writeproc(thandle_t handle, tdata_t data, tmsize_t size)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, handle);
    if (t2p->outputdisable <= 0 && t2p->outputfile)
    {
        tsize_t written =
            (tsize_t)fwrite(data, 1, (size_t)size, t2p->outputfile);
        t2p->outputwritten += written;
        return written;
    }
    return size;
}

static uint64_t t2p_seekproc(thandle_t handle, uint64_t offset, int whence)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, handle);
    if (t2p->outputdisable <= 0 && t2p->outputfile != stdout && t2p->outputfile)
    {
        return (uint64_t)_TIFF_fseek_f(t2p->outputfile, (_TIFF_off_t)offset,
                                       whence);
    }
    return offset;
}

static int t2p_closeproc(thandle_t handle)
{
    /* main() owns the stream and checks the result of closing it. */
    (void)handle;
    return 0;
}

static uint64_t t2p_sizeproc(thandle_t handle)
{
    (void)handle;
    return (uint64_t)-1;
}

static int t2p_mapproc(thandle_t handle, void **data, toff_t *offset)
{
    (void)handle, (void)data, (void)offset;
    return -1;
}

static void t2p_unmapproc(thandle_t handle, void *data, toff_t offset)
{
    (void)handle, (void)data, (void)offset;
}

#ifdef JPEG_SUPPORT
static uint64_t checkAdd64(uint64_t summand1, uint64_t summand2, T2P *t2p)
{
    uint64_t bytes =
        _TIFFAdd64(NULL, summand1, summand2, "tiff2pdf size computation");

    if (bytes == 0 && (summand1 != 0 || summand2 != 0))
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    return bytes;
}
#endif /* JPEG_SUPPORT */

static uint64_t checkMultiply64(uint64_t first, uint64_t second, T2P *t2p)
{
    uint64_t bytes =
        _TIFFMultiply64(NULL, first, second, "tiff2pdf size computation");

    if (bytes == 0 && first != 0 && second != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    return bytes;
}

static tsize_t t2p_sample_count_to_rgb_size(uint32_t samplecount,
                                            const char *where)
{
    uint64_t size64 = _TIFFMultiply64(NULL, samplecount, 3U, where);
    tmsize_t size;

    if (size64 == 0 && samplecount != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    size = _TIFFCastUInt64ToSSize(NULL, size64, where);
    if (size == 0 && size64 != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    return size;
}

static int t2p_check_sample_byte_count(uint32_t samplecount,
                                       uint32_t bytes_per_sample,
                                       const char *where)
{
    uint64_t size64 =
        _TIFFMultiply64(NULL, samplecount, bytes_per_sample, where);
    tmsize_t size;

    if (size64 == 0 && samplecount != 0 && bytes_per_sample != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    size = _TIFFCastUInt64ToSSize(NULL, size64, where);
    if (size == 0 && size64 != 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        return 0;
    }
    return 1;
}

static int t2p_transfer_function_sizes(T2P *t2p, uint32_t *entry_count,
                                       tmsize_t *stream_size)
{
    uint16_t bps = t2p->tiff_bitspersample;
    uint64_t entry_count64;
    uint64_t stream_size64;

    if (bps >= 32)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow computing transfer function size");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 0;
    }
    entry_count64 = 1ULL << bps;
    stream_size64 = 1ULL << (bps + 1);
    *entry_count =
        _TIFFCastUInt64ToUInt32(NULL, entry_count64, "transfer function size");
    *stream_size =
        _TIFFCastUInt64ToSSize(NULL, stream_size64, "transfer function size");
    if (*entry_count == 0 || *stream_size == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow computing transfer function size");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 0;
    }
    return 1;
}

/*

  This is the main function.

  The program converts one TIFF file to one PDF file, including multiple page
  TIFF files, tiled TIFF files, black and white. grayscale, and color TIFF
  files that contain data of TIFF photometric interpretations of bilevel,
  grayscale, RGB, YCbCr, CMYK separation, and ICC L*a*b* as supported by
  libtiff and PDF.

  If you have multiple TIFF files to convert into one PDF file then use tiffcp
  or other program to concatenate the files into a multiple page TIFF file.
  If the input TIFF file is of huge dimensions (greater than 10000 pixels height
  or width) convert the input image to a tiled TIFF if it is not already.

  The standard output is standard output.  Set the output file name with the
  "-o output.pdf" option.

  All black and white files are compressed into a single strip CCITT G4 Fax
  compressed PDF, unless tiled, where tiled black and white images are
  compressed into tiled CCITT G4 Fax compressed PDF, libtiff CCITT support
  is assumed.

  Color and grayscale data can be compressed using either JPEG compression,
  ITU-T T.81, or Zip/Deflate LZ77 compression, per PNG 1.2 and RFC 1951.  Set
  the compression type using the -j or -z options.  JPEG compression support
  requires that libtiff be configured with JPEG support, and Zip/Deflate
  compression support requires that libtiff is configured with Zip support,
  in tiffconf.h.  Use only one or the other of -j and -z.  The -q option
  sets the image compression quality, that is 1-100 with libjpeg JPEG
  compression and one of 1, 10, 11, 12, 13, 14, or 15 for PNG group compression
  predictor methods, add 100, 200, ..., 900 to set zlib compression quality 1-9.
  PNG Group differencing predictor methods are not currently implemented.

  If the input TIFF contains single strip CCITT G4 Fax compressed information,
  then that is written to the PDF file without transcoding, unless the options
  of no compression and no passthrough are set, -d and -n.

  If the input TIFF contains JPEG or single strip Zip/Deflate compressed
  information, and they are configured, then that is written to the PDF file
  without transcoding, unless the options of no compression and no passthrough
  are set.

  The default page size upon which the TIFF image is placed is determined by
  the resolution and extent of the image data.  Default values for the TIFF
  image resolution can be set using the -x and -y options.  The page size can
  be set using the -p option for paper size, or -w and -l for paper width and
  length, then each page of the TIFF image is centered on its page.  The
  distance unit for default resolution and page width and length can be set
  by the -u option, the default unit is inch.

  Various items of the output document information can be set with the -e, -c,
  -a, -t, -s, and -k tags.  Setting the argument of the option to "" for these
  tags causes the relevant document information field to be not written.  Some
  of the document information values otherwise get their information from the
  input TIFF image, the software, author, document name, and image description.

  The output PDF file conforms to the PDF 1.1 specification or PDF 1.2 if using
  Zip/Deflate compression.

  The Portable Document Format (PDF) specification is copyrighted by Adobe
  Systems, Incorporated.  Todos derechos reservados.

  Here is a listing of the usage example and the options to the tiff2pdf
  program that is part of the libtiff distribution.  Options followed by
  a colon have a required argument.

    usage:  tiff2pdf [options] input.tif

    options:
    -o: output to file name

#ifdef JPEG_SUPPORT
    -j: compress with JPEG (requires libjpeg configured with libtiff)
#endif
#ifdef ZIP_SUPPORT
printf	(-z: compress with Zip/Deflate (requires zlib configured with libtiff));
#endif
    -q: compression quality
    -n: no compressed data passthrough
    -d: do not compress (decompress) - except monochrome to CCITT Group 4
    -i: invert colors
    -u: set distance unit, 'i' for inch, 'm' for centimeter
    -x: set x resolution default
    -y: set y resolution default
    -w: width in units
    -l: length in units
    -r: 'd' for resolution default, 'o' for resolution override
    -p: paper size, eg "letter", "legal", "a4"
    -F: make the tiff fill the PDF page
    -f: set pdf "fit window" user preference
    -b:	set PDF "Interpolate" user preference
    -e: date, overrides image or current date/time default, YYYYMMDDHHMMSS
    -c: creator, overrides image software default
    -a: author, overrides image artist default
    -t: title, overrides image document name default
    -s: subject, overrides image image description default
    -k: keywords

    -h: usage

    examples:

        tiff2pdf -o output.pdf input.tiff

    The above example would generate the file output.pdf from input.tiff.

        tiff2pdf input.tiff

    The above example would generate PDF output from input.tiff and write it
    to standard output.

        tiff2pdf -j -p letter -o output.pdf input.tiff

    The above example would generate the file output.pdf from input.tiff,
    putting the image pages on a letter sized page, compressing the output
    with JPEG.

        Please report bugs through:

        http://bugzilla.remotesensing.org/buglist.cgi?product=libtiff

    See also libtiff.3t, tiffcp.
  */

int main(int argc, char **argv)
{
#if !HAVE_DECL_OPTARG
    extern char *optarg;
    extern int optind;
#endif
    const char *outfilename = NULL;
    T2P *t2p = NULL;
    TIFF *input = NULL, *output = NULL;
    int c, ret = EXIT_SUCCESS;

    t2p = t2p_init();

    if (t2p == NULL)
    {
        TIFFError(TIFF2PDF_MODULE, "Can't initialize context");
        goto fail;
    }

    while ((c = getopt(argc, argv,
                       "m:o:q:u:x:y:w:l:r:p:e:c:a:t:s:k:jzndifbhF")) != -1)
    {
        switch (c)
        {
            case 'm':
                if (!TIFFToolsParseMemoryLimitMiB(optarg,
                                                  &t2p->tiff_maxdatasize))
                {
                    usage_info(EXIT_FAILURE);
                }
                break;
            case 'o':
                outfilename = optarg;
                break;
#ifdef JPEG_SUPPORT
            case 'j':
                t2p->pdf_defaultcompression = T2P_COMPRESS_JPEG;
                break;
#endif
#ifndef JPEG_SUPPORT
            case 'j':
                TIFFWarning(TIFF2PDF_MODULE,
                            "JPEG support in libtiff required for JPEG "
                            "compression, ignoring option");
                break;
#endif
#ifdef ZIP_SUPPORT
            case 'z':
                t2p->pdf_defaultcompression = (t2p_compress_t)T2P_COMPRESS_ZIP;
                break;
#endif
#ifndef ZIP_SUPPORT
            case 'z':
                TIFFWarning(TIFF2PDF_MODULE,
                            "Zip support in libtiff required for Zip "
                            "compression, ignoring option");
                break;
#endif
            case 'q':
                if (!TIFFToolsParseUInt16(optarg, NULL, 0, UINT16_MAX,
                                          &t2p->pdf_defaultcompressionquality))
                {
                    usage_info(EXIT_FAILURE);
                    goto fail;
                }
                break;
            case 'n':
                t2p->pdf_nopassthrough = 1;
                break;
            case 'd':
                t2p->pdf_defaultcompression = T2P_COMPRESS_NONE;
                break;
            case 'u':
                if (optarg[0] == 'm')
                {
                    t2p->pdf_centimeters = 1;
                }
                break;
            case 'x':
            case 'y':
            case 'w':
            case 'l':
            {
                float value;
                if (!TIFFToolsParseFloat(optarg, NULL, -FLT_MAX, FLT_MAX,
                                         &value))
                {
                    usage_info(EXIT_FAILURE);
                    goto fail;
                }
                const float unit = t2p->pdf_centimeters ? 2.54f : 1.0f;
                if (c == 'x')
                {
                    t2p->pdf_defaultxres = value / unit;
                }
                else if (c == 'y')
                {
                    t2p->pdf_defaultyres = value / unit;
                }
                else if (c == 'w')
                {
                    t2p->pdf_overridepagesize = 1;
                    t2p->pdf_defaultpagewidth = (value * PS_UNIT_SIZE) / unit;
                }
                else
                {
                    t2p->pdf_overridepagesize = 1;
                    t2p->pdf_defaultpagelength = (value * PS_UNIT_SIZE) / unit;
                }
                break;
            }
            case 'r':
                if (optarg[0] == 'o')
                {
                    t2p->pdf_overrideres = 1;
                }
                break;
            case 'p':
                if (tiff2pdf_match_paper_size(&(t2p->pdf_defaultpagewidth),
                                              &(t2p->pdf_defaultpagelength),
                                              optarg))
                {
                    t2p->pdf_overridepagesize = 1;
                }
                else
                {
                    TIFFError(TIFF2PDF_MODULE, "Unknown paper size %s", optarg);
                    goto fail;
                }
                break;
            case 'i':
                t2p->pdf_colorspace_invert = 1;
                break;
            case 'F':
                t2p->pdf_image_fillpage = 1;
                break;
            case 'f':
                t2p->pdf_fitwindow = 1;
                break;
            case 'e':
                if (strlen(optarg) == 0)
                {
                    t2p->pdf_datetime[0] = '\0';
                }
                else
                {
                    t2p->pdf_datetime[0] = 'D';
                    t2p->pdf_datetime[1] = ':';
                    strncpy(t2p->pdf_datetime + 2, optarg,
                            sizeof(t2p->pdf_datetime) - 3);
                    t2p->pdf_datetime[sizeof(t2p->pdf_datetime) - 1] = '\0';
                }
                break;
            case 'c':
                strncpy(t2p->pdf_creator, optarg, sizeof(t2p->pdf_creator) - 1);
                t2p->pdf_creator[sizeof(t2p->pdf_creator) - 1] = '\0';
                t2p->pdf_creator_set = 1;
                break;
            case 'a':
                strncpy(t2p->pdf_author, optarg, sizeof(t2p->pdf_author) - 1);
                t2p->pdf_author[sizeof(t2p->pdf_author) - 1] = '\0';
                t2p->pdf_author_set = 1;
                break;
            case 't':
                strncpy(t2p->pdf_title, optarg, sizeof(t2p->pdf_title) - 1);
                t2p->pdf_title[sizeof(t2p->pdf_title) - 1] = '\0';
                t2p->pdf_title_set = 1;
                break;
            case 's':
                strncpy(t2p->pdf_subject, optarg, sizeof(t2p->pdf_subject) - 1);
                t2p->pdf_subject[sizeof(t2p->pdf_subject) - 1] = '\0';
                t2p->pdf_subject_set = 1;
                break;
            case 'k':
                strncpy(t2p->pdf_keywords, optarg,
                        sizeof(t2p->pdf_keywords) - 1);
                t2p->pdf_keywords[sizeof(t2p->pdf_keywords) - 1] = '\0';
                t2p->pdf_keywords_set = 1;
                break;
            case 'b':
                t2p->pdf_image_interpolate = 1;
                break;
            case 'h':
                usage_info(EXIT_SUCCESS);
                goto success;
            case '?':
                usage_info(EXIT_FAILURE);
                goto fail;
            default:
                break;
        }
    }

    /*
     * Input
     */
    if (argc > optind)
    {
        input = TIFFOpen(argv[optind++], "r");
        if (input == NULL)
        {
            TIFFError(TIFF2PDF_MODULE, "Can't open input file %s for reading",
                      argv[optind - 1]);
            goto fail;
        }
    }
    else
    {
        TIFFError(TIFF2PDF_MODULE, "No input file specified");
        usage_info(EXIT_FAILURE);
        goto fail;
    }

    if (argc > optind)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for multiple input files");
        usage_info(EXIT_FAILURE);
        goto fail;
    }

    /*
     * Output
     */
    t2p->outputdisable = 1;
    if (outfilename)
    {
        t2p->outputfile = fopen(outfilename, "wb");
        if (t2p->outputfile == NULL)
        {
            TIFFError(TIFF2PDF_MODULE, "Can't open output file %s for writing",
                      outfilename);
            goto fail;
        }
    }
    else
    {
        outfilename = "-";
        t2p->outputfile = stdout;
    }

    output = TIFFClientOpen(outfilename, "w", (thandle_t)t2p, t2p_readproc,
                            t2p_writeproc, t2p_seekproc, t2p_closeproc,
                            t2p_sizeproc, t2p_mapproc, t2p_unmapproc);
    t2p->outputdisable = 0;
    t2p->output = output;
    t2p->outputname = outfilename;
    if (output == NULL)
    {
        TIFFError(TIFF2PDF_MODULE, "Can't initialize output descriptor");
        goto fail;
    }

    /*
     * Validate
     */
    t2p_validate(t2p);
    t2pSeekFile(output, (toff_t)0, SEEK_SET);

    /*
     * Write
     */
    t2p_write_pdf(t2p, input, output);
    output = t2p->output;
    if (t2p->t2p_error != 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "An error occurred creating output PDF file");
        goto fail;
    }
    /* A write before fclose() may already have failed. */
    if (fflush(t2p->outputfile) != 0 || ferror(t2p->outputfile))
    {
        TIFFError(TIFF2PDF_MODULE, "Error writing output PDF file %s",
                  outfilename);
        goto fail;
    }

    goto success;
fail:
    ret = EXIT_FAILURE;
success:
    if (input != NULL)
    {
        TIFFClose(input);
    }
    if (output != NULL)
    {
        TIFFClose(output);
    }
    if (t2p != NULL)
    {
        if (t2p->outputfile != NULL && fclose(t2p->outputfile) != 0 &&
            ret == EXIT_SUCCESS)
        {
            TIFFError(TIFF2PDF_MODULE, "Error closing output PDF file %s",
                      outfilename);
            ret = EXIT_FAILURE;
        }
        t2p_free(t2p);
    }
    return ret;
}

static void usage_info(int code)
{
    static const char lines[] =
        "Convert a TIFF image to a PDF document\n\n"
        "usage:  tiff2pdf [options] input.tiff\n"
        "where options are:\n"
        " -o: output to file name\n"
#ifdef JPEG_SUPPORT
        " -j: compress with JPEG\n"
#endif
#ifdef ZIP_SUPPORT
        " -z: compress with Zip/Deflate\n"
#endif
#if defined(JPEG_SUPPORT) || defined(ZIP_SUPPORT)
        " -q: compression quality\n"
        " -n: no compressed data passthrough\n"
        " -d: do not compress (decompress) - except monochrome to CCITT Group "
        "4\n"
#endif
        " -i: invert colors\n"
        " -u: set distance unit, 'i' for inch, 'm' for centimeter\n"
        " -x: set x resolution default in dots per unit\n"
        " -y: set y resolution default in dots per unit\n"
        " -w: width in units\n"
        " -l: length in units\n"
        " -r: 'd' for resolution default, 'o' for resolution override\n"
        " -p: paper size, eg \"letter\", \"legal\", \"A4\"\n"
        " -F: make the tiff fill the PDF page\n"
        " -f: set PDF \"Fit Window\" user preference\n"
        " -e: date, overrides image or current date/time default, "
        "YYYYMMDDHHMMSS\n"
        " -c: sets document creator, overrides image software default\n"
        " -a: sets document author, overrides image artist default\n"
        " -t: sets document title, overrides image document name default\n"
        " -s: sets document subject, overrides image image description "
        "default\n"
        " -k: sets document keywords\n"
        " -b: set PDF \"Interpolate\" user preference\n"
        " -m: set memory allocation limit (in MiB). set to 0 to disable limit\n"
        " -h: usage\n";
    FILE *out = (code == EXIT_SUCCESS) ? stdout : stderr;

    fprintf(out, "%s\n\n", TIFFGetVersion());
    fprintf(out, "%s", lines);
}

static int tiff2pdf_match_paper_size(float *width, float *length,
                                     char *papersize)
{

    size_t i, len;
    const char *sizes[] = {
        "LETTER", "A4",      "LEGAL",   "EXECUTIVE", "LETTER",    "LEGAL",
        "LEDGER", "TABLOID", "A",       "B",         "C",         "D",
        "E",      "F",       "G",       "H",         "J",         "K",
        "A10",    "A9",      "A8",      "A7",        "A6",        "A5",
        "A4",     "A3",      "A2",      "A1",        "A0",        "2A0",
        "4A0",    "2A",      "4A",      "B10",       "B9",        "B8",
        "B7",     "B6",      "B5",      "B4",        "B3",        "B2",
        "B1",     "B0",      "JISB10",  "JISB9",     "JISB8",     "JISB7",
        "JISB6",  "JISB5",   "JISB4",   "JISB3",     "JISB2",     "JISB1",
        "JISB0",  "C10",     "C9",      "C8",        "C7",        "C6",
        "C5",     "C4",      "C3",      "C2",        "C1",        "C0",
        "RA2",    "RA1",     "RA0",     "SRA4",      "SRA3",      "SRA2",
        "SRA1",   "SRA0",    "A3EXTRA", "A4EXTRA",   "STATEMENT", "FOLIO",
        "QUARTO", NULL};
    const int widths[] = {
        612,  595,  612,  522,  612,  612,  792,  792,  612,  792, 1224, 1584,
        2448, 2016, 792,  2016, 2448, 2880, 74,   105,  147,  210, 298,  420,
        595,  842,  1191, 1684, 2384, 3370, 4768, 3370, 4768, 88,  125,  176,
        249,  354,  499,  709,  1001, 1417, 2004, 2835, 91,   128, 181,  258,
        363,  516,  729,  1032, 1460, 2064, 2920, 79,   113,  162, 230,  323,
        459,  649,  918,  1298, 1298, 2599, 1219, 1729, 2438, 638, 907,  1276,
        1814, 2551, 914,  667,  396,  612,  609,  0};
    const int lengths[] = {
        792,  842,  1008, 756,  792,  1008,  1224,  1224,  792,  1224,
        1584, 2448, 3168, 2880, 6480, 10296, 12672, 10296, 105,  147,
        210,  298,  420,  595,  842,  1191,  1684,  2384,  3370, 4768,
        6741, 4768, 6741, 125,  176,  249,   354,   499,   709,  1001,
        1417, 2004, 2835, 4008, 128,  181,   258,   363,   516,  729,
        1032, 1460, 2064, 2920, 4127, 113,   162,   230,   323,  459,
        649,  918,  1298, 1837, 1837, 3677,  1729,  2438,  3458, 907,
        1276, 1814, 2551, 3628, 1262, 914,   612,   936,   780,  0};

    len = strlen(papersize);
    for (i = 0; i < len; i++)
    {
        papersize[i] = (char)toupper((int)papersize[i]);
    }
    for (i = 0; sizes[i] != NULL; i++)
    {
        if (strcmp((const char *)papersize, sizes[i]) == 0)
        {
            *width = (float)widths[i];
            *length = (float)lengths[i];
            return (1);
        }
    }

    return (0);
}

/*
 * This function allocates and initializes a T2P context struct pointer.
 */

static T2P *t2p_init(void)
{
    T2P *t2p = (T2P *)_TIFFmalloc(sizeof(T2P));
    if (t2p == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for t2p_init",
                  sizeof(T2P));
        return ((T2P *)NULL);
    }
    _TIFFmemset(t2p, 0x00, sizeof(T2P));
    t2p->pdf_majorversion = 1;
    t2p->pdf_minorversion = 1;
    t2p->pdf_defaultxres = 300.0f;
    t2p->pdf_defaultyres = 300.0f;
    t2p->pdf_defaultpagewidth = 612.0f;
    t2p->pdf_defaultpagelength = 792.0f;
    t2p->pdf_xrefcount = 3; /* Catalog, Info, Pages */
    t2p->tiff_maxdatasize = DEFAULT_MAX_MALLOC;

    return (t2p);
}

/*
 * This function frees a T2P context struct pointer and any allocated data
 * fields of it.
 */

static void t2p_free(T2P *t2p)
{
    unsigned int i = 0;

    if (t2p != NULL)
    {
        if (t2p->pdf_xrefoffsets != NULL)
        {
            _TIFFfree((tdata_t)t2p->pdf_xrefoffsets);
        }
        if (t2p->tiff_pages != NULL)
        {
            _TIFFfree((tdata_t)t2p->tiff_pages);
        }
        for (i = 0; i < t2p->tiff_pagecount; i++)
        {
            if (t2p->tiff_tiles[i].tiles_tiles != NULL)
            {
                _TIFFfree((tdata_t)t2p->tiff_tiles[i].tiles_tiles);
            }
        }
        if (t2p->tiff_tiles != NULL)
        {
            _TIFFfree((tdata_t)t2p->tiff_tiles);
        }
        if (t2p->pdf_palette != NULL)
        {
            _TIFFfree((tdata_t)t2p->pdf_palette);
        }
        _TIFFfree((tdata_t)t2p);
    }
}

/*
        This function validates the values of a T2P context struct pointer
        before calling t2p_write_pdf with it.
*/

static void t2p_validate(T2P *t2p)
{
    (void)t2p;

#ifdef JPEG_SUPPORT
    if (t2p->pdf_defaultcompression == T2P_COMPRESS_JPEG)
    {
        if (t2p->pdf_defaultcompressionquality > 100 ||
            t2p->pdf_defaultcompressionquality < 1)
        {
            t2p->pdf_defaultcompressionquality = 0;
        }
    }
#endif
#ifdef ZIP_SUPPORT
    if (t2p->pdf_defaultcompression == T2P_COMPRESS_ZIP)
    {
        uint16_t m = t2p->pdf_defaultcompressionquality % 100;
        if (t2p->pdf_defaultcompressionquality / 100 > 9 || (m > 1 && m < 10) ||
            m > 15)
        {
            t2p->pdf_defaultcompressionquality = 0;
        }
        if (t2p->pdf_defaultcompressionquality % 100 != 0)
        {
            t2p->pdf_defaultcompressionquality =
                (uint16_t)(t2p->pdf_defaultcompressionquality / 100);
            t2p->pdf_defaultcompressionquality =
                (uint16_t)(t2p->pdf_defaultcompressionquality * 100);
            TIFFError(TIFF2PDF_MODULE,
                      "PNG Group predictor differencing not implemented, "
                      "assuming compression quality %" PRIu16,
                      t2p->pdf_defaultcompressionquality);
        }
        t2p->pdf_defaultcompressionquality %= 100;
        if (t2p->pdf_minorversion < 2)
        {
            t2p->pdf_minorversion = 2;
        }
    }
#endif
}

/*
        This function scans the input TIFF file for pages.  It attempts
        to determine which IFD's of the TIFF file contain image document
        pages.  For each, it gathers some information that has to do
        with the output of the PDF document as a whole.
*/

static void t2p_read_tiff_init(T2P *t2p, TIFF *input)
{

    tdir_t directorycount = 0;
    tdir_t i = 0;
    uint16_t pagen = 0;
    uint16_t paged = 0;
    uint16_t xuint16 = 0;
    uint16_t tiff_transferfunctioncount = 0;
    uint16_t *tiff_transferfunction[3];

    directorycount = TIFFNumberOfDirectories(input);
    if (directorycount > TIFF_DIR_MAX)
    {
        TIFFError(TIFF2PDF_MODULE, "TIFF contains too many directories, %s",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    t2p->tiff_pages = (T2P_PAGE *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_PAGE)));
    if (t2p->tiff_pages == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for tiff_pages array, %s",
                  sizeof(T2P_PAGE) * directorycount, TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    _TIFFmemset(t2p->tiff_pages, 0x00,
                TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_PAGE)));
    t2p->tiff_tiles = (T2P_TILES *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_TILES)));
    if (t2p->tiff_tiles == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for tiff_tiles array, %s",
                  sizeof(T2P_TILES) * directorycount, TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    _TIFFmemset(t2p->tiff_tiles, 0x00,
                TIFFSafeMultiply(tmsize_t, directorycount, sizeof(T2P_TILES)));
    for (i = 0; i < directorycount; i++)
    {
        uint32_t subfiletype = 0;

        if (!TIFFSetDirectory(input, i))
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't set directory %u of input file %s", i,
                      TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
        if (TIFFGetField(input, TIFFTAG_PAGENUMBER, &pagen, &paged))
        {
            if ((pagen > paged) && (paged != 0))
            {
                t2p->tiff_pages[t2p->tiff_pagecount].page_number = paged;
            }
            else
            {
                t2p->tiff_pages[t2p->tiff_pagecount].page_number = pagen;
            }
            goto ispage2;
        }
        if (TIFFGetField(input, TIFFTAG_SUBFILETYPE, &subfiletype))
        {
            if (((subfiletype & FILETYPE_PAGE) != 0) || (subfiletype == 0))
            {
                goto ispage;
            }
            else
            {
                goto isnotpage;
            }
        }
        if (TIFFGetField(input, TIFFTAG_OSUBFILETYPE, &subfiletype))
        {
            if ((subfiletype == OFILETYPE_IMAGE) ||
                (subfiletype == OFILETYPE_PAGE) || (subfiletype == 0))
            {
                goto ispage;
            }
            else
            {
                goto isnotpage;
            }
        }
    ispage:
        t2p->tiff_pages[t2p->tiff_pagecount].page_number = t2p->tiff_pagecount;
    ispage2:
        t2p->tiff_pages[t2p->tiff_pagecount].page_directory = i;
        if (TIFFIsTiled(input))
        {
            t2p->tiff_pages[t2p->tiff_pagecount].page_tilecount =
                TIFFNumberOfTiles(input);
        }
        t2p->tiff_pagecount++;
    isnotpage:
        (void)0;
    }

    qsort((void *)t2p->tiff_pages, t2p->tiff_pagecount, sizeof(T2P_PAGE),
          t2p_cmp_t2p_page);

    for (i = 0; i < t2p->tiff_pagecount; i++)
    {
        t2p->pdf_xrefcount += 5;
        TIFFSetDirectory(input, t2p->tiff_pages[i].page_directory);
        if ((TIFFGetField(input, TIFFTAG_PHOTOMETRIC, &xuint16) &&
             (xuint16 == PHOTOMETRIC_PALETTE)) ||
            TIFFGetField(input, TIFFTAG_INDEXED, &xuint16))
        {
            t2p->tiff_pages[i].page_extra++;
            t2p->pdf_xrefcount++;
        }
#ifdef ZIP_SUPPORT
        if (TIFFGetField(input, TIFFTAG_COMPRESSION, &xuint16))
        {
            if ((xuint16 == COMPRESSION_DEFLATE ||
                 xuint16 == COMPRESSION_ADOBE_DEFLATE) &&
                ((t2p->tiff_pages[i].page_tilecount != 0) ||
                 TIFFNumberOfStrips(input) == 1) &&
                (t2p->pdf_nopassthrough == 0) && t2p->pdf_minorversion < 2)
            {
                t2p->pdf_minorversion = 2;
            }
        }
#endif
        if (TIFFGetField(
                input, TIFFTAG_TRANSFERFUNCTION, &(tiff_transferfunction[0]),
                &(tiff_transferfunction[1]), &(tiff_transferfunction[2])))
        {

            if ((tiff_transferfunction[1] != (uint16_t *)NULL) &&
                (tiff_transferfunction[2] != (uint16_t *)NULL))
            {
                tiff_transferfunctioncount = 3;
            }
            else
            {
                tiff_transferfunctioncount = 1;
            }
        }
        else
        {
            tiff_transferfunctioncount = 0;
        }

        if (i > 0 &&
            tiff_transferfunctioncount != t2p->tiff_transferfunctioncount)
        {
            TIFFError(TIFF2PDF_MODULE, "Different transfer function on page %u",
                      i);
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }

        t2p->tiff_transferfunctioncount = tiff_transferfunctioncount;
        t2p->tiff_transferfunction[0] = tiff_transferfunction[0];
        t2p->tiff_transferfunction[1] = tiff_transferfunction[1];
        t2p->tiff_transferfunction[2] = tiff_transferfunction[2];
        if (tiff_transferfunctioncount == 3)
        {
            t2p->tiff_pages[i].page_extra += 4;
            t2p->pdf_xrefcount += 4;
            if (t2p->pdf_minorversion < 2)
            {
                t2p->pdf_minorversion = 2;
            }
        }
        else if (tiff_transferfunctioncount == 1)
        {
            t2p->tiff_pages[i].page_extra += 2;
            t2p->pdf_xrefcount += 2;
            if (t2p->pdf_minorversion < 2)
            {
                t2p->pdf_minorversion = 2;
            }
        }

        if (TIFFGetField(input, TIFFTAG_ICCPROFILE,
                         &(t2p->tiff_iccprofilelength),
                         &(t2p->tiff_iccprofile)) != 0)
        {
            t2p->tiff_pages[i].page_extra++;
            t2p->pdf_xrefcount++;
            if (t2p->pdf_minorversion < 3)
            {
                t2p->pdf_minorversion = 3;
            }
        }
        t2p->tiff_tiles[i].tiles_tilecount = t2p->tiff_pages[i].page_tilecount;
        if ((TIFFGetField(input, TIFFTAG_PLANARCONFIG, &xuint16) != 0) &&
            (xuint16 == PLANARCONFIG_SEPARATE))
        {
            if (!TIFFGetField(input, TIFFTAG_SAMPLESPERPIXEL, &xuint16))
            {
                TIFFError(TIFF2PDF_MODULE, "Missing SamplesPerPixel, %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if ((t2p->tiff_tiles[i].tiles_tilecount % xuint16) != 0)
            {
                TIFFError(TIFF2PDF_MODULE, "Invalid tile count, %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->tiff_tiles[i].tiles_tilecount /= xuint16;
        }
        if (t2p->tiff_tiles[i].tiles_tilecount > 0)
        {
            t2p->pdf_xrefcount += (t2p->tiff_tiles[i].tiles_tilecount - 1) * 2;
            TIFFGetField(input, TIFFTAG_TILEWIDTH,
                         &(t2p->tiff_tiles[i].tiles_tilewidth));
            if (t2p->tiff_tiles[i].tiles_tilewidth < 1)
            {
                TIFFError(TIFF2PDF_MODULE, "Invalid tile width (%u), %s",
                          t2p->tiff_tiles[i].tiles_tilewidth,
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            TIFFGetField(input, TIFFTAG_TILELENGTH,
                         &(t2p->tiff_tiles[i].tiles_tilelength));
            if (t2p->tiff_tiles[i].tiles_tilelength < 1)
            {
                TIFFError(TIFF2PDF_MODULE, "Invalid tile length (%u), %s",
                          t2p->tiff_tiles[i].tiles_tilelength,
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->tiff_tiles[i].tiles_tiles = (T2P_TILE *)_TIFFmalloc(
                TIFFSafeMultiply(tmsize_t, t2p->tiff_tiles[i].tiles_tilecount,
                                 sizeof(T2P_TILE)));
            if (t2p->tiff_tiles[i].tiles_tiles == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SIZE_FORMAT
                          " bytes of memory for t2p_read_tiff_init, %s",
                          sizeof(T2P_TILE) * t2p->tiff_tiles[i].tiles_tilecount,
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            _TIFFmemset(t2p->tiff_tiles[i].tiles_tiles, 0,
                        TIFFSafeMultiply(tmsize_t,
                                         t2p->tiff_tiles[i].tiles_tilecount,
                                         sizeof(T2P_TILE)));
        }
    }
}

/*
 * This function is used by qsort to sort a T2P_PAGE* array of page structures
 * by page number. If the page numbers are the same, we fall back to comparing
 * directory numbers to preserve the order of the input file.
 */

static int t2p_cmp_t2p_page(const void *e1, const void *e2)
{

    int d;
    d = (int32_t)(((const T2P_PAGE *)e1)->page_number) -
        (int32_t)(((const T2P_PAGE *)e2)->page_number);
    if (d == 0)
    {
        d = (int32_t)(((const T2P_PAGE *)e1)->page_directory) -
            (int32_t)(((const T2P_PAGE *)e2)->page_directory);
    }
    return d;
}

#ifdef JPEG_SUPPORT
/*
 * This function tells whether @hor and @ver are YCbCrSubsampling values
 * that the JPEG output can keep: each 1, 2 or 4, as TIFF allows, and at
 * most 10 blocks per MCU, as libjpeg allows in one interleaved scan (so
 * not 4x4).  The factors are checked before they are multiplied, so the
 * product cannot overflow.  Returns 1 if so, else 0.
 */
static int t2p_jpeg_subsampling_ok(uint16_t hor, uint16_t ver)
{
    if ((hor != 1 && hor != 2 && hor != 4) ||
        (ver != 1 && ver != 2 && ver != 4))
    {
        return 0;
    }
    return hor * ver + 2 <= 10;
}

/*
 * This function tells whether -j can re-encode the contiguous YCbCr image
 * @input from its raw samples, which libjpeg takes as they are in
 * JPEGCOLORMODE_RAW, with the same result as re-encoding its RGB
 * conversion.  That needs all of:
 *
 * - not OJPEG, which is always decoded to RGB (#1146);
 * - 8 bits and 3 samples per pixel, as libjpeg takes them;
 * - a subsampling libjpeg can encode in one interleaved scan, at most 10
 *   blocks per MCU (so not 4x4);
 * - the JFIF YCbCrCoefficients and full-range ReferenceBlackWhite, which
 *   DCTDecode assumes: other values must be applied by the RGB conversion;
 * - strips that hold whole rows of blocks, as Technical Note #2 requires,
 *   so that they can be joined.
 *
 * Partial right-edge tiles need nothing more: t2p_readwrite_pdf_image_tile()
 * crops their packed samples by whole subsampling blocks.
 *
 * The raw path keeps the chroma exactly, where the RGB conversion clips
 * colours outside the RGB gamut before libjpeg subsamples them again.
 * Returns 1 if so, else 0.
 */
static int t2p_ycbcr_raw_reencodable(T2P *t2p, TIFF *input)
{
    static const float jfif_coefficients[3] = {0.299F, 0.587F, 0.114F};
    static const float jfif_refblackwhite[6] = {0.0F,   255.0F, 128.0F,
                                                255.0F, 128.0F, 255.0F};
    uint16_t hor = 0;
    uint16_t ver = 0;
    float *coefficients = NULL;
    float *refblackwhite = NULL;
    int i;

    if (t2p->tiff_compression == COMPRESSION_OJPEG ||
        t2p->tiff_bitspersample != 8 || t2p->tiff_samplesperpixel != 3)
    {
        return 0;
    }
    TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver);
    if (!t2p_jpeg_subsampling_ok(hor, ver))
    {
        return 0;
    }
    if (!TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRCOEFFICIENTS,
                               &coefficients) ||
        !TIFFGetFieldDefaulted(input, TIFFTAG_REFERENCEBLACKWHITE,
                               &refblackwhite))
    {
        return 0;
    }
    for (i = 0; i < 3; i++)
    {
        const float d = coefficients[i] - jfif_coefficients[i];
        if (d > 0.0005F || d < -0.0005F)
        {
            return 0;
        }
    }
    for (i = 0; i < 6; i++)
    {
        const float d = refblackwhite[i] - jfif_refblackwhite[i];
        if (d > 0.5F || d < -0.5F)
        {
            return 0;
        }
    }
    if (!TIFFIsTiled(input))
    {
        uint32_t rowsperstrip = 0;
        TIFFGetFieldDefaulted(input, TIFFTAG_ROWSPERSTRIP, &rowsperstrip);
        if (rowsperstrip < t2p->tiff_length && rowsperstrip % ver != 0)
        {
            return 0;
        }
    }
    return 1;
}
#endif

/*
        This function sets the input directory to the directory of a given
        page and determines information about the image.  It checks
        the image characteristics to determine if it is possible to convert
        the image data into a page of PDF output, setting values of the T2P
        struct for this page.  It determines what color space is used in
        the output PDF to represent the image.

        It determines if the image can be converted as raw data without
        requiring transcoding of the image data.
*/

static void t2p_read_tiff_data(T2P *t2p, TIFF *input)
{

    int i = 0;
    uint16_t *r = NULL;
    uint16_t *g = NULL;
    uint16_t *b = NULL;
    uint16_t *a = NULL;
    uint16_t xuint16;
    uint16_t *xuint16p;
    float *xfloatp;
    int palette_16bit = 0;
    int palette_shift = 8;

    t2p->pdf_transcode = T2P_TRANSCODE_ENCODE;
    t2p->pdf_sample = T2P_SAMPLE_NOTHING;
    t2p->pdf_switchdecode = t2p->pdf_colorspace_invert;

    TIFFSetDirectory(input, t2p->tiff_pages[t2p->pdf_page].page_directory);

    TIFFGetField(input, TIFFTAG_IMAGEWIDTH, &(t2p->tiff_width));
    if (t2p->tiff_width == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for %s with zero width",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    TIFFGetField(input, TIFFTAG_IMAGELENGTH, &(t2p->tiff_length));
    if (t2p->tiff_length == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for %s with zero length",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    if (TIFFGetField(input, TIFFTAG_COMPRESSION, &(t2p->tiff_compression)) == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "No support for %s with no compression tag",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    if (TIFFIsCODECConfigured(t2p->tiff_compression) == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "No support for %s with compression type %" PRIu16
                  ":  not configured",
                  TIFFFileName(input), t2p->tiff_compression);
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_BITSPERSAMPLE,
                          &(t2p->tiff_bitspersample));
    switch (t2p->tiff_bitspersample)
    {
        case 1:
        case 2:
        case 4:
        case 8:
            break;
        case 0:
            TIFFWarning(TIFF2PDF_MODULE,
                        "Image %s has 0 bits per sample, assuming 1",
                        TIFFFileName(input));
            t2p->tiff_bitspersample = 1;
            break;
        default:
            TIFFError(TIFF2PDF_MODULE,
                      "No support for %s with %" PRIu16 " bits per sample",
                      TIFFFileName(input), t2p->tiff_bitspersample);
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_SAMPLESPERPIXEL,
                          &(t2p->tiff_samplesperpixel));
    if (t2p->tiff_samplesperpixel > 4)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "No support for %s with %" PRIu16 " samples per pixel",
                  TIFFFileName(input), t2p->tiff_samplesperpixel);
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    if (t2p->tiff_samplesperpixel == 0)
    {
        TIFFWarning(TIFF2PDF_MODULE,
                    "Image %s has 0 samples per pixel, assuming 1",
                    TIFFFileName(input));
        t2p->tiff_samplesperpixel = 1;
    }

    if (TIFFGetField(input, TIFFTAG_SAMPLEFORMAT, &xuint16) != 0)
    {
        switch (xuint16)
        {
            case 0:
            case 1:
            case 4:
                break;
            default:
                TIFFError(TIFF2PDF_MODULE,
                          "No support for %s with sample format %" PRIu16,
                          TIFFFileName(input), xuint16);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
        }
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_FILLORDER, &(t2p->tiff_fillorder));

    if (TIFFGetField(input, TIFFTAG_PHOTOMETRIC, &(t2p->tiff_photometric)) == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "No support for %s with no photometric interpretation tag",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }

    switch (t2p->tiff_photometric)
    {
        case PHOTOMETRIC_MINISWHITE:
        case PHOTOMETRIC_MINISBLACK:
            if (t2p->tiff_bitspersample == 1)
            {
                t2p->pdf_colorspace = T2P_CS_BILEVEL;
                if (t2p->tiff_photometric == PHOTOMETRIC_MINISWHITE)
                {
                    t2p->pdf_switchdecode ^= 1;
                }
            }
            else
            {
                t2p->pdf_colorspace = T2P_CS_GRAY;
                if (t2p->tiff_photometric == PHOTOMETRIC_MINISWHITE)
                {
                    t2p->pdf_switchdecode ^= 1;
                }
            }
            break;
        case PHOTOMETRIC_RGB:
            t2p->pdf_colorspace = T2P_CS_RGB;
            if (t2p->tiff_samplesperpixel == 3)
            {
                break;
            }
            if (TIFFGetField(input, TIFFTAG_INDEXED, &xuint16) && xuint16 == 1)
            {
                goto photometric_palette;
            }
            if (t2p->tiff_samplesperpixel > 3)
            {
                if (t2p->tiff_samplesperpixel == 4)
                {
                    t2p->pdf_colorspace = T2P_CS_RGB;
                    if (TIFFGetField(input, TIFFTAG_EXTRASAMPLES, &xuint16,
                                     &xuint16p) &&
                        xuint16 == 1)
                    {
                        if (xuint16p[0] == EXTRASAMPLE_ASSOCALPHA)
                        {
                            if (t2p->tiff_bitspersample != 8)
                            {
                                TIFFError(
                                    TIFF2PDF_MODULE,
                                    "No support for BitsPerSample=%" PRIu16
                                    " for RGBA",
                                    t2p->tiff_bitspersample);
                                t2p->t2p_error = T2P_ERR_ERROR;
                                return;
                            }
                            t2p->pdf_sample = T2P_SAMPLE_RGBAA_TO_RGB;
                            break;
                        }
                        if (xuint16p[0] == EXTRASAMPLE_UNASSALPHA)
                        {
                            if (t2p->tiff_bitspersample != 8)
                            {
                                TIFFError(
                                    TIFF2PDF_MODULE,
                                    "No support for BitsPerSample=%" PRIu16
                                    " for RGBA",
                                    t2p->tiff_bitspersample);
                                t2p->t2p_error = T2P_ERR_ERROR;
                                return;
                            }
                            t2p->pdf_sample = T2P_SAMPLE_RGBA_TO_RGB;
                            break;
                        }
                        TIFFWarning(TIFF2PDF_MODULE,
                                    "RGB image %s has 4 samples per pixel, "
                                    "assuming RGBA",
                                    TIFFFileName(input));
                        break;
                    }
                    t2p->pdf_colorspace = T2P_CS_CMYK;
                    t2p->pdf_switchdecode ^= 1;
                    TIFFWarning(TIFF2PDF_MODULE,
                                "RGB image %s has 4 samples per pixel, "
                                "assuming inverse CMYK",
                                TIFFFileName(input));
                    break;
                }
                else
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "No support for RGB image %s with %" PRIu16
                              " samples per pixel",
                              TIFFFileName(input), t2p->tiff_samplesperpixel);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    break;
                }
            }
            else
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for RGB image %s with %" PRIu16
                          " samples per pixel",
                          TIFFFileName(input), t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                break;
            }
        case PHOTOMETRIC_PALETTE:
        photometric_palette:
            if (t2p->tiff_samplesperpixel != 1)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for palettized image %s with not one "
                          "sample per pixel",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_colorspace = (t2p_cs_t)(T2P_CS_RGB | T2P_CS_PALETTE);
            t2p->pdf_palettesize = (uint16_t)(1 << t2p->tiff_bitspersample);
            if (!TIFFGetField(input, TIFFTAG_COLORMAP, &r, &g, &b))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Palettized image %s has no color map",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (r == NULL || g == NULL || b == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error getting 3 components from color map");
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->pdf_palette != NULL)
            {
                _TIFFfree(t2p->pdf_palette);
                t2p->pdf_palette = NULL;
            }
            t2p->pdf_palette = (unsigned char *)_TIFFmalloc(
                TIFFSafeMultiply(tmsize_t, t2p->pdf_palettesize, 3));
            if (t2p->pdf_palette == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" PRIu16
                          " bytes of memory for t2p_read_tiff_image, %s",
                          t2p->pdf_palettesize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            /* Some older tiffs may have colors in the palette
             * ranging from 0 to 255 rather than 0 to 65535. */
            for (i = 0; i < t2p->pdf_palettesize; i++)
            {
                if ((r[i] > 255) || (g[i] > 255) || (b[i] > 255))
                {
                    palette_16bit = 1;
                    break;
                }
            }
            if (palette_16bit == 0)
            {
                TIFFWarning(TIFFFileName(input), "Assuming 8-bit colormap");
                palette_shift = 0;
            }
            for (i = 0; i < t2p->pdf_palettesize; i++)
            {
                t2p->pdf_palette[(ptrdiff_t)i * 3] =
                    (unsigned char)(r[i] >> palette_shift);
                t2p->pdf_palette[(i * 3) + 1] =
                    (unsigned char)(g[i] >> palette_shift);
                t2p->pdf_palette[(i * 3) + 2] =
                    (unsigned char)(b[i] >> palette_shift);
            }
            t2p->pdf_palettesize = (uint16_t)(t2p->pdf_palettesize * 3);
            break;
        case PHOTOMETRIC_SEPARATED:
            if (TIFFGetField(input, TIFFTAG_INDEXED, &xuint16) && xuint16 == 1)
            {
                goto photometric_palette_cmyk;
            }
            if (TIFFGetField(input, TIFFTAG_INKSET, &xuint16))
            {
                if (xuint16 != INKSET_CMYK)
                {
                    TIFFError(
                        TIFF2PDF_MODULE,
                        "No support for %s because its inkset is not CMYK",
                        TIFFFileName(input));
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return;
                }
            }
            if (t2p->tiff_samplesperpixel == 4)
            {
                t2p->pdf_colorspace = T2P_CS_CMYK;
            }
            else
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for %s because it has %" PRIu16
                          " samples per pixel",
                          TIFFFileName(input), t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            break;
        photometric_palette_cmyk:
            if (t2p->tiff_samplesperpixel != 1)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "No support for palettized CMYK image %s with not "
                          "one sample per pixel",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_colorspace = (t2p_cs_t)(T2P_CS_CMYK | T2P_CS_PALETTE);
            t2p->pdf_palettesize = (uint16_t)(1 << t2p->tiff_bitspersample);
            if (!TIFFGetField(input, TIFFTAG_COLORMAP, &r, &g, &b, &a))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Palettized image %s has no color map",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (r == NULL || g == NULL || b == NULL || a == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error getting 4 components from color map");
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->pdf_palette != NULL)
            {
                _TIFFfree(t2p->pdf_palette);
                t2p->pdf_palette = NULL;
            }
            t2p->pdf_palette = (unsigned char *)_TIFFmalloc(
                TIFFSafeMultiply(tmsize_t, t2p->pdf_palettesize, 4));
            if (t2p->pdf_palette == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" PRIu16
                          " bytes of memory for t2p_read_tiff_image, %s",
                          t2p->pdf_palettesize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            for (i = 0; i < t2p->pdf_palettesize; i++)
            {
                t2p->pdf_palette[(ptrdiff_t)i * 4] = (unsigned char)(r[i] >> 8);
                t2p->pdf_palette[(i * 4) + 1] = (unsigned char)(g[i] >> 8);
                t2p->pdf_palette[(i * 4) + 2] = (unsigned char)(b[i] >> 8);
                t2p->pdf_palette[(i * 4) + 3] = (unsigned char)(a[i] >> 8);
            }
            t2p->pdf_palettesize = (uint16_t)(t2p->pdf_palettesize * 4);
            break;
        case PHOTOMETRIC_YCBCR:
            t2p->pdf_colorspace = T2P_CS_RGB;
            if (t2p->tiff_samplesperpixel == 1)
            {
                t2p->pdf_colorspace = T2P_CS_GRAY;
                t2p->tiff_photometric = PHOTOMETRIC_MINISBLACK;
                break;
            }
            t2p->pdf_sample = T2P_SAMPLE_YCBCR_TO_RGB;
            break;
        case PHOTOMETRIC_CIELAB:
            if (t2p->tiff_samplesperpixel != 3)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Unsupported samplesperpixel = %" PRIu16
                          " for CIELAB",
                          t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->tiff_bitspersample != 8)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Invalid bitspersample = %" PRIu16 " for CIELAB",
                          t2p->tiff_bitspersample);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_labrange[0] = -127;
            t2p->pdf_labrange[1] = 127;
            t2p->pdf_labrange[2] = -127;
            t2p->pdf_labrange[3] = 127;
            t2p->pdf_sample = T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED;
            t2p->pdf_colorspace = T2P_CS_LAB;
            break;
        case PHOTOMETRIC_ICCLAB:
            t2p->pdf_labrange[0] = 0;
            t2p->pdf_labrange[1] = 255;
            t2p->pdf_labrange[2] = 0;
            t2p->pdf_labrange[3] = 255;
            t2p->pdf_colorspace = T2P_CS_LAB;
            break;
        case PHOTOMETRIC_ITULAB:
            if (t2p->tiff_samplesperpixel != 3)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Unsupported samplesperpixel = %" PRIu16
                          " for ITULAB",
                          t2p->tiff_samplesperpixel);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            if (t2p->tiff_bitspersample != 8)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Invalid bitspersample = %" PRIu16 " for ITULAB",
                          t2p->tiff_bitspersample);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p->pdf_labrange[0] = -85;
            t2p->pdf_labrange[1] = 85;
            t2p->pdf_labrange[2] = -75;
            t2p->pdf_labrange[3] = 124;
            t2p->pdf_sample = T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED;
            t2p->pdf_colorspace = T2P_CS_LAB;
            break;
        case PHOTOMETRIC_LOGL:
        case PHOTOMETRIC_LOGLUV:
            TIFFError(
                TIFF2PDF_MODULE,
                "No support for %s with photometric interpretation LogL/LogLuv",
                TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        default:
            TIFFError(
                TIFF2PDF_MODULE,
                "No support for %s with photometric interpretation %" PRIu16,
                TIFFFileName(input), t2p->tiff_photometric);
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
    }

    if (TIFFGetField(input, TIFFTAG_PLANARCONFIG, &(t2p->tiff_planar)))
    {
        switch (t2p->tiff_planar)
        {
            case 0:
                TIFFWarning(TIFF2PDF_MODULE,
                            "Image %s has planar configuration 0, assuming 1",
                            TIFFFileName(input));
                t2p->tiff_planar = PLANARCONFIG_CONTIG;
                TIFF_FALLTHROUGH;
            case PLANARCONFIG_CONTIG:
                break;
            case PLANARCONFIG_SEPARATE:
                t2p->pdf_sample = T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG;
                if (t2p->tiff_bitspersample != 8)
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "No support for %s with separated planar "
                              "configuration and %" PRIu16 " bits per sample",
                              TIFFFileName(input), t2p->tiff_bitspersample);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return;
                }
                break;
            default:
                TIFFError(
                    TIFF2PDF_MODULE,
                    "No support for %s with planar configuration %" PRIu16,
                    TIFFFileName(input), t2p->tiff_planar);
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
        }
    }

    TIFFGetFieldDefaulted(input, TIFFTAG_ORIENTATION, &(t2p->tiff_orientation));
    if (t2p->tiff_orientation > 8)
    {
        TIFFWarning(TIFF2PDF_MODULE,
                    "Image %s has orientation %" PRIu16 ", assuming 0",
                    TIFFFileName(input), t2p->tiff_orientation);
        t2p->tiff_orientation = 0;
    }

    if (TIFFGetField(input, TIFFTAG_XRESOLUTION, &(t2p->tiff_xres)) == 0)
    {
        t2p->tiff_xres = 0.0f;
    }
    if (TIFFGetField(input, TIFFTAG_YRESOLUTION, &(t2p->tiff_yres)) == 0)
    {
        t2p->tiff_yres = 0.0f;
    }
    TIFFGetFieldDefaulted(input, TIFFTAG_RESOLUTIONUNIT, &(t2p->tiff_resunit));
    if (t2p->tiff_resunit == RESUNIT_CENTIMETER ||
        (t2p->tiff_resunit != RESUNIT_INCH && t2p->pdf_centimeters != 0))
    {
        t2p->tiff_xres *= 2.54f;
        t2p->tiff_yres *= 2.54f;
    }

    t2p_compose_pdf_page(t2p);
    if (t2p->t2p_error == T2P_ERR_ERROR)
    {
        return;
    }

    t2p->pdf_transcode = T2P_TRANSCODE_ENCODE;
    /* It seems that T2P_TRANSCODE_RAW mode doesn't support separate->contig */
    /* conversion. At least t2p_read_tiff_size and t2p_read_tiff_size_tile */
    /* do not take into account the number of samples, and thus */
    /* that can cause heap buffer overflows such as in */
    /* http://bugzilla.maptools.org/show_bug.cgi?id=2715 */
    if (t2p->pdf_nopassthrough == 0 &&
        t2p->tiff_planar != PLANARCONFIG_SEPARATE)
    {
#ifdef CCITT_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_CCITTFAX4)
        {
            if (TIFFIsTiled(input) || (TIFFNumberOfStrips(input) == 1))
            {
                t2p->pdf_transcode = T2P_TRANSCODE_RAW;
                t2p->pdf_compression = T2P_COMPRESS_G4;
            }
        }
#endif
#ifdef ZIP_SUPPORT
        /* Deflate data is passed through only when its samples are what
         * the PDF colour space declares.  YCbCr is not: the raw strip or
         * tile holds packed, possibly subsampled YCbCr, so it must be
         * decoded like the data of any other codec, and converted to RGB
         * or, with -j, re-encoded. */
        if ((t2p->tiff_compression == COMPRESSION_ADOBE_DEFLATE ||
             t2p->tiff_compression == COMPRESSION_DEFLATE) &&
            t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
        {
            if (TIFFIsTiled(input) || (TIFFNumberOfStrips(input) == 1))
            {
                uint16_t predictor;
                t2p->pdf_transcode = T2P_TRANSCODE_RAW;
                t2p->pdf_compression = T2P_COMPRESS_ZIP;
                if (TIFFGetField(input, TIFFTAG_PREDICTOR, &predictor))
                {
                    t2p->pdf_compressionquality = predictor;
                }
                else
                {
                    t2p->pdf_compressionquality = PREDICTOR_NONE;
                }
                /* TIFFTAG_ZIPQUALITY is always Z_DEFAULT_COMPRESSION on reading
                 */
            }
        }
#endif
        /* OJPEG is always decoded: passing it through would mean repeating
         * the table, interchange format and subsampling handling of
         * tif_ojpeg.c (#1146). */
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            int passthrough_ok = 1;
            if (!TIFFIsTiled(input) && TIFFNumberOfStrips(input) > 1)
            {
                /* Raw passthrough of a multi-strip image inserts restart
                 * markers between the strips, together with a DRI marker
                 * giving the number of MCUs per strip as the restart
                 * interval.  That count must fit into the 16-bit field of
                 * the DRI marker, and the total height into the 16-bit
                 * height field of the SOF marker; re-encode the image when
                 * they cannot. */
                uint16_t hs = 1, vs = 1;
                uint32_t rowsperstrip = 0;
                uint64_t mcus_per_row, mcu_rows_in_strip;
                if (t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
                {
                    TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRSUBSAMPLING, &hs,
                                          &vs);
                    if (hs < 1 || hs > 4)
                    {
                        hs = 1;
                    }
                    if (vs < 1 || vs > 4)
                    {
                        vs = 1;
                    }
                }
                TIFFGetFieldDefaulted(input, TIFFTAG_ROWSPERSTRIP,
                                      &rowsperstrip);
                if (rowsperstrip > t2p->tiff_length)
                {
                    rowsperstrip = t2p->tiff_length;
                }
                mcus_per_row =
                    ((uint64_t)t2p->tiff_width + (uint64_t)hs * 8 - 1) /
                    ((uint64_t)hs * 8);
                mcu_rows_in_strip =
                    ((uint64_t)rowsperstrip + (uint64_t)vs * 8 - 1) /
                    ((uint64_t)vs * 8);
                if (t2p->tiff_length > 65535 ||
                    mcus_per_row * mcu_rows_in_strip > 65535)
                {
                    TIFFWarning(
                        TIFF2PDF_MODULE,
                        "Can't pass through JPEG data of %s: the restart "
                        "interval or image height is not representable, "
                        "re-encoding it",
                        TIFFFileName(input));
                    passthrough_ok = 0;
                }
                /* Only the tables of JPEGTables and of the first strip are
                 * written, before the frame: tables cannot change within
                 * the scan that the strips are joined into. */
                if (passthrough_ok)
                {
                    tstrip_t strip = 0;
                    switch (t2p_jpeg_strips_share_tables(input, &strip,
                                                         t2p->tiff_maxdatasize))
                    {
                        case 1:
                            break;
                        case 0:
                            TIFFWarning(TIFF2PDF_MODULE,
                                        "Can't pass through JPEG data of %s: "
                                        "strip %" PRIu32
                                        " has tables other than those of "
                                        "the first strip, re-encoding it",
                                        TIFFFileName(input), strip);
                            passthrough_ok = 0;
                            break;
                        case 2:
                            TIFFWarning(TIFF2PDF_MODULE,
                                        "Can't pass through JPEG data of %s: "
                                        "strip %" PRIu32
                                        " has a frame or scan header other "
                                        "than that of the first strip, "
                                        "re-encoding it",
                                        TIFFFileName(input), strip);
                            passthrough_ok = 0;
                            break;
                        case -1:
                            TIFFWarning(TIFF2PDF_MODULE,
                                        "Can't pass through JPEG data of %s: "
                                        "the tables of strip %" PRIu32
                                        " cannot be read, re-encoding it",
                                        TIFFFileName(input), strip);
                            passthrough_ok = 0;
                            break;
                        default:
                            /* over the -m limit, reported */
                            t2p->t2p_error = T2P_ERR_ERROR;
                            return;
                    }
                }
            }
            if (passthrough_ok)
            {
                t2p->pdf_transcode = T2P_TRANSCODE_RAW;
                t2p->pdf_compression = T2P_COMPRESS_JPEG;
            }
        }
#endif
        (void)0;
    }

    if (t2p->pdf_transcode != T2P_TRANSCODE_RAW)
    {
        t2p->pdf_compression = t2p->pdf_defaultcompression;
    }

#ifdef JPEG_SUPPORT
    t2p_read_jpeg_padded_tiles(t2p, input);
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return;
    }

    /* With -j, JPEG data passed through keeps its YCbCr.  Other YCbCr is
     * re-encoded from its samples when they are exactly what DCTDecode
     * shows, partial right-edge tiles cropped by whole subsampling blocks.
     * The RGB conversion is for the images whose samples DCTDecode cannot
     * show as they are: YCbCrCoefficients or ReferenceBlackWhite other than
     * JFIF's, which DCTDecode would not apply, 4x4 subsampling, OJPEG, and
     * strips that do not hold whole rows of blocks (#1213). */
    if ((t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB) &&
        t2p->pdf_defaultcompression == T2P_COMPRESS_JPEG)
    {
        if (t2p->pdf_transcode == T2P_TRANSCODE_RAW ||
            t2p_ycbcr_raw_reencodable(t2p, input))
        {
            t2p->pdf_sample = T2P_SAMPLE_NOTHING;
        }
        else
        {
            t2p->tiff_photometric = PHOTOMETRIC_RGB;
        }
    }
    if (t2p->pdf_defaultcompression == T2P_COMPRESS_JPEG &&
        (t2p->pdf_colorspace & T2P_CS_PALETTE))
    {
        t2p->pdf_sample =
            (t2p_sample_t)(t2p->pdf_sample | T2P_SAMPLE_REALIZE_PALETTE);
        t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace ^ T2P_CS_PALETTE);
        t2p->tiff_pages[t2p->pdf_page].page_extra--;
    }
    if (t2p->tiff_compression == COMPRESSION_JPEG)
    {
        if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "No support for %s with JPEG compression and separated "
                      "planar configuration",
                      TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
    }
#endif
#ifdef OJPEG_SUPPORT
    if (t2p->tiff_compression == COMPRESSION_OJPEG)
    {
        if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "No support for %s with OJPEG compression and separated "
                      "planar configuration",
                      TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
    }
#endif

    if (t2p->pdf_sample & T2P_SAMPLE_REALIZE_PALETTE)
    {
        if (t2p->pdf_colorspace & T2P_CS_CMYK)
        {
            t2p->tiff_samplesperpixel = 4;
            t2p->tiff_photometric = PHOTOMETRIC_SEPARATED;
        }
        else
        {
            t2p->tiff_samplesperpixel = 3;
            t2p->tiff_photometric = PHOTOMETRIC_RGB;
        }
    }

    if (TIFFGetField(
            input, TIFFTAG_TRANSFERFUNCTION, &(t2p->tiff_transferfunction[0]),
            &(t2p->tiff_transferfunction[1]), &(t2p->tiff_transferfunction[2])))
    {
        if ((t2p->tiff_transferfunction[1] != (uint16_t *)NULL) &&
            (t2p->tiff_transferfunction[2] != (uint16_t *)NULL))
        {
            t2p->tiff_transferfunctioncount = 3;
        }
        else
        {
            t2p->tiff_transferfunctioncount = 1;
        }
    }
    else
    {
        t2p->tiff_transferfunctioncount = 0;
    }
    if (TIFFGetField(input, TIFFTAG_WHITEPOINT, &xfloatp) != 0)
    {
        t2p->tiff_whitechromaticities[0] = xfloatp[0];
        t2p->tiff_whitechromaticities[1] = xfloatp[1];
        if (t2p->pdf_colorspace & T2P_CS_GRAY)
        {
            t2p->pdf_colorspace =
                (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_CALGRAY);
        }
        if (t2p->pdf_colorspace & T2P_CS_RGB)
        {
            t2p->pdf_colorspace =
                (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_CALRGB);
        }
    }
    if (TIFFGetField(input, TIFFTAG_PRIMARYCHROMATICITIES, &xfloatp) != 0)
    {
        t2p->tiff_primarychromaticities[0] = xfloatp[0];
        t2p->tiff_primarychromaticities[1] = xfloatp[1];
        t2p->tiff_primarychromaticities[2] = xfloatp[2];
        t2p->tiff_primarychromaticities[3] = xfloatp[3];
        t2p->tiff_primarychromaticities[4] = xfloatp[4];
        t2p->tiff_primarychromaticities[5] = xfloatp[5];
        if (t2p->pdf_colorspace & T2P_CS_RGB)
        {
            t2p->pdf_colorspace =
                (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_CALRGB);
        }
    }
    if (t2p->pdf_colorspace & T2P_CS_LAB)
    {
        if (TIFFGetField(input, TIFFTAG_WHITEPOINT, &xfloatp) != 0)
        {
            t2p->tiff_whitechromaticities[0] = xfloatp[0];
            t2p->tiff_whitechromaticities[1] = xfloatp[1];
        }
        else
        {
            t2p->tiff_whitechromaticities[0] = 0.3457f; /* 0.3127f; */
            t2p->tiff_whitechromaticities[1] = 0.3585f; /* 0.3290f; */
        }
    }
    if (TIFFGetField(input, TIFFTAG_ICCPROFILE, &(t2p->tiff_iccprofilelength),
                     &(t2p->tiff_iccprofile)) != 0)
    {
        t2p->pdf_colorspace = (t2p_cs_t)(t2p->pdf_colorspace | T2P_CS_ICCBASED);
    }
    else
    {
        t2p->tiff_iccprofilelength = 0;
        t2p->tiff_iccprofile = NULL;
    }

#ifdef CCITT_SUPPORT
    if (t2p->tiff_bitspersample == 1 && t2p->tiff_samplesperpixel == 1)
    {
        t2p->pdf_compression = T2P_COMPRESS_G4;
    }
#endif
}

/**
 * checks for overflow
 */
static void t2p_set_tiff_datasize(T2P *t2p, uint64_t k)
{
    if (k != (uint64_t)(tmsize_t)k || (tmsize_t)k < 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Integer overflow");
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    t2p->tiff_datasize = (tmsize_t)k;
}

#ifdef JPEG_SUPPORT
/* The bytes at the start of a JPEG tile read first to find its frame (SOF);
 * more are read only if its marker segments run past them. */
#define T2P_JPEG_HEADER_MAX ((tmsize_t)65536)
static const unsigned char jpeg_soi_marker[] = {0xff, 0xd8};
static const unsigned char jpeg_eoi_marker[] = {0xff, 0xd9};
static const unsigned char jpeg_app14_marker[] = {
    0xff, 0xee, 0x00, 0x0e, 0x41, 0x64, 0x6f, 0x62,
    0x65, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00};
#endif

#ifdef JPEG_SUPPORT
/* What t2p_jpeg_find_segment() found. */
enum t2p_jpeg_found
{
    T2P_JPEG_ABSENT,   /* no such segment before the scan, or bad data */
    T2P_JPEG_FOUND,    /* the whole segment */
    T2P_JPEG_TRUNCATED /* the data ends before the walk does */
};

/* A start-of-frame marker: SOF0-SOF15, but not DHT, JPG or DAC. */
static int t2p_jpeg_is_sof(unsigned char marker)
{
    return marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 &&
           marker != 0xc8 && marker != 0xcc;
}

/*
 * Walk the marker segments of the JPEG data before its start of scan,
 * skipping each by its length word, to the first segment whose marker is
 * @p marker, or that is a frame header (SOFn) if @p marker is 0.  If
 * @p marker is 0xda (SOS), the walk ends at the scan header, and finds it.
 *
 * Returns T2P_JPEG_FOUND, with the offset of the marker code (the byte
 * after 0xff) in *at, if the whole segment is in the data;
 * T2P_JPEG_ABSENT at the start of scan, at the end of image, or at bytes
 * that are not a marker segment; and T2P_JPEG_TRUNCATED if the data ends
 * first, with the length of data that would let the walk go on in *needed.
 */
static enum t2p_jpeg_found t2p_jpeg_find_segment(const unsigned char *data,
                                                 tsize_t len,
                                                 unsigned char marker,
                                                 tsize_t *at, uint64_t *needed)
{
    tsize_t i = 0;

    while (i < len)
    {
        tsize_t datalen;
        unsigned char code;
        if (data[i] != 0xff)
        {
            return T2P_JPEG_ABSENT;
        }
        i++;
        /* fill bytes */
        while (i < len && data[i] == 0xff)
        {
            i++;
        }
        if (i >= len)
        {
            break;
        }
        code = data[i];
        /* SOS, unless it is looked for, EOI, or a stuffed zero byte, which
         * is not a marker */
        if ((code == 0xda && marker != 0xda) || code == 0xd9 || code == 0x00)
        {
            return T2P_JPEG_ABSENT;
        }
        /* SOI, TEM and RST0-RST7 have no length word */
        if (code == 0xd8 || code == 0x01 || (code >= 0xd0 && code <= 0xd7))
        {
            i++;
            continue;
        }
        if ((len - i) <= 2)
        {
            /* the marker code and the length word */
            *needed = (uint64_t)i + 3;
            return T2P_JPEG_TRUNCATED;
        }
        datalen = (data[i + 1] << 8) | data[i + 2];
        if (datalen < 2)
        {
            return T2P_JPEG_ABSENT;
        }
        if (datalen >= (len - i))
        {
            /* the segment, and the marker after it */
            *needed = (uint64_t)i + (uint64_t)datalen + 3;
            return T2P_JPEG_TRUNCATED;
        }
        if (marker == 0 ? t2p_jpeg_is_sof(code) : code == marker)
        {
            *at = i;
            return T2P_JPEG_FOUND;
        }
        i += datalen + 1;
    }
    /* at least one more byte */
    *needed = (uint64_t)len + 1;
    return T2P_JPEG_TRUNCATED;
}

/**
        This function returns nonzero if the JPEG data contains the given
   marker before the start-of-scan marker.
*/
static int t2p_jpeg_data_has_marker(const unsigned char *data, tsize_t len,
                                    unsigned char marker)
{
    tsize_t at = 0;
    uint64_t needed = 0;

    return t2p_jpeg_find_segment(data, len, marker, &at, &needed) ==
           T2P_JPEG_FOUND;
}

/*
 * The size of the frame of the JPEG data, from its SOF marker segment
 * before the start of scan.  Returns 1 if it is found, 0 if there is none,
 * and -1 if the data ends first, with the length of data that would show
 * more of it in *needed.
 */
static int t2p_jpeg_frame_size(const unsigned char *data, tsize_t len,
                               uint32_t *width, uint32_t *length,
                               uint64_t *needed)
{
    tsize_t i = 0;

    switch (t2p_jpeg_find_segment(data, len, 0, &i, needed))
    {
        case T2P_JPEG_FOUND:
            break;
        case T2P_JPEG_TRUNCATED:
            return (-1);
        case T2P_JPEG_ABSENT:
        default:
            return (0);
    }
    /* the length word, the precision, the height and the width */
    if (((data[i + 1] << 8) | data[i + 2]) < 7)
    {
        return (0);
    }
    *length = ((uint32_t)data[i + 4] << 8) | data[i + 5];
    *width = ((uint32_t)data[i + 6] << 8) | data[i + 7];
    return (1);
}

/*
 * The size of the frame of the JPEG data of tile @p tile, read into
 * *buffer, of *buffersize bytes, which grows as needed.  The start of the
 * tile is read first, and more of it only while its marker segments run
 * past what was read, doubling each time, up to the whole tile.  Returns 1
 * if the frame is found, 0 if not, and -1, with an error, if reading more
 * would allocate more than @p limit bytes (unless it is 0, for no limit).
 */
static int t2p_read_jpeg_tile_frame(TIFF *input, ttile_t tile,
                                    unsigned char **buffer,
                                    tmsize_t *buffersize, uint32_t *width,
                                    uint32_t *length, tmsize_t limit)
{
    const uint64_t bytecount = TIFFGetStrileByteCount(input, tile);
    uint64_t want = (uint64_t)T2P_JPEG_HEADER_MAX;

    for (;;)
    {
        uint64_t needed = 0;
        tmsize_t rawsize = 0;
        int found = 0;
        if (want > bytecount)
        {
            want = bytecount;
        }
        if (want == 0 || want > (uint64_t)TIFF_TMSIZE_T_MAX)
        {
            return (0);
        }
        /* The tile is then larger than the limit too, which tiff2pdf would
         * refuse when it wrote the tile. */
        if (limit > 0 && want > (uint64_t)limit)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Allocation of %" PRIu64 " bytes is forbidden. Limit is "
                      "%" PRIu64 ". Use -m option to change limit",
                      want, (uint64_t)limit);
            return (-1);
        }
        if ((tmsize_t)want > *buffersize)
        {
            unsigned char *grown =
                (unsigned char *)_TIFFrealloc(*buffer, (tmsize_t)want);
            if (grown == NULL)
            {
                return (0);
            }
            *buffer = grown;
            *buffersize = (tmsize_t)want;
        }
        rawsize = TIFFReadRawTile(input, tile, *buffer, (tmsize_t)want);
        if (rawsize <= 0)
        {
            return (0);
        }
        found = t2p_jpeg_frame_size(*buffer, rawsize, width, length, &needed);
        if (found >= 0 || (uint64_t)rawsize < want ||
            (uint64_t)rawsize >= bytecount)
        {
            return (found > 0);
        }
        /* rawsize is at most TIFF_TMSIZE_T_MAX, so this cannot wrap */
        want = needed > 2 * (uint64_t)rawsize ? needed : 2 * (uint64_t)rawsize;
    }
}

/*
 * The JPEG data of a tile is passed through whole.  TIFF Technical Note #2
 * codes an edge tile at the full tile size, padded past the image, so the
 * image of a right-edge or bottom-edge tile whose frame is that padded size
 * is declared at that size, and clipped to the part inside the image
 * (#1197).  Mark those tiles.  A tile whose frame cannot be read, or has
 * another size, is declared at the size of that part, as before.
 */
static void t2p_read_jpeg_padded_tiles(T2P *t2p, TIFF *input)
{
    T2P_TILES *tiles = &(t2p->tiff_tiles[t2p->pdf_page]);
    unsigned char *buffer = NULL;
    tmsize_t buffersize = 0;
    ttile_t i = 0;

    /* t2p_read_tiff_init() cleared the marks */
    if (t2p->pdf_transcode != T2P_TRANSCODE_RAW ||
        t2p->pdf_compression != T2P_COMPRESS_JPEG)
    {
        return;
    }
    for (i = 0; i < tiles->tiles_tilecount; i++)
    {
        const int right = t2p_tile_is_right_edge(*tiles, i);
        const int bottom = t2p_tile_is_bottom_edge(*tiles, i);
        uint32_t width = 0;
        uint32_t length = 0;
        int found = 0;
        if (!right && !bottom)
        {
            continue;
        }
        found = t2p_read_jpeg_tile_frame(input, i, &buffer, &buffersize, &width,
                                         &length, t2p->tiff_maxdatasize);
        if (found < 0)
        {
            t2p->t2p_error = T2P_ERR_ERROR;
            break;
        }
        if (found == 0)
        {
            continue;
        }
        tiles->tiles_tiles[i].tile_padwidth =
            right && width == tiles->tiles_tilewidth;
        tiles->tiles_tiles[i].tile_padlength =
            bottom && length == tiles->tiles_tilelength;
    }
    _TIFFfree(buffer);
}

/* The bytes at the start of a JPEG strip read first to find the marker
 * segments before its scan; more are read only if they run past them. */
#define T2P_JPEG_STRIP_HEADER_MIN ((tmsize_t)4096)

/*
 * Read the start of the JPEG data of strip @p strip into *buffer, of
 * *buffersize bytes, which grows as needed: at least all its marker
 * segments before the start of scan, and the scan header, *length bytes.
 * The start of the strip is read first, and more of it only while its
 * marker segments run past what was read, doubling each time, up to the
 * whole strip.  Returns 1 if the segments are read, 0 if the strip cannot
 * be read, ends first, or has no scan header, and -1, with an error, if
 * reading more would allocate more than @p limit bytes (unless it is 0, for
 * no limit).
 */
static int t2p_read_jpeg_strip_header(TIFF *input, tstrip_t strip,
                                      unsigned char **buffer,
                                      tmsize_t *buffersize, tmsize_t *length,
                                      tmsize_t limit)
{
    const uint64_t bytecount = TIFFGetStrileByteCount(input, strip);
    uint64_t want = (uint64_t)T2P_JPEG_STRIP_HEADER_MIN;

    for (;;)
    {
        uint64_t needed = 0;
        tsize_t at = 0;
        tmsize_t rawsize = 0;
        if (want > bytecount)
        {
            want = bytecount;
        }
        if (want == 0 || want > (uint64_t)TIFF_TMSIZE_T_MAX)
        {
            return (0);
        }
        /* The strip is then larger than the limit too, which tiff2pdf would
         * refuse when it passed the image through. */
        if (limit > 0 && want > (uint64_t)limit)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Allocation of %" PRIu64 " bytes is forbidden. Limit is "
                      "%" PRIu64 ". Use -m option to change limit",
                      want, (uint64_t)limit);
            return (-1);
        }
        if ((tmsize_t)want > *buffersize)
        {
            unsigned char *grown =
                (unsigned char *)_TIFFrealloc(*buffer, (tmsize_t)want);
            if (grown == NULL)
            {
                return (0);
            }
            *buffer = grown;
            *buffersize = (tmsize_t)want;
        }
        rawsize = TIFFReadRawStrip(input, strip, *buffer, (tmsize_t)want);
        if (rawsize <= 0)
        {
            return (0);
        }
        /* The walk goes on to the scan header, the end of the image, data
         * that is not a marker segment, or the end of what was read. */
        switch (t2p_jpeg_find_segment(*buffer, rawsize, 0xda, &at, &needed))
        {
            case T2P_JPEG_FOUND:
                *length = rawsize;
                return (1);
            case T2P_JPEG_ABSENT:
                return (0);
            case T2P_JPEG_TRUNCATED:
            default:
                break;
        }
        if ((uint64_t)rawsize < want || (uint64_t)rawsize >= bytecount)
        {
            return (0);
        }
        /* rawsize is at most TIFF_TMSIZE_T_MAX, so this cannot wrap */
        want = needed > 2 * (uint64_t)rawsize ? needed : 2 * (uint64_t)rawsize;
    }
}

/*
 * Whether the JPEG data @p data, of @p len bytes, has either no segments
 * with the marker @p marker (DHT or DQT) before its start of scan, or the
 * same as the JPEG data @p first, of @p firstlen bytes: as many, in the
 * same order, and the same byte for byte.  Both must hold all their marker
 * segments before the start of scan.
 */
static int t2p_jpeg_same_tables(const unsigned char *data, tsize_t len,
                                const unsigned char *first, tsize_t firstlen,
                                unsigned char marker)
{
    tsize_t i = 0;
    tsize_t f = 0;
    int defines = 0;

    for (;;)
    {
        tsize_t at = 0;
        tsize_t firstat = 0;
        tsize_t datalen = 0;
        uint64_t needed = 0;
        const enum t2p_jpeg_found found =
            t2p_jpeg_find_segment(&data[i], len - i, marker, &at, &needed);
        const enum t2p_jpeg_found firstfound = t2p_jpeg_find_segment(
            &first[f], firstlen - f, marker, &firstat, &needed);
        if (found != T2P_JPEG_FOUND)
        {
            /* no tables, or as many as the first strip */
            return (found == T2P_JPEG_ABSENT &&
                    (!defines || firstfound == T2P_JPEG_ABSENT));
        }
        if (firstfound != T2P_JPEG_FOUND)
        {
            return (0);
        }
        defines = 1;
        at += i;
        firstat += f;
        /* the marker code, then the segment, which t2p_jpeg_find_segment()
         * found whole in both */
        datalen = (data[at + 1] << 8) | data[at + 2];
        if (datalen != ((first[firstat + 1] << 8) | first[firstat + 2]) ||
            memcmp(&data[at], &first[firstat], (size_t)datalen + 1) != 0)
        {
            return (0);
        }
        i = at + datalen + 1;
        f = firstat + datalen + 1;
    }
}

/*
 * Whether the JPEG data @p data, of @p len bytes, has the same frame header
 * (SOFn) and scan header (SOS) as the JPEG data @p first, of @p firstlen
 * bytes, byte for byte, except for the height in the frame header: each
 * strip gives its own, and the stream that the strips are joined into the
 * height of the image.  Both must hold their scan header.  The headers
 * select the tables of each component, which the strips must share as they
 * share the tables themselves.
 */
static int t2p_jpeg_same_headers(const unsigned char *data, tsize_t len,
                                 const unsigned char *first, tsize_t firstlen)
{
    static const unsigned char markers[2] = {0, 0xda};

    for (size_t m = 0; m < sizeof(markers); m++)
    {
        tsize_t at = 0;
        tsize_t firstat = 0;
        tsize_t datalen = 0;
        uint64_t needed = 0;
        if (t2p_jpeg_find_segment(data, len, markers[m], &at, &needed) !=
                T2P_JPEG_FOUND ||
            t2p_jpeg_find_segment(first, firstlen, markers[m], &firstat,
                                  &needed) != T2P_JPEG_FOUND)
        {
            return (0);
        }
        /* the marker code, then the segment, which t2p_jpeg_find_segment()
         * found whole in both */
        datalen = (data[at + 1] << 8) | data[at + 2];
        if (datalen != ((first[firstat + 1] << 8) | first[firstat + 2]))
        {
            return (0);
        }
        if (markers[m] == 0)
        {
            /* the marker code, length and precision, then the height (2),
             * then the rest: a frame header has at least 6 bytes after its
             * length word */
            if (datalen < 8 || memcmp(&data[at], &first[firstat], 4) != 0 ||
                memcmp(&data[at + 6], &first[firstat + 6],
                       (size_t)datalen - 5) != 0)
            {
                return (0);
            }
        }
        else if (memcmp(&data[at], &first[firstat], (size_t)datalen + 1) != 0)
        {
            return (0);
        }
    }
    return (1);
}

/*
 * The JPEG data of the strips of an image is passed through as one stream,
 * with the tables and the frame and scan headers of the first strip only.
 * Check that every later strip defines no other tables (DHT or DQT
 * segments) before its start of scan (t2p_jpeg_same_tables()), and has the
 * same frame and scan headers (t2p_jpeg_same_headers()).  Returns 1 if so,
 * and otherwise the first strip that does not, with 0 for other tables or 2
 * for other headers, or that cannot be read, with -1, or that cannot be
 * read within @p limit bytes (t2p_read_jpeg_strip_header()), with -2, in
 * *strip.
 */
static int t2p_jpeg_strips_share_tables(TIFF *input, tstrip_t *strip,
                                        tmsize_t limit)
{
    const tstrip_t count = TIFFNumberOfStrips(input);
    unsigned char *first = NULL;
    tmsize_t firstsize = 0;
    tmsize_t firstlen = 0;
    unsigned char *buffer = NULL;
    tmsize_t buffersize = 0;
    int result = t2p_read_jpeg_strip_header(input, 0, &first, &firstsize,
                                            &firstlen, limit);

    *strip = 0;
    if (result != 1)
    {
        _TIFFfree(first);
        return (result < 0 ? -2 : -1);
    }
    for (*strip = 1; *strip < count; (*strip)++)
    {
        tmsize_t length = 0;
        const int got = t2p_read_jpeg_strip_header(input, *strip, &buffer,
                                                   &buffersize, &length, limit);
        if (got != 1)
        {
            result = got < 0 ? -2 : -1;
            break;
        }
        if (!t2p_jpeg_same_tables(buffer, length, first, firstlen, 0xc4) ||
            !t2p_jpeg_same_tables(buffer, length, first, firstlen, 0xdb))
        {
            result = 0;
            break;
        }
        if (!t2p_jpeg_same_headers(buffer, length, first, firstlen))
        {
            result = 2;
            break;
        }
    }
    _TIFFfree(buffer);
    _TIFFfree(first);
    return (result);
}
#endif

/**
        This function returns the necessary size of a data buffer to contain the
   raw or uncompressed image data from the input TIFF for a page.
*/
static void t2p_read_tiff_size(T2P *t2p, TIFF *input)
{

    uint64_t *sbc = NULL;
#ifdef JPEG_SUPPORT
    unsigned char *jpt = NULL;
    tstrip_t i = 0;
    tstrip_t stripcount = 0;
#endif
    uint64_t k = 0;

    (void)sbc; /* unused when no raw-transcodable codec is configured */
    if (t2p->pdf_transcode == T2P_TRANSCODE_RAW)
    {
#if defined(CCITT_SUPPORT) || defined(ZIP_SUPPORT)
#if defined(CCITT_SUPPORT) && defined(ZIP_SUPPORT)
        if (t2p->pdf_compression == T2P_COMPRESS_G4 ||
            t2p->pdf_compression == T2P_COMPRESS_ZIP)
#elif defined(CCITT_SUPPORT)
        if (t2p->pdf_compression == T2P_COMPRESS_G4)
#else
        if (t2p->pdf_compression == T2P_COMPRESS_ZIP)
#endif
        {
            if (!TIFFGetField(input, TIFFTAG_STRIPBYTECOUNTS, &sbc))
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Input file %s missing field: TIFFTAG_STRIPBYTECOUNTS",
                    TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            t2p_set_tiff_datasize(t2p, sbc[0]);
            return;
        }
#endif
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            uint32_t count = 0;

            /* SOI marker */
            k = checkAdd64(k, 2, t2p);

            if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) != 0 &&
                count > 4)
            {
                /* count > 4, so dropping the markers cannot wrap. */
                uint32_t used = count - 2; /* don't use EOI of header */
                if (jpt[0] == 0xff && jpt[1] == 0xd8)
                {
                    used -= 2; /* don't use SOI of header */
                }
                k = checkAdd64(k, used, t2p);
            }

            /* APP14 marker */
            if (t2p->tiff_photometric == PHOTOMETRIC_RGB)
            {
                k = checkAdd64(k, sizeof(jpeg_app14_marker), t2p);
            }

            stripcount = TIFFNumberOfStrips(input);
            if (!TIFFGetField(input, TIFFTAG_STRIPBYTECOUNTS, &sbc))
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Input file %s missing field: TIFFTAG_STRIPBYTECOUNTS",
                    TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return;
            }
            for (i = 0; i < stripcount; i++)
            {
                /* don't count SOI and EOI of strip */
                k = checkAdd64(k, sbc[i] >= 4 ? sbc[i] - 4 : sbc[i], t2p);

                /* Add reset marker space if this is not the last strip and if
                 * we have multiple */
                if (stripcount > 1 && i != stripcount - 1)
                {
                    k = checkAdd64(k, 2, t2p);
                }
            }

            /* We only add DRI markers when there is more than 1 stripe */
            if (stripcount > 1)
            {
                k = checkAdd64(k, 6, t2p); /* for DRI marker of first strip */
            }

            k = checkAdd64(k, 2, t2p); /* for EOI marker after last strip */
            t2p_set_tiff_datasize(t2p, k);
            return;
        }
#endif
        (void)0;
    }
#ifdef JPEG_SUPPORT
    if (t2p->pdf_compression == T2P_COMPRESS_JPEG &&
        t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
    {
        k = checkMultiply64(TIFFNumberOfStrips(input),
                            (uint64_t)TIFFStripSize(input), t2p);
    }
    else
#endif
    {
        k = checkMultiply64((uint64_t)TIFFScanlineSize(input), t2p->tiff_length,
                            t2p);
        if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
        {
            k = checkMultiply64(k, t2p->tiff_samplesperpixel, t2p);
        }
    }
    if (k == 0)
    {
        /* Assume we had overflow inside TIFFScanlineSize */
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    t2p_set_tiff_datasize(t2p, k);
}

/*
        This function returns the necessary size of a data buffer to contain the
   raw or uncompressed image data from the input TIFF for a tile of a page.
*/

static void t2p_read_tiff_size_tile(T2P *t2p, TIFF *input, ttile_t tile)
{

    uint64_t *tbc = NULL;
    uint16_t edge = 0;
#ifdef JPEG_SUPPORT
    unsigned char *jpt;
#endif
    uint64_t k;

    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_right_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));
    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_bottom_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));

    if (t2p->pdf_transcode == T2P_TRANSCODE_RAW)
    {
        if (edge
#ifdef JPEG_SUPPORT
            && !(t2p->pdf_compression == T2P_COMPRESS_JPEG)
#endif
        )
        {
            t2p->tiff_datasize = TIFFTileSize(input);
            if (t2p->tiff_datasize == 0)
            {
                /* Assume we had overflow inside TIFFTileSize */
                t2p->t2p_error = T2P_ERR_ERROR;
            }
            return;
        }
        else
        {
            TIFFGetField(input, TIFFTAG_TILEBYTECOUNTS, &tbc);
            if (!tbc)
            {
                t2p->t2p_error = T2P_ERR_ERROR;
                t2p_set_tiff_datasize(t2p, 0);
                return;
            }
            k = tbc[tile];
#ifdef JPEG_SUPPORT
            if (t2p->tiff_compression == COMPRESSION_JPEG)
            {
                uint32_t count = 0;
                if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) !=
                        0 &&
                    count > 4)
                {
                    /* don't use EOI of header or SOI of tile */
                    k = checkAdd64(k, count - 2, t2p);
                }
            }
#endif
            t2p_set_tiff_datasize(t2p, k);
            return;
        }
    }
    k = (uint64_t)TIFFTileSize(input);
    if (t2p->tiff_planar == PLANARCONFIG_SEPARATE)
    {
        k = checkMultiply64(k, t2p->tiff_samplesperpixel, t2p);
    }
    if (k == 0)
    {
        /* Assume we had overflow inside TIFFTileSize */
        t2p->t2p_error = T2P_ERR_ERROR;
    }

    t2p_set_tiff_datasize(t2p, k);
}

/*
 * This functions returns a non-zero value when the tile is on the right edge
 * and does not have full imaged tile width.
 */

static int t2p_tile_is_right_edge(T2P_TILES tiles, ttile_t tile)
{

    if (((tile + 1) % tiles.tiles_tilecountx == 0) &&
        (tiles.tiles_edgetilewidth != 0))
    {
        return (1);
    }
    else
    {
        return (0);
    }
}

/*
 * This functions returns a non-zero value when the tile is on the bottom edge
 * and does not have full imaged tile length.
 */

static int t2p_tile_is_bottom_edge(T2P_TILES tiles, ttile_t tile)
{

    if (((tile + 1) > (tiles.tiles_tilecount - tiles.tiles_tilecountx)) &&
        (tiles.tiles_edgetilelength != 0))
    {
        return (1);
    }
    else
    {
        return (0);
    }
}

/*
 * This function returns a non-zero value when the tile is a right edge tile
 * or a bottom edge tile.
 */

/*
        This function returns a non-zero value when the tile is a right edge
   tile and a bottom edge tile.
*/

/*
        This function reads the raster image data from the input TIFF for an
   image and writes the data to the output PDF XObject image dictionary stream.
   It returns the amount written or zero on error.
*/

static tsize_t t2p_readwrite_pdf_image(T2P *t2p, TIFF *input, TIFF *output)
{

    tsize_t written = 0;
    unsigned char *buffer = NULL;
    unsigned char *samplebuffer = NULL;
    tsize_t bufferoffset = 0;
    tsize_t samplebufferoffset = 0;
    tsize_t read = 0;
    tstrip_t i = 0;
    tstrip_t j = 0;
    tstrip_t stripcount = 0;
    tsize_t stripsize = 0;
    tsize_t sepstripcount = 0;
    tsize_t sepstripsize = 0;
#ifdef JPEG_SUPPORT
    unsigned char *jpt;
    float *xfloatp;
    uint64_t *sbc;
    unsigned char *stripbuffer;
    tsize_t striplength = 0;
    uint64_t max_striplength = 0;
#endif /* ifdef JPEG_SUPPORT */
    const char mod[] = "t2p_readwrite_pdf_image()";
    tsize_t tsdummy = 0;
    (void)tsdummy;
    (void)mod; /* unused when no raw-transcodable codec is configured */

    /* Fail if prior error (in particular, can't trust tiff_datasize) */
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return (0);
    }

    if (t2p->pdf_transcode == T2P_TRANSCODE_RAW)
    {
#ifdef CCITT_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_G4)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for "
                          "t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawStrip(input, 0, (tdata_t)buffer,
                                 t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                _TIFFfree(buffer);
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                /*
                 * make sure is lsb-to-msb
                 * bit-endianness fill order
                 */
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif /* ifdef CCITT_SUPPORT */
#ifdef ZIP_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_ZIP)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawStrip(input, 0, (tdata_t)buffer,
                                 t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                _TIFFfree(buffer);
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif /* ifdef ZIP_SUPPORT */
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            uint32_t count = 0;
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);

            stripcount = TIFFNumberOfStrips(input);
            TIFFGetField(input, TIFFTAG_STRIPBYTECOUNTS, &sbc);
            for (i = 0; i < stripcount; i++)
            {
                if (sbc[i] > max_striplength)
                {
                    max_striplength = sbc[i];
                }
            }
            stripbuffer = NULL;
            if (max_striplength != 0)
            {
                stripbuffer =
                    (unsigned char *)_TIFFmalloc((tmsize_t)max_striplength);
            }
            if (stripbuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" PRIu64
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          max_striplength, TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(stripbuffer, 0, max_striplength);

            /* Write SOI marker */
            _TIFFmemcpy(buffer, jpeg_soi_marker, sizeof(jpeg_soi_marker));
            bufferoffset += (int)sizeof(jpeg_soi_marker);

            /* Inject an APP14 (Adobe) marker, which is needed to render JPEG
             * with raw 'R', 'G', 'B' components correctly in some viewers
             * such as Apple's Preview program, unless the image already
             * carries one, which is then copied from the first strip. */
            if (t2p->tiff_photometric == PHOTOMETRIC_RGB)
            {
                striplength =
                    TIFFReadRawStrip(input, 0, (tdata_t)stripbuffer, -1);
                if (striplength < 0)
                {
                    TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                    _TIFFfree(stripbuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                if (!t2p_jpeg_data_has_marker(stripbuffer, striplength, 0xee))
                {
                    _TIFFmemcpy(&(buffer[bufferoffset]), jpeg_app14_marker,
                                sizeof(jpeg_app14_marker));
                    bufferoffset += (int)sizeof(jpeg_app14_marker);
                }
            }

            if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) != 0 &&
                count > 4)
            {
                /* Check for SOI marker in JPEG tables */
                if (jpt[0] == 0xff && jpt[1] == 0xd8)
                {
                    /* Copy without SOI and EOI marker */
                    _TIFFmemcpy(&(buffer[bufferoffset]), &(jpt[2]), count - 4);
                    bufferoffset += count - 4;
                }
                else
                {
                    /* Copy without EOI marker */
                    _TIFFmemcpy(&(buffer[bufferoffset]), jpt, count - 2);
                    bufferoffset += count - 2;
                }
            }

            for (i = 0; i < stripcount; i++)
            {
                striplength =
                    TIFFReadRawStrip(input, i, (tdata_t)stripbuffer, -1);
                if (striplength < 0)
                {
                    TIFFError(TIFF2PDF_MODULE, "TIFFReadRawStrip() failed");
                    _TIFFfree(stripbuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                if (!t2p_process_jpeg_strip(stripbuffer, &striplength, buffer,
                                            t2p->tiff_datasize, &bufferoffset,
                                            i, stripcount, t2p->tiff_length))
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "Can't process JPEG data in input file %s",
                              TIFFFileName(input));
                    _TIFFfree(stripbuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
            }
            add_t2pWriteFile_check(output, buffer, bufferoffset, mod, tsdummy);
            add_t2pWriteFile_check(output, jpeg_eoi_marker,
                                   sizeof(jpeg_eoi_marker), mod, tsdummy);
            _TIFFfree(stripbuffer);
            _TIFFfree(buffer);
            return (bufferoffset);
        }
#endif /* ifdef JPEG_SUPPORT */
        (void)0;
    }

    if (t2p->pdf_sample == T2P_SAMPLE_NOTHING)
    {
        buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
        if (buffer == NULL)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't allocate %" TIFF_SSIZE_FORMAT
                      " bytes of memory for t2p_readwrite_pdf_image, %s",
                      t2p->tiff_datasize, TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        memset(buffer, 0, (size_t)t2p->tiff_datasize);
        stripsize = TIFFStripSize(input);
        stripcount = TIFFNumberOfStrips(input);
        for (i = 0; i < stripcount; i++)
        {
            if (bufferoffset >= t2p->tiff_datasize)
            {
                break; /* buffer is full */
            }
            read = TIFFReadEncodedStrip(
                input, i, (tdata_t)&buffer[bufferoffset],
                TIFFmin(stripsize, t2p->tiff_datasize - bufferoffset));
            if (read < 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error on decoding strip %" PRIu32 " of %s", i,
                          TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            bufferoffset += read;
        }
    }
    else
    {
        if (t2p->pdf_sample & T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG)
        {

            sepstripsize = TIFFStripSize(input);
            sepstripcount = TIFFNumberOfStrips(input);

            stripsize = _TIFFMultiplySSize(input, sepstripsize,
                                           t2p->tiff_samplesperpixel,
                                           "separate strip buffer size");
            if (stripsize == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing separate strip buffer "
                          "size for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            stripcount = _TIFFCastSSizeToUInt32(sepstripcount /
                                                    t2p->tiff_samplesperpixel,
                                                "t2p_readwrite_pdf_image");

            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            samplebuffer = (unsigned char *)_TIFFmalloc(stripsize);
            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            for (i = 0; i < stripcount; i++)
            {
                samplebufferoffset = 0;
                for (j = 0; j < t2p->tiff_samplesperpixel; j++)
                {
                    uint64_t sampleoffset64 = _TIFFMultiply64(
                        input, j, stripcount, "separate strip index");
                    uint64_t stripindex64 = _TIFFAdd64(input, sampleoffset64, i,
                                                       "separate strip index");
                    tstrip_t stripindex = _TIFFCastUInt64ToUInt32(
                        input, stripindex64, "separate strip index");
                    if ((sampleoffset64 == 0 && j != 0 && stripcount != 0) ||
                        (stripindex64 == 0 &&
                         (sampleoffset64 != 0 || i != 0)) ||
                        (stripindex == 0 && stripindex64 != 0))
                    {
                        t2p->t2p_error = T2P_ERR_ERROR;
                        _TIFFfree(samplebuffer);
                        _TIFFfree(buffer);
                        return (0);
                    }
                    if (samplebufferoffset >= stripsize)
                    {
                        break; /* sample buffer is full */
                    }
                    read = TIFFReadEncodedStrip(
                        input, stripindex,
                        (tdata_t) & (samplebuffer[samplebufferoffset]),
                        TIFFmin(sepstripsize, stripsize - samplebufferoffset));
                    if (read < 0)
                    {
                        TIFFError(TIFF2PDF_MODULE,
                                  "Error on decoding strip %" PRIu32 " of %s",
                                  stripindex, TIFFFileName(input));
                        t2p->t2p_error = T2P_ERR_ERROR;
                        _TIFFfree(samplebuffer);
                        _TIFFfree(buffer);
                        return (0);
                    }
                    samplebufferoffset += read;
                }
                t2p_sample_planar_separate_to_contig(
                    t2p, &(buffer[bufferoffset]), samplebuffer,
                    samplebufferoffset);
                bufferoffset += samplebufferoffset;
            }
            _TIFFfree(samplebuffer);
            goto dataready;
        }

        buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
        if (buffer == NULL)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't allocate %" TIFF_SSIZE_FORMAT
                      " bytes of memory for t2p_readwrite_pdf_image, %s",
                      t2p->tiff_datasize, TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        memset(buffer, 0, (size_t)t2p->tiff_datasize);
        stripsize = TIFFStripSize(input);
        /* t2p_read_rgba_file_order() below decodes YCbCr images itself.
         * Decoding their strips here as well would fail when the image
         * length is not a multiple of the vertical subsampling: the buffer
         * holds whole rows, but the last strip ends in a whole block row. */
        stripcount = (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
                         ? 0
                         : TIFFNumberOfStrips(input);
        for (i = 0; i < stripcount; i++)
        {
            if (bufferoffset >= t2p->tiff_datasize)
            {
                break; /* buffer is full */
            }
            read = TIFFReadEncodedStrip(
                input, i, (tdata_t)&buffer[bufferoffset],
                TIFFmin(stripsize, t2p->tiff_datasize - bufferoffset));
            if (read < 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error on decoding strip %" PRIu32 " of %s", i,
                          TIFFFileName(input));
                _TIFFfree(samplebuffer);
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            bufferoffset += read;
        }

        if (t2p->pdf_sample & T2P_SAMPLE_REALIZE_PALETTE)
        {
            tmsize_t new_size = TIFFSafeMultiply(tmsize_t, t2p->tiff_datasize,
                                                 t2p->tiff_samplesperpixel);

            if (new_size == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow while expanding palette for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }

            samplebuffer =
                (unsigned char *)_TIFFrealloc((tdata_t)buffer, new_size);

            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            else
            {
                buffer = samplebuffer;
                t2p->tiff_datasize *= t2p->tiff_samplesperpixel;
            }
            t2p_sample_realize_palette(t2p, buffer);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "sample count");
            uint32_t samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgba_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBAA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "sample count");
            uint32_t samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgbaa_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "RGBA raster size");
            uint64_t raster_size64;
            uint32_t samplecount;
            tmsize_t raster_size;

            if (samplecount64 == 0)
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Integer overflow while allocating RGBA raster for %s",
                    TIFFFileName(input));

                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            raster_size64 = _TIFFMultiply64(
                input, samplecount64, sizeof(uint32_t), "RGBA raster size");
            samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            raster_size = _TIFFCastUInt64ToSSize(input, raster_size64,
                                                 "RGBA raster size");
            if (raster_size64 == 0 || samplecount == 0 || raster_size == 0)
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Integer overflow while allocating RGBA raster for %s",
                    TIFFFileName(input));

                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }

            samplebuffer =
                (unsigned char *)_TIFFrealloc((tdata_t)buffer, raster_size);
            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory for t2p_readwrite_pdf_image, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            else
            {
                buffer = samplebuffer;
            }
            /* The strips are not decoded beforehand, so this is the only
             * check of their data. */
            if (!t2p_read_rgba_file_order(t2p, input,
                                          /* reallocated above */
                                          TIFF_ALIGNED_CAST(uint32_t *, buffer),
                                          0, 0, t2p->tiff_width,
                                          t2p->tiff_length))
            {
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_abgr_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_width, t2p->tiff_length, "sample count");
            uint32_t samplecount =
                _TIFFCastUInt64ToUInt32(input, samplecount64, "sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_lab_signed_to_unsigned((tdata_t)buffer, samplecount);
        }
    }

dataready:

    t2p_disable(output);
    TIFFSetField(output, TIFFTAG_PHOTOMETRIC, t2p->tiff_photometric);
    TIFFSetField(output, TIFFTAG_BITSPERSAMPLE, t2p->tiff_bitspersample);
    TIFFSetField(output, TIFFTAG_SAMPLESPERPIXEL, t2p->tiff_samplesperpixel);
    TIFFSetField(output, TIFFTAG_IMAGEWIDTH, t2p->tiff_width);
    TIFFSetField(output, TIFFTAG_IMAGELENGTH, t2p->tiff_length);
    TIFFSetField(output, TIFFTAG_ROWSPERSTRIP, t2p->tiff_length);
    TIFFSetField(output, TIFFTAG_PLANARCONFIG, t2p->tiff_planar);
    TIFFSetField(output, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

    switch (t2p->pdf_compression)
    {
        case T2P_COMPRESS_NONE:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
            break;
#ifdef CCITT_SUPPORT
        case T2P_COMPRESS_G4:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
            break;
#endif /* ifdef CCITT_SUPPORT */
#ifdef JPEG_SUPPORT
        case T2P_COMPRESS_JPEG:
            if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
            {
                /* Keep the chroma resolution of YCbCr input re-encoded
                 * from RGB, which would be subsampled 2x2 by default, where
                 * TIFF and libjpeg allow it. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
            }
            if (t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
            {
                /* YCbCr re-encoded from its samples, which
                 * t2p_ycbcr_raw_reencodable() allows.  Separate-plane
                 * YCbCr also comes here, with a subsampling that libtiff
                 * does not check, so check it again. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
                if (TIFFGetField(input, TIFFTAG_REFERENCEBLACKWHITE,
                                 &xfloatp) != 0)
                {
                    TIFFSetField(output, TIFFTAG_REFERENCEBLACKWHITE, xfloatp);
                }
            }
            if (TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_JPEG) ==
                0)
            {
                TIFFError(
                    TIFF2PDF_MODULE,
                    "Unable to use JPEG compression for input %s and output %s",
                    TIFFFileName(input), TIFFFileName(output));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            TIFFSetField(output, TIFFTAG_JPEGTABLESMODE, 0);

            if (t2p->pdf_colorspace & (T2P_CS_RGB | T2P_CS_LAB))
            {
                TIFFSetField(output, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
                if (t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RGB);
                }
                else
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RAW);
                }
            }
            if (t2p->pdf_colorspace & T2P_CS_GRAY)
            {
                (void)0;
            }
            if (t2p->pdf_colorspace & T2P_CS_CMYK)
            {
                (void)0;
            }
            if (t2p->pdf_defaultcompressionquality != 0)
            {
                TIFFSetField(output, TIFFTAG_JPEGQUALITY,
                             t2p->pdf_defaultcompressionquality);
            }

            break;
#endif /* ifdef JPEG_SUPPORT */
#ifdef ZIP_SUPPORT
        case T2P_COMPRESS_ZIP:
            TIFFSetField(output, TIFFTAG_COMPRESSION,
                         COMPRESSION_ADOBE_DEFLATE);
            if (t2p->pdf_defaultcompressionquality % 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_PREDICTOR,
                             t2p->pdf_defaultcompressionquality % 100);
            }
            if (t2p->pdf_defaultcompressionquality / 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_ZIPQUALITY,
                             (t2p->pdf_defaultcompressionquality / 100));
            }
            break;
#endif /* ifdef ZIP_SUPPORT */
        default:
            break;
    }

    t2p_enable(output);
    t2p->outputwritten = 0;
#ifdef JPEG_SUPPORT
    if (t2p->pdf_compression == T2P_COMPRESS_JPEG &&
        t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
    {
        tmsize_t write_size = _TIFFMultiplySSize(output, stripsize, stripcount,
                                                 "JPEG strip buffer size");
        if (write_size == 0)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Integer overflow computing JPEG strip buffer size");
            if (buffer != NULL)
            {
                _TIFFfree(buffer);
            }
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        bufferoffset =
            TIFFWriteEncodedStrip(output, (tstrip_t)0, buffer, write_size);
    }
    else
#endif /* ifdef JPEG_SUPPORT */
    {
        bufferoffset = TIFFWriteEncodedStrip(output, (tstrip_t)0, buffer,
                                             t2p->tiff_datasize);
    }
    if (buffer != NULL)
    {
        _TIFFfree(buffer);
        buffer = NULL;
    }

    if (bufferoffset == (tsize_t)-1)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Error writing encoded strip to output PDF %s",
                  TIFFFileName(output));
        t2p->t2p_error = T2P_ERR_ERROR;
        return (0);
    }

    written = t2p->outputwritten;
    return (written);
}

/*
 * This function reads the @width by @length area at column @col and row
 * @row of the image into @raster as ABGR with the RGBA interface, in the
 * order of the file: the page applies the TIFF orientation
 * (t2p_compose_pdf_page()), so it must not be applied here as well.  The
 * callers check that @col and @row are at most INT_MAX.  It stops at the
 * first decoding error.  It returns 1 on success, and 0 after reporting an
 * error.
 */

static int t2p_read_rgba_file_order(T2P *t2p, TIFF *input, uint32_t *raster,
                                    uint32_t col, uint32_t row, uint32_t width,
                                    uint32_t length)
{
    TIFFRGBAImage img;
    char emsg[1024] = "";
    int ok;

    if (!TIFFRGBAImageBegin(&img, input, 1, emsg))
    {
        TIFFError(TIFF2PDF_MODULE, "Can't convert %s to RGB: %s",
                  TIFFFileName(input), emsg);
        t2p->t2p_error = T2P_ERR_ERROR;
        return 0;
    }
    img.req_orientation = img.orientation;
    img.col_offset = (int)col;
    img.row_offset = (int)row;
    ok = TIFFRGBAImageGet(&img, raster, width, length);
    TIFFRGBAImageEnd(&img);
    if (!ok)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't convert %s to RGB at column %" PRIu32 ", row %" PRIu32,
                  TIFFFileName(input), col, row);
        t2p->t2p_error = T2P_ERR_ERROR;
    }
    return ok;
}

/*
 * This function decodes tile @tile of a YCbCr image to RGB with
 * t2p_read_rgba_file_order().  It returns a buffer holding the part of
 * the tile inside the image, cropped at the right and bottom edges, in the
 * order of the file, and sets t2p->tiff_datasize to its size.  It returns
 * NULL on error.
 */

static unsigned char *t2p_read_tile_ycbcr_to_rgb(T2P *t2p, TIFF *input,
                                                 ttile_t tile)
{
    const T2P_TILES *tiles = &t2p->tiff_tiles[t2p->pdf_page];
    uint64_t col64;
    uint64_t row64;
    uint32_t width;
    uint32_t length;
    uint64_t samplecount64;
    uint64_t raster_size64;
    tmsize_t raster_size;
    uint32_t samplecount;
    uint32_t *raster;

    if (tiles->tiles_tilecountx == 0 || tiles->tiles_tilewidth == 0 ||
        tiles->tiles_tilelength == 0)
    {
        TIFFError(TIFF2PDF_MODULE, "Invalid tile geometry in %s",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    col64 = (uint64_t)(tile % tiles->tiles_tilecountx) * tiles->tiles_tilewidth;
    row64 =
        (uint64_t)(tile / tiles->tiles_tilecountx) * tiles->tiles_tilelength;
    if (col64 >= t2p->tiff_width || row64 >= t2p->tiff_length ||
        col64 > INT_MAX || row64 > INT_MAX)
    {
        TIFFError(TIFF2PDF_MODULE, "Tile %" PRIu32 " is outside %s", tile,
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    width = (uint32_t)TIFFmin(tiles->tiles_tilewidth,
                              (uint64_t)t2p->tiff_width - col64);
    length = (uint32_t)TIFFmin(tiles->tiles_tilelength,
                               (uint64_t)t2p->tiff_length - row64);

    samplecount64 =
        _TIFFMultiply64(input, width, length, "RGBA tile raster size");
    raster_size64 = _TIFFMultiply64(input, samplecount64, sizeof(uint32_t),
                                    "RGBA tile raster size");
    samplecount =
        _TIFFCastUInt64ToUInt32(input, samplecount64, "tile sample count");
    raster_size =
        _TIFFCastUInt64ToSSize(input, raster_size64, "RGBA tile raster size");
    if (samplecount == 0 || raster_size == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow while allocating RGBA tile raster for %s",
                  TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    raster = (uint32_t *)_TIFFmalloc(raster_size);
    if (raster == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SSIZE_FORMAT
                  " bytes of memory for t2p_read_tile_ycbcr_to_rgb, %s",
                  raster_size, TIFFFileName(input));
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }

    /* The tile is not decoded otherwise, so this is the only check of its
     * data. */
    if (!t2p_read_rgba_file_order(t2p, input, raster, (uint32_t)col64,
                                  (uint32_t)row64, width, length))
    {
        _TIFFfree(raster);
        return NULL;
    }

    t2p->tiff_datasize = t2p_sample_abgr_to_rgb((tdata_t)raster, samplecount);
    if (t2p->tiff_datasize == 0)
    {
        _TIFFfree(raster);
        t2p->t2p_error = T2P_ERR_ERROR;
        return NULL;
    }
    return (unsigned char *)raster;
}

/*
 * This function reads the raster image data from the input TIFF for an image
 * tile and writes the data to the output PDF XObject image dictionary stream
 * for the tile.  It returns the amount written or zero on error.
 */

static tsize_t t2p_readwrite_pdf_image_tile(T2P *t2p, TIFF *input, TIFF *output,
                                            ttile_t tile)
{

    uint16_t edge = 0;
    tsize_t written = 0;
    unsigned char *buffer = NULL;
    tsize_t bufferoffset = 0;
    unsigned char *samplebuffer = NULL;
    tsize_t samplebufferoffset = 0;
    tsize_t read = 0;
    uint16_t i = 0;
    ttile_t tilecount = 0;
    /* tsize_t tilesize=0; */
    ttile_t septilecount = 0;
    tsize_t septilesize = 0;
#ifdef JPEG_SUPPORT
    unsigned char *jpt;
    float *xfloatp;
    tmsize_t xint = 0;
#endif
    const char mod[] = "t2p_readwrite_pdf_image_tile()";
    tsize_t tsdummy = 0;
    (void)tsdummy;
    (void)mod; /* unused when no raw-transcodable codec is configured */

    /* Fail if prior error (in particular, can't trust tiff_datasize) */
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return (0);
    }

    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_right_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));
    edge = (uint16_t)(edge | (unsigned int)t2p_tile_is_bottom_edge(
                                 t2p->tiff_tiles[t2p->pdf_page], tile));

    if ((t2p->pdf_transcode == T2P_TRANSCODE_RAW) &&
        ((edge == 0)
#ifdef JPEG_SUPPORT
         || (t2p->pdf_compression == T2P_COMPRESS_JPEG)
#endif
             ))
    {
#ifdef CCITT_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_G4)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawTile(input, tile, (tdata_t)buffer,
                                t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawTile() failed");
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif
#ifdef ZIP_SUPPORT
        if (t2p->pdf_compression == T2P_COMPRESS_ZIP)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFReadRawTile(input, tile, (tdata_t)buffer,
                                t2p->tiff_datasize) < 0)
            {
                TIFFError(TIFF2PDF_MODULE, "TIFFReadRawTile() failed");
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            if (t2p->tiff_fillorder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(buffer, t2p->tiff_datasize);
            }
            add_t2pWriteFile_check(output, buffer, t2p->tiff_datasize, mod,
                                   tsdummy);
            _TIFFfree(buffer);
            return (t2p->tiff_datasize);
        }
#endif
#ifdef JPEG_SUPPORT
        if (t2p->tiff_compression == COMPRESSION_JPEG)
        {
            unsigned char table_end[2];
            uint32_t count = 0;
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            if (TIFFGetField(input, TIFFTAG_JPEGTABLES, &count, &jpt) != 0 &&
                count > 4)
            {
                tsize_t retTIFFReadRawTile;
                /* Ignore EOI marker of JpegTables */
                _TIFFmemcpy(buffer, jpt, count - 2);
                bufferoffset += count - 2;
                /* Store last 2 bytes of the JpegTables */
                table_end[0] = buffer[bufferoffset - 2];
                table_end[1] = buffer[bufferoffset - 1];
                xint = bufferoffset;
                bufferoffset -= 2;
                retTIFFReadRawTile = TIFFReadRawTile(
                    input, tile, (tdata_t) & ((buffer)[bufferoffset]), -1);
                if (retTIFFReadRawTile < 0)
                {
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                bufferoffset += retTIFFReadRawTile;
                /* Overwrite SOI marker of image scan with previously */
                /* saved end of JpegTables */
                buffer[xint - 2] = table_end[0];
                buffer[xint - 1] = table_end[1];
            }
            else
            {
                /* Without JPEGTables, the tile holds its own tables
                 * (JPEGTABLESMODE 0), and is a whole JPEG stream. */
                bufferoffset = TIFFReadRawTile(input, tile, (tdata_t)buffer,
                                               t2p->tiff_datasize);
                if (bufferoffset < 0)
                {
                    TIFFError(TIFF2PDF_MODULE, "TIFFReadRawTile() failed");
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
            }
            add_t2pWriteFile_check(output, buffer, bufferoffset, mod, tsdummy);
            _TIFFfree(buffer);
            return (bufferoffset);
        }
#endif
        (void)0;
    }

    if (t2p->pdf_sample == T2P_SAMPLE_NOTHING)
    {
        buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
        if (buffer == NULL)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Can't allocate %" TIFF_SSIZE_FORMAT
                      " bytes of memory for "
                      "t2p_readwrite_pdf_image_tile, %s",
                      t2p->tiff_datasize, TIFFFileName(input));
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
        memset(buffer, 0, (size_t)t2p->tiff_datasize);

        read = TIFFReadEncodedTile(input, tile, (tdata_t)&buffer[bufferoffset],
                                   t2p->tiff_datasize);
        if (read == -1)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Error on decoding tile %" PRIu32 " of %s", tile,
                      TIFFFileName(input));
            _TIFFfree(buffer);
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
    }
    else
    {

        if (t2p->pdf_sample == T2P_SAMPLE_PLANAR_SEPARATE_TO_CONTIG)
        {
            septilesize = TIFFTileSize(input);
            septilecount = TIFFNumberOfTiles(input);
            /* tilesize=septilesize*t2p->tiff_samplesperpixel; */
            tilecount = septilecount / t2p->tiff_samplesperpixel;
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            samplebuffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (samplebuffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(samplebuffer, 0, (size_t)t2p->tiff_datasize);
            samplebufferoffset = 0;
            for (i = 0; i < t2p->tiff_samplesperpixel; i++)
            {
                uint64_t sampleoffset64 =
                    _TIFFMultiply64(input, i, tilecount, "separate tile index");
                uint64_t tileindex64 = _TIFFAdd64(input, sampleoffset64, tile,
                                                  "separate tile index");
                ttile_t tileindex = _TIFFCastUInt64ToUInt32(
                    input, tileindex64, "separate tile index");
                if ((sampleoffset64 == 0 && i != 0 && tilecount != 0) ||
                    (tileindex64 == 0 && (sampleoffset64 != 0 || tile != 0)) ||
                    (tileindex == 0 && tileindex64 != 0))
                {
                    _TIFFfree(samplebuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                read = TIFFReadEncodedTile(
                    input, tileindex,
                    (tdata_t) & (samplebuffer[samplebufferoffset]),
                    septilesize);
                if (read == -1)
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "Error on decoding tile %" PRIu32 " of %s",
                              tileindex, TIFFFileName(input));
                    _TIFFfree(samplebuffer);
                    _TIFFfree(buffer);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                samplebufferoffset += read;
            }
            t2p_sample_planar_separate_to_contig(
                t2p, &(buffer[bufferoffset]), samplebuffer, samplebufferoffset);
            bufferoffset += samplebufferoffset;
            _TIFFfree(samplebuffer);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
        {
            buffer = t2p_read_tile_ycbcr_to_rgb(t2p, input, tile);
            if (buffer == NULL)
            {
                return (0);
            }
        }

        if (buffer == NULL)
        {
            buffer = (unsigned char *)_TIFFmalloc(t2p->tiff_datasize);
            if (buffer == NULL)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Can't allocate %" TIFF_SSIZE_FORMAT
                          " bytes of memory "
                          "for t2p_readwrite_pdf_image_tile, %s",
                          t2p->tiff_datasize, TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            memset(buffer, 0, (size_t)t2p->tiff_datasize);
            read =
                TIFFReadEncodedTile(input, tile, (tdata_t)&buffer[bufferoffset],
                                    t2p->tiff_datasize);
            if (read == -1)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Error on decoding tile %" PRIu32 " of %s", tile,
                          TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength,
                "tile sample count");
            uint32_t samplecount = _TIFFCastUInt64ToUInt32(input, samplecount64,
                                                           "tile sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing tile sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgba_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_RGBAA_TO_RGB)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength,
                "tile sample count");
            uint32_t samplecount = _TIFFCastUInt64ToUInt32(input, samplecount64,
                                                           "tile sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing tile sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_rgbaa_to_rgb((tdata_t)buffer, samplecount);
        }

        if (t2p->pdf_sample & T2P_SAMPLE_LAB_SIGNED_TO_UNSIGNED)
        {
            uint64_t samplecount64 = _TIFFMultiply64(
                input, t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength,
                "tile sample count");
            uint32_t samplecount = _TIFFCastUInt64ToUInt32(input, samplecount64,
                                                           "tile sample count");
            if (samplecount64 == 0 || samplecount == 0)
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow computing tile sample count for %s",
                          TIFFFileName(input));
                t2p->t2p_error = T2P_ERR_ERROR;
                _TIFFfree(buffer);
                return (0);
            }
            t2p->tiff_datasize =
                t2p_sample_lab_signed_to_unsigned((tdata_t)buffer, samplecount);
        }
    }

    /* t2p_read_tile_ycbcr_to_rgb() returns edge tiles already cropped. */
    if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile) != 0 &&
        t2p->tiff_photometric == PHOTOMETRIC_YCBCR &&
        t2p->tiff_planar == PLANARCONFIG_CONTIG &&
        !(t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB))
    {
        /* The packed samples of contiguous YCbCr are blocks of hor x ver
         * luma samples followed by Cb and Cr, a row of blocks at a time
         * (TIFFVTileSize() of ver rows), so crop whole blocks: keep the
         * first edgetilewidth / hor blocks of each row, rounded up.  The JPEG
         * raw encoder pads the last MCU by replication, as for a strip of
         * that width (#1213). */
        uint16_t hor = 1, ver = 1;
        const T2P_TILES *tiles = &t2p->tiff_tiles[t2p->pdf_page];
        TIFFGetFieldDefaulted(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver);
        if (hor == 0 || ver == 0 || tiles->tiles_tilewidth % hor != 0 ||
            tiles->tiles_tilelength % ver != 0 ||
            !t2p_tile_collapse_left(
                buffer, TIFFVTileSize(input, ver), tiles->tiles_tilewidth / hor,
                (tiles->tiles_edgetilewidth + hor - 1) / hor,
                tiles->tiles_tilelength / ver))
        {
            TIFFError(TIFF2PDF_MODULE, "Can't crop tile %" PRIu32 " of %s",
                      tile, TIFFFileName(input));
            _TIFFfree(buffer);
            t2p->t2p_error = T2P_ERR_ERROR;
            return (0);
        }
    }
    else if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile) !=
                 0 &&
             !(t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB))
    {
        if ((uint64_t)t2p->tiff_datasize <
            (uint64_t)TIFFTileRowSize(input) *
                (uint64_t)t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength)
        {
            /* we don't know how to handle PLANARCONFIG_CONTIG,
             * PHOTOMETRIC_YCBCR with 3 samples per pixel */
            TIFFWarning(TIFF2PDF_MODULE,
                        "Don't know how to collapse tile to the left");
        }
        else
        {
            if (!t2p_tile_collapse_left(
                    buffer, TIFFTileRowSize(input),
                    t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth,
                    t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilewidth,
                    t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Integer overflow while collapsing tile for %s",
                          TIFFFileName(input));
                _TIFFfree(buffer);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
        }
    }

    t2p_disable(output);
    /* A tile converted from YCbCr holds RGB, which is not subsampled. */
    TIFFSetField(output, TIFFTAG_PHOTOMETRIC,
                 (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
                     ? PHOTOMETRIC_RGB
                     : t2p->tiff_photometric);
    TIFFSetField(output, TIFFTAG_BITSPERSAMPLE, t2p->tiff_bitspersample);
    TIFFSetField(output, TIFFTAG_SAMPLESPERPIXEL, t2p->tiff_samplesperpixel);
    if (t2p_tile_is_right_edge(t2p->tiff_tiles[t2p->pdf_page], tile) == 0)
    {
        TIFFSetField(output, TIFFTAG_IMAGEWIDTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_tilewidth);
    }
    else
    {
        TIFFSetField(output, TIFFTAG_IMAGEWIDTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilewidth);
    }
    if (t2p_tile_is_bottom_edge(t2p->tiff_tiles[t2p->pdf_page], tile) == 0)
    {
        TIFFSetField(output, TIFFTAG_IMAGELENGTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength);
        TIFFSetField(output, TIFFTAG_ROWSPERSTRIP,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_tilelength);
    }
    else
    {
        TIFFSetField(output, TIFFTAG_IMAGELENGTH,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilelength);
        TIFFSetField(output, TIFFTAG_ROWSPERSTRIP,
                     t2p->tiff_tiles[t2p->pdf_page].tiles_edgetilelength);
    }
    TIFFSetField(output, TIFFTAG_PLANARCONFIG, t2p->tiff_planar);
    TIFFSetField(output, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

    switch (t2p->pdf_compression)
    {
        case T2P_COMPRESS_NONE:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
            break;
#ifdef CCITT_SUPPORT
        case T2P_COMPRESS_G4:
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_CCITTFAX4);
            break;
#endif
#ifdef JPEG_SUPPORT
        case T2P_COMPRESS_JPEG:
            if (t2p->pdf_sample & T2P_SAMPLE_YCBCR_TO_RGB)
            {
                /* Keep the chroma resolution of YCbCr input re-encoded
                 * from RGB, which would be subsampled 2x2 by default, where
                 * TIFF and libjpeg allow it. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
            }
            if (t2p->tiff_photometric == PHOTOMETRIC_YCBCR)
            {
                /* YCbCr re-encoded from its samples, which
                 * t2p_ycbcr_raw_reencodable() allows.  Separate-plane
                 * YCbCr also comes here, with a subsampling that libtiff
                 * does not check, so check it again. */
                uint16_t hor = 0, ver = 0;
                if (TIFFGetField(input, TIFFTAG_YCBCRSUBSAMPLING, &hor, &ver) !=
                        0 &&
                    t2p_jpeg_subsampling_ok(hor, ver))
                {
                    TIFFSetField(output, TIFFTAG_YCBCRSUBSAMPLING, hor, ver);
                }
                if (TIFFGetField(input, TIFFTAG_REFERENCEBLACKWHITE,
                                 &xfloatp) != 0)
                {
                    TIFFSetField(output, TIFFTAG_REFERENCEBLACKWHITE, xfloatp);
                }
            }
            TIFFSetField(output, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
            TIFFSetField(output, TIFFTAG_JPEGTABLESMODE,
                         0); /* JPEGTABLESMODE_NONE */
            if (t2p->pdf_colorspace & (T2P_CS_RGB | T2P_CS_LAB))
            {
                TIFFSetField(output, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR);
                if (t2p->tiff_photometric != PHOTOMETRIC_YCBCR)
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RGB);
                }
                else
                {
                    TIFFSetField(output, TIFFTAG_JPEGCOLORMODE,
                                 JPEGCOLORMODE_RAW);
                }
            }
            if (t2p->pdf_colorspace & T2P_CS_GRAY)
            {
                (void)0;
            }
            if (t2p->pdf_colorspace & T2P_CS_CMYK)
            {
                (void)0;
            }
            if (t2p->pdf_defaultcompressionquality != 0)
            {
                TIFFSetField(output, TIFFTAG_JPEGQUALITY,
                             t2p->pdf_defaultcompressionquality);
            }
            break;
#endif
#ifdef ZIP_SUPPORT
        case T2P_COMPRESS_ZIP:
            TIFFSetField(output, TIFFTAG_COMPRESSION,
                         COMPRESSION_ADOBE_DEFLATE);
            if (t2p->pdf_defaultcompressionquality % 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_PREDICTOR,
                             t2p->pdf_defaultcompressionquality % 100);
            }
            if (t2p->pdf_defaultcompressionquality / 100 != 0)
            {
                TIFFSetField(output, TIFFTAG_ZIPQUALITY,
                             (t2p->pdf_defaultcompressionquality / 100));
            }
            break;
#endif
        default:
            break;
    }

    if (TIFFStripSize(output) > t2p->tiff_datasize)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Size mismatch input %" PRId64 ", output %" PRId64,
                  (int64_t)t2p->tiff_datasize, (int64_t)TIFFStripSize(output));
        _TIFFfree(buffer);
        t2p->t2p_error = T2P_ERR_ERROR;
        return (0);
    }
    t2p_enable(output);
    t2p->outputwritten = 0;
    bufferoffset = TIFFWriteEncodedStrip(output, (tstrip_t)0, buffer,
                                         TIFFStripSize(output));
    if (buffer != NULL)
    {
        _TIFFfree(buffer);
        buffer = NULL;
    }
    if (bufferoffset == -1)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Error writing encoded tile to output PDF %s",
                  TIFFFileName(output));
        t2p->t2p_error = T2P_ERR_ERROR;
        return (0);
    }

    written = t2p->outputwritten;

    return (written);
}

#ifdef JPEG_SUPPORT
static int t2p_process_jpeg_strip(unsigned char *strip, tsize_t *striplength,
                                  unsigned char *buffer, tsize_t buffersize,
                                  tsize_t *bufferoffset, tstrip_t no,
                                  tstrip_t stripes, uint32_t height)
{

    tsize_t i = 0;

    while (i < *striplength)
    {
        tsize_t datalen;
        uint16_t v_samp;
        uint16_t h_samp;
        uint32_t image_width;
        uint32_t image_height;
        int j;
        int ncomp;

        /* marker header: one or more FFs */
        if (strip[i] != 0xff)
        {
            return (0);
        }
        i++;
        while (i < *striplength && strip[i] == 0xff)
        {
            i++;
        }
        if (i >= *striplength)
        {
            return (0);
        }
        /* SOI is the only pre-SOS marker without a length word */
        if (strip[i] == 0xd8)
        {
            datalen = 0;
        }
        else
        {
            if ((*striplength - i) <= 2)
            {
                return (0);
            }
            datalen = (strip[i + 1] << 8) | strip[i + 2];
            if (datalen < 2 || datalen >= (*striplength - i))
            {
                return (0);
            }
        }
        switch (strip[i])
        {
            case 0xd8: /* SOI - start of image */
                /* Don't copy SOI, it's already in the Jpeg tables or added
                 * manually. */
                break;
            case 0xdd: /* DRI - define restart interval, for images that are
                        * not striped but already have restart markers */
                /* For a striped image our own DRI marker, inserted after the
                 * SOF, governs instead; existing restart markers in the
                 * entropy-coded data are rejected below. */
                if (stripes > 1)
                {
                    break;
                }
                TIFF_FALLTHROUGH;
            case 0xfe: /* COM - comment */
            case 0xe0: /* APP0 - application 0 (default header) */
            case 0xee: /* APP14 - application 14 (Adobe) */
                /* Only insert these markers for the first strip. */
                /* They would be invalid if inserted after the SOF. */
                if (no == 0)
                {
                    if (*bufferoffset + datalen + 2 > buffersize)
                    {
                        return (0);
                    }
                    _TIFFmemcpy(&(buffer[*bufferoffset]), &(strip[i - 1]),
                                datalen + 2);
                    *bufferoffset += datalen + 2;
                }
                break;
            case 0xc0: /* SOF0 */
            case 0xc1: /* SOF1 */
            case 0xc3: /* SOF3 */
            case 0xc9: /* SOF9 */
            case 0xca: /* SOF10 */
                /* Only insert SOF marker for first stripe */
                /* You can't have multiple SOF's */
                if (no == 0)
                {
                    if (*bufferoffset + datalen + 2 + 6 > buffersize)
                    {
                        return (0);
                    }
                    _TIFFmemcpy(&(buffer[*bufferoffset]), &(strip[i - 1]),
                                datalen + 2);
                    if (*bufferoffset + 9 >= buffersize)
                    {
                        return (0);
                    }
                    ncomp = buffer[*bufferoffset + 9];
                    if (ncomp < 1 || ncomp > 4)
                    {
                        return (0);
                    }
                    v_samp = 1;
                    h_samp = 1;
                    if (*bufferoffset + 11 + 3 * (tmsize_t)(ncomp - 1) >=
                        buffersize)
                    {
                        return (0);
                    }
                    for (j = 0; j < ncomp; j++)
                    {
                        uint16_t samp =
                            buffer[*bufferoffset + 11 + (3 * (tmsize_t)j)];
                        if ((samp >> 4) > h_samp)
                        {
                            h_samp = (samp >> 4);
                        }
                        if ((samp & 0x0f) > v_samp)
                        {
                            v_samp = (samp & 0x0f);
                        }
                    }

                    /* Get the strip height and the image width from the SOF,
                     * to be used for the restart interval in the DRI.  The
                     * height must be read before it is overwritten below. */
                    image_height = (uint32_t)((buffer[*bufferoffset + 5] << 8) |
                                              buffer[*bufferoffset + 6]);
                    image_width = (uint32_t)((buffer[*bufferoffset + 7] << 8) |
                                             buffer[*bufferoffset + 8]);

                    /* Overwrite the height in the SOF, which holds the height
                     * of a single strip, with the height of the whole image.
                     * The SOF height field is 16 bits wide. */
                    if (height > 65535)
                    {
                        return (0);
                    }
                    buffer[*bufferoffset + 5] =
                        (unsigned char)((height >> 8) & 0xff);
                    buffer[*bufferoffset + 6] = (unsigned char)(height & 0xff);

                    *bufferoffset += datalen + 2;

                    /* Only insert a DRI marker when the image has multiple
                     * strips; this is to prevent breaking images with only 1
                     * strip. */
                    if (stripes > 1)
                    {
                        /* The MCU dimensions in pixels */
                        uint32_t mcu_width_pixels = (uint32_t)h_samp * 8;
                        uint32_t mcu_height_pixels = (uint32_t)v_samp * 8;

                        /* The MCUs per row, rounded up */
                        uint32_t mcus_per_row =
                            (image_width + mcu_width_pixels - 1) /
                            mcu_width_pixels;

                        /* The number of MCU rows within a single strip,
                         * rounded up */
                        uint32_t mcu_rows_in_strip =
                            (image_height + mcu_height_pixels - 1) /
                            mcu_height_pixels;

                        /* The total number of MCUs per strip, which is the
                         * restart interval */
                        uint32_t restart_interval =
                            mcus_per_row * mcu_rows_in_strip;

                        /* The restart interval must fit into the 16-bit
                         * field of the DRI marker.  t2p_read_tiff_data()
                         * avoids raw passthrough for images where it cannot,
                         * so this is only reached if the SOF disagrees with
                         * the TIFF tags. */
                        if (restart_interval == 0 || restart_interval > 65535)
                        {
                            return (0);
                        }

                        /* Insert a DRI marker.  The DRI marker tells the
                         * decoder the number of MCUs between restart markers,
                         * which is important for images that have multiple
                         * strips. */
                        buffer[(*bufferoffset)++] = 0xff;
                        buffer[(*bufferoffset)++] = 0xdd;
                        buffer[(*bufferoffset)++] = 0x00;
                        buffer[(*bufferoffset)++] = 0x04;
                        buffer[(*bufferoffset)++] =
                            (unsigned char)(restart_interval >> 8);
                        buffer[(*bufferoffset)++] =
                            (unsigned char)restart_interval;
                    }
                }
                break;
            case 0xc4: /* DHT */
            case 0xdb: /* DQT */
                /* Only insert DHT/DQT for the first stripe, it's not supported
                 * to have this data after the SOS */
                if (no == 0)
                {
                    if (*bufferoffset + datalen + 2 > buffersize)
                    {
                        return (0);
                    }
                    _TIFFmemcpy(&(buffer[*bufferoffset]), &(strip[i - 1]),
                                datalen + 2);
                    *bufferoffset += datalen + 2;
                }
                break;
            case 0xda: /* SOS */
            {
                tsize_t remainder;
                if (no == 0)
                {
                    /* for the first strip, copy the full SOS */
                    if (*bufferoffset + datalen + 2 > buffersize)
                    {
                        return (0);
                    }
                    _TIFFmemcpy(&(buffer[*bufferoffset]), &(strip[i - 1]),
                                datalen + 2);
                    *bufferoffset += datalen + 2;
                }
                else
                {
                    /* for every other strip, insert the restart marker and
                     * don't copy the SOS */
                    if (*bufferoffset + 2 > buffersize)
                    {
                        return (0);
                    }
                    buffer[(*bufferoffset)++] = 0xff;
                    buffer[(*bufferoffset)++] =
                        (unsigned char)(0xd0 | ((no - 1) % 8));
                }
                i += datalen + 1;
                remainder = *striplength - i;

                /* Skip the EOI marker at the end of the strip, if present.
                 * The remainder can be smaller than 2 for a degenerate strip
                 * whose SOS segment is the last data in it, in which case
                 * the trailing bytes of the SOS segment must not be
                 * mistaken for an EOI marker. */
                if (remainder >= 2 && strip[i + remainder - 2] == 0xff &&
                    strip[i + remainder - 1] == 0xd9)
                {
                    remainder -= 2;
                }

                if (stripes > 1)
                {
                    /* Reject entropy-coded data that already contains
                     * restart markers: they cannot be combined with the
                     * restart markers inserted between the strips. */
                    tsize_t s;
                    for (s = 0; s + 1 < remainder; s++)
                    {
                        if (strip[i + s] == 0xff && strip[i + s + 1] >= 0xd0 &&
                            strip[i + s + 1] <= 0xd7)
                        {
                            return (0);
                        }
                    }
                }

                /* copy remainder of strip */
                if (*bufferoffset + remainder > buffersize)
                {
                    return (0);
                }
                _TIFFmemcpy(&(buffer[*bufferoffset]), &(strip[i]), remainder);
                *bufferoffset += remainder;
                return (1);
            }
            default:
                /* ignore any other marker */
                break;
        }
        i += datalen + 1;
    }

    /* failed to find SOS marker */
    return (0);
}
#endif

/*
        This functions converts a tilewidth x tilelength buffer of samples into
   an edgetilewidth x tilelength buffer of samples.
*/
static int t2p_tile_collapse_left(tdata_t buffer, tsize_t scanwidth,
                                  uint32_t tilewidth, uint32_t edgetilewidth,
                                  uint32_t tilelength)
{

    uint32_t i;
    tsize_t edgescanwidth = 0;
    uint64_t edgebytes64;
    uint64_t edgebytes_rounded64;

    if (scanwidth <= 0 || tilewidth == 0)
    {
        return 0;
    }
    edgebytes64 = _TIFFMultiply64(NULL, (uint64_t)scanwidth, edgetilewidth,
                                  "edge tile scanline width");
    if (edgebytes64 == 0 && edgetilewidth != 0)
    {
        return 0;
    }
    edgebytes_rounded64 = _TIFFAdd64(NULL, edgebytes64, tilewidth - 1,
                                     "edge tile scanline width");
    if (edgebytes_rounded64 == 0 && (edgebytes64 != 0 || tilewidth != 1))
    {
        return 0;
    }
    edgescanwidth = _TIFFCastUInt64ToSSize(
        NULL, edgebytes_rounded64 / tilewidth, "edge tile scanline width");
    if (edgescanwidth == 0 && edgebytes_rounded64 != 0)
    {
        return 0;
    }
    for (i = 0; i < tilelength; i++)
    {
        tmsize_t dst_offset =
            _TIFFComputeRowOffset(NULL, edgescanwidth, i, "tile row offset");
        tmsize_t src_offset =
            _TIFFComputeRowOffset(NULL, scanwidth, i, "tile row offset");
        if ((dst_offset == 0 && i != 0) || (src_offset == 0 && i != 0))
        {
            return 0;
        }
        /* We use memmove() since there can be overlaps in src and dst buffers
         * for the first items */
        memmove(&(((char *)buffer)[dst_offset]),
                &(((char *)buffer)[src_offset]), (size_t)edgescanwidth);
    }

    return 1;
}

/*
 * This function replaces the output TIFF handle, which is used to encode
 * the image data of each page or tile into the PDF stream, with a fresh
 * one, so that the next page or tile starts from an empty directory.
 *
 * The handle has no real TIFF file to link directories in, so it is not
 * finished with TIFFWriteDirectory(): it is switched to read-only, so that
 * TIFFCleanup() releases it without flushing a directory or closing
 * the PDF stream.  Output is disabled meanwhile, so the header the new
 * handle writes is discarded.
 * The new handle is stored in t2p->output.
 */

static void t2p_write_advance_directory(T2P *t2p, TIFF *output)
{
    TIFF *fresh;
    t2p_disable(output);
    TIFFSetMode(output, O_RDONLY);
    TIFFCleanup(output);
    t2p->output = NULL;
    fresh = TIFFClientOpen(t2p->outputname, "w", (thandle_t)t2p, t2p_readproc,
                           t2p_writeproc, t2p_seekproc, t2p_closeproc,
                           t2p_sizeproc, t2p_mapproc, t2p_unmapproc);
    if (fresh == NULL)
    {
        TIFFError(TIFF2PDF_MODULE, "Can't reinitialize output descriptor");
        t2p->t2p_error = T2P_ERR_ERROR;
        return;
    }
    t2p->output = fresh;
    t2p_enable(fresh);
}

static tsize_t t2p_sample_planar_separate_to_contig(T2P *t2p,
                                                    unsigned char *buffer,
                                                    unsigned char *samplebuffer,
                                                    tsize_t samplebuffersize)
{

    tsize_t stride = 0;
    tsize_t i = 0;
    tsize_t j = 0;

    stride = samplebuffersize / t2p->tiff_samplesperpixel;
    for (i = 0; i < stride; i++)
    {
        for (j = 0; j < t2p->tiff_samplesperpixel; j++)
        {
            buffer[i * t2p->tiff_samplesperpixel + j] =
                samplebuffer[i + j * stride];
        }
    }

    return (samplebuffersize);
}

static tsize_t t2p_sample_realize_palette(T2P *t2p, unsigned char *buffer)
{

    uint32_t sample_count = 0;
    uint64_t sample_count64 = 0;
    uint16_t component_count = 0;
    uint32_t palette_offset = 0;
    uint32_t sample_offset = 0;
    uint32_t i = 0;
    uint32_t j = 0;
    size_t data_size;
    sample_count64 = _TIFFMultiply64(NULL, t2p->tiff_width, t2p->tiff_length,
                                     "palette sample count");
    sample_count =
        _TIFFCastUInt64ToUInt32(NULL, sample_count64, "palette sample count");
    if (sample_count64 == 0 || sample_count == 0)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Integer overflow computing palette sample count");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 1;
    }
    component_count = t2p->tiff_samplesperpixel;
    data_size = TIFFSafeMultiply(size_t, sample_count, component_count);
    if ((data_size == 0U) || (t2p->tiff_datasize < 0) ||
        (data_size > (size_t)t2p->tiff_datasize))
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Error: sample_count * component_count > t2p->tiff_datasize");
        t2p->t2p_error = T2P_ERR_ERROR;
        return 1;
    }

    for (i = sample_count; i > 0; i--)
    {
        uint64_t palette_end;
        uint64_t sample_offset64;
        palette_offset = (uint32_t)(buffer[i - 1] * component_count);
        sample_offset64 = _TIFFMultiply64(NULL, i - 1, component_count,
                                          "palette sample offset");
        sample_offset = _TIFFCastUInt64ToUInt32(NULL, sample_offset64,
                                                "palette sample offset");
        palette_end =
            _TIFFAdd64(NULL, palette_offset, component_count, "palette offset");
        if ((sample_offset64 == 0 && i != 1) ||
            (sample_offset == 0 && sample_offset64 != 0) || palette_end == 0)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Integer overflow computing palette sample offset");
            t2p->t2p_error = T2P_ERR_ERROR;
            return 1;
        }
        if (palette_end > t2p->pdf_palettesize)
        {
            TIFFError(TIFF2PDF_MODULE,
                      "Error: palette_offset + component_count > "
                      "t2p->pdf_palettesize");
            return 1;
        }
        for (j = 0; j < component_count; j++)
        {
            buffer[sample_offset + j] = t2p->pdf_palette[palette_offset + j];
        }
    }

    return (0);
}

/*
        This functions converts in place a buffer of ABGR interleaved data
        into RGB interleaved data, discarding A.
*/

static tsize_t t2p_sample_abgr_to_rgb(tdata_t data, uint32_t samplecount)
{
    tmsize_t i = 0;
    tmsize_t samplecount_s;
    uint32_t sample = 0;

    if (!t2p_check_sample_byte_count(samplecount, 4, "ABGR input size") ||
        !t2p_check_sample_byte_count(samplecount, 3, "ABGR sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < samplecount_s; i++)
    {
        sample = ((uint32_t *)data)[i];
        ((char *)data)[i * 3] = (char)(sample & 0xff);
        ((char *)data)[i * 3 + 1] = (char)((sample >> 8) & 0xff);
        ((char *)data)[i * 3 + 2] = (char)((sample >> 16) & 0xff);
    }

    return t2p_sample_count_to_rgb_size(samplecount, "ABGR sample size");
}

/*
 * This functions converts in place a buffer of RGBA interleaved data
 * into RGB interleaved data, discarding A.
 */

static tsize_t t2p_sample_rgbaa_to_rgb(tdata_t data, uint32_t samplecount)
{
    tmsize_t i;
    tmsize_t samplecount_s;

    /* For the 3 first samples, there is overlap between source and
     * destination, so use memmove().
     * See http://bugzilla.maptools.org/show_bug.cgi?id=2577
     */
    if (!t2p_check_sample_byte_count(samplecount, 4, "RGBAA input size") ||
        !t2p_check_sample_byte_count(samplecount, 3, "RGBAA sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < 3 && i < samplecount_s; i++)
    {
        memmove((uint8_t *)data + i * 3, (uint8_t *)data + i * 4, 3);
    }
    for (; i < samplecount_s; i++)
    {
        memcpy((uint8_t *)data + i * 3, (uint8_t *)data + i * 4, 3);
    }

    return t2p_sample_count_to_rgb_size(samplecount, "RGBAA sample size");
}

/*
 * This functions converts in place a buffer of RGBA interleaved data
 * into RGB interleaved data, adding 255-A to each component sample.
 */

static tsize_t t2p_sample_rgba_to_rgb(tdata_t data, uint32_t samplecount)
{
    tmsize_t i = 0;
    tmsize_t samplecount_s;
    uint32_t sample = 0;
    uint8_t alpha = 0;

    if (!t2p_check_sample_byte_count(samplecount, 4, "RGBA input size") ||
        !t2p_check_sample_byte_count(samplecount, 3, "RGBA sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < samplecount_s; i++)
    {
        sample = ((uint32_t *)data)[i];
        alpha = (uint8_t)((255 - ((sample >> 24) & 0xff)));
        ((uint8_t *)data)[i * 3 + 2] =
            (uint8_t)(((sample >> 16) & 0xff) + alpha);
        ((uint8_t *)data)[i * 3 + 1] =
            (uint8_t)(((sample >> 8) & 0xff) + alpha);
        ((uint8_t *)data)[i * 3] = (uint8_t)((sample & 0xff) + alpha);
    }

    return t2p_sample_count_to_rgb_size(samplecount, "RGBA sample size");
}

/*
        This function converts the a and b samples of Lab data from signed
        to unsigned.
*/

static tsize_t t2p_sample_lab_signed_to_unsigned(tdata_t buffer,
                                                 uint32_t samplecount)
{

    tmsize_t i = 0;
    tmsize_t samplecount_s;

    if (!t2p_check_sample_byte_count(samplecount, 3, "Lab sample size"))
    {
        return 0;
    }
    samplecount_s = (tmsize_t)samplecount;
    for (i = 0; i < samplecount_s; i++)
    {
        if ((((unsigned char *)buffer)[(i * 3) + 1] & 0x80) != 0)
        {
            ((unsigned char *)buffer)[(i * 3) + 1] =
                (unsigned char)(0x80 + ((char *)buffer)[(i * 3) + 1]);
        }
        else
        {
            ((unsigned char *)buffer)[(i * 3) + 1] |= 0x80;
        }
        if ((((unsigned char *)buffer)[(i * 3) + 2] & 0x80) != 0)
        {
            ((unsigned char *)buffer)[(i * 3) + 2] =
                (unsigned char)(0x80 + ((char *)buffer)[(i * 3) + 2]);
        }
        else
        {
            ((unsigned char *)buffer)[(i * 3) + 2] |= 0x80;
        }
    }

    return t2p_sample_count_to_rgb_size(samplecount, "Lab sample size");
}

/*
        This function writes the PDF header to output.
*/

static tsize_t t2p_write_pdf_header(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[16];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_header()";

    buflen = snprintf(buffer, sizeof(buffer), "%%PDF-%u.%u ",
                      (unsigned int)(t2p->pdf_majorversion & 0xff),
                      (unsigned int)(t2p->pdf_minorversion & 0xff));
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "\n%\342\343\317\323\n", 7, mod, written);

    return (written);
}

/*
        This function writes the beginning of a PDF object to output.
*/

static tsize_t t2p_write_pdf_obj_start(uint32_t number, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_obj_start()";

    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, number);
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127) /* conditional expression is constant */
#endif
    check_snprintf_ret((T2P *)NULL, buflen, buffer);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    add_t2pWriteFile_check_2(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check_2(output, " 0 obj\n", 7, mod, written);

    return (written);
}

/*
        This function writes the end of a PDF object to output.
*/

static tsize_t t2p_write_pdf_obj_end(TIFF *output)
{

    tsize_t written = 0;

    add_t2pWriteFile_check_2(output, "endobj\n", 7, "t2p_write_pdf_obj_end()",
                             written);

    return (written);
}

/*
        This function writes a PDF name object to output.
*/

/*
 * This function writes a PDF string object to output.
 */

static tsize_t t2p_write_pdf_string(const char *pdfstr, TIFF *output)
{
    tsize_t written = 0;
    uint32_t i = 0;
    char buffer[64];
    size_t len = 0;
    const char mod[] = "t2p_write_pdf_string()";

    len = strlen(pdfstr);
    add_t2pWriteFile_check_2(output, "(", 1, mod, written);
    for (i = 0; i < len; i++)
    {
        if ((pdfstr[i] & 0x80) || (pdfstr[i] == 127) || (pdfstr[i] < 32))
        {
            snprintf(buffer, sizeof(buffer), "\\%.3o",
                     ((unsigned char)pdfstr[i]));
            add_t2pWriteFile_check_2(output, buffer, 4, mod, written);
        }
        else
        {
            switch (pdfstr[i])
            {
                /* These cases are not reached.  They are handled above.
                case 0x08:
                    written += t2pWriteFile(output, "\\b", 2);
                    break;
                case 0x09:
                    written += t2pWriteFile(output, "\\t", 2);
                    break;
                case 0x0A:
                    written += t2pWriteFile(output, "\\n", 2);
                    break;
                case 0x0C:
                    written += t2pWriteFile(output, "\\f", 2);
                    break;
                case 0x0D:
                    written += t2pWriteFile(output, "\\r", 2);
                    break;
                */
                case 0x28:
                    add_t2pWriteFile_check_2(output, "\\(", 2, mod, written);
                    break;
                case 0x29:
                    add_t2pWriteFile_check_2(output, "\\)", 2, mod, written);
                    break;
                case 0x5C:
                    add_t2pWriteFile_check_2(output, "\\\\", 2, mod, written);
                    break;
                default:
                    add_t2pWriteFile_check_2(output, &pdfstr[i], 1, mod,
                                             written);
            }
        }
    }
    add_t2pWriteFile_check_2(output, ") ", 1, mod, written);

    return (written);
}

/*
        This function writes a buffer of data to output.
*/

static tsize_t t2p_write_pdf_stream(tdata_t buffer, tsize_t len, TIFF *output)
{

    tsize_t written = 0;

    add_t2pWriteFile_check_2(output, buffer, len, "t2p_write_pdf_stream",
                             written);

    return (written);
}

/*
        This functions writes the beginning of a PDF stream to output.
*/

static tsize_t t2p_write_pdf_stream_start(TIFF *output)
{

    tsize_t written = 0;

    add_t2pWriteFile_check_2(output, "stream\n", 7,
                             "t2p_write_pdf_stream_start", written);

    return (written);
}

/*
        This function writes the end of a PDF stream to output.
*/

static tsize_t t2p_write_pdf_stream_end(TIFF *output)
{

    tsize_t written = 0;

    add_t2pWriteFile_check_2(output, "\nendstream\n", 11,
                             "t2p_write_pdf_stream_end", written);

    return (written);
}

/*
        This function writes a stream dictionary for a PDF stream to output.
*/

static tsize_t t2p_write_pdf_stream_dict(tsize_t len, uint32_t number,
                                         TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_stream_dict()";

    add_t2pWriteFile_check_2(output, "/Length ", 8, mod, written);
    if (len != 0)
    {
        written += t2p_write_pdf_stream_length(len, output);
    }
    else
    {
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, number);
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127) /* conditional expression is constant */
#endif
        check_snprintf_ret((T2P *)NULL, buflen, buffer);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
        add_t2pWriteFile_check_2(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check_2(output, " 0 R \n", 6, mod, written);
    }

    return (written);
}

/*
        This functions writes the beginning of a PDF stream dictionary to
   output.
*/

static tsize_t t2p_write_pdf_stream_dict_start(TIFF *output)
{

    tsize_t written = 0;

    add_t2pWriteFile_check_2(output, "<< \n", 4,
                             "t2p_write_pdf_stream_dict_start", written);

    return (written);
}

/*
        This function writes the end of a PDF stream dictionary to output.
*/

static tsize_t t2p_write_pdf_stream_dict_end(TIFF *output)
{

    tsize_t written = 0;

    add_t2pWriteFile_check_2(output, " >>\n", 4,
                             "t2p_write_pdf_stream_dict_end", written);

    return (written);
}

/*
        This function writes a number to output.
*/

static tsize_t t2p_write_pdf_stream_length(tsize_t len, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_stream_length()";

    buflen = snprintf(buffer, sizeof(buffer), "%" TIFF_SSIZE_FORMAT, len);
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127) /* conditional expression is constant */
#endif
    check_snprintf_ret((T2P *)NULL, buflen, buffer);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    add_t2pWriteFile_check_2(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check_2(output, "\n", 1, mod, written);

    return (written);
}

/*
 * This function writes the PDF Catalog structure to output.
 */

static tsize_t t2p_write_pdf_catalog(T2P *t2p, TIFF *output)
{
    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_catalog()";

    add_t2pWriteFile_check(output, "<< \n/Type /Catalog \n/Pages ", 27, mod,
                           written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_pages);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(
        output, buffer, (tmsize_t)TIFFmin((size_t)buflen, sizeof(buffer) - 1),
        mod, written);
    add_t2pWriteFile_check(output, " 0 R \n", 6, mod, written);
    if (t2p->pdf_fitwindow)
    {
        add_t2pWriteFile_check(output,
                               "/ViewerPreferences <</FitWindow true>>\n", 39,
                               mod, written);
    }
    add_t2pWriteFile_check(output, ">>\n", 3, mod, written);

    return (written);
}

/*
        This function writes the PDF Info structure to output.
*/

static tsize_t t2p_write_pdf_info(T2P *t2p, TIFF *input, TIFF *output)
{
    tsize_t written = 0;
    const char *info;
    char buffer[512];
    const char mod[] = "t2p_write_pdf_info()";

    if (t2p->pdf_datetime[0] == '\0')
    {
        t2p_pdf_tifftime(t2p, input);
    }
    if (strlen(t2p->pdf_datetime) > 0)
    {
        add_t2pWriteFile_check(output, "<< \n/CreationDate ", 18, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_datetime, output);
        add_t2pWriteFile_check(output, "\n/ModDate ", 10, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_datetime, output);
    }
    add_t2pWriteFile_check(output, "\n/Producer ", 11, mod, written);
    snprintf(buffer, sizeof(buffer), "libtiff / tiff2pdf - %d",
             TIFFLIB_VERSION);
    written += t2p_write_pdf_string(buffer, output);
    add_t2pWriteFile_check(output, "\n", 1, mod, written);
    if (!t2p->pdf_creator_set &&
        TIFFGetField(input, TIFFTAG_SOFTWARE, &info) != 0 && info)
    {
        strncpy(t2p->pdf_creator, info, sizeof(t2p->pdf_creator) - 1);
        t2p->pdf_creator[sizeof(t2p->pdf_creator) - 1] = '\0';
    }
    if (t2p->pdf_creator[0] != '\0')
    {
        add_t2pWriteFile_check(output, "/Creator ", 9, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_creator, output);
        add_t2pWriteFile_check(output, "\n", 1, mod, written);
    }
    if (!t2p->pdf_author_set &&
        (TIFFGetField(input, TIFFTAG_ARTIST, &info) != 0 ||
         TIFFGetField(input, TIFFTAG_COPYRIGHT, &info) != 0) &&
        info)
    {
        strncpy(t2p->pdf_author, info, sizeof(t2p->pdf_author) - 1);
        t2p->pdf_author[sizeof(t2p->pdf_author) - 1] = '\0';
    }
    if (t2p->pdf_author[0] != '\0')
    {
        add_t2pWriteFile_check(output, "/Author ", 8, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_author, output);
        add_t2pWriteFile_check(output, "\n", 1, mod, written);
    }
    if (!t2p->pdf_title_set &&
        TIFFGetField(input, TIFFTAG_DOCUMENTNAME, &info) != 0 && info)
    {
        strncpy(t2p->pdf_title, info, sizeof(t2p->pdf_title) - 1);
        t2p->pdf_title[sizeof(t2p->pdf_title) - 1] = '\0';
    }
    if (t2p->pdf_title[0] != '\0')
    {
        add_t2pWriteFile_check(output, "/Title ", 7, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_title, output);
        add_t2pWriteFile_check(output, "\n", 1, mod, written);
    }
    if (!t2p->pdf_subject_set &&
        TIFFGetField(input, TIFFTAG_IMAGEDESCRIPTION, &info) != 0 && info)
    {
        strncpy(t2p->pdf_subject, info, sizeof(t2p->pdf_subject) - 1);
        t2p->pdf_subject[sizeof(t2p->pdf_subject) - 1] = '\0';
    }
    if (t2p->pdf_subject[0] != '\0')
    {
        add_t2pWriteFile_check(output, "/Subject ", 9, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_subject, output);
        add_t2pWriteFile_check(output, "\n", 1, mod, written);
    }
    if (t2p->pdf_keywords[0] != '\0')
    {
        add_t2pWriteFile_check(output, "/Keywords ", 10, mod, written);
        written += t2p_write_pdf_string(t2p->pdf_keywords, output);
        add_t2pWriteFile_check(output, "\n", 1, mod, written);
    }
    add_t2pWriteFile_check(output, ">> \n", 4, mod, written);

    return (written);
}

/*
 * This function fills a string of a T2P struct with the current time as a PDF
 * date string, it is called by t2p_pdf_tifftime.
 */

static void t2p_pdf_currenttime(T2P *t2p)
{
    struct tm *currenttime;
    time_t timenow;

    if (time(&timenow) == (time_t)-1)
    {
        TIFFError(TIFF2PDF_MODULE, "Can't get the current time: %s",
                  strerror(errno));
        timenow = (time_t)0;
    }

    currenttime = localtime(&timenow);
    snprintf(t2p->pdf_datetime, sizeof(t2p->pdf_datetime),
             "D:%.4u%.2u%.2u%.2u%.2u%.2u",
             TIFFmin((unsigned)currenttime->tm_year + 1900U, 9999U),
             TIFFmin((unsigned)currenttime->tm_mon + 1U, 12U), /* 0-11 + 1 */
             TIFFmin((unsigned)currenttime->tm_mday, 31U),     /* 1-31 */
             TIFFmin((unsigned)currenttime->tm_hour, 23U),     /* 0-23 */
             TIFFmin((unsigned)currenttime->tm_min, 59U),      /* 0-59 */
             TIFFmin((unsigned)(currenttime->tm_sec), 60U));   /* 0-60 */
}

/*
 * This function fills a string of a T2P struct with the date and time of a
 * TIFF file if it exists or the current time as a PDF date string.
 */

static void t2p_pdf_tifftime(T2P *t2p, TIFF *input)
{
    char *datetime;

    if (TIFFGetField(input, TIFFTAG_DATETIME, &datetime) != 0 &&
        (strlen(datetime) >= 19))
    {
        t2p->pdf_datetime[0] = 'D';
        t2p->pdf_datetime[1] = ':';
        t2p->pdf_datetime[2] = datetime[0];
        t2p->pdf_datetime[3] = datetime[1];
        t2p->pdf_datetime[4] = datetime[2];
        t2p->pdf_datetime[5] = datetime[3];
        t2p->pdf_datetime[6] = datetime[5];
        t2p->pdf_datetime[7] = datetime[6];
        t2p->pdf_datetime[8] = datetime[8];
        t2p->pdf_datetime[9] = datetime[9];
        t2p->pdf_datetime[10] = datetime[11];
        t2p->pdf_datetime[11] = datetime[12];
        t2p->pdf_datetime[12] = datetime[14];
        t2p->pdf_datetime[13] = datetime[15];
        t2p->pdf_datetime[14] = datetime[17];
        t2p->pdf_datetime[15] = datetime[18];
        t2p->pdf_datetime[16] = '\0';
    }
    else
    {
        t2p_pdf_currenttime(t2p);
    }
}

/*
 * This function writes a PDF Pages Tree structure to output.
 */
static tsize_t t2p_write_pdf_pages(T2P *t2p, TIFF *output)
{
    tsize_t written = 0;
    tdir_t i = 0;
    char buffer[32];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_pages()";

    int page = 0;
    add_t2pWriteFile_check(output, "<< \n/Type /Pages \n/Kids [ ", 26, mod,
                           written);
    page = (int)(t2p->pdf_pages + 1);
    for (i = 0; i < t2p->tiff_pagecount; i++)
    {
        buflen = snprintf(buffer, sizeof(buffer), "%d", page);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
        if (((i + 1) % 8) == 0)
        {
            add_t2pWriteFile_check(output, "\n", 1, mod, written);
        }
        page += 3;
        page = (int)((uint32_t)page + t2p->tiff_pages[i].page_extra);
        if (t2p->tiff_pages[i].page_tilecount > 0)
        {
            page =
                (int)((uint32_t)page + (2 * t2p->tiff_pages[i].page_tilecount));
        }
        else
        {
            page += 2;
        }
    }
    add_t2pWriteFile_check(output, "] \n/Count ", 10, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%u", t2p->tiff_pagecount);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " \n>> \n", 6, mod, written);

    return (written);
}

/*
        This function writes a PDF Page structure to output.
*/
static tsize_t t2p_write_pdf_page(uint32_t object, T2P *t2p, TIFF *output)
{

    unsigned int i = 0;
    tsize_t written = 0;
    char buffer[256];
    int buflen = 0;
    const char mod[] = "t2p_write_pdf_page()";

    add_t2pWriteFile_check(output, "<<\n/Type /Page \n/Parent ", 24, mod,
                           written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_pages);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " 0 R \n", 6, mod, written);
    add_t2pWriteFile_check(output, "/MediaBox [", 11, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%.4f", (double)t2p->pdf_mediabox.x1);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " ", 1, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%.4f", (double)t2p->pdf_mediabox.y1);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " ", 1, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%.4f", (double)t2p->pdf_mediabox.x2);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " ", 1, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%.4f", (double)t2p->pdf_mediabox.y2);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "] \n", 3, mod, written);
    add_t2pWriteFile_check(output, "/Contents ", 10, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, object + 1u);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " 0 R \n", 6, mod, written);
    add_t2pWriteFile_check(output, "/Resources << \n", 15, mod, written);
    if (t2p->tiff_tiles[t2p->pdf_page].tiles_tilecount != 0)
    {
        add_t2pWriteFile_check(output, "/XObject <<\n", 12, mod, written);
        for (i = 0; i < t2p->tiff_tiles[t2p->pdf_page].tiles_tilecount; i++)
        {
            add_t2pWriteFile_check(output, "/Im", 3, mod, written);
            buflen = snprintf(buffer, sizeof(buffer), "%" PRIu16,
                              (uint16_t)(t2p->pdf_page + 1u));
            check_snprintf_ret(t2p, buflen, buffer);
            add_t2pWriteFile_check(output, buffer, buflen, mod, written);
            add_t2pWriteFile_check(output, "_", 1, mod, written);
            buflen = snprintf(buffer, sizeof(buffer), "%u", i + 1u);
            check_snprintf_ret(t2p, buflen, buffer);
            add_t2pWriteFile_check(output, buffer, buflen, mod, written);
            add_t2pWriteFile_check(output, " ", 1, mod, written);
            buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                              object + 3u + (2u * i) +
                                  t2p->tiff_pages[t2p->pdf_page].page_extra);
            check_snprintf_ret(t2p, buflen, buffer);
            add_t2pWriteFile_check(output, buffer, buflen, mod, written);
            add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
            if (i % 4 == 3)
            {
                add_t2pWriteFile_check(output, "\n", 1, mod, written);
            }
        }
        add_t2pWriteFile_check(output, ">>\n", 3, mod, written);
    }
    else
    {
        add_t2pWriteFile_check(output, "/XObject <<\n", 12, mod, written);
        add_t2pWriteFile_check(output, "/Im", 3, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu16,
                          (uint16_t)(t2p->pdf_page + 1u));
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " ", 1, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32,
                          object + 3u + (2u * i) +
                              t2p->tiff_pages[t2p->pdf_page].page_extra);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
        add_t2pWriteFile_check(output, ">>\n", 3, mod, written);
    }
    if (t2p->tiff_transferfunctioncount != 0)
    {
        add_t2pWriteFile_check(output, "/ExtGState <<", 13, mod, written);
        add_t2pWriteFile_check(output, "/GS1 ", 5, mod, written);
        buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, object + 3u);
        check_snprintf_ret(t2p, buflen, buffer);
        add_t2pWriteFile_check(output, buffer, buflen, mod, written);
        add_t2pWriteFile_check(output, " 0 R ", 5, mod, written);
        add_t2pWriteFile_check(output, ">> \n", 4, mod, written);
    }
    add_t2pWriteFile_check(output, "/ProcSet [ ", 11, mod, written);
    if (t2p->pdf_colorspace & T2P_CS_BILEVEL ||
        t2p->pdf_colorspace & T2P_CS_GRAY)
    {
        add_t2pWriteFile_check(output, "/ImageB ", 8, mod, written);
    }
    else
    {
        add_t2pWriteFile_check(output, "/ImageC ", 8, mod, written);
        if (t2p->pdf_colorspace & T2P_CS_PALETTE)
        {
            add_t2pWriteFile_check(output, "/ImageI ", 8, mod, written);
        }
    }
    add_t2pWriteFile_check(output, "]\n>>\n>>\n", 8, mod, written);

    return (written);
}

/*
        This function composes the page size and image and tile locations on a
   page.
*/

static void t2p_compose_pdf_page(T2P *t2p)
{

    uint32_t i = 0;
    uint32_t i2 = 0;
    T2P_TILE *tiles = NULL;
    T2P_BOX *boxp = NULL;
    uint32_t tilecountx = 0;
    uint32_t tilecounty = 0;
    uint32_t tilewidth = 0;
    uint32_t tilelength = 0;
    int istiled = 0;
    float f = 0;
    float width_ratio = 0;
    float length_ratio = 0;

    t2p->pdf_xres = t2p->tiff_xres;
    t2p->pdf_yres = t2p->tiff_yres;
    if (t2p->pdf_overrideres)
    {
        t2p->pdf_xres = t2p->pdf_defaultxres;
        t2p->pdf_yres = t2p->pdf_defaultyres;
    }
    if (TIFF_FLOAT_EQ(t2p->pdf_xres, 0.0f))
    {
        t2p->pdf_xres = t2p->pdf_defaultxres;
    }
    if (TIFF_FLOAT_EQ(t2p->pdf_yres, 0.0f))
    {
        t2p->pdf_yres = t2p->pdf_defaultyres;
    }
    if (t2p->pdf_image_fillpage)
    {
        width_ratio = t2p->pdf_defaultpagewidth / (float)t2p->tiff_width;
        length_ratio = t2p->pdf_defaultpagelength / (float)t2p->tiff_length;
        if (width_ratio < length_ratio)
        {
            t2p->pdf_imagewidth = t2p->pdf_defaultpagewidth;
            t2p->pdf_imagelength = (float)t2p->tiff_length * width_ratio;
        }
        else
        {
            t2p->pdf_imagewidth = (float)t2p->tiff_width * length_ratio;
            t2p->pdf_imagelength = t2p->pdf_defaultpagelength;
        }
    }
    else if (t2p->tiff_resunit != RESUNIT_CENTIMETER /* RESUNIT_NONE and */
             && t2p->tiff_resunit != RESUNIT_INCH)
    { /* other cases */
        t2p->pdf_imagewidth = ((float)(t2p->tiff_width)) / t2p->pdf_xres;
        t2p->pdf_imagelength = ((float)(t2p->tiff_length)) / t2p->pdf_yres;
    }
    else
    {
        t2p->pdf_imagewidth =
            ((float)(t2p->tiff_width)) * PS_UNIT_SIZE / t2p->pdf_xres;
        t2p->pdf_imagelength =
            ((float)(t2p->tiff_length)) * PS_UNIT_SIZE / t2p->pdf_yres;
    }
    if (t2p->pdf_overridepagesize != 0)
    {
        t2p->pdf_pagewidth = t2p->pdf_defaultpagewidth;
        t2p->pdf_pagelength = t2p->pdf_defaultpagelength;
    }
    else
    {
        t2p->pdf_pagewidth = t2p->pdf_imagewidth;
        t2p->pdf_pagelength = t2p->pdf_imagelength;
    }
    t2p->pdf_mediabox.x1 = 0.0f;
    t2p->pdf_mediabox.y1 = 0.0f;
    t2p->pdf_mediabox.x2 = t2p->pdf_pagewidth;
    t2p->pdf_mediabox.y2 = t2p->pdf_pagelength;
    t2p->pdf_imagebox.x1 = 0.0f;
    t2p->pdf_imagebox.y1 = 0.0f;
    t2p->pdf_imagebox.x2 = t2p->pdf_imagewidth;
    t2p->pdf_imagebox.y2 = t2p->pdf_imagelength;
    if (t2p->pdf_overridepagesize != 0)
    {
        t2p->pdf_imagebox.x1 +=
            ((t2p->pdf_pagewidth - t2p->pdf_imagewidth) / 2.0f);
        t2p->pdf_imagebox.y1 +=
            ((t2p->pdf_pagelength - t2p->pdf_imagelength) / 2.0f);
        t2p->pdf_imagebox.x2 +=
            ((t2p->pdf_pagewidth - t2p->pdf_imagewidth) / 2.0f);
        t2p->pdf_imagebox.y2 +=
            ((t2p->pdf_pagelength - t2p->pdf_imagelength) / 2.0f);
    }
    if (t2p->tiff_orientation > 4)
    {
        f = t2p->pdf_mediabox.x2;
        t2p->pdf_mediabox.x2 = t2p->pdf_mediabox.y2;
        t2p->pdf_mediabox.y2 = f;
    }
    istiled = ((t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecount == 0) ? 0 : 1;
    if (istiled == 0)
    {
        t2p_compose_pdf_page_orient(&(t2p->pdf_imagebox),
                                    t2p->tiff_orientation);
        return;
    }
    else
    {
        tilewidth = (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilewidth;
        tilelength = (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilelength;
        if (tilewidth > INT_MAX || tilelength > INT_MAX ||
            t2p->tiff_width > INT_MAX - tilewidth ||
            t2p->tiff_length > INT_MAX - tilelength)
        {
            TIFFError(TIFF2PDF_MODULE, "Integer overflow");
            t2p->t2p_error = T2P_ERR_ERROR;
            return;
        }
        tilecountx = (t2p->tiff_width + tilewidth - 1) / tilewidth;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecountx = tilecountx;
        tilecounty = (t2p->tiff_length + tilelength - 1) / tilelength;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecounty = tilecounty;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_edgetilewidth =
            t2p->tiff_width % tilewidth;
        (t2p->tiff_tiles[t2p->pdf_page]).tiles_edgetilelength =
            t2p->tiff_length % tilelength;
        tiles = (t2p->tiff_tiles[t2p->pdf_page]).tiles_tiles;
        for (i2 = 0; i2 < tilecounty - 1; i2++)
        {
            for (i = 0; i < tilecountx - 1; i++)
            {
                boxp = &(tiles[i2 * tilecountx + i].tile_box);
                boxp->x1 =
                    t2p->pdf_imagebox.x1 +
                    ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                     (float)t2p->tiff_width);
                boxp->x2 =
                    t2p->pdf_imagebox.x1 +
                    ((t2p->pdf_imagewidth * (float)(i + 1) * (float)tilewidth) /
                     (float)t2p->tiff_width);
                boxp->y1 = t2p->pdf_imagebox.y2 -
                           ((t2p->pdf_imagelength * (float)(i2 + 1) *
                             (float)tilelength) /
                            (float)t2p->tiff_length);
                boxp->y2 =
                    t2p->pdf_imagebox.y2 -
                    ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                     (float)t2p->tiff_length);
            }
            boxp = &(tiles[i2 * tilecountx + i].tile_box);
            boxp->x1 = t2p->pdf_imagebox.x1 +
                       ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                        (float)t2p->tiff_width);
            boxp->x2 = t2p->pdf_imagebox.x2;
            boxp->y1 =
                t2p->pdf_imagebox.y2 -
                ((t2p->pdf_imagelength * (float)(i2 + 1) * (float)tilelength) /
                 (float)t2p->tiff_length);
            boxp->y2 = t2p->pdf_imagebox.y2 -
                       ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                        (float)t2p->tiff_length);
        }
        for (i = 0; i < tilecountx - 1; i++)
        {
            boxp = &(tiles[i2 * tilecountx + i].tile_box);
            boxp->x1 = t2p->pdf_imagebox.x1 +
                       ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                        (float)t2p->tiff_width);
            boxp->x2 =
                t2p->pdf_imagebox.x1 +
                ((t2p->pdf_imagewidth * (float)(i + 1) * (float)tilewidth) /
                 (float)t2p->tiff_width);
            boxp->y1 = t2p->pdf_imagebox.y1;
            boxp->y2 = t2p->pdf_imagebox.y2 -
                       ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                        (float)t2p->tiff_length);
        }
        boxp = &(tiles[i2 * tilecountx + i].tile_box);
        boxp->x1 = t2p->pdf_imagebox.x1 +
                   ((t2p->pdf_imagewidth * (float)i * (float)tilewidth) /
                    (float)t2p->tiff_width);
        boxp->x2 = t2p->pdf_imagebox.x2;
        boxp->y1 = t2p->pdf_imagebox.y1;
        boxp->y2 = t2p->pdf_imagebox.y2 -
                   ((t2p->pdf_imagelength * (float)i2 * (float)tilelength) /
                    (float)t2p->tiff_length);
    }
    if (t2p->tiff_orientation == 0 || t2p->tiff_orientation == 1)
    {
        for (i = 0; i < (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecount; i++)
        {
            t2p_compose_pdf_page_orient(&(tiles[i].tile_box), 0);
        }
        return;
    }
    for (i = 0; i < (t2p->tiff_tiles[t2p->pdf_page]).tiles_tilecount; i++)
    {
        boxp = &(tiles[i].tile_box);
        boxp->x1 -= t2p->pdf_imagebox.x1;
        boxp->x2 -= t2p->pdf_imagebox.x1;
        boxp->y1 -= t2p->pdf_imagebox.y1;
        boxp->y2 -= t2p->pdf_imagebox.y1;
        if (t2p->tiff_orientation == 2 || t2p->tiff_orientation == 3)
        {
            boxp->x1 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x1;
            boxp->x2 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x2;
        }
        if (t2p->tiff_orientation == 3 || t2p->tiff_orientation == 4)
        {
            boxp->y1 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y1;
            boxp->y2 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y2;
        }
        if (t2p->tiff_orientation == 8 || t2p->tiff_orientation == 5)
        {
            boxp->y1 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y1;
            boxp->y2 = t2p->pdf_imagebox.y2 - t2p->pdf_imagebox.y1 - boxp->y2;
        }
        if (t2p->tiff_orientation == 5 || t2p->tiff_orientation == 6)
        {
            boxp->x1 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x1;
            boxp->x2 = t2p->pdf_imagebox.x2 - t2p->pdf_imagebox.x1 - boxp->x2;
        }
        if (t2p->tiff_orientation > 4)
        {
            f = boxp->x1;
            boxp->x1 = boxp->y1;
            boxp->y1 = f;
            f = boxp->x2;
            boxp->x2 = boxp->y2;
            boxp->y2 = f;
            t2p_compose_pdf_page_orient_flip(boxp, t2p->tiff_orientation);
        }
        else
        {
            t2p_compose_pdf_page_orient(boxp, t2p->tiff_orientation);
        }
    }
}

static void t2p_compose_pdf_page_orient(T2P_BOX *boxp, uint16_t orientation)
{

    float m1[9];
    float f = 0.0f;

    if (boxp->x1 > boxp->x2)
    {
        f = boxp->x1;
        boxp->x1 = boxp->x2;
        boxp->x2 = f;
    }
    if (boxp->y1 > boxp->y2)
    {
        f = boxp->y1;
        boxp->y1 = boxp->y2;
        boxp->y2 = f;
    }
    boxp->mat[0] = m1[0] = boxp->x2 - boxp->x1;
    boxp->mat[1] = m1[1] = 0.0f;
    boxp->mat[2] = m1[2] = 0.0f;
    boxp->mat[3] = m1[3] = 0.0f;
    boxp->mat[4] = m1[4] = boxp->y2 - boxp->y1;
    boxp->mat[5] = m1[5] = 0.0f;
    boxp->mat[6] = m1[6] = boxp->x1;
    boxp->mat[7] = m1[7] = boxp->y1;
    boxp->mat[8] = m1[8] = 1.0f;
    switch (orientation)
    {
        case 0:
        case 1:
            break;
        case 2:
            boxp->mat[0] = 0.0f - m1[0];
            boxp->mat[6] += m1[0];
            break;
        case 3:
            boxp->mat[0] = 0.0f - m1[0];
            boxp->mat[4] = 0.0f - m1[4];
            boxp->mat[6] += m1[0];
            boxp->mat[7] += m1[4];
            break;
        case 4:
            boxp->mat[4] = 0.0f - m1[4];
            boxp->mat[7] += m1[4];
            break;
        case 5:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[0];
            boxp->mat[3] = 0.0f - m1[4];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[4];
            boxp->mat[7] += m1[0];
            break;
        case 6:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[0];
            boxp->mat[3] = m1[4];
            boxp->mat[4] = 0.0f;
            boxp->mat[7] += m1[0];
            break;
        case 7:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[0];
            boxp->mat[3] = m1[4];
            boxp->mat[4] = 0.0f;
            break;
        case 8:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[0];
            boxp->mat[3] = 0.0f - m1[4];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[4];
            break;
        default:
            break;
    }
}

static void t2p_compose_pdf_page_orient_flip(T2P_BOX *boxp,
                                             uint16_t orientation)
{

    float m1[9];
    float f = 0.0f;

    if (boxp->x1 > boxp->x2)
    {
        f = boxp->x1;
        boxp->x1 = boxp->x2;
        boxp->x2 = f;
    }
    if (boxp->y1 > boxp->y2)
    {
        f = boxp->y1;
        boxp->y1 = boxp->y2;
        boxp->y2 = f;
    }
    boxp->mat[0] = m1[0] = boxp->x2 - boxp->x1;
    boxp->mat[1] = m1[1] = 0.0f;
    boxp->mat[2] = m1[2] = 0.0f;
    boxp->mat[3] = m1[3] = 0.0f;
    boxp->mat[4] = m1[4] = boxp->y2 - boxp->y1;
    boxp->mat[5] = m1[5] = 0.0f;
    boxp->mat[6] = m1[6] = boxp->x1;
    boxp->mat[7] = m1[7] = boxp->y1;
    boxp->mat[8] = m1[8] = 1.0f;
    switch (orientation)
    {
        case 5:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[4];
            boxp->mat[3] = 0.0f - m1[0];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[0];
            boxp->mat[7] += m1[4];
            break;
        case 6:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = 0.0f - m1[4];
            boxp->mat[3] = m1[0];
            boxp->mat[4] = 0.0f;
            boxp->mat[7] += m1[4];
            break;
        case 7:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[4];
            boxp->mat[3] = m1[0];
            boxp->mat[4] = 0.0f;
            break;
        case 8:
            boxp->mat[0] = 0.0f;
            boxp->mat[1] = m1[4];
            boxp->mat[3] = 0.0f - m1[0];
            boxp->mat[4] = 0.0f;
            boxp->mat[6] += m1[0];
            break;
        default:
            break;
    }
}

/*
        This function writes a PDF Contents stream to output.
*/

static tsize_t t2p_write_pdf_page_content_stream(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    ttile_t i = 0;
    char buffer[512];
    int buflen = 0;
    T2P_BOX box;

    if (t2p->tiff_tiles[t2p->pdf_page].tiles_tilecount > 0)
    {
        const T2P_TILES *tiles = &(t2p->tiff_tiles[t2p->pdf_page]);
        for (i = 0; i < tiles->tiles_tilecount; i++)
        {
            const T2P_TILE *tile = &(tiles->tiles_tiles[i]);
            const int padwidth =
                tile->tile_padwidth && tiles->tiles_edgetilewidth != 0;
            const int padlength =
                tile->tile_padlength && tiles->tiles_edgetilelength != 0;
            box = tile->tile_box;
            if (padwidth || padlength)
            {
                /* The image is the whole padded tile: scale it so that the
                 * part inside the image fills the unit square, which the
                 * box maps onto the page, and clip it to that square. */
                const double sx = padwidth
                                      ? (double)tiles->tiles_tilewidth /
                                            (double)tiles->tiles_edgetilewidth
                                      : 1.0;
                const double sy = padlength
                                      ? (double)tiles->tiles_tilelength /
                                            (double)tiles->tiles_edgetilelength
                                      : 1.0;
                buflen = snprintf(
                    buffer, sizeof(buffer),
                    "q %s %.4f %.4f %.4f %.4f %.4f %.4f cm 0 0 1 1 re W n "
                    "%.6f 0 0 %.6f 0 %.6f cm /Im%" PRIu16 "_%" PRIu32 " Do Q\n",
                    t2p->tiff_transferfunctioncount ? "/GS1 gs " : "",
                    (double)box.mat[0], (double)box.mat[1], (double)box.mat[3],
                    (double)box.mat[4], (double)box.mat[6], (double)box.mat[7],
                    sx, sy, 1.0 - sy, (uint16_t)(t2p->pdf_page + 1u), i + 1u);
            }
            else
            {
                buflen = snprintf(
                    buffer, sizeof(buffer),
                    "q %s %.4f %.4f %.4f %.4f %.4f %.4f cm /Im%" PRIu16
                    "_%" PRIu32 " Do Q\n",
                    t2p->tiff_transferfunctioncount ? "/GS1 gs " : "",
                    (double)box.mat[0], (double)box.mat[1], (double)box.mat[3],
                    (double)box.mat[4], (double)box.mat[6], (double)box.mat[7],
                    (uint16_t)(t2p->pdf_page + 1u), i + 1u);
            }
            check_snprintf_ret(t2p, buflen, buffer);
            written += t2p_write_pdf_stream(buffer, buflen, output);
        }
    }
    else
    {
        box = t2p->pdf_imagebox;
        buflen = snprintf(
            buffer, sizeof(buffer),
            "q %s %.4f %.4f %.4f %.4f %.4f %.4f cm /Im%" PRIu16 " Do Q\n",
            t2p->tiff_transferfunctioncount ? "/GS1 gs " : "",
            (double)box.mat[0], (double)box.mat[1], (double)box.mat[3],
            (double)box.mat[4], (double)box.mat[6], (double)box.mat[7],
            (uint16_t)(t2p->pdf_page + 1u));
        check_snprintf_ret(t2p, buflen, buffer);
        written += t2p_write_pdf_stream(buffer, buflen, output);
    }

    return (written);
}

/*
        This function writes a PDF Image XObject stream dictionary to output.
*/

static tsize_t t2p_write_pdf_xobject_stream_dict(ttile_t tile, T2P *t2p,
                                                 TIFF *output)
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

static tsize_t t2p_write_pdf_transfer(T2P *t2p, TIFF *output)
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

static tsize_t t2p_write_pdf_transfer_dict(T2P *t2p, TIFF *output, uint16_t i)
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

static tsize_t t2p_write_pdf_transfer_stream(T2P *t2p, TIFF *output, uint16_t i)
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

static tsize_t t2p_write_pdf_xobject_icccs_dict(T2P *t2p, TIFF *output)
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

static tsize_t t2p_write_pdf_xobject_icccs_stream(T2P *t2p, TIFF *output)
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

static tsize_t t2p_write_pdf_xobject_palettecs_stream(T2P *t2p, TIFF *output)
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

/*
        This function writes a PDF xref table to output.
*/

static tsize_t t2p_write_pdf_xreftable(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[64];
    int buflen = 0;
    uint32_t i = 0;
    const char mod[] = "t2p_write_pdf_xreftable()";

    add_t2pWriteFile_check(output, "xref\n0 ", 7, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_xrefcount + 1u);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " \n0000000000 65535 f \n", 22, mod,
                           written);
    for (i = 0; i < t2p->pdf_xrefcount; i++)
    {
        snprintf(buffer, sizeof(buffer), "%.10lu 00000 n \n",
                 (unsigned long)t2p->pdf_xrefoffsets[i]);
        add_t2pWriteFile_check(output, buffer, 20, mod, written);
    }

    return (written);
}

/*
 * This function writes a PDF trailer to output.
 */

static tsize_t t2p_write_pdf_trailer(T2P *t2p, TIFF *output)
{

    tsize_t written = 0;
    char buffer[32];
    int buflen = 0;
    size_t i = 0;
    const char mod[] = "t2p_write_pdf_trailer()";

    /* Silence CoverityScan warning about bad crypto function */
    /* coverity[dont_call] */
    for (i = 0; i < sizeof(t2p->pdf_fileid) - 8; i += 8)
    {
        /* The file identifier need not be cryptographically random. */
        /* NOLINTNEXTLINE(clang-analyzer-security.insecureAPI.rand) */
        snprintf(t2p->pdf_fileid + i, 9, "%.8X", (unsigned int)rand());
    }

    add_t2pWriteFile_check(output, "trailer\n<<\n/Size ", 17, mod, written);
    buflen =
        snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_xrefcount + 1u);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "\n/Root ", 7, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_catalog);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " 0 R \n/Info ", 12, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_info);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, " 0 R \n/ID[<", 11, mod, written);
    add_t2pWriteFile_check(output, t2p->pdf_fileid, sizeof(t2p->pdf_fileid) - 1,
                           mod, written);
    add_t2pWriteFile_check(output, "><", 2, mod, written);
    add_t2pWriteFile_check(output, t2p->pdf_fileid, sizeof(t2p->pdf_fileid) - 1,
                           mod, written);
    add_t2pWriteFile_check(output, ">]\n>>\nstartxref\n", 16, mod, written);
    buflen = snprintf(buffer, sizeof(buffer), "%" PRIu32, t2p->pdf_startxref);
    check_snprintf_ret(t2p, buflen, buffer);
    add_t2pWriteFile_check(output, buffer, buflen, mod, written);
    add_t2pWriteFile_check(output, "\n%%EOF\n", 7, mod, written);

    return (written);
}

/*

  This function writes a PDF to a file given a pointer to a TIFF.

  The idea with using a TIFF* as output for a PDF file is that the file
  can be created with TIFFClientOpen for memory-mapped use within the TIFF
  library, and TIFFWriteEncodedStrip can be used to write compressed data to
  the output.  The output is not actually a TIFF file, it is a PDF file.

  This function uses only t2pWriteFile and TIFFWriteEncodedStrip to write to
  the output TIFF file.  When libtiff would otherwise be writing data to the
  output file, the write procedure of the TIFF structure is replaced with an
  empty implementation.

  The first argument to the function is an initialized and validated T2P
  context struct pointer.

  The second argument to the function is the TIFF* that is the input that has
  been opened for reading and no other functions have been called upon it.

  The third argument to the function is the TIFF* that is the output that has
  been opened for writing.  It has to be opened so that it hasn't written any
  data to the output.  If the output is seekable then it's OK to seek to the
  beginning of the file.  The function only writes to the output PDF and does
  not seek.  See the example usage in the main() function.

        TIFF* output = TIFFOpen("output.pdf", "w");
        assert(output != NULL);

        if(output->tif_seekproc != NULL){
                t2pSeekFile(output, (toff_t) 0, SEEK_SET);
        }

  This function returns the file size of the output PDF file.  On error it
  returns zero and the t2p->t2p_error variable is set to T2P_ERR_ERROR.

  After this function completes, call t2p_free on t2p, TIFFClose on input,
  and TIFFClose on output.
*/

static tsize_t t2p_write_pdf(T2P *t2p, TIFF *input, TIFF *output)
{

    tsize_t written = 0;
    ttile_t i2 = 0;
    tsize_t streamlen = 0;
    uint16_t i = 0;

    t2p_read_tiff_init(t2p, input);
    if (t2p->t2p_error != T2P_ERR_OK)
    {
        return (0);
    }
    t2p->pdf_xrefoffsets = (uint32_t *)_TIFFmalloc(
        TIFFSafeMultiply(tmsize_t, t2p->pdf_xrefcount, sizeof(uint32_t)));
    if (t2p->pdf_xrefoffsets == NULL)
    {
        TIFFError(TIFF2PDF_MODULE,
                  "Can't allocate %" TIFF_SIZE_FORMAT
                  " bytes of memory for t2p_write_pdf",
                  sizeof(uint32_t) * t2p->pdf_xrefcount);
        t2p->t2p_error = T2P_ERR_ERROR;
        return (written);
    }
    t2p->pdf_xrefcount = 0;
    t2p->pdf_catalog = 1;
    t2p->pdf_info = 2;
    t2p->pdf_pages = 3;
    written += t2p_write_pdf_header(t2p, output);
    t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
        _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
    t2p->pdf_catalog = t2p->pdf_xrefcount;
    written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
    written += t2p_write_pdf_catalog(t2p, output);
    written += t2p_write_pdf_obj_end(output);
    t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
        _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
    t2p->pdf_info = t2p->pdf_xrefcount;
    written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
    written += t2p_write_pdf_info(t2p, input, output);
    written += t2p_write_pdf_obj_end(output);
    t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
        _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
    t2p->pdf_pages = t2p->pdf_xrefcount;
    written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
    written += t2p_write_pdf_pages(t2p, output);
    written += t2p_write_pdf_obj_end(output);
    for (t2p->pdf_page = 0; t2p->pdf_page < t2p->tiff_pagecount;
         t2p->pdf_page++)
    {
        t2p_read_tiff_data(t2p, input);
        if (t2p->t2p_error != T2P_ERR_OK)
        {
            return (0);
        }
        t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
            _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
        written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
        written += t2p_write_pdf_page(t2p->pdf_xrefcount, t2p, output);
        written += t2p_write_pdf_obj_end(output);
        t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
            _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
        written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
        written += t2p_write_pdf_stream_dict_start(output);
        written += t2p_write_pdf_stream_dict(0, t2p->pdf_xrefcount + 1, output);
        written += t2p_write_pdf_stream_dict_end(output);
        written += t2p_write_pdf_stream_start(output);
        streamlen = written;
        written += t2p_write_pdf_page_content_stream(t2p, output);
        streamlen = written - streamlen;
        written += t2p_write_pdf_stream_end(output);
        written += t2p_write_pdf_obj_end(output);
        t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
            _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
        written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
        written += t2p_write_pdf_stream_length(streamlen, output);
        written += t2p_write_pdf_obj_end(output);
        if (t2p->tiff_transferfunctioncount != 0)
        {
            t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
            written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
            written += t2p_write_pdf_transfer(t2p, output);
            written += t2p_write_pdf_obj_end(output);
            for (i = 0; i < t2p->tiff_transferfunctioncount; i++)
            {
                t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                    _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
                written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
                written += t2p_write_pdf_stream_dict_start(output);
                written += t2p_write_pdf_transfer_dict(t2p, output, i);
                written += t2p_write_pdf_stream_dict_end(output);
                written += t2p_write_pdf_stream_start(output);
                /* streamlen=written; */ /* value not used */
                written += t2p_write_pdf_transfer_stream(t2p, output, i);
                /* streamlen=written-streamlen; */ /* value not used */
                written += t2p_write_pdf_stream_end(output);
                written += t2p_write_pdf_obj_end(output);
            }
        }
        if ((t2p->pdf_colorspace & T2P_CS_PALETTE) != 0)
        {
            t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
            t2p->pdf_palettecs = t2p->pdf_xrefcount;
            written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
            written += t2p_write_pdf_stream_dict_start(output);
            written +=
                t2p_write_pdf_stream_dict(t2p->pdf_palettesize, 0, output);
            written += t2p_write_pdf_stream_dict_end(output);
            written += t2p_write_pdf_stream_start(output);
            /* streamlen=written; */ /* value not used */
            written += t2p_write_pdf_xobject_palettecs_stream(t2p, output);
            /* streamlen=written-streamlen; */ /* value not used */
            written += t2p_write_pdf_stream_end(output);
            written += t2p_write_pdf_obj_end(output);
        }
        if ((t2p->pdf_colorspace & T2P_CS_ICCBASED) != 0)
        {
            t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
            t2p->pdf_icccs = t2p->pdf_xrefcount;
            written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
            written += t2p_write_pdf_stream_dict_start(output);
            written += t2p_write_pdf_xobject_icccs_dict(t2p, output);
            written += t2p_write_pdf_stream_dict_end(output);
            written += t2p_write_pdf_stream_start(output);
            /* streamlen=written; */ /* value not used */
            written += t2p_write_pdf_xobject_icccs_stream(t2p, output);
            /* streamlen=written-streamlen; */ /* value not used */
            written += t2p_write_pdf_stream_end(output);
            written += t2p_write_pdf_obj_end(output);
        }
        if (t2p->tiff_tiles[t2p->pdf_page].tiles_tilecount != 0)
        {
            for (i2 = 0; i2 < t2p->tiff_tiles[t2p->pdf_page].tiles_tilecount;
                 i2++)
            {
                t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                    _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
                written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
                written += t2p_write_pdf_stream_dict_start(output);
                written +=
                    t2p_write_pdf_xobject_stream_dict(i2 + 1, t2p, output);
                written += t2p_write_pdf_stream_dict_end(output);
                written += t2p_write_pdf_stream_start(output);
                streamlen = written;
                t2p_read_tiff_size_tile(t2p, input, i2);
                if (t2p->tiff_maxdatasize &&
                    (t2p->tiff_datasize > t2p->tiff_maxdatasize))
                {
                    TIFFError(TIFF2PDF_MODULE,
                              "Allocation of %" PRIu64
                              " bytes is forbidden. Limit is %" PRIu64
                              ". Use -m option to change limit",
                              (uint64_t)t2p->tiff_datasize,
                              (uint64_t)t2p->tiff_maxdatasize);
                    t2p->t2p_error = T2P_ERR_ERROR;
                    return (0);
                }
                written += t2p_readwrite_pdf_image_tile(t2p, input, output, i2);
                t2p_write_advance_directory(t2p, output);
                output = t2p->output;
                if (t2p->t2p_error != T2P_ERR_OK)
                {
                    return (0);
                }
                streamlen = written - streamlen;
                written += t2p_write_pdf_stream_end(output);
                written += t2p_write_pdf_obj_end(output);
                t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                    _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
                written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
                written += t2p_write_pdf_stream_length(streamlen, output);
                written += t2p_write_pdf_obj_end(output);
            }
        }
        else
        {
            t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
            written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
            written += t2p_write_pdf_stream_dict_start(output);
            written += t2p_write_pdf_xobject_stream_dict(0, t2p, output);
            written += t2p_write_pdf_stream_dict_end(output);
            written += t2p_write_pdf_stream_start(output);
            streamlen = written;
            t2p_read_tiff_size(t2p, input);
            if (t2p->tiff_maxdatasize &&
                (t2p->tiff_datasize > t2p->tiff_maxdatasize))
            {
                TIFFError(TIFF2PDF_MODULE,
                          "Allocation of %" PRIu64
                          " bytes is forbidden. Limit is %" PRIu64
                          ". Use -m option to change limit",
                          (uint64_t)t2p->tiff_datasize,
                          (uint64_t)t2p->tiff_maxdatasize);
                t2p->t2p_error = T2P_ERR_ERROR;
                return (0);
            }
            written += t2p_readwrite_pdf_image(t2p, input, output);
            t2p_write_advance_directory(t2p, output);
            output = t2p->output;
            if (t2p->t2p_error != T2P_ERR_OK)
            {
                return (0);
            }
            streamlen = written - streamlen;
            written += t2p_write_pdf_stream_end(output);
            written += t2p_write_pdf_obj_end(output);
            t2p->pdf_xrefoffsets[t2p->pdf_xrefcount++] =
                _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
            written += t2p_write_pdf_obj_start(t2p->pdf_xrefcount, output);
            written += t2p_write_pdf_stream_length(streamlen, output);
            written += t2p_write_pdf_obj_end(output);
        }
    }
    t2p->pdf_startxref = _TIFFCastSSizeToUInt32(written, "t2p_write_pdf");
    written += t2p_write_pdf_xreftable(t2p, output);
    written += t2p_write_pdf_trailer(t2p, output);
    t2p_disable(output);

    return (written);
}
