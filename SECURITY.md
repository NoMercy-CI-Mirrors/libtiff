Security policy
===============

libtiff is routinely used to read TIFF files from untrusted sources, so
we treat memory-safety bugs reachable from a crafted file as security
problems. This document says which versions are supported, how to
report a problem, what we consider in scope, and what to expect after
you report it.

libtiff is maintained by volunteers. Please read this whole page before
reporting: a report that follows it is much quicker for us to check and
fix.

Supported versions
------------------

Only the `master` branch is supported. Security fixes are made on
`master` alongside other bug fixes and new features, and are included
in the next [release](https://download.osgeo.org/libtiff/). The project
does not issue separate patches or point releases for security
problems, and does not backport fixes to earlier releases. Distributors
who ship a release can apply the fix commit, which is public as soon as
it is pushed, but it may depend on other changes made since that
release.

Reporting a vulnerability
-------------------------

Report security problems as a
[GitLab issue](https://gitlab.com/libtiff/libtiff/-/issues/new). You
need a GitLab account to do so.

Problems found by [OSS-Fuzz](https://google.github.io/oss-fuzz/) or by
[OSS-Scanner](https://github.com/anthropics/oss-scanner) are reported
to the maintainers directly and need no separate report.

Before reporting, please check that:

- the problem reproduces with the current `master` sources;
- it has not already been reported; and
- it is in scope (see [Scope](#scope) below).

Then decide whether the problem is a security issue. Please only
describe it as one if a crafted file can trigger it through the API used
the way applications normally use it, or through a tool. Overstated
reports take maintainer time away from real security problems.

**API misuse**: a problem that is reached only by using the API in a way
that real applications do not is not a security issue, even if it
corrupts memory. This includes unusual or invalid sequences of calls,
arguments that break a documented precondition, and tag values that the
documentation says are invalid. It is still a bug, and we would like it
reported, but as an ordinary public issue and without a claim of
security impact.

**Crashes and resource use**: a NULL pointer dereference, an assertion
failure or abort, or excessive CPU or memory use reachable from a
crafted file is a low-severity problem (see [Severity](#severity)).
Report it as an ordinary public issue.

**Genuine security issues**: memory corruption reachable from a crafted
file, such as an out-of-bounds write or read, use-after-free or double
free. Select *"Turn on confidentiality"* when creating the issue, so
that only project members can see it until it is fixed. Confidential
issues are visible to far fewer people who could help, so please use
confidentiality only for these. Do not report them on the mailing list,
in a public issue comment, or in a merge request before they are fixed.

What to include
---------------

Please report one root cause per issue. If several crashes share one
cause, report it once and list the other ways to reach it.

- **Title**: the source file or tool and what goes wrong, for example
  `tif_luv.c: heap buffer overflow in LogLuvDecode24`.
- **Summary**: what goes wrong, in which function, and what part of the
  input an attacker controls.
- **Affected code**: the public API function or tool that reaches the
  fault, and any codec or non-default build option it needs.
- **Reproduction**: a small input file (attached, or a short script
  that generates it) and the exact command that shows the problem, for
  example with `tiffinfo`, `tiffcp` or `tiff2rgba`. For a problem
  reachable only through the API, a minimal C program.
- **Sanitizer output**: the AddressSanitizer or
  UndefinedBehaviorSanitizer report, trimmed to the error and the first
  frames in libtiff.
- **Version**: the commit you reproduced it on
  (`git rev-parse --short HEAD`), and whether the latest release is
  affected, if known.
- **Analysis and suggested fix**, if you have them. A fix with a
  regression test is the quickest way to get a problem resolved; see
  [CONTRIBUTING.md](CONTRIBUTING.md).

If you used AI tools to find or analyse the problem, you must have
verified the report yourself, and should end it with a line such as
`This report was prepared with the assistance of <tool> (<model>).` See
the [AI policy](doc/sphinx/project/ai-policy.rst). Unverified or
speculative reports may be closed without further investigation.

Scope
-----

### Trust model

- **Every byte of a TIFF file is untrusted**: the header, the chain of
  directories (IFDs), every tag's type, count, value and offset, SubIFD,
  EXIF and GPS directories, and the strip and tile data that the codecs
  decode.
- **The write path** (`TIFFWriteEncodedStrip`, `TIFFWriteScanline`,
  `TIFFWriteDirectory`, `TIFFSetField`, the codec encoders and so on)
  is in scope, since applications pass it data derived from untrusted
  input.
- **The application calling the API is trusted** to use it as
  documented and as real applications do. It is not a libtiff
  vulnerability when the caller breaks a documented precondition of the
  API, for example by passing a buffer smaller than the size it gives,
  or calls it in an unusual or invalid sequence.
- **Command-line arguments** to the tools are trusted: they come from
  the user running the tool, not from the file.

### In scope

- `libtiff/`: the library, all codecs and predictors, directory
  reading and writing, the RGBA interface (`TIFFReadRGBA*`,
  `TIFFRGBAImage*`) and the C++ stream interface.
- `tools/`: every tool, when run on a hostile input file.

### Out of scope

- `archive/`: old tools kept for reference only, which are not built.
- `contrib/`: unsupported contributed code, including the fuzz
  harnesses in `contrib/oss-fuzz` (a libtiff bug that a harness reaches
  is in scope; a bug in the harness itself is not).
- `port/`, where it only provides a fallback for a missing C library
  function.
- Bugs inside the external codec libraries (libjpeg, zlib, libdeflate,
  JBIG-KIT, liblzma, libzstd, libwebp, LERC). Report those to their own
  projects. Calling them incorrectly from libtiff, for example with a
  buffer size that does not match the buffer, is in scope.

### Not vulnerabilities

These are bugs, and are welcome as ordinary public issues, but we do not
treat them as security problems:

- a problem reached only through API misuse, as described under
  [Reporting a vulnerability](#reporting-a-vulnerability), even if it
  corrupts memory;
- a tool crashing or misbehaving because of its command-line arguments;
- unsigned integer wraparound that does not lead to an out-of-bounds
  access or an allocation of the wrong size;
- memory leaks on error paths, unless they grow without bound as a
  program reads many files or directories;
- excessive memory or CPU use that the library's allocation limits
  (`TIFFOpenOptionsSetMaxSingleMemAlloc`,
  `TIFFOpenOptionsSetMaxCumulatedMemAlloc`), or a tool's memory-limit
  option, already prevent. Applications that read untrusted files should
  set these limits.

Severity
--------

We rate problems reached by reading a file through the library as
follows:

- **Critical**: an out-of-bounds write where the file controls what is
  written or where.
- **High**: any other out-of-bounds write, use-after-free or double
  free.
- **Medium**: an out-of-bounds read, or use of uninitialised memory that
  changes the output.
- **Low**: a NULL pointer dereference, an assertion failure or abort,
  unbounded CPU time, or memory growth not bounded by the limits above.

A problem is rated one level lower (low stays low) when it is reached
only through a tool in `tools/`, and not through the same library call
made the usual way by an application, or only through the write path.
A problem that needs a non-default build option or codec is rated the
same, but the report should say which option it needs.

What happens next
-----------------

- A maintainer checks the report, asks for more information if it is
  needed, and labels the issue (including `security` if it has security
  impact).
- The fix is developed and reviewed in a public merge request that
  refers to the issue, with a regression test. The fix is disclosed when
  it is pushed; the project does not follow fixed embargo or disclosure
  timelines.
- The issue may be made public once the fix is merged, or earlier at the
  maintainers' discretion.
- The fix is included in the next release.

CVE identifiers
---------------

The libtiff project does not request CVE identifiers. A reporter may
request one from a CVE Numbering Authority once the fix has been
committed to the libtiff repository, or, for a problem rated critical
(see [Severity](#severity)), if considerable time has passed without a
fix being committed. If you obtain a CVE identifier, please add it to
the issue so that it can be labelled `cve` and referenced in the release
notes. The project may dispute CVE identifiers assigned to problems that
are out of scope as described above.
