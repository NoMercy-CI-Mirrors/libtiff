TIFFWriteScanline
=================

Synopsis
--------

.. highlight:: c

::

    #include <tiffio.h>

.. c:function:: int TIFFWriteScanline(TIFF* tif, void *buf, uint32_t row, uint16_t sample)

Description
-----------

Write data to a file at the specified row. The *sample* parameter is
used only if data are organized in separate planes
(``PlanarConfiguration`` = 2).
The data are assumed to be uncompressed and in the native bit- and
byte-order of the host machine. The data written to the file is
compressed according to the compression scheme of the current
TIFF directory (see further below). If the current scanline is past the
end of the current subfile, the ``ImageLength`` field is automatically
increased to include the scanline (except for ``PlanarConfiguration`` = 2,
where the ``ImageLength`` cannot be changed once the first data are
written). If the ``ImageLength`` is increased, the ``StripOffsets``
and ``StripByteCounts`` fields are similarly enlarged to reflect data
written past the previous end of image.  A scanline that cannot be written
next, because the compression scheme cannot skip to it or it would leave a
gap in uncompressed data, leaves them unchanged.  Other failures, such as an
encoder or write error, can leave them extended.

Notes
-----

The library writes encoded data using the native machine byte order.
Correctly implemented TIFF readers are expected to do any necessary
byte-swapping to correctly process image data with ``BitsPerSample``
greater than 8. The library hides bit-ordering differences: the caller
supplies image data in the bit order of the open mode (MSB-to-LSB unless
the file was opened with the ``L`` mode flag; see :doc:`TIFFOpen`), and
the stored data follows the ``FillOrder`` tag.  Any byte-swapping or bit
reversal the library applies is done in place and alters the caller's
buffer.

In C++ the *sample* parameter defaults to 0.

Once data are written to a file for the current directory, the values of
certain tags may not be altered; see :c:func:`TIFFSetField` for more
information.

:c:func:`TIFFFlushData` in the middle of a strip finishes the codec's work
on it.  Uncompressed data, PackBits and CCITT Group 3 data can then still be
continued with the next row.  For other compression schemes the strip can only be
written again from its first row, which replaces it; writing a later row of it
fails.  The same applies after :c:func:`TIFFWriteRawStrip` or
:c:func:`TIFFWriteEncodedStrip`.  In update mode, after a read of the strip,
it can only be written again from its first row whatever the compression
scheme, uncompressed data included.

Rows of a strip are normally written in order.  While none of an
uncompressed strip has been written to the file, so that the write buffer
holds it from its first row, a row of it that was already written can be
written again, in any order, and the strip continues from the row after it;
a row past the next unwritten row cannot be written, since it would leave a
gap.  Once part of the strip has been written to the file, by
:c:func:`TIFFFlushData` or because the write buffer was full, only its next
row can be written: the first row not yet written.  A compressed strip
cannot go back to a row its encoder has already taken, its first row
included, and such a write fails without changing the strip.

If writing the buffered data to the file fails, in this function,
:c:func:`TIFFFlushData` or :c:func:`TIFFWriteDirectory`, the rows that were
buffered are lost.  Later rows of the strip are then refused, whatever the
compression scheme, until the strip is written again from its first row.  If
only writing the directory fails, an uncompressed strip can be continued with
its next row, and a compressed one written again from its first row.

It is not possible to write scanlines to a file that uses a tiled
organization.  The routine :c:func:`TIFFIsTiled` can be used to
determine if the file is organized as tiles or strips.

Return values
-------------

:c:func:`TIFFWriteScanline` returns 1 for a successful write and -1 on
any error, including a failure of the codec to encode the row or to write
buffered data to the file.  It does not return 0.  libtiff 4.7.2 and
earlier could return 0 when the codec failed, so code that must also work
with those versions should treat any value other than 1 as an error.

Diagnostics
-----------

All error messages are directed to the :c:func:`TIFFErrorExtR` routine.

``%s: File not open for writing``:

  The file was opened for reading, not writing.

``"Can not write scanlines to a tiled image"``:

  An attempt was made to write a scanline to a tiled image. The image
  is assumed to be organized in tiles because the ``TileWidth`` and
  ``TileLength`` tags have been set with :c:func:`TIFFSetField`.

``"Compression algorithm does not support random access"``:

  Data was written in a non-sequential order to a file that uses a
  compression algorithm and that has ``RowsPerStrip`` greater than one.
  That is, data in the image is to be stored in a compressed form, and
  with multiple rows packed into a strip. In this case, the library
  does not support random access to the data. The data should either be
  written as entire strips, sequentially by rows, or the value of
  ``RowsPerStrip`` should be set to one.

``%s: Cannot go back to row %u of strip %u: the codec cannot write a row again``:

  A row of a compressed strip was written after a later row of the same
  strip.  The strip is unchanged and can be continued with its next row.

``%s: Cannot write row %u of strip %u next: only rows held in the write buffer, and the row after them, can be written``:

  A row of an uncompressed strip was written that would leave a gap after
  the rows written so far.

``%s: Cannot write row %u of strip %u next: part of the strip has already been written to the file, so only its next row, %u, can be written``:

  A row of an uncompressed strip other than its next row was written after
  part of the strip had been written to the file, by
  :c:func:`TIFFFlushData` or because the write buffer was full.  Rows can
  only be written again while the write buffer holds the strip from its
  first row.

``%s: Must set "ImageWidth" before writing data``:

  The image's width has not be set before the first write.
  See :c:func:`TIFFSetField` for information on how to do this.

``%s: Must set "PlanarConfiguration" before writing data``:

  The organization of data has not be defined before the first write.
  See :c:func:`TIFFSetField` for information on how to do this.

``Can not change "ImageLength" when using separate planes``:

  Separate image planes are being used (``PlanarConfiguration`` = 2),
  but the number of rows has not been specified before the first write.
  The library supports the dynamic growth of an image only when data
  are organized in a contiguous manner (``PlanarConfiguration`` = 1).

``"%d: Sample out of range, max %d"``:

  The *sample* parameter was greater than the value of the
  ``SamplesPerPixel`` tag.

``%s: No space for strip arrays``:

  There was not enough space for the arrays that hold strip offsets and
  byte counts.

``%s: Cannot write YCbCr data subsampled %ux%u by scanline: ...``:

  For contiguous subsampled YCbCr, other than JPEG and JPEG 2000, a row of
  data units is not a whole number of bytes for each of its rows, or
  ``RowsPerStrip`` is not a multiple of the vertical subsampling factor, so
  scanlines could not fill a strip.  Write the image by strip.

``Strip %u of YCbCr data subsampled %ux%u has %u rows written by scanline, which is not a multiple of %u``:

  The strip of such an image that was last written by scanline does not end
  on a whole row of data units.  Reported by :c:func:`TIFFFlush`,
  :c:func:`TIFFWriteDirectory`, :c:func:`TIFFRewriteDirectory` or
  :c:func:`TIFFClose` when the directory is written, and by
  :c:func:`TIFFWriteScanline` when a row of another strip is written: in an
  image that grows as it is written, only that shows that the strip is not
  the final one.  Write the strip by strip.

Bugs
----

Writing subsampled YCbCR data does not work correctly because, for
``PlanarConfiguration`` = 2 the size of a scanline is not calculated on
a per-sample basis, and for ``PlanarConfiguration`` = 1 the library
does not pack the block-interleaved samples: a scanline is a share of a
row of data units, and scanline writes that cannot fill a strip with whole
rows of them are refused (see above).

See also
--------

:doc:`TIFFOpen` (3tiff),
:doc:`TIFFWriteEncodedStrip` (3tiff),
:doc:`TIFFWriteRawStrip` (3tiff),
:doc:`libtiff` (3tiff)
