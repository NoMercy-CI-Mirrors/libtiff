TIFFMergeFieldInfo
==================

Synopsis
--------

.. highlight:: c

::

    #include <tiffio.h>

.. c:function:: int TIFFMergeFieldInfo(TIFF* tif, const TIFFFieldInfo info[], uint32_t n)

Description
-----------

:c:func:`TIFFMergeFieldInfo` is used to add application-defined TIFF tags
to the list of known ``libtiff`` tags.
A brief description is given at :ref:`Define_Application_Tags`
and a description of the :c:struct:`TIFFFieldInfo` array elements can be
found at :ref:`TIFFFFieldInfo definition <TIFFFieldInfo_Definition>`.

A tag that is already defined, by libtiff or by an earlier call, keeps its
definition: its record in *info* is ignored, as is a second record for the
same tag within *info*.

Each record's *field_readcount* and *field_writecount* must be a count or one
of ``TIFF_VARIABLE`` (-1), ``TIFF_SPP`` (-2) and ``TIFF_VARIABLE2`` (-3), and
may only be zero for an ignored tag (*field_bit* ``FIELD_IGNORE``); this
applies to every record, including those ignored as duplicates.

A ``FIELD_CUSTOM`` record of a numeric type (not ``TIFF_ASCII`` or
``TIFF_NOTYPE``) with a fixed *field_writecount* above one and
*field_passcount* zero is set and read as an array of exactly
*field_writecount* values, so its *field_readcount* must be equal to it,
unless the record is ignored as a duplicate. Such a tag with a different read
count could not be read back correctly; earlier versions of libtiff accepted
it, even for a tag that is only written. Pass the count
(*field_passcount* nonzero) for a tag whose number of values varies.

If any record is rejected, or an allocation fails, none of the records is
registered.

Return values
-------------

0 is returned if the definitions were registered, and -1 if they were not.

Diagnostics
-----------

All error messages are directed to the :c:func:`TIFFErrorExtR` routine.

``The value of field_readcount %d and field_writecount %d must be greater than or equal to -3.``:

  A count is below ``TIFF_VARIABLE2``.

``The value of field_readcount %d and field_writecount %d may only be zero for field_bit = 0 (i.e. ignored tags).``:

  A count is zero for a tag that is not ignored.

``Definition of tag %u ("%s") has an array set/get type but different read and write counts (%d and %d)``:

  A ``FIELD_CUSTOM`` numeric record with a fixed write count above one and no
  passed count has a different read count. It is followed by
  ``Setting up field info failed``.

``Failed to allocate fields array``:

  Memory for the definitions could not be allocated.

See also
--------

:doc:`libtiff` (3tiff),
:doc:`/addingtags`,
:doc:`TIFFSetTagExtender`
