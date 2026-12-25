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

#include <string.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

#ifdef JPEG_SUPPORT
static int t2p_jpeg_frame_size(const unsigned char *, tsize_t, uint32_t *,
                               uint32_t *, uint64_t *);
static int t2p_read_jpeg_tile_frame(TIFF *, ttile_t, unsigned char **,
                                    tmsize_t *, uint32_t *, uint32_t *,
                                    tmsize_t);
#endif

#ifdef JPEG_SUPPORT
/* The bytes at the start of a JPEG tile read first to find its frame (SOF);
 * more are read only if its marker segments run past them. */
#define T2P_JPEG_HEADER_MAX ((tmsize_t)65536)
const unsigned char jpeg_soi_marker[] = {0xff, 0xd8};
const unsigned char jpeg_eoi_marker[] = {0xff, 0xd9};
const unsigned char jpeg_app14_marker[] = {0xff, 0xee, 0x00, 0x0e, 0x41, 0x64,
                                           0x6f, 0x62, 0x65, 0x00, 0x64, 0x00,
                                           0x00, 0x00, 0x00, 0x00};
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
int t2p_jpeg_data_has_marker(const unsigned char *data, tsize_t len,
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
void t2p_read_jpeg_padded_tiles(T2P *t2p, TIFF *input)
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
int t2p_jpeg_strips_share_tables(TIFF *input, tstrip_t *strip, tmsize_t limit)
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

#ifdef JPEG_SUPPORT
int t2p_process_jpeg_strip(unsigned char *strip, tsize_t *striplength,
                           unsigned char *buffer, tsize_t buffersize,
                           tsize_t *bufferoffset, tstrip_t no, tstrip_t stripes,
                           uint32_t height)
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
