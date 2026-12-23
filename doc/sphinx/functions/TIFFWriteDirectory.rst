TIFFWriteDirectory
==================

Synopsis
--------

.. highlight:: c

::

    #include <tiffio.h>

.. c:function:: int TIFFWriteDirectory(TIFF* tif)

.. c:function:: int TIFFRewriteDirectory(TIFF* tif)

.. c:function:: int TIFFCheckpointDirectory(TIFF* tif)

.. c:function:: void TIFFSetWriteOffset(TIFF* tif, toff_t off)

.. c:function:: int TIFFWriteCheck(TIFF* tif, int tiles, const char* module)

Description
-----------

:c:func:`TIFFWriteDirectory` will write the contents of the current
directory (IFD) to the file and setup to create a new directory (IFD)
using :c:func:`TIFFCreateDirectory`.
Applications only need to call :c:func:`TIFFWriteDirectory`
when writing multiple subfiles (images) to a single TIFF file.
This is called "multi-page TIFF" or "multi-image TIFF"
(see :doc:`/multi_page`).
:c:func:`TIFFWriteDirectory` is automatically called by
:c:func:`TIFFClose` and :c:func:`TIFFFlush` to write a modified
directory if the file is open for writing.

The :c:func:`TIFFRewriteDirectory` function operates similarly to
:c:func:`TIFFWriteDirectory`, but can be called with directories
previously read or written that already have an established location
in the file.  It will rewrite the directory, but instead of placing it
at its old location (as :c:func:`TIFFWriteDirectory` would, if the size
of the directory has not grown) it will
place them at the end of the file, correcting the pointer from the
preceding directory or file header to point to it's new location.  This
is particularly important in cases where the size of the directory and
pointed to data has grown, so it won't fit in the space available at the
old location.

The :c:func:`TIFFCheckpointDirectory` writes the current state of the
tiff directory into the file to make what is currently in the file
readable.  Unlike :c:func:`TIFFWriteDirectory`,
:c:func:`TIFFCheckpointDirectory` does not free up the directory data
structures in memory, so they can be updated (as strips/tiles are
written) and written again.  Reading such a partial file you will at
worst get a tiff read error for the first strip/tile encountered that
is incomplete, but you will at least get all the valid data in the file
before that.  When the file is complete, just use
:c:func:`TIFFWriteDirectory` as usual to finish it off cleanly.
A strip or tile that was partly written before the checkpoint is moved
to the end of the file when more data is written to it, so that it does
not overlap the checkpointed directory.

The :c:func:`TIFFSetWriteOffset` sets the current write offset for image data
(i.e.pixels). The offset for writing the directory (:ref:`IFD <ImageFileDirectory>`)
data is not affected.
This should only be used to set the offset to a known previous location
(very carefully), or to 0 so that the next write gets appended to the end
of the file.

The :c:func:`TIFFWriteCheck`  verify file is writable and that the directory
information is setup properly.  In doing the latter we also "freeze"
the state of the directory so that important information is not changed.

Return values
-------------

1 is returned when the contents are successfully written to the file.
Otherwise, 0 is returned if an error was encountered when writing
the directory contents.

If :c:func:`TIFFWriteDirectory` fails, the directory remains the current one,
and it and the strips or tiles that have reached the file are kept. If only
writing the directory failed, the call can be repeated. If the directory is new,
the file does not refer to it: the application can also call
:c:func:`TIFFCreateDirectory` to abandon the image and go on with another. A
directory that was already in the file can be left damaged, or no longer be
linked, if rewriting it fails.

If writing the pending image data failed (the first two messages below), the
rows that were buffered are lost. Repeating the call can then succeed, but
leaves that strip or tile empty or incomplete. Write the whole strip or tile
again first, with :c:func:`TIFFWriteEncodedStrip` or
:c:func:`TIFFWriteEncodedTile`, or with :c:func:`TIFFWriteScanline` from the
first row of the strip. :c:func:`TIFFWriteScanline` refuses its later rows until
then.

After writing the directory has failed, the tags can also be changed again, to
write another image instead. This applies to the tags that decide how the image
data is stored, such as ``BitsPerSample``, ``Compression``,
``PhotometricInterpretation`` or ``RowsPerStrip``, and to the codec settings
that are needed to decode it, such as ``Predictor``, ``Group3Options`` or
``JPEGTablesMode``. If any of them has changed when the next strip, tile or
scanline is written, all the earlier strips or tiles are dropped from the
directory. In a file opened for update, this includes those that were in the
file already. They are dropped only if the write succeeds. If it fails, for
example because the strip number is out of range, they are kept, and the tags
can be changed again.

In the file, the PixarLog and SGILog codecs set ``BitsPerSample``,
``SampleFormat`` and, for SGILog, ``SamplesPerPixel`` to describe the stored
data. If the call fails, these tags still have the values that describe the
samples passed by the application, so more image data of the same type can be
written without setting them again. ``ColorMap``, ``TransferFunction``,
``SMinSampleValue`` and ``SMaxSampleValue``, which these codecs remove when they
change ``BitsPerSample`` or ``SamplesPerPixel``, are not restored. To write
samples of another type, set ``PixarLogDataFmt`` or ``SGILogDataFmt``. If that
tag was not set before, ``BitsPerSample`` and ``SampleFormat`` can be set
instead.

If image data is not written again, the earlier strips or tiles are kept, and
the tags must still describe them. A change that does not affect how they are
decoded, such as correcting ``PhotometricInterpretation`` for uncompressed
data, can be made before the call is repeated. After any other change the call
fails, and the directory is not written, until the tags are restored or image
data is written. This also applies to :c:func:`TIFFCheckpointDirectory`,
:c:func:`TIFFRewriteDirectory` and :c:func:`TIFFFlush`, and to
:c:func:`TIFFClose`, which reports the error but cannot return it.

``ImageLength`` can be changed before the call is repeated only if the strips
already written still have the right number of rows. If the last strip was
shorter than ``RowsPerStrip``, it does not grow with the image: write it again,
whole, after increasing ``ImageLength``. This is checked only when the
directory write is repeated without writing image data first. If the image is
made shorter, this matters only for compression schemes whose strips record
their height, such as LERC, WebP and JPEG 2000, and for JPEG if
``RowsPerStrip`` is not set or if separate planes are subsampled vertically.

Diagnostics
-----------

All error messages are directed to the :c:func:`TIFFErrorExtR` routine.

``"Error post-encoding before directory write"``:

  Before writing the contents of the current directory, any pending data are
  flushed. This message indicates that an error occurred while doing this.

``"Error flushing data before directory write"``:

  Before writing the contents of the current directory, any pending data are
  flushed. This message indicates that an error occurred while doing this.

``%s: Cannot write the directory: tags changed since the last attempt failed no longer match the strips or tiles``:

  An earlier attempt to write the directory failed, and tags changed since
  then would make the strips or tiles already written decode differently.
  Nothing is written. Restore the tags, or write the image data again.

``%s: Cannot write the directory: ImageLength changed from %u to %u since the last attempt failed, but strip %u was written with %u rows, not %u``:

  An earlier attempt to write the directory failed, and the strip cannot be
  decoded with the new ``ImageLength``. Nothing is written. Restore
  ``ImageLength``, or write the strip again.

``"Cannot write directory, out of space"``:

  There was not enough space to allocate a temporary area for the directory
  that was to be written.

``"Error writing directory count"``:

  A write error occurred when writing the count of fields in the directory.

``"Error writing directory contents"``:

  A write error occurred when writing the directory fields.

``"Error writing directory link"``:

  A write error occurred when writing the link to the next directory.

``Error writing data for field "%s"``:

  A write error occurred when writing indirect data for the specified field.

``"Error writing TIFF header"``:

  A write error occurred when re-writing header at the front of the file.

``"Error fetching directory count"``:

  A read error occurred when fetching the directory count field for
  a previous directory.
  This can occur when setting up a link to the directory that is being
  written.

``"Error fetching directory link"``:

  A read error occurred when fetching the directory link field for
  a previous directory.
  This can occur when setting up a link to the directory that is being
  written.

See also
--------

:doc:`TIFFquery` (3tiff),
:doc:`TIFFOpen` (3tiff),
:doc:`TIFFCreateDirectory` (3tiff),
:doc:`TIFFCustomDirectory` (3tiff),
:doc:`TIFFSetDirectory` (3tiff),
:doc:`TIFFReadDirectory` (3tiff),
:doc:`TIFFError` (3tiff),
:doc:`/multi_page`,
:doc:`libtiff` (3tiff)
