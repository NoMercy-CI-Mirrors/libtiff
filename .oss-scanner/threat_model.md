# libtiff threat model

## What libtiff is and where untrusted input enters

libtiff is a C library for reading and writing TIFF (Tag Image File Format)
files, with a C++ stream interface (`libtiff/tif_stream.cxx`) and a set of
command-line tools in `tools/`. It is used by image viewers, converters,
GIS software, document and fax systems, and is routinely given files that
come from untrusted sources.

**Assume every byte of a TIFF file is attacker-controlled.** That covers
the header, the chain of image file directories (IFDs), every tag's type,
count and value or offset, SubIFDs, EXIF and GPS directories, custom
directories, and the strip and tile data, including the compressed
streams each codec decodes.

The main entry points for hostile input are:

- opening and reading directories: `TIFFOpen`, `TIFFOpenExt`,
  `TIFFClientOpen`, `TIFFFdOpen`, `TIFFReadDirectory`, `TIFFSetDirectory`,
  `TIFFSetSubDirectory`, `TIFFReadCustomDirectory`,
  `TIFFReadEXIFDirectory`, `TIFFReadGPSDirectory`, and `TIFFGetField` /
  `TIFFGetFieldDefaulted` on what was read;
- reading image data: `TIFFReadEncodedStrip`, `TIFFReadEncodedTile`,
  `TIFFReadRawStrip`, `TIFFReadRawTile`, `TIFFReadScanline`,
  `TIFFReadFromUserBuffer`, the chunky/strip helpers, and the codecs in
  `libtiff/tif_*.c` (CCITT fax, LZW, PackBits, Deflate/libdeflate,
  JPEG and old-style JPEG, JBIG, LZMA, ZSTD, WebP, LERC, PixarLog,
  LogLuv, NeXT, ThunderScan) and the predictors;
- the RGBA interface: `TIFFReadRGBAImage`, `TIFFReadRGBAImageOriented`,
  `TIFFReadRGBAStrip`, `TIFFReadRGBATile`, `TIFFRGBAImage*`
  (`libtiff/tif_getimage.c`);
- the C++ stream interface: `TIFFStreamOpen` on an `std::istream`;
- the tools in `tools/` run on a hostile input file: `tiffinfo`,
  `tiffdump`, `tiffcp`, `tiffcrop`, `tiff2pdf`, `tiff2ps`, `tiff2rgba`,
  `tiff2bw`, `tiffsplit`, `tiffmedian`, `tiffdither`, `tiffcmp`,
  `tiffset`, `thumbnail`, `pal2rgb`, `rgb2ycbcr`, `fax2tiff`, `fax2ps`,
  `ppm2tiff`, `raw2tiff`. All of them are built and supported.

**The write path** (`TIFFWriteEncodedStrip`, `TIFFWriteEncodedTile`,
`TIFFWriteScanline`, `TIFFWriteDirectory`, `TIFFSetField`, the codec
encoders, and the C++ stream interface on an `std::ostream`) takes its
input from the application. It is in scope: applications pass it data
and parameters derived from untrusted input, and converters such as
`tiffcp` pass it data read from a hostile file. A problem is not a
libtiff vulnerability when the caller broke a documented precondition of
the API, for example by passing a buffer smaller than the size it gives,
or by setting tags to values the documentation says are invalid without
checking the return value.

The application calling the API is trusted to use it as documented and
as real applications do. A problem reached only through API misuse, such
as an unusual or invalid sequence of calls, is a bug but not a
vulnerability, even if it corrupts memory: do not report it as a
security problem.

Command-line arguments to the tools are trusted: they come from the user
who runs the tool, not from the file.

## Components that matter most and least

In scope:

- `libtiff/`: the library, all codecs, directory reading and writing,
  the RGBA interface and the C++ stream interface;
- `tools/`: every program, when run on a hostile input file.

Out of scope:

- `archive/`: old tools and documentation, kept for reference only, not
  built;
- `contrib/`: unsupported contributed code, and the fuzz harnesses in
  `contrib/oss-fuzz`, which are test drivers, not part of libtiff. A bug
  in libtiff that a harness reaches is in scope; a bug in the harness
  itself is not;
- `port/`, where it only provides a fallback for a missing C library
  function;
- defects inside the external codec libraries (libjpeg, zlib,
  libdeflate, JBIG-KIT, liblzma, libzstd, libwebp, LERC), unless libtiff
  calls them incorrectly: for example, gives a buffer size that does not
  match the buffer, or trusts a length from the file when sizing what the
  library writes.

## How to exercise it

The image is built by `build/oss-scanner`, with three CMake trees in
`cmake-build-oss-scanner/` at the top of the source tree (`/src`):

- `cmake-build-oss-scanner/release`: RelWithDebInfo, as maintainers
  build it. The tools are in `cmake-build-oss-scanner/release/tools/`,
  except `tiff2rgba`, `tiffcp`, `tiffdither`, `tiff2pdf` and `tiffsplit`,
  each in `tools/<tool>/`.
- `cmake-build-oss-scanner/asan`: Debug, with AddressSanitizer and
  UndefinedBehaviorSanitizer (all reports fatal). Use the tools in
  `cmake-build-oss-scanner/asan/tools/` (`tiff2rgba`, `tiffcp`,
  `tiffdither`, `tiff2pdf` and `tiffsplit` are in `tools/<tool>/` there) to
  reproduce a problem on a crafted file, for example
  `cmake-build-oss-scanner/asan/tools/tiffinfo/tiffinfo -D -j -c -r -s -w file.tif`,
  `cmake-build-oss-scanner/asan/tools/tiffcp/tiffcp file.tif out.tif`, or
  `cmake-build-oss-scanner/asan/tools/tiff2rgba/tiff2rgba file.tif out.tif`.
  Unsigned wrap-around is not checked and leaks are not detected in this
  tree (see below).
- `cmake-build-oss-scanner/fuzz`: the OSS-Fuzz harnesses from
  `contrib/oss-fuzz`, built with libFuzzer, ASan and UBSan, in
  `cmake-build-oss-scanner/fuzz/fuzzers/`. A seed corpus from
  `test/images` is in `cmake-build-oss-scanner/fuzz/corpus/`, and the
  dictionary is `contrib/oss-fuzz/tiff.dict`. Each build replaces the
  seed corpus, so fuzz into a directory of your own, outside `/src`, and
  keep crash files out of `/src` too. For example:
  `mkdir -p /tmp/fuzz && cmake-build-oss-scanner/fuzz/fuzzers/tiff_read_rgba_fuzzer -dict=contrib/oss-fuzz/tiff.dict -detect_leaks=0 -artifact_prefix=/tmp/fuzz/ -max_total_time=600 /tmp/fuzz cmake-build-oss-scanner/fuzz/corpus`
  (libFuzzer adds new inputs to the first directory only).

After changing the sources, `sh build/oss-scanner build asan` (or
`release`, `fuzz`, or no tree name for all three) rebuilds only what
changed and relinks the fuzzers. `sh build/oss-scanner test asan` runs
that tree's test suite;
`ctest --test-dir cmake-build-oss-scanner/asan -R <name>` runs one test.
All tests are GoogleTest programs: library and codec tests in
`test/unit/test_*.cpp`, tool tests in `test/unit/test_tool_<tool>.cpp`
(or `test_tool_<tool>_<group>.cpp`; they run the tools as child
processes), and tests over the image corpus in `test/system/`. Malformed
inputs are assembled in the tests with `RawTiff`
(`test/unit/raw_tiff.h`).

The library limits how much memory a single allocation, and all
allocations together, may use while reading a file
(`TIFFOpenOptionsSetMaxSingleMemAlloc`,
`TIFFOpenOptionsSetMaxCumulatedMemAlloc`), and the tools that read whole
images have an option for the same purpose (`-m` or `-M`; `-k` in
`tiffcrop`; see each tool's usage). Check whether a resource problem still
happens with these limits set.

## How we rate severity

For a problem reached by reading a file through the library:

- **critical**: an out-of-bounds write where the file controls what is
  written or where;
- **high**: any other out-of-bounds write, use-after-free or double free;
- **medium**: an out-of-bounds read, or use of uninitialised memory that
  changes the output;
- **low**: a NULL pointer dereference, an assertion failure, an abort,
  unbounded CPU time, or memory growth not bounded by the limits above.

Rate a problem **one level lower** (low stays low) when it is reached
only:

- through a tool in `tools/`, and not through the same library call made
  the usual way by an application; or
- through the write path.

A problem that needs a non-default build option, or a codec that is
disabled by default, is rated the same, and the report should say which
option or codec it needs.

## Anything to leave alone

- Unsigned integer wrap-around that does not lead to an out-of-bounds
  access or to an allocation of the wrong size. (libtiff's own CI checks
  unsigned wrap-around on its test suite, but on its own it is not a
  vulnerability.)
- Memory leaks on error paths, unless they grow without bound when a
  program reads many files or many directories.
- Excessive memory or CPU use that the allocation limits above, or a
  tool's memory-limit option, already stop.
- Problems reached only through API misuse (see above).
- A tool trusting its own command-line arguments.
- Problems that only exist in `archive/` or `contrib/`.

## Disclosure

The project's security policy is in `SECURITY.md`; the scope and
severity ratings above follow it, and the two should be changed
together. libtiff is maintained by volunteers and does not follow fixed
disclosure timelines; a fix is disclosed when it is committed.
AI-assisted reports and patches are subject to
`doc/sphinx/project/ai-policy.rst`.
