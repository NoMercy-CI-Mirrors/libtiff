# CMake build for ppm2tiff
#
# ppm2tiff, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_ppm2tiff, which the unit tests also link and
# which is never installed.

add_library(tool_ppm2tiff STATIC
    header.c
    options.c
    pack.c
    ppm2tiff.h
)
target_include_directories(tool_ppm2tiff PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_ppm2tiff PUBLIC tool_common)

add_executable(ppm2tiff ../../placeholder.h)
target_sources(ppm2tiff PRIVATE main.c)
if(WIN32)
  target_sources(ppm2tiff PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(ppm2tiff PRIVATE tool_ppm2tiff)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS ppm2tiff
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(ppm2tiff)

tiff_target_compile_as_cxx(ppm2tiff)
tiff_target_compile_as_cxx(tool_ppm2tiff)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(ppm2tiff PUBLIC "-Wl,--shared-memory")
endif()
