# CMake build for tiffdither
#
# tiffdither, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffdither, which the unit tests also link and
# which is never installed.

add_library(tool_tiffdither STATIC
    dither.c
    options.c
    tiffdither.h
)
target_include_directories(tool_tiffdither PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffdither PUBLIC tool_common)

add_executable(tiffdither ../../placeholder.h)
target_sources(tiffdither PRIVATE main.c)
if(WIN32)
  target_sources(tiffdither PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffdither PRIVATE tool_tiffdither)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffdither
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffdither)

tiff_target_compile_as_cxx(tiffdither)
tiff_target_compile_as_cxx(tool_tiffdither)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffdither PUBLIC "-Wl,--shared-memory")
endif()
