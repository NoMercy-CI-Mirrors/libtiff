#!/usr/bin/env python3
# Per-directory totals from a gcovr JSON summary
#
# Copyright © 2026 Roger Leigh <rleigh@codelibre.net>
# Written by Roger Leigh <rleigh@codelibre.net>
#
# Permission to use, copy, modify, distribute, and sell this software and
# its documentation for any purpose is hereby granted without fee, provided
# that (i) the above copyright notices and this permission notice appear in
# all copies of the software and related documentation, and (ii) the names of
# Sam Leffler and Silicon Graphics may not be used in any advertising or
# publicity relating to the software without the specific, prior written
# permission of Sam Leffler and Silicon Graphics.
#
# THE SOFTWARE IS PROVIDED "AS-IS" AND WITHOUT WARRANTY OF ANY KIND,
# EXPRESS, IMPLIED OR OTHERWISE, INCLUDING WITHOUT LIMITATION, ANY
# WARRANTY OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
#
# IN NO EVENT SHALL SAM LEFFLER OR SILICON GRAPHICS BE LIABLE FOR
# ANY SPECIAL, INCIDENTAL, INDIRECT OR CONSEQUENTIAL DAMAGES OF ANY KIND,
# OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
# WHETHER OR NOT ADVISED OF THE POSSIBILITY OF DAMAGE, AND ON ANY THEORY OF
# LIABILITY, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE
# OF THIS SOFTWARE.

"""Print line coverage per top-level directory.

Usage: coverage-summary.py <summary.json>

The argument is the file written by "gcovr --json-summary", with file names
relative to the top of the source tree.
"""

import json
import sys

DIRECTORIES = ("libtiff", "tools", "port", "contrib")


def main(argv):
    if len(argv) != 2:
        sys.exit("usage: coverage-summary.py <summary.json>")

    try:
        with open(argv[1], encoding="utf-8") as stream:
            files = json.load(stream).get("files")
    except (OSError, ValueError) as error:
        sys.exit(f"coverage-summary.py: cannot read {argv[1]}: {error}")
    if not files:
        sys.exit(f"coverage-summary.py: no files in {argv[1]}")

    totals = {name: [0, 0] for name in DIRECTORIES}
    for entry in files:
        directory = entry["filename"].replace("\\", "/").split("/")[0]
        if directory in totals:
            totals[directory][0] += entry["line_total"]
            totals[directory][1] += entry["line_covered"]

    print("Coverage by directory")
    print(f"{'Directory':<12}{'Lines':>8}{'Exec':>8}{'Cover':>8}")
    for name, (lines, covered) in totals.items():
        percent = f"{100.0 * covered / lines:.1f}%" if lines else "-"
        print(f"{name:<12}{lines:>8}{covered:>8}{percent:>8}")


if __name__ == "__main__":
    main(sys.argv)
