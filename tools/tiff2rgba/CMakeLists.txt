# CMake build for tiff2rgba
#
# tiff2rgba, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiff2rgba, which the unit tests also link and
# which is never installed.

add_library(tool_tiff2rgba STATIC
    blocks.c
    convert.c
    options.c
    whole.c
    tiff2rgba.h
)
target_include_directories(tool_tiff2rgba PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiff2rgba PUBLIC tool_common)

add_executable(tiff2rgba ../../placeholder.h)
target_sources(tiff2rgba PRIVATE main.c)
if(WIN32)
  target_sources(tiff2rgba PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiff2rgba PRIVATE tool_tiff2rgba)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiff2rgba
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiff2rgba)

tiff_target_compile_as_cxx(tiff2rgba)
tiff_target_compile_as_cxx(tool_tiff2rgba)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiff2rgba PUBLIC "-Wl,--shared-memory")
endif()
