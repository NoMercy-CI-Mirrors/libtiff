# Checks for JPEG2000 codec support
#
# Copyright © 2025 <mark.harfouche@gmail.com>
# Written by Mark Harfouche <mark.harfouche@gmail.com>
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

# OpenJPEG
set(JPEG2000_SUPPORT FALSE)
if(NOT DEFINED jpeg2000 OR jpeg2000)
    find_package(OpenJPEG 2.5 QUIET MODULE)
endif()

option(jpeg2000 "use OpenJPEG for JPEG 2000 compression" ${OpenJPEG_FOUND})
if(jpeg2000 AND NOT OpenJPEG_FOUND)
    message(FATAL_ERROR "JPEG 2000 support requested but OpenJPEG 2.5 or newer was not found; "
        "set PKG_CONFIG_PATH, OpenJPEG_DIR or CMAKE_PREFIX_PATH, or configure with -Djpeg2000=OFF")
endif()
if(jpeg2000 AND OpenJPEG_FOUND)
    set(JPEG2000_SUPPORT TRUE)
endif()
