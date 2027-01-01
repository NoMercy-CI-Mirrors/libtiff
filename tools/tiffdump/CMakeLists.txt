# CMake build for tiffdump
#
# tiffdump, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffdump, which the unit tests also link and
# which is never installed.

add_library(tool_tiffdump STATIC
    dump.c
    error.c
    options.c
    print.c
    tiffdump.h
)
target_include_directories(tool_tiffdump PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffdump PUBLIC tool_common)

add_executable(tiffdump ../../placeholder.h)
target_sources(tiffdump PRIVATE main.c)
if(WIN32)
  target_sources(tiffdump PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffdump PRIVATE tool_tiffdump)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffdump
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffdump)

tiff_target_compile_as_cxx(tiffdump)
tiff_target_compile_as_cxx(tool_tiffdump)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffdump PUBLIC "-Wl,--shared-memory")
endif()
