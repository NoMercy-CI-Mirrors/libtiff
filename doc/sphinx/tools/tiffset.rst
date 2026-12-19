tiffset
========

.. program:: tiffset

Synopsis
--------

**tiffset** [ *options* ] *filename.tif*

Description
-----------

:program:`tiffset` sets the value of a TIFF header to a specified value
or removes an existing setting.

Options
-------

.. option:: -d dirnumber

  Change the current directory (starting at 0).

.. option:: -s tagnumber [ count ] value …

  Set the value of the named tag to the value or values specified.  For a
  tag whose number of values varies, give the count before the values.
  ``SampleFormat``, ``MinSampleValue``, ``MaxSampleValue``,
  ``SMinSampleValue`` and ``SMaxSampleValue``
  have one value for each sample in the file, but libtiff keeps a single
  value for all of them: give a count of 1 and the value (or a value for
  each sample, all of them the same).  The value of ``SMinSampleValue`` and
  ``SMaxSampleValue`` is a number in the sample format of the image, which
  libtiff limits, when it writes the tag, to the range of the type it writes
  it with, not to the range of ``BitsPerSample``: for integer samples, the
  range of an 8-, 16- or 32-bit integer for samples of up to 8, 16 or 32
  bits.  For integer samples wider than 32 bits, which no 32-bit type holds,
  libtiff writes these tags as ``DOUBLE``, limited to the 64-bit range, up to
  ``2**64`` or ``2**63``, the doubles that the largest unsigned and signed
  64-bit integers round to.  Like
  libtiff, which takes these values as a C ``double``, tiffset reads the
  value as a double, so it keeps integers up to ``2**53``
  (9007199254740992) in magnitude exactly, and rounds larger ones to the
  nearest double.  Such a rounded ``SMaxSampleValue`` can be below the
  largest sample, or a rounded ``SMinSampleValue`` above the smallest: give
  a bound that is a double, rounded outwards.

  ``TransferFunction`` and ``ColorMap`` take a count and then
  ``2**BitsPerSample`` values for each curve, so they can only be set
  for images of 16 bits per sample or less.  ``ColorMap`` takes three
  curves: red, then green, then blue.  ``TransferFunction`` takes one curve,
  or three for an image with more than one colour sample (not counting
  extra samples such as alpha); a single curve given for three applies to
  all of them.  Other tags whose number of values varies, but which the
  library sets without a count, such as ``GrayResponseCurve``, cannot be
  set.

  The values of a tag of the UNDEFINED type, such as ``AsShotICCProfile``,
  are bytes, numbers from 0 to 255.  Tags such as ``ICC Profile`` and
  ``XMLPacket``, which can hold more values than a 16-bit count allows, are
  set the same way, with a count and then the values.

.. option:: -sd diroffset

  Change the current directory by offset.

.. option:: -sf tagnumber filename

  Set the value of the tag to the contents of filename.  This option is
  supported for ASCII tags only.

.. option:: -u tagnumber

  Unset the tag.

Exit status
-----------

:program:`tiffset` exits 0 when every option has been applied, and 1 on
any error: an option it cannot parse, a file it cannot open or read, an
unknown tag, or a value it cannot set.  After an error no change is
written to the file, including the changes made by earlier options.

Examples
--------

The following example sets the image description tag (270) of :file:`a.tif` to
the contents of the file :file:`descrip`:

.. highlight:: shell

::

    tiffset -sf 270 descrip a.tif

The following example sets the artist tag (315) of :file:`a.tif` to the string
``Anonymous``:

::

    tiffset -s 315 Anonymous a.tif


This example sets the resolution of the file :file:`a.tif` to 300 dpi:

::

    tiffset -s 296 2 a.tif
    tiffset -s 282 300.0 a.tif
    tiffset -s 283 300.0 a.tif

Set the photometric interpretation of the third page of :file:`a.tif` to
min-is-black (ie. inverts it):

::

    tiffset -d 2 -s 262 1 a.tif

See also
--------

:doc:`tiffdump` (1),
:doc:`tiffinfo` (1),
:doc:`tiffcp` (1),
:doc:`/functions/libtiff` (3tiff)
