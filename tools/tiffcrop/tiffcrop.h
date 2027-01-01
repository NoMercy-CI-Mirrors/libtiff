/* tiffcrop.c -- a port of tiffcp.c extended to include manipulations of
 * the image data through additional options listed below
 *
 * Original code:
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 * Additions (c) Richard Nolde 2006-2010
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
 * IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS OR ANY OTHER COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL
 * DAMAGES OF ANY KIND, OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND
 * ON ANY THEORY OF LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE
 * OR PERFORMANCE OF THIS SOFTWARE.
 */

#ifndef TIFFCROP_H
#define TIFFCROP_H

/**
 * @file tiffcrop.h
 * @brief Declarations private to the modules of the tiffcrop tool.
 */

#include <limits.h>
#include <stdint.h>
#include <stdio.h>

#include "tiffio.h"

#ifndef EXIT_SUCCESS
#define EXIT_SUCCESS 0
#endif
#ifndef EXIT_FAILURE
#define EXIT_FAILURE 1
#endif

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

#define TRUE 1
#define FALSE 0

/*
 * Definitions and data structures required to support cropping and image
 * manipulations.
 */

#define EDGE_TOP 1
#define EDGE_LEFT 2
#define EDGE_BOTTOM 3
#define EDGE_RIGHT 4

#define MIRROR_HORIZ 1
#define MIRROR_VERT 2
#define MIRROR_BOTH 3
#define ROTATECW_90 8
#define ROTATECW_180 16
#define ROTATECW_270 32
#define ROTATE_ANY (ROTATECW_90 | ROTATECW_180 | ROTATECW_270)

#define CROP_NONE                                                              \
    0 /* "-S" -> Page_MODE_ROWSCOLS and page->rows/->cols != 0                 \
       */
#define CROP_MARGINS 1  /* "-m" */
#define CROP_WIDTH 2    /* "-X" */
#define CROP_LENGTH 4   /* "-Y" */
#define CROP_ZONES 8    /* "-Z" */
#define CROP_REGIONS 16 /* "-z" */
#define CROP_ROTATE 32
#define CROP_MIRROR 64
#define CROP_INVERT 128

/* Modes for writing out images and selections */
#define ONE_FILE_COMPOSITE 0       /* One file, sections combined sections */
#define ONE_FILE_SEPARATED 1       /* One file, sections to new IFDs */
#define FILE_PER_IMAGE_COMPOSITE 2 /* One file per image, combined sections */
#define FILE_PER_IMAGE_SEPARATED 3 /* One file per input image */
#define FILE_PER_SELECTION 4       /* One file per selection */

#define COMPOSITE_IMAGES 0 /* Selections combined into one image */
#define SEPARATED_IMAGES 1 /* Selections saved to separate images */

#define MAX_REGIONS 8   /* number of regions to extract from a single page */
#define MAX_OUTBUFFS 8  /* must match larger of zones or regions */
#define MAX_SECTIONS 32 /* number of sections per page to write to output */
#define MAX_IMAGES                                                             \
    2048              /* number of images in discrete list, not in the file    \
                       */
#define MAX_SAMPLES 8 /* maximum number of samples per pixel supported */

#define DUMP_NONE 0
#define DUMP_TEXT 1
#define DUMP_RAW 2

/* Some conversion subroutines require image buffers, which are at least 3 bytes
 * larger than the necessary size for the image itself. */
#define NUM_BUFF_OVERSIZE_BYTES 3

/* Offsets into buffer for margins and fixed width and length segments */
struct offset
{
    uint32_t tmargin;
    uint32_t lmargin;
    uint32_t bmargin;
    uint32_t rmargin;
    uint32_t crop_width;
    uint32_t crop_length;
    uint32_t startx;
    uint32_t endx;
    uint32_t starty;
    uint32_t endy;
};

/* Description of a zone within the image. Position 1 of 3 zones would be
 * the first third of the image. These are computed after margins and
 * width/length requests are applied so that you can extract multiple
 * zones from within a larger region for OCR or barcode recognition.
 */

struct buffinfo
{
    size_t size;           /* size of this buffer */
    unsigned char *buffer; /* address of the allocated buffer */
};

struct zone
{
    int position; /* ordinal of segment to be extracted */
    int total;    /* total equal sized divisions of crop area */
};

struct pageseg
{
    uint32_t x1;       /* index of left edge */
    uint32_t x2;       /* index of right edge */
    uint32_t y1;       /* index of top edge */
    uint32_t y2;       /* index of bottom edge */
    int position;      /* ordinal of segment to be extracted */
    int total;         /* total equal sized divisions of crop area */
    uint32_t buffsize; /* size of buffer needed to hold the cropped zone */
};

struct coordpairs
{
    double X1; /* index of left edge in current units */
    double X2; /* index of right edge in current units */
    double Y1; /* index of top edge in current units */
    double Y2; /* index of bottom edge in current units */
};

struct region
{
    uint32_t x1;       /* pixel offset of left edge */
    uint32_t x2;       /* pixel offset of right edge */
    uint32_t y1;       /* pixel offset of top edge */
    uint32_t y2;       /* picel offset of bottom edge */
    uint32_t width;    /* width in pixels */
    uint32_t length;   /* length in pixels */
    uint32_t buffsize; /* size of buffer needed to hold the cropped region */
};

/* Cropping parameters from command line and image data
 * Note: This should be renamed to proc_opts and expanded to include all current
 * globals if possible, but each function that accesses global variables will
 * have to be redone.
 */
struct crop_mask
{
    double
        width; /* Selection width for master crop region in requested units */
    double
        length; /* Selection length for master crop region in requested units */
    double margins[4];        /* Top, left, bottom, right margins */
    float xres;               /* Horizontal resolution read from image*/
    float yres;               /* Vertical resolution read from image */
    uint32_t combined_width;  /* Width of combined cropped zones */
    uint32_t combined_length; /* Length of combined cropped zones */
    uint32_t
        bufftotal; /* Size of buffer needed to hold all the cropped region */
    uint16_t img_mode; /* Composite or separate images created from zones or
                          regions */
    uint16_t
        exp_mode; /* Export input images or selections to one or more files */
    uint16_t crop_mode; /* Crop options to be applied */
    uint16_t res_unit;  /* Resolution unit for margins and selections */
    uint16_t
        edge_ref; /* Reference edge for sections extraction and combination */
    uint16_t rotation; /* Clockwise rotation of the extracted region or image */
    uint16_t mirror;   /* Mirror extracted region or image horizontally or
                          vertically */
    uint16_t invert;   /* Invert the color map of image or region */
    uint16_t photometric; /* Status of photometric interpretation for inverted
                             image */
    uint16_t selections;  /* Number of regions or zones selected */
    uint16_t regions; /* Number of regions delimited by corner coordinates */
    struct region
        regionlist[MAX_REGIONS]; /* Regions within page or master crop region */
    uint16_t zones; /* Number of zones delimited by Ordinal:Total requested */
    struct zone zonelist[MAX_REGIONS]; /* Zones indices to define a region */
    struct coordpairs corners[MAX_REGIONS]; /* Coordinates of upper left and
                                               lower right corner */
};

#define ORIENTATION_NONE 0
#define ORIENTATION_PORTRAIT 1
#define ORIENTATION_LANDSCAPE 2
#define ORIENTATION_AUTO 16

#define PAGE_MODE_NONE 0
#define PAGE_MODE_RESOLUTION 1
#define PAGE_MODE_PAPERSIZE 2
#define PAGE_MODE_MARGINS 4
#define PAGE_MODE_ROWSCOLS 8 /* for -S option */

#define INVERT_DATA_ONLY 10
#define INVERT_DATA_AND_TAG 11

/* Structure to define input image parameters */
struct image_data
{
    float xres;
    float yres;
    uint32_t width;
    uint32_t length;
    uint16_t res_unit;
    uint16_t bps;
    uint16_t spp;
    uint16_t planar;
    uint16_t photometric;
    uint16_t orientation;
    uint16_t compression;
    uint16_t adjustments;
};

/* Structure to define the output image modifiers */
struct pagedef
{
    char name[16];
    double width;      /* width in pixels */
    double length;     /* length in pixels */
    double hmargin;    /* margins to subtract from width of sections */
    double vmargin;    /* margins to subtract from height of sections */
    double hres;       /* horizontal resolution for output */
    double vres;       /* vertical resolution for output */
    uint32_t mode;     /* bitmask of modifiers to page format */
    uint16_t res_unit; /* resolution unit for output image */
    unsigned int rows; /* number of section rows */
    unsigned int cols; /* number of section cols */
    uint32_t total_sections;
    unsigned int orient; /* portrait, landscape, seascape, auto */
};

struct dump_opts
{
    int debug;
    int format;
    int level;
    char mode[4];
    char infilename[PATH_MAX + 1];
    char outfilename[PATH_MAX + 1];
    FILE *infile;
    FILE *outfile;
};

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Whether the output is tiled, or -1 to follow the input. */
    extern int tiffcrop_outtiled;

    /** @brief Tile width of the output (-w). */
    extern uint32_t tiffcrop_tilewidth;

    /** @brief Tile length of the output (-l). */
    extern uint32_t tiffcrop_tilelength;

    /** @brief PlanarConfiguration of the output (-p). */
    extern uint16_t tiffcrop_config;

    /** @brief Compression of the output (-c). */
    extern uint16_t tiffcrop_compression;

    /** @brief Predictor of the output. */
    extern uint16_t tiffcrop_predictor;

    /** @brief FillOrder of the output (-f). */
    extern uint16_t tiffcrop_fillorder;

    /** @brief Rows per strip of the output (-r). */
    extern uint32_t tiffcrop_rowsperstrip;

    /** @brief Group 3 options of the output. */
    extern uint32_t tiffcrop_g3opts;

    /** @brief Non-zero to ignore read errors (-i). */
    extern int tiffcrop_ignore;

    /** @brief Group 3 options given with -c. */
    extern uint32_t tiffcrop_defg3opts;

    /** @brief JPEG quality. */
    extern int tiffcrop_quality;

    /** @brief JPEG colour mode. */
    extern int tiffcrop_jpegcolormode;

    /** @brief Compression given with -c. */
    extern uint16_t tiffcrop_defcompression;

    /** @brief Predictor given with -c. */
    extern uint16_t tiffcrop_defpredictor;

    /** @brief Number of the next output page. */
    extern int tiffcrop_pageNum;

    /** @brief Size of the read buffer, for bounds checks. */
    extern tmsize_t tiffcrop_check_buffsize;

    /** @brief The allocation limit in bytes, or 0 for none (-k). */
    extern tmsize_t tiffcrop_maxMalloc;

    /** @brief Allocate, refusing more than the -k limit. */
    void *tiffcrop_limitMalloc(tmsize_t s);

    /** @brief Print the usage text and exit with the given status. */
    void tiffcrop_usage(int code) TIFF_ATTRIBUTE((__noreturn__));

    /** @brief Read the command line into the settings. */
    void tiffcrop_process_command_opts(
        int argc, char *argv[], char *mp, char *mode, uint32_t *dirnum,
        uint16_t *defconfig, uint16_t *deffillorder, uint32_t *deftilewidth,
        uint32_t *deftilelength, uint32_t *defrowsperstrip,
        struct crop_mask *crop_data, struct pagedef *page,
        struct dump_opts *dump, unsigned int *imagelist,
        unsigned int *image_count);

    /** @brief Open or continue the output file; 0, or 1 on error. */
    int tiffcrop_update_output_file(TIFF **tiffout, char *mode, int autoindex,
                                    char *outname, unsigned int *page);

    /** @brief Write bytes to a dump file as text or raw. */
    int tiffcrop_dump_data(FILE *dumpfile, int format, const char *dump_tag,
                           unsigned char *data, uint32_t count);

    /** @brief Write a byte to a dump file. */
    int tiffcrop_dump_byte(FILE *dumpfile, int format, const char *dump_tag,
                           unsigned char data);

    /** @brief Write a 16-bit value to a dump file. */
    int tiffcrop_dump_short(FILE *dumpfile, int format, const char *dump_tag,
                            uint16_t data);

    /** @brief Write a 32-bit value to a dump file. */
    int tiffcrop_dump_long(FILE *dumpfile, int format, const char *dump_tag,
                           uint32_t data);

    /** @brief Write a 64-bit value to a dump file. */
    int tiffcrop_dump_wide(FILE *dumpfile, int format, const char *dump_tag,
                           uint64_t data);

    /** @brief Write a formatted message to a dump file. */
    void tiffcrop_dump_info(FILE *dumpfile, int format, const char *prefix,
                            const char *msg, ...)
        TIFF_ATTRIBUTE((__format__(__printf__, 4, 5)));

    /** @brief Write rows of a buffer to a dump file. */
    int tiffcrop_dump_buffer(FILE *dumpfile, int format, uint32_t rows,
                             uint32_t width, uint32_t row, unsigned char *buff);

    /** @brief The bit offset of a column of samples. */
    int tiffcrop_computeBitOffset32(uint32_t *offset, uint32_t col,
                                    uint16_t spp, uint16_t bps,
                                    const char *where);

    /** @brief The bit offset of a sample in a column. */
    int tiffcrop_computeSampleBitOffset32(uint32_t *offset, uint32_t col,
                                          tsample_t sample, uint16_t spp,
                                          uint16_t bps, const char *where);

    /** @brief The bytes of a row of samples. */
    int tiffcrop_computeRowSize32(uint32_t *row_size, uint32_t width,
                                  uint16_t spp, uint16_t bps,
                                  const char *where);

    /** @brief A buffer size with the oversize bytes added. */
    int tiffcrop_computePaddedSize(tmsize_t *padded_size, tmsize_t size,
                                   const char *where);

    /** @brief The bytes of a cropped region. */
    int tiffcrop_computeCropBufferSize32(uint32_t *buffer_size, uint32_t width,
                                         uint32_t length, uint16_t spp,
                                         uint16_t bps, const char *where);

    /** @brief Copy one sample of each pixel, whole bytes. */
    int tiffcrop_extractContigSamplesBytes(uint8_t *in, uint8_t *out,
                                           uint32_t cols, tsample_t sample,
                                           uint16_t spp, uint16_t bps,
                                           tsample_t count, uint32_t start,
                                           uint32_t end);

    /** @brief Copy samples of up to 8 bits to a bit offset. */
    int tiffcrop_extractContigSamplesShifted8bits(
        uint8_t *in, uint8_t *out, uint32_t cols, tsample_t sample,
        uint16_t spp, uint16_t bps, tsample_t count, uint32_t start,
        uint32_t end, int shift);

    /** @brief Copy samples of up to 16 bits to a bit offset. */
    int tiffcrop_extractContigSamplesShifted16bits(
        uint8_t *in, uint8_t *out, uint32_t cols, tsample_t sample,
        uint16_t spp, uint16_t bps, tsample_t count, uint32_t start,
        uint32_t end, int shift);

    /** @brief Copy samples of up to 24 bits to a bit offset. */
    int tiffcrop_extractContigSamplesShifted24bits(
        uint8_t *in, uint8_t *out, uint32_t cols, tsample_t sample,
        uint16_t spp, uint16_t bps, tsample_t count, uint32_t start,
        uint32_t end, int shift);

    /** @brief Copy samples of up to 32 bits to a bit offset. */
    int tiffcrop_extractContigSamplesShifted32bits(
        uint8_t *in, uint8_t *out, uint32_t cols, tsample_t sample,
        uint16_t spp, uint16_t bps, tsample_t count, uint32_t start,
        uint32_t end, int shift);

    /** @brief Copy one sample plane to a strip buffer. */
    int tiffcrop_extractContigSamplesToBuffer(uint8_t *out, uint8_t *in,
                                              uint32_t rows, uint32_t cols,
                                              tsample_t sample, uint16_t spp,
                                              uint16_t bps,
                                              struct dump_opts *dump);

    /** @brief Copy one sample plane to a tile buffer. */
    int tiffcrop_extractContigSamplesToTileBuffer(
        uint8_t *out, uint8_t *in, uint32_t rows, uint32_t cols,
        uint32_t imagewidth, uint32_t local_tilewidth, tsample_t sample,
        uint16_t count, uint16_t spp, uint16_t bps, struct dump_opts *dump);

    /** @brief Interleave planes of whole-byte samples. */
    int tiffcrop_combineSeparateSamplesBytes(unsigned char *srcbuffs[],
                                             unsigned char *out, uint32_t cols,
                                             uint32_t rows, uint16_t spp,
                                             uint16_t bps, FILE *dumpfile,
                                             int format, int level);

    /** @brief Interleave planes of up to 8 bits. */
    int tiffcrop_combineSeparateSamples8bits(uint8_t *in[], uint8_t *out,
                                             uint32_t cols, uint32_t rows,
                                             uint16_t spp, uint16_t bps,
                                             FILE *dumpfile, int format,
                                             int level);

    /** @brief Interleave planes of up to 16 bits. */
    int tiffcrop_combineSeparateSamples16bits(uint8_t *in[], uint8_t *out,
                                              uint32_t cols, uint32_t rows,
                                              uint16_t spp, uint16_t bps,
                                              FILE *dumpfile, int format,
                                              int level);

    /** @brief Interleave planes of up to 24 bits. */
    int tiffcrop_combineSeparateSamples24bits(uint8_t *in[], uint8_t *out,
                                              uint32_t cols, uint32_t rows,
                                              uint16_t spp, uint16_t bps,
                                              FILE *dumpfile, int format,
                                              int level);

    /** @brief Interleave planes of up to 32 bits. */
    int tiffcrop_combineSeparateSamples32bits(uint8_t *in[], uint8_t *out,
                                              uint32_t cols, uint32_t rows,
                                              uint16_t spp, uint16_t bps,
                                              FILE *dumpfile, int format,
                                              int level);

    /** @brief Interleave tile planes of whole-byte samples. */
    int tiffcrop_combineSeparateTileSamplesBytes(unsigned char *srcbuffs[],
                                                 unsigned char *out,
                                                 uint32_t cols, uint32_t rows,
                                                 uint32_t imagewidth,
                                                 uint32_t tw, uint16_t spp,
                                                 uint16_t bps);

    /** @brief Interleave tile planes of up to 8 bits. */
    int tiffcrop_combineSeparateTileSamples8bits(uint8_t *in[], uint8_t *out,
                                                 uint32_t cols, uint32_t rows,
                                                 uint32_t imagewidth,
                                                 uint32_t tw, uint16_t spp,
                                                 uint16_t bps, FILE *dumpfile,
                                                 int format, int level);

    /** @brief Interleave tile planes of up to 16 bits. */
    int tiffcrop_combineSeparateTileSamples16bits(uint8_t *in[], uint8_t *out,
                                                  uint32_t cols, uint32_t rows,
                                                  uint32_t imagewidth,
                                                  uint32_t tw, uint16_t spp,
                                                  uint16_t bps, FILE *dumpfile,
                                                  int format, int level);

    /** @brief Interleave tile planes of up to 24 bits. */
    int tiffcrop_combineSeparateTileSamples24bits(uint8_t *in[], uint8_t *out,
                                                  uint32_t cols, uint32_t rows,
                                                  uint32_t imagewidth,
                                                  uint32_t tw, uint16_t spp,
                                                  uint16_t bps, FILE *dumpfile,
                                                  int format, int level);

    /** @brief Interleave tile planes of up to 32 bits. */
    int tiffcrop_combineSeparateTileSamples32bits(uint8_t *in[], uint8_t *out,
                                                  uint32_t cols, uint32_t rows,
                                                  uint32_t imagewidth,
                                                  uint32_t tw, uint16_t spp,
                                                  uint16_t bps, FILE *dumpfile,
                                                  int format, int level);

    /** @brief Set the page layout to its defaults. */
    void tiffcrop_initPageSetup(struct pagedef *page, struct pageseg *pagelist,
                                struct buffinfo seg_buffs[]);

    /** @brief Set the image description to its defaults. */
    void tiffcrop_initImageData(struct image_data *image);

    /** @brief Set the crop settings to their defaults. */
    void tiffcrop_initCropMasks(struct crop_mask *cps);

    /** @brief Set the dump settings to their defaults. */
    void tiffcrop_initDumpOptions(struct dump_opts *dump);

    /** @brief Add to a 32-bit total, refusing overflow. */
    int tiffcrop_safeAccumUInt32(uint32_t *acc, uint32_t delta,
                                 const char *func, const char *what);

    /** @brief Work out the regions which the options select. */
    int tiffcrop_getCropOffsets(struct image_data *image,
                                struct crop_mask *crop, struct dump_opts *dump);

    /** @brief Work out the sections of the output pages. */
    int tiffcrop_computeOutputPixelOffsets(struct crop_mask *crop,
                                           struct image_data *image,
                                           struct pagedef *page,
                                           struct pageseg *sections,
                                           struct dump_opts *dump);

    /** @brief Read a whole directory into one contiguous buffer. */
    int tiffcrop_loadImage(TIFF *in, struct image_data *image,
                           struct dump_opts *dump, unsigned char **read_ptr);

    /** @brief Turn an image upright from its Orientation. */
    int tiffcrop_correct_orientation(struct image_data *image,
                                     unsigned char **work_buff_ptr);

    /** @brief Copy one section of an image to a buffer. */
    int tiffcrop_extractImageSection(struct image_data *image,
                                     struct pageseg *section,
                                     unsigned char *src_buff,
                                     unsigned char *sect_buff);

    /** @brief Write each selected region. */
    int tiffcrop_writeSelections(TIFF *in, TIFF **out, struct crop_mask *crop,
                                 struct image_data *image,
                                 struct dump_opts *dump,
                                 struct buffinfo seg_buffs[], char *mp,
                                 char *filename, unsigned int *page,
                                 unsigned int total_pages);

    /** @brief Write the sections of the output pages. */
    int
    tiffcrop_writeImageSections(TIFF *in, TIFF *out, struct image_data *image,
                                struct pagedef *page, struct pageseg *sections,
                                struct dump_opts *dump, unsigned char *src_buff,
                                unsigned char **sect_buff_ptr);

    /** @brief Allocate or enlarge the section buffer. */
    int tiffcrop_createImageSection(uint32_t sectsize,
                                    unsigned char **sect_buff_ptr);

    /** @brief Extract and transform each selected region. */
    int tiffcrop_processCropSelections(struct image_data *image,
                                       struct crop_mask *crop,
                                       unsigned char **read_buff_ptr,
                                       struct buffinfo seg_buffs[]);

    /** @brief Extract and transform the composite region. */
    int tiffcrop_createCroppedImage(struct image_data *image,
                                    struct crop_mask *crop,
                                    unsigned char **read_buff_ptr,
                                    unsigned char **crop_buff_ptr);

    /** @brief Write the cropped image as a directory. */
    int tiffcrop_writeCroppedImage(TIFF *in, TIFF *out,
                                   struct image_data *image,
                                   struct dump_opts *dump, uint32_t width,
                                   uint32_t length, unsigned char *crop_buff,
                                   int pagenum, int total_pages);

    /** @brief Rotate an image, replacing its buffer. */
    int tiffcrop_rotateImage(uint16_t rotation, struct image_data *image,
                             uint32_t *img_width, uint32_t *img_length,
                             unsigned char **ibuff_ptr, size_t *rot_buf_size,
                             int rot_image_params);

    /** @brief Reverse the pixels of a row, up to 8 bits. */
    int tiffcrop_reverseSamples8bits(uint16_t spp, uint16_t bps, uint32_t width,
                                     uint8_t *ibuff, uint8_t *obuff);

    /** @brief Reverse the pixels of a row, up to 16 bits. */
    int tiffcrop_reverseSamples16bits(uint16_t spp, uint16_t bps,
                                      uint32_t width, uint8_t *ibuff,
                                      uint8_t *obuff);

    /** @brief Reverse the pixels of a row, up to 24 bits. */
    int tiffcrop_reverseSamples24bits(uint16_t spp, uint16_t bps,
                                      uint32_t width, uint8_t *ibuff,
                                      uint8_t *obuff);

    /** @brief Reverse the pixels of a row, up to 32 bits. */
    int tiffcrop_reverseSamples32bits(uint16_t spp, uint16_t bps,
                                      uint32_t width, uint8_t *ibuff,
                                      uint8_t *obuff);

    /** @brief Mirror an image in place. */
    int tiffcrop_mirrorImage(uint16_t spp, uint16_t bps, uint16_t mirror,
                             uint32_t width, uint32_t length,
                             unsigned char *ibuff);

    /** @brief Invert the samples of an image in place. */
    int tiffcrop_invertImage(uint16_t photometric, uint16_t spp, uint16_t bps,
                             uint32_t width, uint32_t length,
                             unsigned char *work_buff);

#ifdef __cplusplus
}
#endif

#endif /* TIFFCROP_H */
