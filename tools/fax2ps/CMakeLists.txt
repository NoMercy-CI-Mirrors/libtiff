# CMake build for fax2ps
#
# fax2ps, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_fax2ps, which the unit tests also link and
# which is never installed.

add_library(tool_fax2ps STATIC
    options.c
    page.c
    runs.c
    select.c
    fax2ps.h
)
target_include_directories(tool_fax2ps PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_fax2ps PUBLIC tool_common)

add_executable(fax2ps ../../placeholder.h)
target_sources(fax2ps PRIVATE main.c)
if(WIN32)
  target_sources(fax2ps PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(fax2ps PRIVATE tool_fax2ps)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS fax2ps
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(fax2ps)

tiff_target_compile_as_cxx(fax2ps)
tiff_target_compile_as_cxx(tool_fax2ps)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(fax2ps PUBLIC "-Wl,--shared-memory")
endif()
