# CMake build for tiffsplit
#
# tiffsplit, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffsplit, which the unit tests also link and
# which is never installed.

add_library(tool_tiffsplit STATIC
    alloc.c
    copy.c
    filename.c
    tiffsplit.h
)
target_include_directories(tool_tiffsplit PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffsplit PUBLIC tool_common)

add_executable(tiffsplit ../../placeholder.h)
target_sources(tiffsplit PRIVATE main.c)
if(WIN32)
  target_sources(tiffsplit PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffsplit PRIVATE tool_tiffsplit)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffsplit
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffsplit)

tiff_target_compile_as_cxx(tiffsplit)
tiff_target_compile_as_cxx(tool_tiffsplit)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffsplit PUBLIC "-Wl,--shared-memory")
endif()
