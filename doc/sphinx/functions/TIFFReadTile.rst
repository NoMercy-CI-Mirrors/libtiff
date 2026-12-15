TIFFReadTile
============

Synopsis
--------

.. highlight:: c

::

    #include <tiffio.h>

.. c:function:: tmsize_t TIFFReadTile(TIFF* tif, void *buf, uint32_t x, uint32_t y, uint32_t z, uint16_t sample)

Description
-----------

Return the data for the tile *containing* the specified coordinates. The
data placed in *buf* are returned decompressed and, typically, in the
native byte- and bit-ordering, but are otherwise packed (see further
below). The buffer must be large enough to hold an entire tile of data.
Applications should call the routine :c:func:`TIFFTileSize` to find out
the size (in bytes) of a tile buffer. The *x* and *y* parameters are
always used by :c:func:`TIFFReadTile`.  The *z* parameter is used if the
image is deeper than 1 slice (``ImageDepth`` > 1).  The *sample*
parameter is used only if data are organized in separate planes (
``PlanarConfiguration`` = 2).

Notes
-----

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

:c:func:`TIFFReadTile` returns -1 if it detects an error; otherwise the
number of bytes in the decoded tile is returned.

Diagnostics
-----------

All error messages are directed to the :c:func:`TIFFErrorExtR` routine.

See also
--------

:doc:`TIFFtile` (3tiff),
:doc:`TIFFOpen` (3tiff),
:doc:`TIFFReadEncodedTile` (3tiff),
:doc:`TIFFReadRawTile` (3tiff),
:doc:`libtiff` (3tiff)
