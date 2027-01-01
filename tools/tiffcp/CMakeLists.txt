# CMake build for tiffcp
#
# tiffcp, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffcp, which the unit tests also link and
# which is never installed.

add_library(tool_tiffcp STATIC
    alloc.c
    buffer.c
    copy.c
    directory.c
    exif.c
    input.c
    options.c
    tags.c
    tiffcp.h
)
target_include_directories(tool_tiffcp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffcp PUBLIC tool_common)

add_executable(tiffcp ../../placeholder.h)
target_sources(tiffcp PRIVATE main.c)
if(WIN32)
  target_sources(tiffcp PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffcp PRIVATE tool_tiffcp)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffcp
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffcp)

tiff_target_compile_as_cxx(tiffcp)
tiff_target_compile_as_cxx(tool_tiffcp)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffcp PUBLIC "-Wl,--shared-memory")
endif()
