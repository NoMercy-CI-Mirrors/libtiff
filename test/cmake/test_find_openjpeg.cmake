# Check how FindOpenJPEG.cmake chooses between OpenJPEG installations.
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

# Run with cmake -P, defining:
#   SOURCE_DIR       the find-openjpeg test project
#   MODULE_DIR       the directory holding FindOpenJPEG.cmake
#   WORK_DIR         a scratch directory
#   GENERATOR        CMake generator, and optionally GENERATOR_PLATFORM
#                    and MAKE_PROGRAM
#
# Each case creates stand-in OpenJPEG package configurations under
# WORK_DIR and configures the test project with pkg-config disabled and
# only those packages on the search path. OpenJPEG 2.5.0 and earlier
# install no package version file; later releases do. Where a pkg-config
# program is available (and not on Windows, where FindOpenJPEG does not
# use pkg-config), further cases enable it with stand-in libopenjp2.pc
# files.

file(REMOVE_RECURSE "${WORK_DIR}")

# A toolchain file named in the environment would apply to each child
# configure and could confine its search to a sysroot that has none of the
# stand-in packages.
unset(ENV{CMAKE_TOOLCHAIN_FILE})

# Create a package configuration for OpenJPEG VERSION under PREFIX.
# Options: VERSION_FILE installs a package version file; BROKEN makes the
# configuration fail when loaded, as a stale OpenJPEG 1.5 export can.
function(make_package name prefix version)
    cmake_parse_arguments(PARSE_ARGV 3 ARG "VERSION_FILE;BROKEN" "" "")
    string(REPLACE "." ";" parts "${version}")
    list(GET parts 0 major)
    list(GET parts 1 minor)
    list(GET parts 2 build)
    set(dir "${prefix}/lib/cmake/openjpeg-${major}.${minor}")
    if(ARG_BROKEN)
        set(body "message(FATAL_ERROR \"${name} package loaded\")\n")
    else()
        set(body "set(OPENJPEG_MAJOR_VERSION \"${major}\")
set(OPENJPEG_MINOR_VERSION \"${minor}\")
set(OPENJPEG_BUILD_VERSION \"${build}\")
set(TIFF_TEST_OPENJPEG_PACKAGE \"${name}\")
if(NOT TARGET openjp2)
    add_library(openjp2 INTERFACE IMPORTED)
endif()
")
    endif()
    file(WRITE "${dir}/OpenJPEGConfig.cmake" "${body}")
    if(ARG_VERSION_FILE)
        file(WRITE "${dir}/OpenJPEGConfigVersion.cmake"
"set(PACKAGE_VERSION \"${version}\")
if(PACKAGE_VERSION VERSION_LESS PACKAGE_FIND_VERSION)
    set(PACKAGE_VERSION_COMPATIBLE FALSE)
else()
    set(PACKAGE_VERSION_COMPATIBLE TRUE)
    if(PACKAGE_VERSION VERSION_EQUAL PACKAGE_FIND_VERSION)
        set(PACKAGE_VERSION_EXACT TRUE)
    endif()
endif()
")
    endif()
    set(${name}_prefix "${prefix}" PARENT_SCOPE)
    set(${name}_dir "${dir}" PARENT_SCOPE)
endfunction()

make_package(stock15 "${WORK_DIR}/stock15" 1.5.2 BROKEN)
make_package(stock240 "${WORK_DIR}/stock240" 2.4.0)
make_package(stock250 "${WORK_DIR}/stock250" 2.5.0)
make_package(versioned249 "${WORK_DIR}/versioned249" 2.4.9 VERSION_FILE)
make_package(versioned254 "${WORK_DIR}/versioned254" 2.5.4 VERSION_FILE)

set(failures 0)

# Configure the test project with PREFIXES as CMAKE_PREFIX_PATH and any
# further cache settings, and expect the RESULT line EXPECTED.
function(check_case name expected prefixes)
    set(build "${WORK_DIR}/build-${name}")
    # Keep the prefix list in one argument.
    string(REPLACE ";" "\\;" prefixes "${prefixes}")
    set(args -S "${SOURCE_DIR}" -B "${build}" -G "${GENERATOR}"
        "-DTIFF_MODULE_DIR=${MODULE_DIR}"
        "-DCMAKE_PREFIX_PATH=${prefixes}"
        -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON
        -DCMAKE_FIND_USE_PACKAGE_ROOT_PATH=OFF
        -DCMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH=OFF
        -DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF
        -DCMAKE_FIND_USE_CMAKE_SYSTEM_PATH=OFF
        -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF
        -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
        ${ARGN})
    if(GENERATOR_PLATFORM)
        list(APPEND args -A "${GENERATOR_PLATFORM}")
    endif()
    if(MAKE_PROGRAM)
        list(APPEND args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" ${args}
                    RESULT_VARIABLE status
                    OUTPUT_VARIABLE output
                    ERROR_VARIABLE output)
    if(NOT status EQUAL 0)
        message(SEND_ERROR "${name}: configuration failed:\n${output}")
        math(EXPR failures "${failures} + 1")
    elseif(NOT output MATCHES "RESULT ([^\n]*)")
        message(SEND_ERROR "${name}: no result:\n${output}")
        math(EXPR failures "${failures} + 1")
    elseif(NOT CMAKE_MATCH_1 STREQUAL expected)
        message(SEND_ERROR
            "${name}: expected '${expected}', got '${CMAKE_MATCH_1}':\n${output}")
        math(EXPR failures "${failures} + 1")
    else()
        message(STATUS "${name}: ${expected}")
    endif()
    set(failures "${failures}" PARENT_SCOPE)
endfunction()

# An unversioned package earlier on the search path must not hide a
# versioned one, nor be loaded at all.
check_case(order-unversioned "found versioned254"
    "${stock240_prefix};${versioned254_prefix}")
check_case(order-broken "found versioned254"
    "${stock15_prefix};${versioned254_prefix}")
check_case(broken-only "not-found" "${stock15_prefix}")
# A versioned package that is too old is skipped.
check_case(order-versioned "found versioned254"
    "${versioned249_prefix};${versioned254_prefix}")
# Without a version file, OpenJPEG 2.5.0 is used only when OpenJPEG_DIR
# selects it, and then in preference to anything on the search path.
check_case(unversioned-only "not-found" "${stock250_prefix}")
check_case(dir-unversioned "found stock250" "${versioned254_prefix}"
    "-DOpenJPEG_DIR=${stock250_dir}")
check_case(dir-versioned "found versioned254" ""
    "-DOpenJPEG_DIR=${versioned254_dir}")
# The version of a selected package is still checked.
check_case(dir-too-old "not-found" "${versioned254_prefix}"
    "-DOpenJPEG_DIR=${stock240_dir}")

# Create a stand-in libopenjp2.pc for OpenJPEG 2.5.4 under PREFIX, with
# a stand-in library unless NO_LIBRARY is given.
function(make_pkgconfig prefix)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "NO_LIBRARY" "" "")
    file(MAKE_DIRECTORY "${prefix}/lib/pkgconfig" "${prefix}/include")
    file(WRITE "${prefix}/lib/pkgconfig/libopenjp2.pc"
"prefix=${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: openjp2
Description: Stand-in OpenJPEG for the FindOpenJPEG test
Version: 2.5.4
Libs: -L\${libdir} -lopenjp2
Cflags: -I\${includedir}
")
    if(NOT ARG_NO_LIBRARY)
        file(WRITE "${prefix}/lib/libopenjp2.a" "")
    endif()
endfunction()

if(NOT CMAKE_HOST_WIN32)
    find_program(TIFF_TEST_PKG_CONFIG NAMES pkg-config pkgconf)
endif()
if(TIFF_TEST_PKG_CONFIG)
    make_pkgconfig("${WORK_DIR}/pc-library")
    make_pkgconfig("${WORK_DIR}/pc-no-library" NO_LIBRARY)
    # Search only the stand-in .pc file, not the host's.
    set(saved_libdir "$ENV{PKG_CONFIG_LIBDIR}")
    set(saved_path "$ENV{PKG_CONFIG_PATH}")
    set(ENV{PKG_CONFIG_PATH} "")
    # A usable pkg-config module is preferred to a package configuration.
    set(ENV{PKG_CONFIG_LIBDIR} "${WORK_DIR}/pc-library/lib/pkgconfig")
    check_case(pkgconfig "found pkg-config" "${versioned254_prefix}"
        -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=OFF
        "-DPKG_CONFIG_EXECUTABLE=${TIFF_TEST_PKG_CONFIG}")
    # A module whose library cannot be found is not used, as when
    # cross-compiling against the host's libopenjp2.pc.
    set(ENV{PKG_CONFIG_LIBDIR} "${WORK_DIR}/pc-no-library/lib/pkgconfig")
    check_case(pkgconfig-no-library "found versioned254"
        "${versioned254_prefix}"
        -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=OFF
        "-DPKG_CONFIG_EXECUTABLE=${TIFF_TEST_PKG_CONFIG}")
    set(ENV{PKG_CONFIG_LIBDIR} "${saved_libdir}")
    set(ENV{PKG_CONFIG_PATH} "${saved_path}")
else()
    message(STATUS "pkg-config not found: pkg-config cases skipped")
endif()

if(failures)
    message(FATAL_ERROR "${failures} FindOpenJPEG case(s) failed")
endif()
