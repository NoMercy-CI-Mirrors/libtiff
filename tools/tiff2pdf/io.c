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

#include <stdio.h>

#include "tiff2pdf.h"
#include "tiffio.h"
#include "tiffiop.h"

void t2p_disable(TIFF *tif)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, TIFFClientdata(tif));
    t2p->outputdisable = 1;
}

void t2p_enable(TIFF *tif)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, TIFFClientdata(tif));
    t2p->outputdisable = 0;
}

/*
 * Procs for TIFFClientOpen
 */

tmsize_t t2pWriteFile(TIFF *tif, const void *data, tmsize_t size)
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

uint64_t t2pSeekFile(TIFF *tif, toff_t offset, int whence)
{
    thandle_t client = TIFFClientdata(tif);
    TIFFSeekProc proc = TIFFGetSeekProc(tif);
    if (proc)
    {
        return proc(client, offset, whence);
    }
    return (uint64_t)-1;
}

tmsize_t t2p_readproc(thandle_t handle, tdata_t data, tmsize_t size)
{
    (void)handle, (void)data, (void)size;
    return -1;
}

tmsize_t t2p_writeproc(thandle_t handle, tdata_t data, tmsize_t size)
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

uint64_t t2p_seekproc(thandle_t handle, uint64_t offset, int whence)
{
    T2P *t2p = TIFF_ALIGNED_CAST(T2P *, handle);
    if (t2p->outputdisable <= 0 && t2p->outputfile != stdout && t2p->outputfile)
    {
        return (uint64_t)_TIFF_fseek_f(t2p->outputfile, (_TIFF_off_t)offset,
                                       whence);
    }
    return offset;
}

int t2p_closeproc(thandle_t handle)
{
    /* main() owns the stream and checks the result of closing it. */
    (void)handle;
    return 0;
}

uint64_t t2p_sizeproc(thandle_t handle)
{
    (void)handle;
    return (uint64_t)-1;
}

int t2p_mapproc(thandle_t handle, void **data, toff_t *offset)
{
    (void)handle, (void)data, (void)offset;
    return -1;
}

void t2p_unmapproc(thandle_t handle, void *data, toff_t offset)
{
    (void)handle, (void)data, (void)offset;
}
