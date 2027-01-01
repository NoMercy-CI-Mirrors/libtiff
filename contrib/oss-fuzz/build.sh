#!/bin/bash -eu

# Copyright (c) 2026 The libtiff contributors
#
# Permission is hereby granted, free of charge, to any person
# obtaining a copy of this software and associated documentation files
# (the “Software”), to deal in the Software without restriction,
# including without limitation the rights to use, copy, modify, merge,
# publish, distribute, sublicense, and/or sell copies of the Software,
# and to permit persons to whom the Software is furnished to do so,
# subject to the following conditions:
#
# The above copyright notice and this permission notice shall be
# included in all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND,
# EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
# MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
# NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
# BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
# ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
# CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

# This script is based on the OSS-Fuzz build script in GraphicsMagick.
#
# This shell script is intended to be run from OSS-Fuzz's build
# environment, which provides many pre-set environment variables,
# tools, and specially built libraries.
#
# This script has been verified using 'shellcheck'. If you modify this
# script, please install 'shellcheck' and run shellcheck on the script
# to verify that there are no warnings.  If there are unavoidable
# warnings, add a shellcheck comment (SC####) at point of use to quiet
# them.
#
# For local testing of contrib/oss-fuzz/build.sh in 'compile' mode do:
#
# Check 'compile' prompt for docker container id
# (e.g. '04a46e46f7af'). Can also check the output of 'docker ps -lq'.
#
# Then do:
#
# ~/src/libtiff% docker cp contrib/oss-fuzz/build.sh 04a46e46f7af:/src/libtiff/contrib/oss-fuzz/build.sh
#
# or maybe"
#
# ~/src/libtiff% docker cp contrib/oss-fuzz/build.sh $(docker ps -lq):/src/libtiff/contrib/oss-fuzz/build.sh
# ~/src/libtiff% docker cp contrib/oss-fuzz/tiff_decode_fuzzer.cc $(docker ps -lq):/src/libtiff/contrib/oss-fuzz/
#
# Execute in the oss-fuzz shell environment like
#
#   "/src/build.sh 2>&1 | tee build.sh"
#
# while in the initial "/src/libtiff" directory.
#
# The "/src/build.sh" script comes from Google's OSS-Fuzz repository
# (under "projects/libtiff/build.sh") and it dispatches to run this
# script.
#
# Useful environment variables:
#
# SANITIZER={address/memory/undefined}
# ARCHITECTURE={x86_64/i386}
# FUZZING_ENGINE
# LIB_FUZZING_ENGINE
# FUZZER_LDFLAGS
# FUZZING_LANGUAGE
# WORK=/work
# OUT=/out
# SRC=/src

# Use 'set -x' to enable shell tracing or 'set +x' to disable it.
set +x

# It is part of the oss-fuzz interface contract that the execution
# environment provides definitions for the shell variables SANITIZER,
# ARCHITECTURE, FUZZING_ENGINE, LIB_FUZZING_ENGINE, FUZZER_LDFLAGS,
# WORK, OUT, and SRC, so it is expected that the script will exit with
# a failure if one of these is not defined.
printf "SANITIZER=%s\n" "${SANITIZER}"
printf "ARCHITECTURE=%s\n" "${ARCHITECTURE}"
printf "FUZZING_ENGINE=%s\n" "${FUZZING_ENGINE}"
printf "LIB_FUZZING_ENGINE=%s\n" "${LIB_FUZZING_ENGINE}"
printf "FUZZER_LDFLAGS=%s\n" "${FUZZER_LDFLAGS}"
printf "WORK=%s\n" "${WORK}"
printf "OUT=%s\n" "${OUT}"
printf "SRC=%s\n" "${SRC}"

# Enable values for libraries (enable_tiff should always be true!)
enable_brotli=true
enable_jbig=true
enable_jpeg=true
enable_jxl=true
enable_lcms=true
enable_lerc=true
enable_libdeflate=true
enable_openjpeg=true
enable_tiff=true
enable_webp=true
enable_xz=true
enable_zlib=true
enable_zstd=true

# Set to true to build libtiff using Cmake, otherwise Autotools are used.
enable_libtiff_cmake=true

# Bash function to verify that subdirectory under $SRC exists and set its
# associated enable_foo value to false if the subdirectory does not.
#
# e.g. disable_if_subdir_missing "enable_png" "libpng"
disable_if_subdir_missing() {
    local name="$1"
    local subdir="$2"
    local var_name="${name}"
    local -n enabled="$var_name"
    local dir="${SRC}/${subdir}"

    if [[ "$enabled" == true ]] && [[ ! -d "$dir" ]]; then
        printf '%s not present! Disabling %s...\n' "$dir" "$name" >&2
        enabled=false
    fi
}

#
# Disable enable values if associated source directory does not exist
#
disable_if_subdir_missing "enable_brotli" "brotli"
disable_if_subdir_missing "enable_jbig" "jbigkit"
disable_if_subdir_missing "enable_jpeg" "libjpeg-turbo"
disable_if_subdir_missing "enable_jxl" "libjxl"
disable_if_subdir_missing "enable_lcms" "Little-CMS"
disable_if_subdir_missing "enable_lerc" "lerc"
disable_if_subdir_missing "enable_libdeflate" "libdeflate"
disable_if_subdir_missing "enable_openjpeg" "openjpeg"
disable_if_subdir_missing "enable_tiff" "libtiff"
disable_if_subdir_missing "enable_webp" "libwebp"
disable_if_subdir_missing "enable_xz" "xz"
disable_if_subdir_missing "enable_zlib" "zlib"
disable_if_subdir_missing "enable_zstd" "zstd"

# JXL will not build without lcms and brotli
if ($enable_jxl && ! ($enable_jxl && $enable_lcms && $enable_brotli)) ; then
    printf "JXL build requirements are not met. Disabling JXL.\n"
    enable_jxl=false
fi

# Libtiff settings
enable_oldjpeg=$enable_jpeg
enable_pixarlog=$enable_zlib

# Possible SANITIZER values are:
#
# address, coverage, hwaddress, introspector, memory, none, thread, undefined
#
# Oss-fuzz only seems to use address, memory, undefined, and coverage
case "${SANITIZER}" in
    memory )
        ;;
    undefined )
        # Disable LERC if SANITIZER is undefined
        # LERC requires C++ and libtiff's configuration does not
        # handle linkage beyond the baseline C++ runtime library.
        enable_lerc=false

        # Disable jxl
        # JXL uses C++ and its build fails to find LCMS2 symbols.
        enable_jxl=false
        ;;
esac


export PKG_CONFIG_PATH="${WORK}/lib/pkgconfig"
export PKG_CONFIG='pkg-config --static'
export VERBOSE=TRUE

# Disable system-provided strlcpy() and strlcat() in Autoconf scripts
export ac_cv_func_strlcpy=no
export ac_cv_func_strlcat=no

# Disable colorized output during build (since 2023 in clang)
# Can also add -fno-color-diagnostics or set TERM=dumb.
#export NO_COLOR=1

# Don't check Coverage in CI as it gets killed
if [[ -n "${OSS_FUZZ_CI-}" && "$SANITIZER" = coverage ]]; then
  touch "${OUT}"/exit
  exit 0
fi

# Shell function to return an on/off string based on truth value
# Use like:
#
#  foo=$(tv_on_off $enable_zlib))
#
#    or
#
#  foo=$(tv_on_off [ -f "/path/to/expected/file" ])
# CMake suports true/false as well as yes/no
# Autoconf supports yes/no
function tv_on_off() {
  if "$@"; then
    echo "yes"
  else
    echo "no"
  fi
}


printf "SRC=%s\n" "${SRC}"
printf "WORK=%s\n" "${WORK}"
ls -l "${WORK}"
printf "OUT=%s\n" "${OUT}"
ls -l "${OUT}"

rm -f "${OUT}"/*_fuzzer

BUILD="${WORK}"/build

# build brotli
# pkgconfig: libbrotlicommon.pc, libbrotlidec.pc, libbrotlienc.pc
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libbrotlidec  --libs
#    -L/usr/local/lib -lbrotli -pthread
if ($enable_brotli)
then
    printf "\n\n==== Building brotli...\n"
    (
        BROTLI_SRC="${SRC}"/brotli
        BROTLI_BUILD="${BUILD}"/brotli
        rm -rf "${BROTLI_BUILD}"
        mkdir -p "${BROTLI_BUILD}"
        cd "${BROTLI_BUILD}"
        cmake \
            -DCMAKE_BUILD_TYPE=Debug \
            -DCMAKE_C_COMPILER="${CC}" \
            -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
            -DCMAKE_INSTALL_PREFIX="${WORK}" \
            -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
            -DBUILD_SHARED_LIBS=OFF \
            "${BROTLI_SRC}"
        make -j"$(nproc)"
        make install
    )
else
    # Libjxl depends on brotli
    enable_jxl=false
fi

# build zlib
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static zlib --libs
#    -L/work/lib -lz
if ($enable_zlib)
then
    printf "\n\n=== Building zlib...\n"
    ZLIB_SRC="${SRC}/zlib"
    ZLIB_BUILD="${BUILD}/zlib"
    rm -rf "${ZLIB_BUILD}"
    mkdir -p "${ZLIB_BUILD}"
    (
        cd "${ZLIB_BUILD}"
        "${ZLIB_SRC}"/configure \
                   --static \
                   --prefix="${WORK}"
        make -j"$(nproc)" CFLAGS="${CFLAGS} -fPIC"
        make install
    )
fi

# build xz
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static liblzma --libs
#    -L/work/lib -llzma -pthread -lpthread
if ($enable_xz)
then
    printf "\n\n=== Building xz...\n"
    (
        XZ_SRC="${SRC}"/xz
        XZ_BUILD="${BUILD}"/xz
        mkdir -p "${XZ_BUILD}"
        cd "${XZ_SRC}"
        ./autogen.sh --no-po4a --no-doxygen
        cd "${XZ_BUILD}"
        "${XZ_SRC}"/configure \
            --disable-assembler \
            --disable-doc \
            --disable-doxygen \
            --disable-lzip-decoder \
            --disable-lzma-links \
            --disable-lzmadec \
            --disable-lzmainfo \
            --disable-microlzma \
            --disable-nls \
            --disable-scripts \
            --disable-shared \
            --disable-xz \
            --disable-xzdec \
            --enable-static \
            --enable-threads=no \
            --with-pic=yes \
            --prefix="${WORK}"
        make -j"$(nproc)"
        make install
    )
fi

# build zstd
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libzstd --libs
#    -L/usr/local/lib -lzstd -pthread
if ($enable_zstd)
then
    printf "\n\n==== Building zstd...\n"
    (
        ZSTD_SRC="${SRC}"/zstd
        ZSTD_BUILD="${BUILD}"/zstd
        rm -rf "${ZSTD_BUILD}"
        mkdir -p "${ZSTD_BUILD}"
        cd "${ZSTD_BUILD}"
        cmake \
            -DCMAKE_BUILD_TYPE=Debug \
            -DCMAKE_CXX_COMPILER="${CXX}" \
            -DCMAKE_CXX_FLAGS="${CXXFLAGS} -fPIC" \
            -DCMAKE_C_COMPILER="${CC}" \
            -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
            -DCMAKE_INSTALL_PREFIX="${WORK}" \
            -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
            -DZSTD_BUILD_SHARED=OFF \
            -DZSTD_BUILD_STATIC=ON \
            "${ZSTD_SRC}"/build/cmake
        make -j"$(nproc)"
        make install
    )
fi

# build libjpeg-turbo
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libjpeg --libs
#     -L/work/lib -ljpeg
if ($enable_jpeg)
then
    printf "\n\n=== Building libjpeg-turbo...\n"
    (
        LIBJPEG_SRC="${SRC}"/libjpeg-turbo
        LIBJPEG_BUILD="${BUILD}"/libjpeg-turbo

        rm -rf "${LIBJPEG_BUILD}"
        mkdir -p "${LIBJPEG_BUILD}"
        cd "${LIBJPEG_BUILD}"
        cmake  \
              -DCMAKE_BUILD_TYPE=Debug \
              -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
              -DCMAKE_INSTALL_PREFIX="${WORK}" \
              -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
              -DENABLE_SHARED=off \
              -DENABLE_STATIC=on \
              -DWITH_JPEG8=1 \
              -DWITH_SIMD=0 \
              "${LIBJPEG_SRC}"
        make -j"$(nproc)"
        make install
    )
fi

if ($enable_webp)
   then
       # Build webp
       # PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libwebp --libs
       #    -L/work/lib -lwebp -lm -lsharpyuv -lm
       printf "\n\n=== Building libwebp...\n"
       (
           LIBWEP_SRC="${SRC}"/libwebp
           LIBWEP_BUILD="${BUILD}"/libwebp

           rm -rf "${LIBWEP_BUILD}"
           mkdir -p "${LIBWEP_BUILD}"
           cd "${LIBWEP_BUILD}"

           cd "${LIBWEP_SRC}"
           autoreconf -fiv

           cd "${LIBWEP_BUILD}"
           #PKG_CONFIG_PATH="${WORK}/lib/pkgconfig" PKG_CONFIG='pkg-config --static'
           "${LIBWEP_SRC}"/configure \
               CPPFLAGS="-I${WORK}/include" \
               CFLAGS="${CFLAGS} -fPIC" \
               LDFLAGS="${LDFLAGS:-} -L${WORK}/lib" \
               --disable-gif \
               --disable-gl \
               --disable-jpeg \
               --disable-png \
               --disable-sdl \
               --disable-shared \
               --disable-tiff \
               --disable-wic \
               --enable-libwebpmux \
               --enable-static \
               --prefix="${WORK}"
           make V=1 -j"$(nproc)"
           make install
       )
fi

# Build libjbig
if ($enable_jbig)
then
    printf "\n\n=== Building jbigkit...\n"
    (
        JBIGKIT_SRC="${SRC}"/jbigkit
        JBIGKIT_BUILD="${BUILD}"/jbigkit

        rm -rf "${JBIGKIT_BUILD}"
        mkdir -p "${JBIGKIT_BUILD}"
        cp -R "${JBIGKIT_SRC}/libjbig" "${JBIGKIT_BUILD}/"
        cd "${JBIGKIT_BUILD}/libjbig"
        make clean
        make CC="${CC}" CFLAGS="${CFLAGS} -fPIC"

        mkdir -p "${WORK}/lib" "${WORK}/include"
        cp -p -- *.a "${WORK}/lib/"
        cp -p -- *.h "${WORK}/include/"
    )
fi

# Build libdeflate
if ($enable_libdeflate)
then
    printf "\n\n=== Building libdeflate...\n"
    (
        LIBDEFLATE_SRC="${SRC}"/libdeflate
        LIBDEFLATE_BUILD="${BUILD}"/libdeflate

        rm -rf "${LIBDEFLATE_BUILD}"
        mkdir -p "${LIBDEFLATE_BUILD}"
        cd "${LIBDEFLATE_BUILD}"

        cmake -G "Unix Makefiles" \
              -DCMAKE_BUILD_TYPE=Debug \
              -DCMAKE_C_COMPILER="${CC}" \
              -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
              -DCMAKE_INSTALL_PREFIX="${WORK}" \
              -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
              -DLIBDEFLATE_BUILD_SHARED_LIB=OFF \
              "${LIBDEFLATE_SRC}"
        make clean
        make -j"$(nproc)"
        make install
    )
fi

# Build Lerc
# FIXME: Libtiff fails to find lerc_decode in -lLerc because it is missing standard C++ library symbols
# /work/lib/pkgconfig/Lerc.pc says "-lstdc++"
if ($enable_lerc)
then
    printf "\n\n=== Building lerc...\n"
    (
        LERC_SRC="${SRC}"/lerc
        LERC_BUILD="${BUILD}"/lerc

        rm -rf "${LERC_BUILD}"
        mkdir -p "${LERC_BUILD}"
        cd "${LERC_BUILD}"

        cmake -G "Unix Makefiles" \
              -DCMAKE_BUILD_TYPE=Debug \
              -DCMAKE_CXX_COMPILER="${CXX}" \
              -DCMAKE_CXX_FLAGS="${CXXFLAGS} -fPIC" \
              -DCMAKE_C_COMPILER="${CC}" \
              -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
              -DCMAKE_INSTALL_PREFIX="${WORK}" \
              -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
              -DBUILD_SHARED_LIBS=OFF \
              "${LERC_SRC}"
        make clean
        make -j"$(nproc)"
        make install
    )
fi

# Build OpenJPEG
if ($enable_openjpeg)
then
    printf "\n\n=== Building openjpeg...\n"
    (
        OPENJPEG_SRC="${SRC}"/openjpeg
        OPENJPEG_BUILD="${BUILD}"/openjpeg

        rm -rf "${OPENJPEG_BUILD}"
        mkdir -p "${OPENJPEG_BUILD}"
        cd "${OPENJPEG_BUILD}"

        cmake -G "Unix Makefiles" \
              -DCMAKE_BUILD_TYPE=Debug \
              -DCMAKE_C_COMPILER="${CC}" \
              -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
              -DCMAKE_INSTALL_PREFIX="${WORK}" \
              -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
              -DBUILD_CODEC=OFF \
              -DBUILD_SHARED_LIBS=OFF \
              -DBUILD_STATIC_LIBS=ON \
              "${OPENJPEG_SRC}"
        make clean
        make -j"$(nproc)"
        make install
    )
fi

# Build liblcms2
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static lcms2 --libs
#    -L/work/lib -llcms2 -lm -lpthread
# liblcms2 does not test for library dependencies using pkg-config!
if ($enable_lcms)
then
    printf "\n\n=== Building Little-CMS...\n"
    (
        LCMS_SRC="${SRC}"/Little-CMS
        LCMS_BUILD="${BUILD}"/Little-CMS

        cd "${LCMS_SRC}"
        autoreconf -fiv

        rm -rf "${LCMS_BUILD}"
        mkdir -p "${LCMS_BUILD}"
        cd "${LCMS_BUILD}"

        "${LCMS_SRC}"/configure \
                     CPPFLAGS="-I${WORK}/include" \
                     CFLAGS="${CFLAGS} -fPIC" \
                     LDFLAGS="${LDFLAGS:-} -L${WORK}/lib" \
                     --disable-shared \
                     --enable-static \
                     --prefix="${WORK}" \
                     --without-jpeg \
                     --without-tiff \
                     --without-zlib
        make -j"$(nproc)"
        make install
    )
else
    # Libjxl depends on liblcms2
    enable_jxl=false
fi

# Build libjxl
if ($enable_jxl)
then
    #  PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libjxl_threads --libs
    #    -L/work/lib -ljxl_threads -lm
    #  PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libjxl --libs
    #    -L/work/lib -L -ljxl -lm -lhwy -lbrotlienc -lbrotlidec -lbrotlicommon -ljxl_cms -lm
    printf "\n\n=== Building libjxl...\n"
    (
        LIBJXL_SRC="${SRC}"/libjxl
        LIBJXL_BUILD="${BUILD}/libjxl"

        rm -rf "${LIBJXL_BUILD}"
        mkdir -p "${LIBJXL_BUILD}"
        cd "${LIBJXL_BUILD}"

        cmake \
            -DBUILD_SHARED_LIBS=false \
            -DBUILD_TESTING=off \
            -DCMAKE_BUILD_TYPE=Debug \
            -DCMAKE_CXX_FLAGS="-DHWY_DISABLED_TARGETS=HWY_SSSE3 ${CXXFLAGS} -fPIC" \
            -DCMAKE_C_FLAGS="-DHWY_DISABLED_TARGETS=HWY_SSSE3 ${CFLAGS} -fPIC" \
            -DCMAKE_INSTALL_PREFIX="${WORK}" \
            -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
            -DJPEGXL_ENABLE_BENCHMARK=false \
            -DJPEGXL_ENABLE_EXAMPLES=false \
            -DJPEGXL_ENABLE_FUZZERS=false \
            -DJPEGXL_ENABLE_JPEGLI=false \
            -DJPEGXL_ENABLE_JPEGLI=false \
            -DJPEGXL_ENABLE_MANPAGES=OFF \
            -DJPEGXL_ENABLE_SJPEG=false \
            -DJPEGXL_ENABLE_SKCMS=false \
            -DJPEGXL_ENABLE_TOOLS=true \
            -DJPEGXL_ENABLE_VIEWERS=false \
            -DJPEGXL_FORCE_SYSTEM_LCMS2=true \
            -DJPEGXL_FORCE_SYSTEM_BROTLI=true \
            "${LIBJXL_SRC}"

        make -j"$(nproc)"

        printf "Installing libjxl...\n"
        make install
        printf "==================\n"
        printf "JXL version info\n"
        "${WORK}"/bin/cjxl --version
        printf "==================\n"
    )
fi


# Build libtiff
# PKG_CONFIG_PATH=/work/lib/pkgconfig:/usr/lib/pkgconfig pkg-config --static libtiff-4 --libs
#  -L/work/lib -L/usr/local/lib -L/work/lib -ltiff -lwebp -lzstd -llzma -ljpeg -lz -lm -lwebp -lm -lsharpyuv -lm -lzstd -pthread -llzma -pthread -lpthread -ljpeg -lz
#
LIBTIFF_EXTRA_LIBS=''
# Add lcms2 libraries for libjxl.
if ($enable_lcms)
then
    LIBTIFF_EXTRA_LIBS="${LIBTIFF_EXTRA_LIBS} $(pkg-config --static --libs-only-L lcms2) $(pkg-config --static --libs-only-l lcms2)"
fi

if ($enable_tiff)
then
    printf "\n\n=== Building libtiff...\n"
    (
        LIBTIFF_SRC="${SRC}"/libtiff
        LIBTIFF_BUILD="${BUILD}"/libtiff

        rm -rf "${LIBTIFF_BUILD}"
        mkdir -p "${LIBTIFF_BUILD}"
        cd "${LIBTIFF_BUILD}"

        if ($enable_libtiff_cmake) ; then

            # Use cmake
            cmake \
                -DCMAKE_BUILD_TYPE=Debug \
                -DCMAKE_CXX_COMPILER="${CXX}" \
                -DCMAKE_CXX_FLAGS="${CXXFLAGS} -fPIC" \
                -DCMAKE_C_COMPILER="${CC}" \
                -DCMAKE_C_FLAGS="${CFLAGS} -fPIC" \
                -DCMAKE_PREFIX_PATH="${WORK}" \
                -DCMAKE_INSTALL_PREFIX="${WORK}" \
                -DCMAKE_VERBOSE_MAKEFILE:BOOL=TRUE \
                -DBUILD_SHARED_LIBS=OFF \
                -Dtiff-static=ON \
                -Dtiff-tools=ON \
                -Dtiff-tests=OFF \
                -Dtiff-contrib=OFF \
                -Dtiff-docs=OFF \
                -Dtiff-deprecated=OFF \
                -Dtiff-install=ON \
                -Dhardening=OFF \
                -Dzlib="$(tv_on_off $enable_zlib)" \
                -Dlibdeflate="$(tv_on_off $enable_libdeflate)" \
                -Dccitt=ON \
                -Dpackbits=ON \
                -Dlzw=ON \
                -Dthunder=ON \
                -Dnext=ON \
                -Dlogluv=ON \
                -Dmdi=ON \
                -Djbig="$(tv_on_off $enable_jbig)" \
                -Djpeg2000="$(tv_on_off $enable_openjpeg)" \
                -Djpeg="$(tv_on_off $enable_jpeg)" \
                -Dold-jpeg="$(tv_on_off $enable_oldjpeg)" \
                -Djxl="$(tv_on_off $enable_jxl)" \
                -Dlerc="$(tv_on_off $enable_lerc)" \
                -Dlzma="$(tv_on_off $enable_xz)" \
                -Dtiff-opengl=OFF \
                -Dpixarlog="$(tv_on_off $enable_pixarlog)" \
                -Dwebp="$(tv_on_off $enable_webp)" \
                -Dzstd="$(tv_on_off $enable_zstd)" \
                "${SRC}/libtiff"
            make -j"$(nproc)"
            make install

        else

            # The Autotools C link probes for static C++ codecs need
            # OSS-Fuzz's C++ runtime.
            cd "${LIBTIFF_SRC}"
            sed -i 's/2\.71/2\.69/' configure.ac
            autoreconf -fiv

            cd "${LIBTIFF_BUILD}"
            "${LIBTIFF_SRC}"/configure \
                          CPPFLAGS="-I${WORK}/include" \
                          CFLAGS="${CFLAGS} -fPIC" \
                          LDFLAGS="${LDFLAGS:-} -L${WORK}/lib" \
                          LIBS="${LIBTIFF_EXTRA_LIBS} -lc++" \
                          --disable-contrib \
                          --disable-ld-version-script \
                          --disable-docs \
                          --disable-contrib \
                          --disable-shared \
                          --disable-silent-rules \
                          --disable-tests \
                          --disable-hardening \
                          --enable-static=yes \
                          --enable-tools=yes \
                          --enable-ccitt=yes \
                          --enable-packbits=yes \
                          --enable-lzw=yes \
                          --enable-thunder=yes \
                          --enable-next=yes \
                          --enable-logluv=yes \
                          --enable-mdi=yes \
                          --enable-zlib="$(tv_on_off $enable_zlib)" \
                          --enable-libdeflate="$(tv_on_off $enable_libdeflate)" \
                          --enable-pixarlog="$(tv_on_off $enable_pixarlog)" \
                          --enable-jpeg="$(tv_on_off $enable_jpeg)" \
                          --enable-old-jpeg="$(tv_on_off $enable_oldjpeg)" \
                          --enable-jbig="$(tv_on_off $enable_jbig)" \
                          --enable-lerc="$(tv_on_off $enable_lerc)" \
                          --enable-lzma="$(tv_on_off $enable_xz)" \
                          --enable-zstd="$(tv_on_off $enable_zstd)" \
                          --enable-webp="$(tv_on_off $enable_webp)" \
                          --enable-jpeg2000="$(tv_on_off $enable_openjpeg)" \
                          --enable-jxl="$(tv_on_off $enable_jxl)" \
                          --enable-jpeg12=no \
                          --enable-cxx=yes \
                          --enable-unit-tests=no \
                          --enable-opengl=no \
                          --enable-win32-io=no \
                          --enable-strip-chopping=yes \
                          --enable-defer-strile-load=no \
                          --enable-chunky-strip-read=no \
                          --enable-extrasample-as-alpha=yes \
                          --enable-check-ycbcr-subsampling=yes \
                          --enable-sphinx=no \
                          --prefix="${WORK}"
            make -j"$(nproc)"
            make install

        fi
    )
fi

{
    #
    # Build oss-fuzz fuzzers
    #

    #set +x # Turn off tracing

    # Ask pkg-config about the libraries necessary to static link with libtiff
    #
    # Order libraries in linkage dependency order so libraries on the
    # right provide symbols needed by libraries to the left, to the
    # maximum extent possible.
    #
    # NOTE: There is currently no pkg-config support for libtiffxx so we are depending on libtiff library search path to find it.

    LIBTIFF_LIBS="$(pkg-config --static --libs-only-L libtiff-4) -ltiffxx $(pkg-config --static --libs-only-other libtiff-4) $(pkg-config --static --libs-only-l libtiff-4) ${LIBTIFF_EXTRA_LIBS}"
    printf "LIBTIFF_LIBS=%s\n" "${LIBTIFF_LIBS}"


    # Add fuzzer settings for specific coders
    #
    # libfuzzer supports these:
    #
    # timeout = <seconds>: Specifies the maximum time in seconds the fuzzer should run a single input before considering it a timeout bug
    #
    # rss_limit_mb = <megabytes>: Sets the maximum memory usage in megabytes for the fuzzer process. Exceeding this limit results in an OOM (Out-Of-Memory) bug.
    #
    # dict = <dict_file>: Specifies the path to a dictionary file to help the fuzzer discover deeper code paths.
    #
    # max_len = <bytes>: Sets the maximum length of the input data that the fuzzer will generate.
    #
    # It seems that ClusterFuzz hard-limits the maximum timeout value to 65 seconds.
#    cat << 'MARKER' > "${OUT}/coder_JBIG_fuzzer.options"
#[libfuzzer]
#timeout = 65
#MARKER

    printf "Building libtiff fuzzers...\n"
    
    for fuzzer in "${SRC}"/libtiff/contrib/oss-fuzz/*fuzzer.cc; do
        name=$(basename "${fuzzer}" | cut -f1 -d'.')
        # The fuzzers include libFuzzer's FuzzedDataProvider.h, which needs
        # -std=c++17 or higher; they are built as C++20, as are the unit tests.
        #
        printf "Building fuzzer %s...\n" "${fuzzer}"
        # shellcheck disable=SC2086
        $CXX $CXXFLAGS -std=c++20 -I"${WORK}"/include \
             "${SRC}"/libtiff/contrib/oss-fuzz/"${name}".cc -o "${OUT}"/"${name}" \
             $LIB_FUZZING_ENGINE ${LIBTIFF_LIBS}
    done
}

{
    #
    # Prepare Corpus in $OUT directory
    #
    rm -rf afl_testcases
    mkdir afl_testcases
    (cd afl_testcases; tar xf "${SRC}/afl_testcases.tgz")
    rm -rf tif
    mkdir tif
    find afl_testcases -type f -name '*.tif' -exec mv -n {} tif/ \;
    zip -rj tif.zip tif/
    zip -j tif.zip \
        "${SRC}/libtiff/test/images/lzw-single-strip.tiff" \
        "${SRC}/libtiff/test/images/quad-lzw-compat.tiff" \
        "${SRC}/libtiff/test/images/quad-tile.jpg.tiff" \
        "${SRC}/libtiff/test/images/ojpeg_zackthecat_subsamp22_single_strip.tiff" \
        "${SRC}/libtiff/test/images/ojpeg_chewey_subsamp21_multi_strip.tiff" \
        "${SRC}/libtiff/test/images/ojpeg_single_strip_no_rowsperstrip.tiff" \
        "${SRC}/libtiff/test/images/testfax3_bug54_1dnoEOL.tif" \
        "${SRC}/libtiff/test/images/testfax3_bug_513.tiff" \
        "${SRC}/libtiff/test/images/testfax4.tiff" \
        "${SRC}/libtiff/test/images/logluv-3c-16b.tiff" \
        "${SRC}/libtiff/test/images/test_float64_predictor2_le_lzw.tif" \
        "${SRC}/libtiff/test/images/test_float64_predictor2_be_lzw.tif" \
        "${SRC}/libtiff/test/images/test_two_ifds.tif" \
        "${SRC}/libtiff/test/images/custom_dir_EXIF_GPS.tiff" \
        "${SRC}/libtiff/test/images/tiff_with_subifd_chain.tif" \
        "${SRC}/libtiff/test/images/test_ifd_loop_subifd.tif"
    
    # Every harness that takes whole-TIFF input shares the seed corpus and
    # dictionary.  (write_fuzzer and tiff_packbits_fuzzer take raw non-TIFF
    # data, so they are deliberately not seeded from it.)
    for name in \
        tiff_read_rgba_fuzzer \
        tiff_decode_fuzzer \
        tiff_read_strips_fuzzer \
        tiff_custom_io_fuzzer \
        tiff_directory_fuzzer \
        tiff_read_exif_fuzzer
    do
        cp tif.zip "${OUT}/${name}_seed_corpus.zip"
        cp "${SRC}/libtiff/contrib/oss-fuzz/tiff.dict" "${OUT}/$name.dict"
    done

    printf "\n"
    printf "Disk Usage  \${WORK} : %s \n" "$(du -sh "${WORK}")"
    printf "Disk Usage  \${OUT}  : %s \n" "$(du -sh "${OUT}")"
}

set +x
