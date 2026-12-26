==============
Fuzzing README
==============

This directory contains fuzzers for libtiff's APIs, written using the
libFuzzer API: https://llvm.org/docs/LibFuzzer.html

These are automatically run by Google's OSS-Fuzz infrastructure:
https://github.com/google/oss-fuzz

See https://google.github.io/oss-fuzz/advanced-topics/reproducing/ for
instructions for building/executing oss-fuzz targets locally.

Check libtiff build status::

  xdg-open https://oss-fuzz-build-logs.storage.googleapis.com/index.html#libtiff

Check libtiff open issues::

  xdg-open https://issues.oss-fuzz.com/savedsearches/7551361

Read OSS-Fuzz usage documentation::

  xdg-open https://google.github.io/oss-fuzz/

Clone the OSS-Fuzz git repository::

  $ git clone --depth=1 https://github.com/google/oss-fuzz.git
  $ cd oss-fuzz

List existing Docker images::

  docker image ls

Clean up dangling (stale) Docker images::

  docker ps -a -q | xargs -I {} docker rm {} ; \
  docker images -q -f dangling=true | xargs -I {} docker rmi -f {}; \
  docker volume ls -qf dangling=true | xargs -I {} docker volume rm {}

Pull the latest Docker images::

  $ python3 infra/helper.py pull_images

Remove the existing build directory (in oss-fuzz git checkout):

  sudo rm -rf build

Remove the existing project image::

  docker image rm gcr.io/oss-fuzz/libtiff

Build the project image::

  python3 infra/helper.py build_image libtiff

Build project fuzzer target::

  python3 infra/helper.py build_fuzzers --sanitizer <address/memory/undefined> \
    --architecture <x86_64/i386> libtiff

  Use --clean option in order to remove any existing artifacts, or
  omit it if intentionally continuing an existing build.

  python3 infra/helper.py build_fuzzers --clean --sanitizer address --architecture x86_64 libtiff
  python3 infra/helper.py build_fuzzers --clean --sanitizer memory --architecture x86_64 libtiff
  python3 infra/helper.py build_fuzzers --clean --sanitizer undefined --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers --clean --sanitizer address --architecture i386 libtiff
  # Following is broken due to missing ASAN library
  #python3 infra/helper.py build_fuzzers --clean --sanitizer memory --architecture i386 libtiff
  python3 infra/helper.py build_fuzzers --clean --sanitizer undefined --architecture i386 libtiff

Reproduce using local source checkout (mount local sources into the running container)::

  python3 infra/helper.py build_fuzzers \
    --sanitizer <address/memory/undefined> libtiff <source_path>

  python3 infra/helper.py build_fuzzers --clean --sanitizer address --architecture x86_64 libtiff <source_path>
  python3 infra/helper.py reproduce libtiff <fuzz_target_name> <testcase_path>

Reproducing bugs::

  $ python3 infra/helper.py reproduce libtiff <fuzz_target_name> <testcase_path>

Check the build (this can take very long!)::

  python3 infra/helper.py build_fuzzers --clean --sanitizer <address/memory/undefined> \
    --engine <libfuzzer/afl/honggfuzz/centipede> --architecture <x86_64/i386> libtiff

  python3 infra/helper.py check_build  --sanitizer <address/memory/undefined> \
    --engine <libfuzzer/afl/honggfuzz/centipede> --architecture <x86_64/i386> libtiff \
    <fuzz_target_name>

  python3 infra/helper.py build_fuzzers  --clean --engine libfuzzer --sanitizer address   --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine libfuzzer --sanitizer address   --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine libfuzzer --sanitizer memory    --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine libfuzzer --sanitizer memory    --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine libfuzzer --sanitizer undefined --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine libfuzzer --sanitizer undefined --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine libfuzzer --sanitizer coverage --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine libfuzzer --sanitizer coverage --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine afl       --sanitizer address   --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine afl       --sanitizer address   --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine honggfuzz --sanitizer address   --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine honggfuzz --sanitizer address   --architecture x86_64 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine libfuzzer --sanitizer address   --architecture i386 libtiff
  python3 infra/helper.py check_build    --engine libfuzzer --sanitizer address   --architecture i386 libtiff

  python3 infra/helper.py build_fuzzers  --clean --engine centipede --sanitizer address   --architecture x86_64 libtiff
  python3 infra/helper.py check_build    --engine centipede --sanitizer address   --architecture x86_64 libtiff

Get a shell into the container and compile::

  python3 infra/helper.py shell --engine libfuzzer --sanitizer address --architecture x86_64 libtiff
    or
  python3 infra/helper.py shell --engine libfuzzer --sanitizer memory --architecture x86_64 libtiff
    or
  python3 infra/helper.py shell --engine libfuzzer --sanitizer undefined --architecture x86_64 libtiff
  compile 2>&1 | tee build.log

Copy fuzzing build script and/or test programs into running container
(given simultaneous shell session)::

  docker cp contrib/oss-fuzz/build.sh $(docker ps -lq):/src/libtiff/contrib/oss-fuzz/build.sh

  for file in contrib/oss-fuzz/build.sh contrib/oss-fuzz/*.cc ; do docker cp contrib/oss-fuzz/$file $(docker ps -lq):/src/libtiff/contrib/oss-fuzz/ ; done

  Then use 'compile 2>&1 | tee build.log'.  This executes
  /src/build.sh while in the initial "/src/libtiff" directory
  but does some other things as well.

Debugging issues
------------------------------------------------------

See https://google.github.io/oss-fuzz/advanced-topics/debugging/

OSS-Fuzz Arbitrary Limits
-------------------------

It is necessary to assure that the project does not become too large
and exceed OSS-Fuzz arbitrary limits:

* The OSS-Fuzz limit for everything copied to the $OUT directory—which
  includes your compiled fuzz target executables, shared libraries,
  dictionaries, and zipped seed corpora—is 10 GB uncompressed.

* Build Output ($OUT): The recommendation is to keep the size of the
  build (everything copied to $OUT) small (<10GB uncompressed).

* Builder Disk Space: Peak disk usage during the entire build process
  must stay below 250 GB (which also includes the base OS).

* Fuzzer Runtime Memory: Individual fuzz targets run on single-core
  VMs and must not exceed 2.5 GB of RAM per target (unless explicitly
  overridden in a .options file).
