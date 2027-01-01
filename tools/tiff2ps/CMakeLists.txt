# CMake build for tiff2ps
#
# tiff2ps, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiff2ps, which the unit tests also link and
# which is never installed.

add_library(tool_tiff2ps STATIC
    ascii85.c
    convert.c
    dsc.c
    image.c
    layout.c
    level1.c
    level2.c
    options.c
    tiff2ps.h
)
target_include_directories(tool_tiff2ps PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiff2ps PUBLIC tool_common ${CMath_LIBRARIES})

add_executable(tiff2ps ../../placeholder.h)
target_sources(tiff2ps PRIVATE main.c)
if(WIN32)
  target_sources(tiff2ps PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiff2ps PRIVATE tool_tiff2ps)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiff2ps
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiff2ps)

tiff_target_compile_as_cxx(tiff2ps)
tiff_target_compile_as_cxx(tool_tiff2ps)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiff2ps PUBLIC "-Wl,--shared-memory")
endif()
