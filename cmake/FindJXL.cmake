# Find the libjxl (JPEG XL) codec library
#
# Copyright © 2026 Roger Leigh <rleigh@codelibre.net>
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

#[=======================================================================[.rst:
FindJXL
-------

Find the native libjxl includes and library.

IMPORTED Targets
^^^^^^^^^^^^^^^^

This module defines :prop_tgt:`IMPORTED` target ``JXL::JXL``, if libjxl
has been found.

Result Variables
^^^^^^^^^^^^^^^^

This module defines the following variables:

::

  JXL_INCLUDE_DIRS      - where to find jxl/decode.h, etc.
  JXL_LIBRARIES         - List of libraries when using libjxl.
  JXL_FOUND             - True if libjxl found.
  JXL_IS_STATIC_ARCHIVE - True if libjxl is a static archive, which must
                          be linked with the C++ linker.

  Debug and Release variants are found separately.
#]=======================================================================]

# libjxl installs a pkg-config module, but no CMake package.  Use the
# module only for hints, so that a static libtiff's package configuration
# does not need pkg-config.
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(PC_JXL QUIET libjxl)
endif()

find_path(JXL_INCLUDE_DIR
          NAMES jxl/decode.h
          HINTS ${PC_JXL_INCLUDE_DIRS}
          PATH_SUFFIXES include)
mark_as_advanced(JXL_INCLUDE_DIR)

include("${CMAKE_CURRENT_LIST_DIR}/TiffLibraryConfigurations.cmake")
include(SelectLibraryConfigurations)

# Allow JXL_LIBRARY to be set manually, as the location of the library
if(NOT JXL_LIBRARY)
    find_library(JXL_LIBRARY_RELEASE
                 NAMES jxl
                 HINTS ${PC_JXL_LIBRARY_DIRS}
                 PATH_SUFFIXES lib)
    tiff_assign_library_configurations(JXL)
    select_library_configurations(JXL)
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(JXL
        REQUIRED_VARS JXL_LIBRARY JXL_INCLUDE_DIR)

if(JXL_FOUND)
    set(JXL_INCLUDE_DIRS ${JXL_INCLUDE_DIR})
    set(JXL_LIBRARIES ${JXL_LIBRARY})

    # (A MinGW import library, *.dll.a, is not a static archive.)
    set(JXL_IS_STATIC_ARCHIVE FALSE)
    foreach(_jxl_lib IN ITEMS ${JXL_LIBRARY_RELEASE} ${JXL_LIBRARY_DEBUG} ${JXL_LIBRARY})
        if(_jxl_lib MATCHES "\\.a$" AND NOT _jxl_lib MATCHES "\\.dll\\.a$")
            set(JXL_IS_STATIC_ARCHIVE TRUE)
        endif()
    endforeach()
    unset(_jxl_lib)

    if(NOT TARGET JXL::JXL)
        if(JXL_IS_STATIC_ARCHIVE)
            # libjxl is written in C++; see FindLERC.cmake.  Its headers
            # use JXL_STATIC_DEFINE to declare the functions without
            # dllimport on Windows.
            add_library(JXL::JXL STATIC IMPORTED)
            set_target_properties(JXL::JXL PROPERTIES
                    IMPORTED_LINK_INTERFACE_LANGUAGES "CXX"
                    INTERFACE_COMPILE_DEFINITIONS "JXL_STATIC_DEFINE")
        else()
            add_library(JXL::JXL UNKNOWN IMPORTED)
        endif()
        set_target_properties(JXL::JXL PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${JXL_INCLUDE_DIRS}")

        if(JXL_LIBRARY_RELEASE)
            set_property(TARGET JXL::JXL APPEND PROPERTY
                    IMPORTED_CONFIGURATIONS RELEASE)
            set_target_properties(JXL::JXL PROPERTIES
                    IMPORTED_LOCATION_RELEASE "${JXL_LIBRARY_RELEASE}")
        endif()

        if(JXL_LIBRARY_DEBUG)
            set_property(TARGET JXL::JXL APPEND PROPERTY
                    IMPORTED_CONFIGURATIONS DEBUG)
            set_target_properties(JXL::JXL PROPERTIES
                    IMPORTED_LOCATION_DEBUG "${JXL_LIBRARY_DEBUG}")
        endif()

        if(NOT JXL_LIBRARY_RELEASE AND NOT JXL_LIBRARY_DEBUG)
            set_target_properties(JXL::JXL PROPERTIES
                    IMPORTED_LOCATION "${JXL_LIBRARY}")
        endif()

        # A static libjxl needs the libraries it was built with.  With
        # MSVC, a static library cannot be told from an import library by
        # its name, so link any of them that are installed: this has no
        # effect if libjxl is a DLL.  They are listed in link order.
        # libjxl_cms is separate from version 0.9, and uses lcms2 unless
        # it was built with skcms.
        if(JXL_IS_STATIC_ARCHIVE OR MSVC)
            foreach(_jxl_dep IN ITEMS jxl_cms hwy brotlienc brotlidec brotlicommon lcms2)
                string(TOUPPER "JXL_DEP_${_jxl_dep}" _jxl_var)
                find_library(${_jxl_var}_LIBRARY_RELEASE
                             NAMES ${_jxl_dep}
                             HINTS ${PC_JXL_STATIC_LIBRARY_DIRS}
                                   "${JXL_INCLUDE_DIR}/../lib"
                             PATH_SUFFIXES lib)
                tiff_assign_library_configurations(${_jxl_var})
                mark_as_advanced(${_jxl_var}_LIBRARY_RELEASE
                                 ${_jxl_var}_LIBRARY_DEBUG)
                if(${_jxl_var}_LIBRARY_RELEASE AND ${_jxl_var}_LIBRARY_DEBUG)
                    set_property(TARGET JXL::JXL APPEND PROPERTY
                            INTERFACE_LINK_LIBRARIES
                            "$<IF:$<CONFIG:Debug>,${${_jxl_var}_LIBRARY_DEBUG},${${_jxl_var}_LIBRARY_RELEASE}>")
                elseif(${_jxl_var}_LIBRARY_RELEASE)
                    set_property(TARGET JXL::JXL APPEND PROPERTY
                            INTERFACE_LINK_LIBRARIES
                            "${${_jxl_var}_LIBRARY_RELEASE}")
                elseif(${_jxl_var}_LIBRARY_DEBUG)
                    set_property(TARGET JXL::JXL APPEND PROPERTY
                            INTERFACE_LINK_LIBRARIES
                            "${${_jxl_var}_LIBRARY_DEBUG}")
                endif()
            endforeach()
            unset(_jxl_dep)
            unset(_jxl_var)
        endif()
    endif()
endif()
