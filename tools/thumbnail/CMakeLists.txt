# CMake build for thumbnail
#
# thumbnail, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_thumbnail, which the unit tests also link and
# which is never installed.
#
# thumbnail is intended to *NOT* be installed.  It is for testing purposes
# only.

add_library(tool_thumbnail STATIC
    copy.c
    generate.c
    options.c
    scale.c
    tags.c
    thumbnail.h
)
target_include_directories(tool_thumbnail PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_thumbnail PUBLIC tool_common ${CMath_LIBRARIES})

add_executable(thumbnail ../../placeholder.h)
target_sources(thumbnail PRIVATE main.c)
if(WIN32)
  target_sources(thumbnail PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(thumbnail PRIVATE tool_thumbnail)

tiff_target_compile_as_cxx(thumbnail)
tiff_target_compile_as_cxx(tool_thumbnail)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(thumbnail PUBLIC "-Wl,--shared-memory")
endif()
