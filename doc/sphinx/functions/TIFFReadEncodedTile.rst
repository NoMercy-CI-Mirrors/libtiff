TIFFReadEncodedTile
===================

Synopsis
--------

.. highlight:: c

::

    #include <tiffio.h>

.. c:function:: tmsize_t TIFFReadEncodedTile(TIFF* tif, uint32_t tile, void *buf, tmsize_t size)

Description
-----------

Read the specified tile of data and place up to *size* bytes of decompressed
information in the (user supplied) data buffer.

Notes
-----

The value of *tile* is a "raw tile number". That is, the caller must take
into account whether or not the data are organized in separate planes
(``PlanarConfiguration`` = 2).
:c:func:`TIFFComputeTile` automatically does this when converting an
(x,y,z,sample) coordinate quadruple to a tile number. To read a full tile
of data the data buffer should be at least as large as the value returned by
:c:func:`TIFFTileSize`.

The buffer must not be ``NULL``: a ``NULL`` buffer is refused with an error,
because the data are decoded into it.  The one exception is CCITT-compressed
data (``Compression`` 2, 3, 4 or 32771) when a custom fill function set with
the ``TIFFTAG_FAXFILLFUNC`` pseudo-tag renders the decoded rows elsewhere, as
:program:`fax2ps` does; the fill function is then passed ``NULL``.

The library hides bit- and byte-ordering differences between the image and
the native machine.  Image data packed more than one sample to the byte
(``BitsPerSample`` less than 8) is returned in the bit order of the open
mode: MSB-to-LSB unless the file was opened with the ``L`` mode flag (see
:doc:`TIFFOpen`), whatever the ``FillOrder`` tag of the file.  Uncompressed
data is converted between the tag's order and the mode's whatever the
sample size.  16- and 32-bit samples are automatically byte-swapped if
the file was written with a byte order opposite to the native machine byte
order.

Return values
-------------

The actual number of bytes of data that were placed in *buf* is returned;
:c:func:`TIFFReadEncodedTile` returns -1 if an error was encountered.

Diagnostics
-----------

All error messages are directed to the :c:func:`TIFFErrorExtR` routine.

See also
--------

:doc:`TIFFOpen` (3tiff),
:doc:`TIFFReadRawTile` (3tiff),
:doc:`TIFFReadTile` (3tiff),
:doc:`TIFFReadEncodedStrip` (3tiff),
:doc:`libtiff` (3tiff)
