# libtiff image for Anthropic's oss-scanner
# (https://github.com/anthropics/oss-scanner).
#
# The scanner builds this file with the libtiff checkout as the build
# context, with network access, and then studies the image offline.  The
# build itself is in build/oss-scanner, which the linux-oss-scanner CI job
# also runs in the same image; see that script for the build trees it
# makes.  .oss-scanner/threat_model.md describes them for the scanner.

# The image every Linux CI job uses, from
# https://gitlab.com/libtiff/libtiff-ci-ubuntu26.04.  It has every codec
# library, GoogleTest, and Clang with the sanitizer and libFuzzer
# runtimes.
FROM registry.gitlab.com/libtiff/libtiff-ci-ubuntu26.04:latest

# For running the sanitizer builds by hand.  Leaks are not detected (see
# build/oss-scanner).
ENV CC=clang \
    CXX=clang++ \
    ASAN_OPTIONS=detect_leaks=0:strict_string_checks=1:detect_stack_use_after_return=1:check_initialization_order=1:strict_init_order=1 \
    UBSAN_OPTIONS=print_stacktrace=1

COPY . /src
WORKDIR /src

# A failed build fails the image; failed tests do not, so that the scanner
# can still study a revision with a failing test.
RUN sh build/oss-scanner build
RUN sh build/oss-scanner test || echo "WARNING: oss-scanner tests reported failures; see cmake-build-oss-scanner/*/Testing/Temporary/LastTest.log and cmake-build-oss-scanner/fuzz/logs"
