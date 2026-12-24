# Checks for JPEG-XL codec support
#
# Copyright © 2026 <even.rouault@spatialys.com>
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

# libjxl
set(JXL_SUPPORT FALSE)
if(NOT DEFINED jxl OR jxl)
    find_package(JXL)
    if(JXL_FOUND)
        # Check which functions this version of libjxl declares.  The checks
        # are only compiled, not linked: linking a static libjxl needs the
        # C++ linker.
        include(CMakePushCheckState)
        include(CheckSymbolExists)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_INCLUDES ${JXL_INCLUDE_DIRS})
        set(_jxl_saved_target_type "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        foreach(_jxl_function IN ITEMS
                JxlEncoderFrameSettingsSetOption
                JxlEncoderFrameSettingsCreate
                JxlEncoderSetFrameDistance
                JxlEncoderSetFrameLossless
                JxlEncoderSetCodestreamLevel
                JxlEncoderInitExtraChannelInfo
                JxlEncoderSetExtraChannelDistance)
            check_symbol_exists(${_jxl_function} "jxl/encode.h"
                                HAVE_${_jxl_function})
            if(HAVE_${_jxl_function})
                set_property(TARGET JXL::JXL APPEND PROPERTY
                             INTERFACE_COMPILE_DEFINITIONS
                             HAVE_${_jxl_function})
            endif()
        endforeach()
        if(_jxl_saved_target_type)
            set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_jxl_saved_target_type}")
        else()
            unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
        endif()
        unset(_jxl_saved_target_type)
        unset(_jxl_function)
        cmake_pop_check_state()
    endif()
endif()

option(jxl "use libjxl for JPEG-XL compression" ${JXL_FOUND})
if(jxl AND NOT JXL_FOUND)
    message(FATAL_ERROR "JPEG-XL support requested but libjxl was not found; "
        "set JXL_ROOT or CMAKE_PREFIX_PATH to its installation prefix, "
        "or configure with -Djxl=OFF")
endif()
if(jxl AND JXL_FOUND)
    set(JXL_SUPPORT TRUE)
    # A static libjxl needs the C++ linker (see FindJXL.cmake).
    if(JXL_IS_STATIC_ARCHIVE)
        if(NOT CMAKE_CXX_COMPILER)
            message(FATAL_ERROR "libjxl (${JXL_LIBRARY}) is a static C++ "
                "library and needs a C++ compiler to link; set "
                "CMAKE_CXX_COMPILER, or configure with -Djxl=OFF")
        endif()
        enable_language(CXX)
    endif()
endif()
