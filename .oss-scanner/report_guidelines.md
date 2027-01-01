# How we would like reports written

Reports go to a libtiff maintainer, who checks each one and then files it
as a confidential GitLab issue
(https://gitlab.com/libtiff/libtiff/-/issues). Write each report so it can
be pasted into an issue as it is.

## Layout and length

- One root cause per report. If several crashes share a root cause, give
  one report and list the other ways to reach it.
- Plain Markdown that GitLab renders: headings, lists and fenced code
  blocks. No tables.
- Use these sections, in this order:
  1. **Summary**: two or three sentences: what goes wrong, in which
     function, and what an attacker controls.
  2. **Affected code**: the file and function where the fault is, the
     public API function or the tool that reaches it, and the codec or
     build option it needs, if any.
  3. **Reproduction**: how to make the input file (a short generator
     script, preferably Python with no third-party modules, or the file
     as base64 if it is under 4 KiB), and the exact command that shows
     the problem, using the tools in
     `cmake-build-oss-scanner/asan/tools/` (in the asan tree, a tool is
     `tools/<tool>`, or `tools/<tool>/<tool>` where its source is a
     directory `tools/<tool>/`) or a fuzzer in
     `cmake-build-oss-scanner/fuzz/fuzzers/`. For a problem only
     reachable through the API, a minimal C program and the command to
     build it against `cmake-build-oss-scanner/asan`.
  4. **Sanitizer output**: the report, trimmed to the error line and the
     first frames that are in libtiff.
  5. **Analysis**: why it happens, referring to the code by file, function
     and line.
  6. **Suggested fix**: a short description; the patch goes with it
     separately.
- Keep the whole report under about two pages.

## What every report should state

- The commit it was reproduced on (`git rev-parse --short HEAD`), which
  should be the current master.
- That it was reproduced, and with which build tree.
- Whether the last release is also affected, if that is known.

## Style

- Plain, factual wording. Say what was observed and what is inferred, and
  do not speculate about exploitation that was not shown.
- The title starts with the source file or tool, for example
  `tif_luv.c: heap buffer overflow in LogLuvDecode24` or
  `tiffcrop: out-of-bounds read in extractContigSamples8bits`.
- End the report with this line, filled in, as libtiff's AI policy asks:
  `This report was prepared with the assistance of <tool> (<model>).`
