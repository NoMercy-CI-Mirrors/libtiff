# CMake build for tiffmedian
#
# tiffmedian, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffmedian, which the unit tests also link and
# which is never installed.

add_library(tool_tiffmedian STATIC
    boxes.c
    colormap.c
    options.c
    quant.c
    tiffmedian.h
)
target_include_directories(tool_tiffmedian PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffmedian PUBLIC tool_common)

add_executable(tiffmedian ../../placeholder.h)
target_sources(tiffmedian PRIVATE main.c)
if(WIN32)
  target_sources(tiffmedian PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffmedian PRIVATE tool_tiffmedian)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffmedian
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffmedian)

tiff_target_compile_as_cxx(tiffmedian)
tiff_target_compile_as_cxx(tool_tiffmedian)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffmedian PUBLIC "-Wl,--shared-memory")
endif()
