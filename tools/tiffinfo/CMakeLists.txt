# CMake build for tiffinfo
#
# tiffinfo, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffinfo, which the unit tests also link and
# which is never installed.

add_library(tool_tiffinfo STATIC
    data.c
    error.c
    info.c
    options.c
    rawdata.c
    tiffinfo.h
)
target_include_directories(tool_tiffinfo PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffinfo PUBLIC tool_common)

add_executable(tiffinfo ../../placeholder.h)
target_sources(tiffinfo PRIVATE main.c)
if(WIN32)
  target_sources(tiffinfo PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffinfo PRIVATE tool_tiffinfo)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffinfo
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffinfo)

tiff_target_compile_as_cxx(tiffinfo)
tiff_target_compile_as_cxx(tool_tiffinfo)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffinfo PUBLIC "-Wl,--shared-memory")
endif()
