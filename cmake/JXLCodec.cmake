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
    include(DefineFindPackage2)
    define_find_package2(JXL jxl/decode.h jxl PKGCONFIG_NAME libjxl)
    find_package2(JXL)

    if (JXL_FOUND)
        include(CMakePushCheckState)
        include(CheckFunctionExists)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES ${JXL_LIBRARIES})
        check_function_exists(JxlEncoderFrameSettingsSetOption HAVE_JxlEncoderFrameSettingsSetOption)
        check_function_exists(JxlEncoderFrameSettingsCreate HAVE_JxlEncoderFrameSettingsCreate)
        check_function_exists(JxlEncoderSetFrameDistance HAVE_JxlEncoderSetFrameDistance)
        check_function_exists(JxlEncoderSetFrameLossless HAVE_JxlEncoderSetFrameLossless)
        check_function_exists(JxlEncoderSetCodestreamLevel HAVE_JxlEncoderSetCodestreamLevel)
        check_function_exists(JxlEncoderInitExtraChannelInfo HAVE_JxlEncoderInitExtraChannelInfo)
        check_function_exists(JxlDecoderSetDecompressBoxes HAVE_JXL_BOX_API)
        check_function_exists(JxlEncoderSetExtraChannelDistance HAVE_JxlEncoderSetExtraChannelDistance)
        cmake_pop_check_state()

        if (HAVE_JxlEncoderFrameSettingsSetOption)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderFrameSettingsSetOption)
        endif ()
        if (HAVE_JxlEncoderFrameSettingsCreate)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderFrameSettingsCreate)
        endif ()
        if (HAVE_JxlEncoderSetFrameLossless)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderSetFrameLossless)
        endif ()
        if (HAVE_JxlEncoderSetFrameDistance)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderSetFrameDistance)
        endif ()
        if (HAVE_JxlEncoderSetCodestreamLevel)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderSetCodestreamLevel)
        endif ()
        if (HAVE_JxlEncoderInitExtraChannelInfo)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderInitExtraChannelInfo)
        endif ()
        if (HAVE_JxlEncoderSetExtraChannelDistance)
            set_property(TARGET JXL::JXL APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS HAVE_JxlEncoderSetExtraChannelDistance)
        endif ()
    endif()
endif()

option(jxl "use libjxl for JPEG-XL compression" ${JXL_FOUND})
if(jxl AND NOT JXL_FOUND)
    message(FATAL_ERROR "JPEG-XL support requested but libjxl was not found; "
        "set CMAKE_PREFIX_PATH, or configure with -Djxl=OFF")
endif()
if(jxl AND JXL_FOUND)
    set(JXL_SUPPORT TRUE)
endif()
