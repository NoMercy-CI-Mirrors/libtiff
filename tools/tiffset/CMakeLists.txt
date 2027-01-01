# CMake build for tiffset
#
# tiffset, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffset, which the unit tests also link and
# which is never installed.

add_library(tool_tiffset STATIC
    alloc.c
    curve.c
    field.c
    options.c
    value.c
    tiffset.h
)
target_include_directories(tool_tiffset PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffset PUBLIC tool_common)

add_executable(tiffset ../../placeholder.h)
target_sources(tiffset PRIVATE main.c)
if(WIN32)
  target_sources(tiffset PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffset PRIVATE tool_tiffset)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffset
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffset)

tiff_target_compile_as_cxx(tiffset)
tiff_target_compile_as_cxx(tool_tiffset)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffset PUBLIC "-Wl,--shared-memory")
endif()
