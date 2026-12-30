Unit Tests and Coverage
=======================

.. image:: ../images/cover.jpg
    :width: 110
    :alt: cover


Overview
--------

LibTIFF's test suite is written in C++ with `GoogleTest
<https://github.com/google/googletest>`_, in ``test/unit/``.  It is the
whole of the automated test suite: the earlier shell-script and plain-C
regression tests under ``test/`` have been converted into these suites,
and ``test/`` itself now only distributes the test images and reference
files they read.  There are four kinds of test:

- *black-box* tests, which use only the public API declared in
  ``tiffio.h`` and link the regular library, and pin the form and
  behaviour of the exported interface;
- *white-box* tests, which exercise library internals directly, including
  functions which are not part of the public API;
- *tool* tests, which run the command-line tools as child processes and
  check their output and exit status (see `Command-line tool tests`_); and
- *in-process tool* tests, which call the functions of a split tool's
  modules directly (see `In-process tool tests`_).

The unit tests are optional for local builds.  They require a system
installation of GoogleTest; they are skipped automatically when it is not
available.  CI builds them in every test job.


Enabling and running the tests
------------------------------

CMake
~~~~~

The ``unit-tests`` option accepts ``ON``, ``OFF`` or ``AUTO`` (the default).
With ``AUTO`` the tests are built if GoogleTest is found by
``find_package``, and silently skipped otherwise.  With ``ON``, a missing
GoogleTest is an error.  The unit tests also require the regression test
option ``tiff-tests`` to be ``ON`` (its default).

::

    cmake -S . -B cmake-build -Dunit-tests=ON
    cmake --build cmake-build
    ctest --test-dir cmake-build -L unit --output-on-failure

The ``-L unit`` label selects only the unit tests; without it, ``ctest``
runs the complete suite.

Autotools
~~~~~~~~~

Use ``--enable-unit-tests``.  In the default (auto) mode the tests are
skipped unless their requirements are found.  The requirements are:

- a C++ compiler (the C++ stream API, ``--enable-cxx``, is not needed),
- GoogleTest, located with ``pkg-config``,
- the tests (``--disable-tests`` disables the unit tests too).

The white-box tests link ``libtiff_unit``, a static, never-installed
convenience copy of the library built only when the unit tests are
enabled, so a shared-only build (``--disable-static``) runs the full
suite.

::

    ./configure --enable-unit-tests
    make
    make check

To run only the unit tests, run ``make check`` in the ``test/unit``
directory.

.. note::

    *Maintainers:* ``configure.ac`` uses ``PKG_PROG_PKG_CONFIG`` and
    ``PKG_CHECK_MODULES``, so running ``autogen.sh`` requires ``pkg.m4``
    (installed with the ``pkg-config`` development files) to be present.


Testing strategy
----------------

The unit tests are being developed in three phases:

1. Black-box tests of the public API pin the form of every exported
   function and the current behaviour of the interface.
2. With that safety net in place, the library internals can be refactored:
   any change in the observable behaviour of the public API is caught by
   the black-box tests.
3. White-box tests of the refactored internals follow, using the
   mechanisms described under `White-box tests`_.

The black-box tests of phase 1 are complete, and cover every exported
symbol.  The white-box mechanisms already exist, and are used by a small
number of tests written before the black-box suites.

For new contributions, the default is a black-box test of the public
behaviour being added or changed.  Use the white-box mechanisms only for
internals that cannot reasonably be reached through the public API.


Writing tests
-------------

Tests live in ``test/unit/``, in files named ``test_<name>.cpp``, each
built into a ``unit_<name>`` program.  A new test must be added to both
``test/unit/CMakeLists.txt`` and ``test/unit/Makefile.am``, as described
below.  All unit tests are registered under the CTest ``unit`` label.

Black-box public API tests
~~~~~~~~~~~~~~~~~~~~~~~~~~

A black-box test exercises the library only through its public interface.
It includes ``tiffio.h`` (and ``tiff_test_support.h`` for the fixtures),
and must not include the library-private headers such as ``tiffiop.h``.
It is linked against the regular library, so that only exported symbols
are available, and a use of an internal function fails to link:

- in CMake, register it with ``tiff_public_test(<name>)``, which links the
  ``tiff`` target;
- in Automake, add ``unit_<name>`` to ``check_PROGRAMS`` with
  ``unit_<name>_SOURCES`` and ``unit_<name>_LDADD`` naming
  ``libtiff.la`` (not ``libtiff_unit.la``).

The existing suites are organised by area of the API (for example
``test_open.cpp``, ``test_get_set_field.cpp``, ``test_strip_io.cpp``,
``test_directory.cpp`` and ``test_rgba.cpp``); add tests for a function to
the suite which owns it.  The suites follow these conventions:

- They *characterise* the current behaviour: the tests assert what the
  library does now, so that a refactoring which changes it is noticed.
  Where the behaviour is surprising, the test says so in a comment.  A
  suspected bug is reported, and is not silently encoded as expected
  behaviour.  Where the current output is wrong, do not compare it byte
  for byte or pixel for pixel: check only what is correct (the structure
  and the metadata), say in a comment what is wrong and which issue
  reports it, and file one issue for each distinct defect.  The merge
  request which fixes the defect then adds the full check.
- Files are created in memory with ``MemoryTiff``, and diagnostics are
  captured with ``ErrorCapture`` (see `Test fixtures`_).  Only the tests of
  the file-based interfaces, such as ``TIFFOpen()``, use temporary files.
- Cases which need an optional codec check ``TIFFIsCODECConfigured()`` and
  call ``GTEST_SKIP()`` when it is not configured, so that the suite passes
  in every build configuration.

API signature pins
~~~~~~~~~~~~~~~~~~

``test/unit/test_api_signatures.cpp`` binds every symbol exported through
the linker version script, ``libtiff/libtiff.map``, to a function pointer
of its exact declared type::

    static constexpr TIFF *(*p_TIFFOpen)(const char *, const char *) = &TIFFOpen;

C++ does not convert implicitly between function pointer types, so any
change to the return or parameter types of an exported function breaks the
build of this test.  Such a change alters the ABI and must be deliberate;
when it is, update the pin alongside it.  Because the test links the
regular library, it also checks that every pinned symbol is exported.
The public API is pinned with ``tiffio.h`` alone; the exported internal
symbols used by the tools (for example ``_TIFFMultiply32``) are pinned in a
separate, marked section, which is the only place in the black-box tests
where ``tiffiop.h`` is included.

The ``unit_api_pin_completeness`` test checks that every symbol in
``libtiff.map`` has a pin.  It is registered in both build systems, each
using the tools it can rely on: CTest runs
``test/unit/check_api_pins.cmake`` with ``cmake -P`` (no shell needed),
and the Autotools harness runs the equivalent
``test/unit/check_api_pins.sh``.  A merge request which exports a
new symbol must therefore:

- add a pin for it to ``test_api_signatures.cpp``, following the existing
  entries: the pointer itself, its entry in the ``kPins`` table which is
  checked at run time, and the expected count ``kExpectedPins`` (which is
  platform-conditional: ``TIFFOpenW`` and ``TIFFOpenWExt`` are declared and
  exported only on Windows, so the count there is two higher); and
- add behavioural tests for it to the suite which owns its area of the
  API.

White-box tests
~~~~~~~~~~~~~~~

White-box tests reach the library internals.  They are registered with
``tiff_unit_test(<name>)`` in CMake, and in Automake with
``unit_<name>_LDADD`` naming ``libtiff_unit.la``.  There are
two patterns, named after the module under test (``tif_dirread.c`` in
the examples below).

Tests of internal interfaces
^^^^^^^^^^^^^^^^^^^^^^^^^^^^

``test_<module>.cpp``, for example ``test_dirread.cpp``, includes the
internal headers (``tiffiop.h`` and friends) and calls internal
(non-static, ``_TIFF``-prefixed or otherwise unexported) functions.  It is
linked against the static library archive: the ``tiff_unit`` target in
CMake, and ``libtiff_unit.la`` in Automake.  Use this pattern for an
internal function which is reachable through a header but not through the
public API.

Tests of static functions
^^^^^^^^^^^^^^^^^^^^^^^^^

``test_<module>_internals.cpp``, for example ``test_dirread_internals.cpp``,
directly includes the library source file (``#include "tif_dirread.c"``)
so that the test can call ``static`` functions and see file-local types.
Use this pattern for narrowly scoped helpers, such as range checks, which
are not worth exposing.  It has several caveats:

- The test translation unit contains its own copy of the module.  It
  must precede the library archive on the link line so that its copies of
  the symbols are used and the archive member is not pulled in as well
  (which would give duplicate symbols).  The build files already do this;
  follow the existing entries when adding a test.
- Unity builds must be disabled for the test targets (CMake
  ``UNITY_BUILD OFF``, which ``tiff_unit_test()`` sets), since combining
  them with other sources would merge the module into unrelated
  translation units.
- Because the included module is compiled as part of the test, the
  library's own coverage of that module comes from the test's copy.

Promoting static functions
^^^^^^^^^^^^^^^^^^^^^^^^^^

A function tested via direct inclusion may later be *promoted* to an
internal (non-public) interface so that the ordinary test pattern can be
used.  Promote a static function when:

- it has meaningful logic of its own;
- it is a shared seam, that is, used or useful to other modules; or
- its direct-include test is becoming unwieldy.

To promote a function:

- rename it with a ``_TIFF`` prefix;
- declare it in ``tiffiop.h`` (or in a per-module internal header) with
  complete Doxygen markup;
- do **not** add it to the version script or the Windows ``.def`` files,
  since it is not part of the library's exported interface.

``_TIFFReadDirEntryCheckedRational`` in ``tif_dirread.c`` is an example.

Tool layout
~~~~~~~~~~~

Command-line tools are being split, one at a time, from a single source
file into modules which tests can call.  ``tiffsplit`` was the first,
``tiff2pdf`` the second, ``tiffcp`` the third, ``tiffinfo`` the fourth,
``tiffdump`` the fifth, ``tiffset`` the sixth, ``tiffcmp`` the seventh,
``tiff2bw`` the eighth, ``pal2rgb`` the ninth, ``tiff2rgba`` the tenth,
``tiffdither`` the eleventh, ``rgb2ycbcr`` the twelfth, ``thumbnail`` the
thirteenth, ``tiffmedian`` the fourteenth, ``ppm2tiff`` the fifteenth,
``raw2tiff`` the sixteenth, ``fax2tiff`` the seventeenth, ``fax2ps`` the
eighteenth, ``tiff2ps`` the nineteenth and ``tiffcrop`` the twentieth.
``tiffsplit`` is laid out as follows::

    tools/tiffsplit/
        CMakeLists.txt  the tool's CMake build
        Makefile.am     the tool's Autotools build
        main.c          main() and, for tiffsplit, usage()
        tiffsplit.h     declarations private to the tool
        alloc.c         size-limited allocation
        filename.c      output file names
        copy.c          copying a directory's tags and image data

``tools/tiff2pdf/`` has, besides ``main.c``, ``options.c`` and
``tiff2pdf.h``, a module for each part of the conversion.

``tools/tiffcp/`` has, besides ``main.c``, ``options.c`` and ``tiffcp.h``:
``input.c`` (opening inputs and choosing their images), ``alloc.c``
(size-limited allocation), ``directory.c`` (copying a directory and its
tags), ``tags.c`` and ``exif.c`` (copying tags and the EXIF directory),
``copy.c`` (the copy routines and the choice among them) and ``buffer.c``
(reading and writing whole images in memory).  Its option parsing is inline
in ``main()``, so it is tested through the command line; ``options.c``
holds most of the option variables, the parsing of ``-c`` arguments and
``tiffcp_usage()``.

``tools/tiffinfo/`` has, besides ``main.c``, ``options.c`` and
``tiffinfo.h``: ``error.c`` (the error handler and the memory limit),
``data.c`` (reading and printing decoded strips and tiles), ``rawdata.c``
(the same for the data as stored) and ``info.c`` (printing one directory and
reading its data).  Its option parsing and its walk of the directories,
with the EXIF, GPS and SubIFD directories, are inline in ``main()``, so they
are tested through the command line; ``options.c`` holds the usage function
and the option variables and exit status.

``tools/tiffdump/`` has, besides ``main.c``, ``options.c`` and
``tiffdump.h``: ``error.c`` (the diagnostics), ``dump.c`` (the header, the
walk of the directories and the entries of each) and ``print.c`` (printing
tags, types and values).  Its option parsing and its loop over the files are
inline in ``main()``, so they are tested through the command line;
``options.c`` holds the usage function and the variables which the modules
share.  ``tiffdump`` reads the file itself through a descriptor, so its
in-process tests give it an anonymous scratch file.

``tools/tiffset/`` has, besides ``main.c``, ``options.c`` and
``tiffset.h``: ``alloc.c`` (size-limited allocation), ``field.c`` (finding
the field which a tag name or number stands for), ``value.c`` (parsing tag
values) and ``curve.c`` (setting TransferFunction and ColorMap).  Its option
parsing, the storing of the values of every other tag and the rewriting of
the directory are inline in ``main()``, so they are tested through the
command line; ``options.c`` holds the usage function.

``tools/tiffcmp/`` has, besides ``main.c``, ``options.c`` and
``tiffcmp.h``: ``compare.c`` (comparing the current directories and their
scanlines), ``diff.c`` (reporting differing samples and counting them) and
``tags.c`` (comparing tags).  Its option parsing and its walk of the
directories are inline in ``main()``, so they are tested through the
command line; ``options.c`` holds the usage function, the option variables
and the geometry of the first file's image.  ``compare.c`` and ``diff.c``
hold the two results of a comparison.

``tools/tiff2bw/`` has, besides ``main.c``, ``options.c`` and
``tiff2bw.h``: ``convert.c`` (weighing rows of samples and colour map
entries into grey, the test of a colour map's depth and the channel
weights) and ``tags.c`` (copying tags).  Its option loop, its checks of the
input, the tags it sets and its conversion loop are inline in ``main()``, so
they are tested through the command line; ``options.c`` holds the parsing of
``-c``, the usage function and the compression variables.

``tools/pal2rgb/`` has, besides ``main.c``, ``options.c`` and
``pal2rgb.h``: ``cmap.c`` (the test of a colour map's depth) and ``tags.c``
(copying tags).  Its option loop, its checks of the input, the tags it sets,
its scaling of a 16-bit colour map and its conversion loop are inline in
``main()``, so they are tested through the command line; ``options.c`` holds
the parsing of ``-c``, the usage function and the compression variables.

``tools/tiff2rgba/`` has, besides ``main.c``, ``options.c`` and
``tiff2rgba.h``: ``convert.c`` (setting the output's tags and choosing the
conversion), ``whole.c`` (converting a whole image through one raster) and
``blocks.c`` (converting by strip or tile).  Its option loop, its opening of
the files and its loop over the directories are inline in ``main()``, so
they are tested through the command line; ``options.c`` holds the usage
function and the option variables.

``tools/tiffdither/`` has, besides ``main.c``, ``options.c`` and
``tiffdither.h``: ``dither.c`` (the Floyd-Steinberg dithering, with the size
of the image and the threshold).  Its option loop, its checks of the input,
the tags it sets and its loop over the directories are inline in ``main()``,
so they are tested through the command line; ``options.c`` holds the parsing
of ``-c``, the usage function and the compression variables.

``tools/rgb2ycbcr/`` has, besides ``main.c``, ``options.c`` and
``rgb2ycbcr.h``: ``luma.c`` (the luma tables and the conversion of a clump of
pixels), ``raster.c`` (the sizes of the strips and the conversion of the
raster into them) and ``convert.c`` (converting one directory).  Its option
loop, its opening of the files and its loop over the inputs and their
directories are inline in ``main()``, so they are tested through the command
line; ``options.c`` holds the usage function and the option variables.  The
tool is for testing and is not installed.

``tools/thumbnail/`` has, besides ``main.c``, ``options.c`` and
``thumbnail.h``: ``tags.c`` (copying tags), ``copy.c`` (copying the strips or
tiles of an image and its directory), ``scale.c`` (the box filter, the
contrast curves and their tables) and ``generate.c`` (writing the thumbnail
of one directory).  Its option loop, its opening of the files, its allocation
of the thumbnail and its loop over the directories are inline in ``main()``,
so they are tested through the command line; ``options.c`` holds the usage
function and the option variables.  The tool is for testing and is not
installed.

``tools/tiffmedian/`` has, besides ``main.c``, ``options.c`` and
``tiffmedian.h``: ``boxes.c`` (the histogram and the median cut),
``colormap.c`` (the colour map and the colour cells of the inverse map) and
``quant.c`` (mapping the image to the colour map, with and without
Floyd-Steinberg dithering).  Its option loop, its checks of the input, the
making of the colour boxes, the colour map which it takes from them, the
opening of the output and the tags it sets are inline in ``main()``, so they
are tested through the command line; ``options.c`` holds the parsing of
``-c``, the usage function and the option variables.

``tools/ppm2tiff/`` has, besides ``main.c``, ``options.c`` and
``ppm2tiff.h``: ``header.c`` (reading a header value, refusing an input which
is not PPM and the checked multiplication of sizes) and ``pack.c`` (packing a
row of samples into its depth).  Its option loop, its opening of the input,
its reading of the magic number, of the white space and comments and of the
header, the choice of the packer, the tags it sets and its reading loop are
inline in ``main()``, so they are tested through the command line;
``options.c`` holds the parsing of ``-c``, the usage function and the option
variables.

``tools/raw2tiff/`` has, besides ``main.c``, ``options.c`` and
``raw2tiff.h``: ``swab.c`` (swapping the bytes of the samples of a row) and
``guess.c`` (guessing the width and length of the input, and the correlation
of two rows which it uses).  Its option loop, its opening of the input, its
checks of the sizes, the opening of the output, the tags it sets and its
reading loop, which interleaves the bands, are inline in ``main()``, so they
are tested through the command line; ``options.c`` holds the parsing of
``-c``, the usage function and the option variables.

``tools/fax2tiff/`` has, besides ``main.c``, ``options.c`` and
``fax2tiff.h``: ``copy.c`` (decoding one input and writing its rows to the
output, with the row buffers, the handle through which the input is read and
the counts of bad rows).  Its option loop, its allocation of the row buffers,
its making of that handle, the tags of each page and its loop over the inputs
are inline in ``main()``, so they are tested through the command line;
``options.c`` holds the usage function and the option variables.

``tools/fax2ps/`` has, besides ``main.c``, ``options.c`` and ``fax2ps.h``:
``runs.c`` (writing one decoded row as run-length text, with the row counter),
``page.c`` (the document header and writing one directory as a page, with the
page count and the exit status) and ``select.c`` (writing the pages selected
with ``-p``, or all of them).  Its option loop, its list of pages, its copying
of standard input to a temporary file, the trailer and the check of the writes
are inline in ``main()``, so they are tested through the command line;
``options.c`` holds the usage function and the option variables.

``tools/tiff2ps/`` has, besides ``main.c``, ``options.c`` and
``tiff2ps.h``: ``image.c`` (the tags of the current image and the check of
whether it can be converted), ``convert.c`` (walking the directories of a
file, reading their tags and the size of the image), ``layout.c`` (placing,
rotating and scaling an image and splitting it over pages), ``dsc.c`` (the
document header and trailer), ``level1.c`` (``tiff2ps_PSpage()``, the entry
for a page at every level, the image operators and data of PostScript level
1, and the Photoshop comment), ``level2.c`` (the operators and data of levels
2 and 3) and ``ascii85.c`` (ASCII85 encoding).  Its option loop, its checks
of the options together, its opening of the files and its loop over them are
inline in ``main()``, so they are tested through the command line;
``options.c`` holds the usage function, the size-limited allocation and the
option variables which several modules use.  An option which only ``main()``
and one module use is in that module.  A module is a subject, so a function
may be in a module other than that of its only caller: the check of the tags
is in ``image.c`` although only ``convert.c`` calls it, and likewise for the
functions of ``layout.c`` and for the header and trailer of ``dsc.c``.

``tools/tiffcrop/`` has, besides ``main.c``, ``options.c`` and
``tiffcrop.h``: ``init.c`` (setting the structures of settings to their
starting values), ``dump.c`` (writing the dump files of ``-D``), ``sizes.c``
(bit offsets and the sizes of rows and buffers), ``extract.c`` (copying
samples out of interleaved rows), ``combine.c`` (interleaving separate
planes), ``rotate.c``, ``mirror.c`` (mirroring and inverting),
``geometry.c`` (working out the selected regions and the sections of the
output pages), ``read.c`` (reading a directory into one buffer),
``regions.c`` (extracting and transforming the selections) and ``write.c``
(copying tags and writing the output).  Its loop over the inputs and their
images, its opening of the dump files and the order of the steps for each
image are inline in ``main()``, so they are tested through the command line;
``options.c`` holds the option parsing, the usage function, the paper sizes,
the size-limited allocation and the option variables which several modules
use.  A module is a subject, as for ``tiff2ps``: the functions of
``combine.c`` are called only from ``read.c``, those of ``sizes.c`` include
two which only ``geometry.c`` calls, and ``extract.c``, ``dump.c``,
``mirror.c`` and ``regions.c`` likewise hold functions which one other
module alone calls.

A split tool's folder is ``tools/<tool>/``.  It has build files of its
own, and its executable is built there, as ``tools/<tool>/<tool>`` in the
build tree, because a file and a directory cannot both be named
``tools/<tool>``.  The installed name and location do not change.  A tool
without a folder is still a single file, ``tools/<name>.c``, built in
``tools/``.

``tiffgt`` is tested through its argument checks only, and at present is not
to be split.  It calls ``glutInit()`` after it has read its options and
before it opens any file, ``glutInit()`` needs a display, and CI has none.
A split would give modules whose functions could not be called in a test.
The maintainers may change this position, for example if the tool is changed
to read its file before ``glutInit()``.

Because of this, an existing build tree which still holds the old
``tools/<tool>`` executable cannot be reconfigured after a tool is split:
CMake fails with "Not a directory", and an Autotools build directory
outside the source tree fails likewise when ``configure`` writes
``tools/<tool>/Makefile``.  Delete the old
executable, or use a fresh build directory.

A split tool follows these rules:

- ``main.c`` holds ``main()`` only.  A tool's existing option-parsing and
  usage functions go in ``options.c``, which is part of the library so that
  they can be tested.  ``tiffsplit`` is an exception: its option parsing is
  inline in ``main()``, and ``usage()`` is called only from ``main()``, so
  it stays in ``main.c``, because a move-only split does not extract code
  from a function body.
- Declarations shared between the tool's files are in a header private to
  the tool, ``<tool>.h``.
- ``static`` is removed only from functions and variables which another
  file or a test needs; anything used only inside its own file stays
  ``static``.
- Every function and variable of the tool which has external linkage is
  named with a prefix which belongs to that tool, so that its library
  cannot clash with libtiff, with a codec library, with the C library or
  with another tool's library in a static link or in one test program.
  This follows existing practice: the library's public names start
  ``TIFF``, its internal, unexported names start ``_TIFF`` (see
  `Promoting static functions`_), the code shared by the tools
  (``tools/tiff_tools.h``) starts ``TIFFTools``, and the functions of
  ``tiff2pdf`` start ``t2p_``.

  - The prefix is the tool's existing one where its code already has one
    (``t2p_`` for ``tiff2pdf``; ``tiff2pdf_``, and ``t2p`` followed by a
    capital, as in ``tiff2pdf_match_paper_size`` and ``t2pWriteFile``,
    are accepted as they are).  Otherwise it is ``<tool>_``, added in
    front of the old name unchanged (``newfilename`` becomes
    ``tiffsplit_newfilename``).
  - No name of a tool's function or variable starts ``TIFF`` or ``_TIFF``
    (the library's), ``TIFFTools`` (the shared tool code), or with the
    prefix of a library which the tools link (``jpeg_``, ``png_``,
    ``deflate``, ``inflate``, ``lzma_``, ``ZSTD_``, ``WebP``, ``Lerc``,
    ``jbg_``, ``opj_``, ``Jxl``).
  - ``main()`` is the only exception.  Names which stay ``static`` are
    not renamed, except one which starts ``TIFF``, such as the readers in
    ``tools/tiffinfo/``.
  - A tool which prints ``__func__`` in messages, as ``tiffcrop`` does,
    would print the new names.  Its output must not change: in each
    renamed function write the old name as a string literal in place of
    ``__func__``.

  To check, list the external symbols of the tool's static library and
  confirm that each has the tool's prefix (macOS shows each name with a
  further leading underscore)::

      nm -g --defined-only <build>/tools/<tool>/libtool_<tool>.a

  In an Autotools build the library is
  ``tools/<tool>/.libs/libtool_<tool>.a``.
- As a rule, a file-scope variable stays in one of the files which use it,
  the one whose job it serves, and one which other files use is declared
  ``extern`` in the private header.  Variables which ``main()`` sets, or which
  several modules use, may instead be grouped in ``options.c``: ``tiffcp``,
  ``tiffinfo``, ``tiffdump`` and ``tiffcmp`` do this.  ``tiffcp`` groups most
  of its option variables there, and keeps the others with their users.
  ``tiffinfo`` keeps its exit status there too, but its memory limits and
  saved error handler in ``error.c``; the cumulative limit is there beside the
  other one, although only ``main()`` uses it.  ``tiffdump`` has there every
  variable which another file uses, including those which only one module and
  ``main()`` use; its header buffer stays ``static`` in ``dump.c``.
  ``tiffcmp`` has there its option variables and the whole geometry of the
  first file's image, though ``compare.c`` alone uses part of it.  The two
  results of its comparison are not grouped with them: the failure flag stays
  in ``compare.c`` and the difference flag in ``diff.c``, though
  ``compare.c`` and ``tags.c`` set the latter too.  ``tiffset`` and
  ``tiffsplit`` keep each variable with a user of it.  ``tiff2bw`` has its
  compression variables in ``options.c`` and its channel weights, which
  ``main()`` sets, in ``convert.c``; ``pal2rgb`` has its compression
  variables in ``options.c``.  ``tiff2rgba`` keeps all seven of its option
  variables in ``options.c``, including ``rowsperstrip``, which ``main()``
  and two modules use.  ``tiffdither`` keeps its compression variables in
  ``options.c``, and the image size and the threshold, which ``main()`` sets,
  in ``dither.c``.  ``rgb2ycbcr`` keeps its option variables in
  ``options.c`` and its luma tables with ``luma.c``, which alone uses them.
  ``thumbnail`` keeps its option variables in ``options.c``, the pixels of the
  thumbnail in ``generate.c`` and the scaling tables and the photometric in
  ``scale.c``.  ``tiffmedian`` keeps its option variables in ``options.c``,
  the histogram and the box lists in ``boxes.c`` and the colour map and the
  colour cells in ``colormap.c``.  As a documented exception, as for
  ``tiffcp``, its ``options.c`` also holds the state which is not an option:
  the two file handles and the depth, samples per pixel, width and length of
  the input, which ``main()`` sets.  The other modules read the samples per
  pixel, width and length; only ``main()`` uses the handles and the depth.
  ``ppm2tiff`` and ``raw2tiff`` keep their option variables in
  ``options.c``.  The three ``t2p_jpeg_*_marker`` arrays of ``tiff2pdf`` are
  in ``jpeg.c``, which does not use them: ``image.c`` writes them and
  ``read.c`` counts the size of one.  ``fax2tiff`` keeps its option variables
  in ``options.c``, and in ``copy.c`` the row buffers, the counts of bad rows
  and the input handle, though only ``main()`` uses the handle.  ``fax2ps``
  keeps its option variables in ``options.c``, the row counter in ``runs.c``
  and the page count, the mark of the header and the exit status in
  ``page.c``.  ``tiff2ps`` keeps in ``options.c`` only the option variables
  which several modules use; the twelve which ``main()`` and one module use
  are in that module (``convert.c``, ``dsc.c``, ``layout.c``, ``level2.c``),
  as its size makes the grouping by subject the more useful one.
  ``tiffcrop`` likewise keeps in ``options.c`` the option variables which
  several modules use, or which ``main()`` and ``options.c`` use; those which
  only ``main()`` and ``write.c`` name, with the number of the next output
  page, are in ``write.c``.  As a documented exception, the size of the read
  buffer, which is not an option, is in ``read.c``, which sets it, and
  ``regions.c`` reads it.
- Every module keeps ``libport.h``, ``tif_config.h`` and, where the unsplit
  file had it, ``tiffiop.h``, in their original order.  The split commit
  drops from a new file only a standard header which that file does not use.
- The split removes ``static`` only for what another module needs.  Where it
  must be removed only so that a test can call a function, do that in the
  commit which adds the test: give the function the tool's prefix and a
  declaration in the header, change nothing in its body, and list it in the
  merge request description.
- The module list follows how the tool's functions already group.  No
  common layout is imposed beyond ``main.c``, ``options.c`` and the private
  header.
- Everything except ``main.c`` builds into a static library which is
  never installed: ``tool_<tool>`` in CMake and the convenience library
  ``libtool_<tool>.la`` in Automake.  The program is ``main.c`` linked
  with that library.  Both build systems must be updated.
- The shared ``tiff_tools.c`` is built once for the split tools, in
  ``tools/``, as ``tool_common`` (``libtool_common.la``), which each
  tool's library links.

A split only moves code: function names, bodies and behaviour do not
change in the same commit.  Names which need the tool's prefix are changed
in a commit of their own, directly after the split, which changes names
only.  The split is checked as follows:

- ``git diff --color-moved=dimmed-zebra
  --color-moved-ws=allow-indentation-change`` shows nothing but moved lines,
  apart from removed ``static`` keywords, includes, declarations, licence
  headers, build files and the lines laid out again because ``static`` was
  removed.
- The tool's suite of child-process tests passes before and after,
  unchanged.
- The tool's standard output, standard error, exit status and output
  files are identical before and after for the images in
  ``test/images``.

``git blame -C`` follows lines into the new files.

Splitting a tool
^^^^^^^^^^^^^^^^

Below, ``<tool>`` is the tool and ``<module>`` is the new file which will
receive most of its code (``copy`` for ``tiffsplit``).

#. Before changing anything, build the tool and record the reference
   output of the last check above: standard output, standard error, exit
   status and a checksum of every output file, over every image in
   ``test/images``, with the tool's main options and its argument errors.
   For ``tiffsplit`` each image was run plain, with a prefix and with
   ``-M 1``.
#. ``git mv tools/<tool>.c tools/<tool>/<module>.c``, then move the
   other functions from it into ``main.c``, ``options.c`` and the other
   modules, and the shared macros and declarations into ``<tool>.h``.
   Give each new file the licence header of the original.  Give the header
   an include guard, ``extern "C"`` and a comment for each declaration.
#. Remove ``static`` only from what the header declares.  This can leave
   the continuation lines of a definition misaligned, or lines which now
   fit on one line split, so that the formatting check fails.  Format those
   definitions again in the split commit, and only those.
#. Add ``tools/<tool>/CMakeLists.txt``, following
   ``tools/tiffsplit/CMakeLists.txt``:

   - add ``add_library(tool_<tool> STATIC ...)`` listing the module files
     and ``<tool>.h``, with its own directory as a ``PUBLIC`` include
     directory, and link it ``PUBLIC`` with ``tool_common``;
   - build the executable from ``main.c`` and, on Windows,
     ``../tif_tools_versioninfo.rc``, and link it with ``tool_<tool>``;
   - install the executable, and call ``tiff_install_pdb`` and
     ``tiff_target_compile_as_cxx`` (for both targets) here: C++
     compatibility mode is set on source files, which only the directory
     that creates a target can do;
   - carry over anything else set for the tool alone: extra libraries
     (``${CMath_LIBRARIES}`` for some tools; OpenGL and GLUT for
     ``tiffgt``), conditions such as ``OPENGL_SUPPORT``, and compile
     definitions or options.  What the module code needs is set on the
     library, as ``PUBLIC``.

#. In ``tools/CMakeLists.txt``, replace the tool's targets with
   ``add_subdirectory(<tool>)``, and remove the tool from every list of
   tools in that file.

#. Add ``tools/<tool>/Makefile.am``, following
   ``tools/tiffsplit/Makefile.am``:

   - list ``CMakeLists.txt`` in ``EXTRA_DIST``;
   - add the program to ``bin_PROGRAMS`` and ``libtool_<tool>.la`` to
     ``noinst_LTLIBRARIES``, inside the conditionals the program had in
     ``tools/Makefile.am``;
   - set ``libtool_<tool>_la_SOURCES`` to the module files and
     ``<tool>.h``, and ``libtool_<tool>_la_LIBADD`` to
     ``../libtool_common.la``;
   - set ``<tool>_SOURCES = main.c``, and put ``libtool_<tool>.la`` first
     in ``<tool>_LDADD``, keeping the other libraries and any per-tool
     flags.  Flags which the module code needs (``$(GLUT_CFLAGS)`` for
     ``tiffgt``) go on the library as well.

#. Remove the tool from ``tools/Makefile.am``, add its directory to
   ``SUBDIRS`` there, and add ``tools/<tool>/Makefile`` to
   ``AC_CONFIG_FILES`` in ``configure.ac``.
#. Tell the command-line suites where the executable now is: add the
   tool to ``tiff_split_tools`` in ``test/unit/CMakeLists.txt`` and to
   ``split_tool_dirs`` in ``test/unit/Makefile.am``, and to the list in
   ``ToolRunnerSplitToolDir.EverySplitToolIsListedAndBuilt``
   (``test_tool_runner.cpp``), which checks that the build lists these
   tools and no others, and that each program is where the suites look
   for it.  CMake takes
   ``TIFFTEST_TOOLS_DIR``, where a tool which has not been split is looked
   for, from the ``tiffgt`` target; without OpenGL there is no such tool
   with tests.  Change the tool's ``.gitignore`` entry to
   ``tools/<tool>/<tool>``.
#. Update whatever names the old file: the ``tool:<tool>`` row in
   ``doc/sphinx/project/labels.rst``, and comments, including those in the
   tests (in a later commit, as the tests must pass unchanged in the split
   commit).
#. Run these checks:

   - ``git diff --color-moved=dimmed-zebra
     --color-moved-ws=allow-indentation-change`` shows a move only, apart
     from the changes listed above (a rejoined line still shows as
     changed);
   - the output is identical to the reference output;
   - no external symbol of ``tool_<tool>`` is also defined by libtiff:
     compare the output of ``nm`` for the two static libraries (build
     libtiff with ``-DBUILD_SHARED_LIBS=OFF``), as a function which loses
     ``static`` could otherwise clash with one in the library;
   - CMake builds in Debug and Release, with the warning options that CI
     uses, and the tests pass;
   - CMake builds with ``-DCMAKE_UNITY_BUILD=ON``, which compiles the
     library's sources as one file, so names which are ``static`` in two of
     them clash;
   - CMake builds with ``-Dunit-tests=OFF`` and with ``-Dtiff-tools=OFF``;
   - Autotools builds in the source tree and outside it;
   - clang-tidy reports nothing, in Debug and Release;
   - the whole test suite, not only the tool's, passes in a build with the
     sanitizer flags of CI's sanitizer job (``build/gitlab-ci``):
     ``-fsanitize=address,undefined,float-divide-by-zero
     -fno-sanitize-recover=all``, and for the C code also
     ``-fsanitize=unsigned-integer-overflow,unsigned-shift-base``.  Set
     ``log_path=<path>`` in ``ASAN_OPTIONS``, so that a report from a child
     process is seen even when its test passes;
   - the tool's own test programs and suites pass in three further builds
     of the library: ``-Dstrip-chopping=OFF``,
     ``-Ddefer-strile-load=ON``, and without ``mmap`` (give
     ``-DHAVE_MMAP=OFF`` when a fresh build tree is first configured, and
     check that ``HAVE_MMAP`` is not defined in ``tif_config.h``);
   - ``leaks --atExit`` (macOS) on the in-process program, and on the tool
     itself for one successful and one failing run;
   - death tests, if the tool's tests have any, are compiled only where
     ``GTEST_HAS_DEATH_TEST`` is defined;
   - the tool's tests follow the rules on vectors and on sanitizer skips
     under `Portability of test code`_.

#. In the next commit, directly after the move, give the tool's prefix to
   every external name which lacks it, as described under `Tool layout`_,
   and check the result with ``nm``.  Change names only.  Rename by reading
   each use, as a local variable or a parameter may have the same name, and
   update the comments, documentation and tests which give the old name.

In-process tool tests
~~~~~~~~~~~~~~~~~~~~~

A split tool also has tests which call the functions of its modules
directly, in ``test/unit/test_tool_<tool>_internals.cpp`` and, for a large
suite, further files named after it (see `Test files of a tool`_).  They
link the library ``tool_<tool>`` (``libtool_<tool>.la``) and include the
private header, ``<tool>.h``.  Unlike the command-line suites, each tool's
internals suite is a program of its own, ``unit_tool_<tool>_internals``,
which links only that tool's library.  To add one:

- in ``test/unit/CMakeLists.txt``, call
  ``tiff_tool_internals_test(<tool>)`` next to the existing calls, inside
  the ``tiff-tools`` block, with any further source files as further
  arguments;
- in ``test/unit/Makefile.am``, add ``unit_tool_<tool>_internals`` to
  ``check_PROGRAMS`` inside ``if TIFF_TOOLS``, with ``_SOURCES``,
  ``_CPPFLAGS`` and ``_LDADD`` lines like those of
  ``unit_tool_tiffsplit_internals``.  ``_SOURCES`` lists every source file
  and shared header.

The branches which report a failed write are reached with a write
procedure which fails.  A tool which writes through a ``TIFF`` handle has
its output opened with ``TIFFClientOpen()`` in a test fixture, on the
tool's own client procedures over a temporary file, and a test replaces
the write procedure with one which accepts a given number of bytes and
then fails.  Converting an input once for every number of bytes up to the
size of the output reaches each writer in turn, with no need for a full
disk; see ``Tiff2PdfFailure`` in
``test_tool_tiff2pdf_internals_failure.cpp``.  ``tiff2pdf`` replaces its
output handle after each image, so the writers after the first image are
also called directly.

``main()`` is not in the library, so it remains tested only by the
command-line suite.  A test which changes a file-scope variable of the
tool must restore it.

Size an in-process suite from the coverage of the command-line suite, not
from the forms of the input.  Its tests are the state-scan test; the
failures which the command line cannot cause, such as a refused allocation
or a failing write procedure or stream; one exact-value test for each pure
function; and tests for the lines which the coverage shows the command-line
suite does not reach.  Say in the merge request what was left out on
purpose.

A tool with many such variables lists them once, each with its start-up
value, and a fixture sets them all before and after every test; see
``TIFFCP_STATE`` in ``tiffcp_internals.h``.  Tests in
``test_tool_tiffcp_internals.cpp`` compare the list with the values at
start-up, with the ``extern`` declarations of ``tiffcp.h`` and with the
variables defined in the module files, which they read from the source
tree (and are skipped where it is absent, as on an iOS device).
Every C file of the
tool but ``main.c`` is read.  The last test is a simple reading of the
text: it sees every variable which a line declares, and a file-scope one
whose definition is split after its ``=``, but not one which spans lines
otherwise or is made by a macro, so a new variable is best declared on one
line.

Those tests are made by ``TOOLSTATE_TESTS()`` in ``tool_state_scan.h``,
which holds the reading too.  The other tools which have such a list are
checked in the same way:

- ``tiffinfo``: ``TIFFINFO_STATE`` in ``tiffinfo_internals.h``;
- ``tiffdump``: ``TIFFDUMP_STATE`` in ``tiffdump_internals.h``;
- ``tiffset``: ``TIFFSET_STATE`` in ``tiffset_internals.h``;
- ``tiffcmp``: ``TIFFCMP_STATE`` in ``tiffcmp_internals.h``;
- ``tiff2bw``: ``TIFF2BW_STATE`` in ``tiff2bw_internals.h``;
- ``pal2rgb``: ``PAL2RGB_STATE`` in ``pal2rgb_internals.h``;
- ``tiff2rgba``: ``TIFF2RGBA_STATE`` in ``tiff2rgba_internals.h``;
- ``tiffdither``: ``TIFFDITHER_STATE`` in ``tiffdither_internals.h``;
- ``rgb2ycbcr``: ``RGB2YCBCR_STATE`` in ``rgb2ycbcr_internals.h``.  Its
  state includes arrays, which ``TOOLSTATE_TESTS()`` compares and
  ``toolstate::restore()`` gives their values;
- ``thumbnail``: ``THUMBNAIL_STATE`` in ``thumbnail_internals.h``;
- ``tiffmedian``: ``TIFFMEDIAN_STATE`` in ``tiffmedian_internals.h``.  Its
  state includes a three-dimensional array, which is compared and restored as
  the other arrays are.
- ``ppm2tiff``: ``PPM2TIFF_STATE`` in ``ppm2tiff_internals.h``.
- ``raw2tiff``: ``RAW2TIFF_STATE`` in ``raw2tiff_internals.h``.
- ``fax2tiff``: ``FAX2TIFF_STATE`` in ``fax2tiff_internals.h``.
- ``fax2ps``: ``FAX2PS_STATE`` in ``fax2ps_internals.h``.
- ``tiff2ps``: ``TIFF2PS_STATE`` in ``tiff2ps_internals.h``.  Some of its
  variables are ``static`` in their module, so a fixture cannot reset them;
  that header says how the tests are independent of them.
- ``tiffcrop``: ``TIFFCROP_STATE`` in ``tiffcrop_internals.h``.  The statics
  of functions cannot be reset; that header names them.

An allocation which cannot be made to fail by its size can be refused with
``tool_allocation_refusal.h`` and ``.cpp``, whose weak definitions of
``_TIFFmalloc()``, ``_TIFFrealloc()`` and ``_TIFFCheckMalloc()`` a test tells
which request to fail.  With a static libtiff they are not used, so a test
first counts the requests of a call which works, with
``toolalloc::requestsIn()``, and skips with ``SKIP_UNLESS_REFUSABLE()`` when
they are not those it expects.

With GCC and Clang, other than on Windows, these tests can therefore run only
where the test programs link a shared libtiff, as in the default CMake and
Autotools builds and with ``--disable-static``.  Where only a static
libtiff is built, with ``-DBUILD_SHARED_LIBS=OFF`` or ``--disable-shared``,
they are skipped with "the allocation cannot be interposed here", which is
expected there.

A function which takes a ``FILE *`` or a file descriptor, as the readers of a
tool whose input is not a TIFF do, is given a scratch file opened as the tool
opens it: with the same function and mode or flags, on Windows ``_open()`` and
``O_BINARY`` where the tool reads in binary mode.  The test fixture closes the
file and removes it.  The in-process tests run no tool, so they name such a
file with ``toolscratch::ScratchFile`` of ``tool_scratch_file.h``, as
``ScratchNames`` is in a header which needs the location of the tools, and
open a descriptor of it with ``toolscratch::Descriptor`` of the same header.

A function which keeps state in function-local statics, or which calls
``exit()``, is tested with a GoogleTest `death test
<https://google.github.io/googletest/advanced.html#death-tests>`_.  Each
scenario is a function which checks the results itself and always ends
with ``exit()``, with a distinct status when a check fails, and the test
runs it with ``EXPECT_EXIT``; see the ``tiffsplit_newfilename()`` tests in
``test_tool_tiffsplit_internals.cpp``.  A scenario which expects the code
under test to exit must also prove that it reached the intended call, since
an earlier exit can give the same status and message: write a marker to
standard error just before that call, and require the marker followed by the
message in the ``EXPECT_EXIT`` pattern.  The scenario runs in a child
process, so it starts with the state of the parent, provided no test
calls the function outside a death test.  Put these tests in a suite
whose name ends in ``DeathTest``, which GoogleTest runs first.  On Windows
the child runs the program again instead of forking, so a scenario must
set up all the state it needs.  The scenario must call ``exit()`` rather
than return, because GoogleTest ends a child which returns without
running the exit handlers, and its coverage data is then lost.

Put death tests, and the functions which only they use, inside
``#ifdef GTEST_HAS_DEATH_TEST``: some platforms, such as iOS, have no death
tests, and the functions would then be unused.

A sanitizer report or a crash which only an in-process test can produce,
from a state which ``main()`` cannot set up, is not a defect of the tool: do
not keep a test which produces it, or report it as a finding.

On macOS, ``leaks --atExit`` stops responding when the program forks, so
exclude the death tests from a leak check with
``--gtest_filter=-*DeathTest.*``.

Command-line tool tests
~~~~~~~~~~~~~~~~~~~~~~~

Each supported tool has a suite (``test_tool_<name>.cpp``, which may be
split into several files: see `Test files of a tool`_) which runs the
tool as a child process through
``test/unit/tool_runner.h`` and checks its output, diagnostics and exit
status.  ``runTool()`` runs a tool with the given arguments and returns a
``ToolResult`` holding the exit code and the captured standard output and
standard error (text mode folds CRLF, ``runToolRaw()`` keeps the bytes);
``toolPath()`` composes the executable path from the directory which
``toolDir()`` returns: the one which the ``TIFFTEST_SPLIT_TOOL_DIRS``
compile definition gives for a tool which has a directory of its own
(``<tool>=<directory>`` entries separated by ``|``), and
``TIFFTEST_TOOLS_DIR`` for the others.  Both build systems set these
definitions.
The standard input of a tool is otherwise the null device;
``runToolWithStdin()`` runs a tool with a named file as its standard input,
for a tool which reads it, as ``ppm2tiff`` does when given one file name.
``runToolWithStdinRaw()`` is its raw form: like ``runToolRaw()``, it keeps
the bytes which the tool writes to its standard output.  A file which
cannot be opened gives the result of a tool which could not be started.
``runToolWithFileSizeLimit()`` runs a tool which cannot write more than a
given number of bytes to any file, its captured standard output included,
so that its writes fail as they do when the disk is full.  Standard error
is captured through a pipe, which the limit does not cover, so a
diagnostic arrives whole and can be asserted however small the limit is.
``canLimitFileSize()`` is false where there is no such limit.

A size-limited run does not contribute to the coverage figures.  The limit
also applies to the counter files which an instrumented tool writes as it
exits, its own and those of the library.  A counter file which is cut short
is not repaired by a later run: each later process reports that it cannot
merge into the file, on its standard error too, and records nothing there.
The runner therefore sets ``GCOV_PREFIX``, and ``LLVM_PROFILE_FILE`` for
Clang's source-based coverage, for such a run to a directory under the
system's temporary directory which is created new for each run, and
removes that directory afterwards.  It also sets ``GCOV_ERROR_FILE`` to
``/dev/null``, so that GCC's coverage runtime does not report a counter
file which the limit stops on the tool's standard error.  The handling of
a failed write therefore counts towards the coverage only where a test
reaches it in-process, for example with a write procedure which fails.
What only a size-limited run of the tool reaches, such as that handling in
its ``main()``, is not counted.

The tool suites require the tools to be built (CMake
``tiff-tools``, Automake ``TIFF_TOOLS``).  They link only the public
library, so they are all built into one program, ``unit_tools``, rather
than one program per tool: add a new suite's source file to
``unit_tools_SOURCES`` in ``test/unit/Makefile.am`` and its tool name to
``tiff_tool_suites`` in ``test/unit/CMakeLists.txt``.  CMake registers
each suite as its own test, ``unit_tool_<name>``, which runs
``unit_tools`` with a ``--gtest_filter`` of the suite names defined (by
``TEST``, ``TEST_F`` and ``TEST_P``) in its source files, so the suites
still run in parallel; ``unit_tool_other`` runs any test that no filter
matched.  Give a suite's tests suite names that are unique to that file.
The ``unit_tool_addtiffo`` and ``unit_tool_iptcutil`` suites drive the
contrib ``addtiffo`` and ``iptcutil`` tools instead, which are built in
other directories, so each remains a program of its own and requires
contrib to be built (CMake ``tiff-contrib``, Automake ``TIFF_CONTRIB``).

``test/unit/tiff_image_compare.h`` supports these suites with the image
corpus and output checks: ``imagePath()`` and ``refPath()`` locate the
distributed test images and reference files (through
``TIFFTEST_IMAGES_DIR`` and ``TIFFTEST_REFS_DIR``), ``decodeRGBA()``
decodes an output file, ``structurallySound()`` checks that every
directory of a file decodes, ``imagesIdentical()`` and ``imagesClose()``
compare decoded images exactly or within a pinned tolerance, and
``directoryCount()`` counts directories.  Output files follow the
``<suite>_<test>_...`` naming convention so that parallel test runs do
not collide, and are removed when each test ends.

``test/unit/tool_postscript.h`` (namespace ``pstool``) reads the PostScript
which ``fax2ps`` and ``tiff2ps`` write: the DSC comments as name and value,
the pages between the ``%%Page:`` comments, the numbers of a line and the
numbers before an operator such as ``translate``, ``scale`` or ``rotate``,
the bytes of a hexadecimal or ASCII85 data run, and the text with the
``%%CreationDate`` blanked.  It takes LF, CR LF and CR line ends, and its
decoders follow the PostScript definition of the filters, not the tools'
encoders.  Read the output through it; do not compare a whole output with a
stored file.  Its own tests (``test_tool_postscript.cpp``, run as
``unit_tool_postscript``) use PostScript written out in the test.

Register each output file with ``ScratchFiles`` (``test/unit/tool_cli.h``),
which removes any file left under the name by an earlier run, so that a
check that the output was not created cannot pass on a stale file, and
removes every registered file however the test ends.
``ScratchNames`` gives the files of one test names which carry its suite
and test name, so that no two tests share one.  The same header has
``ranExactly()``, which compares the exit status and the whole of both
streams of a run, and ``readFile()`` and ``writeBytes()``.

Naming a tool's input as its output is an invalid invocation, which each
tool treats in its own way, and differently with and without ``mmap``.  Test
it once, as ``<Suite>Args.InputNamedAsOutput``, on a small image, and assert
only what is the same in both builds: whether the file still exists, and
whether it still opens as the input image.  A tool which opens its input
before its output truncates a file which libtiff has mapped, which Windows
does not allow, so leave the test out there (``#ifndef _WIN32``).
``rgb2ycbcr`` and ``tiff2rgba`` open their output first.  The test of
``rgb2ycbcr`` has no guard; that of ``tiff2rgba`` is guarded, and whether the
guard is needed has not been tested either way.  Record the exit status of
each build in the merge request description.  Add a ``DISABLED_`` variant
with a large input only where a crash has been reproduced, with its command
line.

For a tool whose input is not a TIFF, and which does not map it
(``ppm2tiff``, ``raw2tiff`` and ``fax2tiff``), write a single command-line
test, ``<Suite>Args.InputNamedAsOutput``, on a small input, which asserts
whether the file still exists and whether its bytes are those of the input,
and record the exit status in the merge request description.  Add no
``_WIN32`` guard unless the merge request shows, from the source of the
tool, that the file is open twice when it is truncated or removed.

A crash or a sanitizer report which the command line can reach is kept as a
``DISABLED_`` test with a reproducer and reported; a change which adds tests
or splits a tool does not fix the tool.  Keep one ``DISABLED_`` test for each
distinct place in the tool (the file and line of the report), with a bounded
command line and the sanitizer's message, and list further inputs which reach
the same place in the report only.  Describe what the run shows: a test run
alone does not show that a defect is a security issue.

One report is the exception: an unsigned wrap which C defines, which gives the
same result on every platform, and whose wrapped value does not reach an
index, an allocation, a signed conversion or a floating-point conversion.
Where that is the only sanitizer finding of a command line, pin its behaviour
in an enabled test which starts with
``SKIP_WHERE_AN_UNSIGNED_WRAP_MAY_BE_REPORTED()`` (``tool_sanitizers.h``), so
that every build but the sanitizer one checks it, and keep one ``DISABLED_``
reproducer for each place as above.  The macro skips under AddressSanitizer,
which stands for CI's unsigned checks: ``linux-sanitizers`` is the only job
which has them, and it has both.  Show from the source why the wrap is of this
kind, and run the pins in a plain build and on a second architecture (an
x86-64 build under Rosetta on an arm64 Mac, say).  Every other sanitizer
finding, a wrap whose value is used before it wraps back among them, is kept
only as a ``DISABLED_`` test, and no enabled test reaches it, skipped or not.

A pin takes the image data it expects from references which no tool has
computed, such as those of ``tool_samples.h``.  There is one exception: where
a tool garbles its output so that no definition gives what it writes, a test
may hold the bytes observed from the tool, as that the output differs from the
correct one would not show a change.  Then each such literal is labelled in a
comment as output observed from the tool, the test also asserts that it differs
from the reference for that input, and the command line which makes it has no
sanitizer report under CI's flags and writes the same bytes on a second
architecture.
A command line which fails either condition is kept only as a ``DISABLED_``
test, which asserts the correct output.

A command line whose output or running time is not bounded by a figure which
the test states is never run, by a test, by a reproducer or by a comparison
of reference output: one pair of options can make a tool write gigabytes.
Reproduce behaviour which can run away only in a bounded form, and say that
the form is bounded.

``tool_codecs.h``, which ``tool_cli.h`` includes, has
``SKIP_WITHOUT_CODEC()`` for a test which needs a codec, for command-line and
in-process tests alike, ``tool_bits.h`` has ``reverseEachByte()``,
``tiff_test_support.h`` has ``hostIsBigEndian()``, and
``tool_sanitizers.h`` has
``SKIP_UNLESS_ALLOCATION_CAN_FAIL()`` for a test of an allocation which must
fail.  The hand-built input images are in ``tool_inputs.h``, and
``tool_memory_input.h`` holds one in memory for an in-process test.
``tool_samples.h`` holds an image as one integer to a sample of 1 to 32
bits, writes and reads it as a TIFF, and crops, rotates, mirrors, inverts and
composes it, so that the output of a tool can be compared with values which
no tool has computed; its ``decodedChunks()`` gives 16-, 24- and 32-bit
samples in the byte order of the host, as the library decodes them.

A tool test which needs hundreds of MiB of memory is not run by default: it
starts with ``SKIP_UNLESS_LARGE_MEMORY_TESTS()`` (``tool_sanitizers.h``), and
runs only when the environment variable ``TIFFTEST_LARGE_MEMORY`` is set to
something other than nothing or ``0``.  Neither the default test run nor CI
sets it.  At present these are tests of the limits of ``tiffcrop`` on images
with rows of up to 2^32 bits (``test_tool_tiffcrop_large.cpp``): with the
variable set they take some 10 s in a Debug build and up to about 3 GB of
memory.  Run them by themselves, not under ``ctest -j``, for example::

    TIFFTEST_LARGE_MEMORY=1 build/test/unit/unit_tools \
        --gtest_filter='*cropLarge*:*cropLong*:*Straddling*:*cropMany*'

Those which hold more than 1 GiB are also skipped in a sanitizer build.

``make distcheck`` fails if a test leaves files in the build tree.  It also
builds from a read-only copy of the source tree, so a copy of a distributed
test image (for example, made with ``std::filesystem::copy_file()``) is
read-only too: a test that lets a tool modify the copy must first add write
permission to it, as ``test_tool_tiffset.cpp`` does.

Test files of a tool
^^^^^^^^^^^^^^^^^^^^

A tool's tests may be several source files.  Split a test file by the
module or feature it tests before it passes about 1,500 lines.

- The files of a command-line suite are ``test_tool_<name>.cpp`` and
  ``test_tool_<name>_<group>.cpp``.  In
  ``test/unit/CMakeLists.txt``, list the further files in
  ``tiff_tool_more_sources_<name>``; CMake adds them to ``unit_tools``
  and their suites to the filter of ``unit_tool_<name>``.  In
  ``test/unit/Makefile.am``, list them, and any shared header, in
  ``unit_tools_SOURCES``.
- The files of an in-process suite are
  ``test_tool_<name>_internals.cpp`` and
  ``test_tool_<name>_internals_<group>.cpp`` (see
  `In-process tool tests`_), so ``internals`` is not a group of a
  command-line suite.
- What the files share goes in a header, as in ``tool_tiff2pdf.h`` and
  ``tiff2pdf_internals.h``, in a namespace of its own, with every function
  and variable ``inline``.  Helpers of one file stay in its anonymous
  namespace, as ``unit_tools`` holds the suites of every tool.
- Keep all the tests of one suite in one file.

Portability of test code
~~~~~~~~~~~~~~~~~~~~~~~~

The tests are compiled with the same warning options as the library,
with warnings treated as errors, by several compilers, in both the Debug
and the Release configuration, and are checked with clang-tidy (see
``AGENTS.md`` for the differences between them which most often fail
CI).  In particular:

- Build the tests in both configurations before submitting them.  At
  ``-O3``, GCC reports false ``-Wstringop-overflow`` and ``-Warray-bounds``
  warnings inside libstdc++ when a ``std::vector`` is grown with
  ``resize()`` or ``insert()``; create the vector at its final size and
  copy into it instead.  To find the places in new test files, including
  those which grow a vector an element at a time, run::

      grep -n '\.resize(\|\.insert(\|push_back(\|emplace_back(' <files>

  Remove every hit which grows a vector of bytes or of another arithmetic
  type, and give the element type of each hit which stays in the merge
  request description.
- A test which is skipped under AddressSanitizer, because it asks for an
  impossible allocation or because the allocator is replaced, is skipped
  under MemorySanitizer and ThreadSanitizer in the same way.  GCC names a
  sanitizer with a macro such as ``__SANITIZE_ADDRESS__`` and Clang with
  ``__has_feature()``; see ``TIFFTEST_SANITIZER_ALLOCATOR`` in
  ``tool_sanitizers.h``.  Say in the merge request which tests
  are skipped under a sanitizer, and why.
- Check new test files with clang-tidy as well as the library sources;
  the CI job checks ``test/unit/`` with the same configuration.
- A test whose outcome depends on the host probes the actual condition
  before it asserts, with the shared helpers, and does not guess it from the
  platform.  Cygwin is not ``_WIN32``.  In particular:

  - after ``chmod()`` has taken the read permission from a file, ask
    ``tifftest::canBeRead()`` (``tool_cli.h``), as the superuser can read it
    all the same;
  - for an input which opens and cannot be read, use
    ``tifftest::UnreadableDirectory`` (``tool_unreadable_input.h``), which
    makes the directory and says why the test must skip (some file systems,
    and Cygwin, give a directory the size 0);
  - for a file of a size which a file system may not take, probe with a
    sparse file first, as ``test_tool_raw2tiff_refused.cpp`` does;
  - guard a test which makes a tool allocate more than 1 GiB for a 32-bit
    ``tmsize_t``, for the sanitizers (``tool_sanitizers.h``) and for
    Windows;
  - the standard input and output of a child are binary only where the tool
    makes them so: a test which pipes bytes which a text-mode stream alters
    (``0x0A``, ``0x0D``, ``0x1A``) says how it is safe on Windows, or is
    guarded, with the reason.
- Do not compare byte for byte a number which a tool prints with a
  floating-point format, unless every value in the text is exactly
  representable and printed with a format whose output C fixes (no
  exponent, whose number of digits differs between C libraries).  Otherwise
  parse the numbers, for PostScript with ``tool_postscript.h``, and compare
  them with a stated tolerance.  CI has x87 (i386), MSVC and several C
  libraries.
- No identifier in test code is the name of a ``windows.h`` macro, such as
  ``near``, ``far``, ``small``, ``interface``, ``IN``, ``OUT``, ``ERROR``,
  ``DELETE``, ``CONST`` or ``VOID``, or ``min`` or ``max`` without
  ``NOMINMAX``.
- An enabled test does not depend on the conversion of an out-of-range
  floating-point value to an integer, which is undefined (arm64 saturates,
  x86-64 gives ``INT_MIN``).
- A comment in a tracked file does not cite a file or a numbered row which is
  not in the tree.
- Where a tool converts a floating-point value to an integer, as from inches
  or centimetres to pixels, a test uses inputs which give the same integer
  whether the arithmetic is done in ``float``, in ``double`` or in the x87
  extended precision; where a value lands within 1e-6 of an integer or of a
  half, a comment shows the working.  Run such tests also against a build
  with ``-fsanitize=float-cast-overflow,float-divide-by-zero`` and, where the
  host can run one (macOS on arm64, under Rosetta), against an x86-64 build of
  the tool, and give the commands in the merge request description.
- Compile new and changed test sources, and the library of a split tool, with
  every GCC which is installed, in Release at ``-O3`` and at ``-O2`` with
  CI's warning flags, as the versions report different warnings.  Objects are
  enough where the test programs cannot be linked, as with a GoogleTest built
  by another compiler.  GCC 14 reports a false ``-Wstringop-overflow``, which
  GCC 16 does not, where a vector's size comes from a count known only at run
  time: fill a local vector in a loop bounded by the count, and then assign
  it.
- Expected values computed by a script or by hand must be rounded exactly
  as the library rounds them.  For example, converting an integer
  quotient to ``float`` through ``double`` rounds twice, and can differ in
  the last bit from the library's single rounding.

Valgrind
~~~~~~~~

In an Autotools build, ``make memcheck`` (in ``test/``) runs the suites
under valgrind via ``LOG_COMPILER``, with ``--trace-children=yes`` so the
tool child processes are checked too.

Test fixtures
~~~~~~~~~~~~~

``test/unit/tiff_test_support.h`` provides the shared fixtures, in the
``tifftest`` namespace.  They use only the public API, and so are
available to both black-box and white-box tests:

``MemoryTiff``
    Creates and opens a TIFF file held entirely in memory, so that tests
    need no files on disk and can construct malformed files easily.
    Deterministic I/O fault injection (``failReadsAfter()``,
    ``failWritesAfter()``, ``failSeeksAfter()``, cleared with
    ``resetFaults()``) lets the next *n* calls of a client procedure
    succeed and fails every later one, so a test can fail a specific
    internal read, write or seek; ``readCalls()``, ``writeCalls()`` and
    ``seekCalls()`` observe the traffic.  ``enableMap(true)`` provides a
    working memory-map procedure so that ``"rM"`` opens exercise the
    memory-mapped read paths, observed with ``mapCalls()`` and
    ``unmapCalls()``.

``RawTiff`` (``raw_tiff.h``)
    Hand-assembles a TIFF file byte by byte — header, data blocks and
    IFDs, in either byte order, ClassicTIFF or BigTIFF — for reader
    tests whose input the library's writer would refuse to produce:
    unusual-but-valid layouts, unsorted or unlinked IFDs, directory
    loops (``setNextIfd()``, ``setFirstIfd()``) and arbitrarily
    inconsistent entries (``entryRaw()``).  Assign ``bytes()`` to
    ``MemoryTiff::data()`` and open through the public API.

``ErrorCapture``
    Provides open options (``options()``) which install error and warning
    handlers on the handle being opened, and records the messages, so that
    tests can assert on diagnostics without printing them.

``GlobalDiagnostics``
    Records the messages sent to the global error and warning handlers,
    for calls that have no TIFF handle (such as the codec registry
    functions) or whose handle carries no per-handle handlers, and
    restores the previous handlers on destruction.

``isDiag()``
    Checks that a recorded message was reported by the given module and
    contains each of the given phrases.  Assert diagnostics with
    discriminating phrases, not full-message equality: the full wording
    of a diagnostic is not part of the API.


Coverage analysis
-----------------

Code coverage is measured with ``gcov`` instrumentation and reported with
`gcovr <https://gcovr.com/>`_, which must be installed.  Coverage is
most meaningful with a Debug build.

CMake
~~~~~

::

    cmake -S . -B cmake-build -DCMAKE_BUILD_TYPE=Debug \
        -Dunit-tests=ON -Dcoverage=ON
    cmake --build cmake-build
    ctest --test-dir cmake-build -L unit
    cmake --build cmake-build --target coverage

``-Dcoverage=ON`` adds the ``--coverage`` compiler and linker flags, and
provides a ``coverage`` target which runs ``gcovr`` (version 8.4 or
later).  The report covers the sources in ``libtiff/``, ``tools/``,
``port/``, ``contrib/addtiffo/`` and ``contrib/iptcutil/``.  The HTML report
(``index.html``), a Cobertura XML report (``cobertura.xml``), a JSON
summary (``summary.json``) and a text summary (``summary.txt``) are written
to the ``coverage/`` directory in the build directory.  The target prints
the line coverage of each top-level directory, using
``build/coverage-summary.py``, followed by the text summary.  The text
output shows line coverage only.

After a source file has been split or removed, delete its old ``.gcno`` and
``.gcda`` files from the build directory, or use a fresh one, as ``gcovr``
fails on them.

Autotools
~~~~~~~~~

Configure with ``--enable-coverage``, which adds the instrumentation flags,
then build and run the tests::

    ./configure --enable-unit-tests --enable-coverage
    make
    make check

``gcovr`` is then run manually from the build directory.  The following is
the canonical invocation, where ``/path/to/source`` is the absolute path
of the source tree::

    gcovr --root /path/to/source \
        --filter '/path/to/source/libtiff/' \
        --filter '/path/to/source/tools/' \
        --filter '/path/to/source/port/' \
        --filter '/path/to/source/contrib/addtiffo/' \
        --filter '/path/to/source/contrib/iptcutil/' \
        --merge-lines \
        --merge-mode-functions merge-use-line-min \
        . \
        --html-details coverage/index.html \
        --cobertura coverage/cobertura.xml \
        --txt

``--merge-lines`` (gcovr 8.4 or later) is needed because some unit tests
include a source file to reach its static functions.  That file is then
compiled twice, and without this option its lines are counted twice,
once for each copy.

Each ``--filter`` argument must be an absolute path.  It is a regular
expression, which ``gcovr`` matches against file names with all symbolic
links resolved: in the filters, but not in ``--root``, give the resolved
path of the source tree (as ``pwd -P`` prints it there), and escape any
character in it which is special in a regular expression, such as ``+``.
The CMake target does both.  The ``.`` is the directory searched for
coverage data; it must precede ``--txt``, which would otherwise take it
as its output file.  Create the ``coverage``
directory first.  With GCC, also pass
``--gcov-ignore-parse-errors=negative_hits.warn_once_per_file``, so that a
negative counter, which ``gcov`` can report because of a bug in GCC, is a
warning rather than an error.  With Apple Clang, also pass
``--gcov-executable "xcrun llvm-cov gcov"``; with other Clang builds, pass
``--gcov-executable "llvm-cov gcov"``.  To print the per-directory figures,
also pass ``--json-summary coverage/summary.json`` and then run
``/path/to/source/build/coverage-summary.py coverage/summary.json``.

Continuous integration
~~~~~~~~~~~~~~~~~~~~~~

The ``coverage`` job in the GitLab CI pipeline (which runs only in the main
repository) builds with coverage enabled, runs the whole test suite
(``ctest`` without ``-L unit``), and publishes the Cobertura report.
GitLab uses this to annotate the lines of merge request diffs as covered
or uncovered, so a merge request's new code can be checked for test
coverage directly in the diff view.  The CMake recipe above runs only the
unit tests (``-L unit``), which leaves out the corpus system test, so its
figures for ``libtiff/`` can be a little lower than those of the CI job.

What the ``tiffcrop`` figure leaves out
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The coverage of ``tools/tiffcrop/`` does not include the following.  The
list is not of every line which the tests miss.

- The overflow checks of the offsets in ``readContigTilesIntoBuffer()``
  (``read.c``): the row, column and buffer offsets, and the offset and size
  of a row copied from a tile.  No test reaches them.
- The check before that loop that the bytes of a row of the image fit in
  32 bits.  A call reaches it only with a ``tmsize_t`` of 64 bits and a
  read buffer of 4 GiB or more, which no test allocates.
- The reproducers of faults of the tool, which are ``DISABLED_`` until the
  tool is fixed (see `Command-line tool tests`_): 57 tests, of which 41 run
  ``tiffcrop`` as a child process and 16 call its functions.  Most are of a
  place at which CI's sanitizer build stops the tool, and some places have
  both a command-line and an in-process test.
- The 24 tests in ``test_tool_tiffcrop_large.cpp`` which need the
  environment variable ``TIFFTEST_LARGE_MEMORY``.  CI's ``coverage`` job
  does not set it.  `Command-line tool tests`_ gives the memory which they
  need and how to run them; set the variable for that run of a coverage
  build to add their lines to the figure.  They are skipped on Windows and
  where ``tmsize_t`` has fewer than 64 bits.


Testing policy for contributions
--------------------------------

Unit tests are part of how changes to the library are reviewed, and the
following is expected of merge requests, from human and AI-assisted
contributors alike.  It applies to the code a merge request adds or
changes, and does not require existing, untouched code to be retrofitted
with tests.

- A merge request which adds or changes library functions must, where
  practical, create or update unit tests covering those functions.
- The tests should exercise both the core functionality and the edge
  cases of each function: boundary values, error paths and the
  diagnostics they report (using ``ErrorCapture``), overflow conditions,
  and both byte orders where byte order is relevant.
- Test public behaviour with black-box tests (see
  `Black-box public API tests`_), in the suite which owns the area of the
  API.  Use the white-box mechanisms only for internals which cannot be
  reached through the public API: test through the internal headers where
  the function is reachable that way, use direct inclusion for narrowly
  scoped static helpers, and promote a static function when it meets the
  criteria under `Promoting static functions`_.
- A merge request which exports a new symbol must add a signature pin for
  it (see `API signature pins`_) as well as behavioural tests.  A change
  to the signature of an exported function must update its pin, and is an
  ABI change.
- Add new tests to both the CMake and Autotools builds.
- A merge request which edits a reStructuredText file also builds the HTML
  documentation (the ``doc-html`` target), where ``sphinx-build`` is
  installed, and gives no warning from the files which it changes.
- Reviewers should check the merge request's coverage report (see
  `Continuous integration`_) for the changed lines, and ask for further
  tests where those lines are not covered.

Where a function cannot reasonably be tested, for example because it
needs a resource unavailable to the test environment, say so in the merge
request description.
