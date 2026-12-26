# CMake build for tiffcmp
#
# tiffcmp, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffcmp, which the unit tests also link and
# which is never installed.

add_library(tool_tiffcmp STATIC
    compare.c
    diff.c
    options.c
    tags.c
    tiffcmp.h
)
target_include_directories(tool_tiffcmp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffcmp PUBLIC tool_common)

add_executable(tiffcmp ../../placeholder.h)
target_sources(tiffcmp PRIVATE main.c)
if(WIN32)
  target_sources(tiffcmp PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffcmp PRIVATE tool_tiffcmp)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffcmp
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffcmp)

tiff_target_compile_as_cxx(tiffcmp)
tiff_target_compile_as_cxx(tool_tiffcmp)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffcmp PUBLIC "-Wl,--shared-memory")
endif()
