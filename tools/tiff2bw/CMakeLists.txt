# CMake build for tiff2bw
#
# tiff2bw, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiff2bw, which the unit tests also link and
# which is never installed.

add_library(tool_tiff2bw STATIC
    convert.c
    options.c
    tags.c
    tiff2bw.h
)
target_include_directories(tool_tiff2bw PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiff2bw PUBLIC tool_common)

add_executable(tiff2bw ../../placeholder.h)
target_sources(tiff2bw PRIVATE main.c)
if(WIN32)
  target_sources(tiff2bw PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiff2bw PRIVATE tool_tiff2bw)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiff2bw
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiff2bw)

tiff_target_compile_as_cxx(tiff2bw)
tiff_target_compile_as_cxx(tool_tiff2bw)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiff2bw PUBLIC "-Wl,--shared-memory")
endif()
