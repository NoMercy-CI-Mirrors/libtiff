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

#include <errno.h>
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

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

static void t2p_write_advance_directory(T2P *, TIFF *);
static tsize_t t2p_write_pdf_header(T2P *, TIFF *);
static tsize_t t2p_write_pdf_obj_start(uint32_t, TIFF *);
static tsize_t t2p_write_pdf_obj_end(TIFF *);
static tsize_t t2p_write_pdf_string(const char *, TIFF *);
static tsize_t t2p_write_pdf_stream_start(TIFF *);
static tsize_t t2p_write_pdf_stream_end(TIFF *);
static tsize_t t2p_write_pdf_stream_dict_start(TIFF *);
static tsize_t t2p_write_pdf_stream_dict_end(TIFF *);
static tsize_t t2p_write_pdf_stream_length(tsize_t, TIFF *);
static tsize_t t2p_write_pdf_catalog(T2P *, TIFF *);
static tsize_t t2p_write_pdf_info(T2P *, TIFF *, TIFF *);
static void t2p_pdf_currenttime(T2P *);
static void t2p_pdf_tifftime(T2P *, TIFF *);
static tsize_t t2p_write_pdf_pages(T2P *, TIFF *);
static tsize_t t2p_write_pdf_page(uint32_t, T2P *, TIFF *);
static tsize_t t2p_write_pdf_page_content_stream(T2P *, TIFF *);
static tsize_t t2p_write_pdf_xreftable(T2P *, TIFF *);
static tsize_t t2p_write_pdf_trailer(T2P *, TIFF *);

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

tsize_t t2p_write_pdf_stream(tdata_t buffer, tsize_t len, TIFF *output)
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

tsize_t t2p_write_pdf_stream_dict(tsize_t len, uint32_t number, TIFF *output)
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

tsize_t t2p_write_pdf(T2P *t2p, TIFF *input, TIFF *output)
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
