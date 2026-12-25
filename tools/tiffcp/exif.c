/*
 * Copyright (c) 1988-1997 Sam Leffler
 * Copyright (c) 1991-1997 Silicon Graphics, Inc.
 *
 *  Revised:  2/18/01 BAR -- added syntax for extracting single images from
 *                          multi-image TIFF files.
 *
 *    New syntax is:  sourceFileName,image#
 *
 * image# ranges from 0..<n-1> where n is the # of images in the file.
 * There may be no white space between the comma and the filename or
 * image number.
 *
 *    Example:   tiffcp source.tif,1 destination.tif
 *
 * Copies the 2nd image in source.tif to the destination.
 *
 *****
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

#include <ctype.h>
#include <stdio.h>

#include "tiffcp.h"
#include "tiffio.h"
#include "tiffiop.h"

static int cpExifTag(TIFF *, TIFF *, uint32_t);
static char *cpEncodeByteString(const uint8_t *, uint32_t);

/*
 * Copy the EXIF directory the input is positioned in to the output, and
 * point the EXIFIFD field of output directory outdir, which has just been
 * written with a reserved EXIFIFD entry, at the copy.
 */
int tiffcp_cpExif(TIFF *in, TIFF *out, tdir_t outdir)
{
    uint64_t out_exif_offset = 0;
    int tag_count = 0;
    int tag_index = 0;
    int copied = 0;

    TIFFFreeDirectory(out);
    if (TIFFCreateEXIFDirectory(out) != 0)
    {
        TIFFError(TIFFFileName(out), "Failed to create EXIF directory");
        return FALSE;
    }

    tag_count = TIFFGetTagListCount(in);
    for (tag_index = 0; tag_index < tag_count; ++tag_index)
    {
        uint32_t tag = TIFFGetTagListEntry(in, tag_index);

        if (tiffcp_cpExifTagCopyable(in, tag, FALSE) && cpExifTag(in, out, tag))
        {
            copied++;
        }
    }

    if (copied == 0)
    {
        /* No tag could be copied after all: drop the EXIF directory and
         * the reserved EXIFIFD entry rather than write an empty EXIF
         * directory. */
        TIFFFreeDirectory(out);
        if (!TIFFSetDirectory(out, outdir))
        {
            TIFFError(TIFFFileName(out),
                      "Failed to reselect output directory %" PRIu32,
                      (uint32_t)outdir);
            return FALSE;
        }
        TIFFUnsetField(out, TIFFTAG_EXIFIFD);
        return TIFFWriteDirectory(out);
    }

    if (!TIFFWriteCustomDirectory(out, &out_exif_offset))
    {
        TIFFError(TIFFFileName(out), "Failed to write EXIF directory");
        return FALSE;
    }
    if (!TIFFSetDirectory(out, outdir))
    {
        TIFFError(TIFFFileName(out),
                  "Failed to reselect output directory %" PRIu32
                  " after EXIF write",
                  (uint32_t)outdir);
        return FALSE;
    }
    if (!TIFFSetField(out, TIFFTAG_EXIFIFD, out_exif_offset))
    {
        TIFFError(TIFFFileName(out), "Failed to set the EXIFIFD field");
        return FALSE;
    }
    if (!TIFFWriteDirectory(out))
    {
        TIFFError(TIFFFileName(out),
                  "Failed to rewrite output directory %" PRIu32
                  " after EXIF write",
                  (uint32_t)outdir);
        return FALSE;
    }
    return TRUE;
}

static char *cpEncodeByteString(const uint8_t *raw_data, uint32_t value_count)
{
    tmsize_t encoded_size = 3;
    char *encoded = NULL;
    char *dst = NULL;
    uint32_t i = 0;

    for (i = 0; i < value_count; ++i)
    {
        const uint8_t value = raw_data[i];

        if (isprint(value) && value != '\\' && value != '"')
        {
            encoded_size += 1;
        }
        else if (value == '\t' || value == '\b' || value == '\r' ||
                 value == '\n' || value == '\v' || value == '\f' ||
                 value == '\\' || value == '"')
        {
            encoded_size += 2;
        }
        else
        {
            encoded_size += 4;
        }
    }

    encoded = (char *)tiffcp_limitMalloc(encoded_size);
    if (encoded == NULL)
    {
        return NULL;
    }

    dst = encoded;
    *dst++ = '"';
    for (i = 0; i < value_count; ++i)
    {
        const uint8_t value = raw_data[i];

        if (isprint(value) && value != '\\' && value != '"')
        {
            *dst++ = (char)value;
            continue;
        }

        *dst++ = '\\';
        switch (value)
        {
            case '\t':
                *dst++ = 't';
                break;
            case '\b':
                *dst++ = 'b';
                break;
            case '\r':
                *dst++ = 'r';
                break;
            case '\n':
                *dst++ = 'n';
                break;
            case '\v':
                *dst++ = 'v';
                break;
            case '\f':
                *dst++ = 'f';
                break;
            case '\\':
                *dst++ = '\\';
                break;
            case '"':
                *dst++ = '"';
                break;
            default:
                *dst++ = (char)('0' + ((value >> 6) & 0x07));
                *dst++ = (char)('0' + ((value >> 3) & 0x07));
                *dst++ = (char)('0' + (value & 0x07));
                break;
        }
    }
    *dst++ = '"';
    *dst = '\0';
    return encoded;
}

/*
 * Warn that the MakerNote is not copied, showing the start of the payload
 * as an escaped string so that simple MakerNotes can be restored by hand.
 */
static void cpExifWarnMakerNote(TIFF *in)
{
    const TIFFField *fip = TIFFFieldWithTag(in, EXIFTAG_MAKERNOTE);
    uint32_t value_count = 0;
    uint32_t shown_count = 0;
    uint8_t *value_data = NULL;
    char *encoded = NULL;
    int have_value = 0;

    /* TIFFGetField() writes the count at the width given by the field's
     * read count: 32 bits for TIFF_VARIABLE2 and 16 bits otherwise. */
    if (fip != NULL && TIFFFieldReadCount(fip) == TIFF_VARIABLE2)
    {
        uint32_t count32 = 0;

        have_value = TIFFGetField(in, EXIFTAG_MAKERNOTE, &count32, &value_data);
        value_count = count32;
    }
    else
    {
        uint16_t count16 = 0;

        have_value = TIFFGetField(in, EXIFTAG_MAKERNOTE, &count16, &value_data);
        value_count = count16;
    }
    if (have_value)
    {
        shown_count = value_count < 128 ? value_count : 128;
        encoded = cpEncodeByteString(value_data, shown_count);
    }
    if (encoded != NULL)
    {
        TIFFWarning(TIFFFileName(in),
                    "Not copying EXIF tag MakerNote (%u) because it might "
                    "contain absolute file offsets. Encoded value (%u of %u "
                    "bytes): %s",
                    (unsigned)EXIFTAG_MAKERNOTE, (unsigned)shown_count,
                    (unsigned)value_count, encoded);
        _TIFFfree(encoded);
    }
    else
    {
        TIFFWarning(TIFFFileName(in),
                    "Not copying EXIF tag MakerNote (%u) because it might "
                    "contain absolute file offsets",
                    (unsigned)EXIFTAG_MAKERNOTE);
    }
}

/*
 * Return whether tag is in libtiff's EXIF field table.  A field that is
 * not anonymous is not necessarily an EXIF field: when reading a custom
 * directory, libtiff also registers known main-IFD tags, such as
 * DNGVersion, which the output EXIF directory cannot hold.
 */
static int cpIsExifTableTag(uint32_t tag)
{
    const TIFFFieldArray *exif_fields = _TIFFGetExifFields();
    uint32_t i;

    if (exif_fields == NULL)
    {
        return FALSE;
    }
    for (i = 0; i < exif_fields->count; ++i)
    {
        if (exif_fields->fields[i].field_tag == tag)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Decide whether an EXIF tag of the directory the input is positioned in
 * can be copied to the output, warning once about each tag that cannot
 * when warn is set.  The MakerNote may hold absolute file offsets that
 * silently go stale when its payload is copied into another file, so it
 * is never copied.  IFD-valued tags, such as the Interoperability IFD
 * link, would be copied as a stale file offset.  Tags that are not in
 * libtiff's EXIF field table cannot be written to the output directory.
 */
int tiffcp_cpExifTagCopyable(TIFF *in, uint32_t tag, int warn)
{
    const TIFFField *fip = TIFFFieldWithTag(in, tag);
    TIFFDataType type;

    if (tag == EXIFTAG_MAKERNOTE)
    {
        if (warn)
        {
            cpExifWarnMakerNote(in);
        }
        return FALSE;
    }
    if (fip == NULL || TIFFFieldIsAnonymous(fip) || !cpIsExifTableTag(tag))
    {
        if (warn)
        {
            TIFFWarning(TIFFFileName(in),
                        "Not copying unknown EXIF tag %" PRIu32, tag);
        }
        return FALSE;
    }
    type = TIFFFieldDataType(fip);
    if (type == TIFF_IFD || type == TIFF_IFD8)
    {
        if (warn)
        {
            TIFFWarning(TIFFFileName(in),
                        "Not copying EXIF tag \"%s\" (%" PRIu32
                        "): IFD-valued tags cannot be copied to another file",
                        TIFFFieldName(fip), tag);
        }
        return FALSE;
    }
    if (type == TIFF_NOTYPE)
    {
        if (warn)
        {
            TIFFWarning(TIFFFileName(in),
                        "Not copying EXIF tag \"%s\" (%" PRIu32
                        ") with unsupported data type %u",
                        TIFFFieldName(fip), tag, (unsigned)type);
        }
        return FALSE;
    }
    return TRUE;
}

/*
 * Copy one EXIF tag accepted by tiffcp_cpExifTagCopyable() from the input to
 * the output EXIF directory.  Returns 1 if the tag was copied and 0 if it was
 * skipped with a warning.
 */
static int cpExifTag(TIFF *in, TIFF *out, uint32_t tag)
{
    const TIFFField *fip = TIFFFieldWithTag(in, tag);
    int copied = 0;

    if (TIFFFieldPassCount(fip))
    {
        void *raw_data = NULL;

        if (TIFFFieldReadCount(fip) == TIFF_VARIABLE2)
        {
            uint32_t value_count = 0;

            if (TIFFGetField(in, tag, &value_count, &raw_data))
            {
                copied = TIFFSetField(out, tag, value_count, raw_data);
            }
        }
        else
        {
            uint16_t value_count = 0;

            if (TIFFGetField(in, tag, &value_count, &raw_data))
            {
                copied = TIFFSetField(out, tag, value_count, raw_data);
            }
        }
    }
    else if (TIFFFieldDataType(fip) == TIFF_ASCII)
    {
        char *raw_data = NULL;

        if (TIFFGetField(in, tag, &raw_data))
        {
            copied = TIFFSetField(out, tag, raw_data);
        }
    }
    else
    {
        int value_count = TIFFFieldReadCount(fip);

        if (value_count == TIFF_VARIABLE || value_count == TIFF_VARIABLE2)
        {
            value_count = 1;
        }
        else if (value_count == TIFF_SPP)
        {
            uint16_t samplesperpixel = 0;

            TIFFGetFieldDefaulted(in, TIFFTAG_SAMPLESPERPIXEL,
                                  &samplesperpixel);
            value_count = samplesperpixel;
        }

        if (value_count > 1)
        {
            void *raw_data = NULL;

            if (TIFFGetField(in, tag, &raw_data))
            {
                copied = TIFFSetField(out, tag, raw_data);
            }
        }
        else
        {
            switch (TIFFFieldDataType(fip))
            {
                case TIFF_BYTE:
                case TIFF_UNDEFINED:
                {
                    uint8_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_SBYTE:
                {
                    int8_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_SHORT:
                {
                    uint16_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_SSHORT:
                {
                    int16_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_LONG:
                {
                    uint32_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_SLONG:
                {
                    int32_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_LONG8:
                {
                    uint64_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_SLONG8:
                {
                    int64_t value = 0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_RATIONAL:
                case TIFF_SRATIONAL:
                    if (TIFFFieldSetGetSize(fip) == (int)sizeof(double))
                    {
                        double value = 0.0;
                        if (TIFFGetField(in, tag, &value))
                        {
                            copied = TIFFSetField(out, tag, value);
                        }
                    }
                    else
                    {
                        float value = 0.0f;
                        if (TIFFGetField(in, tag, &value))
                        {
                            copied = TIFFSetField(out, tag, (double)value);
                        }
                    }
                    break;
                case TIFF_FLOAT:
                {
                    float value = 0.0f;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, (double)value);
                    }
                    break;
                }
                case TIFF_DOUBLE:
                {
                    double value = 0.0;
                    if (TIFFGetField(in, tag, &value))
                    {
                        copied = TIFFSetField(out, tag, value);
                    }
                    break;
                }
                case TIFF_NOTYPE:
                case TIFF_ASCII:
                case TIFF_IFD:
                case TIFF_IFD8:
                default:
                    /* excluded by tiffcp_cpExifTagCopyable() or handled above
                     */
                    break;
            }
        }
    }

    if (!copied)
    {
        TIFFWarning(TIFFFileName(in),
                    "Not copying EXIF tag \"%s\" (%" PRIu32
                    "): it could not be read from the input or written to "
                    "the output",
                    TIFFFieldName(fip), tag);
    }
    return copied;
}
