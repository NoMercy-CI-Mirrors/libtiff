# CMake build for rgb2ycbcr
#
# rgb2ycbcr, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_rgb2ycbcr, which the unit tests also link and
# which is never installed.
#
# rgb2ycbcr is intended to *NOT* be installed.  It is for testing purposes
# only.

add_library(tool_rgb2ycbcr STATIC
    convert.c
    luma.c
    options.c
    raster.c
    rgb2ycbcr.h
)
target_include_directories(tool_rgb2ycbcr PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_rgb2ycbcr PUBLIC tool_common)

add_executable(rgb2ycbcr ../../placeholder.h)
target_sources(rgb2ycbcr PRIVATE main.c)
if(WIN32)
  target_sources(rgb2ycbcr PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(rgb2ycbcr PRIVATE tool_rgb2ycbcr)

tiff_target_compile_as_cxx(rgb2ycbcr)
tiff_target_compile_as_cxx(tool_rgb2ycbcr)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(rgb2ycbcr PUBLIC "-Wl,--shared-memory")
endif()
