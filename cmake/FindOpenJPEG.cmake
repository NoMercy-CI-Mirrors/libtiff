# Find the OpenJPEG codec library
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

# Prefer pkg-config on Unix. Some distributions ship OpenJPEG CMake
# exports that also reference tools or JPIP libraries from other packages.
unset(_OpenJPEG_link)
unset(_OpenJPEG_version)
if(NOT WIN32 AND NOT OpenJPEG_DIR)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(PC_OpenJPEG QUIET IMPORTED_TARGET libopenjp2)
        # pkg-config reports the module even if its library cannot be
        # found where CMake searches, as when cross-compiling against a
        # host's libopenjp2.pc; the imported target would then link a bare
        # -lopenjp2.
        if(PC_OpenJPEG_FOUND AND pkgcfg_lib_PC_OpenJPEG_openjp2 AND
           NOT PC_OpenJPEG_VERSION VERSION_LESS OpenJPEG_FIND_VERSION)
            set(_OpenJPEG_link PkgConfig::PC_OpenJPEG)
            set(_OpenJPEG_version "${PC_OpenJPEG_VERSION}")
        endif()
    endif()
endif()

# Search for the package configuration with the requested version, which
# skips any installation without a version file (OpenJPEG 2.5.0 and
# earlier) and loads nothing from it. OpenJPEG 2.5.0 can still be used by
# setting OpenJPEG_DIR to its package directory: that directory alone is
# then searched without a version, and the version the package reports is
# checked below. A nested search from a find module inherits the outer
# call's version unless OpenJPEG_FIND_MODULE is unset.
if(NOT _OpenJPEG_link)
    if(OpenJPEG_DIR)
        set(_OpenJPEG_find_module "${OpenJPEG_FIND_MODULE}")
        unset(OpenJPEG_FIND_MODULE)
        find_package(OpenJPEG QUIET CONFIG NO_DEFAULT_PATH)
        set(OpenJPEG_FIND_MODULE "${_OpenJPEG_find_module}")
        unset(_OpenJPEG_find_module)
    else()
        find_package(OpenJPEG ${OpenJPEG_FIND_VERSION} QUIET CONFIG)
    endif()
    if(OpenJPEG_FOUND AND TARGET openjp2)
        set(_OpenJPEG_link openjp2)
        if(OpenJPEG_VERSION)
            set(_OpenJPEG_version "${OpenJPEG_VERSION}")
        elseif(DEFINED OPENJPEG_MAJOR_VERSION)
            set(_OpenJPEG_version
                "${OPENJPEG_MAJOR_VERSION}.${OPENJPEG_MINOR_VERSION}.${OPENJPEG_BUILD_VERSION}")
        endif()
    endif()
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(OpenJPEG REQUIRED_VARS _OpenJPEG_link
                                          VERSION_VAR _OpenJPEG_version)

if(OpenJPEG_FOUND AND NOT TARGET OpenJPEG::OpenJPEG)
    add_library(OpenJPEG::OpenJPEG INTERFACE IMPORTED)
    target_link_libraries(OpenJPEG::OpenJPEG INTERFACE "${_OpenJPEG_link}")
endif()
unset(_OpenJPEG_link)
unset(_OpenJPEG_version)
