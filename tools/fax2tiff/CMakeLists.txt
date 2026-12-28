# CMake build for fax2tiff
#
# fax2tiff, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_fax2tiff, which the unit tests also link and
# which is never installed.

add_library(tool_fax2tiff STATIC
    copy.c
    options.c
    fax2tiff.h
)
target_include_directories(tool_fax2tiff PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_fax2tiff PUBLIC tool_common)

add_executable(fax2tiff ../../placeholder.h)
target_sources(fax2tiff PRIVATE main.c)
if(WIN32)
  target_sources(fax2tiff PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(fax2tiff PRIVATE tool_fax2tiff)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS fax2tiff
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(fax2tiff)

tiff_target_compile_as_cxx(fax2tiff)
tiff_target_compile_as_cxx(tool_fax2tiff)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(fax2tiff PUBLIC "-Wl,--shared-memory")
endif()
