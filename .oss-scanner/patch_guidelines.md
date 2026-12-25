# How we would like patches made

A maintainer reviews each patch, tests it, and commits it under their own
name, so make it easy to read and to check.

## Size and scope of a fix

- As narrow as possible: fix the faulty function, and do not refactor or
  reformat code that the fix does not need to touch.
- If the same mistake is made in other places, fix each place that is
  reachable and say so in the commit message, but do not rewrite shared
  code to do it.
- Do not change the public API or ABI (`tiffio.h`, `tiff.h`,
  `tiffio.hxx`, the exported symbols in `libtiff/libtiff.map`), and do
  not change the behaviour of valid files.
- Report an invalid file with `TIFFErrorExtR` and return the usual error
  value of the function, as the surrounding code does. Do not abort or
  exit.

## Code style

- C99 in `libtiff/` and `tools/`; C++20 in `test/unit/`.
- Format with the `.clang-format` at the top of the repository
  (`clang-format -i <files>`).
- Check sizes before multiplying or adding them, with the helpers the
  surrounding code uses (for example `_TIFFMultiplySSize`,
  `_TIFFCheckMalloc`).
- Add a comment only where the reason for a check is not obvious.

## Tests

- Add a GoogleTest regression test that fails without the fix, in the
  nearest existing file:
  - for a problem reached through the library, a case in
    `test/unit/test_*.cpp` (for example `test_dirread_malformed.cpp` or
    `test_codec_<codec>.cpp`);
  - for a problem in a tool, a case in `test/unit/test_tool_<tool>.cpp`
    (or `test_tool_<tool>_<group>.cpp`), which runs the tool with the
    helpers in `test/unit/tool_runner.h`.
- Build a malformed input inside the test with `RawTiff`
  (`test/unit/raw_tiff.h`) rather than adding a binary file. Only if
  that is impractical, add a small image to `test/images/` and list it in
  `test/Makefile.am`.
- The patch keeps the test suites passing, in the release build and in
  the AddressSanitizer build.

## Commit message

- Give the patch as `git format-patch` output against master.
- Subject line: `<file or tool>: <what changed>`, for example
  `tif_luv: check the run length in LogLuvDecode24`.
- A body explaining the cause, the fix, and the regression test, wrapped
  at 72 columns.
- End with an `Assisted-by:` trailer naming the tool and model, as
  libtiff's AI policy asks, for example
  `Assisted-by: <tool> (<model>)`. Do not add a `Co-authored-by:`
  trailer.
