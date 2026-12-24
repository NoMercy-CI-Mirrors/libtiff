Changes since TIFF v4.7.2 (unreleased)
======================================

.. table:: References
    :widths: auto

    ======================  ==========================================
    Current Version         unreleased (master)
    Previous Version        :doc:`v4.7.2 <v4.7.2>`
    Primary Download Site   `<https://download.osgeo.org/libtiff/>`_
    Home HTTP Site #1       `<https://libtiff.gitlab.io/libtiff/>`_
    Home HTTP Site #2       `<http://www.simplesystems.org/libtiff/>`_
    ======================  ==========================================

This document provides a summary of significant changes made to the
software between the *previous* and *current* versions (see
above). A fully-detailed change summary is provided by the :file:`ChangeLog` file
included in the release package and by the Git commit history.

Major changes
-------------

* Decode JPEG 2000 strips and tiles and encode them losslessly with OpenJPEG
  2.5 or later (compression value 34712). The codec handles raw J2K
  codestreams with full-resolution, signed or unsigned 8- or 16-bit samples
  in grayscale or RGB TIFF images (:issue:`762`). Compression 34712 is the
  default. The codec also reads and writes Leica Aperio JPEG 2000 from
  Aperio's Kakadu encoder (33005). :file:`tiff.h` defines
  :c:macro:`COMPRESSION_APERIO_JP2000_KAKADU` for it, and
  :c:macro:`COMPRESSION_APERIO_JP2000_MIL` for Aperio JPEG 2000 from its MIL
  encoder (33003). The decoder also accepts JP2 files stored in strips and
  tiles.

* The JPEG 2000 codec reads compression 33004, which Bio-Formats, QuPath and
  libvips write, as it reads 34712, but does not write it. Aperio assigns
  the same value to JPEG with YCbCr, which is not supported. :file:`tiff.h`
  defines :c:macro:`COMPRESSION_JP2000_BIOFORMATS` for it (:issue:`732`).

* The JPEG 2000 codec decodes Aperio JPEG 2000 (33003 and 33005) with
  subsampled YCbCr under Photometric RGB to RGB, upsampling the chroma, so
  that Aperio slides can be read. Full-resolution components, which Kakadu
  writes and Bio-Formats writes under 33003, are decoded as they are. It
  does not write 33003. The codec also reads and
  writes YCbCr with chroma subsampling under compression 34712, storing the
  TIFF data units as a luma component and two subsampled chroma components
  (:issue:`1191`).

* The JPEG 2000 codec writes lossy JPEG 2000, with the irreversible 9/7
  wavelet, when the new pseudo-tag :c:macro:`TIFFTAG_JPEG2000_PSNR` (a
  target peak signal-to-noise ratio in dB) or
  :c:macro:`TIFFTAG_JPEG2000_RATIO` (a target compression ratio) is set.
  Encoding stays lossless by default (:issue:`1192`).

* :program:`tiffcp` writes lossless JPEG 2000 with :command:`-c jpeg2000`,
  and lossy JPEG 2000 with :command:`-c jpeg2000:p<dB>` or
  :command:`-c jpeg2000:r<ratio>` (:issue:`1192`).

* The JPEG 2000 codec reads codestreams whose components have lower
  precision than BitsPerSample, such as 12-bit data in 16-bit samples, and
  stores the values unscaled. Aperio YCbCr is converted to RGB at the
  codestream's precision (:issue:`1193`).

Software configuration changes
------------------------------

* cmake: Make version 3.20 the minimum version required

* autogen.sh: optionally obtain config.guess and config.sub from an adjacent
  gnulib checkout (:issue:`896`)

* Add a scan-build target to run clang's scan-build with options (:issue:`881`)

* Add the CMake option tiff-counted-by and the configure option
  --enable-counted-by (both off by default), which annotate the raw data buffer
  with the counted_by_or_null attribute for compilers that support it, so that
  -fsanitize=bounds can check accesses to it

* configure.ac: build the 12-bit JPEG tests when a separate 12-bit libjpeg is
  used (--enable-jpeg12), as CMake already did

* Add an option to build with run-time hardening flags, with GCC and Clang:
  stack protection, initialised automatic variables, strict flexible array
  members, control-flow protection, _FORTIFY_SOURCE=3 in optimised builds, C++
  standard library assertions, and read-only relocations.  Each is used only
  if the compiler accepts it.  Enable with the CMake option hardening=ON or the
  configure option --enable-hardening; choose how automatic variables are
  initialised with hardening-auto-var-init or --with-hardening-auto-var-init.
  The option is off by default; the CI builds use it (:issue:`1095`)

* configure.ac: add the options --enable-extra-warnings,
  --enable-broken-warnings, --enable-fatal-warnings and
  --enable-cxx-compat-warnings, which use the same compiler warning flags as
  the CMake options extra-warnings, broken-warnings, fatal-warnings and
  cxx-compat-warnings.  As with CMake, each flag is checked and used only if
  the compiler supports it.  The default warnings are now the same as CMake's
  (-Wall and others, but no longer -W).  configure no longer adds warning
  flags for compilers other than GCC and Clang (the Solaris, Digital Unix,
  AIX, IRIX, HP-UX and Cray compilers), as CMake does not

* cmake: check for fseeko(), as configure does, so that large files use
  fseeko() and ftello() rather than fseek() and ftell() (tiff2pdf output
  was limited to 2 GiB where long is 32 bits)

* cmake: give the macOS libraries the same compatibility and current
  versions as the libtool build (10 and 10.0), so that a program linked
  against a library built with either build system can load one built with
  the other

* cmake: install ChangeLog, LICENSE.md, README.md, RELEASE-DATE, TODO and
  VERSION, and the prebuilt manual pages of a release built without Sphinx,
  as configure does

* The tiff_faxtable (CMake) and faxtable (Autotools) targets now
  regenerate libtiff/tif_fax3sm.c in the source tree

* configure: --disable-tests also disables the unit and system tests, as
  with CMake

* configure: the unit tests need a C++ compiler, but no longer need the C++
  stream API (--enable-cxx), as with CMake; --enable-cxx is enabled by
  default only if a C++ compiler works

* Support a static libLerc: configure links the C++ runtime library it
  needs, and both build systems define LERC_STATIC for it (configure
  defined it whenever static libraries were built, and CMake only for a
  static libtiff)

* cmake: fix configuring for iOS and the other Apple embedded platforms, where
  CMAKE_MACOSX_BUNDLE is on by default and the tools are built as application
  bundles, and give the frameworks valid bundle identifiers (:issue:`282`)

* cmake: a static libtiff with JPEG XL support can be used from other CMake
  projects, and a static libjxl can be used

Library changes
---------------

New/improved functionalities:

* Add the TIFFRational and TIFFSRational types, and functions to validate,
  convert, reduce and compare exact rational values, with every edge case
  reported by a TIFFRationalStatus value (:issue:`1112`).  TIFFRational_t is
  deprecated in favour of TIFFRational

* ZSTD: implement the maximum compression ratio callback used by
  TIFFGetMaxCompressionRatio()

* Add TIFFYCbCrToRGBAlloc() and TIFFYCbCrToRGBFree(), to allocate and release
  YCbCr to RGB conversion state together with the space its lookup tables
  need.  TIFFYCbCrToRGBInit() places the tables after the structure, so
  declaring the structure as a variable, or allocating
  sizeof(TIFFYCbCrToRGB), overflows.  Code that allocates the documented size
  itself keeps working (:issue:`870`)

* JBIG: decode TIFF-FX Compression=9 (ITU-T T.85, Profile J) and
  Compression=10 (ITU-T T.43 colour JBIG, Profile L) with JBIG-KIT.  T.43
  one-bit RGB, CMY and CMYK, palette, grey and L*a*b* images are supported,
  with equal bits per component.  Encoding is not supported (:issue:`1068`)

* JBIG: decode images with more than one strip, each strip holding a
  complete BIE

* JPEG: read and write images with 16 bits per sample as lossless JPEG (ITU-T
  T.81 process 14), as used by DNG, when built with libjpeg-turbo 3.0 or later.
  Reading streams with 13 to 15 bits of precision needs libjpeg-turbo 3.1 or
  later.  Lossless JPEG has no colour conversion or subsampling (:issue:`635`)

* TIFFFieldWithTag(), TIFFFieldWithName(): only warn about unknown tags when
  enabled with TIFFOpenOptionsSetWarnAboutUnknownTags() (:issue:`863`)

* Diagnostics: library errors and warnings now always pass the reporting
  function's name as the module and, where a file is involved, start the
  message with the file name. About 95 diagnostics previously passed the
  file name as the module, and a few passed a wrong or stale function name.
  Applications that match diagnostic text may need updating (:issue:`71`)

* tif_lerc: support skipping rows within a strip, so that TIFFReadScanline()
  can read the rows of a strip in any order from a file opened for reading
  only (:issue:`1221`)

* tif_lerc: check the LERC blob header against the strip or tile before
  allocating the decoder staging, when there is no additional compression, so
  that a mismatched blob is reported as such rather than as an allocation
  failure (:issue:`1221`)

* tif_lerc: accept TIFFTAG_LERC_VERSION values 2 to 6, for Lerc2 v2.2 to v2.6,
  where the liblerc in use can write them, and add LERC_VERSION_2_5 and
  LERC_VERSION_2_6 to tiff.h. Version 2.6, written by liblerc 4.0 and later,
  compresses lossless floating-point data, but does not keep the sign of a
  negative zero; 2.4 stays the default (:issue:`1223`)

API/ABI breaks:

* None

Bug fixes:

* TIFFReadFromUserBuffer(): return 0 when the decoder fails, including CCITT fax
  decode failures that were previously reported as success

* TIFFReadFromUserBuffer(): reject invalid input sizes (:issue:`932`)

* TIFFReadFromUserBuffer(): invalidate the temporary input state when it returns

* TIFFReadEncodedTile(): return -1 when the tile decoder reports a failure, as
  the strip functions do. tiffcp now exits with status 1 on a malformed tiled
  fax image

* TIFFReadScanline(): do not run the post-decode step when the decoder fails

* tif_read, tif_write: refuse negative sizes in strip and tile I/O

* TIFFReadBufferSetup(): report a failure instead of asserting (:issue:`868`)

* TIFFReadBufferSetup(): reset the decode position, avoiding a use-after-free
  when it is called between two TIFFReadScanline() calls on the same strip

* TIFFCheckRead(): flush a pending scanline write before reading (:issue:`937`)

* TIFFReadBufferSetup(), TIFFReadFromUserBuffer(): flush a pending scanline
  write before replacing the raw data buffer, avoiding a use-after-free with LZW
  and a lost row on an update-mode handle (:issue:`988`)

* TIFFReadEncodedStrip(), TIFFReadEncodedTile(): zero the caller's buffer when
  an uncompressed strip or tile is read short on a handle that is not
  memory-mapped, as is done for mapped handles (:issue:`990`)

* TIFFFillStrip(), TIFFFillTile(): do not fail with "Data buffer too small" when
  a strip or tile read from the file mapping is followed by a larger one that
  must be copied, for example because of FillOrder=LSB2MSB (:issue:`984`)

* NeXT: zero the failed row and the rows after it when decoding fails, instead
  of leaving the white pre-fill and partly decoded pixels (:issue:`1021`)

* TIFFReadRawTile1(): fix signed integer overflow in the mmap bounds check

* tif_read, tif_write: harden the strip row calculation against overflow

* TIFFStartTile(): reject a TileLength of zero

* TIFFWriteTile(), TIFFReadTile(): fail when the tile index computed by
  TIFFComputeTile() overflows

* tif_write: bound test the caller-supplied strip index (:issue:`903`)

* TIFFWriteCheck(): check the return value of TIFFForceStrileArrayWriting()
  (:issue:`884`)

* TIFFWriteBufferSetup(): refuse raw data buffer sizes of zero or less, and LZW:
  refuse raw data buffers smaller than five bytes

* TIFFWriteBufferSetup(): refuse to replace the raw data buffer while a strip is
  open, instead of freeing a buffer that the encoder may still use or that holds
  unwritten data (:issue:`1110`)

* TIFFWriteScanline(): start the strip, setting up the encoder, when another
  function selected it first: TIFFWriteRawStrip(), TIFFWriteEncodedStrip() or,
  in update mode, a read.  It encoded into a codec that was not set up or had
  finished the strip, which was a use-after-free with JPEG, failed assertions
  or NULL dereferences with LZW, Deflate, LZMA and ZSTD, and a division by zero
  with CCITT and JPEG (:issue:`955`).  After TIFFFlushData() in the middle of a
  strip, only uncompressed, PackBits and CCITT Group 3 data can be continued;
  for other schemes the strip can only be written again from its first row,
  and a later row fails, instead of being encoded after the end of the stream
  (a use-after-free with JPEG data written raw)

* TIFFWriteEncodedStrip(), TIFFWriteRawStrip(): finish a strip that
  TIFFWriteScanline() left pending before writing another strip, instead of
  discarding it or writing it to the other strip

* TIFFWriteEncodedStrip(), TIFFWriteScanline(): pass sample 0 to the encoder
  for contiguous data, as for an image grown by strips, which failed an
  assertion with SGILog (:issue:`955`)

* ZIP, LZMA, ZSTD, WebP, LERC, LZW: report an error instead of asserting on a
  decode with the wrong codec state, and LZW on such an encode (:issue:`955`)

* TIFFWriteScanline(): grow the strip arrays to hold a row several strips past
  the end of the image, which was accepted and then lost when flushed
  (:issue:`925`), and refresh the number of strips per image when
  ImageLength was extended with TIFFSetField(), and keep the strip count
  when growing the strip arrays fails

* TIFFWriteDirectory(): in update mode, do not rewrite a directory in place over
  a strip that was appended after it (:issue:`949`)

* TIFFReadScanline(), TIFFReadEncodedStrip(), TIFFReadEncodedTile(),
  TIFFReadTile(), TIFFReadFromUserBuffer(): refuse a NULL output buffer with an
  error instead of decoding through it, unless a custom TIFFTAG_FAXFILLFUNC
  renders the rows elsewhere; and refuse a NULL input buffer in
  TIFFReadFromUserBuffer() (:issue:`940`)

* TIFFSetField(): refuse a NULL InkNames string with a non-zero length
  (:issue:`1154`), a NULL ReferenceBlackWhite array (:issue:`1155`) and a
  NULL per-sample SMinSampleValue or SMaxSampleValue array, instead of
  crashing then or when the directory is written or printed; and when one of
  these values cannot be allocated, fail and leave the tag unset instead of
  marking it as set with no value (:issue:`895`)

* TIFFSetField(): a rejected value for a custom tag, such as a LONG8 value too
  large for ClassicTIFF, leaves the value the tag held before instead of
  removing it (:issue:`1162`)

* CCITT: refuse Group3Options on a Group 4 image and Group4Options on a Group 3
  image with an error, instead of reporting success, storing nothing and
  marking the other tag as set (:issue:`1153`)

* TIFFWriteDirectory(): write a NaN value of a custom SRATIONAL tag as 0/0
  with an error, instead of converting NaN to an integer (:issue:`1159`), as
  was already done for a custom RATIONAL tag, whose error now names NaN; write
  a signed rational of exactly INT32_MIN as INT32_MIN/1, and keep the sign of
  one below it.  These errors now go to the handle's error handler.  XPosition
  and YPosition still fail the directory write for NaN, as before

* TIFFGetFieldDefaulted(): give TIFFGetField() its own copy of the argument
  list, so that the default is written through the caller's pointer when a
  tag method consumed arguments before failing; and TIFFSetField(): do not end
  the argument list a second time (:issue:`1161`)

* TIFFGetFieldDefaulted(Predictor): fail, as with no codec, when the codec
  does not use a predictor, instead of returning a field of that codec's
  state (:issue:`1160`)

* TIFFGetFieldDefaulted(TransferFunction): build the default again when
  BitsPerSample or the number of colour samples has changed since it was
  built, instead of returning a curve too short for the current
  BitsPerSample (:issue:`1156`)

* TIFFGetField(DataType), TIFFGetFieldDefaulted(DataType): fail for the
  complex sample formats, which have no DataType value, instead of returning 1
  without writing the output, or with a value that is not a DataType
  (:issue:`1152`).  The defaulted get now maps SampleFormat as TIFFGetField()
  does: with SampleFormat unset it gives DATATYPE_UINT (2) rather than
  DATATYPE_VOID (0)

* _TIFFMergeFields(): refuse a custom field definition whose set/get type
  stores values narrower or wider than its field type, which the directory
  writer read past (:issue:`1158`), or is OTHER; or whose numeric array (C0)
  set/get type has a write count of one, which the directory reader passed as
  an array to a setter expecting a single value (:issue:`1157`), passes a
  count, or does not have equal fixed read and write counts.  A definition
  ignored as a duplicate is not subject to these checks, and within one set
  the first definition of a tag now always wins.  The directory reader also skips, with
  a warning, a numeric array tag whose definition does not have equal fixed
  read and write counts of at least two

* TIFFMergeFieldInfo(): **behaviour change**: a FIELD_CUSTOM definition of a
  numeric type (not TIFF_ASCII or TIFF_NOTYPE) with a fixed write count above
  one and no passed count now needs an equal read count, or the call fails
  (returns -1), where it was accepted before, also for a tag that is only
  written.  A definition ignored because its tag is already defined is not
  subject to this check, but TIFFMergeFieldInfo()'s existing checks of the
  read and write counts (no value below -3, zero only for ignored tags) still
  apply to every record.  A failed call no longer keeps its definitions until
  the handle is closed.  Such a tag was read back as the read count of values
  and copied as the write count: truncated, or a heap over-read when the read
  count was the smaller

* JPEG: replace JPEGTables shorter than 8 bytes, from a file opened for update
  or set by the application, with the tables built by the encoder, instead of
  reading past them (:issue:`892`, :issue:`927`)

* PackBits: refuse encoding into a raw data buffer that is too small

* PackBits: do not leak the encoder's state when a scanline cannot be written
  after a failed directory write, or when an image is abandoned while a strip
  is being written (:issue:`1258`)

* SGILog/LogLuv encoders: encode NaN float input as zero luminance or neutral
  chroma, as for zero or negative values, instead of converting NaN to an
  integer.  Likewise, the huge chroma that a tiny positive X + 15Y + 3Z gives
  is encoded as the largest SGILog value, or out of gamut for SGILog24,
  instead of overflowing the conversion to an integer (:issue:`1067`)

* TIFFYCbCrToRGBInit(), TIFFCIELabToRGBInit(): return -1 for invalid input,
  which they used to accept, always returning 0: a non-finite luma, a green
  luma that is not positive, or a ReferenceBlackWhite value that is not finite
  or out of range; a non-finite reference white, or one whose Y is not
  positive.  An invalid ReferenceBlackWhite value was converted to an integer
  with undefined behaviour (:issue:`1071`)

* TIFFReadRGBAImage() and the other RGBA interface functions: **this changes
  the colours returned for CIE L*a*b* images.**  They are converted for
  libtiff's built-in display description (the sRGB primaries and white point,
  with a 2.4 power curve) relative to the ``WhitePoint`` tag (D50 by default)
  as before, but the white point is now adapted to D65 with the Bradford
  transform.  Neutral L*a*b* values used to come out with a cast (Lab white
  as (255, 252, 222) for the default white point) and now give R = G = B,
  wherever the white point can be adapted (an implausible one is converted
  unadapted, as before).
  Images with a D65 ``WhitePoint`` change only by rounding, where a value
  falls the other side of a conversion table step; near black one step can
  be several output levels.  Reading the L*a*b* samples with
  TIFFReadScanline() and friends, and the TIFFCIELabToRGBInit() and
  TIFFXYZToRGB() routines, are not affected (:issue:`1031`)

* SGILog: do not overrun a small raw data buffer in the encoders

* TIFFLinkDirectory(), TIFFWriteCustomDirectory(): fail if seeking to the end of
  the file fails (:issue:`944`)

* TIFFWriteDirectory(): link a new directory into the file only after it has
  been written, and keep the state of the handle if a write fails.  The
  directory can then be written again, or abandoned with TIFFCreateDirectory().
  Before, the next directory could be linked after one that did not exist, or
  its link could overwrite the file header, which left a file that could not be
  opened (:issue:`1258`)

* TIFFCreateDirectory(): discard the unwritten data and the write state of the
  current image, so that tags can be set for the next one and TIFFClose() does
  not try to write an empty directory (:issue:`1258`)

* TIFFCheckpointDirectory(), TIFFAppendToStrip(): fail if seeking to the end of
  the file fails, without storing a bad strip offset (:issue:`1001`)

* TIFFCheckpointDirectory(): a strip or tile partly written before the
  checkpoint is moved to the end of the file when continued, instead of
  overlapping the checkpointed directory (:issue:`979`)

* TIFFAppendToStrip(): reject moving a strip or tile whose byte count runs past
  the end of the file, which with an "r+" file made the file grow without end
  (:issue:`1055`)

* _TIFFRewriteField(): stop the search at the end of the directory, instead of
  patching bytes after it when the tag is absent (:issue:`970`)

* TIFFWriteCustomDirectory(): report a directory with no fields as such,
  instead of as out of memory (:issue:`1003`)

* tif_win32: return -1 from the seek procedure on failure, so that seek failures
  are detected on Windows

* TIFFRewriteDirectorySec(): detect IFD loops (:issue:`943`)

* TIFFWriteDirectorySec(): skip codec tags that cannot be fetched after a change
  of compression scheme, instead of writing uninitialized values

* tif_dirwrite: replace assert() with runtime checks in the Short, Sshort and
  Rational array writers and for unknown custom field types

* tif_dirwrite: use the checked allocation helpers for array allocations

* tif_dirwrite: defensive hardening against a double free of the directory
  memory (:issue:`877`)

* tif_dirread: use overflow-checked allocations for directory entry arrays

* Check the strile index before a lazy offset/bytecount fetch (:issue:`858`)

* TIFFCreateCustomDirectory(): check for a valid TIFFFieldArray (:issue:`916`)

* _TIFFMergeFields(): preserve the existing fields when reallocation fails

* _TIFFmallocExt(), _TIFFreallocExt(): reject sizes of zero or less, which caused
  an out-of-bounds access when the cumulated memory limit is enabled

* tif_dir: fix use-after-free in setByteArray() and when replacing a custom tag
  value

* _TIFFVSetField(): drop a custom tag value that could not be allocated, or that
  was rejected, instead of leaving an entry with no value (:issue:`938`)

* TIFFPrintDirectory(): skip a tag when its value buffer cannot be allocated
  (:issue:`936`)

* tif_dir: setting BitsPerSample now keeps ColorMap and TransferFunction
  consistent with it: a ColorMap is kept while the new value fits its
  allocated capacity, so narrowing and then widening it again restores the
  original entries, and it is cancelled beyond that capacity; an explicitly
  set TransferFunction is cancelled on any BitsPerSample change
  (:issue:`901`)

* TIFFSetField(TIFFTAG_TRANSFERFUNCTION): report a missing curve and keep the
  previous value

* PixarLog, SGILog: do not write a ColorMap, TransferFunction,
  SMinSampleValue or SMaxSampleValue that no longer matches the
  BitsPerSample, SampleFormat or SamplesPerPixel the codec forces when the
  directory is written. In particular, files written with SGILog LogL FLOAT
  data no longer keep SMinSampleValue and SMaxSampleValue

* SGILog: check the result of the tag changes made when setting
  TIFFTAG_SGILOGDATAFMT

* SGILog: refuse to read or write a strip or tile if BitsPerSample and
  SamplesPerPixel do not give pixels of the size that TIFFTAG_SGILOGDATAFMT
  needs, as when they are changed after it. The image was stored or decoded
  wrongly without an error, or read past the end of the caller's buffer. This
  also refuses SGILog24 strips written with an explicit size, which were
  stored correctly (:issue:`1270`)

* SGILog: use a TIFFTAG_SGILOGDATAFMT that is changed after TIFFFlush() or
  TIFFForceStrileArrayWriting() in update mode for the image data written next.
  That data was stored wrongly without an error, and the caller's buffer was
  overwritten (:issue:`1272`)

* SGILog: allow image data to be both read and written on one handle opened in
  update mode. Writing after a read failed with "SGILog scanline encoding is
  not implemented", and reading after a write with "SGILog scanline decoding is
  not implemented" (:issue:`1273`)

* SGILog: **this changes the data written in two cases.** SGILog24 encoding
  of SGILOGDATAFMT_16BIT data now uses the documented luminance offset 13314
  instead of 3314, and clamps low values instead of wrapping them; files
  written before this fix stored wrong luminance (:issue:`1022`,
  :issue:`1017`). Writing SGILog data to a file of the opposite byte order no
  longer byte-swaps the caller's buffer and stores the swapped values
  (:issue:`1016`). SGILog24 16-bit decoding no longer lets a chroma bit change
  the low bit of the luminance. A rejected TIFFTAG_SGILOGDATAFMT or
  TIFFTAG_SGILOGENCODE value no longer replaces the previous one
  (:issue:`991`)

* TIFFReadDirectory(): reset TIFF_POSTENCODE when changing directory

* _TIFFSetDefaultCompressionState(): reset TIFF_UPSAMPLED, which made strip and
  scanline sizes of subsequent subsampled YCbCr directories too large

* WebP, ZSTD, Deflate, LZMA, LERC: report an error instead of asserting on
  encode with a decode state

* Decoders: clear the part of the caller buffer that is not decoded (CCITT fax,
  uncompressed, SGILog)

* tif_getimage: fix heap out-of-bounds reads in gtStripContig() and
  gtTileContig() for subsampled YCbCr images

* tif_getimage: fix heap overread and shifted output for sub-byte
  BitsPerSample with a column offset

* tif_getimage: reject images where fromskew overflows int32_t

* TIFFRGBAImageGet(): refuse a raster too wide for the skew to the next row
  after a clipped right-edge tile, as for the left edge, instead of
  overflowing a signed int (:issue:`953`); and add the row offset to the row
  unsigned in the strip and separate-plane tile readers, which overflowed for
  a row offset near INT_MAX (:issue:`973`)

* tif_getimage: scale fromskew by SamplesPerPixel in the 8-bit grey and palette
  put routines

* TIFFReadRGBAImage(): align the handling of the requested orientation with the
  documentation (:issue:`791`)

* tif_fax3: fix incorrect success return on InitCCITTFax3() failure

* tif_fax3: report one error, not two, for a row-size overflow in
  Fax3SetupState()

* tif_jpeg: check the JPEGInitializeLibJPEG() return value

* tif_jpeg: fix integer overflow in the JPEGDecode() value count computation
  (:issue:`891`)

* tif_jpeg: make 12-bit sample transitions explicit (:issue:`866`)

* JPEGPostEncode(): pad 12-bit downsampled data with whole rows, instead of
  compressing uninitialized memory

* JPEG: read JPEG data stored bit-reversed with FillOrder=2, as RFC 2301
  (TIFF-FX) allows, instead of failing with "Not a JPEG file: starts with
  0xff 0x1b".  The bit order is taken from the data, since libtiff and
  other writers tag JPEG data in normal bit order with FillOrder=2; the JPEG
  encoder still never reverses bits

* JPEG: read ITU L*a*b* (PhotometricInterpretation 10) images whose a* and b*
  components are subsampled, as allowed by RFC 2301 (TIFF-FX), instead of
  failing with "Improper JPEG sampling factors"; the data is returned
  up-sampled to full resolution.  Such images are written when
  YCbCrSubsampling (TIFF-FX's ChromaSubSampling) is set explicitly
  (:issue:`39`)

* JBIG: take the bit order of the data from the BIE header, so that files
  following the FillOrder definition decode, as well as files written by
  earlier libtiff releases in the default mode, whose JBIG data has the
  opposite bit order to their FillOrder (:issue:`894`).  **The encoder now writes the bit order
  FillOrder gives**: a BIE as JBIG-KIT produces it under FillOrder=1 (the
  default), and bit-reversed under FillOrder=2, whatever the open mode's bit
  order.  libtiff 4.7.2 and earlier cannot read JBIG files written this way
  when they open them in the default mode; opened with the ``L`` mode flag
  (``"rL"``), they can

* The ``L`` open-mode flag now gives the bit order of the caller's image
  data with every compression scheme, as the :c:func:`TIFFOpen`
  documentation says, instead of being applied to the raw strile bytes,
  which corrupted data written or read in this mode by PackBits, LZW,
  Deflate and the other byte-stream codecs, mangled CCITT encoding, and
  left the flag ignored by the CCITT, JBIG and JPEG decoders.  The stored
  bytes follow the ``FillOrder`` tag alone.  With a codec the conversion
  applies to image data packed more than one sample to the byte;
  uncompressed data behaves as before.  One class of old file loses its
  reader: written by an earlier release in ``wL`` with ``FillOrder`` also
  set to LSB2MSB and a byte-stream codec (PackBits, LZW, Deflate, LZMA or
  ZSTD), the two inversions cancelled, leaving an MSB-first compressed
  stream mislabelled as LSB2MSB that only those releases, only in ``rL``,
  decoded correctly.  The tag is honoured now, so reading such a file
  fails or, since a reversed stream can still parse (a PackBits run
  survives it), decodes without error to incorrect samples.  Before
  retagging, confirm the mismatch independently: check that the stored
  bytes are MSB-first despite the tag, or compare a decode against a
  known-good read made with the writing version.  Then correct the
  ``FillOrder`` tag on a copy (for example with
  :command:`tiffset -s 266 1 file.tif`) and verify the decoded result;
  readers and modes that honour the corrected tag, this release's
  included, then decode it.  An uncompressed file written in ``wL`` with
  FillOrder=2 is correctly labelled and still reads; retagging it would
  corrupt it (:issue:`1179`)

* tif_jbig: validate the source extent before encoding (:issue:`866`)

* TIFFClose(): release the mapping of a file opened for reading even after a
  JBIG directory was read.  The JBIG codec stops using the mapping, and the
  close released it only while it was in use, so every JBIG file read leaked
  a mapping of the whole file (:issue:`975`).  The client unmap procedure is
  no longer called with a NULL base when a read open fails before mapping

* tif_predict: avoid aligned access to caller buffers (:issue:`866`)

* PixarLog, SGILog: avoid typed access to caller buffers (:issue:`866`)

* tif_predict: check the predictor return value in PredictorEncodeTile()

* tif_lerc: fix integer overflow in the estimated compressed size calculation

* tif_lzw: add missing read error handling in LZWDecodeCompat()

* tif_luv: replace an assert() on the row alignment with runtime checks

* tif_ojpeg: replace an assert() on the byte count with a runtime check

* OJPEG, PixarLog: fix reachable integer overflows

* PixarLog: decode tiled images using the tile dimensions

* PixarLog: check the PixarLogMakeTables() return value

* PixarLogEncode(): do not read past the input of a partial row

* PixarLog: fix images written into files of the opposite byte order to the
  host, which were silently corrupted (:issue:`1014`)

* PixarLog: decode three-sample (RGB) images read with
  PIXARLOGDATAFMT_8BITABGR, which failed for every output buffer size
  (:issue:`1015`)

* PixarLog: allow writing after reading, and reading after writing, on the
  same handle, and stop leaking the zlib decoder state on handles not opened
  read-only (:issue:`987`)

* PixarLog: refuse to read or write a scanline, strip or tile whose size comes
  from a BitsPerSample that does not match TIFFTAG_PIXARLOGDATAFMT, as when it
  is changed afterwards. Part of the image was stored or read without an error,
  or the caller's buffer was overrun. Strips and tiles written with the size
  that the samples need are still accepted (:issue:`1271`)

* PixarLog: use the current SamplesPerPixel when writing after a
  :c:func:`TIFFFlush` in update mode, instead of the value from before it
  (:issue:`1271`)

* WebP: refuse PlanarConfig=Separate when encoding, and check the setup result in
  TWebPPreEncode()

* TWebPPostEncode(): do not compress uninitialized memory

* WebP: report errors with the names of the functions that raised them

* tif_zip: fall back to zlib on LIBDEFLATE_INSUFFICIENT_SPACE instead of returning
  undefined data (:issue:`930`)

* ThunderScan, NeXT: honour the caller buffer contract

* tif_stream: avoid casting failed C++ stream positions to unsigned values
  (:issue:`865`)

* TIFFStreamOpen(std::istream): clear the end-of-file and fail state after a
  short read, so that the handle remains usable (:issue:`1000`)

* TIFFStreamOpen(): the seek and size procedures now report positions and sizes
  relative to the initial stream position, so that a TIFF can be written to an
  output stream after other data (:issue:`1032`)

* Harden public raw multiplication overflow cases (:issue:`874`)

* tif_extension: check allocation failures (:issue:`872`)

* TIFFRGBAImage: use TIFFVStripSize() for packed subsampled YCbCr strips, so a
  strip whose scanline size rounds down no longer under-reads the last
  sampling rows (:issue:`945`)

* TIFFRGBAImage: reject a start column that falls inside a YCbCr sampling
  block instead of silently returning pixels shifted to the block boundary

* _TIFFReadEncodedTileAndAllocBuffer(): check the tile's byte count rather
  than the raw buffer size in uncompressed mode, which wrongly rejected valid
  tiles

* TIFFWriteDirectory(): report the rejected count and the maximum allowed
  when a custom tag count overflows the directory entry size

* CCITT fax: zero the unused padding bits in the final byte of each decoded
  row when the width is not divisible by eight, instead of leaving them
  dependent on the caller buffer

* SGILog, PixarLog: report buffer size multiplication overflows through the
  TIFF handle's error handler instead of the global one, and stop after the
  first failure

* LERC: harden the segment size computations with checked multiplication

* Parse the LIBTIFF_STRILE_ARRAY_MAX_RESIZE_COUNT and
  LIBTIFF_JPEGMAXALLOWEDSCANNUMBER environment variables strictly, rejecting
  malformed and negative values

* TIFFWriteScanline(): return -1, as documented, when the codec fails to encode
  the row or to write buffered data, instead of 0. Callers that test for a
  negative result, as the manual and most tools do, now see these errors;
  callers that tested for 0 must test for a negative result instead. pal2rgb
  now detects write errors reported as -1 (:issue:`1004`)

* TIFFWriteEncodedStrip(), TIFFWriteEncodedTile(), TIFFWriteTile(): return -1
  when the compression scheme has no encoder (an unknown or unconfigured scheme)
  instead of the input byte count with nothing stored (:issue:`974`)

* TIFFPrintDirectory(): print the SamplesPerPixel count in decimal rather than
  in hexadecimal without a base marker (:issue:`1033`)

* Custom and unknown tags of type IFD: print, write and set the 64-bit values
  they are stored as.  TIFFPrintDirectory() printed wrong values, rewriting the
  directory corrupted the tag, and TIFFSetField() read past a 32-bit argument
  for a scalar tag registered with TIFFMergeFieldInfo(), whose setter and
  getter now take uint64_t like IFD8 tags (:issue:`995`)

* TIFFSetField(): changing the compression scheme discards the field bits of
  the previous codec's tags, so TIFFWriteDirectory() no longer writes tags that
  were never set for the new codec (Group3Options in Fax4 files, BadFaxLines in
  Fax3 files) or reports "not supported by codec" errors; TIFFGetField() reports
  a codec tag of another compression scheme as not set (:issue:`992`)

* TIFFSetField(Compression): when the new codec fails to initialise, keep the
  previous codec in effect as it was.  The previous codec was released before
  the new one's initialisation, but Compression still named it, so setting it
  again was taken as no change and left the handle without a working codec; a
  codec whose initialisation failed part-way, such as JPEG under an allocation
  limit, also kept its tag methods and state; and the previous codec's tags,
  such as Predictor, were lost, so an image edited in update mode was
  rewritten without them and no longer decoded correctly.  The previous codec
  is now kept aside until the new one is set up, and released only then, so a
  change briefly needs the memory of both codecs: under a cumulative memory
  limit it can fail, leaving the previous codec in effect (:issue:`1163`,
  :issue:`1172`)

* LERC: fail to initialise the codec when its default LercParameters cannot be
  stored, rather than install it without them; they are now set as one value,
  so a failure keeps any previous value

* TIFFFillTile(): report a read error when a memory-mapped tile runs past the
  end of the file, as TIFFFillStrip() does for strips, instead of failing
  silently; both now report 0 bytes rather than a wrapped count when the data
  offset is past the end of the file (:issue:`1049`)

* TIFFReadDirectory(): apply the RGB fallback for a 3-sample 8-bit Palette
  image without a ColorMap before checking ExtraSamples, so that the image is
  readable as RGB rather than having two of its samples marked as ExtraSamples
  (:issue:`1050`)

* TIFFAppendToStrip(): after a strip or tile rewritten in place ("r+") outgrows
  its old slot and is moved to the end of the file, append later data to it
  there instead of moving the whole strip again on every call, which made the
  I/O and the file size quadratic in the number of appends (:issue:`1052`)

* Buffered strip and tile reads (files that are not memory-mapped), and lazy
  strile loading (the "O" open flag): fix double frees where tmsize_t is 32
  bits wide, when a raw buffer or strile array size of 2 GiB or more became a
  negative size (:issue:`1164`, :issue:`1036`)

* TIFFReadBufferSetup(): reject a size that cannot be rounded up to a multiple
  of 1024, before releasing the old buffer, instead of failing with "No space
  for data buffer" (:issue:`1036`)

* TIFFClientOpen(): do not use a mapping reported with no address or with a
  size beyond TIFF_TMSIZE_T_MAX; read through the I/O procedures instead
  (:issue:`1045`)

* Do not read past a client mapping shorter than two bytes when counting
  directories, and do not truncate a BigTIFF directory offset beyond 4 GiB
  when reading a mapped file where tmsize_t is 32 bits wide (:issue:`1045`)

* TIFFOpenW(): close the file when allocating the converted file name fails
  (:issue:`1044`)

* TIFFReadScanline(), TIFFReadEncodedStrip(), TIFFReadEncodedTile(),
  TIFFReadTile(), TIFFReadFromUserBuffer(): use the scanline and tile sizes of
  the current tags.  After TIFFSetField() of a tag they depend on, such as
  ImageWidth or TileLength, reads used sizes cached when the directory was
  read, or no tile size at all, and could write past the caller's buffer.  A
  change made after decoding has started, when the codec's own state is
  sized for the old geometry, now makes the read fail with "Image geometry
  was changed after decoding started" (:issue:`904`, :issue:`1109`)

* TIFFReadScanline(): read a row of the strip that TIFFReadEncodedStrip() or
  TIFFReadRGBAStrip() has just decoded by starting the strip again, instead
  of decoding on from the end of its data and failing (:issue:`1166`)

* TIFFWriteScanline(): refuse to go back to an earlier row of a compressed
  strip before changing any state.  The refused write rewound the raw buffer
  position but kept its byte count, so writing again and flushing read past
  the raw buffer (:issue:`1169`).  Uncompressed rows still held in the write
  buffer can be written again in any order; the strip used to get the wrong
  rows, or more bytes than it has.

* TIFFWriteScanline(): check that a row past ImageLength can be written next
  before extending ImageLength and the strip arrays.  A row the codec cannot
  skip to, or that would leave a gap in uncompressed data, was refused but
  extended the image all the same, and the file was written with rows it
  does not have.  Encoder and write failures can still leave the image
  extended.

* JPEG codec: check the codec setup run when a handle switches between
  decoding and encoding, as in update mode.  A failed setup was ignored, so
  encoding went on without a destination manager (NULL dereference) and
  decoding read from the JPEGTables source; a later call then skipped setup.
  Switching to 12- or 16-bit samples left the 8-bit code running on freed
  codec state (heap use-after-free) and leaked the libjpeg context
  (:issue:`1167`)

* JPEG codec: start a new decompressor after rejecting JPEGTables that hold an
  image ("Bogus JPEGTables field").  The rejected tables left the decompressor
  ready to decode that image, and the next read reused it and failed with
  "Improper call to JPEG library in state 202", even once valid tables were
  set

* SMinSampleValue and SMaxSampleValue: for integer samples wider than 32
  bits, write the values as DOUBLE, in classic TIFF and BigTIFF alike, clamped
  to the 64-bit range of the sample format (up to 2**64 or 2**63, the doubles
  that UINT64_MAX and INT64_MAX round to), rather than clamping them to a
  32-bit LONG or SLONG, which cannot hold them.  As the values are passed as
  double, integers larger than 2**53 in magnitude are not kept exactly
  (:issue:`1216`)

* TIFFRGBAImage: read contiguous YCbCr images smaller than one subsampling
  block, which Technical Note #2 allows (the samples are padded to whole
  blocks). They were refused with "YCbCr subsampling (h,v) incompatible with
  image size WxH" (:issue:`1226`)

* TIFFRGBAImage: read a subsampled YCbCr strip into a raster narrower than
  the image correctly when the image width is not a multiple of the
  horizontal subsampling: every row of blocks after the first in a strip
  started too early, and the raster held the wrong pixels (:issue:`1234`)

* TIFFRGBAImage: apply ReferenceBlackWhite and YCbCrCoefficients to
  JPEG-compressed YCbCr whose values differ from JFIF's, by reading the
  samples raw and converting them as for other codecs.  libjpeg's
  conversion, which ignores them, is still used for JFIF values, and for
  subsamplings the RGBA interface cannot convert (vertical greater than
  horizontal).  For such images, TIFFRGBAImageBegin() now leaves
  JPEGCOLORMODE set to JPEGCOLORMODE_RAW rather than JPEGCOLORMODE_RGB
  (:issue:`1225`)

* JPEG codec: avoid an unsigned wraparound in JPEGDecodeRaw() when reading
  subsampled YCbCr tiles in JPEGCOLORMODE_RAW from a tile column whose index
  times the tile length exceeds the image length.  The wrapped value was
  never used, but builds with ``-fsanitize=unsigned-integer-overflow``
  aborted there.  (:issue:`1239`)

* tif_lerc: read multi-band floating-point LERC blobs without masks in pixel
  order. Written by other LERC encoders with one band per sample, they were
  read back in band order, without an error (:issue:`1211`)

* tif_lerc: reject a NaN, negative or infinite LercMaximumError. A NaN or
  infinite value made the encoder write every sample as the first value, and a
  negative one made every write fail (:issue:`1218`)

* tif_lerc: warn about a LercParameters version or additional compression that
  the codec does not support, and refuse to write with it when encoding is set
  up, naming the value, instead of failing each strile with "lerc_encode()
  failed". Versions 2 to 6 stay writable where the liblerc in use writes them.
  Versions 2 and 3 store one value per pixel, so a strip or tile that needs
  several fails with an error naming the version (:issue:`1218`)

* tif_lerc: write an image whose only sample is unassociated alpha as ordinary
  data. The encoder used to take the alpha-mask path, leaving no sample to
  encode, and the write failed (:issue:`1222`)

* tif_lerc: reject a sample type that LERC cannot store when encoding or
  decoding is set up, with an error that names SampleFormat and BitsPerSample
  (:issue:`1222`)

* tif_lerc: reject subsampled YCbCr when encoding or decoding is set up. LERC
  stores one value per sample and pixel, so such a strile failed to write with
  "Unexpected number of bytes in the buffer" (:issue:`1222`)

* tif_lerc: size the encoder output buffer from the blob layout. Small strips
  and tiles with many samples per pixel, for example 4x4 float with 5 samples
  and NaN in some of them, or 1 or 2 pixels wide with 256 8-bit samples, could
  not be written, and whether a short last strip could be written depended on
  the strips written before it (:issue:`1217`)

* tif_lerc: size the Deflate or ZSTD output buffer from the LERC blob, so that
  a blob larger than its strip or tile can be written with an additional
  compression (:issue:`1217`)

* tif_lerc: grow the Deflate or ZSTD decompression buffer up to the largest
  valid LERC blob of the strip or tile, so that a blob larger than its strip
  or tile can be read (:issue:`1217`)

* tif_lerc: warn about a LERC blob version at most once per directory, and
  only when it is newer than the LercParameters version, instead of on every
  strip or tile whose version differs (:issue:`1219`)

* tif_lerc: read LERC blobs that hold one band per sample for every data type,
  not only floating point, and with a validity mask shared by the bands, as
  other LERC encoders may write them (:issue:`1219`)

* tif_lerc: read integer LERC blobs that carry a validity mask; invalid
  samples read as 0 (:issue:`1219`)

* tif_lerc: with liblerc 4.0 or later, read LERC blobs that use a noData value
  for pixels valid in some samples only. Floating-point noData samples read as
  NaN; integer ones keep the noData value, unlike samples a validity mask marks
  invalid, which read as 0 (:issue:`1219`)

* tif_lerc: store binary unassociated alpha of 8-bit contiguous images as the
  LERC validity mask only when the other samples of every fully transparent
  pixel are 0, so that the default LercMaximumError of 0 keeps them; those
  samples used to be discarded. With LercParameters version 2 or 3, which
  store one value per pixel, two such samples (grey or a palette index, and
  alpha) that cannot use the mask are stored as one band per sample (liblerc
  3.0 or later; earlier versions of libtiff cannot read such blobs). Document the convention, and what a maximum
  error of 0 keeps (the sign of a zero may be lost), in the LERC codec page
  and the TIFFSetField manual page (:issue:`1220`)

* TIFFWriteScanline(): refuse a skipped row for compressed data before
  changing the image, whatever seek method the codec has. The JPEG 2000 codec
  installs a seek on read-only handles, and on such a handle switched to
  writing with TIFFSetMode() a skipped row grew ImageLength and the strip
  arrays before it was refused

Other changes:

* TIFFOpen(), TIFFOpenExt(), TIFFOpenW(): open the file close-on-exec
  (O_CLOEXEC; O_NOINHERIT on Windows builds that use tif_unix.c rather than
  Win32 I/O), so that programs run with exec(), or child processes on
  Windows, do not inherit the descriptor.  A program that
  relied on passing the descriptor to a child can open the file itself and
  use TIFFFdOpen() (:issue:`1132`)

* The memory used to track directories now counts against the per-handle memory
  limit set with TIFFOpenOptionsSetMaxCumulatedMemAlloc()

* Correct the value of TIFFTAG_ILLUMINANTDATA3 to 52535, to match the DNG
  specification

* LZWEncode(): remove the _WINDOWS-specific hash entry handling

* Declare the memory allocation functions in tiffio.h with allocation
  attributes, so compilers can diagnose mismatched deallocation and misused
  sizes; the deallocator attribute form is skipped on Intel and NVIDIA
  compilers (:issue:`880`)

Documentation
-------------

* Add an AI policy

* Reporting bugs: remove private and stale email addresses and report security
  issues via GitLab (:issue:`942`)

* HOWTO-RELEASE: update for 2026, including the optional adjacent gnulib
  (:issue:`897`), and use HTTPS for the release archive and signature links

* TIFFRGBAImage, TIFFReadRGBAImage: document the requested orientation handling
  (:issue:`791`)

* TIFFComputeTile(): document that coordinates are not clamped

* TIFFReadBufferSetup(): document the effect of replacing the buffer while
  reading scanlines

* Defining new tags, TIFFGetField: document that the values of IFD, IFD8 and
  LONG8 tags are passed and returned as uint64_t in ClassicTIFF as well as in
  BigTIFF (:issue:`745`)

* tiffcp: document the ZSTD, WebP, LERC and JBIG compression options and the
  JPEG quality and RGB options in the manual page, including WebP lossless
  compression with -c webp:p100, and list p100 in the usage text instead of a
  predictor value, which WebP compression does not use (:issue:`851`)

Tools changes
-------------

New/improved functionality:

* tiffcp: compress 16-bit images with lossless JPEG, keeping their photometric
  interpretation (:issue:`635`)

* tiffinfo: add the -A option, which limits the memory libtiff allocates for
  each file, as the cumulated allocation limit of TIFFOpenOptions does
  (:issue:`1137`)

* :program:`tiffcp`: add the ``v`` sub-option of :command:`-c lerc`, to select
  the Lerc2 version written, for example :command:`-c lerc:v6` for version
  2.6, which compresses lossless floating-point data (:issue:`1223`)

Bug fixes:

* tiffcp: copy YCbCr images that are not JPEG-compressed as YCbCr, with their
  sampling and colour tags.  Their unconverted samples were labelled RGB, or,
  with JPEG output, converted again as if they were RGB

* tiffset: pass the values of an IFD tag as 64-bit values when the library
  stores them so, as it does for tags registered with TIFFMergeFieldInfo() and
  for unknown tags, rather than always as 32-bit values (:issue:`745`)

* tiffset: set SMinSampleValue and SMaxSampleValue to the value given, which
  was ignored and written as 0, and do not take the file name as a tag value
  (:issue:`879`, :issue:`1150`)

* tiffset: pass TransferFunction and ColorMap values as the curves libtiff
  reads, checking their number against BitsPerSample, instead of reading past
  the values given; refuse other tags of a variable number of values that are
  set without a count, such as GrayResponseCurve, instead of passing them an
  array libtiff may read as something else (:issue:`1150`)

* tiffset: write the values given for an UNDEFINED tag, such as
  AsShotICCProfile, instead of uninitialised memory; set tags with a 32-bit
  count, such as ICC Profile and XMLPacket, which were skipped, so that their
  values were read as options; and refuse, rather than skip, any tag that
  tiffset cannot set (:issue:`1151`, :issue:`1212`)

* tiffgt: check the TIFFReadDirectory() return value (:issue:`883`)

* tiffinfo: describe the -<number> and -o options in the usage text as
  displaying only the directory selected, not as an option named -#
  (:issue:`471`)

* tiffgt: accept the documented -c and -r options, and document them and -f as
  having no effect, since tiffgt always uses a full colour window and runs in
  the foreground; remove the unimplemented c and r keys from the manual page
  (:issue:`1053`)

* tiff2bw, tiff2ps, tiffcrop: harden multiplication overflow cases (:issue:`874`)

* pal2rgb, raw2tiff, tiffmedian: check allocation failures (:issue:`872`)

* fax2tiff: release the TIFF handle used to decode the input

* tiff2pdf: fix the build without CCITT support

* tiff2pdf, tiffdump: do not call _TIFFmalloc() with a zero size

* tiffmedian: refuse 16-bit input and skip extra samples, which were read as
  colour data and produced a palette image that did not match the input

* tiffdump: dump directories with no entries, instead of failing with "No space
  for TIFF directory"

* tiffcrop: seed the shifted sub-byte sample extraction from the output's
  pending bits instead of the raw source word, which could set stray bits
  in the first samples of -z selections and composite regions
  (:issue:`1180`)

* tiffcrop: avoid undefined signed left shifts when packing 24- and 32-bit
  groups of samples with the top bit set (:issue:`1106`)

* tiffcrop: write JPEG-compressed YCbCr input converted to RGB as RGB,
  without the YCbCr subsampling, positioning, coefficients and reference
  black/white tags, when the output is not JPEG-compressed: the tile and
  strip buffers were sized for subsampled data and overrun (:issue:`1144`)

* tiffcrop: combine several -z regions of equal width (or length, for
  -E left and right) instead of always rejecting them (:issue:`1170`)

* tiffcrop: advance the 16-bit sub-byte packing buffer between trailing
  flush bytes, which repeated the first byte whenever more than eight
  bits were pending at the end of a line or region

* tiffcrop: read the fifth byte of 26- to 31-bit samples that span five
  bytes, instead of reusing the first byte, which changed the low bits of
  such samples in region crops, composite -z selections, -R, -F and
  planar-separate input (:issue:`1185`)

* tiffcrop: read packed samples in file byte order on big-endian hosts,
  where their bytes were reversed, corrupting mirroring, rotation, region
  extraction, composites and planar-separate input for 1-bit and other
  depths that are not a whole number of bytes (:issue:`1188`)

* tiff2ps: avoid a signed integer overflow in the ASCII85 encoder for
  bytes of 0x80 and above (:issue:`1148`)

* tiff2ps: reject images with fewer colour samples than their photometric
  interpretation needs, once extra samples are excluded, instead of
  reading alpha from the next pixel (:issue:`743`)

* tiff2ps: drop control characters from the %%Title and %%Creator header
  comments, where they could end the comment line, and cap the lines at 255
  characters; text that is empty, starts with a parenthesis or starts or
  ends with a blank is written as a parenthesised DSC string.  8-bit text
  passes through, truncation keeps UTF-8 characters whole, and
  %%DocumentData declares Clean8Bit when 8-bit text was written
  (:issue:`853`)

* tiff2bw, pal2rgb: copy the WhitePoint tag, which was always dropped
  (:issue:`1145`)

* tiffcp: keep the TransferFunction of images with extra samples, such as
  greyscale with alpha, which was dropped with an error (:issue:`1149`)

* tiff2pdf: decode Deflate-compressed YCbCr images instead of passing their
  data through into an image declared as RGB, which gave wrong colours,
  and for subsampled images an image stream too short for its size
  (:issue:`1199`)

* tiff2pdf: convert subsampled YCbCr images whose length is not a multiple
  of the vertical subsampling to RGB, when the output is not JPEG-compressed,
  instead of failing to decode their last strip (:issue:`1146`)

* tiff2pdf: convert tiled YCbCr images to RGB when the output is not
  JPEG-compressed, instead of refusing them with "No support for YCbCr to RGB
  in tile" (:issue:`1146`)

* tiff2pdf: apply the Orientation of untiled YCbCr images once.  Converting
  them to RGB also reordered their pixels, so they came out mirrored or
  upside down for orientations other than 1 and 5 (:issue:`1198`)

* tiff2pdf: convert old-style JPEG (OJPEG) images by decoding them.  Passing
  their data through, which tiff2pdf attempted instead, has failed for every
  such image since libtiff 3.9.0, as the JPEG table tags hold file offsets
  rather than the tables.  Without ``-j`` or ``-z`` the output is
  uncompressed (:issue:`1146`)

* tiff2pdf: with ``-j``, crop subsampled YCbCr tiles at the right edge by
  whole subsampling blocks, and re-encode images whose YCbCrCoefficients or
  ReferenceBlackWhite differ from JFIF's from their RGB conversion, as
  OJPEG images are.  Those edge tiles were cropped through the blocks, which
  corrupted them, and the colour tags were lost.  Images re-encoded from
  RGB, OJPEG included, keep their chroma subsampling, and 4x4 input, which
  failed with "Sampling factors too large for interleaved scan", is encoded
  2x2 (:issue:`1213`)

* tiff2pdf: show the partial right-edge and bottom-edge tiles of
  JPEG-compressed images passed through to the PDF as their part of the
  image.  The JPEG data of such a tile codes the whole padded tile, but its
  image was declared at the size of the part inside the image: viewers that
  read the samples in order (Poppler) sheared right-edge tiles, and those
  that scale the image to its declared size (Quartz) squeezed right-edge
  and bottom-edge tiles.  The image is now declared at the size of the
  tile, and clipped to the part inside the image on the page
  (:issue:`1197`)

* tiff2pdf: pass through the JPEG data of tiles that hold their own tables,
  which libtiff writes with JPEGTABLESMODE 0, in an image without a
  JPEGTables tag.  Every image of such a file was written as an empty
  stream, and tiff2pdf reported no error (:issue:`1242`)

* tiff2pdf: show the JPEG data of CMYK images, passed through to the PDF or
  encoded with ``-j``, in their colours.  libtiff codes the CMYK samples
  themselves, with no Adobe APP14 marker, but their images told viewers to
  convert them from YCCK (``/ColorTransform 1``), and Poppler showed them
  in the wrong colours.  The same was so of RGB images with four samples,
  which tiff2pdf takes as inverse CMYK, encoded with ``-j``
  (:issue:`1252`)

* tiff2pdf: show the JPEG tiles of an image with PhotometricInterpretation
  RGB, which are passed through to the PDF, in their colours.  Their JPEG
  data codes the RGB samples themselves, but their images told viewers to
  convert them from YCbCr (``/ColorTransform 1``) (:issue:`1241`)

* tiff2pdf: decode and re-encode JPEG-compressed images whose strips hold
  their own tables, which libtiff writes with JPEGTABLESMODE 0, or 1 (the
  default of GDAL), rather than pass them through.  The strips were joined
  into one JPEG stream with the tables of the first strip only, so the
  later strips were decoded with the wrong Huffman tables, and tiff2pdf
  reported no error.  Strips that repeat the tables of the first strip, and
  select the same ones in their frame and scan headers, are still passed
  through, and a warning names the strip that differs (:issue:`1243`)

* ppm2tiff, raw2tiff, tiff2bw, tiffdither and tiffmedian: exit with status 1
  when the image cannot be written, for example because the disk is full, and
  remove the incomplete output file.  They exited with status 0 and left the
  file behind (:issue:`1281`)

* fax2tiff, pal2rgb, ppm2tiff, raw2tiff, rgb2ycbcr, thumbnail, tiff2bw,
  tiff2rgba, tiffcp, tiffdither and tiffmedian: remove the output file also
  when not even the TIFF header can be written, if the run created the file.
  If the output is a symbolic link, keep both the link and the file that it
  refers to, which may then be incomplete, when the run fails
  (:issue:`1281`)

* rgb2ycbcr: fail when the image data cannot be encoded, for example because
  the compression scheme is not configured, instead of writing a file without
  image data and exiting with status 0 (:issue:`1281`)

* fax2ps, pal2rgb, tiff2pdf, tiff2ps and tiffsplit: exit with status 1 when the
  last writes, made as the output is closed, fail; fax2ps and tiff2ps ignored
  every write error (:issue:`1281`)

* fax2tiff, thumbnail: check the writing of the image rows, and of the
  directory of the thumbnail (:issue:`1281`)

* tiffcp: report a compression scheme that is not configured, for the input or
  the output, instead of exiting with status 1 and no message (:issue:`1281`)

Changes to contributed and unsupported tools
--------------------------------------------

* thumbnail: reject filter widths that overflow uint16_t

* thumbnail: copy the WhitePoint tag to the copy of the original image
  (:issue:`1145`)

* thumbnail: fix a signed integer overflow when scaling images close to 2^31
  pixels wide or high, and fail when a strip cannot be read instead of
  scaling a partly read image (:issue:`950`)

* rgb2ycbcr, addtiffo, dbs, iptcutil, pds, ras2tiff, sgi2tiff, sgisv, ycbcr,
  tif2ras: check allocation failures (:issue:`872`)

* addtiffo: fix the destination pixel stride in TIFF_DownSample() for multi-byte
  samples (:issue:`852`)

* addtiffo: handle 32-bit signed integer samples (:issue:`977`)

* addtiffo: remove a redundant byte swap in TIFFWriteOvrRow() that corrupted
  multi-byte overview data (:issue:`978`)

* addtiffo: clamp the strip height to ImageLength, fixing a heap over-read
  with ``-r average`` on strips taller than the image

* addtiffo: sample overview cells that span source strips or tiles from the
  right source rows and columns, and write every overview row, when the strip
  or tile size is not a multiple of the reduction factor (:issue:`1054`)

* addtiffo: reject ``-r`` without a method and options without a file name,
  which read past the end of the argument list (:issue:`1054`)

* addtiffo: check the TIFFSetSubDirectory() and write results in the overview
  cache, and report failures to write the overview data (:issue:`1054`)

* addtiffo: warn that ``-subifd`` is not supported, and list it in the usage
  text; overviews are always appended to the main IFD chain (:issue:`1054`)

* addtiffo: build the overviews of ITU L*a*b* images unsubsampled, as libtiff
  stores them, fixing a heap buffer overflow and wrong overviews (the packed
  path also ran, incorrectly, without the tag), and copy a valid
  YCbCrSubSampling to the overviews, aligning the tiles of JPEG overviews to
  it (tiled JPEG YCbCr images with a subsampling factor of 4 could not be
  given overviews); use the default YCbCrSubSampling of YCbCr images rather
  than uninitialised factors, refuse factors other than 1, 2 and 4, and
  check the offsets used to build subsampled overviews (:issue:`1043`)

* oss-fuzz: add fuzzers for TIFF decoding and the PackBits decoder, and update
  the decode and read_rgba fuzzers
