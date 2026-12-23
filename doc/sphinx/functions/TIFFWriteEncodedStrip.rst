TIFFWriteEncodedStrip
=====================

Synopsis
--------

.. highlight:: c

::

    #include <tiffio.h>

.. c:function:: tmsize_t TIFFWriteEncodedStrip(TIFF* tif, uint32_t strip, void *buf, tmsize_t size)

Description
-----------

Compress *size* bytes of raw data from *buf* and write the result to the
specified strip; replacing any previously written data. Note that the
value of *strip* is a "raw strip number".  That is, the caller must take
into account whether or not the data are organized in separate planes
(``PlanarConfiguration`` = 2).

Notes
-----

The library writes encoded data using the native machine byte order.
Correctly implemented TIFF readers are expected to do any necessary
byte-swapping to correctly process image data with ``BitsPerSample``
greater than 8.

The caller supplies image data in the bit order of the open mode
(MSB-to-LSB unless the file was opened with the ``L`` mode flag; see
:doc:`TIFFOpen`); the stored data follows the ``FillOrder`` tag.  Any
byte-swapping or bit reversal the library applies is done in place and
alters the caller's buffer.

The strip number must be valid according to the current settings of the
``ImageLength`` and ``RowsPerStrip`` tags.
An image may be dynamically grown by increasing the value of
``ImageLength`` prior to each call to ``TIFFWriteEncodedStrip``.
A strip that starts past the current ``ImageLength`` is refused. The first
strip can be written before ``ImageLength`` is set.

Return values
-------------

-1 is returned if an error was encountered. Otherwise, the value of
*size* is returned.

Diagnostics
-----------

All error messages are directed to the :c:func:`TIFFErrorExtR` routine.

``%s: File not open for writing``:

  The file was opened for reading, not writing.

``Can not write scanlines to a tiled image``:

  The image is assumed to be organized in tiles because the
  ``TileWidth`` and ``TileLength`` tags have been set with
  :c:func:`TIFFSetField`.

``%s: Must set "ImageWidth" before writing data\fP``:

  The image's width has not be set before the first write. See
  :c:func:`TIFFSetField` for information on how to do this.

``%s: Must set "PlanarConfiguration" before writing data``:

  The organization of data has not be defined before the first
  write. See :c:func:`TIFFSetField` for information on how to do
  this.

``%s: No space for strip arrays"``:

  There was not enough space for the arrays that hold strip offsets and
  byte counts.

``Invalid data size %d``:

  *size* is negative.

``Strip %u starts at row %u, past the image length of %u rows``:

  The strip starts past the end of the image: ``ImageLength`` was not
  increased before the strip was written, or was reduced after the strips
  were set up. The strip is refused before anything is changed, so a strip
  that :c:func:`TIFFWriteScanline` is writing can still be continued.

See also
--------

:doc:`TIFFOpen` (3tiff),
:doc:`TIFFWriteScanline` (3tiff),
:doc:`TIFFWriteRawStrip` (3tiff),
:doc:`libtiff` (3tiff)
